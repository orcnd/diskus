// Folder sizes saved after each full scan, so the next scan can show what grew.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "tree.h"

namespace fsz {

struct Snapshot {
    int64_t takenAt = 0;  // unix seconds
    std::string root;
    int maxDepth = 12;     // folders deeper than this were not stored
    uint64_t minSize = 0;  // folders smaller than this were not stored
    std::unordered_map<std::string, uint64_t> sizes;  // absolute folder path -> bytes
    bool empty() const { return sizes.empty(); }
};

// Folders of at least minSize bytes, at most maxDepth below the root.
Snapshot takeSnapshot(const Tree& tree, uint64_t minSize = 10ull * 1000 * 1000, int maxDepth = 12);
bool saveSnapshot(const Snapshot& s, const std::string& file);
bool loadSnapshot(const std::string& file, Snapshot& out);

struct Change {
    const Node* node;
    std::string path;
    int64_t delta;     // bytes, positive = grew
    bool isNew;        // not in the old snapshot
};

// Folders whose change is not mostly explained by one of their own subfolders, biggest change first.
std::vector<Change> diffSnapshot(const Tree& tree, const Snapshot& old, uint64_t minDelta = 50ull * 1000 * 1000);

}  // namespace fsz
