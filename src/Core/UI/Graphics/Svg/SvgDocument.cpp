//
// SvgDocument - see SvgDocument.h
//
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <unordered_map>

#include "XMLParser.h"

#include "Core/UnicodeHelper.h"
#include "SvgDocument.h"

using namespace gedit;

namespace {
    // x' = a x + c y + e, y' = b x + d y + f - SVG's matrix(a b c d e f)
    struct Affine {
        float a = 1.0f, b = 0.0f, c = 0.0f, d = 1.0f, e = 0.0f, f = 0.0f;

        PixelPoint Apply(const PixelPoint &p) const {
            return {a * p.x + c * p.y + e, b * p.x + d * p.y + f};
        }
        // This, then 'inner' first: a point in the inner system goes through inner, then this
        Affine Then(const Affine &inner) const {
            return {a * inner.a + c * inner.b, b * inner.a + d * inner.b,
                    a * inner.c + c * inner.d, b * inner.c + d * inner.d,
                    a * inner.e + c * inner.f + e, b * inner.e + d * inner.f + f};
        }
        // How much a length grows - the mean of the axes' scales
        float Scale() const {
            return std::sqrt(std::fabs(a * d - b * c));
        }
    };

    // What a shape inherits from the groups around it
    struct Style {
        std::string fill = "black";
        std::string stroke = "none";
        float fillOpacity = 1.0f;
        float strokeOpacity = 1.0f;
        float strokeWidth = 1.0f;
        std::string dashArray = "none";
        float fontSize = 14.0f;
        std::string fontFamily;
        std::string fontWeight = "normal";
        std::string fontStyle = "normal";
        std::string textAnchor = "start";
    };

    // Numbers out of an attribute: separated by spaces and / or commas, or by a sign or a second '.' ('10-5', '.5.5')
    class NumberReader {
    public:
        explicit NumberReader(const std::string &useText) : text(useText) {
        }

        bool Next(float &value) {
            SkipSeparators();
            if (pos >= text.size()) {
                return false;
            }
            const char *start = text.c_str() + pos;
            char *end = nullptr;
            value = std::strtof(start, &end);
            if (end == start) {
                return false;
            }
            pos += (size_t)(end - start);
            return true;
        }
        // A path's command letter, if that is what comes next
        bool NextCommand(char &command) {
            SkipSeparators();
            if ((pos < text.size()) && std::isalpha((unsigned char)text[pos]) && (text[pos] != 'e') && (text[pos] != 'E')) {
                command = text[pos++];
                return true;
            }
            return false;
        }
        bool AtNumber() {
            SkipSeparators();
            if (pos >= text.size()) {
                return false;
            }
            auto ch = text[pos];
            return std::isdigit((unsigned char)ch) || (ch == '-') || (ch == '+') || (ch == '.');
        }
        bool AtEnd() {
            SkipSeparators();
            return pos >= text.size();
        }

    private:
        void SkipSeparators() {
            while ((pos < text.size()) && (std::isspace((unsigned char)text[pos]) || (text[pos] == ','))) {
                pos++;
            }
        }

    private:
        const std::string &text;
        size_t pos = 0;
    };

    std::vector<float> Numbers(const std::string &text) {
        std::vector<float> out;
        NumberReader reader(text);
        float value = 0.0f;
        while (reader.Next(value)) {
            out.push_back(value);
        }
        return out;
    }

