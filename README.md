# Diskus

A fast disk usage analyser and cleanup helper for macOS, in the spirit of Folder Size, written in C++ with a
skeuomorphic UI (brushed metal, linen, stitched leather, glossy aqua controls).

## What it does

- **Explorer**: folder table with live sizes while the scan runs, next to a cushion-shaded treemap. Click,
  zoom, back/forward, keyboard navigation, search across the whole scan.
- **Big & old files**: largest files, filtered by minimum size, how long they were untouched, and type.
- **What grew?**: every full scan saves folder sizes; the next scan lists the folders that best explain the
  change (a parent is only listed if no single child explains 70% of it).
- **Cleanup suggestions**: 30+ known places that grow on a Mac (Xcode DerivedData, simulator caches, npm/pip/
  brew/cargo caches, Hugging Face / Ollama models, Docker, iOS backups, old installers in Downloads ...), each
  with a safety level and, where it exists, the better command (`brew cleanup`, `docker system prune`).
  Time Machine local snapshots are reported too.
- **Project junk**: `node_modules`, Rust `target`, `.venv`, `Pods`, Gradle/CMake/Zig build trees, `.next` and
  more, only when the project marker is there (`package.json`, `Cargo.toml` ...), with the project's last
  change so stale projects stand out.
- **Duplicates**: size, then first 64 KB, then full XXH3-128. APFS clones are detected and marked: deleting a
  clone frees nothing.
- **Cleanup basket**: collect from any view, review, move to Trash in one go. Protected system and top-level
  user folders are refused.

## How it is fast

- `getattrlistbulk(2)`: names, types, sizes and dates for a whole batch of entries in one syscall, no
  `stat()` per file.
- A work-sharing thread pool walks folders in parallel; each worker owns an arena, so there is no allocation
  lock. Sizes propagate up the tree with atomics, so the UI shows running totals.
- Counts allocated bytes and each hardlinked inode once, like `du`. On `/` it skips
  `/System/Volumes/Data`, which is the same data reached via firmlinks.
- The window only draws while something changes; an idle Diskus uses no CPU.

On a 1.27M-file folder: Diskus 6-9 s, `du -sk` 43-47 s, identical totals.

## Build

```
brew install cmake ninja
cmake -S . -B build -G Ninja
cmake --build build
./build/fsz-tests
open build/Diskus.app
```

Give Diskus Full Disk Access (System Settings > Privacy & Security) to count Mail, Safari and Messages data.

CLI: `./build/fsz-cli scan|junk|big|dups|rules|changes <path>`.

Third-party: Dear ImGui (MIT), xxHash (BSD-2), vendored under `third_party/`.
