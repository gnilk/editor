//
// GraphView - see GraphView.h
//
#include <algorithm>
#include <cmath>
#include <cstdio>

#include <fmt/format.h>

#include "GraphView.h"
#include "Core/ActionHelper.h"
#include "Core/Config/Config.h"
#include "Core/Editor.h"
#include "Core/Editor/Modals/CommitListModal.h"
#include "Core/UI/Views/RootView.h"
#include "Core/RuntimeConfig.h"
#include "Core/Runloop.h"
#include "Core/UI/Graphics/DrawContext.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;

// The config.yml section for this view; its keymap (graphview_keymap) is the image view's keys and the clicks that open
static const std::string cfgSectionName = "graphview";

namespace {
    // What an update added: the flash, its outline, the dot left after it
    const ColorRGBA kFreshFill = ColorRGBA::FromRGBA(1.0f, 0.80f, 0.20f, 1.0f);
    const ColorRGBA kFreshStroke = ColorRGBA::FromRGBA(0.95f, 0.55f, 0.0f, 1.0f);
    const ColorRGBA kFreshMarker = ColorRGBA::FromRGBA(0.95f, 0.55f, 0.0f, 1.0f);

    // 'from' at weight 1, 'to' at 0
    ColorRGBA Mixed(const ColorRGBA &from, const ColorRGBA &to, float weight) {
        return ColorRGBA::FromRGBA(from.R() * weight + to.R() * (1.0f - weight), from.G() * weight + to.G() * (1.0f - weight),
                                   from.B() * weight + to.B() * (1.0f - weight), to.A());
    }

    // A filled dot of 'radius' screen pixels
    void FillDot(const DrawContext &dc, const PixelPoint &centre, float radius, const ColorRGBA &colour) {
        static constexpr int kCorners = 12;
        std::vector<PixelPoint> corners;
        for (int i = 0; i < kCorners; i++) {
            auto angle = (float)i * 6.2831853f / (float)kCorners;
            corners.push_back({centre.x + radius * std::cos(angle), centre.y + radius * std::sin(angle)});
        }
        dc.FillConvexPolygonPixels(corners, colour);
    }

    // Dimmed: towards white, the drawing's own background - no blending needed
    ColorRGBA Faded(const ColorRGBA &colour, float alpha) {
        if (alpha >= 1.0f) {
            return colour;
        }
        return ColorRGBA::FromRGBA(colour.R() + (1.0f - colour.R()) * (1.0f - alpha), colour.G() + (1.0f - colour.G()) * (1.0f - alpha),
                                   colour.B() + (1.0f - colour.B()) * (1.0f - alpha), colour.A());
    }
}

std::string GraphView::KeymapName() const {
    return Config::Instance()[cfgSectionName].GetStr("keymap", "graphview_keymap");
}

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
        prepared = nullptr;
        ClearHover();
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
        Editor::Instance().SetViewKeyMapping(KeymapName());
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
    if (kpAction.action == kAction::kActionOpenPlaceAtClick) {
        OpenLinkAt(pressPoint);
        return true;
    }
    if (OnGraphAction(kpAction.action)) {
        return true;
    }
    if (OnZoomAction(kpAction.action) || OnPanAction(kpAction)) {
        return true;
    }
    return ViewBase::OnAction(kpAction);
}

bool GraphView::OnGraphAction(kAction action) {
    switch (action) {
        case kAction::kActionGraphFocus:
            FocusOnHovered();
            return true;
        case kAction::kActionGraphBack:
            GoBack();
            return true;
        case kAction::kActionGraphMoreContext:
            ChangeSteps(1);
            return true;
        case kAction::kActionGraphLessContext:
            ChangeSteps(-1);
            return true;
        case kAction::kActionGraphLive:
            ToggleLive();
            return true;
        case kAction::kActionGraphCommits:
            ShowCommits();
            return true;
        case kAction::kActionGraphNextCommit:
            StepCommit(1);
            return true;
        case kAction::kActionGraphPreviousCommit:
            StepCommit(-1);
            return true;
        case kAction::kActionGraphCommitAlone:
            ToggleCommitAlone();
            return true;
        default:
            return false;
    }
}

// The box under the pointer, at the steps of the focus this graph already has (one when it has none)
void GraphView::FocusOnHovered() {
    auto current = Drawing();
    if ((current == nullptr) || !highlight.IsActive() || (highlight.node >= (int)current->Groups().size())) {
        Editor::Instance().ShowStatusMessage(U"Focus: point at a box, then Enter");
        return;
    }
    auto &node = current->Groups()[highlight.node].title;
    auto place = (document != nullptr) ? Editor::Instance().GetToolRun().FocusOf(document->GetPath()) : std::nullopt;
    RunFocus(node, place.has_value() ? place->steps : 1);
}