    // 'translate(4 153) scale(1 1)' - applied right to left, as SVG reads a list
    Affine ParseTransform(const std::string &text) {
        Affine out;
        size_t pos = 0;
        while (pos < text.size()) {
            auto open = text.find('(', pos);
            auto close = (open == std::string::npos) ? std::string::npos : text.find(')', open);
            if (close == std::string::npos) {
                break;
            }
            auto name = text.substr(pos, open - pos);
            name.erase(std::remove_if(name.begin(), name.end(), [](unsigned char ch) {
                return std::isspace(ch) || (ch == ',');
            }), name.end());
            auto args = Numbers(text.substr(open + 1, close - open - 1));
            Affine step;
            if ((name == "matrix") && (args.size() == 6)) {
                step = {args[0], args[1], args[2], args[3], args[4], args[5]};
            } else if ((name == "translate") && !args.empty()) {
                step.e = args[0];
                step.f = (args.size() > 1) ? args[1] : 0.0f;
            } else if ((name == "scale") && !args.empty()) {
                step.a = args[0];
                step.d = (args.size() > 1) ? args[1] : args[0];
            } else if ((name == "rotate") && !args.empty()) {
                auto radians = args[0] * (float)M_PI / 180.0f;
                Affine rotation = {std::cos(radians), std::sin(radians), -std::sin(radians), std::cos(radians), 0.0f, 0.0f};
                if (args.size() == 3) {
                    Affine to = {1, 0, 0, 1, args[1], args[2]};
                    Affine back = {1, 0, 0, 1, -args[1], -args[2]};
                    rotation = to.Then(rotation).Then(back);
                }
                step = rotation;
            } else if ((name == "skewX") && !args.empty()) {
                step.c = std::tan(args[0] * (float)M_PI / 180.0f);
            } else if ((name == "skewY") && !args.empty()) {
                step.b = std::tan(args[0] * (float)M_PI / 180.0f);
            }
            out = out.Then(step);
            pos = close + 1;
        }
        return out;
    }

    std::vector<std::string> SplitWords(const std::string &text) {
        std::vector<std::string> out;
        size_t pos = 0;
        while (pos < text.size()) {
            while ((pos < text.size()) && std::isspace((unsigned char)text[pos])) {
                pos++;
            }
            auto start = pos;
            while ((pos < text.size()) && !std::isspace((unsigned char)text[pos])) {
                pos++;
            }
            if (pos > start) {
                out.push_back(text.substr(start, pos - start));
            }
        }
        return out;
    }

    // 'svg:rect' -> 'rect'
    std::string LocalName(const std::string &name) {
        auto colon = name.find(':');
        return (colon == std::string::npos) ? name : name.substr(colon + 1);
    }

    PixelRect BoundsOf(const std::vector<std::vector<PixelPoint>> &runs) {
        float left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
        for (auto &run : runs) {
            for (auto &p : run) {
                left = std::min(left, p.x);
                top = std::min(top, p.y);
                right = std::max(right, p.x);
                bottom = std::max(bottom, p.y);
            }
        }
        if (left > right) {
            return {};
        }
        return {left, top, right - left, bottom - top};
    }

    PixelRect Union(const PixelRect &a, const PixelRect &b) {
        if ((a.width <= 0.0f) && (a.height <= 0.0f) && (a.x == 0.0f) && (a.y == 0.0f)) {
            return b;
        }
        auto left = std::min(a.x, b.x);
        auto top = std::min(a.y, b.y);
        return {left, top, std::max(a.Right(), b.Right()) - left, std::max(a.Bottom(), b.Bottom()) - top};
    }

    // The elements that draw nothing and are fine to skip
    bool IsQuietElement(const std::string &name) {
        return (name == "title") || (name == "desc") || (name == "metadata");
    }
}

// Walks the XML tree: the transform and style stack, the current group and link
class SvgDocument::Reader {
public:
    explicit Reader(SvgDocument &useDocument) : document(useDocument) {
    }

    void ReadChildren(gnilk::xml::Tag::Ref tag, const Affine &transform, const Style &style, int group, int link) {
        for (auto &child : tag->GetChildren()) {
            ReadElement(child, transform, style, group, link);
        }
    }

private:
    void ReadElement(gnilk::xml::Tag::Ref tag, const Affine &parentTransform, const Style &parentStyle, int group, int link) {
        auto name = LocalName(tag->GetName());
        if (IsQuietElement(name)) {
            if ((name == "title") && (group >= 0) && document.groups[group].title.empty()) {
                document.groups[group].title = tag->GetTrimmedContent();
            }
            return;
        }
        auto transform = parentTransform;
        if (tag->HasAttribute("transform")) {
            transform = parentTransform.Then(ParseTransform(tag->GetAttributeValue("transform", "")));
        }
        auto style = StyleOf(tag, parentStyle);

        if (name == "g") {
            Group newGroup;
            newGroup.id = tag->GetAttributeValue("id", "");
            newGroup.classes = SplitWords(tag->GetAttributeValue("class", ""));
            newGroup.parent = group;
            document.groups.push_back(newGroup);
            ReadChildren(tag, transform, style, (int)document.groups.size() - 1, link);
        } else if (name == "a") {
            Link newLink;
            newLink.href = tag->HasAttribute("xlink:href") ? tag->GetAttributeValue("xlink:href", "") : tag->GetAttributeValue("href", "");
            newLink.title = tag->GetAttributeValue("xlink:title", "");
            newLink.group = group;
            newLink.parent = link;
            document.links.push_back(newLink);
            ReadChildren(tag, transform, style, group, (int)document.links.size() - 1);
        } else if (name == "text") {
            ReadText(tag, transform, style, group, link);
        } else if (!ReadShape(name, tag, transform, style, group, link)) {
            document.unsupportedCount++;
        }
    }

