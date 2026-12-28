//
// Created by gnilk on 09.05.23.
//
#include <algorithm>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

#include "Core/Config/Config.h"
#include "Core/Editor.h"
#include "Core/RuntimeConfig.h"

#include "Workspace.h"
#include "Core/FileKinds.h"
#include "Core/ImageBuffer.h"
#include "Core/FileSystem/FolderScanner.h"
#include "Core/PathUtil.h"
#include "Core/Session/SessionManager.h"

using namespace gedit;
namespace fs = std::filesystem;

Workspace::Workspace() {
    logger = gnilk::Logger::GetLogger("Workspace");
}


Workspace::~Workspace() {
    projectRoots.clear();
    defaultRoot = nullptr;
    activeDocument = nullptr;
    openDocuments.clear();
}

//
// Open-document management. The Workspace owns the open-document list and the active-document pointer;
// these are pure data operations - Editor adds the UI redraw/relayout around SetActiveDocument/close.
//
void Workspace::AddOpenDocument(Document::Ref document) {
    if (document == nullptr) {
        return;
    }
    if (IsDocumentOpen(document)) {
        return;
    }
    openDocuments.push_back(document);
    if (documentOpenedHandler != nullptr) {
        documentOpenedHandler(document);
    }
    SessionManager::Instance().NotifyChanged();
}

bool Workspace::RemoveOpenDocument(Document::Ref document) {
    auto it = std::find(openDocuments.begin(), openDocuments.end(), document);
    if (it == openDocuments.end()) {
        return false;
    }
    openDocuments.erase(it);
    if (activeDocument == document) {
        activeDocument = nullptr;
    }
    if (documentClosedHandler != nullptr) {
        documentClosedHandler(document);
    }
    SessionManager::Instance().NotifyChanged();
    return true;
}

bool Workspace::RemoveNodeIfNotOnDisk(Node::Ref node) {
    if (node == nullptr) {
        return false;
    }
    auto nodeType = node->GetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFolder);
    if ((nodeType == Node::kNodeFolder) || fs::exists(node->GetNodePath())) {
        return false;
    }
    return RemoveNode(node);
}

bool Workspace::RemoveNodeGoneFromDisk(Node::Ref node) {
    if ((node == nullptr) || (node->GetParent() == nullptr)) {
        return false;
    }
    if (PruneGoneFromDisk(node)) {
        NotifyChangeHandler();
        return false;
    }
    return RemoveNode(node);
}

bool Workspace::PruneGoneFromDisk(Node::Ref node) {
    bool isKept = (node->GetDocument() != nullptr) && IsDocumentOpen(node->GetDocument());

    std::vector<Node::Ref> children;
    node->FlattenChilds(children);
    for (auto &child : children) {
        if (PruneGoneFromDisk(child)) {
            isKept = true;
        } else {
            node->DelChild(child);
            child->SetDocument(nullptr);
        }
    }
    // A never-saved '.nb' buffer isn't on disk yet - it wasn't deleted
    if (isKept && !node->IsNewFile()) {
        // Just now gone - a later reconcile of its folder sees it again, and must not give it a new wait
        if (!node->IsMissingOnDisk() && !node->IsFolder() && (node->GetDocument() != nullptr)) {
            vanishedOpenNodes.push_back({node});
        }
        node->SetMissingOnDisk(true);
    }
    return isKept;
}

bool Workspace::IsDocumentOpen(Document::Ref document) {
    return std::find(openDocuments.begin(), openDocuments.end(), document) != openDocuments.end();
}

void Workspace::SetActiveDocument(Document::Ref document) {
    if (!IsDocumentOpen(document)) {
        return;
    }
    if (activeDocument == document) {
        return;     // no change - don't schedule a redundant autosave
    }
    activeDocument = document;
    SessionManager::Instance().NotifyChanged();
}

size_t Workspace::GetActiveDocumentIndex() {
    for (size_t i = 0; i < openDocuments.size(); i++) {
        if (openDocuments[i] == activeDocument) {
            return i;
        }
    }
    // No active document yet (e.g. startup) - index 0 is the conventional fallback.
    return 0;
}

Document::Ref Workspace::GetDocumentFromIndex(size_t idxDocument) {
    if (idxDocument >= openDocuments.size()) {
        return nullptr;
    }
    return openDocuments[idxDocument];
}

std::optional<size_t> Workspace::DocumentIndexForTabNumber(int tabNumber) {
    if ((tabNumber < 1) || (tabNumber > 9) || openDocuments.empty()) {
        return {};
    }
    if (tabNumber == 9) {
        return openDocuments.size() - 1;
    }
    auto idxDocument = static_cast<size_t>(tabNumber - 1);
    if (idxDocument >= openDocuments.size()) {
        return {};
    }
    return idxDocument;
}

Document::Ref Workspace::GetDocumentFromTextBuffer(TextBuffer::Ref textBuffer) {
    for (auto &document : openDocuments) {
        if (document->GetTextBuffer() == textBuffer) {
            return document;
        }
    }
    return nullptr;
}

size_t Workspace::NextDocumentIndex(size_t idxCurrent) {
    if (openDocuments.empty()) {
        return 0;
    }
    return (idxCurrent + 1) % openDocuments.size();
}

size_t Workspace::PreviousDocumentIndex(size_t idxCurrent) {
    if (openDocuments.empty()) {
        return 0;
    }
    return (openDocuments.size() + (idxCurrent - 1)) % openDocuments.size();
}

void Workspace::ToSession(RootSession &session) {
    session.documents.clear();
    for (auto &document : openDocuments) {
        session.documents.push_back(document->ToSession());
    }
    session.activeDocumentIndex = openDocuments.empty() ? -1 : static_cast<int>(GetActiveDocumentIndex());
    // NOTE: multiple project roots (§3.2) are deferred; primaryRoot is filled by SessionManager (it owns
    // the cwd/root being saved), not here.
}

