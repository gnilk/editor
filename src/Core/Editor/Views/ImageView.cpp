//
// ImageView - see ImageView.h
//
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "ImageView.h"
#include "Core/Config/Config.h"
#include "Core/Editor.h"
#include "Core/RuntimeConfig.h"
#include "Core/UI/Graphics/DrawContext.h"
#include "Core/UnicodeHelper.h"

using namespace gedit;

// The config.yml section for this view (keymap lookup); falls back to "imageview_keymap" if absent
static const std::string cfgSectionName = "imageview";

void ImageView::InitView() {
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->CreateWindow(viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
    window->SetCaption("ImageView");
    SetDocument(Editor::Instance().GetActiveDocument());
}

void ImageView::ReInitView() {
    auto screen = RuntimeConfig::Instance().GetScreen();
    if (viewRect.IsEmpty()) {
        viewRect = screen->Dimensions();
    }
    window = screen->UpdateWindow(window, viewRect, WindowBase::kWin_Visible, WindowBase::kWinDeco_None);
    SetDocument(Editor::Instance().GetActiveDocument());
}

// Another document shows where it was left (its PictureView - fit when never zoomed)
void ImageView::SetDocument(Document::Ref newDocument) {
    if (newDocument != document) {
        auto place = (newDocument != nullptr) ? newDocument->GetPictureView() : PictureView();
        zoom = place.zoom;
        centre = place.centre;
    }
    document = newDocument;
}

// The zoom and pan go with the document
void ImageView::StorePlace() {
    if (document != nullptr) {
        document->SetPictureView({zoom, centre});
    }
}

std::string ImageView::KeymapName() const {
    return Config::Instance()[cfgSectionName].GetStr("keymap", "imageview_keymap");
}

void ImageView::OnActivate(bool isActivated) {
    if (isActivated) {
        Editor::Instance().SetActiveKeyMapping(KeymapName());
    }
}

bool ImageView::OnAction(const EditorAction &kpAction) {
    if (OnZoomAction(kpAction.action) || OnPanAction(kpAction)) {
        return true;
    }
    return ViewBase::OnAction(kpAction);
}

// The keys zoom around the view's centre: in / out a power of two, fit the view (enlarging a small image), 1:1
bool ImageView::OnZoomAction(kAction action) {
    auto extents = CurrentExtents();
    auto scale = ImageViewport::ScaleOf(extents.image, extents.view, zoom);
    switch (action) {
        case kAction::kActionImageZoomIn:
            ZoomTo(ImageViewport::StepZoom(scale, 1), ViewCentre(extents));
            return true;
        case kAction::kActionImageZoomOut:
            ZoomTo(ImageViewport::StepZoom(scale, -1), ViewCentre(extents));
            return true;
        case kAction::kActionImageZoomFit:
            ZoomTo(ImageViewport::kZoomFitView, ViewCentre(extents));
            return true;
        case kAction::kActionImageZoomActual:
            ZoomTo(1.0f, ViewCentre(extents));
            return true;
        default:
            return false;
    }
}

// The arrows and W A S D a step, with Shift a big one; PgUp / PgDn a big one up / down
bool ImageView::OnPanAction(const EditorAction &kpAction) {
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

// The wheel / two fingers pan (Alt: zoom around the pointer), a pinch zooms around it, a left press starts a drag
bool ImageView::OnMouseEvent(const MouseEvent &mouseEvent) {
    switch (mouseEvent.kind) {
        case MouseEvent::kMouseEventKind_Wheel:
            OnWheel(mouseEvent);
            return true;
        case MouseEvent::kMouseEventKind_Pinch: {
            auto extents = CurrentExtents();
            auto scale = ImageViewport::ScaleOf(extents.image, extents.view, zoom);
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

// The image follows the pointer
void ImageView::OnMouseDrag(const MouseEvent &mouseEvent) {
    if (mouseEvent.kind != MouseEvent::kMouseEventKind_Move) {
        return;
    }
    auto pointer = PointerInView(mouseEvent);
    PanBy({dragFrom.x - pointer.x, dragFrom.y - pointer.y});
    dragFrom = pointer;
}

// A backend that knows only notches (wheelX / wheelY 0) moves by them
void ImageView::OnWheel(const MouseEvent &mouseEvent) {
    auto wheelX = mouseEvent.wheelX;
    auto wheelY = mouseEvent.wheelY;
    if ((wheelX == 0.0f) && (wheelY == 0.0f)) {
        wheelY = (float)mouseEvent.wheelDelta;
    }
    bool isAlt = (mouseEvent.modifiers & (Keyboard::kMod_LeftAlt | Keyboard::kMod_RightAlt)) != 0;
    if (isAlt) {
        auto extents = CurrentExtents();
        auto scale = ImageViewport::ScaleOf(extents.image, extents.view, zoom);
        ZoomTo(scale * std::pow(kWheelZoomFactor, wheelY), PointerInView(mouseEvent));
        return;
    }
    // Up / positive scrolls towards the image's top, as the text scrolls up
    auto contentRect = GetContentRect();
    auto extents = CurrentExtents();
    auto cellWidth = (contentRect.Width() > 0) ? extents.view.width / (float)contentRect.Width() : 0.0f;
    auto cellHeight = (contentRect.Height() > 0) ? extents.view.height / (float)contentRect.Height() : 0.0f;
    PanBy({wheelX * kWheelPanCells * cellWidth, -wheelY * kWheelPanCells * cellHeight});
}

// 'newZoom' (fit, or a scale - kept inside the viewport's range) with the image pixel under 'anchor' kept where it is.
// A zoom out the range would turn into a zoom in (a huge image fits below kMinZoom) does nothing.
void ImageView::ZoomTo(float newZoom, const PixelPoint &anchor) {
    auto extents = CurrentExtents();
    if (extents.IsEmpty()) {
        return;
    }
    if (!ImageViewport::IsFit(newZoom)) {
        auto scale = ImageViewport::ScaleOf(extents.image, extents.view, zoom);
        auto clamped = std::clamp(newZoom, ImageViewport::kMinZoom, ImageViewport::kMaxZoom);
        if ((newZoom < scale) && (clamped > scale)) {
            return;
        }
        newZoom = clamped;
    }
    centre = ImageViewport::ZoomAround(extents.image, extents.view, zoom, centre, newZoom, anchor);
    zoom = newZoom;
    StorePlace();
    InvalidateView();
}

// Panning at fit pans the scale fit came to - fit is left only by a zoom
void ImageView::PanBy(const PixelPoint &screenDelta) {
    auto extents = CurrentExtents();
    if (extents.IsEmpty()) {
        return;
    }
    centre = ImageViewport::Pan(extents.image, extents.view, zoom, centre, screenDelta);
    StorePlace();
    InvalidateView();
}

ImageView::Extents ImageView::CurrentExtents() {
    Extents extents;
    auto imageBuffer = ImageBufferOf();
    if ((window == nullptr) || (imageBuffer == nullptr) || !imageBuffer->IsDecoded()) {
        return extents;
    }
    extents.image = {(float)imageBuffer->OriginalWidth(), (float)imageBuffer->OriginalHeight()};
    extents.view = window->GetContentDC().PixelExtent();
    return extents;
}

// The pointer in the view's screen pixels: its cell from the content's top left, and where in the cell
PixelPoint ImageView::PointerInView(const MouseEvent &mouseEvent) {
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

PixelPoint ImageView::ViewCentre(const Extents &extents) const {
    return {extents.view.width / 2.0f, extents.view.height / 2.0f};
}

ImageBuffer::Ref ImageView::ImageBufferOf() const {
    if (document == nullptr) {
        return nullptr;
    }
    auto buffer = document->GetBuffer();
    if ((buffer == nullptr) || (buffer->Kind() != BufferBase::kBufferKind::kImage)) {
        return nullptr;
    }
    return std::static_pointer_cast<ImageBuffer>(buffer);
}

void ImageView::DrawViewContents() {
    auto &dc = window->GetContentDC();
    auto theme = Editor::Instance().GetTheme();
    auto &contentColors = theme->GetContentColors();
    dc.SetColor(contentColors["foreground"], contentColors["background"]);
    dc.Clear();

    auto imageBuffer = ImageBufferOf();
    if (imageBuffer == nullptr) {
        DrawCells(dc, {U"Not an image"});
        return;
    }
    if (!imageBuffer->IsDecoded()) {
        auto reason = imageBuffer->FailureReason().empty() ? std::string("not read yet") : imageBuffer->FailureReason();
        DrawCells(dc, {U"Can't show this image: " + UnicodeHelper::utf8to32(reason), U"Hex shows its bytes"});
        return;
    }
    if (dc.PixelExtent().IsEmpty()) {
        DrawCells(dc, {Describe(*imageBuffer), U"This screen draws no pixels - Hex shows its bytes"});
        return;
    }
    DrawPixels(dc, *imageBuffer);
}

// The checkerboard under the image's own rect, then the image. Placed in the file's pixels; a copy halved to fit the
// size cap is 1 / Reduction() of them, so its part of the image is that much smaller
void ImageView::DrawPixels(const DrawContext &dc, const ImageBuffer &imageBuffer) {
    auto &image = imageBuffer.Image();
    PixelSize imageSize = {(float)imageBuffer.OriginalWidth(), (float)imageBuffer.OriginalHeight()};
    auto placement = ImageViewport::Place(imageSize, dc.PixelExtent(), zoom, centre);
    if (placement.dst.IsEmpty()) {
        return;
    }

    auto theme = Editor::Instance().GetTheme();
    auto &contentColors = theme->GetContentColors();
    auto light = contentColors["background"];
    auto dark = contentColors["foreground"];
    // The squares: the background and a little of the foreground in it
    auto mixed = ColorRGBA::FromRGBA(light.R() + (dark.R() - light.R()) * 0.12f, light.G() + (dark.G() - light.G()) * 0.12f,
                                     light.B() + (dark.B() - light.B()) * 0.12f, 1.0f);
    auto squaresX = (int)std::ceil(placement.dst.width / (float)kCheckerSize);
    auto squaresY = (int)std::ceil(placement.dst.height / (float)kCheckerSize);
    if ((checker.Width() != squaresX) || (checker.Height() != squaresY)) {
        BuildChecker(checker, squaresX, squaresY, light, mixed);
    }
    // The last row / column of squares is cut at the image's edge
    PixelRect checkerSrc = {0.0f, 0.0f, placement.dst.width / (float)kCheckerSize, placement.dst.height / (float)kCheckerSize};
    dc.DrawImagePixels(checker, checkerSrc, placement.dst, kPixelScale::kNearest);
    auto copyScale = 1.0f / (float)imageBuffer.Reduction();
    PixelRect copySrc = {placement.src.x * copyScale, placement.src.y * copyScale, placement.src.width * copyScale,
                         placement.src.height * copyScale};
    dc.DrawImagePixels(image, copySrc, placement.dst, placement.scaleMode);
}

void ImageView::DrawCells(const DrawContext &dc, const std::vector<std::u32string> &lines) {
    int y = 1;
    for (auto &line : lines) {
        dc.DrawStringAt(2, y, line);
        y++;
    }
}

void ImageView::BuildChecker(PixelImage &checker, int width, int height, const ColorRGBA &light, const ColorRGBA &dark) {
    checker.Reset(width, height, light);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            if (((x + y) % 2) == 1) {
                checker.SetPixel(x, y, (uint8_t)dark.RedAsInt(), (uint8_t)dark.GreenAsInt(), (uint8_t)dark.BlueAsInt(), 255);
            }
        }
    }
    checker.Touch();
}

std::u32string ImageView::Describe(const ImageBuffer &imageBuffer) {
    char buf[96];
    auto format = imageBuffer.FormatName().empty() ? std::string("Image") : imageBuffer.FormatName();
    auto bytes = imageBuffer.FileSize();
    char size[32];
    if (bytes >= 1024 * 1024) {
        snprintf(size, sizeof(size), "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024) {
        snprintf(size, sizeof(size), "%llu KB", (unsigned long long)((bytes + 512) / 1024));
    } else {
        snprintf(size, sizeof(size), "%llu bytes", (unsigned long long)bytes);
    }
    if (imageBuffer.IsDecoded() && (imageBuffer.Reduction() > 1)) {
        snprintf(buf, sizeof(buf), "%s %dx%d \xc2\xb7 %s \xc2\xb7 shown at 1/%d", format.c_str(), imageBuffer.OriginalWidth(),
                 imageBuffer.OriginalHeight(), size, imageBuffer.Reduction());
    } else if (imageBuffer.IsDecoded()) {
        snprintf(buf, sizeof(buf), "%s %dx%d \xc2\xb7 %s", format.c_str(), imageBuffer.OriginalWidth(), imageBuffer.OriginalHeight(), size);
    } else {
        snprintf(buf, sizeof(buf), "%s \xc2\xb7 %s", format.c_str(), size);
    }
    return UnicodeHelper::utf8to32(buf);
}

std::pair<std::u32string, std::u32string> ImageView::GetStatusBarInfo() {
    std::u32string statusCenter;
    std::u32string statusRight;
    auto node = Editor::Instance().GetWorkspaceNodeForActiveDocument();
    if (node == nullptr) {
        return {statusCenter, statusRight};
    }
    statusCenter = node->GetDisplayNameU32();
    auto imageBuffer = ImageBufferOf();
    if (imageBuffer == nullptr) {
        return {statusCenter, statusRight};
    }
    statusCenter += U" | " + Describe(*imageBuffer);
    // From the zoom as it is now - the status line is drawn before the view, so the last draw's scale is a step behind
    auto extents = CurrentExtents();
    if (!extents.IsEmpty()) {
        auto scale = ImageViewport::ScaleOf(extents.image, extents.view, zoom);
        char buf[32];
        snprintf(buf, sizeof(buf), "%d%%%s", (int)std::lround(scale * 100.0f), ImageViewport::IsFit(zoom) ? " (fit)" : "");
        statusRight = UnicodeHelper::utf8to32(buf);
    }
    return {statusCenter, statusRight};
}