    // Presentation attributes override what is inherited
    static Style StyleOf(gnilk::xml::Tag::Ref tag, const Style &parent) {
        auto style = parent;
        auto text = [&](const char *attribute, std::string &field) {
            if (tag->HasAttribute(attribute)) {
                field = tag->GetAttributeValue(attribute, field);
            }
        };
        auto number = [&](const char *attribute, float &field) {
            if (tag->HasAttribute(attribute)) {
                field = std::strtof(tag->GetAttributeValue(attribute, "").c_str(), nullptr);
            }
        };
        text("fill", style.fill);
        text("stroke", style.stroke);
        number("fill-opacity", style.fillOpacity);
        number("stroke-opacity", style.strokeOpacity);
        number("stroke-width", style.strokeWidth);
        text("stroke-dasharray", style.dashArray);
        number("font-size", style.fontSize);
        text("font-family", style.fontFamily);
        text("font-weight", style.fontWeight);
        text("font-style", style.fontStyle);
        text("text-anchor", style.textAnchor);
        return style;
    }

    bool ReadShape(const std::string &name, gnilk::xml::Tag::Ref tag, const Affine &transform, const Style &style, int group, int link) {
        auto attribute = [&](const char *key) {
            return std::strtof(tag->GetAttributeValue(key, "0").c_str(), nullptr);
        };
        Shape shape;
        shape.kind = kShape::kArea;
        if (name == "rect") {
            auto x = attribute("x"), y = attribute("y"), w = attribute("width"), h = attribute("height");
            shape.runs.push_back({{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}});
        } else if ((name == "circle") || (name == "ellipse")) {
            auto cx = attribute("cx"), cy = attribute("cy");
            auto rx = (name == "circle") ? attribute("r") : attribute("rx");
            auto ry = (name == "circle") ? rx : attribute("ry");
            shape.runs.push_back(EllipsePoints(cx, cy, rx, ry));
        } else if (name == "line") {
            shape.kind = kShape::kLines;
            shape.runs.push_back({{attribute("x1"), attribute("y1")}, {attribute("x2"), attribute("y2")}});
        } else if ((name == "polyline") || (name == "polygon")) {
            auto values = Numbers(tag->GetAttributeValue("points", ""));
            std::vector<PixelPoint> run;
            for (size_t i = 0; i + 1 < values.size(); i += 2) {
                run.push_back({values[i], values[i + 1]});
            }
            // Graphviz closes a polygon by repeating its first point
            if ((name == "polygon") && (run.size() > 1) && (run.front().x == run.back().x) && (run.front().y == run.back().y)) {
                run.pop_back();
            }
            shape.kind = (name == "polygon") ? kShape::kArea : kShape::kLines;
            shape.runs.push_back(run);
        } else if (name == "path") {
            bool isClosed = false;
            shape.runs = PathRuns(tag->GetAttributeValue("d", ""), isClosed);
            // A filled path is an area even when it doesn't say Z - SVG fills an open subpath as if closed
            ColorRGBA unused;
            bool isFilled = (style.fill != "none") && ParseColour(style.fill, unused);
            shape.kind = (isClosed || isFilled) ? kShape::kArea : kShape::kLines;
        } else {
            return false;
        }
        for (auto &run : shape.runs) {
            for (auto &point : run) {
                point = transform.Apply(point);
            }
        }
        ApplyPaint(shape, style, transform);
        if (shape.kind == kShape::kLines) {
            shape.fill.isSet = false;
        }
        shape.group = group;
        shape.link = link;
        shape.bounds = BoundsOf(shape.runs);
        document.shapes.push_back(shape);
        return true;
    }

