//
// Created by gnilk on 15.06.26.
//

#include <cmath>

#include <yaml-cpp/yaml.h>

#include "Core/Session/SessionSerializer.h"

using namespace gedit;


static YAML::Node DocumentToNode(const DocumentSession &doc) {
    YAML::Node node;
    node["path"] = doc.path;
    node["cursorX"] = doc.cursorX;
    node["cursorY"] = doc.cursorY;
    node["wantedColumn"] = doc.wantedColumn;
    node["idxActiveLine"] = doc.idxActiveLine;
    node["viewTopLine"] = doc.viewTopLine;
    node["viewBottomLine"] = doc.viewBottomLine;
    node["viewMode"] = std::string(DocumentViewModeToName(doc.viewMode));  // readable - the session file is hand-editable
    // Only another base than HEAD (the default) - most files write nothing
    if (!doc.diffBase.empty() && (doc.diffBase != "HEAD")) {
        node["diffBase"] = doc.diffBase;
    }
    // Only once zoomed: a picture at fit (and every text file) writes nothing
    if (doc.pictureZoom > 0.0f) {
        YAML::Node picture;
        picture["zoom"] = doc.pictureZoom;
        picture["centreX"] = doc.pictureCentreX;
        picture["centreY"] = doc.pictureCentreY;
        node["picture"] = picture;
    }

    YAML::Node sel;
    sel["active"] = doc.selection.isActive;
    sel["startX"] = doc.selection.startX;
    sel["startY"] = doc.selection.startY;
    sel["endX"] = doc.selection.endX;
    sel["endY"] = doc.selection.endY;
    node["selection"] = sel;
    return node;
}

static DocumentSession NodeToDocument(const YAML::Node &node) {
    DocumentSession doc;
    doc.path = node["path"].as<std::string>("");
    doc.cursorX = node["cursorX"].as<int>(0);
    doc.cursorY = node["cursorY"].as<int>(0);
    doc.wantedColumn = node["wantedColumn"].as<int>(0);
    doc.idxActiveLine = node["idxActiveLine"].as<std::size_t>(0);
    doc.viewTopLine = node["viewTopLine"].as<int>(0);
    doc.viewBottomLine = node["viewBottomLine"].as<int>(0);
    doc.viewMode = DocumentViewModeFromName(node["viewMode"].as<std::string>("text"));
    doc.diffBase = node["diffBase"].as<std::string>("HEAD");
    if (doc.diffBase.empty()) {
        doc.diffBase = "HEAD";
    }
    // The branch point was 'BP' for a day (12-28) - a session from then reads as today's keyword, not a branch name
    if (doc.diffBase == "BP") {
        doc.diffBase = "bp";
    }
    const auto &picture = node["picture"];
    if (picture) {
        auto zoom = picture["zoom"].as<float>(0.0f);
        // A hand-edited or broken value is fit, never a zoom the view can't draw at
        doc.pictureZoom = (std::isfinite(zoom) && (zoom > 0.0f)) ? zoom : 0.0f;
        auto centreX = picture["centreX"].as<float>(0.0f);
        auto centreY = picture["centreY"].as<float>(0.0f);
        doc.pictureCentreX = std::isfinite(centreX) ? centreX : 0.0f;
        doc.pictureCentreY = std::isfinite(centreY) ? centreY : 0.0f;
    }

    const auto &sel = node["selection"];
    if (sel) {
        doc.selection.isActive = sel["active"].as<bool>(false);
        doc.selection.startX = sel["startX"].as<int>(0);
        doc.selection.startY = sel["startY"].as<int>(0);
        doc.selection.endX = sel["endX"].as<int>(0);
        doc.selection.endY = sel["endY"].as<int>(0);
    }
    return doc;
}

static YAML::Node LayoutToNode(const LayoutSession &layout) {
    YAML::Node node;

    YAML::Node window;
    window["x"] = layout.window.x;
    window["y"] = layout.window.y;
    window["width"] = layout.window.width;
    window["height"] = layout.window.height;
    node["window"] = window;

    YAML::Node splitters;
    for (const auto &s : layout.splitters) {
        YAML::Node sn;
        sn["id"] = s.id;
        sn["absolute"] = s.absolute;
        sn["relative"] = s.relative;
        splitters.push_back(sn);
    }
    node["splitters"] = splitters;

    node["focusedTopView"] = layout.focusedTopView;
    return node;
}

static LayoutSession NodeToLayout(const YAML::Node &node) {
    LayoutSession layout;
    if (!node) {
        return layout;
    }
    const auto &window = node["window"];
    if (window) {
        layout.window.x = window["x"].as<int>(0);
        layout.window.y = window["y"].as<int>(0);
        layout.window.width = window["width"].as<int>(0);
        layout.window.height = window["height"].as<int>(0);
    }
    const auto &splitters = node["splitters"];
    if (splitters && splitters.IsSequence()) {
        for (const auto &sn : splitters) {
            SplitterSession s;
            s.id = sn["id"].as<std::string>("");
            s.absolute = sn["absolute"].as<int>(0);
            s.relative = sn["relative"].as<float>(0.0f);
            layout.splitters.push_back(s);
        }
    }
    layout.focusedTopView = node["focusedTopView"].as<std::string>("");
    return layout;
}

