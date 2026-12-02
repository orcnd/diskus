#include "ui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>

#include "core/categories.h"
#include "imgui_internal.h"
#include "skin.h"

namespace app {

using namespace fsz;

App& instance() {
    static App a;
    return a;
}

namespace {

constexpr float kToolbarH = 78;
constexpr float kSidebarW = 226;
constexpr float kBottomH = 58;

ImU32 kInk = IM_COL32(32, 34, 38, 255);
ImU32 kMuted = IM_COL32(110, 116, 124, 255);

uint64_t fnv1a(const std::string& s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// lifecycle

void App::init() {
    skin::init();
    supportDir_ = plat::appSupportDir();
    fullDiskAccess_ = plat::hasFullDiskAccess();
    tmThread_ = std::thread([this] { tmSnapshots_.store(plat::localSnapshotCount()); plat::requestRedraw(); });
    tmThread_.detach();
}

int64_t App::now() const { return static_cast<int64_t>(std::time(nullptr)); }

std::string App::snapshotFile(const std::string& root) const {
    char name[64];
    std::snprintf(name, sizeof name, "/snapshot-%016llx.bin", static_cast<unsigned long long>(fnv1a(root)));
    return supportDir_ + name;
}

bool App::wantsAnimation() const {
    if (scan_ && !scan_->done()) return true;
    if (cleanup_ && !cleanup_->done()) return true;
    if (dups_ && !dups_->done()) return true;
    if (ImGui::GetTime() - toastAt_ < 3.0) return true;
    return false;
}

bool App::busy() const {
    if (scan_ && !scan_->done()) return true;
    if (cleanup_ && !cleanup_->done()) return true;
    if (dups_ && !dups_->done()) return true;
    return false;
}

void App::debugSetView(const std::string& name) {
    if (name == "big") view_ = View::BigFiles;
    else if (name == "changes") view_ = View::Changes;
    else if (name == "cleanup") view_ = View::Cleanup;
    else if (name == "junk") view_ = View::Junk;
    else if (name == "basket") view_ = View::Basket;
    else if (name == "dups") {
        view_ = View::Duplicates;
        if (scan_ && scan_->done() && !dups_) {
            dups_ = std::make_unique<DuplicateFinder>(*tree(), 1'000'000);
            dups_->start();
        }
    } else view_ = View::Explorer;
}

bool App::treeLocked() const { return (scan_ && !scan_->done()) || (dups_ && !dups_->done()); }

void App::toast(std::string msg) {
    toast_ = std::move(msg);
    toastAt_ = ImGui::GetTime();
}

std::string App::pathOf(const Node* n) const { return tree() ? tree()->pathOf(n) : std::string(); }

void App::scanPath(const std::string& path) {
    if (path.empty()) return;
    // A modal (the trash confirmation) works on the current tree; ⌘O or a drop must not replace it.
    if (ImGui::GetCurrentContext() && ImGui::GetTopMostPopupModal()) return;
    // Workers that hold pointers into the old tree go first.
    dups_.reset();
    dupGroups_.clear();
    dupCollected_ = false;
    dupPicked_.clear();
    scan_.reset();

    focus_ = selected_ = hovered_ = contextNode_ = nullptr;
    expanded_.clear();
    back_.clear();
    forward_.clear();
    childCache_.clear();
    rows_.clear();
    rowsDirty_ = true;
    tmRects_.clear();
    tmFocus_ = nullptr;
    bigList_.clear();
    bigPicked_.clear();
    bigDirty_ = true;
    junk_.clear();
    junkPicked_.clear();
    junkGen_ = ~0ull;
    changes_.clear();
    hasPrevSnapshot_ = false;
    searchResults_.clear();
    searchFor_.clear();

    scan_ = std::make_unique<ScanSession>(ScanOptions{path, 0, false});
    scan_->start();
    scanWasDone_ = false;
    focus_ = scan_->tree().root();
    if (view_ == View::Basket || view_ == View::Cleanup) view_ = View::Explorer;
    volumesAt_ = -100;
}

void App::onScanFinished() {
    rowsDirty_ = true;
    childCache_.clear();
    bigDirty_ = true;
    fullDiskAccess_ = plat::hasFullDiskAccess();
    if (scan_->cancelled()) {
        toast("Tarama durduruldu");
        return;
    }
    if (!scan_->error().empty()) {
        toast(scan_->error());
        return;
    }
    const std::string root = scan_->tree().rootPath();
    std::string file = snapshotFile(root);
    hasPrevSnapshot_ = loadSnapshot(file, prevSnapshot_) && prevSnapshot_.root == root;
    if (hasPrevSnapshot_) changes_ = diffSnapshot(scan_->tree(), prevSnapshot_);
    saveSnapshot(takeSnapshot(scan_->tree()), file);
    char msg[160];
    std::snprintf(msg, sizeof msg, "Tarama bitti: %s, %.1f sn", formatSize(scan_->tree().root()->size.load()).c_str(),
                  scan_->elapsedSeconds());
    toast(msg);
}

// ---------------------------------------------------------------------------------------------
// basket

bool App::inBasket(const std::string& path) const { return basket_.count(path) > 0; }

bool App::basketCovers(const std::string& path) const {
    if (basket_.count(path)) return true;
    for (size_t slash = path.rfind('/'); slash != std::string::npos && slash > 0; slash = path.rfind('/', slash - 1))
        if (basket_.count(path.substr(0, slash))) return true;
    return false;
}

std::string App::lastCopyAtRisk() const {
    if (!dupCollected_ || !tree()) return {};
    for (const auto& g : dupGroups_) {
        if (g.files.size() < 2) continue;
        bool all = true;
        for (const Node* f : g.files)
            if (f->is(kDeleted) || !basketCovers(tree()->pathOf(f))) { all = false; break; }
        if (all) return tree()->pathOf(g.files.front());
    }
    return {};
}

uint64_t App::basketTotal() const {
    uint64_t t = 0;
    for (const auto& [p, it] : basket_) t += it.size;
    return t;
}

void App::addToBasket(const std::string& path, uint64_t size, const std::string& source) {
    if (isProtectedPath(path)) {
        toast("Bu konum korunuyor, sepete eklenemez");
        return;
    }
    // Already covered by a folder in the basket?
    for (const auto& [p, it] : basket_)
        if (path.size() > p.size() && path.compare(0, p.size(), p) == 0 && path[p.size()] == '/') return;
    // Drop entries this one covers.
    for (auto it = basket_.begin(); it != basket_.end();) {
        const std::string& p = it->first;
        if (p.size() > path.size() && p.compare(0, path.size(), path) == 0 && p[path.size()] == '/') it = basket_.erase(it);
        else ++it;
    }
    basket_[path] = BasketItem{path, size, source};
}

void App::addNodeToBasket(const Node* n, const std::string& source) {
    if (!n || !tree()) return;
    addToBasket(pathOf(n), n->size.load(), source);
}

void App::moveBasketToTrash() {
    if (treeLocked()) {  // a scan or duplicate search started while the dialog was open
        toast("Tarama ya da arama sürerken taşınamaz");
        return;
    }
    if (std::string risk = lastCopyAtRisk(); !risk.empty()) {
        toast("Bir dosyanın tüm kopyaları sepette, hiçbiri taşınmadı");
        trashErrors_ = {"Tüm kopyaları sepette: " + risk};
        return;
    }
    trashErrors_.clear();
    uint64_t freed = 0;
    int moved = 0;
    for (auto it = basket_.begin(); it != basket_.end();) {
        std::string err;
        if (isProtectedPath(it->first)) {
            trashErrors_.push_back(it->first + ": korunan konum");
            ++it;
            continue;
        }
        if (plat::moveToTrash(it->first, err)) {
            freed += it->second.size;
            ++moved;
            if (tree()) {
                if (Node* n = tree()->find(it->first)) {
                    auto under = [n](const Node* x) {
                        for (const Node* p = x; p; p = p->parent)
                            if (p == n) return true;
                        return false;
                    };
                    if (under(selected_)) selected_ = nullptr;
                    if (under(hovered_)) hovered_ = nullptr;
                    if (under(contextNode_)) contextNode_ = nullptr;
                    if (under(focus_)) focus_ = n->parent;
                    for (auto* hist : {&back_, &forward_})
                        hist->erase(std::remove_if(hist->begin(), hist->end(), under), hist->end());
                    tree()->remove(n);
                }
            }
            it = basket_.erase(it);
        } else {
            trashErrors_.push_back(it->first + ": " + err);
            ++it;
        }
    }
    freedTotal_ += freed;
    rowsDirty_ = true;
    childCache_.clear();
    bigDirty_ = true;
    junkGen_ = ~0ull;
    bigPicked_.clear();
    junkPicked_.clear();
    dupPicked_.clear();
    if (dups_ && dups_->done()) {  // drop groups that lost members
        dups_.reset();
        dupGroups_.clear();
        dupCollected_ = false;
    }
    if (cleanup_ && cleanup_->done()) cleanup_.reset();  // measure again next time
    volumesAt_ = -100;
    char msg[160];
    std::snprintf(msg, sizeof msg, "%d öğe Çöp Kutusu'na taşındı (%s)", moved, formatSize(freed).c_str());
    toast(msg);
}

// ---------------------------------------------------------------------------------------------
// frame

void App::frame() {
    ImGuiIO& io = ImGui::GetIO();
    double t = ImGui::GetTime();
    if (t - volumesAt_ > 30) {
        volumes_ = plat::volumes();
        volumesAt_ = t;
    }
    if (scan_ && scan_->done() && !scanWasDone_) {
        scanWasDone_ = true;
        onScanFinished();
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                     ImGuiWindowFlags_NoScrollWithMouse);
    ImVec2 W = vp->Size;
    ImVec2 o = vp->Pos;

    drawToolbar(o, ImVec2(o.x + W.x, o.y + kToolbarH));
    drawSidebar(ImVec2(o.x, o.y + kToolbarH), ImVec2(o.x + kSidebarW, o.y + W.y - kBottomH));
    drawBottomBar(ImVec2(o.x, o.y + W.y - kBottomH), ImVec2(o.x + W.x, o.y + W.y));

    ImVec2 ca(o.x + kSidebarW, o.y + kToolbarH), cb(o.x + W.x, o.y + W.y - kBottomH);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ca, cb, IM_COL32(255, 255, 255, 255));

    if (!scan_ && view_ == View::Explorer) {
        drawWelcome(ca, cb);
    } else {
        // Only where TCC-protected folders live: the whole disk or the home folder.
        bool protectedRoot = scan_ && (scan_->tree().rootPath() == "/" || scan_->tree().rootPath() == homeDir() ||
                                       scan_->tree().rootPath() == "/Users" || scan_->tree().rootPath() == homeDir() + "/Library");
        bool banner = !fullDiskAccess_ && !bannerDismissed_ && protectedRoot && scan_->stats().errors.load() > 0;
        if (banner) {
            drawAccessBanner(ca, ImVec2(cb.x, ca.y + 32));
            ca.y += 32;
        }
        switch (view_) {
            case View::Explorer: viewExplorer(ca, cb); break;
            case View::BigFiles: viewBigFiles(ca, cb); break;
            case View::Changes: viewChanges(ca, cb); break;
            case View::Cleanup: viewCleanup(ca, cb); break;
            case View::Junk: viewJunk(ca, cb); break;
            case View::Duplicates: viewDuplicates(ca, cb); break;
            case View::Basket: viewBasket(ca, cb); break;
        }
    }
    // the toolbar casts a soft shadow on the content
    skin::gradientRect(dl, ImVec2(o.x + kSidebarW, o.y + kToolbarH), ImVec2(o.x + W.x, o.y + kToolbarH + 6),
                       IM_COL32(0, 0, 0, 40), IM_COL32(0, 0, 0, 0));

    nodeContextMenu();
    drawScanMenu();
    drawTrashModal();
    handleShortcuts();
    ImGui::End();

    double age = t - toastAt_;
    if (age < 3.0) skin::hud(toast_.c_str(), age < 2.4 ? 1.0f : static_cast<float>((3.0 - age) / 0.6));
    (void)io;
}

void App::handleShortcuts() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_O)) scanPath(plat::chooseFolder());
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_R) && scan_ && scan_->done())
        scanPath(scan_->tree().rootPath());
    const View order[] = {View::Explorer, View::BigFiles, View::Changes, View::Cleanup, View::Junk, View::Duplicates, View::Basket};
    for (int i = 0; i < 7; ++i)
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | static_cast<ImGuiKey>(ImGuiKey_1 + i))) view_ = order[i];
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_Backspace) && selected_) {
        addNodeToBasket(selected_, "Gezgin");
        toast(std::string("Sepete eklendi: ") + selected_->name);
    }
}

