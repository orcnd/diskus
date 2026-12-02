// Application state and the per-frame UI. One App instance lives for the whole process.
#pragma once

#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/cleanup.h"
#include "core/duplicates.h"
#include "core/insights.h"
#include "core/scanner.h"
#include "core/snapshot.h"
#include "core/treemap.h"
#include "imgui.h"
#include "platform/mac.h"

namespace app {

using fsz::Node;

enum class View { Explorer, BigFiles, Changes, Cleanup, Junk, Duplicates, Basket };

struct BasketItem {
    std::string path;
    uint64_t size = 0;
    std::string source;  // "Gezgin", "Xcode DerivedData" ...
};

struct Row {
    const Node* node;
    int depth;
};

class App {
public:
    void init();
    void frame();
    bool wantsAnimation() const;   // keep drawing (scan running, HUD fading ...)
    void scanPath(const std::string& path);
    // For automated screenshots (DISKUS_VIEW / DISKUS_SNAPSHOT): switch view, and report background work.
    void debugSetView(const std::string& name);
    bool busy() const;

private:
    // ---- frame parts (ui.cpp) ----
    void drawToolbar(ImVec2 a, ImVec2 b);
    void drawLcd(ImVec2 a, ImVec2 b);
    void drawSidebar(ImVec2 a, ImVec2 b);
    void drawBottomBar(ImVec2 a, ImVec2 b);
    void drawWelcome(ImVec2 a, ImVec2 b);
    void drawAccessBanner(ImVec2 a, ImVec2 b);
    void drawTrashModal();
    void drawScanMenu();
    void handleShortcuts();
    void onScanFinished();

    // ---- views (views.cpp) ----
    void viewExplorer(ImVec2 a, ImVec2 b);
    void viewBigFiles(ImVec2 a, ImVec2 b);
    void viewChanges(ImVec2 a, ImVec2 b);
    void viewCleanup(ImVec2 a, ImVec2 b);
    void viewJunk(ImVec2 a, ImVec2 b);
    void viewDuplicates(ImVec2 a, ImVec2 b);
    void viewBasket(ImVec2 a, ImVec2 b);
    void drawPathBar(ImVec2 a, ImVec2 b);
    void drawTable(ImVec2 a, ImVec2 b);
    void drawSearchResults(ImVec2 a, ImVec2 b);
    void drawTreemap(ImVec2 a, ImVec2 b);
    void nodeContextMenu();
    bool needsTree(ImVec2 a, ImVec2 b, const char* what);
    void viewHeader(ImVec2& a, ImVec2 b, const char* title, const char* subtitle);

    // ---- helpers ----
    const std::vector<Node*>& children(const Node* n);
    void rebuildRows();
    void focusOn(const Node* n, bool pushHistory = true);
    void select(const Node* n, bool reveal);
    void openContextMenu(const Node* n);
    void addToBasket(const std::string& path, uint64_t size, const std::string& source);
    void addNodeToBasket(const Node* n, const std::string& source);
    bool inBasket(const std::string& path) const;
    bool basketCovers(const std::string& path) const;  // in the basket itself or inside a folder that is
    std::string lastCopyAtRisk() const;                // a duplicate group whose every copy would go
    uint64_t basketTotal() const;
    void moveBasketToTrash();
    void toast(std::string msg);
    std::string pathOf(const Node* n) const;
    bool treeLocked() const;  // a worker still reads the tree
    std::string snapshotFile(const std::string& root) const;
    int64_t now() const;

    fsz::Tree* tree() const { return scan_ ? &scan_->tree() : nullptr; }

    // scan
    std::unique_ptr<fsz::ScanSession> scan_;
    bool scanWasDone_ = false;
    std::vector<plat::Volume> volumes_;
    double volumesAt_ = -100;
    bool fullDiskAccess_ = true;
    bool bannerDismissed_ = false;
    std::string supportDir_;
    std::atomic<int> tmSnapshots_{-2};
    std::thread tmThread_;

    View view_ = View::Explorer;

    // explorer
    const Node* focus_ = nullptr;
    const Node* selected_ = nullptr;
    const Node* hovered_ = nullptr;
    const Node* contextNode_ = nullptr;
    bool openCtx_ = false;
    std::unordered_set<const Node*> expanded_;
    std::vector<const Node*> back_, forward_;
    std::unordered_map<const Node*, std::vector<Node*>> childCache_;
    uint64_t cacheGen_ = ~0ull;
    double cacheTime_ = -1;
    std::vector<Row> rows_;
    bool rowsDirty_ = true;
    bool scrollToSelection_ = false;
    float split_ = 0.52f;
    char search_[128] = {};
    std::vector<const Node*> searchResults_;
    std::string searchFor_;
    uint64_t searchGen_ = ~0ull;

    std::vector<fsz::TreemapRect> tmRects_;
    const Node* tmFocus_ = nullptr;
    ImVec2 tmSize_{0, 0};
    uint64_t tmGen_ = ~0ull;
    double tmTime_ = -1;

    // big files
    int bigMin_ = 1, bigAge_ = 0, bigCat_ = -1;
    std::vector<const Node*> bigList_;
    bool bigDirty_ = true;
    uint64_t bigGen_ = ~0ull;
    std::unordered_set<const Node*> bigPicked_;

    // changes
    fsz::Snapshot prevSnapshot_;
    bool hasPrevSnapshot_ = false;
    std::vector<fsz::Change> changes_;

    // cleanup
    std::unique_ptr<fsz::CleanupScan> cleanup_;
    std::set<std::string> cleanupOpen_;

    // junk
    std::vector<fsz::ProjectJunk> junk_;
    uint64_t junkGen_ = ~0ull;
    int junkAge_ = 0;
    std::unordered_set<const Node*> junkPicked_;

    // duplicates
    std::unique_ptr<fsz::DuplicateFinder> dups_;
    std::vector<fsz::DupGroup> dupGroups_;
    bool dupCollected_ = false;
    int dupMin_ = 1;
    std::unordered_set<const Node*> dupPicked_;

    // basket
    std::map<std::string, BasketItem> basket_;
    bool confirmTrash_ = false;
    uint64_t freedTotal_ = 0;
    std::vector<std::string> trashErrors_;

    // HUD
    std::string toast_;
    double toastAt_ = -100;
};

App& instance();

}  // namespace app