Document::Ref Workspace::ReopenDocument(const DocumentSession &docSession) {
    std::filesystem::path pathName(docSession.path);
    // Skip a stale entry (file moved/deleted, or it is now a directory) - never abort the whole restore.
    if (!std::filesystem::exists(pathName) || std::filesystem::is_directory(pathName)) {
        logger->Warning("ReopenDocument: skipping missing/invalid '%s'", docSession.path.c_str());
        return nullptr;
    }

    // Same pure-data open path as Editor::LoadDocument (file-ref node -> load -> readonly meta -> add).
    // FIXME(consolidation): Editor::LoadDocument duplicates this sequence; it should delegate here.
    auto node = NewDocumentWithFileRef(pathName);
    if (node == nullptr) {
        logger->Error("ReopenDocument: failed to create document for '%s'", docSession.path.c_str());
        return nullptr;
    }
    node->LoadData();

    auto document = node->GetDocument();
    if (document == nullptr) {
        return nullptr;
    }
    if (node->GetMeta<bool>(Workspace::Node::kMetaKey_ReadOnly, false)) {
        document->GetBuffer()->SetReadOnly(true);
    }
    document->FromSession(docSession);   // restore cursor/scroll/selection/view-mode
    AddOpenDocument(document);
    return document;
}

void Workspace::FromSession(const RootSession &session) {
    Document::Ref activeToSet = nullptr;
    for (size_t i = 0; i < session.documents.size(); i++) {
        auto document = ReopenDocument(session.documents[i]);
        if ((document != nullptr) && (static_cast<int>(i) == session.activeDocumentIndex)) {
            activeToSet = document;
        }
    }
    if (activeToSet != nullptr) {
        SetActiveDocument(activeToSet);
    }
}

Workspace::Ref Workspace::Create() {
    auto ref = std::make_shared<Workspace>();
    return ref;
}

// The default ProjectRoot is the CWD-based root for new/loose files; created lazily on first use.
Workspace::ProjectRoot::Ref Workspace::GetDefaultRoot() {
    if (defaultRoot == nullptr) {
        logger->Debug("Default root does not exist, creating...");
        auto nameDefault = Config::Instance()["main"].GetStr("default_workspace_name", "default");
        auto rootDefault = pathutil::CanonicalPath(std::filesystem::current_path());

        // The default root has no file-monitor and no create/delete callbacks (at least for now).
        defaultRoot = ProjectRoot::Create(nullptr, nullptr, rootDefault, nameDefault);
        defaultRoot->SetExclusionRules(CreateExclusionRules(rootDefault));
        // Display name defaults to the last path component; force it to the configured name.
        defaultRoot->GetRootNode()->SetDisplayName(nameDefault);

        projectRoots.push_back(defaultRoot);
    }
    return defaultRoot;
}

ExclusionRules::Ref Workspace::CreateExclusionRules(const std::filesystem::path &rootPath) {
    auto config = Config::Instance()["workspace"];
    return ExclusionRules::Create(rootPath, config.GetSequenceOfStr("exclude"), config.GetBool("use_git_ignore", true),
                                  ExclusionRules::DefaultGlobalIgnoreFile());
}

const Workspace::Node::Ref Workspace::GetDefaultWorkspace() {
    return GetDefaultRoot()->GetRootNode();
}

// Create an empty Document in the workspace's ACTIVE FOLDER (the folder selected in the workspace view -
// a tree concept, the process CWD is never involved). 'name' may carry sub-folders ("sub/x.cpp"): inside a
// project root they're created on disk and in the tree, and the deepest one becomes the active folder. An
// absolute name is placed by its own path. A name naming an existing file on disk reuses that file's node.
Workspace::Node::Ref Workspace::NewDocument(const std::string &name) {
    fs::path pathName(name);
    if (!pathName.has_filename()) {
        logger->Error("NewDocument, invalid name '%s'", name.c_str());
        return nullptr;
    }
    auto activeFolder = (activeFolderNode != nullptr) ? activeFolderNode : GetDefaultWorkspace();
    // operator/ keeps an absolute name as-is
    auto pathFile = pathutil::CanonicalPath(activeFolder->GetNodePath() / pathName);

    auto folderNode = EnsureFolderNode(pathFile.parent_path());
    if (folderNode == nullptr) {
        // Not below any project root (nor the default root's own folder) - a loose file under 'default'
        return NewDocumentWithFileRef(pathFile);
    }
    activeFolderNode = folderNode;

    if (fs::is_directory(pathFile)) {
        logger->Error("NewDocument, '%s' is a folder", pathFile.string().c_str());
        return nullptr;
    }
    // An existing FILE opens instead - an empty buffer saved over it would wipe it
    if (fs::exists(pathFile)) {
        std::vector<Node::Ref> children;
        folderNode->FlattenChilds(children);
        for (auto &child : children) {
            if (child->GetNodePath().lexically_normal() == pathFile) {
                EnsureDocumentForNode(child);
                return child;
            }
        }
    }
    return NewDocumentWithFileRef(folderNode, pathFile);
}

// Create a new empty Document under a specific parent. A brand-new file is meant to be edited
// immediately, so its document is created eagerly (unlike folder-scanned nodes, which stay path-only).
Workspace::Node::Ref Workspace::NewDocument(const Node::Ref parent, const std::string &name) {
    auto parentPath = parent->GetNodePath();
    // Parent MUST be a directory
    if (!is_directory(parentPath)) {
        logger->Error("Parent nodePath must be directory!!!");
        return nullptr;
    }
    auto node = AddFileNode(parent, parentPath / name);
    node->SetNewFile(!fs::exists(parentPath / name));
    EnsureDocumentForNode(node);
    NotifyChangeHandler();   // Removed while debugging change notifications from FolderMonitor
    return node;
}

