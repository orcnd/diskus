// Questions answered from an existing scan tree, no extra disk access.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "tree.h"

namespace fsz {

// Build output and dependency folders inside projects: node_modules, target, .venv, Pods ...
struct ProjectJunk {
    const Node* node;        // the junk folder
    const Node* project;     // the project folder that owns it
    const char* kind;        // "node_modules", "Rust target" ...
    uint32_t projectMtime;   // newest change among the project's own files and folders
};

std::vector<ProjectJunk> findProjectJunk(const Node* root);

struct FileFilter {
    uint64_t minSize = 100ull * 1000 * 1000;
    int minAgeDays = 0;
    int category = -1;  // -1 = any
    size_t limit = 500;
};

// Largest files matching the filter, largest first.
std::vector<const Node*> largestFiles(const Node* root, const FileFilter& f, int64_t now);

// Bytes per category under root (walks the tree; used for a zoomed-in folder).
std::vector<uint64_t> categoryTotals(const Node* root);

}  // namespace fsz
