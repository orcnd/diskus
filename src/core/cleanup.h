// Known places on a Mac that grow without the user noticing, and what is safe to remove from them.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fsz {

enum class Safety : uint8_t {
    Safe,     // regenerated automatically (caches, build output)
    Review,   // probably fine, but look first (old installers, simulator data)
    Careful,  // user data or slow to rebuild (backups, downloaded models)
};

const char* safetyLabel(Safety s);

struct CleanupRule {
    std::string id;
    std::string group;        // section header in the UI
    std::string title;
    std::string path;         // may start with ~
    std::string description;
    Safety safety = Safety::Safe;
    std::vector<std::string> extensions;  // empty = every item inside path
    int minAgeDays = 0;       // only items not modified for this long
    std::string hint;         // a better tool for the job, e.g. "docker system prune"
    bool allowBasket = true;  // false when deleting the files would break the owning app
};

struct CleanupItem {
    std::string path;
    uint64_t size = 0;
    uint32_t mtime = 0;
};

struct CleanupResult {
    CleanupRule rule;
    std::string resolvedPath;
    bool exists = false;
    uint64_t total = 0;
    std::vector<CleanupItem> items;  // what "add to basket" adds, largest first
};

std::string homeDir();
std::string expandHome(const std::string& p);
std::vector<CleanupRule> builtinRules();

// Refuses paths whose removal would damage the system or a whole user folder.
bool isProtectedPath(const std::string& absPath);

// Measures every rule in the background.
class CleanupScan {
public:
    explicit CleanupScan(std::vector<CleanupRule> rules);
    ~CleanupScan();
    void start();
    bool done() const { return done_.load(); }
    size_t progress() const { return progress_.load(); }
    size_t ruleCount() const { return rules_.size(); }
    std::vector<CleanupResult> results() const;  // snapshot, safe to call while running

private:
    void run();
    std::vector<CleanupRule> rules_;
    mutable std::mutex mutex_;
    std::vector<CleanupResult> results_;
    std::thread thread_;
    std::atomic<bool> done_{false}, cancel_{false};
    std::atomic<size_t> progress_{0};
};

}  // namespace fsz