static YAML::Node TerminalToNode(const TerminalSession &terminal) {
    YAML::Node node;
    node["scrollbackFile"] = terminal.scrollbackFile;
    if (!terminal.tabs.empty()) {
        YAML::Node tabs(YAML::NodeType::Sequence);
        for (auto &tab : terminal.tabs) {
            YAML::Node tabNode;
            tabNode["id"] = tab.id;
            tabNode["name"] = tab.name;
            tabNode["view"] = tab.view;
            tabNode["config"] = tab.config;
            tabNode["scrollbackFile"] = tab.scrollbackFile;
            if (!tab.home.empty()) {
                tabNode["home"] = tab.home;
            }
            tabs.push_back(tabNode);
        }
        node["tabs"] = tabs;
        node["activeTab"] = terminal.activeTab;
        if (terminal.activeTabId.has_value()) {
            node["activeTabId"] = terminal.activeTabId.value();
        }
        if (terminal.activeTabIdRight.has_value()) {
            node["activeTabIdRight"] = terminal.activeTabIdRight.value();
        }
    }
    return node;
}

static TerminalSession NodeToTerminal(const YAML::Node &node) {
    TerminalSession terminal;
    if (!node) {
        return terminal;
    }
    // A session from before blocks were dropped also lists them - ignored
    terminal.scrollbackFile = node["scrollbackFile"].as<std::string>("");
    if (node["tabs"] && node["tabs"].IsSequence()) {
        for (auto tabNode : node["tabs"]) {
            TerminalTabSession tab;
            tab.id = tabNode["id"].as<std::string>("");
            tab.name = tabNode["name"].as<std::string>("");
            tab.view = tabNode["view"].as<std::string>("");
            tab.config = tabNode["config"].as<std::string>("");
            tab.scrollbackFile = tabNode["scrollbackFile"].as<std::string>("");
            tab.home = tabNode["home"].as<std::string>("");
            terminal.tabs.push_back(tab);
        }
        terminal.activeTab = node["activeTab"].as<int32_t>(0);
        if (node["activeTabId"]) {
            terminal.activeTabId = node["activeTabId"].as<std::string>("");
        }
        if (node["activeTabIdRight"]) {
            terminal.activeTabIdRight = node["activeTabIdRight"].as<std::string>("");
        }
    }
    return terminal;
}

static YAML::Node NavigationToNode(const NavigationSession &navigation) {
    YAML::Node node;
    node["idxCurrent"] = navigation.idxCurrent;
    YAML::Node entries;
    for (const auto &e : navigation.entries) {
        YAML::Node en;
        en["path"] = e.path;
        en["symbol"] = e.symbol;
        en["lineOffset"] = e.lineOffset;
        en["line"] = e.line;
        en["column"] = e.column;
        entries.push_back(en);
    }
    node["entries"] = entries;
    return node;
}

static NavigationSession NodeToNavigation(const YAML::Node &node) {
    NavigationSession navigation;
    if (!node) {
        return navigation;
    }
    navigation.idxCurrent = node["idxCurrent"].as<std::size_t>(0);
    const auto &entries = node["entries"];
    if (entries && entries.IsSequence()) {
        for (const auto &en : entries) {
            NavigationEntrySession e;
            e.path = en["path"].as<std::string>("");
            e.symbol = en["symbol"].as<std::string>("");
            e.lineOffset = en["lineOffset"].as<int32_t>(0);
            e.line = en["line"].as<uint32_t>(0);
            e.column = en["column"].as<uint32_t>(0);
            navigation.entries.push_back(e);
        }
    }
    return navigation;
}

std::string SessionSerializer::ToYaml(const RootSession &session) {
    YAML::Node root;
    root["version"] = session.version;
    root["primaryRoot"] = session.primaryRoot.string();

    YAML::Node extraRoots;
    for (const auto &r : session.extraRoots) {
        extraRoots.push_back(r);
    }
    root["extraRoots"] = extraRoots;

    YAML::Node documents;
    for (const auto &doc : session.documents) {
        documents.push_back(DocumentToNode(doc));
    }
    root["documents"] = documents;

    root["activeDocumentIndex"] = session.activeDocumentIndex;

    YAML::Node expandCollapse;
    for (const auto &entry : session.expandCollapse) {
        expandCollapse[entry.first] = entry.second;
    }
    root["expandCollapse"] = expandCollapse;

    root["layout"] = LayoutToNode(session.layout);
    root["terminal"] = TerminalToNode(session.terminal);
    root["navigation"] = NavigationToNode(session.navigation);

    return YAML::Dump(root);
}

bool SessionSerializer::FromYaml(const std::string &text, RootSession &outSession) {
    YAML::Node root;
    try {
        root = YAML::Load(text);
    } catch (const std::exception &) {
        return false;   // malformed YAML -> start clean
    }
    if (!root || !root.IsMap()) {
        return false;
    }

    int version = root["version"].as<int>(0);
    // Unknown/newer format -> ignore the file rather than mis-parse it (never crash).
    if ((version <= 0) || (version > RootSession::kVersion)) {
        return false;
    }

    RootSession session;
    session.version = version;
    session.primaryRoot = root["primaryRoot"].as<std::string>("");

    if (const auto &extraRoots = root["extraRoots"]) {
        for (const auto &r : extraRoots) {
            session.extraRoots.push_back(r.as<std::string>(""));
        }
    }

    if (const auto &documents = root["documents"]) {
        for (const auto &dn : documents) {
            session.documents.push_back(NodeToDocument(dn));
        }
    }

    session.activeDocumentIndex = root["activeDocumentIndex"].as<int>(-1);

    if (const auto &expandCollapse = root["expandCollapse"]) {
        for (auto it = expandCollapse.begin(); it != expandCollapse.end(); ++it) {
            session.expandCollapse[it->first.as<std::string>()] = it->second.as<bool>(false);
        }
    }

    session.layout = NodeToLayout(root["layout"]);
    session.terminal = NodeToTerminal(root["terminal"]);
    session.navigation = NodeToNavigation(root["navigation"]);

    outSession = session;
    return true;
}
