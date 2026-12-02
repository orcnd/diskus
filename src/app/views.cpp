#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#include "core/categories.h"
#include "skin.h"
#include "ui.h"

namespace app {

using namespace fsz;

namespace {

constexpr float kRowH = 22;
constexpr float kHeaderH = 22;
const ImU32 kInk = IM_COL32(32, 34, 38, 255);
const ImU32 kMuted = IM_COL32(118, 124, 132, 255);
const ImU32 kGrow = IM_COL32(200, 60, 48, 255);
const ImU32 kShrink = IM_COL32(40, 150, 60, 255);

void paintRow(ImDrawList* dl, ImVec2 a, ImVec2 b, int index, bool selected, bool hovered) {
    if (selected) {
        skin::gradientRect(dl, a, b, IM_COL32(98, 152, 222, 255), IM_COL32(48, 110, 198, 255));
        dl->AddLine(ImVec2(a.x, a.y + 0.5f), ImVec2(b.x, a.y + 0.5f), IM_COL32(130, 176, 236, 255));
        return;
    }
    if (hovered) dl->AddRectFilled(a, b, IM_COL32(226, 236, 250, 255));
    else if (index & 1) dl->AddRectFilled(a, b, IM_COL32(242, 246, 250, 255));
}

struct Col {
    const char* label;
    float width;      // 0 = takes the rest
    bool alignRight;
};

// Lays the columns out from right to left; returns each column's left x.
std::vector<float> columnX(const std::vector<Col>& cols, float x0, float x1) {
    std::vector<float> xs(cols.size());
    float fixed = 0;
    for (const auto& c : cols) fixed += c.width;
    float flex = std::max(120.0f, (x1 - x0) - fixed);
    float x = x0;
    for (size_t i = 0; i < cols.size(); ++i) {
        xs[i] = x;
        x += cols[i].width > 0 ? cols[i].width : flex;
    }
    return xs;
}

void tableHeader(ImDrawList* dl, ImVec2 a, ImVec2 b, const std::vector<Col>& cols, const std::vector<float>& xs) {
    skin::gradientRect(dl, a, b, IM_COL32(252, 252, 252, 255), IM_COL32(222, 224, 228, 255));
    dl->AddLine(ImVec2(a.x, b.y - 0.5f), ImVec2(b.x, b.y - 0.5f), IM_COL32(160, 164, 170, 255));
    for (size_t i = 0; i < cols.size(); ++i) {
        float x = xs[i];
        float w = (i + 1 < cols.size() ? xs[i + 1] : b.x) - x;
        if (i > 0) dl->AddLine(ImVec2(x, a.y + 4), ImVec2(x, b.y - 4), IM_COL32(190, 194, 200, 255));
        ImVec2 ts = skin::measure(skin::fonts.bold, 11, cols[i].label);
        float tx = cols[i].alignRight ? x + w - ts.x - 8 : x + 8;
        skin::embossed(dl, skin::fonts.bold, 11, ImVec2(tx, a.y + 5), IM_COL32(80, 84, 92, 255), cols[i].label);
    }
}

void rightText(ImDrawList* dl, ImFont* f, float size, float right, float y, ImU32 col, const char* s) {
    float w = skin::measure(f, size, s).x;
    skin::text(dl, f, size, ImVec2(right - w, y), col, s);
}

void nodeIcon(ImDrawList* dl, const Node* n, ImVec2 c, float s) {
    if (n->isDir()) skin::folderIcon(dl, c, s, n->is(kPackage));
    else skin::fileIcon(dl, c, s, skin::categoryColor(static_cast<int>(n->category)));
}

bool containsCaseless(const char* hay, const std::string& needleLower) {
    size_t n = needleLower.size();
    for (const char* p = hay; *p; ++p) {
        size_t k = 0;
        while (k < n && p[k] && std::tolower(static_cast<unsigned char>(p[k])) == static_cast<unsigned char>(needleLower[k])) ++k;
        if (k == n) return true;
    }
    return false;
}

bool isUnder(const Node* n, const Node* ancestor) {
    for (const Node* p = n; p; p = p->parent)
        if (p == ancestor) return true;
    return false;
}

// Scrollable child region that fills [a, b]. Returns false if nothing to draw.
bool beginPane(const char* id, ImVec2 a, ImVec2 b) {
    ImGui::SetCursorScreenPos(a);
    return ImGui::BeginChild(id, ImVec2(b.x - a.x, b.y - a.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoSavedSettings);
}

void footerBar(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    skin::gradientRect(dl, a, b, IM_COL32(236, 238, 242, 255), IM_COL32(214, 218, 224, 255));
    dl->AddLine(ImVec2(a.x, a.y + 0.5f), ImVec2(b.x, a.y + 0.5f), IM_COL32(160, 164, 170, 255));
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// shared helpers

const std::vector<Node*>& App::children(const Node* n) {
    double t = ImGui::GetTime();
    uint64_t gen = tree() ? tree()->generation() : 0;
    bool scanning = scan_ && !scan_->done();
    if (gen != cacheGen_ || (scanning && t - cacheTime_ > 0.5)) {
        childCache_.clear();
        cacheGen_ = gen;
        cacheTime_ = t;
        rowsDirty_ = true;
    }
    auto it = childCache_.find(n);
    if (it != childCache_.end()) return it->second;
    return childCache_.emplace(n, sortedChildren(n)).first->second;
}

void App::rebuildRows() {
    rows_.clear();
    if (!focus_) return;
    std::vector<std::pair<const Node*, int>> stack;
    const auto& top = children(focus_);
    for (auto it = top.rbegin(); it != top.rend(); ++it) stack.push_back({*it, 0});
    while (!stack.empty()) {
        auto [n, d] = stack.back();
        stack.pop_back();
        rows_.push_back({n, d});
        if (n->isDir() && expanded_.count(n)) {
            const auto& kids = children(n);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) stack.push_back({*it, d + 1});
        }
    }
    rowsDirty_ = false;
}

void App::focusOn(const Node* n, bool pushHistory) {
    if (!n) return;
    if (!n->isDir()) n = n->parent;
    if (!n || n == focus_) return;
    if (pushHistory && focus_) {
        back_.push_back(focus_);
        forward_.clear();
    }
    focus_ = n;
    rowsDirty_ = true;
    view_ = View::Explorer;
}

void App::select(const Node* n, bool reveal) {
    selected_ = n;
    if (!n || !reveal) return;
    if (!isUnder(n, focus_) || n == focus_) focusOn(n->parent ? n->parent : n);
    for (const Node* p = n->parent; p && p != focus_; p = p->parent) expanded_.insert(p);
    rowsDirty_ = true;
    scrollToSelection_ = true;
}

void App::openContextMenu(const Node* n) {
    contextNode_ = n;
    openCtx_ = true;
}

void App::nodeContextMenu() {
    if (openCtx_) {
        ImGui::OpenPopup("node-ctx");
        openCtx_ = false;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 6));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 3));
    if (ImGui::BeginPopup("node-ctx")) {
        const Node* n = contextNode_;
        if (n && tree()) {
            std::string path = pathOf(n);
            ImGui::PushFont(skin::fonts.bold, 0);
            ImGui::TextUnformatted(n->name);
            ImGui::PopFont();
            ImGui::TextDisabled("%s", formatSize(n->size.load()).c_str());
            ImGui::Separator();
            if (ImGui::Selectable("Finder'da göster")) plat::revealInFinder(path);
            if (ImGui::Selectable("Aç")) plat::openPath(path);
            if (n->isDir() && ImGui::Selectable("Bu klasöre odaklan")) focusOn(n);
            if (ImGui::Selectable("Yolu kopyala")) plat::copyToClipboard(path);
            ImGui::Separator();
            bool prot = isProtectedPath(path);
            if (prot) ImGui::TextDisabled("Korunan konum: silinemez");
            else if (inBasket(path)) {
                if (ImGui::Selectable("Sepetten çıkar")) basket_.erase(path);
            } else if (ImGui::Selectable("Temizlik sepetine ekle   ⌘⌫")) {
                addNodeToBasket(n, "Gezgin");
                toast(std::string("Sepete eklendi: ") + n->name);
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

bool App::needsTree(ImVec2 a, ImVec2 b, const char* what) {
    if (scan_ && scan_->done() && scan_->error().empty()) return false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::linenPanel(dl, a, b);
    ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    ImVec2 p0(c.x - 230, c.y - 80), p1(c.x + 230, c.y + 80);
    skin::paperCard(dl, p0, p1, 10);
    bool scanning = scan_ && !scan_->done();
    const char* head = scanning ? "Tarama sürüyor…" : "Önce bir tarama yap";
    ImVec2 ts = skin::measure(skin::fonts.bold, 15, head);
    skin::text(dl, skin::fonts.bold, 15, ImVec2(c.x - ts.x * 0.5f, p0.y + 22), kInk, head);
    ts = skin::measure(skin::fonts.regular, 12, what);
    skin::textClipped(dl, skin::fonts.regular, 12, ImVec2(std::max(p0.x + 16, c.x - ts.x * 0.5f), p0.y + 50), 428, kMuted, what);
    if (scanning) {
        skin::progressBar(dl, ImVec2(p0.x + 40, p0.y + 96), ImVec2(p1.x - 40, p0.y + 110), 1, true, static_cast<float>(ImGui::GetTime()));
    } else {
        ImGui::SetCursorScreenPos(ImVec2(c.x - 160, p0.y + 92));
        if (skin::button("nt-home", "Ev klasörünü tara", ImVec2(150, 26), skin::Look::Aqua, true, skin::IconHome)) scanPath(homeDir());
        ImGui::SetCursorScreenPos(ImVec2(c.x + 10, p0.y + 92));
        if (skin::button("nt-disk", "Tüm diski tara", ImVec2(150, 26), skin::Look::Metal, true, skin::IconDisk)) scanPath("/");
    }
    return true;
}

void App::viewHeader(ImVec2& a, ImVec2 b, const char* title, const char* subtitle) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 hb(b.x, a.y + 56);
    skin::gradientRect(dl, a, hb, IM_COL32(250, 251, 252, 255), IM_COL32(232, 236, 240, 255));
    dl->AddLine(ImVec2(a.x, hb.y - 0.5f), ImVec2(b.x, hb.y - 0.5f), IM_COL32(176, 182, 190, 255));
    skin::embossed(dl, skin::fonts.bold, 18, ImVec2(a.x + 18, a.y + 9), kInk, title);
    skin::textClipped(dl, skin::fonts.regular, 12, ImVec2(a.x + 18, a.y + 34), b.x - a.x - 36, kMuted, subtitle);
    a.y = hb.y;
}

// ---------------------------------------------------------------------------------------------
// explorer

void App::viewExplorer(ImVec2 a, ImVec2 b) {
    if (!scan_) return;
    if (!scan_->error().empty()) {
        needsTree(a, b, scan_->error().c_str());
        return;
    }
    drawPathBar(a, ImVec2(b.x, a.y + 30));
    a.y += 30;
    if (search_[0]) {
        drawSearchResults(a, b);
        return;
    }
    float splitX = std::round(a.x + (b.x - a.x) * split_);
    drawTable(a, ImVec2(splitX, b.y));
    // splitter
    ImGui::SetCursorScreenPos(ImVec2(splitX - 3, a.y));
    ImGui::InvisibleButton("##split", ImVec2(6, b.y - a.y));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (ImGui::IsItemActive()) split_ = std::clamp((ImGui::GetIO().MousePos.x - a.x) / (b.x - a.x), 0.30f, 0.75f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(splitX, a.y), ImVec2(splitX, b.y), IM_COL32(150, 156, 164, 255));
    drawTreemap(ImVec2(splitX + 1, a.y), b);
}

void App::drawPathBar(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::gradientRect(dl, a, b, IM_COL32(246, 247, 249, 255), IM_COL32(222, 226, 232, 255));
    dl->AddLine(ImVec2(a.x, b.y - 0.5f), ImVec2(b.x, b.y - 0.5f), IM_COL32(168, 174, 182, 255));
    if (!focus_) return;
    std::vector<const Node*> chain;
    for (const Node* p = focus_; p; p = p->parent) chain.push_back(p);
    std::reverse(chain.begin(), chain.end());

    // right side: size of the focused folder
    const Node* root = tree()->root();
    std::string info = formatSize(focus_->size.load());
    if (focus_ != root && root->size.load() > 0) {
        char pct[32];
        std::snprintf(pct, sizeof pct, "  ·  taramanın %%%.1f'i", 100.0 * double(focus_->size.load()) / double(root->size.load()));
        info += pct;
    }
    float infoW = skin::measure(skin::fonts.regular, 11, info.c_str()).x;
    skin::embossed(dl, skin::fonts.regular, 11, ImVec2(b.x - infoW - 14, a.y + 9), kMuted, info.c_str());

    float maxX = b.x - infoW - 30;
    std::vector<float> widths;
    for (const Node* n : chain) widths.push_back(skin::measure(n == chain.back() ? skin::fonts.bold : skin::fonts.regular, 12, n->name).x + 34);
    size_t first = 0;
    float total = 14;
    for (float w : widths) total += w;
    while (first + 1 < chain.size() && total > maxX - a.x) total -= widths[first++];

    float x = a.x + 10;
    if (first > 0) {
        skin::text(dl, skin::fonts.regular, 12, ImVec2(x, a.y + 8), kMuted, "…");
        x += 18;
    }
    for (size_t i = first; i < chain.size(); ++i) {
        const Node* n = chain[i];
        bool last = i + 1 == chain.size();
        ImFont* f = last ? skin::fonts.bold : skin::fonts.regular;
        float w = widths[i];
        ImGui::SetCursorScreenPos(ImVec2(x, a.y + 3));
        ImGui::PushID(n);
        bool clicked = ImGui::InvisibleButton("crumb", ImVec2(w - 14, b.y - a.y - 6));
        bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        if (hov && !last) dl->AddRectFilled(ImVec2(x - 2, a.y + 4), ImVec2(x + w - 14, b.y - 4), IM_COL32(255, 255, 255, 160), 4);
        if (i == 0) skin::driveIcon(dl, ImVec2(x + 8, a.y + 15), 15);
        else skin::folderIcon(dl, ImVec2(x + 8, a.y + 15), 15, n->is(kPackage));
        skin::embossed(dl, f, 12, ImVec2(x + 20, a.y + 8), kInk, n->name);
        if (clicked && !last) focusOn(n);
        x += w;
        if (!last) skin::icon(dl, skin::IconForward, ImVec2(x - 8, a.y + 15), 9, IM_COL32(140, 146, 154, 255));
    }
}

void App::drawTable(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool showChange = hasPrevSnapshot_;
    std::vector<Col> cols = {{"Ad", 0, false}, {"Boyut", 78, true}, {"Oran", 96, false}, {"Dosya", 70, true}};
    if (showChange) cols.push_back({"Değişim", 82, true});
    cols.push_back({"Değiştirilme", 88, true});
    float sbW = ImGui::GetStyle().ScrollbarSize;
    std::vector<float> xs = columnX(cols, a.x, b.x - sbW);
    tableHeader(dl, a, ImVec2(b.x, a.y + kHeaderH), cols, xs);

    children(focus_);  // refreshes caches and may mark rows dirty
    if (rowsDirty_) rebuildRows();

    std::unordered_map<std::string, uint64_t>* prev = hasPrevSnapshot_ ? &prevSnapshot_.sizes : nullptr;
    int64_t tnow = now();

    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + kHeaderH));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##table", ImVec2(b.x - a.x, b.y - a.y - kHeaderH), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoSavedSettings)) {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();
        float viewH = ImGui::GetWindowHeight();
        if (scrollToSelection_) {
            for (size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].node == selected_) {
                    float y = i * kRowH;
                    if (y < ImGui::GetScrollY() || y > ImGui::GetScrollY() + viewH - kRowH) ImGui::SetScrollY(y - viewH * 0.4f);
                    break;
                }
            scrollToSelection_ = false;
        }
        // empty table still paints its zebra stripes
        int minRows = static_cast<int>(viewH / kRowH) + 1;
        for (int i = static_cast<int>(rows_.size()); i < minRows; ++i)
            paintRow(cdl, ImVec2(origin.x, origin.y + i * kRowH), ImVec2(origin.x + b.x - a.x, origin.y + (i + 1) * kRowH), i, false, false);

        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(rows_.size()), kRowH);
        const Node* clickedNode = nullptr;
        bool toggled = false;
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const Row& r = rows_[static_cast<size_t>(i)];
                const Node* n = r.node;
                ImVec2 ra(origin.x, origin.y + i * kRowH), rb(origin.x + b.x - a.x, ra.y + kRowH);
                ImGui::SetCursorScreenPos(ra);
                ImGui::PushID(n);
                bool pressed = ImGui::InvisibleButton("row", ImVec2(rb.x - ra.x, kRowH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
                bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                bool sel = n == selected_;
                bool hl = hov || n == hovered_;
                paintRow(cdl, ra, rb, i, sel, hl);
                ImU32 ink = sel ? IM_COL32_WHITE : (n->is(kHardlinkDup | kOtherDevice) ? kMuted : kInk);
                ImU32 muted = sel ? IM_COL32(220, 232, 250, 255) : kMuted;
                float ty = ra.y + 4;

                float indent = 8 + r.depth * 16;
                float triX = ra.x + indent + 5;
                bool expandable = n->isDir() && n->children();
                if (expandable) {
                    bool open = expanded_.count(n) > 0;
                    ImU32 tc = sel ? IM_COL32_WHITE : IM_COL32(110, 116, 124, 255);
                    ImVec2 c(triX, ra.y + kRowH * 0.5f);
                    if (open) cdl->AddTriangleFilled(ImVec2(c.x - 4, c.y - 2), ImVec2(c.x + 4, c.y - 2), ImVec2(c.x, c.y + 3), tc);
                    else cdl->AddTriangleFilled(ImVec2(c.x - 2, c.y - 4), ImVec2(c.x - 2, c.y + 4), ImVec2(c.x + 3, c.y), tc);
                }
                nodeIcon(cdl, n, ImVec2(ra.x + indent + 22, ra.y + kRowH * 0.5f), 16);
                std::string label = n->name;
                if (n->is(kOtherDevice)) label += "  (başka disk)";
                else if (n->is(kHardlinkDup)) label += "  (hardlink, sayılmadı)";
                else if (n->is(kError)) label += "  (okunamadı)";
                else if (n->is(kDataless)) label += "  (iCloud'da)";
                float nameX = ra.x + indent + 34;
                skin::textClipped(cdl, skin::fonts.regular, 13, ImVec2(nameX, ty), xs[1] - (a.x - origin.x) - nameX - 6, ink, label.c_str());
                if (n->is(kError) && !sel) skin::icon(cdl, skin::IconWarning, ImVec2(xs[1] - (a.x - origin.x) - 12, ra.y + 11), 11, IM_COL32(220, 150, 30, 255));

                uint64_t sz = n->size.load(std::memory_order_relaxed);
                float off = origin.x - a.x;
                rightText(cdl, skin::fonts.regular, 12, xs[2] + off - 8, ty + 1, ink, formatSize(sz).c_str());
                uint64_t parentSize = n->parent ? n->parent->size.load(std::memory_order_relaxed) : sz;
                float frac = parentSize ? static_cast<float>(double(sz) / double(parentSize)) : 0;
                ImU32 barCol = n->isDir() ? IM_COL32(70, 130, 210, 255) : skin::categoryColor(static_cast<int>(n->category));
                skin::sizeBar(cdl, ImVec2(xs[2] + off + 8, ra.y + 7), ImVec2(xs[3] + off - 26, ra.y + 15), frac, barCol);
                char pct[16];
                std::snprintf(pct, sizeof pct, "%.0f%%", frac * 100);
                rightText(cdl, skin::fonts.regular, 10, xs[3] + off - 2, ty + 1, muted, pct);
                rightText(cdl, skin::fonts.regular, 12, xs[4] + off - 8, ty + 1, muted, n->isDir() ? formatCount(n->files.load()).c_str() : "");
                size_t ci = 4;
                if (showChange) {
                    ++ci;
                    if (n->isDir() && sz >= 10ull * 1000 * 1000 && prev) {
                        auto it = prev->find(pathOf(n));
                        int64_t d = static_cast<int64_t>(sz) - (it == prev->end() ? 0 : static_cast<int64_t>(it->second));
                        if (it == prev->end()) rightText(cdl, skin::fonts.bold, 11, xs[ci] + off - 8, ty + 1, sel ? IM_COL32_WHITE : kGrow, "yeni");
                        else if (std::llabs(d) >= 1'000'000)
                            rightText(cdl, skin::fonts.regular, 12, xs[ci] + off - 8, ty + 1, sel ? IM_COL32_WHITE : (d > 0 ? kGrow : kShrink), formatSignedSize(d).c_str());
                    }
                }
                rightText(cdl, skin::fonts.regular, 12, rb.x - sbW - 8, ty + 1, muted, formatAge(n->mtime, tnow).c_str());
                if (inBasket(pathOf(n)) && !sel) skin::icon(cdl, skin::IconBasket, ImVec2(xs[1] + off - 26, ra.y + 11), 11, IM_COL32(60, 120, 200, 255));

                if (pressed) {
                    bool onTriangle = expandable && ImGui::GetIO().MousePos.x < triX + 8 && ImGui::GetIO().MousePos.x > triX - 10;
                    if (onTriangle) {
                        if (!expanded_.erase(n)) expanded_.insert(n);
                        toggled = true;
                    } else {
                        clickedNode = n;
                    }
                }
                if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) openContextMenu(n);
                if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !toggled) {
                    if (n->isDir()) focusOn(n);
                    else plat::revealInFinder(pathOf(n));
                }
            }
        }
        if (toggled) rowsDirty_ = true;
        if (clickedNode) selected_ = clickedNode;

        // keyboard
        if (ImGui::IsWindowFocused() && !ImGui::GetIO().WantTextInput && !rows_.empty()) {
            int idx = -1;
            for (size_t i = 0; i < rows_.size(); ++i)
                if (rows_[i].node == selected_) { idx = static_cast<int>(i); break; }
            auto move = [&](int ni) {
                ni = std::clamp(ni, 0, static_cast<int>(rows_.size()) - 1);
                selected_ = rows_[static_cast<size_t>(ni)].node;
                scrollToSelection_ = true;
            };
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) move(idx + 1);
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) move(idx < 0 ? 0 : idx - 1);
            if (idx >= 0) {
                const Node* s = rows_[static_cast<size_t>(idx)].node;
                if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && s->isDir()) { expanded_.insert(s); rowsDirty_ = true; }
                if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
                    if (expanded_.erase(s)) rowsDirty_ = true;
                    else if (s->parent && s->parent != focus_) { selected_ = s->parent; scrollToSelection_ = true; }
                }
                if (ImGui::IsKeyPressed(ImGuiKey_Enter) && s->isDir()) focusOn(s);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Backspace) && !ImGui::GetIO().KeyCtrl && focus_ && focus_->parent) focusOn(focus_->parent);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void App::drawSearchResults(ImVec2 a, ImVec2 b) {
    std::string q;
    for (const char* p = search_; *p; ++p) q += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    uint64_t gen = tree()->generation();
    bool scanning = !scan_->done();
    static double lastAt = -1;
    if (q != searchFor_ || gen != searchGen_ || (scanning && ImGui::GetTime() - lastAt > 1.0)) {
        searchFor_ = q;
        searchGen_ = gen;
        lastAt = ImGui::GetTime();
        searchResults_.clear();
        std::vector<const Node*> stack{tree()->root()};
        while (!stack.empty()) {
            const Node* n = stack.back();
            stack.pop_back();
            for (const Node* c = n->children(); c; c = c->next) {
                if (containsCaseless(c->name, q)) searchResults_.push_back(c);
                if (c->isDir()) stack.push_back(c);
            }
        }
        std::sort(searchResults_.begin(), searchResults_.end(), [](const Node* x, const Node* y) { return x->size.load() > y->size.load(); });
        if (searchResults_.size() > 2000) searchResults_.resize(2000);
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::vector<Col> cols = {{"Ad", 280, false}, {"Konum", 0, false}, {"Boyut", 90, true}, {"Değiştirilme", 96, true}};
    float sbW = ImGui::GetStyle().ScrollbarSize;
    auto xs = columnX(cols, a.x, b.x - sbW);
    tableHeader(dl, a, ImVec2(b.x, a.y + kHeaderH), cols, xs);
    int64_t tnow = now();
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + kHeaderH));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##search-results", ImVec2(b.x - a.x, b.y - a.y - kHeaderH))) {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 o = ImGui::GetCursorScreenPos();
        float off = o.x - a.x;
        if (searchResults_.empty()) skin::text(cdl, skin::fonts.regular, 13, ImVec2(o.x + 16, o.y + 14), kMuted, "Eşleşen dosya yok");
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(searchResults_.size()), kRowH);
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const Node* n = searchResults_[static_cast<size_t>(i)];
                ImVec2 ra(o.x, o.y + i * kRowH), rb(o.x + b.x - a.x, ra.y + kRowH);
                ImGui::SetCursorScreenPos(ra);
                ImGui::PushID(n);
                bool pressed = ImGui::InvisibleButton("r", ImVec2(rb.x - ra.x, kRowH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
                bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                bool sel = n == selected_;
                paintRow(cdl, ra, rb, i, sel, hov);
                ImU32 ink = sel ? IM_COL32_WHITE : kInk, muted = sel ? IM_COL32(220, 232, 250, 255) : kMuted;
                nodeIcon(cdl, n, ImVec2(ra.x + 16, ra.y + 11), 16);
                skin::textClipped(cdl, skin::fonts.regular, 13, ImVec2(ra.x + 30, ra.y + 4), xs[1] + off - ra.x - 36, ink, n->name);
                std::string folder = pathOf(n->parent);
                skin::textClipped(cdl, skin::fonts.regular, 12, ImVec2(xs[1] + off + 8, ra.y + 5), xs[2] - xs[1] - 14, muted, folder.c_str());
                rightText(cdl, skin::fonts.regular, 12, xs[3] + off - 8, ra.y + 5, ink, formatSize(n->size.load()).c_str());
                rightText(cdl, skin::fonts.regular, 12, rb.x - sbW - 8, ra.y + 5, muted, formatAge(n->mtime, tnow).c_str());
                if (pressed) selected_ = n;
                if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) openContextMenu(n);
                if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    search_[0] = 0;
                    select(n, true);
                }
            }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void App::drawTreemap(ImVec2 a, ImVec2 b) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::linenPanel(dl, a, b);
    ImVec2 ta(a.x + 10, a.y + 10), tb(b.x - 10, b.y - 10);
    if (tb.x - ta.x < 40 || tb.y - ta.y < 40 || !focus_) return;
    skin::insetWell(dl, ImVec2(ta.x - 3, ta.y - 3), ImVec2(tb.x + 3, tb.y + 3), 5, IM_COL32(30, 32, 36, 255), true);

    double t = ImGui::GetTime();
    ImVec2 size(tb.x - ta.x, tb.y - ta.y);
    bool scanning = !scan_->done();
    uint64_t gen = tree()->generation();
    if (tmFocus_ != focus_ || size.x != tmSize_.x || size.y != tmSize_.y || gen != tmGen_ || (scanning && t - tmTime_ > 0.5)) {
        tmRects_ = layoutTreemap(focus_, 0, 0, size.x, size.y);
        tmFocus_ = focus_;
        tmSize_ = size;
        tmGen_ = gen;
        tmTime_ = t;
    }

    ImGui::SetCursorScreenPos(ta);
    ImGui::InvisibleButton("##treemap", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    bool hov = ImGui::IsItemHovered();
    ImVec2 m = ImGui::GetIO().MousePos;

    dl->PushClipRect(ta, tb, true);
    const TreemapRect* hit = nullptr;
    const TreemapRect* selRect = nullptr;
    for (size_t i = 0; i < tmRects_.size(); ++i) {
        const auto& r = tmRects_[i];
        ImVec2 p0(ta.x + r.x, ta.y + r.y), p1(ta.x + r.x + r.w, ta.y + r.y + r.h);
        if (hov && m.x >= p0.x && m.x < p1.x && m.y >= p0.y && m.y < p1.y) hit = &r;
        if (r.node == selected_) selRect = &r;
        if (r.depth == 0) continue;
        bool descended = i + 1 < tmRects_.size() && tmRects_[i + 1].depth > r.depth;
        if (r.node->isDir() && descended) {
            int shade = std::max(30, 70 - r.depth * 6);
            dl->AddRectFilled(p0, p1, IM_COL32(shade, shade + 4, shade + 10, 255));
            dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 120));
            if (r.header) {
                skin::gradientRect(dl, ImVec2(p0.x + 1, p0.y + 1), ImVec2(p1.x - 1, p0.y + 15), IM_COL32(120, 128, 140, 255), IM_COL32(84, 90, 100, 255));
                std::string sz = formatSize(r.node->size.load());
                float sw = skin::measure(skin::fonts.regular, 10, sz.c_str()).x;
                bool roomForSize = p1.x - p0.x > sw + 70;
                skin::textClipped(dl, skin::fonts.bold, 10, ImVec2(p0.x + 4, p0.y + 2), (p1.x - p0.x) - 8 - (roomForSize ? sw + 8 : 0), IM_COL32(240, 244, 250, 255), r.node->name);
                if (roomForSize) skin::text(dl, skin::fonts.regular, 10, ImVec2(p1.x - sw - 5, p0.y + 2), IM_COL32(210, 216, 226, 255), sz.c_str());
            }
        } else {
            ImU32 base = r.node->isDir() ? skin::kFolderColor : skin::categoryColor(static_cast<int>(r.node->category));
            if (r.node->is(kHardlinkDup)) base = skin::withAlpha(base, 90);
            skin::cushion(dl, ImVec2(p0.x + 0.5f, p0.y + 0.5f), ImVec2(p1.x - 0.5f, p1.y - 0.5f), base);
            if (r.w > 70 && r.h > 30) {
                skin::textClipped(dl, skin::fonts.bold, 10, ImVec2(p0.x + 5, p0.y + 4), r.w - 10, IM_COL32(20, 20, 24, 200), r.node->name);
                skin::text(dl, skin::fonts.regular, 10, ImVec2(p0.x + 5, p0.y + 16), IM_COL32(20, 20, 24, 170), formatSize(r.node->size.load()).c_str());
            }
        }
    }
    if (selRect && selRect->depth > 0) {
        ImVec2 p0(ta.x + selRect->x, ta.y + selRect->y), p1(p0.x + selRect->w, p0.y + selRect->h);
        dl->AddRect(p0, p1, IM_COL32(0, 0, 0, 160), 0.0f, 4.0f);
        dl->AddRect(p0, p1, IM_COL32(255, 214, 60, 255), 0.0f, 2.5f);
    }
    hovered_ = nullptr;
    if (hit && hit->depth > 0) {
        hovered_ = hit->node;
        ImVec2 p0(ta.x + hit->x, ta.y + hit->y), p1(p0.x + hit->w, p0.y + hit->h);
        dl->AddRect(p0, p1, IM_COL32(255, 255, 255, 230), 0.0f, 2.0f);
    }
    dl->PopClipRect();

    if (hit && hit->depth > 0) {
        const Node* n = hit->node;
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) select(n, true);
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) openContextMenu(n);
        if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            if (n->isDir()) focusOn(n);
            else plat::revealInFinder(pathOf(n));
        }
        // classic pale-yellow tooltip
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        std::string l1 = n->name;
        std::string l2 = formatSize(n->size.load()) + (n->isDir() ? "  ·  " + formatCount(n->files.load()) + " dosya" : std::string("  ·  ") + categoryLabel(n->category));
        std::string l3 = pathOf(n->parent);
        float w = std::max({skin::measure(skin::fonts.bold, 12, l1.c_str()).x, skin::measure(skin::fonts.regular, 11, l2.c_str()).x,
                            std::min(380.0f, skin::measure(skin::fonts.regular, 10, l3.c_str()).x)}) + 16;
        w = std::min(w, 400.0f);
        ImVec2 tp(m.x + 16, m.y + 18);
        ImVec2 vs = ImGui::GetMainViewport()->Size;
        if (tp.x + w > vs.x - 8) tp.x = m.x - w - 8;
        if (tp.y + 60 > vs.y - 8) tp.y = m.y - 66;
        ImVec2 q1(tp.x + w, tp.y + 56);
        skin::shadow(fg, tp, q1, 3, 4, 0.3f, ImVec2(0, 2));
        fg->AddRectFilled(tp, q1, IM_COL32(255, 255, 206, 250), 3);
        fg->AddRect(tp, q1, IM_COL32(150, 150, 110, 255), 3);
        skin::textClipped(fg, skin::fonts.bold, 12, ImVec2(tp.x + 8, tp.y + 5), w - 16, kInk, l1.c_str());
        skin::text(fg, skin::fonts.regular, 11, ImVec2(tp.x + 8, tp.y + 22), IM_COL32(70, 70, 60, 255), l2.c_str());
        skin::textClipped(fg, skin::fonts.regular, 10, ImVec2(tp.x + 8, tp.y + 38), w - 16, IM_COL32(110, 110, 90, 255), l3.c_str());
    }
}