    void ReadText(gnilk::xml::Tag::Ref tag, const Affine &transform, const Style &style, int group, int link) {
        // A positioned <tspan> isn't read; its text is still in the content, at the text's own position
        for (auto &child : tag->GetChildren()) {
            if (LocalName(child->GetName()) == "tspan") {
                document.unsupportedCount++;
                break;
            }
        }
        Shape shape;
        shape.kind = kShape::kText;
        auto content = tag->GetContent();
        std::replace_if(content.begin(), content.end(), [](char ch) {
            return (ch == '\n') || (ch == '\r') || (ch == '\t');
        }, ' ');
        if (tag->GetAttributeValue("xml:space", "") != "preserve") {
            gnilk::xml::StringUtilStatic::trim(content);
        }
        shape.text = UnicodeHelper::utf8to32(content);
        shape.position = transform.Apply({std::strtof(tag->GetAttributeValue("x", "0").c_str(), nullptr),
                                          std::strtof(tag->GetAttributeValue("y", "0").c_str(), nullptr)});
        shape.anchor = (style.textAnchor == "middle") ? kAnchor::kMiddle : (style.textAnchor == "end") ? kAnchor::kEnd : kAnchor::kStart;
        shape.fontSize = style.fontSize * transform.Scale();
        shape.fontFamily = style.fontFamily;
        shape.isBold = (style.fontWeight == "bold") || (std::strtof(style.fontWeight.c_str(), nullptr) >= 600.0f);
        shape.isItalic = (style.fontStyle == "italic") || (style.fontStyle == "oblique");
        ApplyPaint(shape, style, transform);
        shape.stroke.isSet = false;
        shape.group = group;
        shape.link = link;
        auto width = 0.6f * shape.fontSize * (float)shape.text.size();
        auto left = shape.position.x - ((shape.anchor == kAnchor::kMiddle) ? width / 2.0f : (shape.anchor == kAnchor::kEnd) ? width : 0.0f);
        shape.bounds = {left, shape.position.y - shape.fontSize * 0.8f, width, shape.fontSize};
        document.shapes.push_back(shape);
    }

    static void ApplyPaint(Shape &shape, const Style &style, const Affine &transform) {
        shape.fill.isSet = ParseColour(style.fill, shape.fill.colour);
        if (shape.fill.isSet && (style.fillOpacity < 1.0f)) {
            auto &c = shape.fill.colour;
            c = ColorRGBA::FromRGBA(c.R(), c.G(), c.B(), c.A() * std::clamp(style.fillOpacity, 0.0f, 1.0f));
        }
        shape.stroke.isSet = ParseColour(style.stroke, shape.stroke.colour);
        if (shape.stroke.isSet && (style.strokeOpacity < 1.0f)) {
            auto &c = shape.stroke.colour;
            c = ColorRGBA::FromRGBA(c.R(), c.G(), c.B(), c.A() * std::clamp(style.strokeOpacity, 0.0f, 1.0f));
        }
        auto scale = transform.Scale();
        shape.strokeWidth = style.strokeWidth * scale;
        if (style.dashArray != "none") {
            for (auto value : Numbers(style.dashArray)) {
                shape.dashes.push_back(value * scale);
            }
            // An odd count repeats to make it even (SVG); all zero is solid
            if (shape.dashes.size() % 2 == 1) {
                auto copy = shape.dashes;
                shape.dashes.insert(shape.dashes.end(), copy.begin(), copy.end());
            }
            if (std::all_of(shape.dashes.begin(), shape.dashes.end(), [](float v) { return v <= 0.0f; })) {
                shape.dashes.clear();
            }
        }
    }

    // Enough corners that the outline stays round at a fair zoom
    static std::vector<PixelPoint> EllipsePoints(float cx, float cy, float rx, float ry) {
        std::vector<PixelPoint> out;
        auto count = std::clamp((int)std::ceil(std::max(rx, ry) / 2.0f), 16, 96);
        for (int i = 0; i < count; i++) {
            auto angle = 2.0f * (float)M_PI * (float)i / (float)count;
            out.push_back({cx + rx * std::cos(angle), cy + ry * std::sin(angle)});
        }
        return out;
    }

