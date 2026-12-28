//
// GraphView - see GraphView.h
//
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "GraphView.h"
#include "Core/Config/Config.h"
#include "Core/Editor.h"
#include "Core/RuntimeConfig.h"
#include "Core/UI/Graphics/DrawContext.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;

// The config.yml section for this view; its keymap is the image view's unless it names one (the same zoom and pan)
static const std::string cfgSectionName = "graphview";

void GraphView::InitView() {
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->CreateWindow(viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
    window->SetCaption("GraphView");
    SetDocument(Editor::Instance().GetActiveDocument());
}

void GraphView::ReInitView() {
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->UpdateWindow(window, viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
    SetDocument(Editor::Instance().GetActiveDocument());
}

// Another document shows where it was left (its PictureView - fit when never zoomed); the same one keeps its zoom and
// pan (a re-run of the tool reloads it in place)
void GraphView::SetDocument(Document::Ref newDocument) {
    if (newDocument != document) {
        auto place = (newDocument != nullptr) ? newDocument->GetPictureView() : PictureView();
        zoom = place.zoom;
        centre = place.centre;
        drawing = nullptr;
        parsedBuffer = nullptr;
    }
    document = newDocument;
}

// The zoom and pan go with the document
void GraphView::StorePlace() {
    if (document != nullptr) {
        document->SetPictureView({zoom, centre});
    }
}

void GraphView::OnActivate(bool isActivated) {
    if (isActivated) {
        Editor::Instance().SetActiveKeyMapping(Config::Instance()[cfgSectionName].GetStr("keymap", "imageview_keymap"));
    }
}

SvgDocument::Ref GraphView::Drawing() {
    auto textBuffer = (document != nullptr) ? document->GetTextBuffer() : nullptr;
    if (textBuffer == nullptr) {
        drawing = nullptr;
        parsedBuffer = nullptr;
        problem = "not a text file";
        return nullptr;
    }
    if ((textBuffer.get() == parsedBuffer) && (textBuffer->Revision() == parsedRevision)) {
        return drawing;
    }
    parsedBuffer = textBuffer.get();
    parsedRevision = textBuffer->Revision();
    SvgDocument::Error error;
    drawing = SvgDocument::Parse(BufferText(*textBuffer), error);
    problem = (drawing == nullptr) ? error.reason : std::string();
    return drawing;
}

// The lines as the file has them - the parser needs the whole text
std::string GraphView::BufferText(TextBuffer &textBuffer) {
    std::u32string text;
    for (auto &line : textBuffer.Lines()) {
        text += line->Buffer();
        text += U'\n';
    }
    return UnicodeHelper::utf32to8(text);
}

bool GraphView::OnAction(const EditorAction &kpAction) {
    if (OnZoomAction(kpAction.action) || OnPanAction(kpAction)) {
        return true;
    }
    return ViewBase::OnAction(kpAction);
}

// The image view's keys: in / out a power of two around the view's centre, fit the view, 1:1
bool GraphView::OnZoomAction(kAction action) {
    auto extents = CurrentExtents();
    auto scale = ImageViewport::ScaleOf(extents.drawing, extents.view, zoom);
    PixelPoint viewCentre = {extents.view.width / 2.0f, extents.view.height / 2.0f};
    switch (action) {
        case kAction::kActionImageZoomIn:
            ZoomTo(ImageViewport::StepZoom(scale, 1), viewCentre);
            return true;
        case kAction::kActionImageZoomOut:
            ZoomTo(ImageViewport::StepZoom(scale, -1), viewCentre);
            return true;
        case kAction::kActionImageZoomFit:
            ZoomTo(ImageViewport::kZoomFitView, viewCentre);
            return true;
        case kAction::kActionImageZoomActual:
            ZoomTo(1.0f, viewCentre);
            return true;
        default:
            return false;
    }
}

bool GraphView::OnPanAction(const EditorAction &kpAction) {
    auto extents = CurrentExtents();
    auto step = kpAction.keyPress.IsShiftPressed() ? kBigPanStep : kPanStep;
    auto stepX = extents.view.width * step;
    auto stepY = extents.view.height * step;
    switch (kpAction.uiAction) {
        case kUIAction::kUIActionLineUp:
            PanBy({0.0f, -stepY});
            return true;
        case kUIAction::kUIActionLineDown:
            PanBy({0.0f, stepY});
            return true;
        case kUIAction::kUIActionLineLeft:
            PanBy({-stepX, 0.0f});
            return true;
        case kUIAction::kUIActionLineRight:
            PanBy({stepX, 0.0f});
            return true;
        case kUIAction::kUIActionPageUp:
            PanBy({0.0f, -extents.view.height * kBigPanStep});
            return true;
        case kUIAction::kUIActionPageDown:
            PanBy({0.0f, extents.view.height * kBigPanStep});
            return true;
        default:
            return false;
    }
}

bool GraphView::OnMouseEvent(const MouseEvent &mouseEvent) {
    switch (mouseEvent.kind) {
        case MouseEvent::kMouseEventKind_Wheel:
            OnWheel(mouseEvent);
            return true;
        case MouseEvent::kMouseEventKind_Pinch: {
            auto extents = CurrentExtents();
            auto scale = ImageViewport::ScaleOf(extents.drawing, extents.view, zoom);
            ZoomTo(scale * mouseEvent.pinchScale, PointerInView(mouseEvent));
            return true;
        }
        case MouseEvent::kMouseEventKind_Press:
            if (mouseEvent.button != MouseEvent::kButtonLeft) {
                return false;
            }
            dragFrom = PointerInView(mouseEvent);
            return true;
        default:
            return false;
    }
}

void GraphView::OnMouseDrag(const MouseEvent &mouseEvent) {
    if (mouseEvent.kind != MouseEvent::kMouseEventKind_Move) {
        return;
    }
    auto pointer = PointerInView(mouseEvent);
    PanBy({dragFrom.x - pointer.x, dragFrom.y - pointer.y});
    dragFrom = pointer;
}

void GraphView::OnWheel(const MouseEvent &mouseEvent) {
    auto wheelX = mouseEvent.wheelX;
    auto wheelY = mouseEvent.wheelY;
    if ((wheelX == 0.0f) && (wheelY == 0.0f)) {
        wheelY = (float)mouseEvent.wheelDelta;
    }
    auto extents = CurrentExtents();
    bool isAlt = (mouseEvent.modifiers & (Keyboard::kMod_LeftAlt | Keyboard::kMod_RightAlt)) != 0;
    if (isAlt) {
        auto scale = ImageViewport::ScaleOf(extents.drawing, extents.view, zoom);
        ZoomTo(scale * std::pow(kWheelZoomFactor, wheelY), PointerInView(mouseEvent));
        return;
    }
    auto contentRect = GetContentRect();
    auto cellWidth = (contentRect.Width() > 0) ? extents.view.width / (float)contentRect.Width() : 0.0f;
    auto cellHeight = (contentRect.Height() > 0) ? extents.view.height / (float)contentRect.Height() : 0.0f;
    PanBy({wheelX * kWheelPanCells * cellWidth, -wheelY * kWheelPanCells * cellHeight});
}

// As the image view: inside the viewport's range, a zoom out that would turn into a zoom in does nothing
void GraphView::ZoomTo(float newZoom, const PixelPoint &anchor) {
    auto extents = CurrentExtents();
    if (extents.IsEmpty()) {
        return;
    }
    if (!ImageViewport::IsFit(newZoom)) {
        auto scale = ImageViewport::ScaleOf(extents.drawing, extents.view, zoom);
        auto clamped = std::clamp(newZoom, ImageViewport::kMinZoom, ImageViewport::kMaxZoom);
        if ((newZoom < scale) && (clamped > scale)) {
            return;
        }
        newZoom = clamped;
    }
    centre = ImageViewport::ZoomAround(extents.drawing, extents.view, zoom, centre, newZoom, anchor);
    zoom = newZoom;
    StorePlace();
    InvalidateView();
}

void GraphView::PanBy(const PixelPoint &screenDelta) {
    auto extents = CurrentExtents();
    if (extents.IsEmpty()) {
        return;
    }
    centre = ImageViewport::Pan(extents.drawing, extents.view, zoom, centre, screenDelta);
    StorePlace();
    InvalidateView();
}

// The drawing at 100 % - a point per logical pixel - and the view, in screen pixels
GraphView::Extents GraphView::CurrentExtents() {
    Extents extents;
    auto current = Drawing();
    if ((window == nullptr) || (current == nullptr)) {
        return extents;
    }
    auto density = Density();
    extents.drawing = {current->Size().width * density, current->Size().height * density};
    extents.view = window->GetContentDC().PixelExtent();
    return extents;
}

float GraphView::Density() const {
    auto screen = RuntimeConfig::Instance().GetScreen();
    auto density = (screen != nullptr) ? screen->PixelDensity() : 1.0f;
    return (density > 0.0f) ? density : 1.0f;
}

PixelPoint GraphView::PointerInView(const MouseEvent &mouseEvent) {
    auto contentRect = GetContentRect();
    auto extents = CurrentExtents();
    if ((contentRect.Width() <= 0) || (contentRect.Height() <= 0)) {
        return {};
    }
    auto cellWidth = extents.view.width / (float)contentRect.Width();
    auto cellHeight = extents.view.height / (float)contentRect.Height();
    auto origin = contentRect.TopLeft();
    return {((float)(mouseEvent.x - origin.x) + mouseEvent.subCellX) * cellWidth,
            ((float)(mouseEvent.y - origin.y) + mouseEvent.subCellY) * cellHeight};
}

void GraphView::DrawViewContents() {
    auto &dc = window->GetContentDC();
    auto theme = Editor::Instance().GetTheme();
    auto &contentColors = theme->GetContentColors();
    dc.SetColor(contentColors["foreground"], contentColors["background"]);
    dc.Clear();

    auto current = Drawing();
    if (current == nullptr) {
        DrawCells(dc, {U"Can't draw this file: " + UnicodeHelper::utf8to32(problem), U"Text (Alt+R) shows it"});
        return;
    }
    if (dc.PixelExtent().IsEmpty()) {
        DrawCells(dc, {Describe(*current), U"This screen draws no pixels - Text (Alt+R) shows the SVG"});
        return;
    }
    auto extents = CurrentExtents();
    Mapping mapping;
    mapping.density = Density();
    mapping.placement = ImageViewport::Place(extents.drawing, extents.view, zoom, centre);
    if (mapping.placement.dst.IsEmpty()) {
        return;
    }
    DrawShapes(dc, *current, mapping);
}

// In paint order; a shape wholly outside the view is skipped
void GraphView::DrawShapes(const DrawContext &dc, const SvgDocument &current, const Mapping &mapping) {
    auto view = dc.PixelExtent();
    PixelRect viewRect = {0.0f, 0.0f, view.width, view.height};
    for (auto &shape : current.Shapes()) {
        auto bounds = mapping.ToScreen(shape.bounds);
        // A line's bounds can be flat - grow them by a pixel so a straight edge isn't skipped
        PixelRect padded = {bounds.x - 1.0f, bounds.y - 1.0f, bounds.width + 2.0f, bounds.height + 2.0f};
        if (padded.Intersect(viewRect).IsEmpty()) {
            continue;
        }
        switch (shape.kind) {
            case SvgDocument::kShape::kArea:
                DrawArea(dc, shape, mapping);
                break;
            case SvgDocument::kShape::kLines:
                DrawRuns(dc, shape, mapping, false);
                break;
            case SvgDocument::kShape::kText:
                DrawTextShape(dc, shape, mapping);
                break;
        }
    }
}

// Filled as a convex polygon per outline (what Graphviz writes: boxes, rounded boxes, arrowheads, diamonds), then its
// outline stroked
void GraphView::DrawArea(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping) {
    if (shape.fill.isSet) {
        for (auto &run : shape.runs) {
            if (run.size() < 3) {
                continue;
            }
            std::vector<PixelPoint> corners;
            corners.reserve(run.size());
            for (auto &point : run) {
                corners.push_back(mapping.ToScreen(point));
            }
            dc.FillConvexPolygonPixels(corners, shape.fill.colour);
        }
    }
    DrawRuns(dc, shape, mapping, true);
}

void GraphView::DrawRuns(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, bool isClosed) {
    if (!shape.stroke.isSet) {
        return;
    }
    auto width = std::max(1.0f, mapping.ToScreenLength(shape.strokeWidth));
    std::vector<float> pattern;
    float patternLength = 0.0f;
    for (auto dash : shape.dashes) {
        pattern.push_back(mapping.ToScreenLength(dash));
        patternLength += pattern.back();
    }
    // A pattern too fine to see draws solid
    if (patternLength < 3.0f) {
        pattern.clear();
    }
    std::vector<std::pair<PixelPoint, PixelPoint>> segments;
    for (auto &run : shape.runs) {
        if (run.size() < 2) {
            continue;
        }
        float phase = 0.0f;
        auto count = isClosed ? run.size() : run.size() - 1;
        for (size_t i = 0; i < count; i++) {
            auto a = mapping.ToScreen(run[i]);
            auto b = mapping.ToScreen(run[(i + 1) % run.size()]);
            if (pattern.empty()) {
                dc.DrawLinePixels(a, b, shape.stroke.colour, width);
                continue;
            }
            segments.clear();
            phase = DashSegment(a, b, pattern, phase, segments);
            for (auto &[from, to] : segments) {
                dc.DrawLinePixels(from, to, shape.stroke.colour, width);
            }
        }
    }
}

// At the drawing's size, scaled - shrunk to its room (its cell, the next run on its line) when this face is wider than
// the one the layout measured
void GraphView::DrawTextShape(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping) {
    if (shape.text.empty() || !shape.fill.isSet) {
        return;
    }
    auto height = mapping.ToScreenLength(shape.fontSize);
    if (height < kMinTextPixels) {
        return;
    }
    auto measured = dc.MeasureSizedTextPixels(shape.text, height).width;
    if (std::isfinite(shape.room)) {
        auto available = mapping.ToScreenLength(shape.room) - mapping.ToScreenLength(1.0f);
        auto fitted = FitTextHeight(height, measured, available);
        if (fitted < height) {
            height = fitted;
            measured = dc.MeasureSizedTextPixels(shape.text, height).width;
        }
    }
    // Shrunk below kMinTextPixels it is still drawn - the backend's smallest size is the floor; too small at this zoom
    // is judged on its own size, above
    auto start = mapping.ToScreen(shape.position);
    if (shape.anchor == SvgDocument::kAnchor::kMiddle) {
        start.x -= measured / 2.0f;
    } else if (shape.anchor == SvgDocument::kAnchor::kEnd) {
        start.x -= measured;
    }
    dc.DrawSizedTextPixels(start, shape.text, shape.fill.colour, height);
    // Bold: drawn again a little to the right - the face has no bold of its own here
    if (shape.isBold) {
        dc.DrawSizedTextPixels({start.x + std::max(1.0f, height / 18.0f), start.y}, shape.text, shape.fill.colour, height);
    }
}

void GraphView::DrawCells(const DrawContext &dc, const std::vector<std::u32string> &lines) {
    int y = 1;
    for (auto &line : lines) {
        dc.DrawStringAt(2, y, line);
        y++;
    }
}

float GraphView::FitTextHeight(float height, float measured, float available) {
    if ((measured <= available) || (measured <= 0.0f)) {
        return height;
    }
    if (available <= 0.0f) {
        return 0.0f;
    }
    return height * available / measured;
}

float GraphView::DashSegment(const PixelPoint &a, const PixelPoint &b, const std::vector<float> &pattern, float phase,
                             std::vector<std::pair<PixelPoint, PixelPoint>> &out) {
    float total = 0.0f;
    for (auto length : pattern) {
        total += length;
    }
    auto length = std::hypot(b.x - a.x, b.y - a.y);
    if ((total <= 0.0f) || (length <= 0.0f)) {
        return phase;
    }
    auto dx = (b.x - a.x) / length;
    auto dy = (b.y - a.y) / length;
    // Where in the pattern 'phase' is: the dash / gap index and how far into it
    phase = std::fmod(std::max(phase, 0.0f), total);
    size_t index = 0;
    auto into = phase;
    while (into >= pattern[index]) {
        into -= pattern[index];
        index = (index + 1) % pattern.size();
    }
    float done = 0.0f;
    while (done < length) {
        auto step = std::min(pattern[index] - into, length - done);
        if (index % 2 == 0) {
            out.push_back({{a.x + dx * done, a.y + dy * done}, {a.x + dx * (done + step), a.y + dy * (done + step)}});
        }
        done += step;
        into += step;
        if (into >= pattern[index]) {
            into = 0.0f;
            index = (index + 1) % pattern.size();
        }
    }
    return std::fmod(phase + length, total);
}

std::u32string GraphView::Describe(const SvgDocument &current) {
    char buf[96];
    bool isGraph = false;
    size_t types = 0;
    for (auto &group : current.Groups()) {
        if (group.HasClass("goatedit-graph")) {
            isGraph = true;
        }
        if (group.HasClass("type")) {
            types++;
        }
    }
    if (isGraph) {
        snprintf(buf, sizeof(buf), "graph \xc2\xb7 %zu types", types);
    } else if (current.UnsupportedCount() > 0) {
        snprintf(buf, sizeof(buf), "SVG \xc2\xb7 %zu elements not drawn", current.UnsupportedCount());
    } else {
        snprintf(buf, sizeof(buf), "SVG %.0fx%.0f", current.Size().width, current.Size().height);
    }
    return UnicodeHelper::utf8to32(buf);
}

std::pair<std::u32string, std::u32string> GraphView::GetStatusBarInfo() {
    std::u32string statusCenter;
    std::u32string statusRight;
    auto node = Editor::Instance().GetWorkspaceNodeForActiveDocument();
    if (node == nullptr) {
        return {statusCenter, statusRight};
    }
    statusCenter = node->GetDisplayNameU32();
    auto current = Drawing();
    if (current == nullptr) {
        statusCenter += U" | not drawn: " + UnicodeHelper::utf8to32(problem);
        return {statusCenter, statusRight};
    }
    statusCenter += U" | " + Describe(*current);
    auto extents = CurrentExtents();
    if (!extents.IsEmpty()) {
        auto scale = ImageViewport::ScaleOf(extents.drawing, extents.view, zoom);
        char buf[32];
        snprintf(buf, sizeof(buf), "%d%%%s", (int)std::lround(scale * 100.0f), ImageViewport::IsFit(zoom) ? " (fit)" : "");
        statusRight = UnicodeHelper::utf8to32(buf);
    }
    return {statusCenter, statusRight};
}