// ---------------------------------------------------------------------------------------------
// big & old files

void App::viewBigFiles(ImVec2 a, ImVec2 b) {
    if (needsTree(a, b, "Büyük ve uzun süredir açılmamış dosyaları listelemek için bir konumu tara.")) return;
    viewHeader(a, b, "Büyük & eski dosyalar", "En çok yer kaplayan dosyalar. Uzun süredir değişmeyenleri süzerek unutulmuş arşivleri bul.");
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // filter strip
    ImVec2 fa = a, fb(b.x, a.y + 40);
    skin::gradientRect(dl, fa, fb, IM_COL32(240, 242, 245, 255), IM_COL32(226, 230, 235, 255));
    dl->AddLine(ImVec2(fa.x, fb.y - 0.5f), ImVec2(fb.x, fb.y - 0.5f), IM_COL32(176, 182, 190, 255));
    float x = a.x + 16;
    skin::embossed(dl, skin::fonts.bold, 11, ImVec2(x, a.y + 13), kMuted, "En az");
    ImGui::SetCursorScreenPos(ImVec2(x + 40, a.y + 8));
    static const char* sizes[] = {"10 MB", "100 MB", "1 GB"};
    if (skin::segmented("big-min", sizes, 3, &bigMin_)) bigDirty_ = true;
    x = ImGui::GetItemRectMax().x + 22;
    skin::embossed(dl, skin::fonts.bold, 11, ImVec2(x, a.y + 13), kMuted, "Dokunulmamış");
    ImGui::SetCursorScreenPos(ImVec2(x + 86, a.y + 8));
    static const char* ages[] = {"Hepsi", "3 ay", "1 yıl", "2 yıl"};
    if (skin::segmented("big-age", ages, 4, &bigAge_)) bigDirty_ = true;
    x = ImGui::GetItemRectMax().x + 22;
    ImGui::SetCursorScreenPos(ImVec2(x, a.y + 8));
    ImGui::SetNextItemWidth(170);
    const char* catName = bigCat_ < 0 ? "Tüm türler" : categoryLabel(static_cast<Category>(bigCat_));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    if (ImGui::BeginCombo("##cat", catName)) {
        if (ImGui::Selectable("Tüm türler", bigCat_ < 0)) { bigCat_ = -1; bigDirty_ = true; }
        for (int i = 0; i < static_cast<int>(Category::Count); ++i)
            if (ImGui::Selectable(categoryLabel(static_cast<Category>(i)), bigCat_ == i)) { bigCat_ = i; bigDirty_ = true; }
        ImGui::EndCombo();
    }
    ImGui::PopStyleVar();
    a.y = fb.y;

    if (bigDirty_ || bigGen_ != tree()->generation()) {
        static const uint64_t mins[] = {10'000'000ull, 100'000'000ull, 1'000'000'000ull};
        static const int days[] = {0, 90, 365, 730};
        FileFilter f;
        f.minSize = mins[bigMin_];
        f.minAgeDays = days[bigAge_];
        f.category = bigCat_;
        f.limit = 1000;
        bigList_ = largestFiles(tree()->root(), f, now());
        bigDirty_ = false;
        bigGen_ = tree()->generation();
        for (auto it = bigPicked_.begin(); it != bigPicked_.end();)
            it = std::find(bigList_.begin(), bigList_.end(), *it) == bigList_.end() ? bigPicked_.erase(it) : std::next(it);
    }

    std::vector<Col> cols = {{"", 30, false}, {"Ad", 260, false}, {"Konum", 0, false}, {"Tür", 120, false}, {"Boyut", 86, true}, {"Değiştirilme", 96, true}};
    float sbW = ImGui::GetStyle().ScrollbarSize;
    auto xs = columnX(cols, a.x, b.x - sbW);
    tableHeader(dl, a, ImVec2(b.x, a.y + kHeaderH), cols, xs);
    float footH = 44;
    int64_t tnow = now();
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + kHeaderH));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##big", ImVec2(b.x - a.x, b.y - a.y - kHeaderH - footH))) {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 o = ImGui::GetCursorScreenPos();
        float off = o.x - a.x;
        if (bigList_.empty()) skin::text(cdl, skin::fonts.regular, 13, ImVec2(o.x + 16, o.y + 14), kMuted, "Bu süzgece uyan dosya yok.");
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(bigList_.size()), kRowH);
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const Node* n = bigList_[static_cast<size_t>(i)];
                ImVec2 ra(o.x, o.y + i * kRowH), rb(o.x + b.x - a.x, ra.y + kRowH);
                bool picked = bigPicked_.count(n) > 0;
                ImGui::SetCursorScreenPos(ImVec2(ra.x + 30, ra.y));
                ImGui::PushID(n);
                bool pressed = ImGui::InvisibleButton("r", ImVec2(rb.x - ra.x - 30, kRowH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
                bool hov = ImGui::IsItemHovered();
                paintRow(cdl, ra, rb, i, n == selected_, hov);
                ImGui::SetCursorScreenPos(ImVec2(ra.x + 10, ra.y));
                if (skin::checkbox("c", &picked)) {
                    if (picked) bigPicked_.insert(n);
                    else bigPicked_.erase(n);
                }
                ImGui::PopID();
                bool sel = n == selected_;
                ImU32 ink = sel ? IM_COL32_WHITE : kInk, muted = sel ? IM_COL32(220, 232, 250, 255) : kMuted;
                skin::fileIcon(cdl, ImVec2(xs[1] + off + 10, ra.y + 11), 16, skin::categoryColor(static_cast<int>(n->category)));
                skin::textClipped(cdl, skin::fonts.regular, 13, ImVec2(xs[1] + off + 24, ra.y + 4), xs[2] - xs[1] - 30, ink, n->name);
                std::string folder = pathOf(n->parent);
                skin::textClipped(cdl, skin::fonts.regular, 12, ImVec2(xs[2] + off + 8, ra.y + 5), xs[3] - xs[2] - 14, muted, folder.c_str());
                skin::text(cdl, skin::fonts.regular, 12, ImVec2(xs[3] + off + 8, ra.y + 5), muted, categoryLabel(n->category));
                rightText(cdl, skin::fonts.bold, 12, xs[5] + off - 8, ra.y + 5, ink, formatSize(n->size.load()).c_str());
                rightText(cdl, skin::fonts.regular, 12, rb.x - sbW - 8, ra.y + 5, muted, formatAge(n->mtime, tnow).c_str());
                if (pressed) selected_ = n;
                if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) openContextMenu(n);
                if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) plat::revealInFinder(pathOf(n));
            }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImVec2 qa(a.x, b.y - footH);
    footerBar(dl, qa, b);
    uint64_t pickedBytes = 0;
    for (const Node* n : bigPicked_) pickedBytes += n->size.load();
    uint64_t listBytes = 0;
    for (const Node* n : bigList_) listBytes += n->size.load();
    std::string sum = formatCount(bigList_.size()) + " dosya, toplam " + formatSize(listBytes);
    skin::embossed(dl, skin::fonts.regular, 12, ImVec2(qa.x + 16, qa.y + 15), kMuted, sum.c_str());
    ImGui::SetCursorScreenPos(ImVec2(b.x - 400, qa.y + 9));
    if (skin::button("big-all", bigPicked_.size() == bigList_.size() && !bigList_.empty() ? "Seçimi kaldır" : "Tümünü seç", ImVec2(120, 26))) {
        if (bigPicked_.size() == bigList_.size()) bigPicked_.clear();
        else bigPicked_.insert(bigList_.begin(), bigList_.end());
    }
    std::string label = "Sepete ekle (" + formatSize(pickedBytes) + ")";
    ImGui::SetCursorScreenPos(ImVec2(b.x - 270, qa.y + 9));
    if (skin::button("big-add", label.c_str(), ImVec2(254, 26), skin::Look::Aqua, !bigPicked_.empty(), skin::IconBasket)) {
        for (const Node* n : bigPicked_) addNodeToBasket(n, "Büyük dosyalar");
        toast(std::to_string(bigPicked_.size()) + " dosya sepete eklendi");
        bigPicked_.clear();
    }
}