void GraphView::ChangeSteps(int delta) {
    auto place = (document != nullptr) ? Editor::Instance().GetToolRun().FocusOf(document->GetPath()) : std::nullopt;
    if (!place.has_value()) {
        Editor::Instance().ShowStatusMessage(U"Not a focus - Enter on a box first");
        return;
    }
    auto steps = std::max(1, place->steps + delta);
    if (steps == place->steps) {
        Editor::Instance().ShowStatusMessage(U"One step around it is the least");
        return;
    }
    RunFocus(place->node, steps);
}

// The tool runs again; this graph goes on the back stack once it has started - its output opens when it is done
void GraphView::RunFocus(const std::string &node, int steps) {
    if (document == nullptr) {
        return;
    }
    std::string message;
    if (Editor::Instance().GetToolRun().Focus(document->GetPath(), node, steps, message)) {
        backStack.push_back(document->GetPath());
    }
    Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32(message));
}

void GraphView::ToggleLive() {
    if (document == nullptr) {
        return;
    }
    auto &toolRun = Editor::Instance().GetToolRun();
    auto &path = document->GetPath();
    // Changes come from the folder monitor - a launch with a file, not a folder, watches none
    auto workspace = Editor::Instance().GetWorkspace();
    bool isWatching = false;
    if (workspace != nullptr) {
        for (auto &root : workspace->GetProjectRoots()) {
            isWatching = isWatching || root->HasFolderMonitor();
        }
    }
    if (toolRun.IsLive(path)) {
        toolRun.SetLive(path, false);
        Editor::Instance().ShowStatusMessage(U"Live off");
    } else if (!isWatching) {
        Editor::Instance().ShowStatusMessage(U"Can't follow - no folder is watched (open the project folder: goatedit <folder>)");
    } else if (toolRun.SetLive(path, true)) {
        Editor::Instance().ShowStatusMessage(U"Live: the graph runs again when the code changes (L stops it)");
    } else {
        Editor::Instance().ShowStatusMessage(U"Can't follow - this editor didn't run what wrote it (.run it again)");
    }
    InvalidateView();
}

void GraphView::GoBack() {
    while (!backStack.empty()) {
        auto path = backStack.back();
        backStack.pop_back();
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error) && ActionHelper::JumpTo(path.string(), 0, 0)) {
            return;
        }
    }
    Editor::Instance().ShowStatusMessage(U"Nothing to go back to");
}

// The commits of the range this graph is in: the run's own when it draws one commit, else git's list of the commits
// between the drawing's base and head (in the background - 'then' runs on the main thread, if the graph is still in front)
void GraphView::WithCommits(RangeDelegate then) {
    static constexpr size_t kMaxCommits = 500;
    if (document == nullptr) {
        return;
    }
    auto &editor = Editor::Instance();
    auto &toolRun = editor.GetToolRun();
    auto path = document->GetPath();
    if (auto place = toolRun.CommitOf(path); place.has_value()) {
        then(place->commits, place->index, place->whole);
        return;
    }
    if (!toolRun.CanDrawCommit(path)) {
        editor.ShowStatusMessage(U"No commits - this graph isn't from a .run whose recipe draws one (.run featurediff, .run graphdiff)");
        return;
    }
    auto current = Drawing();
    std::string base, head;
    if ((current == nullptr) || !CommitsOf(*current, base, head)) {
        editor.ShowStatusMessage(U"No commits - the graph doesn't name its base (an older tool; run it again)");
        return;
    }
    auto shown = document;
    GitRevision::Range(editor.GetProjectRootPath(), base, head.empty() ? "HEAD" : head, kMaxCommits,
                       [this, shown, base, path, then](const std::vector<GitRevision::Commit> &commits, const std::string &error) {
        Runloop::PostMessage(0x00, [this, shown, base, path, then, commits, error](uint32_t) {
            auto &app = Editor::Instance();
            if ((app.GetActiveDocument() != shown) || (document != shown)) {
                return;
            }
            if (!error.empty() || commits.empty()) {
                app.ShowStatusMessage(error.empty() ? U"No commits since " + UnicodeHelper::utf8to32(base.substr(0, 7)) +
                                                         U" - the changes are in the work tree" : UnicodeHelper::utf8to32(error));
                return;
            }
            then(commits, -1, path);
        });
    });
}

void GraphView::ShowCommits() {
    isCommitAlone = IsCommitAloneShown();
    WithCommits([this](const std::vector<GitRevision::Commit> &commits, int current, const std::filesystem::path &whole) {
        if (!RuntimeConfig::Instance().HasRootView()) {
            return;
        }
        auto count = std::to_string(commits.size()) + ((commits.size() == 1) ? " commit" : " commits");
        auto modal = std::make_unique<CommitListModal>("Commits since the base", UnicodeHelper::utf8to32("all of them  (" + count + ")"),
                                                       commits, current, [this, commits, whole](int idxCommit) {
            if (idxCommit < 0) {
                OpenWhole(whole);
            } else {
                DrawCommitAt(commits, idxCommit);
            }
        });
        auto commitList = modal.get();
        RuntimeConfig::Instance().GetRootViewAs<RootView>()->ShowModal(std::move(modal));
        commitList->SetQuery(U"");
    });
}

