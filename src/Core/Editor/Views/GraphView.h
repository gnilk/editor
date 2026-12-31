//
// GraphView - an SVG document drawn (docs/graph-view.md, hitlist #72): the view of the Graph view mode, a sibling of
// ImageView. The document's buffer is text (the SVG's XML - Text mode edits it); this view parses it into an
// SvgDocument when the buffer's revision changes and draws the shapes with DrawContext's pixel calls - lines, convex
// polygons and text at a size of its own - so text stays sharp at any zoom. Zoom and pan are ImageView's
// (ImageViewport, the image view's keymap, the wheel, a pinch, a drag); 100 % is a point of the drawing per logical
// pixel. Where the draw context draws no pixels (the ANSI backend) it says what the drawing is instead.
//
// A graph the tools write (the root group's class 'goatedit-graph') says so on the status line; any other SVG draws as
// far as the part of SVG SvgDocument reads goes, and the status line counts what it left out.
//
// Interaction (step 3): a double-click or Cmd / Ctrl+click (graphview_keymap's 'mouse:', OpenPlaceAtClick) opens what
// the link under the pointer names - 'src/Core/Document.h#L20', from the project root (else the SVG's folder). The
// pointer over a box (a Graphviz node) highlights it, the edges at it and the boxes at their other ends, dims the rest,
// and shows the tooltip of the innermost link under it. Detail by zoom: zoomed out until a box's title would be smaller
// than kReadableTextPixels, the box shows only its name, as large as reads and fits the box; its rows come back zoomed in.
//
// Expanding (step 4): Enter on the box under the pointer has the tool that wrote the graph run again around it
// (ToolRun::Focus - the recipe's 'focus:', never anything the file says); ] / [ a step more / less around the focus;
// Backspace opens the graph before - a stack of the files this view came from.
//
// Live (step 5): L has the run that wrote the graph run again whenever the code changes (ToolRun's live outputs - the
// folder monitor, debounced); the graph reloads where it is, and the status line says 'live'.
//
// Commits (#117): a graph whose recipe has 'commit:' (featurediff, graphdiff) names the commits it compares in its root
// group ('base-<sha>', 'head-<sha>'). C lists the commits between them (git, newest first, the first row the whole
// range) and Enter draws the range up to one - from the base, so stepping is the build-up (ToolRun::DrawCommit); N / P
// the commit after / before the one drawn - from the whole range N starts at the first, P at the last; N past the last
// is the whole range again. B switches to the commit alone (against the one before it) and back; N / P / C keep the
// way the graph in front is drawn. The status line says 'up to commit 3/12' / 'commit 3/12 alone'. Each goes on the
// back stack, so Backspace walks back.
//
// What an update added (the raytracer trial, 2026-12-30): when the same file is drawn again, the boxes, rows and edges
// that weren't in the drawing before flash amber and fade to their own colours (kFreshFlashMs), then keep a dot until
// an update adds something else - in a picture of thirty types, the two the agent just made. Compared by name: a box by
// its Graphviz node name, a row by its text in that box, an edge by its title. A first drawing, or one that shares no
// box with the one before (another graph), adds nothing.
//
#ifndef GEDIT_GRAPHVIEW_H
#define GEDIT_GRAPHVIEW_H

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "Core/Document.h"
#include "Core/Git/GitRevision.h"
#include "Core/ImageViewport.h"
#include "Core/Timer.h"
#include "Core/UI/Graphics/Svg/SvgDocument.h"
#include "Core/UI/Views/ViewBase.h"

namespace gedit {

    class GraphView : public ViewBase {
    public:
        // Text smaller than this many screen pixels isn't drawn - it would be a smudge
        static constexpr float kMinTextPixels = 5.0f;
        // A key's pan step, of the view's extent along that axis; a big one (Shift, PgUp / PgDn)
        static constexpr float kPanStep = 0.1f;
        static constexpr float kBigPanStep = 0.8f;
        // A wheel notch pans this many cells and zooms by this factor (with Alt) - as the image view
        static constexpr float kWheelPanCells = 3.0f;
        static constexpr float kWheelZoomFactor = 1.41421356f;
        // Logical pixels: a box's name below this shows alone, at this size; a tooltip's text
        static constexpr float kReadableTextPixels = 10.0f;
        static constexpr float kTooltipTextPixels = 12.0f;
        // What is left of what the hover dims
        static constexpr float kDimAlpha = 0.18f;
        // What an update added: how long it flashes, how often it is redrawn meanwhile
        static constexpr int kFreshFlashMs = 2000;
        static constexpr int kFreshFrameMs = 33;

        // Where the drawing is on the screen: a point of the drawing (document units) to the view's screen pixels
        struct Mapping {
            ImageViewport::Placement placement;
            float density = 1.0f;       // screen pixels per document unit at 100 %