// ---------------------------------------------------------------------------------------------
// what grew

void App::viewChanges(ImVec2 a, ImVec2 b) {
    if (needsTree(a, b, "Diskus her taramada klasör boyutlarını saklar ve bir sonraki taramada farkı gösterir.")) return;
    std::string sub;
    if (hasPrevSnapshot_) {
        std::string age = formatAge(static_cast<uint32_t>(prevSnapshot_.takenAt), now());
        sub = "Önceki tarama: " + formatDate(static_cast<uint32_t>(prevSnapshot_.takenAt)) + " (" +
              (age == "bugün" ? age : age + " önce") + "). Değişimi en iyi açıklayan klasörler.";
    } else {
        sub = "Bu konumun ilk taraması. Bir sonraki taramada neyin büyüdüğünü burada göreceksin.";
    }
    viewHeader(a, b, "Neler büyüdü?", sub.c_str());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (!hasPrevSnapshot_ || changes_.empty()) {
        skin::linenPanel(dl, a, b);
        ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        skin::paperCard(dl, ImVec2(c.x - 220, c.y - 50), ImVec2(c.x + 220, c.y + 50), 10);
        const char* msg = hasPrevSnapshot_ ? "Önceki taramadan bu yana 50 MB'tan büyük değişim yok." : "Karşılaştırılacak eski tarama yok.";
        ImVec2 ts = skin::measure(skin::fonts.bold, 13, msg);
        skin::text(dl, skin::fonts.bold, 13, ImVec2(c.x - ts.x * 0.5f, c.y - 8), kInk, msg);
        return;
    }
    int64_t grew = 0, shrank = 0;
    for (const auto& ch : changes_) (ch.delta > 0 ? grew : shrank) += ch.delta;

    std::vector<Col> cols = {{"Değişim", 110, true}, {"", 70, false}, {"Klasör", 0, false}, {"Şimdi", 96, true}};
    float sbW = ImGui::GetStyle().ScrollbarSize;
    auto xs = columnX(cols, a.x, b.x - sbW);
    tableHeader(dl, a, ImVec2(b.x, a.y + kHeaderH), cols, xs);
    float footH = 40;
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + kHeaderH));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##changes", ImVec2(b.x - a.x, b.y - a.y - kHeaderH - footH))) {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 o = ImGui::GetCursorScreenPos();
        float off = o.x - a.x;
        for (size_t i = 0; i < changes_.size(); ++i) {
            const auto& ch = changes_[i];
            ImVec2 ra(o.x, o.y + i * kRowH), rb(o.x + b.x - a.x, ra.y + kRowH);
            ImGui::SetCursorScreenPos(ra);
            ImGui::PushID(static_cast<int>(i));
            bool pressed = ImGui::InvisibleButton("r", ImVec2(rb.x - ra.x, kRowH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            bool sel = ch.node == selected_;
            paintRow(cdl, ra, rb, static_cast<int>(i), sel, hov);
            ImU32 dc = sel ? IM_COL32_WHITE : (ch.delta > 0 ? kGrow : kShrink);
            rightText(cdl, skin::fonts.bold, 12, xs[1] + off - 8, ra.y + 5, dc, formatSignedSize(ch.delta).c_str());
            if (ch.isNew) skin::pill(cdl, ImVec2(xs[1] + off + 10, ra.y + 2), "yeni", IM_COL32(230, 120, 40, 255));
            skin::folderIcon(cdl, ImVec2(xs[2] + off + 12, ra.y + 11), 15, ch.node->is(kPackage));
            skin::textClipped(cdl, skin::fonts.regular, 12, ImVec2(xs[2] + off + 26, ra.y + 5), xs[3] - xs[2] - 32, sel ? IM_COL32_WHITE : kInk, ch.path.c_str());
            rightText(cdl, skin::fonts.regular, 12, rb.x - sbW - 8, ra.y + 5, sel ? IM_COL32_WHITE : kMuted, formatSize(ch.node->size.load()).c_str());
            if (pressed) selected_ = ch.node;
            if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) openContextMenu(ch.node);
            if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                focusOn(ch.node);
                view_ = View::Explorer;
            }
        }
        ImGui::SetCursorScreenPos(o);
        ImGui::Dummy(ImVec2(1, changes_.size() * kRowH));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImVec2 qa(a.x, b.y - footH);
    footerBar(dl, qa, b);
    std::string s = "Büyüyen: " + formatSignedSize(grew) + "    Küçülen: " + formatSignedSize(shrank) + "    (çift tık: klasöre git)";
    skin::embossed(dl, skin::fonts.regular, 12, ImVec2(qa.x + 16, qa.y + 13), kMuted, s.c_str());
}

