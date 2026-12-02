// The few things only Cocoa can do. Implemented in mac.mm; everything else stays in C++.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace plat {

struct Volume {
    std::string name;     // "Macintosh HD"
    std::string path;     // mount point
    uint64_t total = 0;
    uint64_t available = 0;           // free right now
    uint64_t availableImportant = 0;  // free + purgeable (what macOS shows as "available")
    bool internal = true;
    bool isRoot = false;
};

std::vector<Volume> volumes();
Volume volumeFor(const std::string& path);

bool moveToTrash(const std::string& path, std::string& error);
void revealInFinder(const std::string& path);
void openPath(const std::string& path);
void copyToClipboard(const std::string& text);
std::string chooseFolder();  // modal; empty on cancel

bool hasFullDiskAccess();
void openFullDiskAccessSettings();

std::string appSupportDir();   // ~/Library/Application Support/Diskus (created)
int localSnapshotCount();       // Time Machine local snapshots on the boot volume, -1 if unknown

// Uploads an RGBA8 image to the GPU and returns an ImGui texture id (an id<MTLTexture>). Provided by main.mm.
uint64_t createTexture(const uint8_t* rgba, int width, int height);

// Asks the window to draw a few more frames (called from worker threads too).
void requestRedraw();

}  // namespace plat
