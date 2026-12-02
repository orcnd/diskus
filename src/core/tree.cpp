#include "tree.h"

#include <algorithm>
#include <cstring>

namespace fsz {

Node* Arena::newNode() {
    if (nodeUsed_ == kNodesPerChunk) {
        nodeChunks_.emplace_back(new Node[kNodesPerChunk]);
        nodeUsed_ = 0;
    }
    return &nodeChunks_.back()[nodeUsed_++];
}

const char* Arena::copyName(std::string_view s) {
    size_t need = s.size() + 1;
    if (need > kCharsPerChunk) {  // a name can be at most 255 UTF-8 chars x 3, this never happens
        need = kCharsPerChunk;
        s = s.substr(0, need - 1);
    }
    if (charUsed_ + need > kCharsPerChunk) {
        charChunks_.emplace_back(new char[kCharsPerChunk]);
        charUsed_ = 0;
    }
    char* p = charChunks_.back().get() + charUsed_;
    std::memcpy(p, s.data(), s.size());
    p[s.size()] = 0;
    charUsed_ += need;
    return p;
}

Tree::Tree() { arenas_.push_back(std::make_unique<Arena>()); }

Arena& Tree::addArena() {
    std::lock_guard lock(arenasMutex_);
    arenas_.push_back(std::make_unique<Arena>());
    return *arenas_.back();
}

std::string Tree::pathOf(const Node* n) const {
    if (!n) return {};
    std::vector<const char*> parts;
    for (const Node* p = n; p && p != root_; p = p->parent) parts.push_back(p->name);
    std::string out = rootPath_;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        if (out.empty() || out.back() != '/') out += '/';
        out += *it;
    }
    return out;
}

Node* Tree::find(std::string_view absPath) const {
    if (!root_) return nullptr;
    std::string_view rp = rootPath_;
    if (absPath.substr(0, rp.size()) != rp) return nullptr;
    std::string_view rest = absPath.substr(rp.size());
    if (!rest.empty() && rest.front() != '/' && rp != "/") return nullptr;
    Node* cur = root_;
    while (!rest.empty()) {
        while (!rest.empty() && rest.front() == '/') rest.remove_prefix(1);
        if (rest.empty()) break;
        size_t slash = rest.find('/');
        std::string_view part = rest.substr(0, slash);
        rest = slash == std::string_view::npos ? std::string_view{} : rest.substr(slash);
        Node* hit = nullptr;
        for (Node* c = cur->children(); c; c = c->next)
            if (part == c->name) { hit = c; break; }
        if (!hit) return nullptr;
        cur = hit;
    }
    return cur;
}

void Tree::remove(Node* n) {
    if (!n || n == root_ || !n->parent) return;
    Node* parent = n->parent;
    Node* prev = nullptr;
    for (Node* c = parent->children(); c; prev = c, c = c->next) {
        if (c != n) continue;
        if (prev) prev->next = c->next;
        else parent->firstChild.store(c->next, std::memory_order_release);
        break;
    }
    uint64_t s = n->size.load(), l = n->logical.load();
    uint32_t f = n->files.load();
    for (Node* p = parent; p; p = p->parent) {
        p->size.fetch_sub(std::min(s, p->size.load()));
        p->logical.fetch_sub(std::min(l, p->logical.load()));
        p->files.fetch_sub(std::min(f, p->files.load()));
    }
    n->flags |= kDeleted;
    touch();
}

std::vector<Node*> sortedChildren(const Node* n) {
    std::vector<Node*> v;
    if (!n) return v;
    // Sizes change under a running scan; sort on a copy so the comparison stays consistent.
    std::vector<std::pair<uint64_t, Node*>> keyed;
    for (Node* c = n->children(); c; c = c->next) keyed.push_back({c->size.load(std::memory_order_relaxed), c});
    std::sort(keyed.begin(), keyed.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first > b.first;
        return std::strcmp(a.second->name, b.second->name) < 0;
    });
    v.reserve(keyed.size());
    for (auto& k : keyed) v.push_back(k.second);
    return v;
}

}  // namespace fsz