// ---------------------------------------------------------------------------------------------
// toolbar

void App::drawToolbar(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::metalPanel(dl, a, b);

    std::string title = "Diskus";
    if (scan_) title += std::string("  ·  ") + scan_->tree().root()->name;
    ImVec2 ts = skin::measure(skin::fonts.bold, 13, title.c_str());
    skin::embossed(dl, skin::fonts.bold, 13, ImVec2(a.x + (b.x - a.x - ts.x) * 0.5f, a.y + 6), IM_COL32(60, 62, 66, 255),
                   title.c_str());

    float y = a.y + 36;
    ImGui::SetCursorScreenPos(ImVec2(a.x + 14, y));
    bool canBack = !back_.empty(), canFwd = !forward_.empty();
    if (skin::button("back", "", ImVec2(30, 24), skin::Look::Metal, canBack, skin::IconBack) && canBack) {
        forward_.push_back(focus_);
        const Node* n = back_.back();
        back_.pop_back();
        focusOn(n, false);
    }
    ImGui::SetCursorScreenPos(ImVec2(a.x + 46, y));
    if (skin::button("fwd", "", ImVec2(30, 24), skin::Look::Metal, canFwd, skin::IconForward) && canFwd) {
        back_.push_back(focus_);
        const Node* n = forward_.back();
        forward_.pop_back();
        focusOn(n, false);
    }
    bool canUp = focus_ && focus_->parent;
    ImGui::SetCursorScreenPos(ImVec2(a.x + 84, y));
    if (skin::button("up", "", ImVec2(30, 24), skin::Look::Metal, canUp, skin::IconUp) && canUp) focusOn(focus_->parent);

    float lcdW = std::clamp((b.x - a.x) * 0.40f, 340.0f, 560.0f);
    float lcdX = a.x + (b.x - a.x - lcdW) * 0.5f;
    drawLcd(ImVec2(lcdX, a.y + 27), ImVec2(lcdX + lcdW, b.y - 7));

    float right = b.x - 14;
    float searchW = std::clamp(right - (lcdX + lcdW) - 150, 120.0f, 210.0f);
    ImGui::SetCursorScreenPos(ImVec2(right - searchW, y + 1));
    if (skin::searchField("##search", search_, sizeof search_, searchW, "Dosya ara")) {
        view_ = View::Explorer;
        searchGen_ = ~0ull;
    }
    float bx = right - searchW - 104;
    ImGui::SetCursorScreenPos(ImVec2(bx, y));
    bool scanning = scan_ && !scan_->done();
    if (scanning) {
        if (skin::button("stop", "Durdur", ImVec2(92, 24), skin::Look::Red, true, skin::IconStop)) scan_->cancel();
    } else if (skin::button("scan", "Tara", ImVec2(92, 24), skin::Look::Aqua, true, skin::IconRefresh)) {
        ImGui::OpenPopup("scan-menu");
    }
}

