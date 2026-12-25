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
    DLL_EXPORT int test_imageview_filebytes(ITesting *t);
    DLL_EXPORT int test_imageview_bytenav(ITesting *t);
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
