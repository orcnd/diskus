#include "scanner.h"

#include <fcntl.h>
#include <sys/attr.h>
#include <sys/stat.h>
#include <sys/vnode.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>

#include "categories.h"

namespace fsz {

namespace {

constexpr size_t kBulkBufferSize = 256 * 1024;

template <typename T>
T readField(char*& p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    p += sizeof(T);
    return v;
}

std::string joinPath(const std::string& dir, std::string_view name) {
    std::string out;
    out.reserve(dir.size() + 1 + name.size());
    out = dir;
    if (out.empty() || out.back() != '/') out += '/';
    out += name;
    return out;
}

}  // namespace

struct ScanSession::LocalStats {
    uint64_t files = 0, dirs = 0, bytes = 0, errors = 0, hardlinks = 0, clones = 0;
    std::array<uint64_t, static_cast<size_t>(Category::Count)> cat{};
    void flush(ScanStats& s) {
        s.files.fetch_add(files, std::memory_order_relaxed);
        s.dirs.fetch_add(dirs, std::memory_order_relaxed);
        s.bytes.fetch_add(bytes, std::memory_order_relaxed);
        s.errors.fetch_add(errors, std::memory_order_relaxed);
        s.hardlinks.fetch_add(hardlinks, std::memory_order_relaxed);
        s.clones.fetch_add(clones, std::memory_order_relaxed);
        for (size_t i = 0; i < cat.size(); ++i)
            if (cat[i]) s.categoryBytes[i].fetch_add(cat[i], std::memory_order_relaxed);
        *this = LocalStats{};
    }
};

ScanSession::ScanSession(ScanOptions opts) : opts_(std::move(opts)) {
    if (opts_.threads <= 0) opts_.threads = static_cast<int>(std::max(2u, std::thread::hardware_concurrency()));
}

ScanSession::~ScanSession() {
    cancel();
    wait();
}

void ScanSession::wait() {
    for (auto& t : threads_)
        if (t.joinable()) t.join();
}

double ScanSession::elapsedSeconds() const {
    auto end = done() ? finished_ : std::chrono::steady_clock::now();
    if (started_ == std::chrono::steady_clock::time_point{}) return 0;
    return std::chrono::duration<double>(end - started_).count();
}

std::string ScanSession::currentPath() const {
    std::lock_guard lock(curMutex_);
    return current_;
}

std::string ScanSession::error() const {
    std::lock_guard lock(curMutex_);
    return error_;
}

bool ScanSession::allowedDevice(int32_t dev) const {
    if (opts_.crossDevices) return true;
    return std::find(allowedDevs_.begin(), allowedDevs_.end(), dev) != allowedDevs_.end();
}

bool ScanSession::countHardlink(int32_t dev, uint64_t ino) {
    uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(dev)) << 40) ^ ino;
    size_t shard = (key * 0x9E3779B97F4A7C15ull) >> 60;
    std::lock_guard lock(linkMutex_[shard]);
    return linkSeen_[shard].insert(key).second;
}

