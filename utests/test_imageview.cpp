//
// The image view, headless (docs/image-view.md §8, hitlist #13): ImageBuffer decoding, the file_kinds table, an image
// opened through the workspace (an image buffer, never read as text, Image mode), and ImageViewport's maths. The drawing
// itself is checked in the app.
//
#include <testinterface.h>

#include <cmath>
#include <filesystem>
#include <fstream>

#include "Core/ByteStreamReader.h"
#include "Core/Config/ConfigNode.h"
#include "Core/Editor.h"
#include "Core/Editor/Views/HexView.h"
#include "Core/Editor/Views/ImageView.h"
#include "Core/FileKinds.h"
#include "Core/ImageBuffer.h"
#include "Core/ImageViewport.h"
#include "Core/KeyMappingCache.h"
#include "Core/Session/SessionState.h"

using namespace gedit;
namespace fs = std::filesystem;

extern "C" {
    DLL_EXPORT int test_imageview(ITesting *t);
    DLL_EXPORT int test_imageview_decode(ITesting *t);
    DLL_EXPORT int test_imageview_corrupt(ITesting *t);
    DLL_EXPORT int test_imageview_missing(ITesting *t);
    DLL_EXPORT int test_imageview_readonly(ITesting *t);
    DLL_EXPORT int test_imageview_format(ITesting *t);
    DLL_EXPORT int test_imageview_kinds(ITesting *t);
    DLL_EXPORT int test_imageview_kindsallow(ITesting *t);
    DLL_EXPORT int test_imageview_kindsshipped(ITesting *t);
    DLL_EXPORT int test_imageview_open(ITesting *t);
    DLL_EXPORT int test_imageview_session(ITesting *t);
    DLL_EXPORT int test_imageview_describe(ITesting *t);
    DLL_EXPORT int test_imageview_checker(ITesting *t);
    DLL_EXPORT int test_imageview_fit(ITesting *t);
    DLL_EXPORT int test_imageview_fitsmall(ITesting *t);
    DLL_EXPORT int test_imageview_actual(ITesting *t);
    DLL_EXPORT int test_imageview_zoomcentre(ITesting *t);
    DLL_EXPORT int test_imageview_panclamp(ITesting *t);
    DLL_EXPORT int test_imageview_stepzoom(ITesting *t);
    DLL_EXPORT int test_imageview_fitview(ITesting *t);
    DLL_EXPORT int test_imageview_zoomaround(ITesting *t);
    DLL_EXPORT int test_imageview_zoomfromfit(ITesting *t);
    DLL_EXPORT int test_imageview_pan(ITesting *t);
    DLL_EXPORT int test_imageview_keymap(ITesting *t);
    DLL_EXPORT int test_imageview_reduction(ITesting *t);
    DLL_EXPORT int test_imageview_halve(ITesting *t);
    DLL_EXPORT int test_imageview_sizecap(ITesting *t);
    DLL_EXPORT int test_imageview_toolarge(ITesting *t);
    DLL_EXPORT int test_imageview_reload(ITesting *t);
    DLL_EXPORT int test_imageview_filebytes(ITesting *t);
    DLL_EXPORT int test_imageview_bytenav(ITesting *t);
    DLL_EXPORT int test_imageview_keepsplace(ITesting *t);
}

namespace {
    // Assets/testfiles - 4x3, RGBA, known pixels
    const char *kFixture = "testfiles/image_4x3_alpha.png";
    const char *kCorrupt = "testfiles/image_corrupt.png";

    bool IsNear(float a, float b) {
        return std::fabs(a - b) < 0.01f;
    }

    // A copy of a fixture in a folder of this module's own
    fs::path CopyFixture(const char *fixture, const std::string &name) {
        auto root = fs::canonical(fs::temp_directory_path()) / "goatedit_imageview";
        fs::create_directories(root);
        auto path = root / name;
        fs::copy_file(fixture, path, fs::copy_options::overwrite_existing);
        return path;
    }

    // An uncompressed 32-bit TGA, top row first - stb reads it whatever the name says (it looks at the bytes)
    std::vector<uint8_t> MakeTGA(int width, int height, uint32_t rgba) {
        std::vector<uint8_t> bytes = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                                      (uint8_t)(width & 0xff), (uint8_t)(width >> 8), (uint8_t)(height & 0xff), (uint8_t)(height >> 8),
                                      32, 0x28};
        for (int i = 0; i < width * height; i++) {
            bytes.push_back((uint8_t)(rgba >> 8));      // B G R A
            bytes.push_back((uint8_t)(rgba >> 16));
            bytes.push_back((uint8_t)(rgba >> 24));
            bytes.push_back((uint8_t)rgba);
        }
        return bytes;
    }

    void WriteBytes(const fs::path &path, const std::vector<uint8_t> &bytes) {
        std::ofstream(path, std::ios::binary).write((const char *)bytes.data(), (std::streamsize)bytes.size());
    }
}