            PixelPoint ToScreen(const PixelPoint &point) const {
                return {placement.dst.x + (point.x * density - placement.src.x) * placement.scale,
                        placement.dst.y + (point.y * density - placement.src.y) * placement.scale};
            }
            float ToScreenLength(float length) const {
                return length * density * placement.scale;
            }
            PixelRect ToScreen(const PixelRect &rect) const {
                auto topLeft = ToScreen(PixelPoint{rect.x, rect.y});
                return {topLeft.x, topLeft.y, ToScreenLength(rect.width), ToScreenLength(rect.height)};
            }
            // The point of the drawing under a screen point
            PixelPoint ToDrawing(const PixelPoint &screen) const {
                auto scale = (placement.scale > 0.0f) ? placement.scale : 1.0f;
                return {((screen.x - placement.dst.x) / scale + placement.src.x) / density,
                        ((screen.y - placement.dst.y) / scale + placement.src.y) / density};
            }
        };

        // A drawing by name: each box (Graphviz node name) with its texts, each edge's title
        struct GraphKeys {
            std::map<std::string, std::set<std::u32string>> nodes;
            std::set<std::string> edges;
        };
        // What one drawing has that the one before it hadn't - by name, so it is found again in a later drawing
        struct Fresh {
            std::set<std::string> nodes;
            std::map<std::string, std::set<std::u32string>> rows;  // a new text in a box that was there before
            std::set<std::string> edges;
            bool IsEmpty() const {
                return nodes.empty() && rows.empty() && edges.empty();
            }
        };

        // What hovering a box lights up: the box, the edges at it, the boxes at their other ends - group indices
        struct Highlight {
            int node = -1;
            std::vector<bool> isLit;            // by group
            bool IsActive() const {
                return node >= 0;
            }
        };

    public:
        GraphView() = default;
        explicit GraphView(const Rect &viewArea) : ViewBase(viewArea) {
        }
        virtual ~GraphView() = default;

        void InitView() override;
        void ReInitView() override;

        void SetDocument(Document::Ref newDocument);
        // The zoom (ImageViewport's: 0 is fit) and the point at the view's centre - the document's, as last left
        float Zoom() const {
            return zoom;
        }
        const PixelPoint &Centre() const {
            return centre;
        }

        const std::u32string &GetStatusBarAbbreviation() override {
            static std::u32string abbr = U"GRF";
            return abbr;
        }
        std::pair<std::u32string, std::u32string> GetStatusBarInfo() override;

        bool OnAction(const EditorAction &kpAction) override;
        bool OnMouseEvent(const MouseEvent &mouseEvent) override;
        void OnMouseDrag(const MouseEvent &mouseEvent) override;
        bool KeepsDragAfterPress(const MouseEvent &press) override {
            return press.button == MouseEvent::kButtonLeft;
        }
        bool IsSubCellDrag() const override {
            return true;
        }
        bool WantsHover() const override {
            return true;
        }

        // The drawing of the document's text: parsed again only when the buffer changed; null (and Problem() says why)
        // when there is no text buffer or it isn't SVG
        SvgDocument::Ref Drawing();
        // Why there is no drawing; empty when there is one
        const std::string &Problem() const {
            return problem;
        }
        // "graph · 19 types", "SVG · 3 elements not drawn" - what the status line and the cell fallback say
        static std::u32string Describe(const SvgDocument &drawing);
        // The height to draw a text at so it fits 'available' pixels: 'height', or less when the text measured at it
        // ('measured' pixels wide) is wider - a cell's text drawn in another face than the one the layout measured
        static float FitTextHeight(float height, float measured, float available);
        // The dashes of 'pattern' (on, off, ... in screen pixels) along a - b, starting 'phase' into the pattern; the
        // phase at b is returned, so a run's dashes carry on round a corner
        static float DashSegment(const PixelPoint &a, const PixelPoint &b, const std::vector<float> &pattern, float phase,
                                 std::vector<std::pair<PixelPoint, PixelPoint>> &out);
        // 'src/Core/Document.h#L20' -> the path and line 20; no '#L': line 0. False for a web link or nothing
        static bool ParseLink(const std::string &href, std::string &path, size_t &line);
        // Graphviz's edge title 'tail->head' ('--' undirected): the two node names; false when it isn't one
        static bool EdgeEnds(const std::string &title, std::string &tail, std::string &head);
        // The node 'node' (a group index) and what it is joined to, lit; everything else of a node or an edge dimmed
        static Highlight HighlightOf(const SvgDocument &drawing, int node);
        // The boxes, their texts and the edges of a drawing, by name
        static GraphKeys KeysOf(const SvgDocument &drawing);
        // What 'now' added to 'before'; empty when they share no box - another graph, not an update of this one
        static Fresh FreshIn(const GraphKeys &before, const GraphKeys &now);
        // How strong the flash is 'elapsedMs' after an update: 1 held briefly, then down to 0 at kFreshFlashMs
        static float FlashAt(int64_t elapsedMs);
        // The node or edge group a shape belongs to (walking out), -1 for the rest (the background, a folder)
        static int OwnerOf(const SvgDocument &drawing, const SvgDocument::Shape &shape);
        // A node's title: its first text - Graphviz writes a box's title cell first; -1 when it has none
        static int TitleOf(const SvgDocument &drawing, int node);
        // The commits a tool's graph compares: its root group's 'base-<sha>' and 'head-<sha>' (full shas only; head
        // empty for the work tree). False when it names no base
        static bool CommitsOf(const SvgDocument &drawing, std::string &outBase, std::string &outHead);
        // Where a link leads: the path from the project root if the file is there, else from 'base' (the SVG's folder);
        // empty when neither has it
        static std::string ResolveLink(const std::string &path, const std::filesystem::path &root, const std::filesystem::path &base);

