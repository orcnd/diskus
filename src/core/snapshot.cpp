#include "snapshot.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>

namespace fsz {

namespace {

constexpr uint32_t kMagic = 0x46535a32;  // "FSZ2"
constexpr uint32_t kMagicV1 = 0x46535a31;

template <typename T>
bool writeRaw(FILE* f, const T& v) { return std::fwrite(&v, sizeof v, 1, f) == 1; }
template <typename T>
bool readRaw(FILE* f, T& v) { return std::fread(&v, sizeof v, 1, f) == 1; }

}  // namespace

Snapshot takeSnapshot(const Tree& tree, uint64_t minSize, int maxDepth) {
    Snapshot s;
    s.takenAt = static_cast<int64_t>(std::time(nullptr));
    s.root = tree.rootPath();
    s.maxDepth = maxDepth;
    s.minSize = minSize;
    const Node* root = tree.root();
    if (!root) return s;
    struct Item { const Node* n; std::string path; int depth; };
    std::vector<Item> stack{{root, tree.rootPath(), 0}};
    while (!stack.empty()) {
        Item it = std::move(stack.back());
        stack.pop_back();
        s.sizes[it.path] = it.n->size.load();
        if (it.depth >= maxDepth) continue;
        for (const Node* c = it.n->children(); c; c = c->next) {
            if (!c->isDir() || c->size.load() < minSize) continue;
            std::string p = it.path;
            if (p.back() != '/') p += '/';
            p += c->name;
            stack.push_back({c, std::move(p), it.depth + 1});
        }
    }
    return s;
}

bool saveSnapshot(const Snapshot& s, const std::string& file) {
    std::string tmp = file + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    int32_t depth = s.maxDepth;
    bool ok = writeRaw(f, kMagic) && writeRaw(f, s.takenAt) && writeRaw(f, depth) && writeRaw(f, s.minSize);
    uint32_t rootLen = static_cast<uint32_t>(s.root.size());
    ok = ok && writeRaw(f, rootLen) && std::fwrite(s.root.data(), 1, rootLen, f) == rootLen;
    uint64_t count = s.sizes.size();
    ok = ok && writeRaw(f, count);
    for (const auto& [path, size] : s.sizes) {
        if (!ok) break;
        uint32_t len = static_cast<uint32_t>(path.size());
        ok = writeRaw(f, size) && writeRaw(f, len) && std::fwrite(path.data(), 1, len, f) == len;
    }
    ok = (std::fclose(f) == 0) && ok;
    if (!ok) { std::remove(tmp.c_str()); return false; }
    return std::rename(tmp.c_str(), file.c_str()) == 0;
}

bool loadSnapshot(const std::string& file, Snapshot& out) {
    FILE* f = std::fopen(file.c_str(), "rb");
    if (!f) return false;
    Snapshot s;
    uint32_t magic = 0, rootLen = 0;
    uint64_t count = 0;
    bool ok = readRaw(f, magic) && (magic == kMagic || magic == kMagicV1) && readRaw(f, s.takenAt);
    if (ok && magic == kMagic) {
        int32_t depth = 0;
        ok = readRaw(f, depth) && readRaw(f, s.minSize);
        s.maxDepth = depth;
    }
    ok = ok && readRaw(f, rootLen) && rootLen < 4096;
    if (ok) {
        s.root.resize(rootLen);
        ok = std::fread(s.root.data(), 1, rootLen, f) == rootLen && readRaw(f, count) && count < 50'000'000;
    }
    for (uint64_t i = 0; ok && i < count; ++i) {
        uint64_t size = 0;
        uint32_t len = 0;
        ok = readRaw(f, size) && readRaw(f, len) && len < 65536;
        if (!ok) break;
        std::string p(len, '\0');
        ok = std::fread(p.data(), 1, len, f) == len;
        if (ok) s.sizes.emplace(std::move(p), size);
    }
    std::fclose(f);
    if (ok) out = std::move(s);
    return ok;
}

std::vector<Change> diffSnapshot(const Tree& tree, const Snapshot& old, uint64_t minDelta) {
    std::vector<Change> out;
    const Node* root = tree.root();
    if (!root || old.empty()) return out;

    auto deltaOf = [&](const Node* n, const std::string& path, bool& isNew) -> int64_t {
        auto it = old.sizes.find(path);
        isNew = it == old.sizes.end();
        // A folder below the snapshot's size floor is treated as 0 before, which overstates growth for
        // folders that hovered just under the floor; those land under the parent's threshold anyway.
        int64_t before = isNew ? 0 : static_cast<int64_t>(it->second);
        return static_cast<int64_t>(n->size.load()) - before;
    };

    // Below the stored depth there is nothing to compare with; a missing path there means "not stored",
    // not "new".
    std::function<void(const Node*, const std::string&, int)> walk = [&](const Node* n, const std::string& path, int depth) {
        bool isNew = false;
        int64_t d = deltaOf(n, path, isNew);
        if (static_cast<uint64_t>(std::llabs(d)) < minDelta) return;
        // Does a single child explain most of it? Then report the child instead.
        bool explained = false;
        for (const Node* c = n->children(); c && depth < old.maxDepth; c = c->next) {
            if (!c->isDir()) continue;
            std::string cp = path;
            if (cp.back() != '/') cp += '/';
            cp += c->name;
            bool cn = false;
            int64_t cd = deltaOf(c, cp, cn);
            if ((d > 0 && cd > 0 && cd * 10 >= d * 7) || (d < 0 && cd < 0 && cd * 10 <= d * 7)) explained = true;
            if (static_cast<uint64_t>(std::llabs(cd)) >= minDelta) walk(c, cp, depth + 1);
        }
        if (!explained) out.push_back({n, path, d, isNew});
    };
    walk(root, tree.rootPath(), 0);

    std::sort(out.begin(), out.end(), [](const Change& a, const Change& b) { return std::llabs(a.delta) > std::llabs(b.delta); });
    return out;
}

}  // namespace fsz
