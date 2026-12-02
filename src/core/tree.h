// Scan tree: one Node per file or directory, allocated from per-thread arenas.
//
// Thread model while a scan runs:
//  - A directory's child list is built privately by one worker and published once with a release store,
//    so the UI thread can walk any list it sees.
//  - size / logical / files are atomics; workers add their totals up the parent chain, so every
//    directory shows a live running total.
//  - Nothing is ever freed while the Tree lives; deleted nodes are unlinked and flagged.
#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace fsz {

enum NodeFlags : uint16_t {
    kDir = 1 << 0,
    kSymlink = 1 << 1,
    kPackage = 1 << 2,       // .app, .bundle ... shown as a folder but treated as one item by cleanup
    kError = 1 << 3,         // could not be read (permissions)
    kHardlinkDup = 1 << 4,   // second+ link to an inode already counted
    kOtherDevice = 1 << 5,   // mount point that was not crossed
    kDeleted = 1 << 6,       // moved to Trash by the user
    kCloneShared = 1 << 7,   // APFS clone: shares blocks with another file
    kDataless = 1 << 8,      // iCloud placeholder, content not on disk
};

enum class Category : uint8_t {
    Other = 0, Video, Audio, Image, Document, Archive, Code, App, System, Cache, Count
};

struct Node {
    const char* name = nullptr;
    Node* parent = nullptr;
    std::atomic<Node*> firstChild{nullptr};
    Node* next = nullptr;
    std::atomic<uint64_t> size{0};     // bytes allocated on disk, including descendants
    std::atomic<uint64_t> logical{0};  // apparent size, including descendants
    std::atomic<uint32_t> files{0};    // file count, including descendants
    uint32_t mtime = 0;                // seconds since 1970
    std::atomic<uint16_t> flags{0};    // atomic: workers flag errors on folders the UI already sees
    Category category = Category::Other;

    bool isDir() const { return flags.load(std::memory_order_relaxed) & kDir; }
    bool is(uint16_t f) const { return flags.load(std::memory_order_relaxed) & f; }
    Node* children() const { return firstChild.load(std::memory_order_acquire); }
};

// Bump allocator for nodes and names. Not thread-safe: each worker owns one.
class Arena {
public:
    Node* newNode();
    const char* copyName(std::string_view s);

private:
    static constexpr size_t kNodesPerChunk = 16384;
    static constexpr size_t kCharsPerChunk = 1 << 20;
    std::vector<std::unique_ptr<Node[]>> nodeChunks_;
    size_t nodeUsed_ = kNodesPerChunk;
    std::vector<std::unique_ptr<char[]>> charChunks_;
    size_t charUsed_ = kCharsPerChunk;
};

class Tree {
public:
    Tree();
    Node* root() const { return root_; }
    const std::string& rootPath() const { return rootPath_; }

    void setRoot(Node* n, std::string path) { root_ = n; rootPath_ = std::move(path); }
    Arena& mainArena() { return *arenas_.front(); }
    Arena& addArena();  // thread-safe

    // Full path of a node (root path + components).
    std::string pathOf(const Node* n) const;
    // Walks from the root; nullptr if the path is not inside this tree or was not scanned.
    Node* find(std::string_view absPath) const;

    // Unlinks n from its parent and subtracts its totals from every ancestor. UI thread, scan finished.
    void remove(Node* n);

    // Bumped on every structural change, so views can drop caches.
    uint64_t generation() const { return generation_.load(std::memory_order_relaxed); }
    void touch() { generation_.fetch_add(1, std::memory_order_relaxed); }

private:
    std::mutex arenasMutex_;
    std::vector<std::unique_ptr<Arena>> arenas_;
    Node* root_ = nullptr;
    std::string rootPath_;
    std::atomic<uint64_t> generation_{0};
};

// Children of n, largest first. Copies the list; cheap enough per frame for the dirs a view shows.
std::vector<Node*> sortedChildren(const Node* n);

}  // namespace fsz