    protected:
        void OnActivate(bool isActivated) override;
        std::string KeymapName() const override;
        void DrawViewContents() override;

    private:
        struct Extents {
            PixelSize drawing;          // the drawing's size at 100 %, screen pixels
            PixelSize view;
            bool IsEmpty() const {
                return drawing.IsEmpty() || view.IsEmpty();
            }
        };

    private:
        bool OnGraphAction(kAction action);
        void FocusOnHovered();
        void ChangeSteps(int delta);
        void RunFocus(const std::string &node, int steps);
        void GoBack();
        void ToggleLive();
        using RangeDelegate = std::function<void(const std::vector<GitRevision::Commit> &commits, int current,
                                                 const std::filesystem::path &whole)>;
        void WithCommits(RangeDelegate then);
        void ShowCommits();
        void StepCommit(int delta);
        void DrawCommitAt(const std::vector<GitRevision::Commit> &commits, int index);
        void ToggleCommitAlone();
        bool IsCommitAloneShown() const;
        void OpenWhole(const std::filesystem::path &whole);
        bool OnZoomAction(kAction action);
        bool OnPanAction(const EditorAction &kpAction);
        void OnWheel(const MouseEvent &mouseEvent);
        void ZoomTo(float newZoom, const PixelPoint &anchor);
        void PanBy(const PixelPoint &screenDelta);
        void StorePlace();
        Extents CurrentExtents();
        float Density() const;
        PixelPoint PointerInView(const MouseEvent &mouseEvent);
        static std::string BufferText(TextBuffer &textBuffer);
        void DrawShapes(const DrawContext &dc, const SvgDocument &drawing, const Mapping &mapping);
        void DrawArea(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, float alpha, float widthFactor);
        void DrawRuns(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, bool isClosed, float alpha, float widthFactor);
        void DrawTextShape(const DrawContext &dc, const SvgDocument::Shape &shape, const Mapping &mapping, float alpha);
        void DrawCells(const DrawContext &dc, const std::vector<std::u32string> &lines);
        void DrawNodeName(const DrawContext &dc, const SvgDocument &drawing, const SvgDocument::Shape &title, int node, const Mapping &mapping, float alpha);
        void DrawTooltip(const DrawContext &dc, const std::string &text);
        Mapping CurrentMapping();
        void OpenLinkAt(const PixelPoint &viewPoint);
        void UpdateHover(const PixelPoint &viewPoint);
        void ClearHover();
        static float HitTolerance(const Mapping &mapping);
        void Prepare(const SvgDocument &drawing);
        void NoteUpdate(const SvgDocument &drawing);
        void MarkFresh(const SvgDocument &drawing);
        float CurrentFlash() const;
        void DrawFreshRow(const DrawContext &dc, const SvgDocument &drawing, const SvgDocument::Shape &text, int node,
                          const Mapping &mapping, float flash);
        void DrawFreshMarkers(const DrawContext &dc, const SvgDocument &drawing, const Mapping &mapping);
        void ScheduleFreshFrame();

    private:
        Document::Ref document;
        SvgDocument::Ref drawing;
        TextBuffer *parsedBuffer = nullptr;     // what 'drawing' was parsed from, at 'parsedRevision'
        uint64_t parsedRevision = 0;
        std::string problem;
        float zoom = ImageViewport::kZoomFit;
        PixelPoint centre = {};
        PixelPoint dragFrom = {};
        PixelPoint pressPoint = {};             // the last press, view pixels - what OpenPlaceAtClick opens
        // The hover: where the pointer is (view pixels), the link under it, what it lights
        bool isHovering = false;
        PixelPoint hoverPoint = {};
        int hoveredLink = -1;
        Highlight highlight;
        // Per drawing (Prepare): each shape's node / edge group, each node's title shape
        const SvgDocument *prepared = nullptr;
        std::vector<int> shapeOwners;
        std::vector<int> nodeTitles;            // by group, -1 when not a node or no title
        // The graphs a focus left, the last on top - Backspace opens it again
        std::vector<std::filesystem::path> backStack;
        bool isCommitAlone = false;                 // B: N / P / C draw a commit alone, else the range up to it
        // What the last update that added something added: the keys of the drawing before (of 'keysDocument'), what is
        // new by name, by group / shape index in the drawing prepared, when it came, the timer redrawing the flash
        GraphKeys previousKeys;
        const Document *keysDocument = nullptr;
        Fresh fresh;
        std::vector<bool> freshGroups;          // by group: a new box or edge
        std::vector<bool> freshTexts;           // by shape: a new row's text in a box that was there before
        std::chrono::steady_clock::time_point freshSince = {};
        Timer::Ref freshTimer;
    };
}

#endif //GEDIT_GRAPHVIEW_H
