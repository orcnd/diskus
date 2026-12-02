// Parallel directory scanner built on getattrlistbulk(2): one syscall returns names, types, sizes and
// dates for a whole batch of directory entries, so there is no stat() per file.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "tree.h"

namespace fsz {

struct ScanOptions {
    std::string root;
    int threads = 0;            // 0 = hardware concurrency
    bool crossDevices = false;  // descend into other mounted volumes
};

struct ScanStats {
    std::atomic<uint64_t> files{0}, dirs{0}, bytes{0}, errors{0}, hardlinks{0}, clones{0};
    std::array<std::atomic<uint64_t>, static_cast<size_t>(Category::Count)> categoryBytes{};
};

class ScanSession {
public:
    explicit ScanSession(ScanOptions opts);
    ~ScanSession();  // cancels and joins

    ScanSession(const ScanSession&) = delete;
    ScanSession& operator=(const ScanSession&) = delete;

    void start();
    void cancel() { cancel_.store(true); queueCv_.notify_all(); }
    void wait();

    bool done() const { return done_.load(std::memory_order_acquire); }
    bool cancelled() const { return cancel_.load(); }
    double elapsedSeconds() const;

    Tree& tree() { return tree_; }
    const ScanStats& stats() const { return stats_; }
    const ScanOptions& options() const { return opts_; }
    std::string currentPath() const;
    std::string error() const;  // non-empty if the root itself could not be opened

private:
    struct Work {
        Node* dir;
        std::string path;
    };
    struct LocalStats;

    void worker(Arena* arena);
    void scanDirectory(const Work& w, Arena& arena, std::vector<Work>& out, LocalStats& ls);
    bool allowedDevice(int32_t dev) const;
    bool countHardlink(int32_t dev, uint64_t ino);

    ScanOptions opts_;
    Tree tree_;
    ScanStats stats_;

    std::vector<std::thread> threads_;
    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<Work> queue_;
    size_t pending_ = 0;  // queued + in progress, guarded by queueMutex_
    std::atomic<int> liveWorkers_{0};

    std::vector<int32_t> allowedDevs_;
    std::string skipPath_;  // "/System/Volumes/Data" when scanning "/": same files, reached via firmlinks

    static constexpr size_t kLinkShards = 16;
    std::array<std::mutex, kLinkShards> linkMutex_;
    std::array<std::unordered_set<uint64_t>, kLinkShards> linkSeen_;

    std::atomic<bool> cancel_{false};
    std::atomic<bool> done_{false};
    std::chrono::steady_clock::time_point started_{}, finished_{};

    mutable std::mutex curMutex_;
    std::string current_;
    std::string error_;
};

// Convenience: scan synchronously and return the session (CLI, tests, rule scans).
std::unique_ptr<ScanSession> scanBlocking(const std::string& root, int threads = 0);

}  // namespace fsz
