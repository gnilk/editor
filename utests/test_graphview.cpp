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
#include "Core/Editor/Modals/CommitListModal.h"
#include "Core/Editor/Views/GraphView.h"
#include "Core/FileKinds.h"
#include "Core/Graphics/SDL3/SDLFontManager.h"
#include "Core/KeyMappingCache.h"
#include "Core/Editor/ToolRun.h"
#include "Core/Session/SessionSerializer.h"

using namespace gedit;
namespace fs = std::filesystem;

extern "C" {
    DLL_EXPORT int test_graphview(ITesting *t);
    DLL_EXPORT int test_graphview_kind(ITesting *t);
    DLL_EXPORT int test_graphview_commits(ITesting *t);
    DLL_EXPORT int test_graphview_commitlist(ITesting *t);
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
    DLL_EXPORT int test_graphview_sessionplace(ITesting *t);
    DLL_EXPORT int test_graphview_links(ITesting *t);
    DLL_EXPORT int test_graphview_resolve(ITesting *t);
    DLL_EXPORT int test_graphview_edgeends(ITesting *t);
    DLL_EXPORT int test_graphview_highlight(ITesting *t);
    DLL_EXPORT int test_graphview_titles(ITesting *t);
    DLL_EXPORT int test_graphview_todrawing(ITesting *t);
    DLL_EXPORT int test_graphview_keymap(ITesting *t);
    DLL_EXPORT int test_graphview_focusonlyours(ITesting *t);
    DLL_EXPORT int test_graphview_focuskeys(ITesting *t);
    DLL_EXPORT int test_graphview_livetrigger(ITesting *t);
    DLL_EXPORT int test_graphview_liveonlyours(ITesting *t);
    DLL_EXPORT int test_graphview_fresh(ITesting *t);
    DLL_EXPORT int test_graphview_flash(ITesting *t);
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

    SvgDocument::Ref LoadGraph() {
        std::ifstream in(kGraph);
        std::stringstream text;
        text << in.rdbuf();
        SvgDocument::Error error;
        return SvgDocument::Parse(text.str(), error);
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

// Zoom and pan are in the session (hitlist #109): a graph left zoomed in comes back there after a restart - through the
// session's text, into a document opened fresh - and one at fit comes back at fit
DLL_EXPORT int test_graphview_sessionplace(ITesting *t) {
    auto path = WriteFile("sessionplace.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 50 20\"/>\n");
    auto left = OpenDocument(path);
    TR_ASSERT(t, left != nullptr);
    left->SetPictureView({3.0f, {20.0f, 7.5f}});
    RootSession session;
    session.documents.push_back(left->ToSession());
    session.documents.push_back(DocumentSession());     // never zoomed
    RootSession read;
    TR_ASSERT(t, SessionSerializer::FromYaml(SessionSerializer::ToYaml(session), read));
    TR_ASSERT(t, read.documents.size() == 2);

    auto restored = OpenDocument(WriteFile("sessionplace_restored.svg", "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 50 20\"/>\n"));
    TR_ASSERT(t, restored != nullptr);
    restored->FromSession(read.documents[0]);
    GraphView view;
    view.SetDocument(restored);
    TR_ASSERT(t, IsNear(view.Zoom(), 3.0f));
    TR_ASSERT(t, IsNear(view.Centre().x, 20.0f) && IsNear(view.Centre().y, 7.5f));

    restored->FromSession(read.documents[1]);
    view.SetDocument(nullptr);
    view.SetDocument(restored);
    TR_ASSERT(t, ImageViewport::IsFit(view.Zoom()));
    return kTR_Pass;
}

// A link names a file and a line, from the project root; a web link or an anchor isn't one
DLL_EXPORT int test_graphview_links(ITesting *t) {
    std::string path;
    size_t line = 99;
    TR_ASSERT(t, GraphView::ParseLink("src/Core/Document.h#L20", path, line));
    TR_ASSERT(t, (path == "src/Core/Document.h") && (line == 20));
    TR_ASSERT(t, GraphView::ParseLink("docs/graph-view.md", path, line));
    TR_ASSERT(t, (path == "docs/graph-view.md") && (line == 0));
    TR_ASSERT(t, !GraphView::ParseLink("https://example.com/a#L3", path, line));
    TR_ASSERT(t, !GraphView::ParseLink("#top", path, line));
    TR_ASSERT(t, !GraphView::ParseLink("", path, line));
    // Every link graphdiff writes with an href names a file and a line; an edge's has only a tooltip
    auto graph = LoadGraph();
    TR_ASSERT(t, graph != nullptr);
    size_t withHref = 0;
    for (auto &link : graph->Links()) {
        if (link.href.empty()) {
            TR_ASSERT(t, !link.title.empty());
            continue;
        }
        withHref++;
        TR_ASSERT(t, GraphView::ParseLink(link.href, path, line) && (line > 0));
    }
    TR_ASSERT(t, withHref > 80);
    return kTR_Pass;
}

// From the project root first, then the SVG's folder; a file in neither: nothing
DLL_EXPORT int test_graphview_resolve(ITesting *t) {
    auto root = fs::canonical(fs::temp_directory_path()) / "goatedit_graphview" / "resolve";
    fs::create_directories(root / "src");
    fs::create_directories(root / ".goatedit" / "runs");
    std::ofstream(root / "src" / "a.h") << "x";
    std::ofstream(root / ".goatedit" / "runs" / "near.txt") << "x";
    auto base = root / ".goatedit" / "runs";
    TR_ASSERT(t, GraphView::ResolveLink("src/a.h", root, base) == (root / "src" / "a.h").string());
    TR_ASSERT(t, GraphView::ResolveLink("near.txt", root, base) == (base / "near.txt").string());
    TR_ASSERT(t, GraphView::ResolveLink("src/missing.h", root, base).empty());
    TR_ASSERT(t, GraphView::ResolveLink("src", root, base).empty());
    return kTR_Pass;
}

DLL_EXPORT int test_graphview_edgeends(ITesting *t) {
    std::string tail, head;
    TR_ASSERT(t, GraphView::EdgeEnds("gedit::Document->gedit::BufferBase", tail, head));
    TR_ASSERT(t, (tail == "gedit::Document") && (head == "gedit::BufferBase"));
    TR_ASSERT(t, GraphView::EdgeEnds("a--b", tail, head) && (tail == "a") && (head == "b"));
    TR_ASSERT(t, !GraphView::EdgeEnds("gedit::Document", tail, head));
    TR_ASSERT(t, !GraphView::EdgeEnds("->b", tail, head));
    return kTR_Pass;
}

// Hovering a type lights it, every edge at it, and every type at their other ends - nothing else
DLL_EXPORT int test_graphview_highlight(ITesting *t) {
    auto graph = LoadGraph();
    TR_ASSERT(t, graph != nullptr);
    auto node = graph->FindGroup("type:gedit::Document");
    TR_ASSERT(t, node >= 0);
    auto highlight = GraphView::HighlightOf(*graph, node);
    TR_ASSERT(t, highlight.IsActive() && highlight.isLit[node]);
    auto &groups = graph->Groups();
    auto &name = groups[node].title;
    size_t litEdges = 0;
    for (size_t g = 0; g < groups.size(); g++) {
        std::string tail, head;
        if (groups[g].HasClass("edge") && GraphView::EdgeEnds(groups[g].title, tail, head)) {
            bool isAtIt = (tail == name) || (head == name);
            TR_ASSERT(t, highlight.isLit[g] == isAtIt);
            litEdges += isAtIt ? 1 : 0;
        }
    }
    TR_ASSERT(t, litEdges >= 3);
    // BufferBase is held by Document: lit; ImageViewport isn't joined to it: not
    TR_ASSERT(t, highlight.isLit[graph->FindGroup("type:gedit::BufferBase")]);
    TR_ASSERT(t, !highlight.isLit[graph->FindGroup("type:gedit::ImageViewport")]);
    // A folder is neither node nor edge: never lit, never dimmed (OwnerOf -1 for its shapes)
    TR_ASSERT(t, !GraphView::HighlightOf(*graph, -1).IsActive());
    return kTR_Pass;
}

// A box's title is its first text - the type's short name; what the box shows alone zoomed out
DLL_EXPORT int test_graphview_titles(ITesting *t) {
    auto graph = LoadGraph();
    TR_ASSERT(t, graph != nullptr);
    auto title = GraphView::TitleOf(*graph, graph->FindGroup("type:gedit::Document"));
    TR_ASSERT(t, title >= 0 && graph->Shapes()[title].text == U"Document");
    TR_ASSERT(t, GraphView::OwnerOf(*graph, graph->Shapes()[title]) == graph->FindGroup("type:gedit::Document"));
    // The background polygon belongs to no node or edge
    TR_ASSERT(t, GraphView::OwnerOf(*graph, graph->Shapes().front()) == -1);
    return kTR_Pass;
}

// A screen point back to the drawing is where ToScreen put it
DLL_EXPORT int test_graphview_todrawing(ITesting *t) {
    GraphView::Mapping mapping;
    mapping.density = 2.0f;
    mapping.placement = ImageViewport::Place({2000, 1000}, {400, 300}, 1.5f, {800, 500});
    for (auto point : {PixelPoint{0, 0}, PixelPoint{123.5f, 77.25f}, PixelPoint{999, 499}}) {
        auto back = mapping.ToDrawing(mapping.ToScreen(point));
        TR_ASSERT(t, IsNear(back.x, point.x, 0.01f) && IsNear(back.y, point.y, 0.01f));
    }
    return kTR_Pass;
}

// The graph view's keys are the image view's; a double-click and Cmd / Ctrl+click open the link
DLL_EXPORT int test_graphview_keymap(ITesting *t) {
    auto keymap = KeyMappingCache::Instance().GetOrLoad("graphview_keymap");
    TR_ASSERT(t, keymap != nullptr);
    KeyPress kp = {};
    kp.isKeyValid = true;
    kp.key = 'e';
    auto zoom = keymap->ActionFromKeyPress(kp);
    TR_ASSERT(t, zoom.has_value() && (zoom->action == kAction::kActionImageZoomIn));
    MouseEvent press;
    press.kind = MouseEvent::kMouseEventKind_Press;
    press.button = MouseEvent::kButtonLeft;
    press.clicks = 2;
    auto open = keymap->ActionFromMouse(press);
    TR_ASSERT(t, open.has_value() && (open->action == kAction::kActionOpenPlaceAtClick));
    press.clicks = 1;
    TR_ASSERT(t, !keymap->ActionFromMouse(press).has_value());
#ifdef GEDIT_MACOS
    press.modifiers = Keyboard::kMod_LeftCommand;
#else
    press.modifiers = Keyboard::kMod_LeftCtrl;
#endif
    open = keymap->ActionFromMouse(press);
    TR_ASSERT(t, open.has_value() && (open->action == kAction::kActionOpenPlaceAtClick));
    return kTR_Pass;
}

// A graph can be focused only when this editor ran what wrote it - an SVG never says what to run (a cloned repo's file)
DLL_EXPORT int test_graphview_focusonlyours(ITesting *t) {
    auto path = fs::absolute(kGraph);
    auto &toolRun = Editor::Instance().GetToolRun();
    TR_ASSERT(t, !toolRun.CanFocus(path));
    TR_ASSERT(t, !toolRun.FocusOf(path).has_value());
    std::string message;
    TR_ASSERT(t, !toolRun.Focus(path, "gedit::Document", 1, message));
    TR_ASSERT(t, message.find("didn't run") != std::string::npos);
    TR_ASSERT(t, !toolRun.IsRunning());
    return kTR_Pass;
}

// The keys: Enter focuses, Backspace goes back, ] / [ a step more / less
DLL_EXPORT int test_graphview_focuskeys(ITesting *t) {
    auto keymap = KeyMappingCache::Instance().GetOrLoad("graphview_keymap");
    TR_ASSERT(t, keymap != nullptr);
    auto actionOf = [&](Keyboard::kKeyCode code, char32_t key) {
        KeyPress kp = {};
        kp.isKeyValid = true;
        kp.isSpecialKey = (code != Keyboard::kKeyCode_None);
        kp.specialKey = code;
        kp.key = key;
        auto action = keymap->ActionFromKeyPress(kp);
        return action.has_value() ? action->action : kAction::kActionNone;
    };
    TR_ASSERT(t, actionOf(Keyboard::kKeyCode_Return, 0) == kAction::kActionGraphFocus);
    TR_ASSERT(t, actionOf(Keyboard::kKeyCode_Backspace, 0) == kAction::kActionGraphBack);
    TR_ASSERT(t, actionOf(Keyboard::kKeyCode_None, U']') == kAction::kActionGraphMoreContext);
    TR_ASSERT(t, actionOf(Keyboard::kKeyCode_None, U'[') == kAction::kActionGraphLessContext);
    TR_ASSERT(t, actionOf(Keyboard::kKeyCode_None, U'l') == kAction::kActionGraphLive);
    // The image view's keys are still there
    TR_ASSERT(t, actionOf(Keyboard::kKeyCode_None, U'e') == kAction::kActionImageZoomIn);
    return kTR_Pass;
}

// What counts as a change for a live graph: the project's folders - not the runs' own output (.goatedit), not what the
// tools' git commands touch (.git): either would run it again forever
DLL_EXPORT int test_graphview_livetrigger(ITesting *t) {
    fs::path root = "/work/project";
    TR_ASSERT(t, ToolRun::IsLiveTrigger(root, root));
    TR_ASSERT(t, ToolRun::IsLiveTrigger(root / "src" / "Core", root));
    TR_ASSERT(t, ToolRun::IsLiveTrigger(root / "src" / ".goatedit_like", root));
    TR_ASSERT(t, !ToolRun::IsLiveTrigger(root / ".goatedit" / "runs", root));
    TR_ASSERT(t, !ToolRun::IsLiveTrigger(root / ".goatedit", root));
    TR_ASSERT(t, !ToolRun::IsLiveTrigger(root / ".git", root));
    TR_ASSERT(t, !ToolRun::IsLiveTrigger(root / ".git" / "refs" / "heads", root));
    TR_ASSERT(t, !ToolRun::IsLiveTrigger("/elsewhere/src", root));
    return kTR_Pass;
}

// Live only for what this editor ran; a change with no live output does nothing
DLL_EXPORT int test_graphview_liveonlyours(ITesting *t) {
    auto path = fs::absolute(kGraph);
    auto &toolRun = Editor::Instance().GetToolRun();
    TR_ASSERT(t, !toolRun.SetLive(path, true));
    TR_ASSERT(t, !toolRun.IsLive(path));
    TR_ASSERT(t, toolRun.SetLive(path, false));
    toolRun.OnFoldersChanged({fs::path("/work/project/src")}, "/work/project");
    TR_ASSERT(t, !toolRun.IsRunning());
    return kTR_Pass;
}

namespace {
    // A Graphviz-shaped drawing: boxes {name: rows}, edges 'a->b'
    SvgDocument::Ref SmallGraph(const std::vector<std::pair<std::string, std::vector<std::string>>> &boxes,
                                const std::vector<std::string> &edges) {
        std::string text = "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 400 400\"><g id=\"graph0\" class=\"graph\">";
        float y = 10.0f;
        for (auto &[name, rows] : boxes) {
            text += "<g id=\"type:" + name + "\" class=\"node\"><title>" + name + "</title>";
            text += "<polygon fill=\"#e0f0e0\" stroke=\"#000000\" points=\"10," + std::to_string(y) + " 200," + std::to_string(y) +
                    " 200," + std::to_string(y + 60) + " 10," + std::to_string(y + 60) + "\"/>";
            text += "<text x=\"20\" y=\"" + std::to_string(y + 14) + "\" font-size=\"10\" fill=\"#000000\">" + name + "</text>";
            float rowY = y + 28;
            for (auto &row : rows) {
                text += "<text x=\"20\" y=\"" + std::to_string(rowY) + "\" font-size=\"9\" fill=\"#000000\">" + row + "</text>";
                rowY += 11;
            }
            text += "</g>";
            y += 80;
        }
        for (auto &edge : edges) {
            text += "<g class=\"edge\"><title>" + edge + "</title><path fill=\"none\" stroke=\"#000000\" d=\"M5,5 L50,50\"/></g>";
        }
        text += "</g></svg>";
        SvgDocument::Error error;
        return SvgDocument::Parse(text, error);
    }
}

// What an update added, by name: a new box, a new row in a box that was there, a new edge - and nothing for a drawing
// that shares no box with the one before (another graph opened in the same view)
DLL_EXPORT int test_graphview_fresh(ITesting *t) {
    auto before = SmallGraph({{"Camera", {"+ RayAt()"}}, {"Scene", {"+ Add()"}}}, {"Scene->Camera"});
    auto now = SmallGraph({{"Camera", {"+ RayAt()", "+ Focus()"}}, {"Scene", {"+ Add()"}}, {"Material", {"+ Scatter()"}}},
                          {"Scene->Camera", "Scene->Material"});
    TR_ASSERT(t, (before != nullptr) && (now != nullptr));

    auto keysBefore = GraphView::KeysOf(*before);
    TR_ASSERT(t, keysBefore.nodes.size() == 2);
    TR_ASSERT(t, keysBefore.nodes["Camera"].contains(U"+ RayAt()"));
    TR_ASSERT(t, keysBefore.edges.contains("Scene->Camera"));

    auto fresh = GraphView::FreshIn(keysBefore, GraphView::KeysOf(*now));
    TR_ASSERT(t, fresh.nodes == std::set<std::string>({"Material"}));
    TR_ASSERT(t, fresh.rows.size() == 1);
    TR_ASSERT(t, fresh.rows["Camera"] == std::set<std::u32string>({U"+ Focus()"}));
    TR_ASSERT(t, fresh.edges == std::set<std::string>({"Scene->Material"}));

    // The same drawing again adds nothing
    TR_ASSERT(t, GraphView::FreshIn(GraphView::KeysOf(*now), GraphView::KeysOf(*now)).IsEmpty());
    // Another graph: nothing in common, nothing flashes
    auto other = SmallGraph({{"Foo", {}}, {"Bar", {}}}, {"Foo->Bar"});
    TR_ASSERT(t, GraphView::FreshIn(keysBefore, GraphView::KeysOf(*other)).IsEmpty());
    return kTR_Pass;
}

// Full at first, held a moment, then down to nothing at kFreshFlashMs - never above 1 or below 0
DLL_EXPORT int test_graphview_flash(ITesting *t) {
    TR_ASSERT(t, GraphView::FlashAt(0) == 1.0f);
    TR_ASSERT(t, GraphView::FlashAt(GraphView::kFreshFlashMs / 10) == 1.0f);
    float last = 1.0f;
    for (int ms = 0; ms <= GraphView::kFreshFlashMs; ms += 50) {
        auto flash = GraphView::FlashAt(ms);
        TR_ASSERT(t, (flash >= 0.0f) && (flash <= 1.0f) && (flash <= last));
        last = flash;
    }
    TR_ASSERT(t, GraphView::FlashAt(GraphView::kFreshFlashMs) == 0.0f);
    TR_ASSERT(t, GraphView::FlashAt(-5) == 0.0f);
    return kTR_Pass;
}

// #117: the commits a graph compares, from its root group's classes as Graphviz writes them ('-' as '&#45;'); only full
// shas count, and only on the goatedit graph's own group
DLL_EXPORT int test_graphview_commits(ITesting *t) {
    auto base = std::string(40, 'a');
    auto head = std::string("1c0ba20c04dd734f487d2203b596c5c6740a3c36");
    auto svg = [](const std::string &classes) {
        return "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\"><g id=\"graphdiff\" class=\"" + classes +
               "\"><g class=\"base&#45;" + std::string(40, 'b') + "\"><rect width=\"1\" height=\"1\"/></g></g></svg>";
    };
    SvgDocument::Error error;
    std::string gotBase, gotHead;
    auto both = SvgDocument::Parse(svg("graph goatedit&#45;graph format&#45;1 base&#45;" + base + " head&#45;" + head), error);
    TR_ASSERT(t, both != nullptr);
    TR_ASSERT(t, GraphView::CommitsOf(*both, gotBase, gotHead));
    TR_ASSERT(t, (gotBase == base) && (gotHead == head));
    // The work tree: no head
    auto workTree = SvgDocument::Parse(svg("graph goatedit&#45;graph base&#45;" + base), error);
    TR_ASSERT(t, GraphView::CommitsOf(*workTree, gotBase, gotHead) && (gotBase == base) && gotHead.empty());
    // Not a sha; not the goatedit graph (the inner group's class doesn't count)
    auto shortSha = SvgDocument::Parse(svg("graph goatedit&#45;graph base&#45;1c0ba20"), error);
    TR_ASSERT(t, !GraphView::CommitsOf(*shortSha, gotBase, gotHead));
    auto other = SvgDocument::Parse(svg("graph"), error);
    TR_ASSERT(t, !GraphView::CommitsOf(*other, gotBase, gotHead));
    return kTR_Pass;
}

// The graph's commit list: the whole range first whatever is typed, the commit drawn now selected
namespace {
    class CommitListProbe : public CommitListModal {
    public:
        using CommitListModal::CommitListModal;
        std::vector<std::u32string> Rows(const std::u32string &query) {
            return OnQuery(query);
        }
        int Initial(const std::u32string &query) {
            return OnInitialRow(query);
        }
        std::u32string Detail(int idxRow) {
            return OnRowDetail(idxRow);
        }
    };
}

DLL_EXPORT int test_graphview_commitlist(ITesting *t) {
    std::vector<GitRevision::Commit> commits = {{std::string(40, 'c'), "ccccccc", "2026-12-30", "third: loops"},
                                                {std::string(40, 'b'), "bbbbbbb", "2026-12-29", "second: pipes"},
                                                {std::string(40, 'a'), "aaaaaaa", "2026-12-28", "first: filter"}};
    CommitListProbe list("Commits", U"all of them", commits, 1, [](int) {});
    auto rows = list.Rows(U"");
    TR_ASSERT(t, rows.size() == 4);
    TR_ASSERT(t, rows[0] == U"all of them");
    TR_ASSERT(t, rows[2] == U"bbbbbbb  second: pipes");
    TR_ASSERT(t, list.Initial(U"") == 2);
    TR_ASSERT(t, list.Detail(2) == U"2/3  2026-12-29");
    TR_ASSERT(t, list.Detail(0).empty());
    auto filtered = list.Rows(U"pipes");
    TR_ASSERT(t, (filtered.size() == 2) && (filtered[0] == U"all of them"));
    CommitListProbe whole("Commits", U"all of them", commits, -1, [](int) {});
    whole.Rows(U"");
    TR_ASSERT(t, whole.Initial(U"") == 0);
    return kTR_Pass;
}
