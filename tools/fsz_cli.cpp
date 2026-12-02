// Command-line front end to the core, for benchmarking and cross-checking against du.
//   fsz-cli scan <path> [--threads N] [--top N]
//   fsz-cli junk <path>
//   fsz-cli big <path> [--min-mb N] [--age-days N]
//   fsz-cli dups <path> [--min-mb N]
//   fsz-cli rules
//   fsz-cli changes <path> <snapshot-file>   (saves a new snapshot after printing the diff)
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>

#include "categories.h"
#include "cleanup.h"
#include "duplicates.h"
#include "insights.h"
#include "scanner.h"
#include "snapshot.h"

using namespace fsz;

namespace {

int intArg(int argc, char** argv, const char* name, int def) {
    for (int i = 0; i + 1 < argc; ++i)
        if (std::strcmp(argv[i], name) == 0) return std::atoi(argv[i + 1]);
    return def;
}

std::unique_ptr<ScanSession> scan(const char* path, int threads) {
    auto s = std::make_unique<ScanSession>(ScanOptions{path, threads, false});
    s->start();
    s->wait();
    const auto& st = s->stats();
    std::printf("scanned %s in %.3f s: %s files, %s folders, %s on disk, %llu errors, %llu hardlinks, %llu clones\n",
                s->tree().rootPath().c_str(), s->elapsedSeconds(), formatCount(st.files).c_str(),
                formatCount(st.dirs).c_str(), formatSize(s->tree().root()->size.load()).c_str(),
                static_cast<unsigned long long>(st.errors.load()), static_cast<unsigned long long>(st.hardlinks.load()),
                static_cast<unsigned long long>(st.clones.load()));
    std::printf("root size bytes: %llu (1K blocks: %llu)\n", static_cast<unsigned long long>(s->tree().root()->size.load()),
                static_cast<unsigned long long>(s->tree().root()->size.load() / 1024));
    return s;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: fsz-cli scan|junk|big|dups|rules|changes <path> ...\n");
        return 2;
    }
    std::string cmd = argv[1];
    const char* path = argc > 2 ? argv[2] : ".";
    int threads = intArg(argc, argv, "--threads", 0);
    int64_t now = static_cast<int64_t>(std::time(nullptr));

    if (cmd == "scan") {
        auto s = scan(path, threads);
        int top = intArg(argc, argv, "--top", 15);
        for (Node* c : sortedChildren(s->tree().root())) {
            if (top-- <= 0) break;
            std::printf("%12s  %s%s\n", formatSize(c->size.load()).c_str(), c->name, c->isDir() ? "/" : "");
        }
        std::printf("by category:\n");
        for (size_t i = 0; i < static_cast<size_t>(Category::Count); ++i) {
            uint64_t b = s->stats().categoryBytes[i].load();
            if (b) std::printf("%12s  %s\n", formatSize(b).c_str(), categoryLabel(static_cast<Category>(i)));
        }
        return 0;
    }
    if (cmd == "junk") {
        auto s = scan(path, threads);
        uint64_t total = 0;
        for (const auto& j : findProjectJunk(s->tree().root())) {
            total += j.node->size.load();
            std::printf("%12s  %-22s %-8s %s\n", formatSize(j.node->size.load()).c_str(), j.kind,
                        formatAge(j.projectMtime, now).c_str(), s->tree().pathOf(j.node).c_str());
        }
        std::printf("total: %s\n", formatSize(total).c_str());
        return 0;
    }
    if (cmd == "big") {
        auto s = scan(path, threads);
        FileFilter f;
        f.minSize = uint64_t(intArg(argc, argv, "--min-mb", 100)) * 1000 * 1000;
        f.minAgeDays = intArg(argc, argv, "--age-days", 0);
        f.limit = 30;
        for (const Node* n : largestFiles(s->tree().root(), f, now))
            std::printf("%12s  %-8s %s\n", formatSize(n->size.load()).c_str(), formatAge(n->mtime, now).c_str(),
                        s->tree().pathOf(n).c_str());
        return 0;
    }
    if (cmd == "dups") {
        auto s = scan(path, threads);
        DuplicateFinder df(s->tree(), uint64_t(intArg(argc, argv, "--min-mb", 1)) * 1000 * 1000);
        auto t0 = std::chrono::steady_clock::now();
        df.start();
        while (!df.done()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        auto groups = df.results();
        uint64_t wasted = 0;
        for (const auto& g : groups) wasted += g.wasted();
        std::printf("%zu groups, %s reclaimable, hashed %s in %.2f s\n", groups.size(), formatSize(wasted).c_str(),
                    formatSize(df.bytesDone()).c_str(),
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        int shown = 0;
        for (const auto& g : groups) {
            if (shown++ >= 10) break;
            std::printf("%s x%zu%s\n", formatSize(g.size).c_str(), g.files.size(), g.allClones ? " (APFS clones)" : "");
            for (const Node* f : g.files) std::printf("    %s\n", s->tree().pathOf(f).c_str());
        }
        return 0;
    }
    if (cmd == "rules") {
        CleanupScan cs(builtinRules());
        cs.start();
        while (!cs.done()) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        for (const auto& r : cs.results()) {
            if (!r.exists) continue;
            std::printf("%12s  %-7s %-40s %zu items\n", formatSize(r.total).c_str(), safetyLabel(r.rule.safety),
                        r.rule.title.c_str(), r.items.size());
        }
        return 0;
    }
    if (cmd == "changes" && argc > 3) {
        auto s = scan(path, threads);
        Snapshot old;
        if (loadSnapshot(argv[3], old)) {
            std::printf("compared with snapshot from %s\n", formatDate(static_cast<uint32_t>(old.takenAt)).c_str());
            for (const auto& c : diffSnapshot(s->tree(), old, 1000 * 1000))
                std::printf("%12s %s %s\n", formatSignedSize(c.delta).c_str(), c.isNew ? "new" : "   ", c.path.c_str());
        } else {
            std::printf("no previous snapshot\n");
        }
        bool ok = saveSnapshot(takeSnapshot(s->tree(), 1000 * 1000), argv[3]);
        std::printf("snapshot saved: %s\n", ok ? "yes" : "NO");
        return ok ? 0 : 1;
    }
    std::fprintf(stderr, "unknown command\n");
    return 2;
}