// ---------------------------------------------------------------------------------------------
// cleanup suggestions

void App::viewCleanup(ImVec2 a, ImVec2 b) {
    if (!cleanup_) {
        cleanup_ = std::make_unique<CleanupScan>(builtinRules());
        cleanup_->start();
    }
    auto results = cleanup_->results();
    uint64_t safe = 0, review = 0, careful = 0;
    for (const auto& r : results) {
        if (r.rule.safety == Safety::Safe) safe += r.total;
        else if (r.rule.safety == Safety::Review) review += r.total;
        else careful += r.total;
    }
    viewHeader(a, b, "Temizlik önerileri",
               "Mac'te kendiliğinden büyüyen bilinen yerler. Hepsi Çöp Kutusu'na gider, geri alınabilir.");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    skin::linenPanel(dl, a, b);

    if (!beginPane("##cleanup", a, b)) {
        ImGui::EndChild();
        return;
    }
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    float W = ImGui::GetContentRegionAvail().x;
    float pad = 22;
    ImVec2 o = ImGui::GetCursorScreenPos();
    float y = o.y + 18;

    // summary card in leather
    {
        ImVec2 p0(o.x + pad, y), p1(o.x + W - pad, y + 112);
        skin::leatherCard(cdl, p0, p1, 12);
        std::string big = formatSize(safe + review + careful);
        skin::embossed(cdl, skin::fonts.bold, 30, ImVec2(p0.x + 26, p0.y + 20), IM_COL32(250, 236, 206, 255), big.c_str(), true);
        skin::embossed(cdl, skin::fonts.regular, 12, ImVec2(p0.x + 28, p0.y + 60), IM_COL32(226, 204, 170, 255),
                       cleanup_->done() ? "bu konumlarda birikmiş" : "ölçülüyor…", true);
        float px = p0.x + 28;
        float pw = 0;
        std::string s1 = "Güvenli " + formatSize(safe), s2 = "Göz at " + formatSize(review), s3 = "Dikkat " + formatSize(careful);
        skin::pill(cdl, ImVec2(px, p0.y + 80), s1.c_str(), IM_COL32(70, 160, 60, 255), &pw);
        px += pw + 8;
        skin::pill(cdl, ImVec2(px, p0.y + 80), s2.c_str(), IM_COL32(220, 150, 30, 255), &pw);
        px += pw + 8;
        skin::pill(cdl, ImVec2(px, p0.y + 80), s3.c_str(), IM_COL32(200, 60, 50, 255), &pw);
        if (!cleanup_->done()) {
            float f = float(cleanup_->progress()) / float(std::max<size_t>(1, cleanup_->ruleCount()));
            skin::progressBar(cdl, ImVec2(p1.x - 260, p0.y + 30), ImVec2(p1.x - 28, p0.y + 44), f, false, static_cast<float>(ImGui::GetTime()));
        } else {
            ImGui::SetCursorScreenPos(ImVec2(p1.x - 248, p0.y + 26));
            if (skin::button("safe-all", "Güvenlileri sepete ekle", ImVec2(220, 28), skin::Look::Aqua, safe > 0, skin::IconBasket)) {
                int n = 0;
                for (const auto& r : results)
                    if (r.rule.safety == Safety::Safe && r.rule.allowBasket)
                        for (const auto& it : r.items) { addToBasket(it.path, it.size, r.rule.title); ++n; }
                toast(std::to_string(n) + " öğe sepete eklendi");
            }
            ImGui::SetCursorScreenPos(ImVec2(p1.x - 248, p0.y + 62));
            if (skin::button("re-measure", "Yeniden ölç", ImVec2(220, 24), skin::Look::Leather, true, skin::IconRefresh)) cleanup_.reset();
        }
        y = p1.y + 18;
    }
    if (!cleanup_) {  // "Yeniden ölç" was pressed
        ImGui::EndChild();
        return;
    }

    // Time Machine local snapshots
    int snaps = tmSnapshots_.load();
    if (snaps > 0) {
        ImVec2 p0(o.x + pad, y), p1(o.x + W - pad, y + 58);
        skin::paperCard(cdl, p0, p1, 8);
        skin::icon(cdl, skin::IconWarning, ImVec2(p0.x + 22, p0.y + 22), 18, IM_COL32(220, 150, 30, 255));
        char line[200];
        std::snprintf(line, sizeof line, "%d yerel Time Machine anlık görüntüsü var", snaps);
        skin::text(cdl, skin::fonts.bold, 13, ImVec2(p0.x + 42, p0.y + 10), kInk, line);
        skin::text(cdl, skin::fonts.regular, 11, ImVec2(p0.x + 42, p0.y + 30), kMuted,
                   "Finder'daki \"Sistem Verisi\"nin büyük kısmı bunlar olabilir. macOS yer gerektiğinde kendisi siler.");
        ImGui::SetCursorScreenPos(ImVec2(p1.x - 180, p0.y + 16));
        if (skin::button("tm-copy", "Komutu kopyala", ImVec2(160, 24))) {
            plat::copyToClipboard("tmutil thinlocalsnapshots / 999999999999 4");
            toast("Komut panoya kopyalandı");
        }
        y = p1.y + 14;
    }

    std::string group;
    int clean = 0;
    for (size_t ri = 0; ri < results.size(); ++ri) {
        const auto& r = results[ri];
        if (!r.exists || r.total < 1'000'000) { ++clean; continue; }  // under 1 MB is not worth a card
        if (r.rule.group != group) {
            group = r.rule.group;
            y += 6;
            skin::embossed(cdl, skin::fonts.bold, 12, ImVec2(o.x + pad + 4, y), IM_COL32(230, 232, 236, 255), group.c_str(), true);
            y += 22;
        }
        bool open = cleanupOpen_.count(r.rule.id) > 0;
        size_t shownItems = open ? std::min<size_t>(r.items.size(), 25) : 0;
        float h = 72 + (r.rule.hint.empty() ? 0 : 18) + shownItems * 20 + (shownItems ? 10 : 0);
        ImVec2 p0(o.x + pad, y), p1(o.x + W - pad, y + h);
        skin::paperCard(cdl, p0, p1, 8);
        ImU32 sc = r.rule.safety == Safety::Safe ? IM_COL32(70, 160, 60, 255) : (r.rule.safety == Safety::Review ? IM_COL32(220, 150, 30, 255) : IM_COL32(200, 60, 50, 255));
        float pw = 0;
        skin::pill(cdl, ImVec2(p0.x + 16, p0.y + 13), safetyLabel(r.rule.safety), sc, &pw);
        skin::text(cdl, skin::fonts.bold, 14, ImVec2(p0.x + 24 + pw, p0.y + 12), kInk, r.rule.title.c_str());
        std::string sz = formatSize(r.total);
        float sw = skin::measure(skin::fonts.bold, 18, sz.c_str()).x;
        skin::embossed(cdl, skin::fonts.bold, 18, ImVec2(p1.x - 16 - sw, p0.y + 10), IM_COL32(40, 44, 50, 255), sz.c_str());
        skin::textClipped(cdl, skin::fonts.regular, 12, ImVec2(p0.x + 16, p0.y + 36), p1.x - p0.x - 330, kMuted, r.rule.description.c_str());
        std::string where = r.resolvedPath + "  ·  " + formatCount(r.items.size()) + " öğe";
        skin::textClipped(cdl, skin::fonts.regular, 11, ImVec2(p0.x + 16, p0.y + 52), p1.x - p0.x - 330, IM_COL32(150, 150, 140, 255), where.c_str());
        float by = p0.y + 40;
        ImGui::PushID(r.rule.id.c_str());
        if (!r.rule.hint.empty()) {
            std::string hint = "Daha iyi yol: " + r.rule.hint;
            skin::textClipped(cdl, skin::fonts.regular, 11, ImVec2(p0.x + 16, p0.y + 70), p1.x - p0.x - 330, IM_COL32(60, 100, 170, 255), hint.c_str());
        }
        ImGui::SetCursorScreenPos(ImVec2(p1.x - 302, by));
        if (skin::button("open", open ? "Gizle" : "İçindekiler", ImVec2(96, 24))) {
            if (open) cleanupOpen_.erase(r.rule.id);
            else cleanupOpen_.insert(r.rule.id);
        }
        if (!r.rule.hint.empty()) {
            ImGui::SetCursorScreenPos(ImVec2(p1.x - 302, by + 28));
            if (skin::button("hint", "Komutu kopyala", ImVec2(96 + 106, 22))) {
                plat::copyToClipboard(r.rule.hint);
                toast("Komut panoya kopyalandı");
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(p1.x - 198, by));
        if (r.rule.allowBasket) {
            if (skin::button("add", "Sepete ekle", ImVec2(182, 24), skin::Look::Aqua, true, skin::IconBasket)) {
                for (const auto& it : r.items) addToBasket(it.path, it.size, r.rule.title);
                toast(r.rule.title + " sepete eklendi");
            }
        } else {
            skin::button("add", "Uygulamadan temizle", ImVec2(182, 24), skin::Look::Metal, false);
        }
        if (open) {
            float iy = p0.y + 72 + (r.rule.hint.empty() ? 0 : 18);
            for (size_t k = 0; k < shownItems; ++k) {
                const auto& it = r.items[k];
                const char* name = std::strrchr(it.path.c_str(), '/');
                name = name ? name + 1 : it.path.c_str();
                skin::textClipped(cdl, skin::fonts.regular, 12, ImVec2(p0.x + 28, iy + 2), p1.x - p0.x - 260, kInk, name);
                std::string s = formatSize(it.size);
                rightText(cdl, skin::fonts.regular, 12, p1.x - 120, iy + 2, kMuted, s.c_str());
                if (r.rule.allowBasket) {
                    ImGui::SetCursorScreenPos(ImVec2(p1.x - 104, iy));
                    ImGui::PushID(static_cast<int>(k));
                    bool has = inBasket(it.path);
                    if (skin::button("i", has ? "Sepette" : "Ekle", ImVec2(88, 18), skin::Look::Metal, !has)) addToBasket(it.path, it.size, r.rule.title);
                    ImGui::PopID();
                }
                iy += 20;
            }
        }
        ImGui::PopID();
        y = p1.y + 10;
    }
    if (cleanup_->done() && clean > 0) {
        y += 6;
        std::string s = std::to_string(clean) + " bilinen konum boş, yok ya da 1 MB altında: onlar zaten temiz.";
        skin::embossed(cdl, skin::fonts.regular, 12, ImVec2(o.x + pad + 4, y), IM_COL32(210, 212, 216, 255), s.c_str(), true);
        y += 24;
    }
    ImGui::SetCursorScreenPos(o);
    ImGui::Dummy(ImVec2(W, y - o.y + 20));
    ImGui::EndChild();
}

// ---------------------------------------------------------------------------------------------
// project junk

void App::viewJunk(ImVec2 a, ImVec2 b) {
    if (needsTree(a, b, "Projelerindeki node_modules, target, .venv, Pods gibi yeniden üretilebilen klasörleri bulmak için tara.")) return;
    if (junkGen_ != tree()->generation()) {
        junk_ = findProjectJunk(tree()->root());
        junkGen_ = tree()->generation();
        junkPicked_.clear();
    }
    static const int ageDays[] = {0, 30, 90, 365};
    int64_t tnow = now();
    std::vector<const ProjectJunk*> rows;
    uint64_t total = 0, staleTotal = 0;
    for (const auto& j : junk_) {
        int64_t idle = (tnow - j.projectMtime) / 86400;
        if (idle >= 90) staleTotal += j.node->size.load();
        if (idle < ageDays[junkAge_]) continue;
        rows.push_back(&j);
        total += j.node->size.load();
    }
    std::string sub = formatCount(junk_.size()) + " klasör bulundu. 90 günden uzun süredir dokunulmayan projelerde " + formatSize(staleTotal) +
                      ". Hepsi paket yöneticisi ya da derleyiciyle yeniden üretilir.";
    viewHeader(a, b, "Proje çöpleri", sub.c_str());
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImVec2 fa = a, fb(b.x, a.y + 40);
    skin::gradientRect(dl, fa, fb, IM_COL32(240, 242, 245, 255), IM_COL32(226, 230, 235, 255));
    dl->AddLine(ImVec2(fa.x, fb.y - 0.5f), ImVec2(fb.x, fb.y - 0.5f), IM_COL32(176, 182, 190, 255));
    skin::embossed(dl, skin::fonts.bold, 11, ImVec2(a.x + 16, a.y + 13), kMuted, "Projeye dokunulmamış");
    ImGui::SetCursorScreenPos(ImVec2(a.x + 156, a.y + 8));
    static const char* ages[] = {"Hepsi", "30+ gün", "90+ gün", "1+ yıl"};
    skin::segmented("junk-age", ages, 4, &junkAge_);
    a.y = fb.y;

    std::vector<Col> cols = {{"", 30, false}, {"Tür", 170, false}, {"Proje", 0, false}, {"Boyut", 90, true}, {"Proje son değişiklik", 150, true}};
    float sbW = ImGui::GetStyle().ScrollbarSize;
    auto xs = columnX(cols, a.x, b.x - sbW);
    tableHeader(dl, a, ImVec2(b.x, a.y + kHeaderH), cols, xs);
    float footH = 44;
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + kHeaderH));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##junk", ImVec2(b.x - a.x, b.y - a.y - kHeaderH - footH))) {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 o = ImGui::GetCursorScreenPos();
        float off = o.x - a.x;
        if (rows.empty()) skin::text(cdl, skin::fonts.regular, 13, ImVec2(o.x + 16, o.y + 14), kMuted, "Bu taramada proje çöpü yok.");
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(rows.size()), kRowH + 6);
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const ProjectJunk& j = *rows[static_cast<size_t>(i)];
                float rh = kRowH + 6;
                ImVec2 ra(o.x, o.y + i * rh), rb(o.x + b.x - a.x, ra.y + rh);
                ImGui::PushID(j.node);
                ImGui::SetCursorScreenPos(ImVec2(ra.x + 30, ra.y));
                bool pressed = ImGui::InvisibleButton("r", ImVec2(rb.x - ra.x - 30, rh), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
                bool hov = ImGui::IsItemHovered();
                paintRow(cdl, ra, rb, i, false, hov);
                bool picked = junkPicked_.count(j.node) > 0;
                ImGui::SetCursorScreenPos(ImVec2(ra.x + 10, ra.y + 3));
                if (skin::checkbox("c", &picked)) {
                    if (picked) junkPicked_.insert(j.node);
                    else junkPicked_.erase(j.node);
                }
                ImGui::PopID();
                uint32_t h = 2166136261u;
                for (const char* p = j.kind; *p; ++p) h = (h ^ static_cast<unsigned char>(*p)) * 16777619u;
                static const ImU32 palette[] = {IM_COL32(110, 170, 60, 255), IM_COL32(210, 110, 50, 255), IM_COL32(60, 130, 200, 255),
                                                IM_COL32(150, 90, 190, 255), IM_COL32(200, 160, 40, 255), IM_COL32(60, 160, 150, 255)};
                skin::pill(cdl, ImVec2(xs[1] + off + 6, ra.y + 5), j.kind, palette[h % 6]);
                std::string proj = pathOf(j.project);
                const char* pname = j.project->name;
                skin::text(cdl, skin::fonts.bold, 12, ImVec2(xs[2] + off + 8, ra.y + 2), kInk, pname);
                skin::textClipped(cdl, skin::fonts.regular, 10, ImVec2(xs[2] + off + 8, ra.y + 16), xs[3] - xs[2] - 14, kMuted, proj.c_str());
                rightText(cdl, skin::fonts.bold, 12, xs[4] + off - 8, ra.y + 7, kInk, formatSize(j.node->size.load()).c_str());
                int64_t idle = (tnow - j.projectMtime) / 86400;
                std::string age = formatAge(j.projectMtime, tnow) + (idle >= 1 ? " önce" : "");
                rightText(cdl, skin::fonts.regular, 12, rb.x - sbW - 8, ra.y + 7, idle >= 90 ? IM_COL32(180, 100, 30, 255) : kMuted, age.c_str());
                if (pressed && hov) selected_ = j.node;
                if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) openContextMenu(j.node);
                if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) plat::revealInFinder(pathOf(j.node));
            }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImVec2 qa(a.x, b.y - footH);
    footerBar(dl, qa, b);
    uint64_t picked = 0;
    for (const Node* n : junkPicked_) picked += n->size.load();
    std::string s = formatCount(rows.size()) + " klasör, " + formatSize(total);
    skin::embossed(dl, skin::fonts.regular, 12, ImVec2(qa.x + 16, qa.y + 15), kMuted, s.c_str());
    ImGui::SetCursorScreenPos(ImVec2(b.x - 420, qa.y + 9));
    if (skin::button("junk-stale", "90+ gün olanları seç", ImVec2(140, 26))) {
        for (const auto& j : junk_)
            if ((tnow - j.projectMtime) / 86400 >= 90) junkPicked_.insert(j.node);
    }
    std::string label = "Sepete ekle (" + formatSize(picked) + ")";
    ImGui::SetCursorScreenPos(ImVec2(b.x - 270, qa.y + 9));
    if (skin::button("junk-add", label.c_str(), ImVec2(254, 26), skin::Look::Aqua, !junkPicked_.empty(), skin::IconBasket)) {
        for (const Node* n : junkPicked_) addNodeToBasket(n, "Proje çöpü");
        toast(std::to_string(junkPicked_.size()) + " klasör sepete eklendi");
        junkPicked_.clear();
    }
}