void App::drawScanMenu() {
    ImGui::SetNextWindowSizeConstraints(ImVec2(260, 0), ImVec2(400, 600));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 6));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 2));
    if (ImGui::BeginPopup("scan-menu")) {
        if (scan_ && scan_->done()) {
            if (ImGui::Selectable(("Yeniden tara: " + scan_->tree().rootPath()).c_str())) scanPath(scan_->tree().rootPath());
            ImGui::Separator();
        }
        for (const auto& v : volumes_) {
            std::string label = v.name + "   (" + formatSize(v.total - v.available) + " dolu)";
            if (ImGui::Selectable(label.c_str())) scanPath(v.path);
        }
        ImGui::Separator();
        if (ImGui::Selectable("Ev klasörü")) scanPath(homeDir());
        if (ImGui::Selectable("Klasör seç…   ⌘O")) scanPath(plat::chooseFolder());
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

void App::drawLcd(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::lcdPanel(dl, a, b);
    ImU32 ink = IM_COL32(44, 50, 36, 255);
    ImU32 dim = IM_COL32(92, 100, 80, 255);
    float cx = (a.x + b.x) * 0.5f;
    auto centered = [&](ImFont* f, float size, float y, ImU32 col, const std::string& s) {
        ImVec2 ts = skin::measure(f, size, s.c_str());
        float maxW = b.x - a.x - 24;
        if (ts.x > maxW) skin::textClipped(dl, f, size, ImVec2(a.x + 12, y), maxW, col, s.c_str());
        else skin::text(dl, f, size, ImVec2(cx - ts.x * 0.5f, y), col, s.c_str());
    };
    if (!scan_) {
        centered(skin::fonts.bold, 13, a.y + 5, ink, "Diskus");
        centered(skin::fonts.regular, 11, a.y + 22, dim, "Taramak için bir konum seç ya da klasör sürükle");
        return;
    }
    const auto& st = scan_->stats();
    char line[256];
    if (!scan_->done()) {
        std::snprintf(line, sizeof line, "Taranıyor…  %s dosya  ·  %s  ·  %.1f sn", formatCount(st.files).c_str(),
                      formatSize(st.bytes).c_str(), scan_->elapsedSeconds());
        centered(skin::fonts.bold, 12, a.y + 4, ink, line);
        centered(skin::fonts.regular, 11, a.y + 19, dim, scan_->currentPath());
        float pw = (b.x - a.x) * 0.6f;
        skin::progressBar(dl, ImVec2(cx - pw * 0.5f, b.y - 10), ImVec2(cx + pw * 0.5f, b.y - 4), 1, true,
                          static_cast<float>(ImGui::GetTime()));
        return;
    }
    const Node* root = scan_->tree().root();
    std::snprintf(line, sizeof line, "%s  ·  %s", root->name, formatSize(root->size.load()).c_str());
    centered(skin::fonts.bold, 13, a.y + 5, ink, line);
    std::string detail = formatCount(st.files) + " dosya  ·  " + formatCount(st.dirs) + " klasör  ·  ";
    char secs[32];
    std::snprintf(secs, sizeof secs, "%.1f sn", scan_->elapsedSeconds());
    detail += secs;
    if (st.errors.load()) detail += "  ·  " + formatCount(st.errors) + " okunamadı";
    if (freedTotal_) detail += "  ·  " + formatSize(freedTotal_) + " temizlendi";
    centered(skin::fonts.regular, 11, a.y + 23, dim, detail);
}

// ---------------------------------------------------------------------------------------------
// sidebar

void App::drawSidebar(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::sourceListBackground(dl, a, b);
    float y = a.y + 12;
    ImU32 header = IM_COL32(112, 124, 138, 255);

    auto section = [&](const char* s) {
        skin::embossed(dl, skin::fonts.bold, 11, ImVec2(a.x + 14, y), header, s);
        y += 20;
    };
    auto selection = [&](float top, float h) {
        ImVec2 p0(a.x, top), p1(b.x - 1, top + h);
        skin::gradientRect(dl, p0, p1, IM_COL32(104, 160, 226, 255), IM_COL32(44, 108, 196, 255));
        dl->AddLine(ImVec2(p0.x, p0.y + 0.5f), ImVec2(p1.x, p0.y + 0.5f), IM_COL32(140, 186, 240, 255));
        dl->AddLine(ImVec2(p0.x, p1.y - 0.5f), ImVec2(p1.x, p1.y - 0.5f), IM_COL32(30, 84, 164, 255));
    };
    auto item = [&](const char* id, skin::Icon ic, const char* label, bool selected, const char* badgeText = nullptr) {
        float h = 24;
        ImGui::SetCursorScreenPos(ImVec2(a.x, y));
        bool clicked = ImGui::InvisibleButton(id, ImVec2(b.x - a.x - 1, h));
        bool hov = ImGui::IsItemHovered();
        if (selected) selection(y, h);
        else if (hov) dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x - 1, y + h), IM_COL32(255, 255, 255, 70));
        ImU32 ic_col = selected ? IM_COL32_WHITE : IM_COL32(84, 98, 116, 255);
        skin::icon(dl, ic, ImVec2(a.x + 26, y + h * 0.5f), 15, ic_col);
        if (selected) {
            skin::text(dl, skin::fonts.bold, 13, ImVec2(a.x + 44, y + 4), IM_COL32(0, 0, 0, 80), label);
            skin::text(dl, skin::fonts.bold, 13, ImVec2(a.x + 44, y + 5), IM_COL32_WHITE, label);
        } else {
            skin::embossed(dl, skin::fonts.regular, 13, ImVec2(a.x + 44, y + 5), kInk, label);
        }
        if (badgeText) skin::badge(dl, ImVec2(b.x - 12, y + h * 0.5f), badgeText, selected ? IM_COL32(30, 84, 164, 255) : IM_COL32(140, 155, 175, 255));
        y += h;
        return clicked;
    };

    section("KONUMLAR");
    std::string scanned = scan_ ? scan_->tree().rootPath() : "";
    for (size_t i = 0; i < volumes_.size() && i < 6; ++i) {
        const auto& v = volumes_[i];
        float h = 38;
        ImGui::SetCursorScreenPos(ImVec2(a.x, y));
        ImGui::PushID(static_cast<int>(i));
        bool clicked = ImGui::InvisibleButton("vol", ImVec2(b.x - a.x - 1, h));
        bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        bool sel = scanned == v.path;
        if (sel) selection(y, h);
        else if (hov) dl->AddRectFilled(ImVec2(a.x, y), ImVec2(b.x - 1, y + h), IM_COL32(255, 255, 255, 70));
        skin::driveIcon(dl, ImVec2(a.x + 27, y + 15), 26);
        ImU32 tc = sel ? IM_COL32_WHITE : kInk;
        skin::textClipped(dl, skin::fonts.bold, 12, ImVec2(a.x + 46, y + 4), b.x - a.x - 56, tc, v.name.c_str());
        uint64_t used = v.total > v.availableImportant ? v.total - v.availableImportant : 0;
        float frac = v.total ? static_cast<float>(double(used) / double(v.total)) : 0;
        ImU32 barCol = frac > 0.9f ? IM_COL32(220, 70, 60, 255) : (frac > 0.75f ? IM_COL32(236, 170, 40, 255) : IM_COL32(70, 140, 220, 255));
        skin::sizeBar(dl, ImVec2(a.x + 46, y + 20), ImVec2(b.x - 74, y + 27), frac, barCol);
        std::string freeS = formatSize(v.availableImportant) + " boş";
        skin::text(dl, skin::fonts.regular, 10, ImVec2(b.x - 70, y + 18), sel ? IM_COL32(230, 240, 255, 255) : kMuted, freeS.c_str());
        if (clicked && !(scan_ && !scan_->done())) scanPath(v.path);
        y += h;
    }
    if (item("home", skin::IconHome, "Ev klasörü", scanned == homeDir()) && !(scan_ && !scan_->done())) scanPath(homeDir());
    if (item("choose", skin::IconChooser, "Klasör seç…", false) && !(scan_ && !scan_->done())) scanPath(plat::chooseFolder());

    y += 10;
    section("ANALİZ");
    if (item("v-explorer", skin::IconMap, "Gezgin", view_ == View::Explorer)) view_ = View::Explorer;
    if (item("v-big", skin::IconBig, "Büyük & eski dosyalar", view_ == View::BigFiles)) view_ = View::BigFiles;
    std::string chg = hasPrevSnapshot_ && !changes_.empty() ? std::to_string(changes_.size()) : "";
    if (item("v-changes", skin::IconChart, "Neler büyüdü?", view_ == View::Changes, chg.empty() ? nullptr : chg.c_str()))
        view_ = View::Changes;

    y += 10;
    section("TEMİZLİK");
    if (item("v-cleanup", skin::IconSparkle, "Temizlik önerileri", view_ == View::Cleanup)) view_ = View::Cleanup;
    if (item("v-junk", skin::IconCode, "Proje çöpleri", view_ == View::Junk)) view_ = View::Junk;
    if (item("v-dups", skin::IconCopies, "Kopya dosyalar", view_ == View::Duplicates)) view_ = View::Duplicates;
    std::string bc = basket_.empty() ? "" : std::to_string(basket_.size());
    if (item("v-basket", skin::IconBasket, "Temizlik sepeti", view_ == View::Basket, bc.empty() ? nullptr : bc.c_str()))
        view_ = View::Basket;

    // basket summary at the bottom of the source list
    if (!basket_.empty()) {
        ImVec2 p0(a.x + 12, b.y - 64), p1(b.x - 12, b.y - 12);
        skin::insetWell(dl, p0, p1, 8, IM_COL32(200, 210, 222, 255));
        std::string s = formatSize(basketTotal());
        skin::embossed(dl, skin::fonts.bold, 18, ImVec2(p0.x + 12, p0.y + 7), IM_COL32(40, 60, 90, 255), s.c_str());
        skin::embossed(dl, skin::fonts.regular, 11, ImVec2(p0.x + 12, p0.y + 31), kMuted, "sepette, temizlenmeyi bekliyor");
    }
}