// +1 the commit after the one drawn (newer), -1 the one before; the commits are newest first
void GraphView::StepCommit(int delta) {
    isCommitAlone = IsCommitAloneShown();
    WithCommits([this, delta](const std::vector<GitRevision::Commit> &commits, int current, const std::filesystem::path &whole) {
        auto count = (int)commits.size();
        auto target = (current < 0) ? ((delta > 0) ? count - 1 : 0) : current - delta;
        if (target < 0) {
            OpenWhole(whole);
            return;
        }
        if (target >= count) {
            Editor::Instance().ShowStatusMessage(U"The first commit since the base - N goes forward, C lists them");
            return;
        }
        DrawCommitAt(commits, target);
    });
}

// B: the commit drawn, the other way - alone / the range up to it; from the whole range, how N / P / C draw from now on
void GraphView::ToggleCommitAlone() {
    isCommitAlone = !IsCommitAloneShown();
    WithCommits([this](const std::vector<GitRevision::Commit> &commits, int current, const std::filesystem::path &) {
        if (current >= 0) {
            DrawCommitAt(commits, current);
            return;
        }
        Editor::Instance().ShowStatusMessage(isCommitAlone ? U"N / P draw each commit alone (B: the range up to it)"
                                                           : U"N / P draw the range up to each commit (B: the commit alone)");
    });
}

// How the next commit is drawn: as the one in front is, else as B last said (up to it, at first)
bool GraphView::IsCommitAloneShown() const {
    if (document != nullptr) {
        if (auto place = Editor::Instance().GetToolRun().CommitOf(document->GetPath()); place.has_value()) {
            return place->isAlone;
        }
    }
    return isCommitAlone;
}

// The tool runs again up to one commit (or for it alone); this graph goes on the back stack once it has started
void GraphView::DrawCommitAt(const std::vector<GitRevision::Commit> &commits, int index) {
    if (document == nullptr) {
        return;
    }
    std::string message;
    auto path = document->GetPath();
    if (Editor::Instance().GetToolRun().DrawCommit(path, commits, index, isCommitAlone, message)) {
        backStack.push_back(path);
    }
    Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32(message));
}

void GraphView::OpenWhole(const std::filesystem::path &whole) {
    if ((document == nullptr) || (ToolRun::RunKey(document->GetPath()) == ToolRun::RunKey(whole))) {
        Editor::Instance().ShowStatusMessage(U"All of the range is drawn");
        return;
    }
    std::error_code error;
    auto path = document->GetPath();
    if (!std::filesystem::is_regular_file(whole, error) || !ActionHelper::JumpTo(whole.string(), 0, 0)) {
        Editor::Instance().ShowStatusMessage(U"The whole range's graph is gone - .run it again");
        return;
    }
    backStack.push_back(path);
    Editor::Instance().ShowStatusMessage(U"All of the range");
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
            pressPoint = dragFrom;
            // What the click stands for (a double-click / Cmd+click: OpenPlaceAtClick) - the keymap's 'mouse:'
            Editor::Instance().DispatchMouseBinding(KeymapName(), mouseEvent);
            return true;
        case MouseEvent::kMouseEventKind_Hover:
            UpdateHover(PointerInView(mouseEvent));
            return true;
        case MouseEvent::kMouseEventKind_Leave:
            ClearHover();
            return true;
        default:
            return false;
    }
}

void GraphView::OnMouseDrag(const MouseEvent &mouseEvent) {
    if (mouseEvent.kind != MouseEvent::kMouseEventKind_Move) {
        return;
    }
    // The tooltip would stay where the pointer was
    isHovering = false;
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
    auto mapping = CurrentMapping();
    if (mapping.placement.dst.IsEmpty()) {
        return;
    }
    Prepare(*current);
    DrawShapes(dc, *current, mapping);
    if (CurrentFlash() > 0.0f) {
        ScheduleFreshFrame();
    }
    if (isHovering && (hoveredLink >= 0) && (hoveredLink < (int)current->Links().size())) {
        DrawTooltip(dc, current->Links()[hoveredLink].title);
    }
}

GraphView::Mapping GraphView::CurrentMapping() {
    auto extents = CurrentExtents();
    Mapping mapping;
    mapping.density = Density();
    mapping.placement = ImageViewport::Place(extents.drawing, extents.view, zoom, centre);
    return mapping;
}