// Create a new Document with a file-reference but don't load the contents...
Workspace::Node::Ref Workspace::NewDocumentWithFileRef(const std::filesystem::path &pathFileName) {
    // Reuse a node already covering this path (scanned by OpenFolder, or already open under another
    // root) rather than creating a duplicate node+Document for the same file - see open-bugs.md #4.
    auto existing = FindNodeForPath(pathFileName);
    if (existing != nullptr) {
        EnsureDocumentForNode(existing);
        return existing;
    }

    // A file below the initial max_scan_depth frontier (e.g. a restored session file deep in a subtree)
    // isn't in any tree yet. If it lives under a real ProjectRoot, scan just the path to it in and reuse
    // that node, so it maps to its true location instead of landing under 'default' - open-bugs.md #8.
    auto scanned = EnsurePathInTree(pathFileName);
    if (scanned != nullptr) {
        EnsureDocumentForNode(scanned);
        return scanned;
    }

    auto parent = GetDefaultWorkspace();
    if (parent == nullptr) {
        logger->Error("Can't find default workspace");
        exit(1);
    }
    return NewDocumentWithFileRef(parent, pathFileName);
}

Workspace::Node::Ref Workspace::FindNodeForPath(const std::filesystem::path &path) {
    auto absPath = pathutil::CanonicalPath(path);
    for (auto &projectRoot : projectRoots) {
        auto node = projectRoot->GetRootNode()->FindNodeWithPath(absPath);
        if (node != nullptr) {
            return node;
        }
    }
    return nullptr;
}

// True if `dir` is an ancestor of (or equal to) `path` - i.e. `path` is within dir's subtree.
// lexically_relative yields a leading ".." for anything NOT below dir, which rejects siblings/cousins.
static bool IsAncestorPath(const std::filesystem::path &dir, const std::filesystem::path &path) {
    auto rel = path.lexically_relative(dir);
    if (rel.empty()) {
        return false;
    }
    return *rel.begin() != "..";
}

ExclusionRules::Ref Workspace::ExclusionRulesFor(const std::filesystem::path &path) {
    ExclusionRules::Ref rules = nullptr;
    size_t depthBest = 0;
    auto normalPath = path.lexically_normal();
    for (auto &projectRoot : projectRoots) {
        auto rootPath = projectRoot->GetRootPath().lexically_normal();
        auto depth = (size_t)std::distance(rootPath.begin(), rootPath.end());
        if (((normalPath == rootPath) || IsAncestorPath(rootPath, normalPath)) && (depth >= depthBest)) {
            rules = projectRoot->GetExclusionRules();
            depthBest = depth;
        }
    }
    return (rules != nullptr) ? rules : CreateExclusionRules(path);
}

// open-bugs.md #8. A file below the initial max_scan_depth frontier isn't in any tree. If it lives
// under a real ProjectRoot, walk the already-cached ancestors down to the current frontier folder, then
// scan ONLY the path from there toward the file (full listing per level, sibling subtrees left as
// frontier). Returns the file's node, or nullptr if the path isn't under a real root.
Workspace::Node::Ref Workspace::EnsurePathInTree(const std::filesystem::path &pathFileName) {
    auto absFile = pathutil::CanonicalPath(pathFileName);

    // Find the project root that owns this path. The default root is a CWD bucket for loose files, not a
    // real on-disk subtree to scan into - skip it.
    ProjectRoot::Ref owningRoot = nullptr;
    for (auto &projectRoot : projectRoots) {
        if (projectRoot == defaultRoot) {
            continue;
        }
        if (IsAncestorPath(projectRoot->GetRootPath().lexically_normal(), absFile)) {
            owningRoot = projectRoot;
            break;
        }
    }
    if (owningRoot == nullptr) {
        return nullptr;
    }

    // Descend through already-scanned ancestors to the deepest node on the path that hasn't been
    // descended yet (the frontier). We scan ONLY from there, so cached levels are never re-listed (and
    // their scanned siblings never demoted).
    auto node = owningRoot->GetRootNode();
    bool isRelisted = false;
    while (true) {
        Node::Ref next = nullptr;
        std::vector<Node::Ref> children;
        node->FlattenChilds(children);
        for (auto &child : children) {
            auto childPath = child->GetNodePath().lexically_normal();
            if (childPath == absFile) {
                return child;       // already present (e.g. brought in by a prior EnsurePathInTree)
            }
            if (IsAncestorPath(childPath, absFile)) {
                next = child;
                break;
            }
        }
        if (next == nullptr) {
            // No child on the path under `node`. If `node` was fully scanned, its listing may be older than the
            // file (made behind the tree's back, its folder unwatched - open-bugs #41): the file is on disk, so list
            // `node` again, once. Still nothing - the next segment is excluded. Not scanned: `node` is the frontier.
            if (node->IsScanned()) {
                std::error_code ec;
                if (isRelisted || !fs::exists(absFile, ec)) {
                    return nullptr;
                }
                DoReconcileFolder(node);
                isRelisted = true;
                continue;
            }
            break;
        }
        if (!next->IsScanned()) {
            node = next;            // frontier folder - scan from here
            break;
        }
        node = next;                // cached, fully-scanned dir - keep descending
        isRelisted = false;
    }

    ScanPathToReference(node, absFile);
    return node->FindNodeWithPath(absFile);
}

