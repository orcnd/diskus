// Core tests: build a small folder tree with known contents, scan it, check every answer.
#include <sys/clonefile.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <string>
#include <thread>

#include "categories.h"
#include "cleanup.h"
#include "duplicates.h"
#include "insights.h"
#include "scanner.h"
#include "snapshot.h"
#include "treemap.h"

using namespace fsz;

static int failures = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                          \
        }                                                                        \
    } while (0)

static void writeFile(const std::string& path, size_t bytes, char fill = 'x') {
    std::ofstream f(path, std::ios::binary);
    std::string chunk(4096, fill);
    for (size_t left = bytes; left > 0;) {
        size_t n = std::min(left, chunk.size());
        f.write(chunk.data(), static_cast<std::streamsize>(n));
        left -= n;
    }
}

static void mkdirs(const std::string& p) { std::system(("mkdir -p '" + p + "'").c_str()); }

static void testFormatting() {
    CHECK(formatSize(0) == "0 B");
    CHECK(formatSize(999) == "999 B");
    CHECK(formatSize(1000) == "1.00 KB");
    CHECK(formatSize(1'500'000) == "1.50 MB");
    CHECK(formatSize(25'300'000'000ull) == "25.3 GB");
    CHECK(formatSignedSize(-2'000'000) == "-2.00 MB");
    CHECK(formatSignedSize(2'000'000) == "+2.00 MB");
    CHECK(formatCount(1234567) == "1.234.567");
    CHECK(categoryForName("Movie.MOV") == Category::Video);
    CHECK(categoryForName("archive.tar.gz") == Category::Archive);
    CHECK(categoryForName("README") == Category::Other);
    CHECK(categoryForName(".bashrc") == Category::Other);
    CHECK(isPackageName("Safari.app"));
    CHECK(!isPackageName("app"));
}

static void testSquarify() {
    std::vector<double> v = {6, 6, 4, 3, 2, 2, 1};
    auto boxes = squarify(v, Box{0, 0, 6, 4});
    double area = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        area += double(boxes[i].w) * boxes[i].h;
        CHECK(std::fabs(double(boxes[i].w) * boxes[i].h - v[i]) < 1e-3);  // each box gets exactly its share
        CHECK(boxes[i].x >= -1e-4 && boxes[i].y >= -1e-4);
        CHECK(boxes[i].x + boxes[i].w <= 6 + 1e-3 && boxes[i].y + boxes[i].h <= 4 + 1e-3);
    }
    CHECK(std::fabs(area - 24) < 1e-3);
    // zeros are skipped without breaking the layout
    auto z = squarify({5, 0, 5}, Box{0, 0, 10, 1});
    CHECK(z[1].w == 0 && z[1].h == 0);
    CHECK(std::fabs(z[0].w * z[0].h + z[2].w * z[2].h - 10) < 1e-3);
}

static void testProtectedPaths() {
    std::string home = homeDir();
    CHECK(isProtectedPath("/"));
    CHECK(isProtectedPath("/System/Library/Kernels"));
    CHECK(isProtectedPath("/usr/bin"));
    CHECK(!isProtectedPath("/usr/local/lib/big.dylib"));
    CHECK(isProtectedPath(home));
    CHECK(isProtectedPath(home + "/Documents"));
    CHECK(isProtectedPath(home + "/Library/"));
    CHECK(!isProtectedPath(home + "/Library/Caches/com.foo"));
    CHECK(!isProtectedPath(home + "/Downloads/setup.dmg"));
    CHECK(isProtectedPath("relative/path"));
    CHECK(isProtectedPath("/private/var/folders/xy/abc/T"));
    CHECK(isProtectedPath("/private/tmp"));
    CHECK(isProtectedPath("/tmp"));
    CHECK(isProtectedPath("/private/etc/hosts"));
}

static void setAge(const std::string& path, int days) {
    struct timeval tv[2];
    tv[0].tv_sec = tv[1].tv_sec = std::time(nullptr) - int64_t(days) * 86400;
    tv[0].tv_usec = tv[1].tv_usec = 0;
    utimes(path.c_str(), tv);
}

// Rules that overlap (a cache folder inside another rule's folder, two rules on one folder) count each byte once,
// and a folder's age is the age of the newest thing inside it.
static void testCleanupRules(const std::string& root) {
    std::string base = root + "/cleanup";
    mkdirs(base + "/Caches/Yarn/v6");
    mkdirs(base + "/Caches/com.app");
    mkdirs(base + "/Downloads/old-folder/inner");
    writeFile(base + "/Caches/Yarn/v6/pkg.tgz", 300'000);
    writeFile(base + "/Caches/com.app/data", 200'000);
    writeFile(base + "/Downloads/setup.dmg", 400'000);
    writeFile(base + "/Downloads/notes.txt", 50'000);
    writeFile(base + "/Downloads/old-folder/inner/fresh.txt", 70'000);
    setAge(base + "/Downloads/setup.dmg", 400);
    setAge(base + "/Downloads/notes.txt", 400);
    setAge(base + "/Downloads/old-folder/inner", 400);
    setAge(base + "/Downloads/old-folder", 400);  // the folder looks old, its content is new

    std::vector<CleanupRule> rules = {
        {"yarn", "g", "Yarn", base + "/Caches/Yarn", "", Safety::Safe, {}, 0, ""},
        {"caches", "g", "Caches", base + "/Caches", "", Safety::Safe, {}, 0, ""},
        {"inst", "g", "Installers", base + "/Downloads", "", Safety::Review, {"dmg"}, 30, ""},
        {"old", "g", "Old", base + "/Downloads", "", Safety::Review, {}, 180, ""},
    };
    CleanupScan cs(rules);
    cs.start();
    while (!cs.done()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    auto res = cs.results();
    CHECK(res.size() == 4);
    if (res.size() != 4) return;
    auto has = [](const CleanupResult& r, const std::string& p) {
        for (const auto& it : r.items)
            if (it.path == p) return true;
        return false;
    };
    CHECK(has(res[0], base + "/Caches/Yarn/v6"));
    CHECK(!has(res[1], base + "/Caches/Yarn"));            // already counted by the Yarn rule
    CHECK(has(res[1], base + "/Caches/com.app"));
    CHECK(has(res[2], base + "/Downloads/setup.dmg"));
    CHECK(!has(res[3], base + "/Downloads/setup.dmg"));     // already counted as an installer
    CHECK(has(res[3], base + "/Downloads/notes.txt"));
    CHECK(!has(res[3], base + "/Downloads/old-folder"));    // has a file changed today
    uint64_t sum = 0;
    for (const auto& r : res) sum += r.total;
    uint64_t yarn = res[0].total, app = 0;
    for (const auto& it : res[1].items) app += it.size;
    CHECK(res[1].total == app);
    CHECK(sum == yarn + app + res[2].total + res[3].total);
}

int main() {
    testFormatting();
    testSquarify();
    testProtectedPaths();

    char tmpl[] = "/tmp/fsz-test-XXXXXX";
    std::string root = mkdtemp(tmpl);
    char real[PATH_MAX];
    realpath(root.c_str(), real);
    root = real;

    // Layout
    mkdirs(root + "/a/b/c");
    mkdirs(root + "/proj/node_modules/left-pad");
    mkdirs(root + "/proj/src");
    mkdirs(root + "/rusty/target/debug");
    mkdirs(root + "/notproj/node_modules");  // no package.json: must not be reported
    mkdirs(root + "/Big.app/Contents");
    writeFile(root + "/a/one.bin", 100'000);
    writeFile(root + "/a/b/two.mp4", 200'000);
    writeFile(root + "/a/b/c/three.txt", 50'000);
    writeFile(root + "/proj/package.json", 10);
    writeFile(root + "/proj/src/index.js", 10);
    writeFile(root + "/proj/node_modules/left-pad/index.js", 300'000);
    writeFile(root + "/rusty/Cargo.toml", 10);
    writeFile(root + "/rusty/target/debug/app", 400'000);
    writeFile(root + "/notproj/node_modules/x", 1000);
    writeFile(root + "/Big.app/Contents/bin", 5000);
    writeFile(root + "/dup1.dat", 2'000'000, 'd');
    writeFile(root + "/dup2.dat", 2'000'000, 'd');
    writeFile(root + "/same-size.dat", 2'000'000, 'e');  // same size, different content
    link((root + "/a/one.bin").c_str(), (root + "/hardlink.bin").c_str());
    symlink((root + "/a").c_str(), (root + "/link-to-a").c_str());
    writeFile(root + "/orig.dat", 3'000'000, 'c');
    bool cloned = clonefile((root + "/orig.dat").c_str(), (root + "/clone.dat").c_str(), 0) == 0;

    // Scan
    auto s = scanBlocking(root, 4);
    Tree& t = s->tree();
    const Node* r = t.root();
    CHECK(s->done());
    CHECK(s->error().empty());
    // logical sizes: all regular files once; hardlink not counted twice; symlink counted by its own size
    uint64_t expectLogical = 100'000 + 200'000 + 50'000 + 10 + 10 + 300'000 + 10 + 400'000 + 1000 + 5000 +
                             3 * 2'000'000 + 3'000'000 * (cloned ? 2 : 1);
    uint64_t symlinkLogical = r->logical.load() - expectLogical;
    CHECK(symlinkLogical < 200);  // the symlink's target path length
    CHECK(s->stats().hardlinks.load() == 1);
    if (cloned) CHECK(s->stats().clones.load() >= 1);

    Node* hl = t.find(root + "/hardlink.bin");
    Node* one = t.find(root + "/a/one.bin");
    CHECK(hl && one);
    if (hl && one) CHECK((hl->is(kHardlinkDup) ? 1 : 0) + (one->is(kHardlinkDup) ? 1 : 0) == 1);
    Node* lnk = t.find(root + "/link-to-a");
    CHECK(lnk && lnk->is(kSymlink) && !lnk->isDir());
    Node* app = t.find(root + "/Big.app");
    CHECK(app && app->is(kPackage));
    Node* a = t.find(root + "/a");
    CHECK(a && a->files.load() == 3);
    // one.bin counts here unless the scan met its hardlink first
    if (a && one) CHECK(a->logical.load() == (one->is(kHardlinkDup) ? 250'000u : 350'000u));
    CHECK(t.pathOf(t.find(root + "/a/b/c/three.txt")) == root + "/a/b/c/three.txt");
    CHECK(t.find(root + "/nope") == nullptr);
    CHECK(t.find("/elsewhere") == nullptr);
    // sorted children: biggest first
    auto kids = sortedChildren(r);
    for (size_t i = 1; i < kids.size(); ++i) CHECK(kids[i - 1]->size.load() >= kids[i]->size.load());

    // Project junk
    auto junk = findProjectJunk(r);
    bool sawNode = false, sawRust = false, sawFake = false;
    for (auto& j : junk) {
        std::string p = t.pathOf(j.node);
        if (p == root + "/proj/node_modules") sawNode = true;
        if (p == root + "/rusty/target") sawRust = true;
        if (p == root + "/notproj/node_modules") sawFake = true;
    }
    CHECK(sawNode);
    CHECK(sawRust);
    CHECK(!sawFake);

    // Largest files
    FileFilter ff;
    ff.minSize = 1'000'000;
    ff.limit = 3;
    auto big = largestFiles(r, ff, std::time(nullptr));
    CHECK(big.size() == 3);
    if (!big.empty()) CHECK(big.front()->logical.load() == 3'000'000);
    ff.category = static_cast<int>(Category::Video);
    ff.minSize = 1;
    auto vids = largestFiles(r, ff, std::time(nullptr));
    CHECK(vids.size() == 1 && std::strcmp(vids[0]->name, "two.mp4") == 0);

    // Treemap covers the whole area at depth 1
    auto rects = layoutTreemap(r, 0, 0, 800, 600);
    CHECK(!rects.empty() && rects[0].node == r);

    // Duplicates
    DuplicateFinder df(t, 1'000'000);
    df.start();
    while (!df.done()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    auto groups = df.results();
    bool sawDup = false, sawClone = false, sawSameSize = false;
    for (auto& g : groups) {
        std::string first = t.pathOf(g.files[0]);
        if (first.find("dup") != std::string::npos) sawDup = g.files.size() == 2 && !g.allClones;
        if (first.find("orig") != std::string::npos || first.find("clone") != std::string::npos) sawClone = g.allClones;
        for (auto f : g.files)
            if (std::strcmp(f->name, "same-size.dat") == 0) sawSameSize = true;
    }
    CHECK(sawDup);
    if (cloned) CHECK(sawClone);
    CHECK(!sawSameSize);

    // Snapshot round trip and diff
    Snapshot snap = takeSnapshot(t, 1);
    CHECK(snap.sizes.count(root + "/a/b") == 1);
    std::string snapFile = root + "/../fsz-test-snapshot.bin";
    CHECK(saveSnapshot(snap, snapFile));
    Snapshot back;
    CHECK(loadSnapshot(snapFile, back));
    CHECK(back.sizes == snap.sizes && back.root == snap.root);
    writeFile(root + "/a/b/c/grown.bin", 5'000'000);
    auto s2 = scanBlocking(root, 2);
    auto changes = diffSnapshot(s2->tree(), back, 1'000'000);
    CHECK(!changes.empty());
    if (!changes.empty()) {
        CHECK(changes[0].path == root + "/a/b/c");  // the deepest folder that explains the growth
        CHECK(changes[0].delta >= 5'000'000);
    }
    std::remove(snapFile.c_str());

    // A snapshot that stored only the top level must not report deeper folders as new.
    Snapshot shallow = takeSnapshot(s2->tree(), 1, 1);
    CHECK(shallow.sizes.count(root + "/a") == 1 && shallow.sizes.count(root + "/a/b") == 0);
    CHECK(saveSnapshot(shallow, snapFile));
    Snapshot shallowBack;
    CHECK(loadSnapshot(snapFile, shallowBack) && shallowBack.maxDepth == 1);
    std::remove(snapFile.c_str());
    writeFile(root + "/a/b/c/more.bin", 3'000'000);
    auto s3 = scanBlocking(root, 2);
    auto shallowChanges = diffSnapshot(s3->tree(), shallowBack, 1'000'000);
    CHECK(!shallowChanges.empty());
    for (const auto& c : shallowChanges) {
        CHECK(!c.isNew);
        CHECK(c.path == root + "/a");  // the deepest level the snapshot can speak for
    }

    // Remove keeps the totals right
    uint64_t before = s2->tree().root()->size.load();
    Node* grown = s2->tree().find(root + "/a/b/c/grown.bin");
    CHECK(grown);
    if (grown) {
        uint64_t gs = grown->size.load();
        s2->tree().remove(grown);
        CHECK(s2->tree().root()->size.load() == before - gs);
        CHECK(s2->tree().find(root + "/a/b/c/grown.bin") == nullptr);
    }

    testCleanupRules(root);

    // Missing root
    auto bad = scanBlocking(root + "/does-not-exist", 2);
    CHECK(!bad->error().empty());

    std::system(("rm -rf '" + root + "'").c_str());
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all core tests passed\n");
    return 0;
}