// Each shape's node / edge, each node's title - once per drawing; a new drawing forgets the hover's indices
void GraphView::Prepare(const SvgDocument &current) {
    if (prepared == &current) {
        return;
    }
    prepared = &current;
    // One pass: a node's title is its first text (TitleOf, without walking the shapes per node)
    shapeOwners.clear();
    nodeTitles.assign(current.Groups().size(), -1);
    auto &shapes = current.Shapes();
    for (size_t i = 0; i < shapes.size(); i++) {
        auto owner = OwnerOf(current, shapes[i]);
        shapeOwners.push_back(owner);
        if ((owner >= 0) && (nodeTitles[owner] < 0) && (shapes[i].kind == SvgDocument::kShape::kText) &&
            !shapes[i].text.empty() && current.Groups()[owner].HasClass("node")) {
            nodeTitles[owner] = (int)i;
        }
    }
    if (highlight.IsActive() && (highlight.isLit.size() != current.Groups().size())) {
        highlight = {};
        hoveredLink = -1;
    }
    NoteUpdate(current);
    MarkFresh(current);
}

// A drawing of the same file again: what it added starts to flash - an update that adds nothing keeps the last marks
void GraphView::NoteUpdate(const SvgDocument &current) {
    auto keys = KeysOf(current);
    if ((keysDocument == document.get()) && !previousKeys.nodes.empty()) {
        auto added = FreshIn(previousKeys, keys);
        if (!added.IsEmpty()) {
            fresh = std::move(added);
            freshSince = std::chrono::steady_clock::now();
        }
    } else {
        fresh = {};
    }
    keysDocument = document.get();
    previousKeys = std::move(keys);
}

// The new things by name -> by index in this drawing
void GraphView::MarkFresh(const SvgDocument &current) {
    auto &groups = current.Groups();
    freshGroups.assign(groups.size(), false);
    freshTexts.assign(current.Shapes().size(), false);
    if (fresh.IsEmpty()) {
        return;
    }
    for (size_t i = 0; i < groups.size(); i++) {
        if (groups[i].HasClass("node")) {
            freshGroups[i] = fresh.nodes.contains(groups[i].title);
        } else if (groups[i].HasClass("edge")) {
            freshGroups[i] = fresh.edges.contains(groups[i].title);
        }
    }
    auto &shapes = current.Shapes();
    for (size_t i = 0; i < shapes.size(); i++) {
        auto owner = (i < shapeOwners.size()) ? shapeOwners[i] : -1;
        if ((shapes[i].kind != SvgDocument::kShape::kText) || (owner < 0) || !groups[owner].HasClass("node")) {
            continue;
        }
        auto itRows = fresh.rows.find(groups[owner].title);
        freshTexts[i] = (itRows != fresh.rows.end()) && itRows->second.contains(shapes[i].text);
    }
}

float GraphView::CurrentFlash() const {
    if (fresh.IsEmpty()) {
        return 0.0f;
    }
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - freshSince);
    return FlashAt(elapsed.count());
}

float GraphView::FlashAt(int64_t elapsedMs) {
    static constexpr float kHold = 0.15f;      // of kFreshFlashMs at full strength, then the fade
    auto t = (float)elapsedMs / (float)kFreshFlashMs;
    if ((t < 0.0f) || (t >= 1.0f)) {
        return 0.0f;
    }
    if (t < kHold) {
        return 1.0f;
    }
    auto left = 1.0f - (t - kHold) / (1.0f - kHold);
    return left * left;
}

// One more frame of the flash: the timer waits after it fires until it is restarted, so it stops with the flash
void GraphView::ScheduleFreshFrame() {
    if (freshTimer == nullptr) {
        freshTimer = Timer::Create(Timer::DurationMS(kFreshFrameMs), []() {
            Runloop::PostMessage(0x00, [](uint32_t) {
                Editor::Instance().TriggerUIRedraw();
            });
        });
        return;
    }
    freshTimer->Restart();
}

