//
// The graph view, headless (docs/graph-view.md, hitlist #72): an .svg opened through the workspace (a text buffer, Graph
// mode, Text allowed), the drawing parsed from the buffer and again after an edit, the drawing's placement, a cell's
// text fitted, dashes, and the font sizes the backend keeps. The drawing itself is checked in the app.
//
#include <testinterface.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "Core/Config/ConfigNode.h"
#include "Core/Editor.h"
#include "Core/Editor/Views/GraphView.h"
#include "Core/FileKinds.h"
#include "Core/Graphics/SDL3/SDLFontManager.h"

using namespace gedit;
namespace fs = std::filesystem;

extern "C" {
    DLL_EXPORT int test_graphview(ITesting *t);
    DLL_EXPORT int test_graphview_kind(ITesting *t);
    DLL_EXPORT int test_graphview_kindtext(ITesting *t);
    DLL_EXPORT int test_graphview_open(ITesting *t);
    DLL_EXPORT int test_graphview_drawing(ITesting *t);
    DLL_EXPORT int test_graphview_notsvg(ITesting *t);
    DLL_EXPORT int test_graphview_describe(ITesting *t);
    DLL_EXPORT int test_graphview_mapping(ITesting *t);
    DLL_EXPORT int test_graphview_fittext(ITesting *t);
    DLL_EXPORT int test_graphview_dashes(ITesting *t);
    DLL_EXPORT int test_graphview_fontsizes(ITesting *t);
    DLL_EXPORT int test_graphview_keepsplace(ITesting *t);
}

namespace {
    const char *kGraph = "testfiles/graphdiff_imageview.svg";

    bool IsNear(float a, float b, float tolerance = 0.01f) {
        return std::fabs(a - b) < tolerance;
    }

    fs::path WriteFile(const std::string &name, const std::string &text) {
        auto root = fs::canonical(fs::temp_directory_path()) / "goatedit_graphview";
        fs::create_directories(root);
        auto path = root / name;
        std::ofstream out(path, std::ios::binary);
        out << text;
        return path;
    }

    // A document opened through the workspace and loaded, made the active one (the view reads the active document)
    Document::Ref OpenDocument(const fs::path &path) {
        auto node = Editor::Instance().GetWorkspace()->NewDocumentWithFileRef(path);
        if ((node == nullptr) || !node->LoadData()) {
            return nullptr;
        }
        return node->GetDocument();
    }
}

DLL_EXPORT int test_graphview(ITesting *t) {
    return kTR_Pass;
}

// The shipped table: an .svg is text drawn - Graph by default, Text and Hex allowed, never Image
DLL_EXPORT int test_graphview_kind(ITesting *t) {
    auto kinds = FileKinds::FromEditorConfig();
    auto &kind = kinds.ForPath("diff.SVG");
    TR_ASSERT(t, kind.bufferKind == BufferBase::kBufferKind::kText);
    TR_ASSERT(t, kind.defaultMode == DocumentViewMode::kGraph);
    TR_ASSERT(t, kind.Allows(DocumentViewMode::kText) && kind.Allows(DocumentViewMode::kHex));
    TR_ASSERT(t, !kind.Allows(DocumentViewMode::kImage));
    TR_ASSERT(t, DocumentViewModeFromName("graph") == DocumentViewMode::kGraph);
    TR_ASSERT(t, DocumentViewModeToName(DocumentViewMode::kGraph) == "graph");
    return kTR_Pass;
}

// Text can't be left out of a graph kind - its buffer is the file's text; Image can't be put in
DLL_EXPORT int test_graphview_kindtext(ITesting *t) {
    auto section = ConfigNode::FromString("graph: { extensions: ['.svg'], view: graph, allow: [graph, image] }");
    TR_ASSERT(t, section.has_value());
    auto kinds = FileKinds::FromConfig(*section);
    auto &kind = kinds.ForPath("a.svg");
    TR_ASSERT(t, kind.defaultMode == DocumentViewMode::kGraph);
    TR_ASSERT(t, kind.Allows(DocumentViewMode::kText));
    TR_ASSERT(t, !kind.Allows(DocumentViewMode::kImage));
    TR_ASSERT(t, !kind.Allows(DocumentViewMode::kHex));
    return kTR_Pass;
}