    // The path's subpaths as point runs; 'isClosed' when any ends with Z
    static std::vector<std::vector<PixelPoint>> PathRuns(const std::string &data, bool &isClosed) {
        std::vector<std::vector<PixelPoint>> runs;
        NumberReader reader(data);
        PixelPoint current, start, lastControl;
        char command = 0, previous = 0;
        isClosed = false;
        auto point = [&](bool isRelative, PixelPoint &out) {
            float x = 0.0f, y = 0.0f;
            if (!reader.Next(x) || !reader.Next(y)) {
                return false;
            }
            out = isRelative ? PixelPoint{current.x + x, current.y + y} : PixelPoint{x, y};
            return true;
        };
        while (!reader.AtEnd()) {
            char next = 0;
            if (reader.NextCommand(next)) {
                command = next;
            } else if ((command == 0) || !reader.AtNumber()) {
                break;      // junk: keep what was read
            }
            bool isRelative = std::islower((unsigned char)command);
            auto upper = (char)std::toupper((unsigned char)command);
            if (upper == 'M') {
                PixelPoint p;
                if (!point(isRelative, p)) {
                    break;
                }
                current = start = p;
                runs.push_back({p});
                // Pairs after a moveto are linetos
                command = isRelative ? 'l' : 'L';
            } else if (upper == 'Z') {
                isClosed = true;
                current = start;
                command = 0;
            } else {
                if (runs.empty()) {
                    runs.push_back({current});
                }
                auto &run = runs.back();
                if (upper == 'L') {
                    PixelPoint p;
                    if (!point(isRelative, p)) {
                        break;
                    }
                    run.push_back(p);
                    current = p;
                } else if ((upper == 'H') || (upper == 'V')) {
                    float value = 0.0f;
                    if (!reader.Next(value)) {
                        break;
                    }
                    if (upper == 'H') {
                        current.x = isRelative ? current.x + value : value;
                    } else {
                        current.y = isRelative ? current.y + value : value;
                    }
                    run.push_back(current);
                } else if ((upper == 'C') || (upper == 'S')) {
                    PixelPoint c1, c2, end;
                    if (upper == 'C') {
                        if (!point(isRelative, c1)) {
                            break;
                        }
                    } else {
                        auto prevUpper = (char)std::toupper((unsigned char)previous);
                        c1 = ((prevUpper == 'C') || (prevUpper == 'S')) ?
                             PixelPoint{2.0f * current.x - lastControl.x, 2.0f * current.y - lastControl.y} : current;
                    }
                    if (!point(isRelative, c2) || !point(isRelative, end)) {
                        break;
                    }
                    FlattenCubic(run, current, c1, c2, end);
                    lastControl = c2;
                    current = end;
                } else if ((upper == 'Q') || (upper == 'T')) {
                    PixelPoint q, end;
                    if (upper == 'Q') {
                        if (!point(isRelative, q)) {
                            break;
                        }
                    } else {
                        auto prevUpper = (char)std::toupper((unsigned char)previous);
                        q = ((prevUpper == 'Q') || (prevUpper == 'T')) ?
                            PixelPoint{2.0f * current.x - lastControl.x, 2.0f * current.y - lastControl.y} : current;
                    }
                    if (!point(isRelative, end)) {
                        break;
                    }
                    // A quadratic is the cubic with its controls 2/3 of the way to q
                    PixelPoint c1 = {current.x + 2.0f / 3.0f * (q.x - current.x), current.y + 2.0f / 3.0f * (q.y - current.y)};
                    PixelPoint c2 = {end.x + 2.0f / 3.0f * (q.x - end.x), end.y + 2.0f / 3.0f * (q.y - end.y)};
                    FlattenCubic(run, current, c1, c2, end);
                    lastControl = q;
                    current = end;
                } else {
                    // An arc (A) or an unknown command: a straight line to its end point, if it has one
                    float values[7];
                    int count = (upper == 'A') ? 7 : 0;
                    int read = 0;
                    while ((read < count) && reader.Next(values[read])) {
                        read++;
                    }
                    if ((count == 0) || (read < count)) {
                        break;
                    }
                    current = isRelative ? PixelPoint{current.x + values[5], current.y + values[6]} : PixelPoint{values[5], values[6]};
                    run.push_back(current);
                }
            }
            previous = command;
        }
        return runs;
    }

private:
    SvgDocument &document;
};