// The folder node for 'dirPath' (absolute, normalized), descending from the deepest project root that owns
// it. Folders on the way that aren't in the tree are scanned in (unscanned frontier) or - when missing on
// disk - created. The default root only owns its own folder (it's a bucket for loose files, never scanned).
// nullptr when no root owns the path.
Workspace::Node::Ref Workspace::EnsureFolderNode(const std::filesystem::path &dirPath) {
    ProjectRoot::Ref owningRoot = nullptr;
    fs::path owningRootPath;
    for (auto &projectRoot : projectRoots) {
        auto rootPath = fs::absolute(projectRoot->GetRootPath()).lexically_normal();
        bool isOwner = (projectRoot == defaultRoot) ? (rootPath == dirPath) : IsAncestorPath(rootPath, dirPath);
        // Nested roots: the deepest one wins; a folder root at the default root's path wins over the default root
        auto isDeeper = (owningRoot == nullptr) || (rootPath.native().size() > owningRootPath.native().size());
        auto isSameOverDefault = (owningRoot == defaultRoot) && (rootPath == owningRootPath);
        if (isOwner && (isDeeper || isSameOverDefault)) {
            owningRoot = projectRoot;
            owningRootPath = rootPath;
        }
    }
    if (owningRoot == nullptr) {
        return nullptr;
    }

    auto node = owningRoot->GetRootNode();
    auto relPath = dirPath.lexically_relative(owningRootPath);
    for (const auto &folderName : relPath) {
        if (folderName.empty() || (folderName == ".")) {
            continue;
        }
        if ((owningRoot != defaultRoot) && !node->IsScanned()) {
            ScanNode(node);
        }
        auto folderPath = node->GetNodePath() / folderName;
        std::vector<Node::Ref> children;
        node->FlattenChilds(children);
        Node::Ref next = nullptr;
        for (auto &child : children) {
            if (child->GetNodePath().lexically_normal() == folderPath.lexically_normal()) {
                next = child;
                break;
            }
        }
        if (next == nullptr) {
            std::error_code ec;
            fs::create_directory(folderPath, ec);
            next = NewFolderNode(node, folderPath);
            if (next == nullptr) {
                logger->Error("Unable to create folder %s", folderPath.string().c_str());
                return nullptr;
            }
            next->SetIsScanned(true);       // new and empty - nothing to scan
        }
        node = next;
    }
    return node;
}

// Reference-guided shallow scan from a frontier folder toward refPath, reusing the same ApplyFsEntry
// seam + parent-stack adapter as ReadFolderToNode / ScanNode. The scanned region is fresh (below the
// frontier), so onLeaveDir's fullyScanned maps cleanly onto Node::isScanned with no demotion.
void Workspace::ScanPathToReference(Node::Ref startNode, const std::filesystem::path &refPath) {
    if (startNode == nullptr || !fs::is_directory(startNode->GetNodePath())) {
        return;
    }

    FolderScanner scanner;
    FolderScanner::Options opts;
    opts.rules = ExclusionRulesFor(startNode->GetNodePath());
    // No maxDepth: ScanToReference is bounded by the reference path, not the depth backstop.

    std::vector<Node::Ref> parents;
    parents.push_back(startNode);

    scanner.onEnterDir = [this, &parents](const fs::path &path, int) -> bool {
        auto parent = parents.back();
        Node::Ref node = (parent != nullptr) ? ApplyFsEntry(parent, path) : nullptr;
        parents.push_back(node);          // push even on failure to stay balanced with onLeaveDir
        return true;                      // descent is reference-driven inside ScanToReference
    };
    scanner.onFile = [this, &parents](const fs::path &path, int) {
        auto parent = parents.back();
        if (parent != nullptr) {
            ApplyFsEntry(parent, path);
        }
    };
    scanner.onLeaveDir = [this, &parents](const fs::path &, int, bool fullyScanned) {
        if (parents.back() != nullptr) {
            parents.back()->SetIsScanned(fullyScanned);
            if (fullyScanned) {
                WatchIfIgnored(parents.back());
            }
        }
        parents.pop_back();
    };

    scanner.ScanToReference(startNode->GetNodePath(), refPath, opts);
    // The scan root is never emitted, so mark it scanned here - we DID descend it toward refPath.
    startNode->SetIsScanned(true);
    WatchIfIgnored(startNode);
}

// Add a file-ref node AND eagerly create its Document (the caller is explicitly opening this file).
// Contrast with the folder scan, which adds path-only nodes via AddFileNode.
Workspace::Node::Ref Workspace::NewDocumentWithFileRef(Node::Ref parent, const std::filesystem::path &pathFileName) {
    DisableNotifications();
    auto node = AddFileNode(parent, pathFileName);
    node->SetNewFile(!fs::exists(pathFileName));
    EnsureDocumentForNode(node);
    EnableNotifications();

    NotifyChangeHandler();  // Note: This can be enabled/disabled - when reading a directory it is disabled and called once reading has completed./..

    return node;
}

// Add a path-only file node (no Document). The document is created lazily when the node is opened.
Workspace::Node::Ref Workspace::AddFileNode(Node::Ref parent, const std::filesystem::path &pathName) {
    auto node = parent->AddChild(pathName.filename().string());
    node->SetNodePath(pathName);    // also sets displayName from the path
    node->SetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFileRef);
    UpdateMetaDataForNode(node);
    return node;
}

// Lazily build the document/controller/buffer for a file node. Returns the existing document if present,
// or null for folder nodes. The language is derived from the node-path extension.
Document::Ref Workspace::EnsureDocumentForNode(Node::Ref node) {
    if (node == nullptr) {
        return nullptr;
    }
    if (node->GetDocument() != nullptr) {
        return node->GetDocument();
    }
    auto nodeType = node->GetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFolder);
    if (nodeType == Node::kNodeFolder) {
        return nullptr;
    }

    // The kind of file picks the buffer - an image is never read as text (docs/image-view.md §2.3)
    auto fileKind = FileKinds::FromEditorConfig().ForPath(node->GetNodePath());
    BufferBase::Ref buffer = nullptr;
    if (fileKind.bufferKind == BufferBase::kBufferKind::kImage) {
        auto imageConfig = Config::Instance()["image"];
        ImageBuffer::Limits limits;
        limits.maxSide = imageConfig.GetInt("max_side", limits.maxSide);
        limits.maxDecodedBytes = (uint64_t)imageConfig.GetInt("max_decoded_mb", 256) * 1024 * 1024;
        limits.maxLoadBytes = (uint64_t)imageConfig.GetInt("max_load_mb", 1024) * 1024 * 1024;
        buffer = ImageBuffer::Create(limits);
    } else {
        auto textBuffer = TextBuffer::CreateFileReferenceBuffer();
        textBuffer->SetLanguage(Editor::Instance().GetLanguageForFile(node->GetNodePath()));
        buffer = textBuffer;
    }

    Document::Ref document = Document::Create(buffer);
    document->SetFileKind(fileKind);
    document->SetViewMode(fileKind.defaultMode);
    node->SetDocument(document);        // also syncs the document's path from the node

    return document;
}