// In paint order; a shape wholly outside the view is skipped
void GraphView::DrawShapes(const DrawContext &dc, const SvgDocument &current, const Mapping &mapping) {
    auto view = dc.PixelExtent();
    PixelRect viewRect = {0.0f, 0.0f, view.width, view.height};
    auto readable = kReadableTextPixels * mapping.density;
    auto &shapes = current.Shapes();
    // A box zoomed out to its name alone: drawn after everything, so its rows' cells don't cover it
    std::vector<std::pair<size_t, int>> names;
    auto flash = CurrentFlash();
    for (size_t i = 0; i < shapes.size(); i++) {
        auto &shape = shapes[i];
        auto bounds = mapping.ToScreen(shape.bounds);
        // A line's bounds can be flat - grow them by a pixel so a straight edge isn't skipped
        PixelRect padded = {bounds.x - 1.0f, bounds.y - 1.0f, bounds.width + 2.0f, bounds.height + 2.0f};
        if (padded.Intersect(viewRect).IsEmpty()) {
            continue;
        }
        auto owner = (i < shapeOwners.size()) ? shapeOwners[i] : -1;
        bool isDimmed = highlight.IsActive() && (owner >= 0) && !highlight.isLit[owner];
        bool isLitEdge = highlight.IsActive() && (owner >= 0) && (owner != highlight.node) && highlight.isLit[owner] &&
                         current.Groups()[owner].HasClass("edge");
        auto alpha = isDimmed ? kDimAlpha : 1.0f;
        auto widthFactor = isLitEdge ? 2.0f : 1.0f;
        // New with the last update: its colours from the flash's towards its own, an edge thicker meanwhile
        bool isFlashing = (flash > 0.0f) && (owner >= 0) && (owner < (int)freshGroups.size()) && freshGroups[owner] &&
                          (shape.kind != SvgDocument::kShape::kText);
        SvgDocument::Shape flashed;
        if (isFlashing) {
            flashed = shape;
            flashed.fill.colour = Mixed(kFreshFill, shape.fill.colour, flash);
            flashed.stroke.colour = Mixed(kFreshStroke, shape.stroke.colour, flash);
            widthFactor *= 1.0f + 1.5f * flash;
        }
        auto &drawn = isFlashing ? flashed : shape;
        switch (shape.kind) {
            case SvgDocument::kShape::kArea:
                DrawArea(dc, drawn, mapping, alpha, widthFactor);
                break;
            case SvgDocument::kShape::kLines:
                DrawRuns(dc, drawn, mapping, false, alpha, widthFactor);
                break;
            case SvgDocument::kShape::kText: {
                // Zoomed out past reading a box's title: the box shows its name alone, as large as reads
                bool isNode = (owner >= 0) && (owner < (int)nodeTitles.size()) && (nodeTitles[owner] >= 0);
                if (isNode && (mapping.ToScreenLength(shapes[nodeTitles[owner]].fontSize) < readable)) {
                    if ((int)i == nodeTitles[owner]) {
                        names.push_back({i, owner});
                    }
                    break;
                }
                if ((flash > 0.0f) && isNode && (i < freshTexts.size()) && freshTexts[i]) {
                    DrawFreshRow(dc, current, shape, owner, mapping, flash);
                }
                DrawTextShape(dc, shape, mapping, alpha);
                break;
            }
        }
    }
    for (auto &[index, owner] : names) {
        bool isDimmed = highlight.IsActive() && !highlight.isLit[owner];
        DrawNodeName(dc, current, shapes[index], owner, mapping, isDimmed ? kDimAlpha : 1.0f);
    }
    DrawFreshMarkers(dc, current, mapping);
}

// A new row in a box that was there: a strip across the box behind its text
void GraphView::DrawFreshRow(const DrawContext &dc, const SvgDocument &current, const SvgDocument::Shape &text, int node,
                             const Mapping &mapping, float flash) {
    auto &group = current.Groups()[node];
    if (!group.hasOutline) {
        return;
    }
    PixelRect strip = {group.outline.x + 1.0f, text.bounds.y - 1.0f, group.outline.width - 2.0f, text.bounds.height + 2.0f};
    auto rect = mapping.ToScreen(strip);
    std::vector<PixelPoint> corners = {{rect.x, rect.y}, {rect.x + rect.width, rect.y},
                                       {rect.x + rect.width, rect.y + rect.height}, {rect.x, rect.y + rect.height}};
    // Towards the box's own fill (its first filled area), so the strip is gone when the flash is
    auto base = ColorRGBA::FromRGBA(1.0f, 1.0f, 1.0f, 1.0f);
    auto &shapes = current.Shapes();
    for (size_t i = 0; (i < shapes.size()) && (i < shapeOwners.size()); i++) {
        if ((shapeOwners[i] == node) && (shapes[i].kind == SvgDocument::kShape::kArea) && shapes[i].fill.isSet) {
            base = shapes[i].fill.colour;
            break;
        }
    }
    dc.FillConvexPolygonPixels(corners, Mixed(kFreshFill, base, flash));
}

// What the last update added keeps a dot until an update adds something else: a box at its top right corner, a row
// just outside its box's left edge (not over the text) - a row only where the rows are drawn
void GraphView::DrawFreshMarkers(const DrawContext &dc, const SvgDocument &current, const Mapping &mapping) {
    if (fresh.IsEmpty()) {
        return;
    }
    auto radius = std::max(2.5f, 3.0f * mapping.density);
    auto &groups = current.Groups();
    for (size_t i = 0; (i < groups.size()) && (i < freshGroups.size()); i++) {
        if (!freshGroups[i] || !groups[i].HasClass("node") || !groups[i].hasOutline) {
            continue;
        }
        auto box = mapping.ToScreen(groups[i].outline);
        FillDot(dc, {box.x + box.width - radius * 2.2f, box.y + radius * 2.2f}, radius, kFreshMarker);
    }
    auto readable = kReadableTextPixels * mapping.density;
    auto &shapes = current.Shapes();
    for (size_t i = 0; (i < shapes.size()) && (i < freshTexts.size()); i++) {
        auto owner = (i < shapeOwners.size()) ? shapeOwners[i] : -1;
        if (!freshTexts[i] || (owner < 0) || !groups[owner].hasOutline) {
            continue;
        }
        if ((nodeTitles[owner] >= 0) && (mapping.ToScreenLength(shapes[nodeTitles[owner]].fontSize) < readable)) {
            continue;
        }
        auto box = mapping.ToScreen(groups[owner].outline);
        auto row = mapping.ToScreen(shapes[i].bounds);
        FillDot(dc, {box.x - radius * 1.8f, row.y + row.height / 2.0f}, radius, kFreshMarker);
    }
}

