// Duplicate files: group by size, then by a hash of the first 64 KB, then by a full XXH3-128 hash.
// Files that are APFS clones of each other are flagged: deleting one frees nothing.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "tree.h"

namespace fsz {

struct DupGroup {
    uint64_t size = 0;                 // size of one copy
    std::vector<const Node*> files;
    bool allClones = false;            // every copy shares its blocks: no space to win
    uint64_t wasted() const { return allClones ? 0 : size * (files.size() - 1); }
};

class DuplicateFinder {
public:
    DuplicateFinder(const Tree& tree, uint64_t minSize = 1000 * 1000);
    ~DuplicateFinder();
    void start();
    void cancel() { cancel_.store(true); }
    bool done() const { return done_.load(); }

    // Progress: bytes hashed so far out of the bytes that need hashing.
    uint64_t bytesDone() const { return bytesDone_.load(); }
    uint64_t bytesTotal() const { return bytesTotal_.load(); }
    const char* phase() const { return phase_.load(); }

    std::vector<DupGroup> results() const;  // largest waste first; valid once done()

private:
    void run();
    const Tree& tree_;
    uint64_t minSize_;
    std::thread thread_;
    std::atomic<bool> cancel_{false}, done_{false};
    std::atomic<uint64_t> bytesDone_{0}, bytesTotal_{0};
    std::atomic<const char*> phase_{"Hazırlanıyor"};
    mutable std::mutex mutex_;
    std::vector<DupGroup> results_;
};

// Hash helpers, exposed for tests. Return false if the file could not be read.
bool hashFileHead(const std::string& path, uint64_t& out, size_t bytes = 64 * 1024);
bool hashFileFull(const std::string& path, uint64_t out[2], std::atomic<uint64_t>* progress = nullptr,
                  const std::atomic<bool>* cancel = nullptr);
uint64_t apfsCloneId(const std::string& path);  // 0 if unknown

}  // namespace fsz