void Workspace::UpdateMetaDataForNode(Node::Ref node) {
    auto pathFileName = node->GetNodePath();
    if (std::filesystem::is_directory(pathFileName)) {
        node->SetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFolder);
        return;
    }

    node->SetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFileRef);

    if (!std::filesystem::exists(pathFileName)) {
        return;
    }

    node->SetMeta<size_t>(Node::kMetaKey_FileSize, std::filesystem::file_size(pathFileName));
    // Deduce read-only flag, in essence, if we as the owner can't write we simply mark as readonly...
    auto perms = std::filesystem::status(pathFileName).permissions();
    auto bCanWrite = (std::filesystem::perms::none == (perms & std::filesystem::perms::owner_write))?false:true;
    node->SetMeta<bool>(Node::kMetaKey_ReadOnly, !bCanWrite);
}


bool Workspace::RemoveDocument(Document::Ref document) {
    auto node = GetNodeFromDocument(document);
    return RemoveNode(node);
}

bool Workspace::RemoveNode(Node::Ref node) {
    if (node == nullptr) {
        return false;
    }
    if (node->GetParent() == nullptr) {
        return false;
    }
    // Note: can't use 'IsFolder' here - since it will check the filesystem::path property
    //       and if we have externally deleted that path - it will simply crash.
    auto nodeType = node->GetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFolder);
    if ((nodeType != Node::kNodeFolder) && (node->GetDocument() != nullptr)) {
        if (node->GetDocument() == activeDocument) {
            Editor::Instance().CloseDocument(node->GetDocument());
        }
    }

    node->GetParent()->DelChild(node);
    node->SetDocument(nullptr);

    NotifyChangeHandler();

    return true;

}


Workspace::Node::Ref Workspace::GetNodeFromDocument(Document::Ref document) {
    for(auto &projectRoot : projectRoots) {
        auto node = projectRoot->GetRootNode()->FindDocument(document);
        if (node != nullptr) {
            return node;
        }
    }
    return nullptr;
}

// Open a folder and create the workspace from the folder name...
bool Workspace::OpenFolder(const std::string &folder) {
    // Disable notifications - otherwise the callback is invoked for each added document...

    // If it doesn't exists - just leave..
    // Canonical, so every node path below is too ('goatedit .' would otherwise give '<dir>/.', and a
    // symlinked folder its link path) - the folder monitor reports canonical real paths.
    auto pathName = pathutil::CanonicalPath(fs::path(folder));
    if (!fs::exists(pathName)) {
        return false;
    }
    if (!fs::is_directory(pathName)) {
        return false;
    }

    auto name = pathutil::LastNameOfPath(pathName);

    DisableNotifications();
    auto projectRoot = GetOrAddProjectRoot(pathName, name);
    auto rootNode = projectRoot->GetRootNode();

    rootNode->SetNodePath(pathName);
    rootNode->SetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFolder);
    if (!ReadFolderToNode(rootNode, pathName)) {
        // Make sure we enable notification again...
        EnableNotifications();
        return false;
    }

    EnableNotifications();
    StartFolderMonitor(projectRoot);
    StartRepoMonitor(projectRoot);
    NotifyChangeHandler();
    return true;
}

// Started by the model when the folder opens (not by a view). Re-opening a folder keeps its running monitor.
void Workspace::StartFolderMonitor(ProjectRoot::Ref projectRoot) {
    if ((monitorFactory == nullptr) || projectRoot->HasFolderMonitor()) {
        return;
    }
    auto monitor = monitorFactory(projectRoot->GetRootPath());
    if (monitor == nullptr) {
        return;
    }
    projectRoot->SetDirtyFoldersHandler([this](const std::set<std::filesystem::path> &dirtyFolders, bool isLostEvents) {
        CheckOpenDocumentsOnDisk(dirtyFolders, isLostEvents);
        if (dirtyFoldersHandler != nullptr) {
            dirtyFoldersHandler(dirtyFolders, isLostEvents);
        }
    });
    if (!projectRoot->StartFolderMonitor(monitor, monitorPostToMain)) {
        logger->Error("Unable to start the folder monitor for: %s", projectRoot->GetRootPath().string().c_str());
    }
}


// Started with the folder monitor. Re-opening a folder keeps its running monitor.
void Workspace::StartRepoMonitor(ProjectRoot::Ref projectRoot) {
    if ((repoMonitorFactory == nullptr) || projectRoot->HasRepoMonitor()) {
        return;
    }
    auto monitor = repoMonitorFactory(projectRoot->GetRootPath());
    if (monitor == nullptr) {
        return;
    }
    // The monitor is the root's, and the root is ours: a handler that runs has both
    std::weak_ptr<ProjectRoot> weakRoot = projectRoot;
    monitor->SetChangedHandler([this, weakRoot](const ChangeSet::Ref &) {
        if (auto root = weakRoot.lock()) {
            ApplyChangeSet(root);
        }
    });
    projectRoot->StartRepoMonitor(monitor);
}