DLL_EXPORT int test_imageview(ITesting *t) {
    return kTR_Pass;
}

DLL_EXPORT int test_imageview_decode(ITesting *t) {
    auto buffer = ImageBuffer::Create();
    TR_ASSERT(t, buffer->IsEmpty());
    TR_ASSERT(t, buffer->Load(kFixture));
    TR_ASSERT(t, buffer->IsDecoded() && buffer->FailureReason().empty());
    TR_ASSERT(t, buffer->GetBufferState() == BufferBase::kBuffer_Loaded);
    auto &image = buffer->Image();
    TR_ASSERT(t, (image.Width() == 4) && (image.Height() == 3));
    TR_ASSERT(t, image.PixelAt(0, 0) == 0xff0000ff);
    TR_ASSERT(t, image.PixelAt(1, 0) == 0x00ff0080);       // alpha kept
    TR_ASSERT(t, image.PixelAt(2, 0) == 0x0000ff00);
    TR_ASSERT(t, image.PixelAt(3, 2) == 0x01020304);
    TR_ASSERT(t, buffer->FormatName() == "PNG");
    TR_ASSERT(t, buffer->FileSize() == fs::file_size(kFixture));
    return kTR_Pass;
}

// A file that can't be decoded still loads - the view says why - but has no pixels
DLL_EXPORT int test_imageview_corrupt(ITesting *t) {
    auto buffer = ImageBuffer::Create();
    TR_ASSERT(t, buffer->Load(kCorrupt));
    TR_ASSERT(t, !buffer->IsDecoded());
    TR_ASSERT(t, !buffer->FailureReason().empty());
    TR_ASSERT(t, buffer->FormatName() == "PNG");       // the bytes start as one
    // A good decode after clears the reason
    std::ifstream file(kFixture, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    TR_ASSERT(t, buffer->Decode(bytes.data(), bytes.size()));
    TR_ASSERT(t, buffer->FailureReason().empty() && buffer->IsDecoded());
    return kTR_Pass;
}

DLL_EXPORT int test_imageview_missing(ITesting *t) {
    auto buffer = ImageBuffer::Create();
    TR_ASSERT(t, !buffer->Load("testfiles/no_such_image.png"));
    TR_ASSERT(t, buffer->IsEmpty());
    return kTR_Pass;
}

// Read-only: nothing is written, whatever the save; a close drops the pixels and goes back to the file
DLL_EXPORT int test_imageview_readonly(ITesting *t) {
    auto path = CopyFixture(kFixture, "readonly.png");
    auto sizeBefore = fs::file_size(path);
    auto buffer = ImageBuffer::Create();
    TR_ASSERT(t, buffer->IsReadOnly() && !buffer->CanEdit());
    TR_ASSERT(t, buffer->Load(path));
    TR_ASSERT(t, !buffer->Save(path) && !buffer->SaveForce(path));
    TR_ASSERT(t, fs::file_size(path) == sizeBefore);
    buffer->Close();
    TR_ASSERT(t, buffer->IsEmpty() && !buffer->IsDecoded());
    return kTR_Pass;
}

DLL_EXPORT int test_imageview_format(ITesting *t) {
    const uint8_t jpeg[] = {0xff, 0xd8, 0xff, 0xe0};
    const uint8_t gif[] = {'G', 'I', 'F', '8', '9', 'a'};
    const uint8_t bmp[] = {'B', 'M', 0, 0};
    const uint8_t text[] = {'h', 'e', 'l', 'l', 'o'};
    TR_ASSERT(t, ImageBuffer::FormatOf(jpeg, sizeof(jpeg)) == "JPEG");
    TR_ASSERT(t, ImageBuffer::FormatOf(gif, sizeof(gif)) == "GIF");
    TR_ASSERT(t, ImageBuffer::FormatOf(bmp, sizeof(bmp)) == "BMP");
    TR_ASSERT(t, ImageBuffer::FormatOf(text, sizeof(text)).empty());
    TR_ASSERT(t, ImageBuffer::FormatOf(jpeg, 2).empty());
    return kTR_Pass;
}

// By extension, any case, with or without the dot in the table; unlisted (or no extension) is text
DLL_EXPORT int test_imageview_kinds(ITesting *t) {
    auto section = ConfigNode::FromString("image: { extensions: ['.png', 'JPG'], view: image, allow: [image, hex] }");
    TR_ASSERT(t, section.has_value());
    auto kinds = FileKinds::FromConfig(*section);
    auto &png = kinds.ForPath("a/b/picture.PNG");
    TR_ASSERT(t, png.bufferKind == BufferBase::kBufferKind::kImage);
    TR_ASSERT(t, png.defaultMode == DocumentViewMode::kImage);
    TR_ASSERT(t, png.Allows(DocumentViewMode::kImage) && png.Allows(DocumentViewMode::kHex));
    TR_ASSERT(t, !png.Allows(DocumentViewMode::kText));
    TR_ASSERT(t, kinds.ForPath("photo.jpg").bufferKind == BufferBase::kBufferKind::kImage);
    auto &text = kinds.ForPath("main.cpp");
    TR_ASSERT(t, text.bufferKind == BufferBase::kBufferKind::kText);
    TR_ASSERT(t, text.Allows(DocumentViewMode::kText) && text.Allows(DocumentViewMode::kHex));
    TR_ASSERT(t, !text.Allows(DocumentViewMode::kImage));
    TR_ASSERT(t, kinds.ForPath("Makefile").bufferKind == BufferBase::kBufferKind::kText);
    TR_ASSERT(t, kinds.ForPath(".png").bufferKind == BufferBase::kBufferKind::kText);     // a hidden file, no extension
    return kTR_Pass;
}

// Text is never allowed for an image, whatever the table says; the view is always allowed; no extensions, no kind
DLL_EXPORT int test_imageview_kindsallow(ITesting *t) {
    auto section = ConfigNode::FromString("image: { extensions: ['.png'], view: text, allow: [text] }");
    TR_ASSERT(t, section.has_value());
    auto kinds = FileKinds::FromConfig(*section);
    auto &png = kinds.ForPath("x.png");
    TR_ASSERT(t, png.defaultMode == DocumentViewMode::kImage);
    TR_ASSERT(t, !png.Allows(DocumentViewMode::kText) && png.Allows(DocumentViewMode::kImage));

    auto empty = ConfigNode::FromString("image: { view: image }");
    TR_ASSERT(t, empty.has_value());
    TR_ASSERT(t, FileKinds::FromConfig(*empty).ForPath("x.png").bufferKind == BufferBase::kBufferKind::kText);
    return kTR_Pass;
}

// The shipped config.yml's table
DLL_EXPORT int test_imageview_kindsshipped(ITesting *t) {
    auto kinds = FileKinds::FromEditorConfig();
    for (auto name : {"a.png", "a.jpg", "a.jpeg", "a.gif", "a.bmp", "a.tga"}) {
        TR_ASSERT(t, kinds.ForPath(name).bufferKind == BufferBase::kBufferKind::kImage);
    }
    TR_ASSERT(t, kinds.ForPath("a.svg").bufferKind == BufferBase::kBufferKind::kText);
    return kTR_Pass;
}

// Through the workspace: an image buffer, Image mode, nothing read until it is loaded - and never as text
DLL_EXPORT int test_imageview_open(ITesting *t) {
    auto path = CopyFixture(kFixture, "open.png");
    auto workspace = Editor::Instance().GetWorkspace();
    auto node = workspace->NewDocumentWithFileRef(path);
    TR_ASSERT(t, node != nullptr);
    auto document = node->GetDocument();
    TR_ASSERT(t, document != nullptr);
    TR_ASSERT(t, !document->IsText() && (document->GetTextBuffer() == nullptr));
    TR_ASSERT(t, document->GetBuffer()->Kind() == BufferBase::kBufferKind::kImage);
    TR_ASSERT(t, document->GetViewMode() == DocumentViewMode::kImage);
    TR_ASSERT(t, document->GetBuffer()->IsEmpty());
    TR_ASSERT(t, document->GetBuffer()->IsReadOnly());
    TR_ASSERT(t, node->LoadData());
    auto imageBuffer = std::static_pointer_cast<ImageBuffer>(document->GetBuffer());
    TR_ASSERT(t, imageBuffer->IsDecoded() && (imageBuffer->Image().Width() == 4));
    TR_ASSERT(t, workspace->StatusMarkers(document).find("R ") != std::string::npos);
    return kTR_Pass;
}

// A stored mode the kind allows wins (hex); one it doesn't (text - a session from before images) gives its own
DLL_EXPORT int test_imageview_session(ITesting *t) {
    auto path = CopyFixture(kFixture, "session.png");
    auto node = Editor::Instance().GetWorkspace()->NewDocumentWithFileRef(path);
    TR_ASSERT(t, node != nullptr);
    auto document = node->GetDocument();
    auto session = document->ToSession();
    session.viewMode = DocumentViewMode::kHex;
    document->FromSession(session);
    TR_ASSERT(t, document->GetViewMode() == DocumentViewMode::kHex);
    session.viewMode = DocumentViewMode::kText;
    document->FromSession(session);
    TR_ASSERT(t, document->GetViewMode() == DocumentViewMode::kImage);
    return kTR_Pass;
}

DLL_EXPORT int test_imageview_describe(ITesting *t) {
    auto buffer = ImageBuffer::Create();
    TR_ASSERT(t, buffer->Load(kFixture));
    auto described = ImageView::Describe(*buffer);
    TR_ASSERT(t, described.find(U"PNG 4x3") == 0);
    TR_ASSERT(t, described.find(U"bytes") != std::u32string::npos);
    return kTR_Pass;
}

DLL_EXPORT int test_imageview_checker(ITesting *t) {
    PixelImage checker;
    auto light = ColorRGBA::FromRGB(255, 255, 255);
    auto dark = ColorRGBA::FromRGB(0, 0, 0);
    ImageView::BuildChecker(checker, 3, 2, light, dark);
    TR_ASSERT(t, (checker.Width() == 3) && (checker.Height() == 2));
    TR_ASSERT(t, checker.PixelAt(0, 0) == 0xffffffff);
    TR_ASSERT(t, checker.PixelAt(1, 0) == 0x000000ff);
    TR_ASSERT(t, checker.PixelAt(0, 1) == 0x000000ff);
    TR_ASSERT(t, checker.PixelAt(1, 1) == 0xffffffff);
    return kTR_Pass;
}

// Fit keeps the aspect ratio and fits inside, centred along the axis with room to spare
DLL_EXPORT int test_imageview_fit(ITesting *t) {
    auto placement = ImageViewport::Place({800, 400}, {400, 400}, ImageViewport::kZoomFit, {});
    TR_ASSERT(t, IsNear(placement.scale, 0.5f));
    TR_ASSERT(t, IsNear(placement.src.width, 800) && IsNear(placement.src.height, 400));
    TR_ASSERT(t, IsNear(placement.dst.width, 400) && IsNear(placement.dst.height, 200));
    TR_ASSERT(t, IsNear(placement.dst.x, 0) && IsNear(placement.dst.y, 100));
    TR_ASSERT(t, IsNear(placement.dst.width / placement.dst.height, 800.0f / 400.0f));
    TR_ASSERT(t, placement.scaleMode == kPixelScale::kLinear);
    TR_ASSERT(t, ImageViewport::Place({0, 0}, {10, 10}, 1, {}).dst.IsEmpty());
    return kTR_Pass;
}

// A smaller image than the view is centred at 1:1 at fit, not stretched
DLL_EXPORT int test_imageview_fitsmall(ITesting *t) {
    auto placement = ImageViewport::Place({4, 3}, {100, 50}, ImageViewport::kZoomFit, {});
    TR_ASSERT(t, IsNear(placement.scale, 1));
    TR_ASSERT(t, IsNear(placement.dst.width, 4) && IsNear(placement.dst.height, 3));
    TR_ASSERT(t, IsNear(placement.dst.x, 48) && IsNear(placement.dst.y, 23));       // on whole pixels
    TR_ASSERT(t, placement.scaleMode == kPixelScale::kNearest);
    return kTR_Pass;
}

// 1:1 maps one image pixel to one screen pixel - a larger image shows the view's size of it, around the centre
DLL_EXPORT int test_imageview_actual(ITesting *t) {
    auto placement = ImageViewport::Place({1000, 1000}, {200, 100}, 1, {500, 500});
    TR_ASSERT(t, IsNear(placement.src.width, placement.dst.width) && IsNear(placement.src.height, placement.dst.height));
    TR_ASSERT(t, IsNear(placement.src.x, 400) && IsNear(placement.src.y, 450));
    TR_ASSERT(t, IsNear(placement.dst.x, 0) && IsNear(placement.dst.width, 200));
    return kTR_Pass;
}

// Zooming keeps the centre pixel where it was: at the view's centre
DLL_EXPORT int test_imageview_zoomcentre(ITesting *t) {
    PixelPoint centre = {300, 200};
    for (float zoom : {1.0f, 2.0f, 4.0f, 8.0f}) {
        auto placement = ImageViewport::Place({1000, 1000}, {200, 100}, zoom, centre);
        TR_ASSERT(t, IsNear(placement.src.x + placement.src.width / 2, centre.x));
        TR_ASSERT(t, IsNear(placement.src.y + placement.src.height / 2, centre.y));
        TR_ASSERT(t, IsNear(placement.src.width * zoom, placement.dst.width));
    }
    return kTR_Pass;
}

// Panning past an edge stops at the edge: the image never leaves a gap inside the view
DLL_EXPORT int test_imageview_panclamp(ITesting *t) {
    auto placement = ImageViewport::Place({1000, 500}, {200, 100}, 2, {-50, 9999});
    TR_ASSERT(t, IsNear(placement.src.x, 0));
    TR_ASSERT(t, IsNear(placement.src.y + placement.src.height, 500));
    auto clamped = ImageViewport::ClampCentre({1000, 500}, {200, 100}, 2, {-50, 9999});
    TR_ASSERT(t, IsNear(clamped.x, 50) && IsNear(clamped.y, 475));
    // An axis the image doesn't fill stays centred however it is panned
    auto narrow = ImageViewport::Place({100, 1000}, {400, 100}, 1, {0, 500});
    TR_ASSERT(t, IsNear(narrow.dst.x, 150) && IsNear(narrow.src.width, 100));
    return kTR_Pass;
}

// Powers of two, from between two to the next one, inside 1/8 .. 32
DLL_EXPORT int test_imageview_stepzoom(ITesting *t) {
    TR_ASSERT(t, IsNear(ImageViewport::StepZoom(1, 1), 2));
    TR_ASSERT(t, IsNear(ImageViewport::StepZoom(1, -1), 0.5f));
    TR_ASSERT(t, IsNear(ImageViewport::StepZoom(0.3f, 1), 0.5f));
    TR_ASSERT(t, IsNear(ImageViewport::StepZoom(0.3f, -1), 0.25f));
    TR_ASSERT(t, IsNear(ImageViewport::StepZoom(16, 3), ImageViewport::kMaxZoom));
    TR_ASSERT(t, IsNear(ImageViewport::StepZoom(0.25f, -5), ImageViewport::kMinZoom));
    return kTR_Pass;
}

// Fit the view (F) fills it along the image's longer side - a small image enlarged, unlike the fit a file opens at
DLL_EXPORT int test_imageview_fitview(ITesting *t) {
    // Landscape into a square: the width fills it
    auto wide = ImageViewport::Place({40, 20}, {400, 400}, ImageViewport::kZoomFitView, {});
    TR_ASSERT(t, IsNear(wide.scale, 10) && IsNear(wide.dst.width, 400) && IsNear(wide.dst.height, 200));
    TR_ASSERT(t, wide.scaleMode == kPixelScale::kNearest);
    // Portrait: the height
    auto tall = ImageViewport::Place({20, 40}, {400, 200}, ImageViewport::kZoomFitView, {});
    TR_ASSERT(t, IsNear(tall.dst.height, 200) && IsNear(tall.dst.width, 100));
    // A large image fits the same way either fit
    auto large = ImageViewport::Place({800, 400}, {400, 400}, ImageViewport::kZoomFitView, {});
    TR_ASSERT(t, IsNear(large.scale, 0.5f));
    // Not past the zoom range
    TR_ASSERT(t, IsNear(ImageViewport::FitScale({1, 1}, {4000, 4000}, true), ImageViewport::kMaxZoom));
    TR_ASSERT(t, ImageViewport::IsFit(ImageViewport::kZoomFitView) && !ImageViewport::IsFit(1));
    return kTR_Pass;
}

// Zooming around a point keeps the image pixel under it under it - the wheel and a pinch zoom at the pointer
DLL_EXPORT int test_imageview_zoomaround(ITesting *t) {
    PixelSize image = {1000, 1000};
    PixelSize view = {200, 100};
    PixelPoint centre = {500, 500};
    PixelPoint anchor = {150, 20};
    auto before = ImageViewport::ImagePointAt(ImageViewport::Place(image, view, 1, centre), anchor);
    for (float newZoom : {2.0f, 4.0f, 1.5f, 0.75f}) {
        auto newCentre = ImageViewport::ZoomAround(image, view, 1, centre, newZoom, anchor);
        auto after = ImageViewport::ImagePointAt(ImageViewport::Place(image, view, newZoom, newCentre), anchor);
        TR_ASSERT(t, IsNear(after.x, before.x) && IsNear(after.y, before.y));
    }
    // Around the view's centre the centre stays
    auto same = ImageViewport::ZoomAround(image, view, 1, centre, 4, {100, 50});
    TR_ASSERT(t, IsNear(same.x, 500) && IsNear(same.y, 500));
    // Near an edge the clamp wins: no gap comes inside the view
    auto edge = ImageViewport::ZoomAround(image, view, 2, {50, 25}, 1, {0, 0});
    auto placement = ImageViewport::Place(image, view, 1, edge);
    TR_ASSERT(t, placement.src.x >= 0.0f && placement.src.y >= 0.0f);
    return kTR_Pass;
}

// From fit the first zoom starts where fit showed the image - not at its top left (fit keeps no centre)
DLL_EXPORT int test_imageview_zoomfromfit(ITesting *t) {
    PixelSize image = {800, 400};
    PixelSize view = {400, 400};        // fit: 0.5, the image at y 100..300
    auto centre = ImageViewport::ZoomAround(image, view, ImageViewport::kZoomFit, {}, 1, {200, 200});
    TR_ASSERT(t, IsNear(centre.x, 400) && IsNear(centre.y, 200));
    // A pointer on the image's left quarter keeps that pixel
    auto left = ImageViewport::ZoomAround(image, view, ImageViewport::kZoomFit, {}, 1, {100, 200});
    auto placement = ImageViewport::Place(image, view, 1, left);
    TR_ASSERT(t, IsNear(ImageViewport::ImagePointAt(placement, {100, 200}).x, 200));
    // Back to fit: the whole image, whatever the centre was
    auto fit = ImageViewport::Place(image, view, ImageViewport::kZoomFit, left);
    TR_ASSERT(t, IsNear(fit.src.width, 800) && IsNear(fit.src.x, 0));
    return kTR_Pass;
}

// A pan moves the shown part by screen pixels / scale, from where it is shown; it stops at the edges
DLL_EXPORT int test_imageview_pan(ITesting *t) {
    PixelSize image = {1000, 1000};
    PixelSize view = {200, 100};
    auto moved = ImageViewport::Pan(image, view, 2, {500, 500}, {20, -10});
    TR_ASSERT(t, IsNear(moved.x, 510) && IsNear(moved.y, 495));
    // Past the edge: at the edge, and the first pan back moves at once (the centre was clamped, not kept past it)
    auto atEdge = ImageViewport::Pan(image, view, 2, {500, 500}, {-5000, 0});
    TR_ASSERT(t, IsNear(atEdge.x, 50));
    auto back = ImageViewport::Pan(image, view, 2, {-9999, 500}, {20, 0});
    TR_ASSERT(t, IsNear(back.x, 60));
    // An image that fits doesn't move
    auto fits = ImageViewport::Pan({100, 50}, view, ImageViewport::kZoomFit, {}, {30, 30});
    TR_ASSERT(t, IsNear(fits.x, 50) && IsNear(fits.y, 25));
    return kTR_Pass;
}

// The shipped image keymap: bare keys zoom and pan, Alt+letter is still the UI's (view height, mode switch), Alt+1 is
// still buffer 1, and the arrows come from default_keymap
DLL_EXPORT int test_imageview_keymap(ITesting *t) {
    auto keymap = KeyMappingCache::Instance().GetOrLoad("imageview_keymap");
    TR_ASSERT(t, keymap != nullptr);
    auto press = [](char32_t key, uint8_t modifiers) {
        KeyPress kp = {};
        kp.isKeyValid = true;
        kp.key = key;
        kp.modifiers = modifiers;
        return kp;
    };
    auto actionOf = [&](char32_t key, uint8_t modifiers) {
        auto action = keymap->ActionFromKeyPress(press(key, modifiers));
        return action.has_value() ? *action : EditorAction{};
    };
    TR_ASSERT(t, actionOf('w', 0).uiAction == kUIAction::kUIActionLineUp);
    TR_ASSERT(t, actionOf('d', 0).uiAction == kUIAction::kUIActionLineRight);
    TR_ASSERT(t, actionOf('e', 0).action == kAction::kActionImageZoomIn);
    TR_ASSERT(t, actionOf('=', 0).action == kAction::kActionImageZoomIn);
    TR_ASSERT(t, actionOf('=', Keyboard::kMod_LeftAlt).action == kAction::kActionImageZoomIn);
    TR_ASSERT(t, actionOf('q', 0).action == kAction::kActionImageZoomOut);
    TR_ASSERT(t, actionOf('f', 0).action == kAction::kActionImageZoomFit);
    TR_ASSERT(t, actionOf('0', Keyboard::kMod_LeftAlt).action == kAction::kActionImageZoomFit);
    TR_ASSERT(t, actionOf('r', 0).action == kAction::kActionImageZoomActual);
    TR_ASSERT(t, actionOf('1', 0).action == kAction::kActionImageZoomActual);
    TR_ASSERT(t, actionOf('w', Keyboard::kMod_LeftAlt).uiAction == kUIAction::kUIActionDecreaseViewHeight);
    TR_ASSERT(t, actionOf('r', Keyboard::kMod_LeftAlt).action == kAction::kActionViewModeText);
    TR_ASSERT(t, actionOf('e', Keyboard::kMod_LeftAlt).action == kAction::kActionSwitchToEditor);
    TR_ASSERT(t, actionOf('1', Keyboard::kMod_LeftAlt).action == kAction::kActionSwitchToBuffer);
    KeyPress up = {};
    up.isSpecialKey = true;
    up.specialKey = Keyboard::kKeyCode_UpArrow;
    auto upAction = keymap->ActionFromKeyPress(up);
    TR_ASSERT(t, upAction.has_value() && (upAction->uiAction == kUIAction::kUIActionLineUp));
    return kTR_Pass;
}

// The power of two an image is halved by: none inside the limits; the side and the decoded bytes each force it
DLL_EXPORT int test_imageview_reduction(ITesting *t) {
    ImageBuffer::Limits limits;
    TR_ASSERT(t, ImageBuffer::ReductionFor(7029, 4763, limits) == 1);       // a large photo is shown as it is
    TR_ASSERT(t, ImageBuffer::ReductionFor(8192, 8192, limits) == 1);
    TR_ASSERT(t, ImageBuffer::ReductionFor(8193, 100, limits) == 2);
    TR_ASSERT(t, ImageBuffer::ReductionFor(40000, 1000, limits) == 8);      // 40000 / 8 = 5000
    limits.maxSide = 0;                                                     // no side limit - the bytes alone
    limits.maxDecodedBytes = 100 * 100 * 4;
    TR_ASSERT(t, ImageBuffer::ReductionFor(100, 100, limits) == 1);
    TR_ASSERT(t, ImageBuffer::ReductionFor(101, 100, limits) == 2);
    TR_ASSERT(t, ImageBuffer::ReductionFor(400, 400, limits) == 4);
    return kTR_Pass;
}

// A 2x2 box, rounded up for an odd size; a transparent pixel doesn't darken its neighbours
DLL_EXPORT int test_imageview_halve(ITesting *t) {
    std::vector<uint8_t> src = {
        200, 0, 0, 255,   100, 0, 0, 255,   10, 20, 30, 255,
        0, 0, 0, 0,       0, 0, 0, 0,       10, 20, 30, 255,
    };
    int width = 0;
    int height = 0;
    auto half = ImageBuffer::Halve(src.data(), 3, 2, width, height);
    TR_ASSERT(t, (width == 2) && (height == 1) && (half.size() == 8));
    TR_ASSERT(t, (half[0] == 150) && (half[1] == 0));       // the two opaque reds, not darkened by the clear ones
    TR_ASSERT(t, half[3] == 128);                           // half covered
    TR_ASSERT(t, (half[4] == 10) && (half[5] == 20) && (half[6] == 30) && (half[7] == 255));    // the odd column alone
    return kTR_Pass;
}

// Over the limits: a halved copy, the file's size kept for the view
DLL_EXPORT int test_imageview_sizecap(ITesting *t) {
    auto path = fs::canonical(fs::temp_directory_path()) / "goatedit_imageview" / "big.tga";
    fs::create_directories(path.parent_path());
    WriteBytes(path, MakeTGA(9, 5, 0x204060ff));
    ImageBuffer::Limits limits;
    limits.maxSide = 4;
    auto buffer = ImageBuffer::Create(limits);
    TR_ASSERT(t, buffer->Load(path));
    TR_ASSERT(t, buffer->IsDecoded());
    TR_ASSERT(t, (buffer->OriginalWidth() == 9) && (buffer->OriginalHeight() == 5));
    TR_ASSERT(t, buffer->Reduction() == 4);
    TR_ASSERT(t, (buffer->Image().Width() == 3) && (buffer->Image().Height() == 2));
    TR_ASSERT(t, buffer->Image().PixelAt(2, 1) == 0x204060ff);
    TR_ASSERT(t, ImageView::Describe(*buffer).find(U"9x5") != std::u32string::npos);
    TR_ASSERT(t, ImageView::Describe(*buffer).find(U"shown at 1/4") != std::u32string::npos);
    // Inside them: as it is
    auto plain = ImageBuffer::Create();
    TR_ASSERT(t, plain->Load(kFixture));
    TR_ASSERT(t, (plain->Reduction() == 1) && (plain->OriginalWidth() == 4) && (plain->Image().Width() == 4));
    TR_ASSERT(t, ImageView::Describe(*plain).find(U"shown at") == std::u32string::npos);
    return kTR_Pass;
}

// Too large to decode at all: not decoded, and the reason says why - before stb allocates it
DLL_EXPORT int test_imageview_toolarge(ITesting *t) {
    ImageBuffer::Limits limits;
    limits.maxLoadBytes = 4 * 3 * 4 - 1;
    auto buffer = ImageBuffer::Create(limits);
    TR_ASSERT(t, buffer->Load(kFixture));
    TR_ASSERT(t, !buffer->IsDecoded());
    TR_ASSERT(t, buffer->FailureReason().find("too large") == 0);
    TR_ASSERT(t, buffer->FailureReason().find("4x3") != std::string::npos);
    TR_ASSERT(t, buffer->FileBytes() != nullptr);       // Hex still has the bytes
    return kTR_Pass;
}

// Rewritten on disk (a tool's PNG, refreshed): the open image is read again - new pixels, a new size - by the
// workspace's disk check, as a text file is reloaded
DLL_EXPORT int test_imageview_reload(ITesting *t) {
    auto path = fs::canonical(fs::temp_directory_path()) / "goatedit_imageview" / "reload.png";
    fs::create_directories(path.parent_path());
    WriteBytes(path, MakeTGA(4, 3, 0xff0000ff));
    auto workspace = Editor::Instance().GetWorkspace();
    auto node = workspace->NewDocumentWithFileRef(path);
    TR_ASSERT(t, node != nullptr);
    auto document = node->GetDocument();
    TR_ASSERT(t, (document != nullptr) && node->LoadData());
    workspace->AddOpenDocument(document);
    auto imageBuffer = std::static_pointer_cast<ImageBuffer>(document->GetBuffer());
    TR_ASSERT(t, imageBuffer->Image().Width() == 4);
    auto revision = imageBuffer->Image().Revision();

    WriteBytes(path, MakeTGA(6, 2, 0x00ff00ff));
    TR_ASSERT(t, document->IsChangedOnDisk());
    workspace->CheckOpenDocumentsOnDisk({path.parent_path()}, false);
    // The same buffer, read again - the view and its zoom stay with the document
    TR_ASSERT(t, document->GetBuffer() == imageBuffer);
    TR_ASSERT(t, (imageBuffer->OriginalWidth() == 6) && (imageBuffer->OriginalHeight() == 2));
    TR_ASSERT(t, imageBuffer->Image().PixelAt(0, 0) == 0x00ff00ff);
    TR_ASSERT(t, imageBuffer->Image().Revision() != revision);
    TR_ASSERT(t, !document->IsChangedOnDisk());
    TR_ASSERT(t, !document->HasConflictOnDisk());
    workspace->RemoveOpenDocument(document);
    return kTR_Pass;
}

// What Hex shows for an image: the file's own bytes, kept by the buffer - a new set per load, none after a close; a
// reader over them keeps them through a rebuild
DLL_EXPORT int test_imageview_filebytes(ITesting *t) {
    auto buffer = ImageBuffer::Create();
    TR_ASSERT(t, buffer->FileBytes() == nullptr);
    TR_ASSERT(t, buffer->Load(kFixture));
    auto bytes = buffer->FileBytes();
    TR_ASSERT(t, (bytes != nullptr) && (bytes->Size() == fs::file_size(kFixture)));
    TR_ASSERT(t, (bytes->At(0) == 0x89) && (bytes->At(1) == 'P') && (bytes->At(2) == 'N') && (bytes->At(3) == 'G'));
    auto reader = ByteStreamReader::FromBytes(bytes);
    reader->Rebuild();
    TR_ASSERT(t, reader->Size() == bytes->Size());
    TR_ASSERT(t, buffer->Load(kFixture));
    TR_ASSERT(t, buffer->FileBytes() != bytes);
    buffer->Close();
    TR_ASSERT(t, buffer->FileBytes() == nullptr);
    TR_ASSERT(t, TextBuffer::CreateEmptyBuffer()->FileBytes() == nullptr);
    return kTR_Pass;
}

// A byte caret moves a byte a step - bytes that would be UTF-8 continuations included - and stays in [0, size]
DLL_EXPORT int test_imageview_bytenav(ITesting *t) {
    auto rows = HexView::kBytesPerRow;
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 0, kUIAction::kUIActionLineRight, rows, 4) == 1);
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 0, kUIAction::kUIActionLineLeft, rows, 4) == 0);
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 3, kUIAction::kUIActionLineDown, rows, 4) == 3 + (size_t)rows);
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 3, kUIAction::kUIActionLineUp, rows, 4) == 0);
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 20, kUIAction::kUIActionLineHome, rows, 4) == 16);
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 0, kUIAction::kUIActionPageDown, rows, 4) == 4 * (size_t)rows);
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 50, kUIAction::kUIActionBufferEnd, rows, 4) == 100);
    TR_ASSERT(t, HexView::ComputeByteNavTarget(100, 99, kUIAction::kUIActionPageDown, rows, 4) == 100);

    // Over the PNG's bytes (0x89 first - a continuation-looking byte follows later): every step is one byte
    auto buffer = ImageBuffer::Create();
    TR_ASSERT(t, buffer->Load(kFixture));
    size_t caret = 0;
    for (size_t i = 0; i < buffer->FileBytes()->Size(); i++) {
        caret = HexView::ComputeByteNavTarget(buffer->FileBytes()->Size(), caret, kUIAction::kUIActionLineRight, rows, 4);
        TR_ASSERT(t, caret == i + 1);
    }
    return kTR_Pass;
}

// Zoom and pan belong to the document: another image and back shows the first where it was left
DLL_EXPORT int test_imageview_keepsplace(ITesting *t) {
    auto workspace = Editor::Instance().GetWorkspace();
    auto firstNode = workspace->NewDocumentWithFileRef(CopyFixture(kFixture, "place1.png"));
    auto secondNode = workspace->NewDocumentWithFileRef(CopyFixture(kFixture, "place2.png"));
    TR_ASSERT(t, (firstNode != nullptr) && (secondNode != nullptr));
    auto first = firstNode->GetDocument();
    auto second = secondNode->GetDocument();
    ImageView view;
    view.SetDocument(first);
    TR_ASSERT(t, ImageViewport::IsFit(view.Zoom()));
    first->SetPictureView({4.0f, {1.5f, 2.0f}});
    view.SetDocument(second);
    TR_ASSERT(t, ImageViewport::IsFit(view.Zoom()));
    view.SetDocument(first);
    TR_ASSERT(t, IsNear(view.Zoom(), 4.0f) && IsNear(view.Centre().x, 1.5f) && IsNear(view.Centre().y, 2.0f));
    return kTR_Pass;
}