void ScanSession::start() {
    started_ = std::chrono::steady_clock::now();

    std::string root = opts_.root;
    char resolved[PATH_MAX];
    if (realpath(root.c_str(), resolved)) root = resolved;
    while (root.size() > 1 && root.back() == '/') root.pop_back();

    struct stat st {};
    Node* rootNode = tree_.mainArena().newNode();
    std::string display = root == "/" ? "/" : root.substr(root.rfind('/') + 1);
    rootNode->name = tree_.mainArena().copyName(display);
    rootNode->flags = kDir;
    tree_.setRoot(rootNode, root);

    if (stat(root.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        {
            std::lock_guard lock(curMutex_);
            error_ = "Klasör açılamadı: " + root;
        }
        rootNode->flags |= kError;
        finished_ = std::chrono::steady_clock::now();
        done_.store(true, std::memory_order_release);
        return;
    }
    rootNode->mtime = static_cast<uint32_t>(st.st_mtimespec.tv_sec);
    allowedDevs_.push_back(static_cast<int32_t>(st.st_dev));
    if (root == "/") {
        // On APFS the system volume is read-only and /Users, /Applications ... are firmlinks into the
        // Data volume. Allow that volume, and skip its own mount point so nothing is counted twice.
        struct stat ds {};
        if (stat("/System/Volumes/Data", &ds) == 0 && ds.st_dev != st.st_dev) {
            allowedDevs_.push_back(static_cast<int32_t>(ds.st_dev));
            skipPath_ = "/System/Volumes/Data";
        }
    }

    pending_ = 1;
    queue_.push_back({rootNode, root});
    stats_.dirs.fetch_add(1);

    liveWorkers_.store(opts_.threads);
    for (int i = 0; i < opts_.threads; ++i) {
        Arena* arena = &tree_.addArena();
        threads_.emplace_back([this, arena] { worker(arena); });
    }
}

void ScanSession::worker(Arena* arena) {
    std::vector<Work> found;
    LocalStats ls;
    unsigned counter = 0;
    for (;;) {
        Work w;
        {
            std::unique_lock lock(queueMutex_);
            queueCv_.wait(lock, [&] { return !queue_.empty() || pending_ == 0 || cancel_.load(); });
            if (cancel_.load() || (queue_.empty() && pending_ == 0)) break;
            // LIFO keeps the walk mostly depth-first, which keeps the queue short.
            w = std::move(queue_.back());
            queue_.pop_back();
        }
        if ((++counter & 63) == 1) {
            std::unique_lock lock(curMutex_, std::try_to_lock);
            if (lock.owns_lock()) current_ = w.path;
        }
        found.clear();
        scanDirectory(w, *arena, found, ls);
        ls.flush(stats_);
        bool finished = false;
        {
            std::lock_guard lock(queueMutex_);
            for (auto& f : found) queue_.push_back(std::move(f));
            pending_ += found.size();
            pending_ -= 1;
            finished = pending_ == 0;
        }
        if (finished || found.size() > 1) queueCv_.notify_all();
        else if (!found.empty()) queueCv_.notify_one();
    }
    // Only the last worker out marks the scan done: after a cancel the others may still be writing.
    if (liveWorkers_.fetch_sub(1) == 1) {
        std::lock_guard lock(curMutex_);
        finished_ = std::chrono::steady_clock::now();
        current_.clear();
        done_.store(true, std::memory_order_release);
    }
}

void ScanSession::scanDirectory(const Work& w, Arena& arena, std::vector<Work>& out, LocalStats& ls) {
    int fd = open(w.path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        w.dir->flags |= kError;
        ++ls.errors;
        return;
    }
    // A mount point reports its parent's device in the listing; only the opened folder tells the truth.
    struct stat st {};
    if (w.dir != tree_.root() && fstat(fd, &st) == 0 && !allowedDevice(static_cast<int32_t>(st.st_dev))) {
        w.dir->flags |= kOtherDevice;
        close(fd);
        return;
    }

    thread_local std::unique_ptr<char[]> buffer(new char[kBulkBufferSize]);

    attrlist al{};
    al.bitmapcount = ATTR_BIT_MAP_COUNT;
    al.commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_NAME | ATTR_CMN_ERROR | ATTR_CMN_DEVID | ATTR_CMN_OBJTYPE |
                    ATTR_CMN_MODTIME | ATTR_CMN_FLAGS | ATTR_CMN_FILEID;
    al.fileattr = ATTR_FILE_LINKCOUNT | ATTR_FILE_TOTALSIZE | ATTR_FILE_ALLOCSIZE;
    al.forkattr = ATTR_CMNEXT_EXT_FLAGS;

    Node* head = nullptr;
    Node* tail = nullptr;
    uint64_t sumSize = 0, sumLogical = 0;
    uint32_t sumFiles = 0;

    for (;;) {
        int count = getattrlistbulk(fd, &al, buffer.get(), kBulkBufferSize, FSOPT_ATTR_CMN_EXTENDED);
        if (count <= 0) {
            if (count < 0) {
                w.dir->flags |= kError;
                ++ls.errors;
            }
            break;
        }
        char* entry = buffer.get();
        for (int i = 0; i < count; ++i) {
            char* p = entry;
            uint32_t length = readField<uint32_t>(p);
            entry += length;

            attribute_set_t ret = readField<attribute_set_t>(p);
            uint32_t err = 0;
            if (ret.commonattr & ATTR_CMN_ERROR) err = readField<uint32_t>(p);

            std::string_view name;
            if (ret.commonattr & ATTR_CMN_NAME) {
                char* refStart = p;
                attrreference_t ref = readField<attrreference_t>(p);
                const char* s = refStart + ref.attr_dataoffset;
                size_t n = ref.attr_length ? ref.attr_length - 1 : 0;  // length includes the NUL
                name = std::string_view(s, strnlen(s, n));
            }
            int32_t dev = 0;
            if (ret.commonattr & ATTR_CMN_DEVID) dev = readField<int32_t>(p);
            uint32_t objtype = VNON;
            if (ret.commonattr & ATTR_CMN_OBJTYPE) objtype = readField<uint32_t>(p);
            uint32_t mtime = 0;
            if (ret.commonattr & ATTR_CMN_MODTIME) {
                struct timespec ts = readField<struct timespec>(p);
                mtime = ts.tv_sec > 0 ? static_cast<uint32_t>(ts.tv_sec) : 0;
            }
            uint32_t bsdFlags = 0;
            if (ret.commonattr & ATTR_CMN_FLAGS) bsdFlags = readField<uint32_t>(p);
            uint64_t fileId = 0;
            if (ret.commonattr & ATTR_CMN_FILEID) fileId = readField<uint64_t>(p);
            uint32_t linkCount = 1;
            if (ret.fileattr & ATTR_FILE_LINKCOUNT) linkCount = readField<uint32_t>(p);
            uint64_t totalSize = 0, allocSize = 0;
            if (ret.fileattr & ATTR_FILE_TOTALSIZE) totalSize = static_cast<uint64_t>(readField<off_t>(p));
            if (ret.fileattr & ATTR_FILE_ALLOCSIZE) allocSize = static_cast<uint64_t>(readField<off_t>(p));
            uint64_t extFlags = 0;
            if (ret.forkattr & ATTR_CMNEXT_EXT_FLAGS) extFlags = readField<uint64_t>(p);

            if (name.empty()) continue;

            Node* n = arena.newNode();
            n->name = arena.copyName(name);
            n->parent = w.dir;
            n->mtime = mtime;
            if (err) {
                n->flags |= kError;
                ++ls.errors;
            }

            if (objtype == VDIR) {
                n->flags |= kDir;
                if (isPackageName(name)) n->flags |= kPackage;
                ++ls.dirs;
                if (!err) {
                    std::string childPath = joinPath(w.path, name);
                    if (!allowedDevice(dev)) n->flags |= kOtherDevice;
                    else if (!skipPath_.empty() && childPath == skipPath_) n->flags |= kOtherDevice;
                    else out.push_back({n, std::move(childPath)});
                }
            } else {
                if (objtype == VLNK) n->flags |= kSymlink;
                n->category = categoryForName(name);
                if (bsdFlags & SF_DATALESS) n->flags |= kDataless;
                if (extFlags & EF_SHARES_ALL_BLOCKS) {
                    n->flags |= kCloneShared;
                    ++ls.clones;
                }
                bool counted = true;
                if (linkCount > 1 && objtype == VREG) {
                    counted = countHardlink(dev, fileId);
                    if (!counted) {
                        n->flags |= kHardlinkDup;
                        ++ls.hardlinks;
                    }
                }
                if (counted) {
                    n->size.store(allocSize, std::memory_order_relaxed);
                    n->logical.store(totalSize, std::memory_order_relaxed);
                    sumSize += allocSize;
                    sumLogical += totalSize;
                    ls.bytes += allocSize;
                    ls.cat[static_cast<size_t>(n->category)] += allocSize;
                }
                n->files.store(1, std::memory_order_relaxed);
                ++sumFiles;
                ++ls.files;
            }

            if (tail) tail->next = n;
            else head = n;
            tail = n;
        }
        if (cancel_.load(std::memory_order_relaxed)) break;
    }
    close(fd);

    if (head) w.dir->firstChild.store(head, std::memory_order_release);
    if (sumSize || sumLogical || sumFiles) {
        for (Node* p = w.dir; p; p = p->parent) {
            p->size.fetch_add(sumSize, std::memory_order_relaxed);
            p->logical.fetch_add(sumLogical, std::memory_order_relaxed);
            p->files.fetch_add(sumFiles, std::memory_order_relaxed);
        }
    }
}

std::unique_ptr<ScanSession> scanBlocking(const std::string& root, int threads) {
    auto s = std::make_unique<ScanSession>(ScanOptions{root, threads, false});
    s->start();
    s->wait();
    return s;
}

}  // namespace fsz