// A deleted file isn't on disk, so nothing else puts it in the tree: a node is added for it where its folder is in
// the tree and read (a folder not read yet shows the change on itself). It goes when the change set stops listing
// it - committed, or restored - unless it is back on disk or open.
void Workspace::ApplyChangeSet(ProjectRoot::Ref projectRoot) {
    auto changeSet = projectRoot->GetChangeSet();
    auto rootNode = projectRoot->GetRootNode();
    std::unordered_set<std::string> deleted;
    if (changeSet != nullptr) {
        for (auto &path : changeSet->Deleted()) {
            deleted.insert(ChangeSet::Key(path));
        }
    }

    std::vector<Node::Ref> kept;
    for (auto &node : projectRoot->DeletedNodes()) {
        // Gone with its folder (a reconcile)
        if (rootNode->FindNodeWithPath(node->GetNodePath()) != node) {
            continue;
        }
        if (deleted.erase(ChangeSet::Key(node->GetNodePath())) != 0) {
            kept.push_back(node);
            continue;
        }
        node->SetDeletedInChangeSet(false);
        bool isOpen = (node->GetDocument() != nullptr) && IsDocumentOpen(node->GetDocument());
        if (fs::exists(node->GetNodePath()) || isOpen) {
            continue;
        }
        if (auto parent = node->GetParent(); parent != nullptr) {
            parent->DelChild(node);
        }
    }

    for (auto &key : deleted) {
        fs::path path(key);
        // Kept already for an open document, struck through as gone from disk
        if (rootNode->FindNodeWithPath(path) != nullptr) {
            continue;
        }
        auto parentPath = path.parent_path().empty() ? fs::path(".") : path.parent_path();
        auto parent = rootNode->FindNodeWithPath(parentPath);
        if ((parent == nullptr) || !parent->IsFolder() || !parent->IsScanned()) {
            continue;
        }
        auto node = AddFileNode(parent, path);
        node->SetMissingOnDisk(true);
        node->SetDeletedInChangeSet(true);
        kept.push_back(node);
    }
    projectRoot->DeletedNodes() = std::move(kept);
    NotifyChangeHandler();
    if (changeSetAppliedHandler != nullptr) {
        changeSetAppliedHandler();
    }
}

void Workspace::CheckOpenDocumentsOnDisk(const std::set<std::filesystem::path> &dirtyFolders, bool isLostEvents) {
    // The monitor's folders and the documents' paths may be spelled differently ('./src', a symlink)
    std::unordered_set<std::string> folders;
    for (auto &folder : dirtyFolders) {
        std::error_code error;
        folders.insert(ChangeSet::Key(fs::weakly_canonical(folder, error)));
    }

    bool isChanged = false;
    for (auto &document : openDocuments) {
        auto &path = document->GetPath();
        if (path.empty()) {
            continue;
        }
        if (!isLostEvents) {
            std::error_code error;
            if (folders.count(ChangeSet::Key(fs::weakly_canonical(path, error).parent_path())) == 0) {
                continue;
            }
        }
        if (!document->IsChangedOnDisk()) {
            continue;
        }
        auto name = UnicodeHelper::utf8to32(path.filename().string());
        bool isShown = (document == Editor::Instance().GetActiveDocument());
        if (document->IsModified()) {
            // Merged (hitlist #85, way C): their changes apart from yours are taken in, a place you both changed is a
            // conflict. The shown file: the bar over its text says it - another one only here.
            if (!document->MergeFromDisk()) {
                if (!document->HasConflictOnDisk()) {
                    document->SetConflictOnDisk(true);
                    if (!isShown) {
                        Editor::Instance().ShowStatusMessage(U"'" + name + U"' changed on disk - your unsaved edits are kept");
                    }
                    isChanged = true;
                }
                continue;
            }
            isChanged = true;
            auto &merge = document->LastDiskMerge();
            if (document->HasConflictOnDisk()) {
                if (!isShown) {
                    Editor::Instance().ShowStatusMessage(U"'" + name + U"' changed on disk - merged, but you both changed "
                                                         + UnicodeHelper::utf8to32(std::to_string(document->NumDiskConflicts()))
                                                         + U" place(s): yours kept there (.take theirs)");
                }
            } else if (merge.taken.has_value()) {
                if (isShown) {
                    Editor::Instance().NoteReloaded(document, {merge.taken->first, merge.taken->second}, true);
                } else {
                    Editor::Instance().ShowStatusMessage(U"'" + name + U"' changed on disk - merged into your unsaved edits");
                }
            }
            continue;
        }
        if (document->ReloadFromDisk()) {
            isChanged = true;
            // The file being looked at jumped: say so, and where (hitlist #85)
            auto lines = document->LastReloadedLines();
            if (lines.has_value() && isShown) {
                Editor::Instance().NoteReloaded(document, {lines->first, lines->second});
            }
        }
    }
    if (isChanged) {
        Editor::Instance().TriggerUIRedraw();
    }
}

std::string Workspace::StatusMarkers(const Document::Ref &document) {
    std::string markers;
    if (document == nullptr) {
        return markers;
    }
    if (document->GetBuffer()->GetBufferState() == BufferBase::kBuffer_Changed) {
        markers += "* ";
    }
    if (document->GetBuffer()->IsReadOnly()) {
        markers += "R ";
    }
    // Changed on disk while it had unsaved edits - kept, not reloaded (docs/usability-round.md §0b)
    if (document->HasConflictOnDisk()) {
        markers += "[!] ";
    }
    // Gone from disk, kept open - cleared by the save that re-creates it
    auto node = GetNodeFromDocument(document);
    if ((node != nullptr) && node->IsMissingOnDisk()) {
        markers += "[D] ";
    }
    return markers;
}

GitStatus::kChange Workspace::ChangeOf(const Node::Ref &node) {
    if (node == nullptr) {
        return GitStatus::kChange::kNone;
    }
    auto top = node;
    while (top->GetParent() != nullptr) {
        top = top->GetParent();
    }
    for (auto &projectRoot : projectRoots) {
        if (projectRoot->GetRootNode() != top) {
            continue;
        }
        auto changeSet = projectRoot->GetChangeSet();
        if (changeSet == nullptr) {
            return GitStatus::kChange::kNone;
        }
        return node->IsFolder() ? changeSet->FolderChangeOf(node->GetNodePath()) : changeSet->ChangeOf(node->GetNodePath());
    }
    return GitStatus::kChange::kNone;
}