// Through the workspace: a text buffer (the XML), Graph mode; switching to Text is allowed
DLL_EXPORT int test_graphview_open(ITesting *t) {
    auto document = OpenDocument(fs::absolute(kGraph));
    TR_ASSERT(t, document != nullptr);
    TR_ASSERT(t, document->GetTextBuffer() != nullptr);
    TR_ASSERT(t, document->GetViewMode() == DocumentViewMode::kGraph);
    TR_ASSERT(t, document->AllowsViewMode(DocumentViewMode::kText));
    TR_ASSERT(t, !document->AllowsViewMode(DocumentViewMode::kImage));
    return kTR_Pass;
}

// The drawing is the buffer's text parsed - the same one while nothing changes, a new one after an edit
DLL_EXPORT int test_graphview_drawing(ITesting *t) {
    auto path = WriteFile("drawing.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 50 20\">\n"
                                         "<rect width=\"10\" height=\"10\" fill=\"red\"/>\n</svg>\n");
    auto document = OpenDocument(path);
    TR_ASSERT(t, document != nullptr);
    GraphView view;
    view.SetDocument(document);
    auto first = view.Drawing();
    TR_ASSERT(t, first != nullptr);
    TR_ASSERT(t, view.Problem().empty());
    TR_ASSERT(t, IsNear(first->Size().width, 50) && (first->Shapes().size() == 1));
    TR_ASSERT(t, view.Drawing() == first);

    // An edit in Text mode: a second shape
    auto textBuffer = document->GetTextBuffer();
    textBuffer->Insert(1, U"<rect x=\"20\" width=\"10\" height=\"10\" fill=\"blue\"/>");
    auto second = view.Drawing();
    TR_ASSERT(t, second != nullptr && second != first);
    TR_ASSERT(t, second->Shapes().size() == 2);
    return kTR_Pass;
}

// Text that isn't SVG: no drawing, and why
DLL_EXPORT int test_graphview_notsvg(ITesting *t) {
    auto path = WriteFile("broken.svg", "<svg><g>\n<rect\n");
    auto document = OpenDocument(path);
    TR_ASSERT(t, document != nullptr);
    GraphView view;
    view.SetDocument(document);
    TR_ASSERT(t, view.Drawing() == nullptr);
    TR_ASSERT(t, !view.Problem().empty());
    return kTR_Pass;
}

// A graph from the tools says how many types; another SVG what it left out
DLL_EXPORT int test_graphview_describe(ITesting *t) {
    SvgDocument::Error error;
    std::ifstream in(kGraph);
    std::stringstream text;
    text << in.rdbuf();
    auto graph = SvgDocument::Parse(text.str(), error);
    TR_ASSERT(t, graph != nullptr);
    TR_ASSERT(t, GraphView::Describe(*graph) == U"graph · 19 types");
    auto other = SvgDocument::Parse("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1 1\"><image/></svg>", error);
    TR_ASSERT(t, other != nullptr);
    TR_ASSERT(t, GraphView::Describe(*other) == U"SVG · 1 elements not drawn");
    return kTR_Pass;
}

// A drawing fitted into a larger view is centred at 1:1 (density applied); a point maps through the placement
DLL_EXPORT int test_graphview_mapping(ITesting *t) {
    GraphView::Mapping mapping;
    mapping.density = 2.0f;
    mapping.placement = ImageViewport::Place({200, 100}, {400, 300}, ImageViewport::kZoomFit, {});
    TR_ASSERT(t, IsNear(mapping.placement.scale, 1.0f));
    // The drawing's 100x50 document units are 200x100 screen pixels, centred in 400x300
    auto topLeft = mapping.ToScreen(PixelPoint{0.0f, 0.0f});
    auto bottomRight = mapping.ToScreen(PixelPoint{100.0f, 50.0f});
    TR_ASSERT(t, IsNear(topLeft.x, 100) && IsNear(topLeft.y, 100));
    TR_ASSERT(t, IsNear(bottomRight.x, 300) && IsNear(bottomRight.y, 200));
    TR_ASSERT(t, IsNear(mapping.ToScreenLength(14), 28));
    auto rect = mapping.ToScreen(PixelRect{10, 10, 5, 5});
    TR_ASSERT(t, IsNear(rect.x, 120) && IsNear(rect.width, 10));
    return kTR_Pass;
}