// The name centred in its box at a readable size - smaller if the box is narrow, not drawn when that is too small
void GraphView::DrawNodeName(const DrawContext &dc, const SvgDocument &current, const SvgDocument::Shape &title, int node,
                             const Mapping &mapping, float alpha) {
    if (title.text.empty() || !title.fill.isSet) {
        return;
    }
    auto box = mapping.ToScreen(current.Groups()[node].outline);
    auto height = kReadableTextPixels * mapping.density;
    auto measured = dc.MeasureSizedTextPixels(title.text, height).width;
    height = FitTextHeight(height, measured, box.width * 0.92f);
    if (height < kMinTextPixels) {
        return;
    }
    auto size = dc.MeasureSizedTextPixels(title.text, height);
    PixelPoint start = {box.x + (box.width - size.width) / 2.0f, box.y + box.height / 2.0f + height * 0.35f};
    dc.DrawSizedTextPixels(start, title.text, Faded(title.fill.colour, alpha), height);
}

// A box with the link's tooltip, a line per '\n', next to the pointer and inside the view
void GraphView::DrawTooltip(const DrawContext &dc, const std::string &text) {
    if (text.empty()) {
        return;
    }
    std::vector<std::u32string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        auto end = text.find('\n', start);
        lines.push_back(UnicodeHelper::utf8to32(text.substr(start, (end == std::string::npos) ? std::string::npos : end - start)));
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    auto density = Density();
    auto height = kTooltipTextPixels * density;
    float width = 0.0f;
    float lineHeight = height;
    for (auto &line : lines) {
        auto size = dc.MeasureSizedTextPixels(line, height);
        width = std::max(width, size.width);
        lineHeight = std::max(lineHeight, size.height);
    }
    auto pad = 6.0f * density;
    PixelRect box = {hoverPoint.x + 14.0f * density, hoverPoint.y + 18.0f * density, width + 2.0f * pad,
                     lineHeight * (float)lines.size() + 2.0f * pad};
    auto view = dc.PixelExtent();
    if (box.Right() > view.width) {
        box.x = std::max(0.0f, view.width - box.width);
    }
    if (box.Bottom() > view.height) {
        box.y = std::max(0.0f, hoverPoint.y - box.height - 6.0f * density);
    }
    auto border = ColorRGBA::FromRGBA(110, 110, 110, 255);
    dc.FillRectPixels(box, border);
    dc.FillRectPixels({box.x + density, box.y + density, box.width - 2.0f * density, box.height - 2.0f * density},
                      ColorRGBA::FromRGBA(255, 251, 230, 255));
    // A line that starts '+ ' / '- ' is one added / removed (a changed body's lines, #116) - the rows' green and red
    auto ink = ColorRGBA::FromRGBA(30, 30, 30, 255);
    auto added = ColorRGBA::FromRGBA(0x2e, 0x7d, 0x32, 255);
    auto removed = ColorRGBA::FromRGBA(0xc6, 0x28, 0x28, 255);
    for (size_t i = 0; i < lines.size(); i++) {
        auto &line = lines[i];
        auto isMarked = (line.size() >= 2) && (line[1] == U' ');
        auto colour = (isMarked && (line[0] == U'+')) ? added : (isMarked && (line[0] == U'-')) ? removed : ink;
        dc.DrawSizedTextPixels({box.x + pad, box.y + pad + lineHeight * (float)i + height * 0.8f}, line, colour, height);
    }
}

// The innermost link under the press: the file and line it names, opened
void GraphView::OpenLinkAt(const PixelPoint &viewPoint) {
    auto current = Drawing();
    if (current == nullptr) {
        return;
    }
    auto mapping = CurrentMapping();
    auto point = mapping.ToDrawing(viewPoint);
    auto link = current->LinkAt(point, HitTolerance(mapping));
    if (link < 0) {
        return;
    }
    std::string path;
    size_t line = 0;
    if (!ParseLink(current->Links()[link].href, path, line)) {
        return;
    }
    auto base = (document != nullptr) ? document->GetPath().parent_path() : std::filesystem::path();
    auto resolved = ResolveLink(path, Editor::Instance().GetProjectRootPath(), base);
    if (resolved.empty()) {
        Editor::Instance().ShowStatusMessage(UnicodeHelper::utf8to32(path + " not found"));
        return;
    }
    // The tools count from 1, the editor from 0
    ActionHelper::JumpTo(resolved, (line > 0) ? (uint32_t)(line - 1) : 0, 0);
}