// ---------------------------------------------------------------------------------------------
// bottom capacity bar (iTunes style)

void App::drawBottomBar(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::metalPanel(dl, a, b, false);
    dl->AddLine(ImVec2(a.x, a.y + 0.5f), ImVec2(b.x, a.y + 0.5f), IM_COL32(90, 92, 96, 255));

    struct Seg { const char* label; uint64_t bytes; ImU32 color; };
    std::vector<Seg> segs;
    uint64_t total = 0;
    std::string caption;
    if (scan_) {
        const auto& st = scan_->stats();
        for (int i = 0; i < static_cast<int>(Category::Count); ++i) {
            uint64_t v = st.categoryBytes[static_cast<size_t>(i)].load();
            if (v) segs.push_back({categoryLabel(static_cast<Category>(i)), v, skin::categoryColor(i)});
        }
        std::sort(segs.begin(), segs.end(), [](const Seg& x, const Seg& y) { return x.bytes > y.bytes; });
        uint64_t scanned = scan_->tree().root()->size.load();
        // A whole volume: show what the scan could not see, and the free space.
        const plat::Volume* vol = nullptr;
        for (const auto& v : volumes_)
            if (v.path == scan_->tree().rootPath()) vol = &v;
        if (vol && scan_->done()) {
            uint64_t used = vol->total - vol->availableImportant;
            if (used > scanned) segs.push_back({"Sistem, anlık görüntü & gizli", used - scanned, IM_COL32(120, 124, 130, 255)});
            segs.push_back({"Boş", vol->availableImportant, IM_COL32(236, 238, 240, 255)});
            total = vol->total;
            caption = vol->name + ": " + formatSize(vol->availableImportant) + " boş / " + formatSize(vol->total);
        } else {
            for (const auto& s : segs) total += s.bytes;
        }
    }

    float x0 = a.x + 16, x1 = b.x - 16, barY = a.y + 9, barH = 18;
    ImVec2 ba(x0, barY), bb(x1, barY + barH);
    skin::insetWell(dl, ba, bb, barH * 0.5f, IM_COL32(220, 222, 226, 255));
    if (total > 0) {
        float x = ba.x + 1;
        float span = bb.x - ba.x - 2;
        dl->PushClipRect(ImVec2(ba.x + 1, ba.y + 1), ImVec2(bb.x - 1, bb.y - 1), true);
        for (size_t i = 0; i < segs.size(); ++i) {
            float w = span * static_cast<float>(double(segs[i].bytes) / double(total));
            if (w < 0.5f) continue;
            ImDrawFlags corners = ImDrawFlags_RoundNone;
            float r = 0;
            if (i == 0) { corners = ImDrawFlags_RoundLeft; r = barH * 0.5f - 1; }
            if (i + 1 == segs.size()) { corners = i == 0 ? ImDrawFlags_RoundAll : ImDrawFlags_RoundRight; r = barH * 0.5f - 1; }
            ImVec2 p0(x, ba.y + 1), p1(std::min(x + w, bb.x - 1), bb.y - 1);
            skin::gradientRect(dl, p0, p1, skin::lighten(segs[i].color, 0.3f), skin::darken(segs[i].color, 0.1f), r, corners);
            if (x > ba.x + 2) dl->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), IM_COL32(255, 255, 255, 120));
            x += w;
        }
        dl->PopClipRect();
        skin::gloss(dl, ImVec2(ba.x + 1, ba.y + 1), ImVec2(bb.x - 1, bb.y - 1), barH * 0.5f - 1, 0.5f);
    }
    // legend
    float lx = x0 + 4, ly = barY + barH + 9;
    for (const auto& s : segs) {
        std::string label = std::string(s.label) + "  " + formatSize(s.bytes);
        float w = skin::measure(skin::fonts.regular, 11, label.c_str()).x + 30;
        if (lx + w > x1 - (caption.empty() ? 0 : 260)) break;
        dl->AddCircleFilled(ImVec2(lx + 5, ly + 7), 5, skin::darken(s.color, 0.2f));
        dl->AddCircleFilled(ImVec2(lx + 5, ly + 6.5f), 4, s.color);
        skin::embossed(dl, skin::fonts.regular, 11, ImVec2(lx + 14, ly), IM_COL32(50, 52, 56, 255), label.c_str());
        lx += w;
    }
    if (!caption.empty()) {
        float w = skin::measure(skin::fonts.bold, 11, caption.c_str()).x;
        skin::embossed(dl, skin::fonts.bold, 11, ImVec2(x1 - w, ly), IM_COL32(50, 52, 56, 255), caption.c_str());
    }
    if (!scan_) skin::embossed(dl, skin::fonts.regular, 11, ImVec2(x0 + 4, ly), kMuted, "Tarama yapılmadı");
}

