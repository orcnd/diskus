#include "insights.h"

#include <algorithm>
#include <cstring>
#include <queue>

namespace fsz {

namespace {

bool hasChild(const Node* dir, const char* name) {
    for (const Node* c = dir->children(); c; c = c->next)
        if (std::strcmp(c->name, name) == 0) return true;
    return false;
}

bool hasChildPrefix(const Node* dir, const char* prefix) {
    size_t n = std::strlen(prefix);
    for (const Node* c = dir->children(); c; c = c->next)
        if (std::strncmp(c->name, prefix, n) == 0) return true;
    return false;
}

// Returns the kind of junk folder n is, or nullptr.
const char* junkKind(const Node* n) {
    const Node* p = n->parent;
    if (!p || !n->isDir()) return nullptr;
    const char* name = n->name;
    auto is = [&](const char* s) { return std::strcmp(name, s) == 0; };

    if (is("node_modules")) return hasChild(p, "package.json") ? "node_modules" : nullptr;
    if (is(".next") || is(".nuxt") || is(".svelte-kit") || is(".turbo") || is(".parcel-cache") || is(".angular") ||
        is(".expo") || is(".vercel") || is(".output"))
        return hasChild(p, "package.json") ? "JS derleme önbelleği" : nullptr;
    if (is("target")) return hasChild(p, "Cargo.toml") ? "Rust target" : (hasChild(p, "pom.xml") ? "Maven target" : nullptr);
    if (is(".venv") || is("venv") || is("env") || is(".tox")) return hasChild(n, "pyvenv.cfg") || is(".tox") ? "Python sanal ortamı" : nullptr;
    if (is("Pods")) return hasChild(p, "Podfile") ? "CocoaPods" : nullptr;
    if (is("DerivedData")) return "Xcode DerivedData";
    if (is(".build")) return hasChild(p, "Package.swift") ? "SwiftPM .build" : nullptr;
    if (is(".gradle") || is("build")) {
        if (hasChild(p, "build.gradle") || hasChild(p, "build.gradle.kts") || hasChild(p, "settings.gradle") ||
            hasChild(p, "settings.gradle.kts"))
            return "Gradle derlemesi";
    }
    if (is(".zig-cache") || is("zig-cache") || is("zig-out")) return hasChild(p, "build.zig") ? "Zig derlemesi" : nullptr;
    if (is("_build") && hasChild(p, "mix.exs")) return "Elixir derlemesi";
    if (is("vendor") && hasChild(p, "composer.json")) return "Composer vendor";
    if (is(".dart_tool") && hasChild(p, "pubspec.yaml")) return "Dart araç önbelleği";
    // CMake build trees carry CMakeCache.txt
    if ((is("build") || std::strncmp(name, "cmake-build-", 12) == 0 || std::strncmp(name, "build-", 6) == 0) &&
        hasChild(n, "CMakeCache.txt"))
        return "CMake derlemesi";
    if (is(".terraform") && hasChildPrefix(p, "main.tf")) return "Terraform eklentileri";
    return nullptr;
}

uint32_t projectMtime(const Node* project, const Node* junk) {
    uint32_t m = project->mtime;
    for (const Node* c = project->children(); c; c = c->next) {
        if (c == junk || junkKind(c)) continue;
        if (c->name[0] == '.' && std::strcmp(c->name, ".git") != 0) continue;
        m = std::max(m, c->mtime);
    }
    return m;
}

}  // namespace

std::vector<ProjectJunk> findProjectJunk(const Node* root) {
    std::vector<ProjectJunk> out;
    if (!root) return out;
    std::vector<const Node*> stack{root};
    while (!stack.empty()) {
        const Node* n = stack.back();
        stack.pop_back();
        for (const Node* c = n->children(); c; c = c->next) {
            if (!c->isDir() || c->is(kDeleted)) continue;
            if (const char* kind = junkKind(c)) {
                if (c->size.load() > 0) out.push_back({c, n, kind, projectMtime(n, c)});
                continue;  // never look inside junk (nested node_modules)
            }
            stack.push_back(c);
        }
    }
    std::sort(out.begin(), out.end(),
              [](const ProjectJunk& a, const ProjectJunk& b) { return a.node->size.load() > b.node->size.load(); });
    return out;
}

std::vector<const Node*> largestFiles(const Node* root, const FileFilter& f, int64_t now) {
    auto cmp = [](const Node* a, const Node* b) { return a->size.load() > b->size.load(); };
    std::priority_queue<const Node*, std::vector<const Node*>, decltype(cmp)> heap(cmp);  // min-heap on size
    if (!root) return {};
    std::vector<const Node*> stack{root};
    int64_t ageLimit = f.minAgeDays > 0 ? now - int64_t(f.minAgeDays) * 86400 : INT64_MAX;
    while (!stack.empty()) {
        const Node* n = stack.back();
        stack.pop_back();
        for (const Node* c = n->children(); c; c = c->next) {
            uint64_t sz = c->size.load(std::memory_order_relaxed);
            if (sz < f.minSize) continue;  // a folder smaller than the limit holds no file above it
            if (c->isDir()) {
                stack.push_back(c);
                continue;
            }
            if (f.minAgeDays > 0 && int64_t(c->mtime) > ageLimit) continue;
            if (f.category >= 0 && static_cast<int>(c->category) != f.category) continue;
            heap.push(c);
            if (heap.size() > f.limit) heap.pop();
        }
    }
    std::vector<const Node*> out;
    out.reserve(heap.size());
    while (!heap.empty()) {
        out.push_back(heap.top());
        heap.pop();
    }
    std::reverse(out.begin(), out.end());
    return out;
}

std::vector<uint64_t> categoryTotals(const Node* root) {
    std::vector<uint64_t> t(static_cast<size_t>(Category::Count), 0);
    if (!root) return t;
    std::vector<const Node*> stack{root};
    while (!stack.empty()) {
        const Node* n = stack.back();
        stack.pop_back();
        for (const Node* c = n->children(); c; c = c->next) {
            if (c->isDir()) stack.push_back(c);
            else t[static_cast<size_t>(c->category)] += c->size.load(std::memory_order_relaxed);
        }
    }
    return t;
}

}  // namespace fsz
