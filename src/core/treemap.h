// Squarified treemap layout (Bruls, Huizing, van Wijk 2000), nested by folder.
#pragma once

#include <vector>

#include "tree.h"

namespace fsz {

struct TreemapRect {
    float x, y, w, h;
    const Node* node;
    int depth;
    bool header;  // a folder frame big enough to carry its name strip
};

struct TreemapOptions {
    int maxDepth = 10;
    float minSide = 3.0f;    // stop descending below this many pixels
    float padding = 2.0f;    // gap between a folder frame and its contents
    float headerHeight = 16.0f;
    float minHeaderWidth = 60.0f;
};

// Rectangles in paint order: parents before children.
std::vector<TreemapRect> layoutTreemap(const Node* root, float x, float y, float w, float h,
                                       const TreemapOptions& opts = {});

// Pure squarify step on precomputed values (sorted descending), exposed for tests.
struct Box { float x, y, w, h; };
std::vector<Box> squarify(const std::vector<double>& values, Box area);

}  // namespace fsz
