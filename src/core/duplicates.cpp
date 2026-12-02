#include "duplicates.h"

#include <fcntl.h>
#include <sys/attr.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <future>
#include <map>
#include <memory>
#include <unordered_map>

#define XXH_INLINE_ALL
#include "xxhash.h"

namespace fsz {

bool hashFileHead(const std::string& path, uint64_t& out, size_t bytes) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    fcntl(fd, F_NOCACHE, 1);
    std::unique_ptr<char[]> buf(new char[bytes]);
    ssize_t n = pread(fd, buf.get(), bytes, 0);
    close(fd);
    if (n < 0) return false;
    out = XXH3_64bits(buf.get(), static_cast<size_t>(n));
    return true;
}

bool hashFileFull(const std::string& path, uint64_t out[2], std::atomic<uint64_t>* progress,
                  const std::atomic<bool>* cancel) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    fcntl(fd, F_NOCACHE, 1);  // do not evict the user's page cache for a one-time read
    fcntl(fd, F_RDAHEAD, 1);
    constexpr size_t kBuf = 4 << 20;
    std::unique_ptr<char[]> buf(new char[kBuf]);
    XXH3_state_t* st = XXH3_createState();
    XXH3_128bits_reset(st);
    bool ok = true;
    for (;;) {
        if (cancel && cancel->load()) { ok = false; break; }
        ssize_t n = read(fd, buf.get(), kBuf);
        if (n < 0) { ok = false; break; }
        if (n == 0) break;
        XXH3_128bits_update(st, buf.get(), static_cast<size_t>(n));
        if (progress) progress->fetch_add(static_cast<uint64_t>(n), std::memory_order_relaxed);
    }
    XXH128_hash_t h = XXH3_128bits_digest(st);
    XXH3_freeState(st);
    close(fd);
    out[0] = h.low64;
    out[1] = h.high64;
    return ok;
}

uint64_t apfsCloneId(const std::string& path) {
    attrlist al{};
    al.bitmapcount = ATTR_BIT_MAP_COUNT;
    al.commonattr = ATTR_CMN_RETURNED_ATTRS;
    al.forkattr = ATTR_CMNEXT_CLONEID;
    struct {
        uint32_t length;
        attribute_set_t returned;
        uint64_t cloneId;
    } __attribute__((packed)) buf{};
    if (getattrlist(path.c_str(), &al, &buf, sizeof buf, FSOPT_ATTR_CMN_EXTENDED | FSOPT_NOFOLLOW) != 0) return 0;
    if (!(buf.returned.forkattr & ATTR_CMNEXT_CLONEID)) return 0;
    return buf.cloneId;
}

DuplicateFinder::DuplicateFinder(const Tree& tree, uint64_t minSize) : tree_(tree), minSize_(minSize) {}

DuplicateFinder::~DuplicateFinder() {
    cancel_.store(true);
    if (thread_.joinable()) thread_.join();
}

void DuplicateFinder::start() { thread_ = std::thread([this] { run(); }); }

std::vector<DupGroup> DuplicateFinder::results() const {
    std::lock_guard lock(mutex_);
    return results_;
}

void DuplicateFinder::run() {
    // 1. Group regular files by logical size.
    phase_.store("Dosyalar boyuta göre gruplanıyor");
    std::unordered_map<uint64_t, std::vector<const Node*>> bySize;
    std::vector<const Node*> stack{tree_.root()};
    while (!stack.empty() && !cancel_.load()) {
        const Node* n = stack.back();
        stack.pop_back();
        for (const Node* c = n->children(); c; c = c->next) {
            if (c->is(kDeleted)) continue;
            if (c->isDir()) {
                if (c->logical.load() >= minSize_) stack.push_back(c);
                continue;
            }
            if (c->is(kSymlink | kHardlinkDup | kDataless | kError)) continue;
            uint64_t sz = c->logical.load();
            if (sz >= minSize_) bySize[sz].push_back(c);
        }
    }

    std::vector<std::vector<const Node*>> candidates;
    for (auto& [sz, v] : bySize)
        if (v.size() > 1) candidates.push_back(std::move(v));
    bySize.clear();

    // 2. Split each size group by a hash of its first 64 KB (cheap, removes most false matches).
    phase_.store("Dosya başları karşılaştırılıyor");
    unsigned workers = std::max(2u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::vector<const Node*>> stage2;
    {
        std::mutex m;
        std::atomic<size_t> next{0};
        auto job = [&] {
            for (;;) {
                size_t i = next.fetch_add(1);
                if (i >= candidates.size() || cancel_.load()) return;
                std::map<uint64_t, std::vector<const Node*>> byHead;
                for (const Node* f : candidates[i]) {
                    uint64_t h = 0;
                    if (hashFileHead(tree_.pathOf(f), h)) byHead[h].push_back(f);
                }
                std::lock_guard lock(m);
                for (auto& [h, v] : byHead)
                    if (v.size() > 1) stage2.push_back(std::move(v));
            }
        };
        std::vector<std::thread> ts;
        for (unsigned t = 0; t < workers; ++t) ts.emplace_back(job);
        for (auto& t : ts) t.join();
    }

    // 3. Full hash of what is left. Files of 64 KB or less were already compared whole.
    phase_.store("Dosyaların tamamı karşılaştırılıyor");
    uint64_t total = 0;
    for (auto& g : stage2)
        if (g.front()->logical.load() > 64 * 1024) total += g.front()->logical.load() * g.size();
    bytesTotal_.store(total);

    std::vector<DupGroup> groups;
    {
        std::mutex m;
        std::atomic<size_t> next{0};
        auto job = [&] {
            for (;;) {
                size_t i = next.fetch_add(1);
                if (i >= stage2.size() || cancel_.load()) return;
                auto& g = stage2[i];
                uint64_t sz = g.front()->logical.load();
                std::map<std::pair<uint64_t, uint64_t>, std::vector<const Node*>> byFull;
                for (const Node* f : g) {
                    uint64_t h[2] = {0, 0};
                    if (sz <= 64 * 1024) { byFull[{0, 0}].push_back(f); continue; }
                    if (hashFileFull(tree_.pathOf(f), h, &bytesDone_, &cancel_)) byFull[{h[0], h[1]}].push_back(f);
                }
                for (auto& [h, v] : byFull) {
                    if (v.size() < 2) continue;
                    DupGroup dg;
                    dg.size = v.front()->size.load() ? v.front()->size.load() : sz;
                    dg.files = std::move(v);
                    uint64_t first = apfsCloneId(tree_.pathOf(dg.files.front()));
                    dg.allClones = first != 0;
                    for (size_t k = 1; k < dg.files.size() && dg.allClones; ++k)
                        dg.allClones = apfsCloneId(tree_.pathOf(dg.files[k])) == first;
                    std::lock_guard lock(m);
                    groups.push_back(std::move(dg));
                }
            }
        };
        std::vector<std::thread> ts;
        for (unsigned t = 0; t < workers; ++t) ts.emplace_back(job);
        for (auto& t : ts) t.join();
    }

    std::sort(groups.begin(), groups.end(), [](const DupGroup& a, const DupGroup& b) {
        if (a.wasted() != b.wasted()) return a.wasted() > b.wasted();
        return a.size > b.size;
    });
    {
        std::lock_guard lock(mutex_);
        results_ = std::move(groups);
    }
    phase_.store(cancel_.load() ? "İptal edildi" : "Bitti");
    done_.store(true);
}

}  // namespace fsz
