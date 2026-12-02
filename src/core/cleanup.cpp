#include "cleanup.h"

#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>

#include "scanner.h"

namespace fsz {

const char* safetyLabel(Safety s) {
    switch (s) {
        case Safety::Safe: return "Güvenli";
        case Safety::Review: return "Göz at";
        case Safety::Careful: return "Dikkat";
    }
    return "";
}

std::string homeDir() {
    if (const char* h = std::getenv("HOME"); h && *h) return h;
    if (passwd* pw = getpwuid(getuid())) return pw->pw_dir;
    return "/";
}

std::string expandHome(const std::string& p) {
    if (p.size() >= 1 && p[0] == '~') return homeDir() + p.substr(1);
    return p;
}

std::vector<CleanupRule> builtinRules() {
    std::vector<CleanupRule> r;
    auto add = [&](std::string id, std::string group, std::string title, std::string path, Safety s,
                   std::string desc, std::string hint = {}, std::vector<std::string> ext = {}, int age = 0) {
        r.push_back({std::move(id), std::move(group), std::move(title), std::move(path), std::move(desc), s,
                     std::move(ext), age, std::move(hint)});
    };

    const std::string xcode = "Xcode & Apple geliştirici";
    add("xcode-derived", xcode, "Xcode DerivedData", "~/Library/Developer/Xcode/DerivedData", Safety::Safe,
        "Derleme ara çıktıları. Xcode bir sonraki derlemede yeniden üretir.");
    add("xcode-device-support", xcode, "iOS DeviceSupport", "~/Library/Developer/Xcode/iOS DeviceSupport",
        Safety::Safe, "Bağladığın her iOS sürümü için sembol dosyaları. Cihaz tekrar bağlanınca iner.");
    add("xcode-watch-support", xcode, "watchOS DeviceSupport", "~/Library/Developer/Xcode/watchOS DeviceSupport",
        Safety::Safe, "Apple Watch için sembol dosyaları.");
    add("xcode-archives", xcode, "Xcode Archives", "~/Library/Developer/Xcode/Archives", Safety::Careful,
        "Yayınladığın sürümlerin arşivleri. Çökme raporlarını çözmek için dSYM gerekebilir.");
    add("sim-caches", xcode, "Simülatör önbellekleri", "~/Library/Developer/CoreSimulator/Caches", Safety::Safe,
        "Simülatörün dyld ve çalışma zamanı önbellekleri.");
    add("sim-devices", xcode, "Simülatör cihazları", "~/Library/Developer/CoreSimulator/Devices", Safety::Review,
        "Her simülatörün diski. Silmek yerine kullanılmayanları kaldır.", "xcrun simctl delete unavailable");

    const std::string pm = "Paket yöneticisi önbellekleri";
    add("npm", pm, "npm önbelleği", "~/.npm/_cacache", Safety::Safe, "İndirilen npm paketleri.", "npm cache clean --force");
    add("yarn", pm, "Yarn önbelleği", "~/Library/Caches/Yarn", Safety::Safe, "Yarn paket önbelleği.", "yarn cache clean");
    add("pnpm", pm, "pnpm deposu", "~/Library/pnpm/store", Safety::Review,
        "pnpm'in ortak paket deposu. Projeler buraya bağlantı verir.", "pnpm store prune");
    add("bun", pm, "Bun önbelleği", "~/.bun/install/cache", Safety::Safe, "Bun paket önbelleği.", "bun pm cache rm");
    add("pip", pm, "pip önbelleği", "~/Library/Caches/pip", Safety::Safe, "İndirilen Python paketleri.", "pip cache purge");
    add("uv", pm, "uv önbelleği", "~/.cache/uv", Safety::Safe, "uv Python paket önbelleği.", "uv cache clean");
    add("brew", pm, "Homebrew indirmeleri", "~/Library/Caches/Homebrew", Safety::Safe,
        "Kurulumdan sonra kalan şişe ve kaynak arşivleri.", "brew cleanup --prune=all");
    add("cargo", pm, "Cargo registry", "~/.cargo/registry", Safety::Safe, "İndirilen Rust crate'leri.");
    add("go-mod", pm, "Go modülleri", "~/go/pkg/mod", Safety::Safe, "İndirilen Go modülleri.", "go clean -modcache");
    add("gradle", pm, "Gradle önbelleği", "~/.gradle/caches", Safety::Safe, "Gradle bağımlılık ve derleme önbelleği.");
    add("maven", pm, "Maven deposu", "~/.m2/repository", Safety::Review, "İndirilen Java kütüphaneleri.");
    add("cocoapods", pm, "CocoaPods önbelleği", "~/Library/Caches/CocoaPods", Safety::Safe, "Pod indirmeleri.");
    add("composer", pm, "Composer önbelleği", "~/Library/Caches/composer", Safety::Safe, "PHP paket önbelleği.",
        "composer clear-cache");

    const std::string ai = "Yapay zeka modelleri & sanal makineler";
    add("hf", ai, "Hugging Face modelleri", "~/.cache/huggingface", Safety::Careful,
        "İndirilmiş modeller ve veri setleri. Yeniden indirmek uzun sürebilir.");
    add("ollama", ai, "Ollama modelleri", "~/.ollama/models", Safety::Careful,
        "Yerel LLM modelleri.", "ollama list / ollama rm <model>");
    add("lmstudio", ai, "LM Studio modelleri", "~/.lmstudio/models", Safety::Careful, "Yerel LLM modelleri.");
    add("docker", ai, "Docker disk imajı", "~/Library/Containers/com.docker.docker/Data/vms", Safety::Careful,
        "Docker'ın tüm imaj ve konteynerleri bu sanal diskte. Dosyayı silme, Docker'dan temizle.",
        "docker system prune -a --volumes");
    add("orbstack", ai, "OrbStack verisi", "~/Library/Group Containers/HUAQ24HBR6.dev.orbstack/data", Safety::Careful,
        "OrbStack konteyner ve makineleri.", "orb prune");
    r[r.size() - 1].allowBasket = false;
    r[r.size() - 2].allowBasket = false;

    const std::string sys = "Sistem & kullanıcı";
    add("trash", sys, "Çöp Kutusu", "~/.Trash", Safety::Safe, "Çöpteki dosyalar hâlâ yer kaplıyor.",
        "Finder > Çöpü Boşalt");
    add("user-caches", sys, "Uygulama önbellekleri", "~/Library/Caches", Safety::Safe,
        "Uygulamaların geçici dosyaları. Uygulamalar kapalıyken temizlemek en iyisi.");
    add("user-logs", sys, "Günlük dosyaları", "~/Library/Logs", Safety::Safe, "Uygulama günlükleri ve çökme raporları.");
    add("ios-backups", sys, "iPhone / iPad yedekleri", "~/Library/Application Support/MobileSync/Backup",
        Safety::Careful, "Cihaz yedekleri. Hangisinin güncel olduğunu Finder > cihaz > Yedekleri Yönet'ten kontrol et.");
    add("ios-updates", sys, "iOS yazılım güncellemeleri", "~/Library/iTunes/iPhone Software Updates", Safety::Safe,
        "İndirilmiş eski iOS kurulum dosyaları.");
    add("mail-downloads", sys, "Mail ekleri", "~/Library/Containers/com.apple.mail/Data/Library/Mail Downloads",
        Safety::Safe, "Mail'de açtığın eklerin kopyaları.");
    add("old-installers", sys, "İndirilenler: eski kurulum dosyaları", "~/Downloads", Safety::Review,
        "30 günden eski .dmg, .pkg, .zip ve benzeri dosyalar. Kurulum bittiyse gereksiz.", {},
        {"dmg", "pkg", "zip", "xip", "iso", "tar", "gz", "tgz", "rar", "7z", "mpkg"}, 30);
    add("old-downloads", sys, "İndirilenler: 6 aydır dokunulmayanlar", "~/Downloads", Safety::Review,
        "180 günden uzun süredir değişmemiş her şey.", {}, {}, 180);
    return r;
}

bool isProtectedPath(const std::string& p) {
    if (p.empty() || p[0] != '/') return true;
    std::string s = p;
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    static const char* exact[] = {"/", "/System", "/Library", "/Applications", "/Users", "/usr", "/bin", "/sbin",
                                  "/private", "/etc", "/var", "/opt", "/Volumes", "/cores", "/dev",
                                  "/opt/homebrew", "/tmp", "/private/tmp"};
    for (const char* e : exact)
        if (s == e) return true;
    // /private/var holds per-user temp and cache folders (/private/var/folders) that running apps need.
    static const char* prefixes[] = {"/System/", "/usr/", "/bin/", "/sbin/", "/dev/",
                                     "/private/var/", "/var/", "/private/etc/", "/etc/"};
    for (const char* pre : prefixes)
        if (s.rfind(pre, 0) == 0 && s.rfind("/usr/local/", 0) != 0) return true;
    std::string home = homeDir();
    while (home.size() > 1 && home.back() == '/') home.pop_back();
    if (s == home) return true;
    static const char* homeTop[] = {"Library", "Documents", "Desktop", "Downloads", "Pictures", "Movies", "Music",
                                    "Applications", "Public", "Library/Application Support", "Library/Containers",
                                    "Library/Group Containers", "Library/Preferences", "Library/Keychains",
                                    "Library/Mail", "Library/Messages", "Library/Mobile Documents"};
    for (const char* t : homeTop)
        if (s == home + "/" + t) return true;
    if (s.rfind(home + "/Library/Keychains/", 0) == 0) return true;
    return false;
}

CleanupScan::CleanupScan(std::vector<CleanupRule> rules) : rules_(std::move(rules)) {}

CleanupScan::~CleanupScan() {
    cancel_.store(true);
    if (thread_.joinable()) thread_.join();
}

void CleanupScan::start() { thread_ = std::thread([this] { run(); }); }

std::vector<CleanupResult> CleanupScan::results() const {
    std::lock_guard lock(mutex_);
    return results_;
}

namespace {

bool hasExtension(const char* name, const std::vector<std::string>& exts) {
    if (exts.empty()) return true;
    std::string n = name;
    for (auto& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const auto& e : exts) {
        if (n.size() > e.size() + 1 && n.compare(n.size() - e.size(), e.size(), e) == 0 &&
            n[n.size() - e.size() - 1] == '.')
            return true;
    }
    return false;
}

// Newest modification anywhere inside: a folder's own date only changes when its direct entries do.
uint32_t newestMtime(const Node* n) {
    uint32_t m = n->mtime;
    std::vector<const Node*> stack{n};
    while (!stack.empty()) {
        const Node* x = stack.back();
        stack.pop_back();
        for (const Node* c = x->children(); c; c = c->next) {
            m = std::max(m, c->mtime);
            if (c->isDir()) stack.push_back(c);
        }
    }
    return m;
}

bool sameOrUnder(const std::string& path, const std::string& base) {
    return path == base || (path.size() > base.size() && path.compare(0, base.size(), base) == 0 && path[base.size()] == '/');
}

}  // namespace

void CleanupScan::run() {
    int64_t now = static_cast<int64_t>(std::time(nullptr));
    // Paths an earlier rule already counts. ~/Library/Caches holds the Yarn, pip and Homebrew caches, and two
    // rules look at ~/Downloads: each byte is counted under the first rule that names it.
    std::vector<std::string> claimed;
    for (const auto& rule : rules_) {
        if (cancel_.load()) break;
        CleanupResult res;
        res.rule = rule;
        res.resolvedPath = expandHome(rule.path);
        struct stat st {};
        res.exists = stat(res.resolvedPath.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
        if (res.exists) {
            auto scan = scanBlocking(res.resolvedPath, 4);
            Node* root = scan->tree().root();
            for (Node* c = root->children(); c; c = c->next) {
                if (!hasExtension(c->name, rule.extensions)) continue;
                uint32_t mtime = c->isDir() ? newestMtime(c) : c->mtime;
                if (rule.minAgeDays > 0 && mtime && now - mtime < int64_t(rule.minAgeDays) * 86400) continue;
                std::string path = scan->tree().pathOf(c);
                bool taken = false;
                for (const auto& cl : claimed)
                    if (sameOrUnder(path, cl)) { taken = true; break; }
                if (taken) continue;
                uint64_t sz = c->size.load();
                for (const auto& cl : claimed)  // another rule's folder inside this item
                    if (sameOrUnder(cl, path) && cl != path)
                        if (const Node* inner = scan->tree().find(cl)) sz -= std::min(sz, inner->size.load());
                if (sz == 0) continue;
                res.items.push_back({path, sz, mtime});
                res.total += sz;
            }
            if (rule.extensions.empty() && rule.minAgeDays == 0) claimed.push_back(res.resolvedPath);
            else
                for (const auto& it : res.items) claimed.push_back(it.path);
            std::sort(res.items.begin(), res.items.end(),
                      [](const CleanupItem& a, const CleanupItem& b) { return a.size > b.size; });
        }
        {
            std::lock_guard lock(mutex_);
            results_.push_back(std::move(res));
        }
        progress_.fetch_add(1);
    }
    done_.store(true);
}

}  // namespace fsz