// The box under the pointer lights what it is joined to; the link under it shows its tooltip - drawn again only on a change
void GraphView::UpdateHover(const PixelPoint &viewPoint) {
    auto current = Drawing();
    if (current == nullptr) {
        ClearHover();
        return;
    }
    Prepare(*current);
    auto mapping = CurrentMapping();
    auto point = mapping.ToDrawing(viewPoint);
    auto link = current->LinkAt(point, HitTolerance(mapping));
    auto node = current->GroupAt(point, "node");
    bool isChanged = !isHovering || (link != hoveredLink) || (node != highlight.node) ||
                     ((link >= 0) && ((viewPoint.x != hoverPoint.x) || (viewPoint.y != hoverPoint.y)));
    isHovering = true;
    hoverPoint = viewPoint;
    hoveredLink = link;
    if (node != highlight.node) {
        highlight = (node >= 0) ? HighlightOf(*current, node) : Highlight();
    }
    if (isChanged) {
        InvalidateView();
    }
}

// A few logical pixels, in the drawing's units at this zoom - a thin edge can be hit
float GraphView::HitTolerance(const Mapping &mapping) {
    auto unit = mapping.ToScreenLength(1.0f);
    return (unit > 0.0f) ? (4.0f * mapping.density) / unit : 2.0f;
}

void GraphView::ClearHover() {
    bool wasShown = isHovering || highlight.IsActive();
    isHovering = false;
    hoveredLink = -1;
    highlight = {};
    if (wasShown && (window != nullptr)) {
        InvalidateView();
    }
}

// Filled as a convex polygon per outline (what Graphviz writes: boxes, rounded boxes, arrowheads, diamonds), then its
// outline stroked
void GraphView::DrawArea(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, float alpha, float widthFactor) {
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
            dc.FillConvexPolygonPixels(corners, Faded(shape.fill.colour, alpha));
        }
    }
    DrawRuns(dc, shape, mapping, true, alpha, widthFactor);
}

void GraphView::DrawRuns(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, bool isClosed, float alpha,
                         float widthFactor) {
    if (!shape.stroke.isSet) {
        return;
    }
    auto colour = Faded(shape.stroke.colour, alpha);
    auto width = std::max(1.0f, mapping.ToScreenLength(shape.strokeWidth)) * widthFactor;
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
                dc.DrawLinePixels(a, b, colour, width);
                continue;
            }
            segments.clear();
            phase = DashSegment(a, b, pattern, phase, segments);
            for (auto &[from, to] : segments) {
                dc.DrawLinePixels(from, to, colour, width);
            }
        }
    }
}