// ---------------------------------------------------------------------------------------------
// empty state

void App::drawWelcome(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::linenPanel(dl, a, b);
    float w = std::min(560.0f, b.x - a.x - 60), h = 330;
    ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    ImVec2 p0(c.x - w * 0.5f, c.y - h * 0.5f), p1(c.x + w * 0.5f, c.y + h * 0.5f);
    skin::leatherCard(dl, p0, p1);

    skin::driveIcon(dl, ImVec2(c.x, p0.y + 54), 64);
    const char* title = "Diskus";
    ImVec2 ts = skin::measure(skin::fonts.bold, 30, title);
    skin::embossed(dl, skin::fonts.bold, 30, ImVec2(c.x - ts.x * 0.5f, p0.y + 86), IM_COL32(246, 232, 204, 255), title, true);
    const char* sub = "Diskinde yer kaplayanları bul, güvenle temizle.";
    ts = skin::measure(skin::fonts.regular, 13, sub);
    skin::embossed(dl, skin::fonts.regular, 13, ImVec2(c.x - ts.x * 0.5f, p0.y + 128), IM_COL32(228, 206, 172, 255), sub, true);

    const plat::Volume* boot = nullptr;
    for (const auto& v : volumes_)
        if (v.isRoot) boot = &v;
    float by = p0.y + 168;
    if (boot) {
        uint64_t used = boot->total - boot->availableImportant;
        float frac = static_cast<float>(double(used) / double(std::max<uint64_t>(1, boot->total)));
        ImVec2 ga(c.x - 200, by), gb(c.x + 200, by + 14);
        skin::insetWell(dl, ga, gb, 7, IM_COL32(40, 24, 14, 255), true);
        skin::gradientRect(dl, ImVec2(ga.x + 1, ga.y + 1), ImVec2(ga.x + 1 + (gb.x - ga.x - 2) * frac, gb.y - 1),
                           IM_COL32(250, 214, 140, 255), IM_COL32(204, 140, 50, 255), 6);
        skin::gloss(dl, ImVec2(ga.x + 1, ga.y + 1), ImVec2(gb.x - 1, gb.y - 1), 6, 0.35f);
        std::string cap = boot->name + ":  " + formatSize(used) + " dolu,  " + formatSize(boot->availableImportant) + " boş";
        ts = skin::measure(skin::fonts.regular, 11, cap.c_str());
        skin::embossed(dl, skin::fonts.regular, 11, ImVec2(c.x - ts.x * 0.5f, by + 20), IM_COL32(228, 206, 172, 255), cap.c_str(), true);
        by += 50;
    }
    float bw = 168, gap = 12;
    float x = c.x - (bw * 3 + gap * 2) * 0.5f;
    ImGui::SetCursorScreenPos(ImVec2(x, by));
    if (skin::button("w-boot", boot ? (boot->name + " tara").c_str() : "Diski tara", ImVec2(bw, 28), skin::Look::Aqua, true, skin::IconDisk))
        scanPath(boot ? boot->path : "/");
    ImGui::SetCursorScreenPos(ImVec2(x + bw + gap, by));
    if (skin::button("w-home", "Ev klasörü", ImVec2(bw, 28), skin::Look::Metal, true, skin::IconHome)) scanPath(homeDir());
    ImGui::SetCursorScreenPos(ImVec2(x + 2 * (bw + gap), by));
    if (skin::button("w-choose", "Klasör seç…", ImVec2(bw, 28), skin::Look::Metal, true, skin::IconChooser))
        scanPath(plat::chooseFolder());
    const char* hint = "ya da bir klasörü pencereye sürükle";
    ts = skin::measure(skin::fonts.regular, 11, hint);
    skin::embossed(dl, skin::fonts.regular, 11, ImVec2(c.x - ts.x * 0.5f, p1.y - 34), IM_COL32(210, 186, 150, 255), hint, true);
}

