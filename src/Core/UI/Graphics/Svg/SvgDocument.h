//
// SvgDocument - an SVG file as shapes to draw (docs/graph-view.md, hitlist #72): the part of SVG Graphviz writes, read
// with gnilk/Marshalling's XML parser, every coordinate through its transforms into the document's own units (the
// viewBox's). Curves are flattened into line runs and ellipses into polygons, so a draw context with lines, convex
// polygons and text draws all of it. Plain data, no screen - the graph view reads it, the tests check it.
//
// Read: g (transform: matrix / translate / scale / rotate), a (href / xlink:href, xlink:title), title (the group's),
// rect, circle, ellipse, line, polyline, polygon, path (M L H V C S Q T Z, absolute and relative), text (x, y,
// text-anchor, font-size, font-family, font-weight, font-style). Paint: fill / stroke as #rgb, #rrggbb, a named colour,
// none; fill-opacity / stroke-opacity; stroke-width; stroke-dasharray. Anything else (image, use, gradients, CSS, tspan
// positions) is counted in UnsupportedCount and left out - the view says the drawing is partial.
//
// Groups and links nest: a shape knows its innermost group and link, each group / link its parent, so a hit on a row
// finds the row's link and the node around it. Bounds are the union of what a group or link holds, in document units.
//
#ifndef GEDIT_SVGDOCUMENT_H
#define GEDIT_SVGDOCUMENT_H

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "Core/ColorRGBA.h"
#include "Core/UI/Graphics/Pixels.h"

namespace gedit {

    class SvgDocument {
    public:
        using Ref = std::shared_ptr<SvgDocument>;

        enum class kShape {
            kArea,          // a filled and / or stroked outline: rect, circle, ellipse, polygon, a closed path
            kLines,         // stroked line runs only: line, polyline, an open path
            kText,
        };

        enum class kAnchor {
            kStart,
            kMiddle,
            kEnd,
        };

        struct Paint {
            bool isSet = false;     // 'none' or not given
            ColorRGBA colour;
        };

        struct Shape {
            kShape kind = kShape::kArea;
            // kArea: one outline per subpath (closed - the last point isn't the first again); kLines: one run per subpath
            std::vector<std::vector<PixelPoint>> runs;
            Paint fill;
            Paint stroke;
            float strokeWidth = 1.0f;           // in document units, scaled by the transform
            std::vector<float> dashes;          // on, off, ... in document units; empty: solid
            // kText: the baseline's anchor point, the text, its size in document units
            PixelPoint position;
            std::u32string text;
            kAnchor anchor = kAnchor::kStart;
            float fontSize = 14.0f;
            std::string fontFamily;
            bool isBold = false;
            bool isItalic = false;
            int group = -1;                     // innermost group (index into Groups), -1: none
            int link = -1;                      // innermost link (index into Links), -1: none
            PixelRect bounds;                   // a text's is an estimate (no font here): fontSize tall, 0.6 em per char
            // kText: how wide it may be drawn before it meets the edge of the box it is in (its link's outline - a table
            // cell) or the next text on its baseline; INFINITY when nothing limits it. A text drawn in another face than
            // the one the layout measured shrinks to this.
            float room = INFINITY;
        };

        struct Group {
            std::string id;
            std::vector<std::string> classes;
            std::string title;                  // the text of its <title> child
            int parent = -1;
            PixelRect bounds;                   // all it draws, nested groups included - texts by their estimate
            // Its outlines' and lines' bounds - a box without the text that spills out of it; 'bounds' without one
            PixelRect outline;
            bool hasOutline = false;
            bool HasClass(const std::string &name) const;
        };

        struct Link {
            std::string href;
            std::string title;                  // xlink:title - a tooltip
            int group = -1;                     // the group it is in
            int parent = -1;                    // the link around it
            // What it draws: its outlines' and lines' bounds (a table cell's rectangle), its texts' only when it has no
            // other shape - a text's bounds are an estimate
            PixelRect bounds;
            bool hasOutline = false;            // 'bounds' are outlines / lines
        };

        struct Error {
            std::string reason;                 // empty: no error
            size_t line = 0;
            size_t column = 0;
        };

    public:
        // Null with 'error' set when the text isn't XML or has no <svg>
        static Ref Parse(const std::string &text, Error &error);

        // The drawing's size in document units: the viewBox's, else width / height
        const PixelSize &Size() const {
            return size;
        }
        // In paint order
        const std::vector<Shape> &Shapes() const {
            return shapes;
        }
        const std::vector<Group> &Groups() const {
            return groups;
        }
        const std::vector<Link> &Links() const {
            return links;
        }
        // Elements left out because they aren't read (see above)
        size_t UnsupportedCount() const {
            return unsupportedCount;
        }
        // The group with this id, -1 when none
        int FindGroup(const std::string &id) const;
        // The link of what is drawn at 'point' (document units): inside an outline, within 'tolerance' of a line, over a
        // text - the innermost link (a row's before the box around it), the topmost shape on a tie; -1 when none. An
        // edge is hit on its line, not anywhere in the rectangle around its curve.
        int LinkAt(const PixelPoint &point, float tolerance = 2.0f) const;
        // Is 'point' on the shape - as LinkAt hits it
        static bool IsOnShape(const Shape &shape, const PixelPoint &point, float tolerance);
        // The innermost group with the class 'className' whose outline holds 'point'; -1 when none
        int GroupAt(const PixelPoint &point, const std::string &className) const;
        // How many groups / links 'index' is inside - innermost is deepest
        int GroupDepth(int group) const;
        int LinkDepth(int link) const;

    public:
        // A flattened cubic Bézier from p0 (not included) to p3, segments by length - exposed for the tests
        static void FlattenCubic(std::vector<PixelPoint> &out, const PixelPoint &p0, const PixelPoint &p1,
                                 const PixelPoint &p2, const PixelPoint &p3);
        // '#rgb', '#rrggbb', a named colour; false for none / an unknown name
        static bool ParseColour(const std::string &text, ColorRGBA &colour);

    private:
        class Reader;
        friend class Reader;

        void MeasureTextRoom();

    private:
        PixelSize size;
        std::vector<Shape> shapes;
        std::vector<Group> groups;
        std::vector<Link> links;
        size_t unsupportedCount = 0;
    };

}

#endif //GEDIT_SVGDOCUMENT_H