// At the drawing's size, scaled - shrunk to its room (its cell, the next run on its line) when this face is wider than
// the one the layout measured
void GraphView::DrawTextShape(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, float alpha) {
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
    auto colour = Faded(shape.fill.colour, alpha);
    dc.DrawSizedTextPixels(start, shape.text, colour, height);
    // Bold: drawn again a little to the right - the face has no bold of its own here
    if (shape.isBold) {
        dc.DrawSizedTextPixels({start.x + std::max(1.0f, height / 18.0f), start.y}, shape.text, colour, height);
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

bool GraphView::CommitsOf(const SvgDocument &drawing, std::string &outBase, std::string &outHead) {
    auto isSha = [](const std::string &text) {
        return (text.size() == 40) && std::all_of(text.begin(), text.end(), [](char ch) {
            return ((ch >= '0') && (ch <= '9')) || ((ch >= 'a') && (ch <= 'f'));
        });
    };
    outBase.clear();
    outHead.clear();
    for (auto &group : drawing.Groups()) {
        if (!group.HasClass("goatedit-graph")) {
            continue;
        }
        for (auto &name : group.classes) {
            if ((name.rfind("base-", 0) == 0) && isSha(name.substr(5))) {
                outBase = name.substr(5);
            } else if ((name.rfind("head-", 0) == 0) && isSha(name.substr(5))) {
                outHead = name.substr(5);
            }
        }
        break;
    }
    return !outBase.empty();
}

bool GraphView::ParseLink(const std::string &href, std::string &path, size_t &line) {
    if (href.empty() || (href.find("://") != std::string::npos) || (href[0] == '#')) {
        return false;
    }
    line = 0;
    auto hash = href.rfind("#L");
    path = href.substr(0, hash);
    if (hash != std::string::npos) {
        line = (size_t)std::strtoul(href.c_str() + hash + 2, nullptr, 10);
    }
    return !path.empty();
}

bool GraphView::EdgeEnds(const std::string &title, std::string &tail, std::string &head) {
    for (auto arrow : {"->", "--"}) {
        auto pos = title.find(arrow);
        if ((pos != std::string::npos) && (pos > 0) && (pos + 2 < title.size())) {
            tail = title.substr(0, pos);
            head = title.substr(pos + 2);
            return true;
        }
    }
    return false;
}

GraphView::Highlight GraphView::HighlightOf(const SvgDocument &current, int node) {
    Highlight highlight;
    auto &groups = current.Groups();
    if ((node < 0) || (node >= (int)groups.size())) {
        return highlight;
    }
    highlight.node = node;
    highlight.isLit.assign(groups.size(), false);
    highlight.isLit[node] = true;
    auto &name = groups[node].title;
    std::vector<std::string> others;
    for (size_t g = 0; g < groups.size(); g++) {
        std::string tail, head;
        if (!groups[g].HasClass("edge") || !EdgeEnds(groups[g].title, tail, head)) {
            continue;
        }
        if ((tail == name) || (head == name)) {
            highlight.isLit[g] = true;
            others.push_back((tail == name) ? head : tail);
        }
    }
    for (size_t g = 0; g < groups.size(); g++) {
        if (groups[g].HasClass("node") && (std::find(others.begin(), others.end(), groups[g].title) != others.end())) {
            highlight.isLit[g] = true;
        }
    }
    return highlight;
}

int GraphView::OwnerOf(const SvgDocument &current, const SvgDocument::Shape &shape) {
    for (int g = shape.group; g >= 0; g = current.Groups()[g].parent) {
        auto &group = current.Groups()[g];
        if (group.HasClass("node") || group.HasClass("edge")) {
            return g;
        }
    }
    return -1;
}

// A box by its Graphviz node name (the <title> Graphviz writes) with every text drawn in it; an edge by its title
GraphView::GraphKeys GraphView::KeysOf(const SvgDocument &drawing) {
    GraphKeys keys;
    auto &groups = drawing.Groups();
    for (auto &group : groups) {
        if (group.title.empty()) {
            continue;
        }
        if (group.HasClass("node")) {
            keys.nodes[group.title];
        } else if (group.HasClass("edge")) {
            keys.edges.insert(group.title);
        }
    }
    for (auto &shape : drawing.Shapes()) {
        if ((shape.kind != SvgDocument::kShape::kText) || shape.text.empty()) {
            continue;
        }
        auto owner = OwnerOf(drawing, shape);
        if ((owner >= 0) && groups[owner].HasClass("node") && !groups[owner].title.empty()) {
            keys.nodes[groups[owner].title].insert(shape.text);
        }
    }
    return keys;
}

GraphView::Fresh GraphView::FreshIn(const GraphKeys &before, const GraphKeys &now) {
    Fresh added;
    bool isShared = false;
    for (auto &[name, texts] : now.nodes) {
        auto itBefore = before.nodes.find(name);
        if (itBefore == before.nodes.end()) {
            added.nodes.insert(name);
            continue;
        }
        isShared = true;
        for (auto &text : texts) {
            if (!itBefore->second.contains(text)) {
                added.rows[name].insert(text);
            }
        }
    }
    if (!isShared) {
        return {};
    }
    for (auto &edge : now.edges) {
        if (!before.edges.contains(edge)) {
            added.edges.insert(edge);
        }
    }
    return added;
}

int GraphView::TitleOf(const SvgDocument &current, int node) {
    auto &shapes = current.Shapes();
    for (size_t i = 0; i < shapes.size(); i++) {
        if ((shapes[i].kind == SvgDocument::kShape::kText) && !shapes[i].text.empty() && (OwnerOf(current, shapes[i]) == node)) {
            return (int)i;
        }
    }
    return -1;
}

std::string GraphView::ResolveLink(const std::string &path, const std::filesystem::path &root, const std::filesystem::path &base) {
    std::error_code error;
    std::filesystem::path link(path);
    if (link.is_absolute()) {
        return std::filesystem::is_regular_file(link, error) ? link.string() : std::string();
    }
    for (auto &folder : {root, base}) {
        if (folder.empty()) {
            continue;
        }
        auto candidate = folder / link;
        if (std::filesystem::is_regular_file(candidate, error)) {
            return candidate.lexically_normal().string();
        }
    }
    return {};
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
    if (document != nullptr) {
        if (auto place = Editor::Instance().GetToolRun().CommitOf(document->GetPath()); place.has_value() && (place->index >= 0) &&
            ((size_t)place->index < place->commits.size())) {
            auto &commit = place->commits[(size_t)place->index];
            statusCenter += UnicodeHelper::utf8to32(fmt::format(" | {}commit {}/{}{} {} {}", place->isAlone ? "" : "up to ",
                                                                place->commits.size() - (size_t)place->index, place->commits.size(),
                                                                place->isAlone ? " alone" : "", commit.shortSha, commit.subject));
        }
    }
    if ((document != nullptr) && Editor::Instance().GetToolRun().IsLive(document->GetPath())) {
        statusRight = U"live \u00b7 " + statusRight;
    }
    return {statusCenter, statusRight};
}
