#include "treemap.h"

#include <algorithm>
#include <cmath>

namespace fsz {

namespace {

double worstRatio(double sum, double minV, double maxV, double side) {
    double s2 = sum * sum, w2 = side * side;
    return std::max(w2 * maxV / s2, s2 / (w2 * minV));
}

}  // namespace

std::vector<Box> squarify(const std::vector<double>& values, Box area) {
    std::vector<Box> out(values.size(), Box{0, 0, 0, 0});
    double total = 0;
    for (double v : values) total += v;
    if (total <= 0 || area.w <= 0 || area.h <= 0) return out;

    double scale = static_cast<double>(area.w) * area.h / total;
    double x = area.x, y = area.y, w = area.w, h = area.h;
    size_t i = 0, n = values.size();
    while (i < n) {
        if (values[i] <= 0) { ++i; continue; }
        double side = std::min(w, h);
        size_t j = i;
        double sum = 0, minV = 1e300, maxV = 0, best = 1e300;
        while (j < n && values[j] > 0) {
            double a = values[j] * scale;
            double nsum = sum + a, nmin = std::min(minV, a), nmax = std::max(maxV, a);
            double r = worstRatio(nsum, nmin, nmax, side);
            if (j > i && r > best) break;
            best = r; sum = nsum; minV = nmin; maxV = nmax;
            ++j;
        }
        if (w >= h) {  // column on the left
            double colW = h > 0 ? sum / h : 0;
            double cy = y;
            for (size_t k = i; k < j; ++k) {
                double hh = colW > 0 ? values[k] * scale / colW : 0;
                out[k] = Box{static_cast<float>(x), static_cast<float>(cy), static_cast<float>(colW), static_cast<float>(hh)};
                cy += hh;
            }
            x += colW; w -= colW;
        } else {  // row on top
            double rowH = w > 0 ? sum / w : 0;
            double cx = x;
            for (size_t k = i; k < j; ++k) {
                double ww = rowH > 0 ? values[k] * scale / rowH : 0;
                out[k] = Box{static_cast<float>(cx), static_cast<float>(y), static_cast<float>(ww), static_cast<float>(rowH)};
                cx += ww;
            }
            y += rowH; h -= rowH;
        }
        i = j;
        if (w <= 0.01 || h <= 0.01) break;
    }
    return out;
}

namespace {

void layoutNode(const Node* n, Box b, int depth, const TreemapOptions& o, std::vector<TreemapRect>& out) {
    bool header = n->isDir() && depth > 0 && b.w >= o.minHeaderWidth && b.h >= o.headerHeight * 2.5f;
    out.push_back({b.x, b.y, b.w, b.h, n, depth, header});
    if (!n->isDir() || depth >= o.maxDepth) return;
    if (b.w < o.minSide * 3 || b.h < o.minSide * 3) return;

    Box inner = b;
    if (depth > 0) {
        float top = header ? o.headerHeight : o.padding;
        inner = Box{b.x + o.padding, b.y + top, b.w - 2 * o.padding, b.h - top - o.padding};
        if (inner.w < o.minSide || inner.h < o.minSide) return;
    }

    std::vector<Node*> kids = sortedChildren(n);
    std::vector<double> values;
    values.reserve(kids.size());
    for (Node* k : kids) values.push_back(static_cast<double>(k->size.load(std::memory_order_relaxed)));
    double childSum = 0;
    for (double v : values) childSum += v;
    if (childSum <= 0) return;

    std::vector<Box> boxes = squarify(values, inner);
    for (size_t i = 0; i < kids.size(); ++i) {
        const Box& c = boxes[i];
        if (c.w < 1.0f || c.h < 1.0f) continue;
        layoutNode(kids[i], c, depth + 1, o, out);
    }
}

}  // namespace

std::vector<TreemapRect> layoutTreemap(const Node* root, float x, float y, float w, float h,
                                       const TreemapOptions& opts) {
    std::vector<TreemapRect> out;
    if (!root || w <= 0 || h <= 0) return out;
    out.reserve(4096);
    layoutNode(root, Box{x, y, w, h}, 0, opts, out);
    return out;
}

}  // namespace fsz