// Drive the pure FolderScanner over `folder`, building the Node subtree under rootNode. The adapter
// only supplies the parent for each discovered entry; ApplyFsEntry stays THE single fs->tree mutator and
// the exclude/depth/entry bounds now live in the scanner (not this recursion). This is the eager scan, so
// onEnterDir always descends. It runs SYNCHRONOUSLY on the calling (main) thread — the background-
// producer model in docs/folder-scanner.md §7 is gated on open-bugs #6 (Runloop::SwapQueues) and is
// deliberately NOT used here.
bool Workspace::ReadFolderToNode(Node::Ref rootNode, const std::filesystem::path &folder) {
    FolderScanner scanner;
    FolderScanner::Options opts;
    // Static prune (build dirs / .git)
    opts.rules = ExclusionRulesFor(folder);
    // Operational depth backstop only (symlink cycles are handled by the scanner's no-follow default);
    // generous so a legitimate deep tree is never truncated. NOT the build-dir filter (that's exclude).
    opts.maxDepth = Config::Instance()["workspace"].GetInt("max_scan_depth", 6);
    // What's read up front, on this thread: whole levels while they fit, the rest is read when expanded
    opts.maxEntries = (size_t)std::max(0, Config::Instance()["workspace"].GetInt("max_scan_entries", 5000));

    // The adapter's parent stack, kept in lock-step with onEnterDir/onLeaveDir (the scanner pairs them
    // for every directory, even a vetoed one), so push/pop balance regardless of descent.
    std::vector<Node::Ref> parents;
    parents.push_back(rootNode);

    scanner.onEnterDir = [this, &parents](const std::filesystem::path &path, int) -> bool {
        auto parent = parents.back();
        Node::Ref node = (parent != nullptr) ? ApplyFsEntry(parent, path) : nullptr;
        parents.push_back(node);          // push even on failure to stay balanced with onLeaveDir
        // couldn't create the node => don't descend. An ignored folder stays a frontier: 'cmake-build-debug'
        // costs one row until someone expands it
        return (node != nullptr) && !node->IsIgnored();
    };
    scanner.onFile = [this, &parents](const std::filesystem::path &path, int) {
        auto parent = parents.back();
        if (parent != nullptr) {
            ApplyFsEntry(parent, path);
        }
    };
    scanner.onLeaveDir = [&parents](const std::filesystem::path &, int, bool fullyScanned) {
        if (parents.back() != nullptr) {
            parents.back()->SetIsScanned(fullyScanned);
        }
        parents.pop_back();
    };

    scanner.Scan(folder, opts);
    return true;
}

// FS-6: shallow on-demand scan for a frontier folder: reconcile its direct children with disk, then mark
// it fully scanned. Discovered child directories arrive isScanned=false (they are the next frontier).
// Nodes already there are kept - a node holding an open document must survive a rescan. Never reads
// isScanned - it is an output of scanning, not an input to it. No notification (called from the view's
// expand, which mirrors the new level itself).
void Workspace::ScanNode(Node::Ref node) {
    if (node == nullptr || !fs::is_directory(node->GetNodePath())) {
        return;
    }
    DoReconcileFolder(node);
    FollowMovedDocuments();
    node->SetIsScanned(true);
    WatchIfIgnored(node);
}

// open-bugs #40: an ignored folder listed in the tree - by an expand, a file opened below it ('.o', a restored session)
// - is kept current by its root's monitor until the session ends. Hooked where a folder is listed, never at the expand.
void Workspace::WatchIfIgnored(const Node::Ref &folder) {
    if ((folder == nullptr) || !folder->IsIgnored()) {
        return;
    }
    auto folderPath = folder->GetNodePath().lexically_normal();
    ProjectRoot::Ref owningRoot = nullptr;
    size_t depthBest = 0;
    for (auto &projectRoot : projectRoots) {
        auto rootPath = projectRoot->GetRootPath().lexically_normal();
        auto depth = (size_t)std::distance(rootPath.begin(), rootPath.end());
        if ((projectRoot != defaultRoot) && IsAncestorPath(rootPath, folderPath) && (depth >= depthBest)) {
            owningRoot = projectRoot;
            depthBest = depth;
        }
    }
    if ((owningRoot != nullptr) && owningRoot->HasFolderMonitor()) {
        owningRoot->GetFolderMonitor()->WatchIgnored(folderPath);
    }
}

bool Workspace::ReconcileFolder(Node::Ref node) {
    if (!DoReconcileFolder(node)) {
        return false;
    }
    FollowMovedDocuments();
    NotifyChangeHandler();
    return true;
}