SvgDocument::Ref SvgDocument::Parse(const std::string &text, Error &error) {
    error = {};
    gnilk::xml::ParseError parseError;
    auto xml = gnilk::xml::XMLParser::Load(text, nullptr, &parseError);
    if (xml == nullptr) {
        error.reason = "not XML: " + parseError.ToString();
        error.line = parseError.line;
        error.column = parseError.column;
        return nullptr;
    }
    gnilk::xml::Tag::Ref svg = nullptr;
    for (auto &child : xml->GetRoot()->GetChildren()) {
        if (LocalName(child->GetName()) == "svg") {
            svg = child;
            break;
        }
    }
    if (svg == nullptr) {
        error.reason = "no <svg> element";
        return nullptr;
    }

    auto document = std::make_shared<SvgDocument>();
    // Document units are the viewBox's: its origin moves to 0,0
    Affine transform;
    auto viewBox = Numbers(svg->GetAttributeValue("viewBox", ""));
    if (viewBox.size() == 4) {
        document->size = {viewBox[2], viewBox[3]};
        transform.e = -viewBox[0];
        transform.f = -viewBox[1];
    } else {
        document->size = {std::strtof(svg->GetAttributeValue("width", "0").c_str(), nullptr),
                          std::strtof(svg->GetAttributeValue("height", "0").c_str(), nullptr)};
    }
    Reader reader(*document);
    reader.ReadChildren(svg, transform, Style(), -1, -1);

    // A group's bounds: all it holds, nested ones included. A link's: its outlines and lines, its texts when it has none
    for (auto &shape : document->shapes) {
        for (int group = shape.group; group >= 0; group = document->groups[group].parent) {
            auto &target = document->groups[group];
            target.bounds = Union(target.bounds, shape.bounds);
            if (shape.kind != kShape::kText) {
                target.outline = target.hasOutline ? Union(target.outline, shape.bounds) : shape.bounds;
                target.hasOutline = true;
            }
        }
        if (shape.kind != kShape::kText) {
            for (int link = shape.link; link >= 0; link = document->links[link].parent) {
                auto &bounds = document->links[link].bounds;
                bounds = document->links[link].hasOutline ? Union(bounds, shape.bounds) : shape.bounds;
                document->links[link].hasOutline = true;
            }
        }
    }
    for (auto &shape : document->shapes) {
        if (shape.kind == kShape::kText) {
            for (int link = shape.link; (link >= 0) && !document->links[link].hasOutline; link = document->links[link].parent) {
                document->links[link].bounds = Union(document->links[link].bounds, shape.bounds);
            }
        }
    }
    for (auto &group : document->groups) {
        if (!group.hasOutline) {
            group.outline = group.bounds;
        }
    }
    document->MeasureTextRoom();
    return document;
}

// A text's room: to its cell's edge (the innermost link with an outline), and for a text that starts at its point, to
// the next text that starts on the same baseline - Graphviz writes a line of mixed fonts as one text per run
void SvgDocument::MeasureTextRoom() {
    std::vector<size_t> texts;
    for (size_t i = 0; i < shapes.size(); i++) {
        if (shapes[i].kind == kShape::kText) {
            texts.push_back(i);
        }
    }
    for (auto index : texts) {
        auto &shape = shapes[index];
        int link = shape.link;
        while ((link >= 0) && !links[link].hasOutline) {
            link = links[link].parent;
        }
        if (link < 0) {
            continue;
        }
        auto &cell = links[link].bounds;
        switch (shape.anchor) {
            case kAnchor::kStart:
                shape.room = cell.Right() - shape.position.x;
                break;
            case kAnchor::kMiddle:
                shape.room = 2.0f * std::min(shape.position.x - cell.x, cell.Right() - shape.position.x);
                break;
            case kAnchor::kEnd:
                shape.room = shape.position.x - cell.x;
                break;
        }
        shape.room = std::max(shape.room, 0.0f);
    }
    // By baseline, then left to right
    std::sort(texts.begin(), texts.end(), [this](size_t a, size_t b) {
        auto &first = shapes[a].position;
        auto &second = shapes[b].position;
        return (first.y != second.y) ? (first.y < second.y) : (first.x < second.x);
    });
    for (size_t i = 0; i + 1 < texts.size(); i++) {
        auto &shape = shapes[texts[i]];
        auto &next = shapes[texts[i + 1]];
        bool isSameLine = std::fabs(next.position.y - shape.position.y) < 0.5f;
        if (isSameLine && (shape.anchor == kAnchor::kStart) && (next.position.x > shape.position.x)) {
            shape.room = std::min(shape.room, next.position.x - shape.position.x);
        }
    }
}