void App::drawAccessBanner(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::gradientRect(dl, a, b, IM_COL32(255, 243, 180, 255), IM_COL32(246, 222, 130, 255));
    dl->AddLine(ImVec2(a.x, b.y - 0.5f), ImVec2(b.x, b.y - 0.5f), IM_COL32(190, 160, 70, 255));
    skin::icon(dl, skin::IconWarning, ImVec2(a.x + 18, (a.y + b.y) * 0.5f), 15, IM_COL32(200, 120, 20, 255));
    skin::embossed(dl, skin::fonts.regular, 12, ImVec2(a.x + 34, a.y + 9), IM_COL32(90, 64, 10, 255),
                   "Tam Disk Erişimi yok: Mail, Safari, Mesajlar gibi korunan klasörler sayılamadı.");
    ImGui::SetCursorScreenPos(ImVec2(b.x - 214, a.y + 5));
    if (skin::button("fda", "Ayarları aç", ImVec2(110, 22))) plat::openFullDiskAccessSettings();
    ImGui::SetCursorScreenPos(ImVec2(b.x - 96, a.y + 5));
    if (skin::button("fda-x", "Kapat", ImVec2(80, 22))) bannerDismissed_ = true;
}

// ---------------------------------------------------------------------------------------------
// trash confirmation