bool Workspace::DoReconcileFolder(Node::Ref node) {
    if (node == nullptr) {
        return false;
    }
    auto folderPath = node->GetNodePath();
    if (!fs::is_directory(folderPath)) {
        // The folder itself is gone (a root has nowhere to go - leave it)
        auto parent = node->GetParent();
        if (parent == nullptr) {
            return false;
        }
        if (!PruneGoneFromDisk(node)) {
            parent->DelChild(node);
        }
        return true;
    }

    // One level of what is on disk, excludes applied
    std::vector<fs::path> onDisk;
    FolderScanner scanner;
    FolderScanner::Options opts;
    opts.rules = ExclusionRulesFor(folderPath);
    opts.maxDepth = 1;
    scanner.onEnterDir = [&onDisk](const fs::path &path, int) -> bool {
        onDisk.push_back(path);
        return false;
    };
    scanner.onFile = [&onDisk](const fs::path &path, int) {
        onDisk.push_back(path);
    };
    scanner.Scan(folderPath, opts);

    std::vector<Node::Ref> children;
    node->FlattenChilds(children);
    std::unordered_map<std::string, Node::Ref> childByPath;
    for (auto &child : children) {
        childByPath[child->GetNodePath().lexically_normal().string()] = child;
    }

    bool isChanged = false;
    for (auto &path : onDisk) {
        auto itChild = childByPath.find(path.lexically_normal().string());
        if (itChild != childByPath.end()) {
            auto child = itChild->second;
            if (child->IsMissingOnDisk()) {
                // Back on disk (restored, or re-created by someone else)
                child->SetMissingOnDisk(false);
                isChanged = true;
            }
            // A '.gitignore' may have changed
            auto isIgnored = IsPathIgnored(path, child->IsFolder());
            if (child->IsIgnored() != isIgnored) {
                child->SetIgnored(isIgnored);
                isChanged = true;
            }
            childByPath.erase(itChild);
            continue;
        }
        auto child = ApplyFsEntry(node, path);
        if ((child != nullptr) && (child->GetMeta<int>(Node::kMetaKey_NodeType, Node::kNodeFolder) == Node::kNodeFolder)) {
            child->SetIsScanned(false);     // a new folder is a frontier - expanded on demand
        } else if (child != nullptr) {
            addedFileNodes.push_back(child);
        }
        isChanged = true;
    }

    // What is left wasn't listed. Something still on disk was filtered (excluded) - leave it; the rest is gone.
    for (auto &[path, child] : childByPath) {
        if (fs::exists(child->GetNodePath())) {
            continue;
        }
        // Never on disk: there for the change set, which takes it away (ApplyChangeSet)
        if (child->IsDeletedInChangeSet()) {
            continue;
        }
        bool wasMissing = child->IsMissingOnDisk();
        if (PruneGoneFromDisk(child)) {
            isChanged = isChanged || (child->IsMissingOnDisk() != wasMissing);
            continue;
        }
        node->DelChild(child);
        child->SetDocument(nullptr);
        isChanged = true;
    }
    return isChanged;
}

bool Workspace::FollowMovedDocuments() {
    auto vanished = std::move(vanishedOpenNodes);
    auto added = std::move(addedFileNodes);
    vanishedOpenNodes.clear();
    addedFileNodes.clear();
    bool isMoved = false;
    for (auto &entry : vanished) {
        auto oldNode = entry.node;
        auto document = oldNode->GetDocument();
        if ((document == nullptr) || !oldNode->IsMissingOnDisk() || !IsDocumentOpen(document)) {
            continue;
        }
        auto identity = document->GetFileIdentity();
        if (!identity.has_value()) {
            continue;
        }
        bool isFollowed = false;
        for (auto &newNode : added) {
            if ((newNode == nullptr) || (newNode->GetDocument() != nullptr) || (Platform::FileIdentityOf(newNode->GetNodePath()) != identity)) {
                continue;
            }
            newNode->SetDocument(document);     // the document takes the new path
            oldNode->SetDocument(nullptr);
            if (auto parent = oldNode->GetParent(); parent != nullptr) {
                parent->DelChild(oldNode);
            }
            newNode = nullptr;
            isFollowed = true;
            break;
        }
        isMoved = isMoved || isFollowed;
        if (!isFollowed && (--entry.flushesLeft > 0)) {
            vanishedOpenNodes.push_back(entry);
        }
    }
    return isMoved;
}

// THE single filesystem->tree mutator. Maps one filesystem entry to a node under parent:
// directories become folder nodes, regular files become path-only file nodes (document built lazily).
// Both the initial scan (ReadFolderToNode) and the folder monitor's create-callback go through here,
// so scan and live updates can never drift apart.
Workspace::Node::Ref Workspace::ApplyFsEntry(Node::Ref parent, const std::filesystem::path &path) {
    bool isFolder = fs::is_directory(path);
    Node::Ref node = nullptr;
    if (isFolder) {
        node = NewFolderNode(parent, path);
    } else if (fs::is_regular_file(path)) {
        node = AddFileNode(parent, path);
    }
    if (node != nullptr) {
        node->SetIgnored(IsPathIgnored(path, isFolder));
    }
    return node;
}

bool Workspace::IsPathIgnored(const std::filesystem::path &path, bool isFolder) {
    return ExclusionRulesFor(path)->Check(path, isFolder) == ExclusionRules::kVerdict::kIgnored;
}

Workspace::Node::Ref Workspace::NewFolderNode(Node::Ref parent, const std::filesystem::path &pathName) {
    if (!fs::is_directory(pathName)) {
        return nullptr;
    }
    auto name = pathutil::LastNameOfPath(pathName);
    auto dirNode = parent->AddChild(name);
    dirNode->SetNodePath(pathName);
    dirNode->SetMeta<int>(Node::kMetaKey_NodeType,Node::kNodeFolder);

    return dirNode;
}


// Return the existing ProjectRoot for rootPath, or create and register a new one.
// The default root is never returned: it is a bucket for loose files with no monitor and no reconcile, so a folder
// opened at the cwd after a file (`goatedit a.txt .`) gets a root of its own (open-bugs #21).
Workspace::ProjectRoot::Ref Workspace::GetOrAddProjectRoot(const std::filesystem::path &rootPath, const std::string &rootName) {
    for (auto &projectRoot : projectRoots) {
        if ((projectRoot != defaultRoot) && (projectRoot->GetRootPath() == rootPath)) {
            return projectRoot;
        }
    }

    // The monitor's dirty folders are reconciled through the SAME path as an expand (ApplyFsEntry stays
    // the single mutator); the root notifies once per flush.
    auto cbReconcile = [this](Node::Ref folder) -> bool {
        return DoReconcileFolder(folder);
    };
    auto cbChanged = [this]() {
        FollowMovedDocuments();
        NotifyChangeHandler();
    };

    auto projectRoot = ProjectRoot::Create(cbReconcile, cbChanged, rootPath, rootName);
    projectRoot->SetExclusionRules(CreateExclusionRules(rootPath));
    projectRoots.push_back(projectRoot);
    return projectRoot;
}


///////////////////////