// ---------------------------------------------------------------------------------------------
// duplicates

void App::viewDuplicates(ImVec2 a, ImVec2 b) {
    if (needsTree(a, b, "Aynı içeriğe sahip dosyaları bulmak için önce bir konumu tara.")) return;
    viewHeader(a, b, "Kopya dosyalar",
               "İçeriği bayt bayt aynı dosyalar (boyut, ilk 64 KB, sonra tüm içerik özeti). APFS klonları ayrıca işaretlenir: onları silmek yer açmaz.");
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 fa = a, fb(b.x, a.y + 40);
    skin::gradientRect(dl, fa, fb, IM_COL32(240, 242, 245, 255), IM_COL32(226, 230, 235, 255));
    dl->AddLine(ImVec2(fa.x, fb.y - 0.5f), ImVec2(fb.x, fb.y - 0.5f), IM_COL32(176, 182, 190, 255));
    skin::embossed(dl, skin::fonts.bold, 11, ImVec2(a.x + 16, a.y + 13), kMuted, "En küçük dosya");
    ImGui::SetCursorScreenPos(ImVec2(a.x + 116, a.y + 8));
    static const char* mins[] = {"100 KB", "1 MB", "10 MB", "100 MB"};
    static const uint64_t minBytes[] = {100'000ull, 1'000'000ull, 10'000'000ull, 100'000'000ull};
    bool running = dups_ && !dups_->done();
    skin::segmented("dup-min", mins, 4, &dupMin_);
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetItemRectMax().x + 16, a.y + 7));
    if (running) {
        if (skin::button("dup-stop", "Durdur", ImVec2(110, 26), skin::Look::Red, true, skin::IconStop)) dups_->cancel();
    } else if (skin::button("dup-go", dups_ ? "Yeniden ara" : "Kopyaları ara", ImVec2(150, 26), skin::Look::Aqua, true, skin::IconSearch)) {
        dups_ = std::make_unique<DuplicateFinder>(*tree(), minBytes[dupMin_]);
        dups_->start();
        dupGroups_.clear();
        dupCollected_ = false;
        dupPicked_.clear();
    }
    a.y = fb.y;
    if (!dups_) {
        skin::linenPanel(dl, a, b);
        ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        skin::paperCard(dl, ImVec2(c.x - 240, c.y - 50), ImVec2(c.x + 240, c.y + 50), 10);
        const char* m1 = "Aramayı başlat: yalnızca boyutu eşleşen dosyalar okunur.";
        ImVec2 ts = skin::measure(skin::fonts.regular, 13, m1);
        skin::text(dl, skin::fonts.regular, 13, ImVec2(c.x - ts.x * 0.5f, c.y - 8), kInk, m1);
        return;
    }
    if (running) {
        skin::linenPanel(dl, a, b);
        ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        skin::paperCard(dl, ImVec2(c.x - 240, c.y - 56), ImVec2(c.x + 240, c.y + 56), 10);
        const char* phase = dups_->phase();
        ImVec2 ts = skin::measure(skin::fonts.bold, 13, phase);
        skin::text(dl, skin::fonts.bold, 13, ImVec2(c.x - ts.x * 0.5f, c.y - 34), kInk, phase);
        uint64_t tot = dups_->bytesTotal(), done = dups_->bytesDone();
        float f = tot ? float(double(done) / double(tot)) : 0;
        skin::progressBar(dl, ImVec2(c.x - 200, c.y - 6), ImVec2(c.x + 200, c.y + 8), f, tot == 0, static_cast<float>(ImGui::GetTime()));
        if (tot) {
            std::string s = formatSize(done) + " / " + formatSize(tot) + " okundu";
            ts = skin::measure(skin::fonts.regular, 11, s.c_str());
            skin::text(dl, skin::fonts.regular, 11, ImVec2(c.x - ts.x * 0.5f, c.y + 20), kMuted, s.c_str());
        }
        return;
    }
    if (!dupCollected_) {
        dupGroups_ = dups_->results();
        dupCollected_ = true;
    }
    uint64_t wasted = 0;
    for (const auto& g : dupGroups_) wasted += g.wasted();

    struct Line { int group; int file; };  // file = -1: group header
    std::vector<Line> lines;
    for (size_t gi = 0; gi < dupGroups_.size(); ++gi) {
        lines.push_back({static_cast<int>(gi), -1});
        for (size_t fi = 0; fi < dupGroups_[gi].files.size(); ++fi) lines.push_back({static_cast<int>(gi), static_cast<int>(fi)});
    }
    float footH = 44;
    float sbW = ImGui::GetStyle().ScrollbarSize;
    int64_t tnow = now();
    ImGui::SetCursorScreenPos(a);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##dups", ImVec2(b.x - a.x, b.y - a.y - footH))) {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 o = ImGui::GetCursorScreenPos();
        float right = o.x + b.x - a.x - sbW;
        if (lines.empty()) skin::text(cdl, skin::fonts.regular, 13, ImVec2(o.x + 16, o.y + 14), kMuted, "Kopya dosya bulunmadı.");
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(lines.size()), kRowH);
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const Line& L = lines[static_cast<size_t>(i)];
                const DupGroup& g = dupGroups_[static_cast<size_t>(L.group)];
                ImVec2 ra(o.x, o.y + i * kRowH), rb(o.x + b.x - a.x, ra.y + kRowH);
                if (L.file < 0) {
                    skin::gradientRect(cdl, ra, rb, IM_COL32(232, 236, 242, 255), IM_COL32(214, 220, 228, 255));
                    cdl->AddLine(ImVec2(ra.x, rb.y - 0.5f), ImVec2(rb.x, rb.y - 0.5f), IM_COL32(180, 186, 194, 255));
                    skin::fileIcon(cdl, ImVec2(ra.x + 16, ra.y + 11), 15, skin::categoryColor(static_cast<int>(g.files[0]->category)));
                    skin::textClipped(cdl, skin::fonts.bold, 12, ImVec2(ra.x + 30, ra.y + 4), right - ra.x - 330, kInk, g.files[0]->name);
                    std::string info = "×" + std::to_string(g.files.size()) + "  ·  " + formatSize(g.size) + " her biri";
                    if (g.allClones) info += "  ·  APFS klonu, silmek yer açmaz";
                    else info += "  ·  " + formatSize(g.wasted()) + " kazanılır";
                    rightText(cdl, skin::fonts.regular, 12, right - 8, ra.y + 5, g.allClones ? kMuted : IM_COL32(40, 110, 50, 255), info.c_str());
                    continue;
                }
                const Node* n = g.files[static_cast<size_t>(L.file)];
                ImGui::PushID(n);
                ImGui::SetCursorScreenPos(ImVec2(ra.x + 40, ra.y));
                bool pressed = ImGui::InvisibleButton("r", ImVec2(rb.x - ra.x - 40, kRowH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
                bool hov = ImGui::IsItemHovered();
                paintRow(cdl, ra, rb, L.file, n == selected_, hov);
                bool picked = dupPicked_.count(n) > 0;
                if (!g.allClones) {
                    ImGui::SetCursorScreenPos(ImVec2(ra.x + 22, ra.y));
                    if (skin::checkbox("c", &picked)) {
                        if (picked) dupPicked_.insert(n);
                        else dupPicked_.erase(n);
                    }
                }
                ImGui::PopID();
                bool sel = n == selected_;
                std::string p = pathOf(n);
                skin::textClipped(cdl, skin::fonts.regular, 12, ImVec2(ra.x + 46, ra.y + 5), right - ra.x - 160, sel ? IM_COL32_WHITE : kInk, p.c_str());
                rightText(cdl, skin::fonts.regular, 12, right - 8, ra.y + 5, sel ? IM_COL32_WHITE : kMuted, formatDate(n->mtime).c_str());
                if (pressed) selected_ = n;
                if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) openContextMenu(n);
                if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) plat::revealInFinder(p);
            }
        (void)tnow;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImVec2 qa(a.x, b.y - footH);
    footerBar(dl, qa, b);
    uint64_t picked = 0;
    for (const Node* n : dupPicked_) picked += n->size.load();
    std::string s = formatCount(dupGroups_.size()) + " grup, " + formatSize(wasted) + " boşa";
    skin::embossed(dl, skin::fonts.regular, 12, ImVec2(qa.x + 16, qa.y + 15), kMuted, s.c_str());
    ImGui::SetCursorScreenPos(ImVec2(b.x - 470, qa.y + 9));
    if (skin::button("dup-auto", "Her grupta en eskiyi tut", ImVec2(190, 26))) {
        dupPicked_.clear();
        for (const auto& g : dupGroups_) {
            if (g.allClones) continue;
            const Node* keep = *std::min_element(g.files.begin(), g.files.end(), [](const Node* x, const Node* y) { return x->mtime < y->mtime; });
            for (const Node* f : g.files)
                if (f != keep) dupPicked_.insert(f);
        }
    }
    std::string label = "Sepete ekle (" + formatSize(picked) + ")";
    ImGui::SetCursorScreenPos(ImVec2(b.x - 270, qa.y + 9));
    if (skin::button("dup-add", label.c_str(), ImVec2(254, 26), skin::Look::Aqua, !dupPicked_.empty(), skin::IconBasket)) {
        // Never let every copy of a group go: count what is already in the basket (an earlier click, a
        // folder holding a copy, the big-files view) together with this selection.
        int skipped = 0;
        for (const auto& g : dupGroups_) {
            size_t survivors = 0;
            for (const Node* f : g.files)
                if (!dupPicked_.count(f) && !basketCovers(pathOf(f))) ++survivors;
            for (const Node* f : g.files) {
                if (!dupPicked_.count(f) || basketCovers(pathOf(f))) continue;
                if (survivors == 0) { ++skipped; ++survivors; continue; }  // keep this one
                addNodeToBasket(f, "Kopya dosya");
            }
        }
        toast(skipped ? "Her gruptan en az bir kopya bırakıldı" : "Seçilen kopyalar sepete eklendi");
        dupPicked_.clear();
    }
}