int SvgDocument::FindGroup(const std::string &id) const {
    for (size_t i = 0; i < groups.size(); i++) {
        if (groups[i].id == id) {
            return (int)i;
        }
    }
    return -1;
}

namespace {
    bool Holds(const PixelRect &rect, const PixelPoint &point) {
        return (point.x >= rect.x) && (point.x <= rect.Right()) && (point.y >= rect.y) && (point.y <= rect.Bottom());
    }
}

// A shape the point is on (inside an outline, on a text, on a line) before one it is only near: the tolerance is for a
// thin line, and over a row's cell it reached the row below's (2026-12-31 - hovering 'Validate' showed 'Parse')
int SvgDocument::LinkAt(const PixelPoint &point, float tolerance) const {
    int found = -1;
    int foundDepth = -1;
    bool isFoundOn = false;
    for (auto &shape : shapes) {
        if ((shape.link < 0) || !IsOnShape(shape, point, tolerance)) {
            continue;
        }
        auto isOn = IsOnShape(shape, point, 0.0f);
        if (isFoundOn && !isOn) {
            continue;
        }
        // Later shapes are drawn over earlier ones: '>=' keeps the topmost of the same depth
        auto depth = LinkDepth(shape.link);
        if ((isOn && !isFoundOn) || (depth >= foundDepth)) {
            found = shape.link;
            foundDepth = depth;
            isFoundOn = isOn;
        }
    }
    return found;
}

bool SvgDocument::IsOnShape(const Shape &shape, const PixelPoint &point, float tolerance) {
    PixelRect grown = {shape.bounds.x - tolerance, shape.bounds.y - tolerance, shape.bounds.width + 2.0f * tolerance,
                       shape.bounds.height + 2.0f * tolerance};
    if (!Holds(grown, point)) {
        return false;
    }
    if (shape.kind == kShape::kText) {
        return true;
    }
    // Near a line of it (an outline's edges too)
    bool isClosed = (shape.kind == kShape::kArea);
    for (auto &run : shape.runs) {
        auto count = isClosed ? run.size() : (run.empty() ? 0 : run.size() - 1);
        for (size_t i = 0; (i < count) && (run.size() > 1); i++) {
            auto &a = run[i];
            auto &b = run[(i + 1) % run.size()];
            auto dx = b.x - a.x, dy = b.y - a.y;
            auto lengthSquared = dx * dx + dy * dy;
            auto t = (lengthSquared > 0.0f) ? std::clamp(((point.x - a.x) * dx + (point.y - a.y) * dy) / lengthSquared, 0.0f, 1.0f) : 0.0f;
            if (std::hypot(point.x - (a.x + t * dx), point.y - (a.y + t * dy)) <= tolerance) {
                return true;
            }
        }
    }
    if (!isClosed) {
        return false;
    }
    // Inside an outline (even-odd)
    for (auto &run : shape.runs) {
        bool isInside = false;
        for (size_t i = 0, j = run.size() - 1; i < run.size(); j = i++) {
            auto &a = run[i];
            auto &b = run[j];
            if (((a.y > point.y) != (b.y > point.y)) && (point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x)) {
                isInside = !isInside;
            }
        }
        if (isInside) {
            return true;
        }
    }
    return false;
}