// A text wider than its cell shrinks until it fits; one that fits keeps its size
DLL_EXPORT int test_graphview_fittext(ITesting *t) {
    TR_ASSERT(t, IsNear(GraphView::FitTextHeight(20, 100, 150), 20));
    auto fitted = GraphView::FitTextHeight(20, 200, 150);
    TR_ASSERT(t, IsNear(fitted, 15));
    // Measured at the fitted height (width grows with height) it fits
    TR_ASSERT(t, 200.0f * fitted / 20.0f <= 150.0f + 0.01f);
    TR_ASSERT(t, IsNear(GraphView::FitTextHeight(20, 100, 0), 0));
    return kTR_Pass;
}

// The dashes cover the 'on' part of the pattern and nothing of the 'off' part; the phase carries on over a corner
DLL_EXPORT int test_graphview_dashes(ITesting *t) {
    std::vector<std::pair<PixelPoint, PixelPoint>> dashes;
    auto phase = GraphView::DashSegment({0, 0}, {25, 0}, {4, 1}, 0.0f, dashes);
    float covered = 0.0f;
    for (auto &[a, b] : dashes) {
        TR_ASSERT(t, b.x >= a.x && a.y == 0.0f);
        covered += b.x - a.x;
    }
    TR_ASSERT(t, IsNear(covered, 20));
    TR_ASSERT(t, dashes.size() == 5);
    TR_ASSERT(t, IsNear(phase, 0));
    // 3 px into a 4 px dash: the next segment starts with the dash's last pixel
    dashes.clear();
    GraphView::DashSegment({0, 0}, {0, 10}, {4, 1}, 3.0f, dashes);
    TR_ASSERT(t, !dashes.empty());
    TR_ASSERT(t, IsNear(dashes[0].first.y, 0) && IsNear(dashes[0].second.y, 1));
    return kTR_Pass;
}

// The backend keeps whole sizes up to 16 (half a pixel off at most) and about an eighth apart above - whole pixels too,
// so a step can be 15 % (20 -> 23) and a size up to ~7.5 % off
DLL_EXPORT int test_graphview_fontsizes(ITesting *t) {
    using SDL3::SDLFontManager;
    TR_ASSERT(t, SDLFontManager::SizeStep(9.4f) == 9);
    TR_ASSERT(t, SDLFontManager::SizeStep(1.0f) == (int)SDLFontManager::kMinSize);
    TR_ASSERT(t, SDLFontManager::SizeStep(500.0f) <= (int)SDLFontManager::kMaxSize + 4);
    int last = 0;
    std::set<int> kept;
    for (float size = 4.0f; size <= 96.0f; size += 0.25f) {
        auto step = SDLFontManager::SizeStep(size);
        TR_ASSERT(t, step >= last);
        if (size <= 16.0f) {
            TR_ASSERT(t, std::fabs((float)step - size) <= 0.5f);
        } else {
            TR_ASSERT(t, std::fabs((float)step - size) / size <= 0.08f);
        }
        last = step;
        kept.insert(step);
    }
    // A smooth zoom from 4 to 96 makes a few dozen fonts, not hundreds
    TR_ASSERT(t, kept.size() < 45);
    return kTR_Pass;
}

// Zoom and pan belong to the document: switching to another file and back shows the drawing where it was; a document
// never zoomed opens at fit
DLL_EXPORT int test_graphview_keepsplace(ITesting *t) {
    auto first = OpenDocument(WriteFile("first.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 50 20\"/>\n"));
    auto second = OpenDocument(WriteFile("second.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 50 20\"/>\n"));
    TR_ASSERT(t, (first != nullptr) && (second != nullptr));
    GraphView view;
    view.SetDocument(first);
    TR_ASSERT(t, ImageViewport::IsFit(view.Zoom()));
    // Where the user left it (as a zoom / pan stores it)
    first->SetPictureView({2.0f, {30.0f, 12.0f}});
    view.SetDocument(first);
    view.SetDocument(second);
    TR_ASSERT(t, ImageViewport::IsFit(view.Zoom()));
    view.SetDocument(first);
    TR_ASSERT(t, IsNear(view.Zoom(), 2.0f));
    TR_ASSERT(t, IsNear(view.Centre().x, 30.0f) && IsNear(view.Centre().y, 12.0f));
    return kTR_Pass;
}