// ---------------------------------------------------------------------------------------------
// basket

void App::viewBasket(ImVec2 a, ImVec2 b) {
    std::string sub = basket_.empty() ? "Diğer görünümlerden silmek istediklerini buraya ekle. Hepsini tek seferde Çöp Kutusu'na taşırsın."
                                      : formatCount(basket_.size()) + " öğe, " + formatSize(basketTotal()) + ". Çöp Kutusu'na taşınır, Finder'dan geri alınabilir.";
    viewHeader(a, b, "Temizlik sepeti", sub.c_str());
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (basket_.empty()) {
        skin::linenPanel(dl, a, b);
        ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        skin::leatherCard(dl, ImVec2(c.x - 200, c.y - 90), ImVec2(c.x + 200, c.y + 90), 14);
        skin::icon(dl, skin::IconBasket, ImVec2(c.x, c.y - 34), 44, IM_COL32(246, 226, 190, 220));
        const char* m = "Sepet boş";
        ImVec2 ts = skin::measure(skin::fonts.bold, 18, m);
        skin::embossed(dl, skin::fonts.bold, 18, ImVec2(c.x - ts.x * 0.5f, c.y + 4), IM_COL32(246, 232, 204, 255), m, true);
        if (freedTotal_) {
            std::string f = "Bu oturumda " + formatSize(freedTotal_) + " Çöp Kutusu'na taşındı";
            ts = skin::measure(skin::fonts.regular, 12, f.c_str());
            skin::embossed(dl, skin::fonts.regular, 12, ImVec2(c.x - ts.x * 0.5f, c.y + 34), IM_COL32(226, 204, 170, 255), f.c_str(), true);
        }
        return;
    }
    std::vector<Col> cols = {{"Öğe", 0, false}, {"Kaynak", 170, false}, {"Boyut", 96, true}, {"", 44, false}};
    float sbW = ImGui::GetStyle().ScrollbarSize;
    auto xs = columnX(cols, a.x, b.x - sbW);
    tableHeader(dl, a, ImVec2(b.x, a.y + kHeaderH), cols, xs);
    float footH = 54 + (trashErrors_.empty() ? 0 : 20);
    std::string removeKey;
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + kHeaderH));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##basket", ImVec2(b.x - a.x, b.y - a.y - kHeaderH - footH))) {
        ImDrawList* cdl = ImGui::GetWindowDrawList();
        ImVec2 o = ImGui::GetCursorScreenPos();
        float off = o.x - a.x;
        int i = 0;
        for (const auto& [path, it] : basket_) {
            ImVec2 ra(o.x, o.y + i * kRowH), rb(o.x + b.x - a.x, ra.y + kRowH);
            paintRow(cdl, ra, rb, i, false, false);
            const char* slash = std::strrchr(path.c_str(), '/');
            std::string name = slash ? slash + 1 : path;
            std::string folder = slash ? path.substr(0, static_cast<size_t>(slash - path.c_str())) : "";
            skin::icon(cdl, skin::IconFile, ImVec2(ra.x + 16, ra.y + 11), 13, IM_COL32(110, 116, 124, 255));
            float nw = skin::measure(skin::fonts.bold, 12, name.c_str()).x;
            skin::textClipped(cdl, skin::fonts.bold, 12, ImVec2(ra.x + 30, ra.y + 5), xs[1] + off - ra.x - 40, kInk, name.c_str());
            skin::textClipped(cdl, skin::fonts.regular, 11, ImVec2(ra.x + 38 + nw, ra.y + 6), xs[1] + off - ra.x - 50 - nw, kMuted, folder.c_str());
            skin::textClipped(cdl, skin::fonts.regular, 12, ImVec2(xs[1] + off + 8, ra.y + 5), xs[2] - xs[1] - 14, kMuted, it.source.c_str());
            rightText(cdl, skin::fonts.bold, 12, xs[3] + off - 8, ra.y + 5, kInk, formatSize(it.size).c_str());
            ImGui::SetCursorScreenPos(ImVec2(xs[3] + off + 10, ra.y + 2));
            ImGui::PushID(path.c_str());
            if (skin::button("x", "", ImVec2(22, 18), skin::Look::Metal, true, skin::IconStop)) removeKey = path;
            ImGui::PopID();
            ++i;
        }
        ImGui::SetCursorScreenPos(o);
        ImGui::Dummy(ImVec2(1, basket_.size() * kRowH));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (!removeKey.empty()) basket_.erase(removeKey);

    ImVec2 qa(a.x, b.y - footH);
    footerBar(dl, qa, b);
    std::string total = formatSize(basketTotal());
    skin::embossed(dl, skin::fonts.bold, 20, ImVec2(qa.x + 18, qa.y + 14), kInk, total.c_str());
    float tw = skin::measure(skin::fonts.bold, 20, total.c_str()).x;
    skin::embossed(dl, skin::fonts.regular, 12, ImVec2(qa.x + 26 + tw, qa.y + 22), kMuted, "Çöp Kutusu boşaltılınca açılacak yer");
    if (!trashErrors_.empty()) {
        std::string e = std::to_string(trashErrors_.size()) + " öğe taşınamadı: " + trashErrors_.front();
        skin::textClipped(dl, skin::fonts.regular, 11, ImVec2(qa.x + 18, qa.y + 50), b.x - a.x - 40, IM_COL32(190, 50, 40, 255), e.c_str());
    }
    bool locked = treeLocked();
    ImGui::SetCursorScreenPos(ImVec2(b.x - 330, qa.y + 13));
    if (skin::button("basket-clear", "Sepeti boşalt", ImVec2(120, 28))) basket_.clear();
    ImGui::SetCursorScreenPos(ImVec2(b.x - 200, qa.y + 13));
    if (skin::button("basket-trash", locked ? "Arama sürüyor…" : "Çöpe taşı", ImVec2(184, 28), skin::Look::Red, !locked, skin::IconTrash))
        confirmTrash_ = true;
}

}  // namespace app