void App::drawTrashModal() {
    if (confirmTrash_) {
        ImGui::OpenPopup("##trash");
        confirmTrash_ = false;
    }
    ImVec2 vs = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowPos(ImVec2(vs.x * 0.5f, vs.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(480, 0));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 22));
    if (ImGui::BeginPopupModal("##trash", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        dl->PushClipRectFullScreen();
        skin::paperCard(dl, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), 10);
        dl->PopClipRect();
        ImVec2 p = ImGui::GetCursorScreenPos();
        skin::icon(dl, skin::IconTrash, ImVec2(p.x + 20, p.y + 20), 34, IM_COL32(90, 96, 104, 255));
        char head[128];
        std::snprintf(head, sizeof head, "%zu öğe Çöp Kutusu'na taşınsın mı?", basket_.size());
        skin::text(dl, skin::fonts.bold, 15, ImVec2(p.x + 54, p.y + 2), kInk, head);
        std::string sz = formatSize(basketTotal()) + " yer açılacak (Çöp Kutusu boşaltılınca).";
        skin::text(dl, skin::fonts.regular, 12, ImVec2(p.x + 54, p.y + 24), kMuted, sz.c_str());
        ImGui::Dummy(ImVec2(430, 50));
        int shown = 0;
        for (const auto& [path, it] : basket_) {
            if (shown++ >= 8) {
                ImGui::TextDisabled("… ve %zu öğe daha", basket_.size() - 8);
                break;
            }
            ImVec2 q = ImGui::GetCursorScreenPos();
            skin::textClipped(dl, skin::fonts.regular, 11, q, 340, kInk, path.c_str());
            std::string s = formatSize(it.size);
            float w = skin::measure(skin::fonts.regular, 11, s.c_str()).x;
            skin::text(dl, skin::fonts.regular, 11, ImVec2(q.x + 430 - w, q.y), kMuted, s.c_str());
            ImGui::Dummy(ImVec2(430, 15));
        }
        ImGui::Dummy(ImVec2(430, 10));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 430 - 250);
        if (skin::button("cancel", "Vazgeç", ImVec2(110, 26)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::SameLine(0, 10);
        if (skin::button("go", "Çöpe taşı", ImVec2(130, 26), skin::Look::Red, true, skin::IconTrash)) {
            moveBasketToTrash();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

}  // namespace app
