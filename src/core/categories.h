#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "tree.h"

namespace fsz {

Category categoryForName(std::string_view name);
const char* categoryLabel(Category c);  // Turkish UI label

// Finder-style decimal units: 1 GB = 1000^3 bytes, matching Finder and Disk Utility.
std::string formatSize(uint64_t bytes);
std::string formatSignedSize(int64_t bytes);  // "+1.2 GB" / "-300 MB"
std::string formatCount(uint64_t n);          // 1.234.567
std::string formatAge(uint32_t mtime, int64_t now);  // "3 gün", "2 yıl"
std::string formatDate(uint32_t mtime);              // 2026-11-04

bool isPackageName(std::string_view name);

}  // namespace fsz
