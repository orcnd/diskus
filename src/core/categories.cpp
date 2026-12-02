#include "categories.h"

#include <array>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <unordered_map>

namespace fsz {

namespace {

std::string_view extensionOf(std::string_view name) {
    size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 == name.size()) return {};
    std::string_view ext = name.substr(dot + 1);
    return ext.size() <= 12 ? ext : std::string_view{};
}

const std::unordered_map<std::string, Category>& extensionTable() {
    static const std::unordered_map<std::string, Category> table = [] {
        std::unordered_map<std::string, Category> t;
        auto add = [&](Category c, std::initializer_list<const char*> exts) {
            for (const char* e : exts) t.emplace(e, c);
        };
        add(Category::Video, {"mp4", "mov", "m4v", "mkv", "avi", "wmv", "flv", "webm", "mpg", "mpeg", "3gp", "mts",
                              "m2ts", "braw", "r3d", "prores", "hevc"});
        add(Category::Audio, {"mp3", "m4a", "aac", "wav", "aif", "aiff", "flac", "ogg", "opus", "wma", "caf", "alac",
                              "logicx", "band", "mid"});
        add(Category::Image, {"jpg", "jpeg", "png", "gif", "heic", "heif", "tif", "tiff", "bmp", "webp", "raw", "cr2",
                              "cr3", "nef", "arw", "dng", "raf", "orf", "psd", "ai", "svg", "ico", "icns", "exr",
                              "blend", "fbx", "obj", "stl", "3mf", "usdz"});
        add(Category::Document, {"pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "key", "pages", "numbers", "txt",
                                 "rtf", "md", "csv", "epub", "odt", "ods", "odp", "tex"});
        add(Category::Archive, {"zip", "tar", "gz", "tgz", "bz2", "xz", "7z", "rar", "dmg", "pkg", "iso", "img",
                                "zst", "lz4", "sparseimage", "sparsebundle", "xip", "ipa", "apk"});
        add(Category::Code, {"c", "cc", "cpp", "h", "hpp", "m", "mm", "swift", "js", "mjs", "cjs", "ts", "tsx",
                             "jsx", "py", "rb", "go", "rs", "java", "kt", "php", "json", "yaml", "yml", "toml",
                             "html", "css", "scss", "sql", "sh", "zig", "o", "a", "so", "dylib", "pyc", "class",
                             "jar", "wasm", "map", "lock", "pch", "pcm", "gguf", "safetensors", "onnx", "pt",
                             "ckpt", "bin", "sqlite", "db", "parquet", "ibd", "frm", "myd", "wal", "pack", "idx", "rev", "pdb", "dsym", "tlog"});
        add(Category::App, {"app", "framework", "plugin", "appex", "kext", "bundle", "xpc"});
        add(Category::System, {"vmdk", "vdi", "qcow2", "raw", "vhd", "vhdx", "utm", "pvm", "sock", "plist", "log",
                               "asl", "tracev3", "diag", "ips", "crash", "spindump"});
        return t;
    }();
    return table;
}

}  // namespace

Category categoryForName(std::string_view name) {
    std::string_view ext = extensionOf(name);
    if (ext.empty()) return Category::Other;
    char buf[16];
    for (size_t i = 0; i < ext.size(); ++i) buf[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(ext[i])));
    auto& t = extensionTable();
    auto it = t.find(std::string(buf, ext.size()));
    return it == t.end() ? Category::Other : it->second;
}

const char* categoryLabel(Category c) {
    switch (c) {
        case Category::Video: return "Video";
        case Category::Audio: return "Ses";
        case Category::Image: return "Görsel";
        case Category::Document: return "Belge";
        case Category::Archive: return "Arşiv & Kurulum";
        case Category::Code: return "Geliştirici";
        case Category::App: return "Uygulama";
        case Category::System: return "Sistem & Sanal Disk";
        case Category::Cache: return "Önbellek";
        default: return "Diğer";
    }
}

bool isPackageName(std::string_view name) {
    std::string_view ext = extensionOf(name);
    static constexpr std::array<std::string_view, 16> pkgs = {
        "app", "bundle", "framework", "plugin", "appex", "kext", "xpc", "photoslibrary", "xcarchive",
        "musiclibrary", "tvlibrary", "fcpbundle", "logicx", "imovielibrary", "sparsebundle", "xcodeproj"};
    for (auto p : pkgs)
        if (ext == p) return true;
    return false;
}

std::string formatSize(uint64_t bytes) {
    static const char* units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1000.0 && u < 5) {
        v /= 1000.0;
        ++u;
    }
    char buf[32];
    if (u == 0) std::snprintf(buf, sizeof buf, "%llu B", static_cast<unsigned long long>(bytes));
    else if (v >= 100) std::snprintf(buf, sizeof buf, "%.0f %s", v, units[u]);
    else if (v >= 10) std::snprintf(buf, sizeof buf, "%.1f %s", v, units[u]);
    else std::snprintf(buf, sizeof buf, "%.2f %s", v, units[u]);
    return buf;
}

std::string formatSignedSize(int64_t bytes) {
    if (bytes == 0) return "0";
    uint64_t mag = bytes < 0 ? static_cast<uint64_t>(-(bytes + 1)) + 1 : static_cast<uint64_t>(bytes);
    return (bytes < 0 ? "-" : "+") + formatSize(mag);
}

std::string formatCount(uint64_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ".");
    return s;
}

std::string formatAge(uint32_t mtime, int64_t now) {
    if (mtime == 0) return "-";
    int64_t d = (now - static_cast<int64_t>(mtime)) / 86400;
    if (d < 1) return "bugün";
    if (d < 31) return std::to_string(d) + " gün";
    if (d < 365) return std::to_string(d / 30) + " ay";
    return std::to_string(d / 365) + " yıl";
}

std::string formatDate(uint32_t mtime) {
    if (mtime == 0) return "-";
    time_t t = static_cast<time_t>(mtime);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y-%m-%d", &tmv);
    return buf;
}

}  // namespace fsz