int SvgDocument::GroupAt(const PixelPoint &point, const std::string &className) const {
    int found = -1;
    int foundDepth = -1;
    for (size_t i = 0; i < groups.size(); i++) {
        if (!groups[i].HasClass(className) || !Holds(groups[i].outline, point)) {
            continue;
        }
        auto depth = GroupDepth((int)i);
        if (depth > foundDepth) {
            found = (int)i;
            foundDepth = depth;
        }
    }
    return found;
}

int SvgDocument::GroupDepth(int group) const {
    int depth = 0;
    for (int g = (group >= 0) ? groups[group].parent : -1; g >= 0; g = groups[g].parent) {
        depth++;
    }
    return depth;
}

int SvgDocument::LinkDepth(int link) const {
    int depth = 0;
    for (int l = (link >= 0) ? links[link].parent : -1; l >= 0; l = links[l].parent) {
        depth++;
    }
    return depth;
}

bool SvgDocument::Group::HasClass(const std::string &name) const {
    return std::find(classes.begin(), classes.end(), name) != classes.end();
}

// Segments of about two document units - a point is a pixel at 1:1, so a curve stays smooth up to a few times zoom
void SvgDocument::FlattenCubic(std::vector<PixelPoint> &out, const PixelPoint &p0, const PixelPoint &p1,
                               const PixelPoint &p2, const PixelPoint &p3) {
    auto length = [](const PixelPoint &a, const PixelPoint &b) {
        return std::hypot(b.x - a.x, b.y - a.y);
    };
    auto hull = length(p0, p1) + length(p1, p2) + length(p2, p3);
    auto count = std::clamp((int)std::ceil(hull / 2.0f), 2, 128);
    for (int i = 1; i <= count; i++) {
        auto t = (float)i / (float)count;
        auto u = 1.0f - t;
        auto w0 = u * u * u, w1 = 3.0f * u * u * t, w2 = 3.0f * u * t * t, w3 = t * t * t;
        out.push_back({w0 * p0.x + w1 * p1.x + w2 * p2.x + w3 * p3.x, w0 * p0.y + w1 * p1.y + w2 * p2.y + w3 * p3.y});
    }
}

bool SvgDocument::ParseColour(const std::string &text, ColorRGBA &colour) {
    static const std::unordered_map<std::string, uint32_t> named = {
        {"black", 0x000000}, {"white", 0xffffff}, {"red", 0xff0000}, {"green", 0x008000}, {"blue", 0x0000ff},
        {"yellow", 0xffff00}, {"orange", 0xffa500}, {"purple", 0x800080}, {"gray", 0x808080}, {"grey", 0x808080},
        {"lightgray", 0xd3d3d3}, {"lightgrey", 0xd3d3d3}, {"darkgray", 0xa9a9a9}, {"darkgrey", 0xa9a9a9},
        {"navy", 0x000080}, {"maroon", 0x800000}, {"teal", 0x008080}, {"silver", 0xc0c0c0},
        {"lightblue", 0xadd8e6}, {"lightyellow", 0xffffe0}, {"gold", 0xffd700}, {"brown", 0xa52a2a},
    };
    std::string value = text;
    gnilk::xml::StringUtilStatic::trim(value);
    if (value.empty() || (value == "none") || (value == "transparent")) {
        return false;
    }
    uint32_t rgb = 0;
    if (value[0] == '#') {
        auto hex = value.substr(1);
        if (hex.size() == 3) {
            hex = {hex[0], hex[0], hex[1], hex[1], hex[2], hex[2]};
        }
        if ((hex.size() != 6) || !std::all_of(hex.begin(), hex.end(), [](unsigned char ch) { return std::isxdigit(ch); })) {
            return false;
        }
        rgb = (uint32_t)std::strtoul(hex.c_str(), nullptr, 16);
    } else {
        auto lower = gnilk::xml::StringUtilStatic::toLower(value);
        auto it = named.find(lower);
        if (it == named.end()) {
            return false;
        }
        rgb = it->second;
    }
    colour = ColorRGBA::FromRGBA((int)((rgb >> 16) & 0xff), (int)((rgb >> 8) & 0xff), (int)(rgb & 0xff), 255);
    return true;
}
