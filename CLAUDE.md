# Diskus

macOS disk usage analyser and cleanup helper. C++20 core, Dear ImGui UI on Metal, one Objective-C++ file per
platform need. No Swift: use it only if a needed API exists nowhere else, and say so first.

```
src/core/      pure C++, no UI: scanner (getattrlistbulk, parallel), tree, treemap, cleanup rules,
               project junk, duplicates (xxHash), snapshots. Everything the UI shows comes from here.
src/app/       ImGui UI: main.mm (Cocoa window, Metal, idle pause, drag & drop, self-snapshot),
               skin.* (skeuomorphic drawing kit, procedural textures), ui.* (frame, toolbar, sidebar,
               basket), views.cpp (one function per view)
src/platform/  mac.h / mac.mm: Trash, Finder, volumes, Full Disk Access, NSOpenPanel
tools/         fsz-cli (benchmark, cross-check with du), make_icon.mm
tests/         core_tests.cpp (ctest)
third_party/   vendored imgui (1.93 WIP) and xxhash. Do not edit.
```

Build: `cmake -S . -B build -G Ninja && cmake --build build && ./build/fsz-tests`. App: `open build/Diskus.app`.

---

# Text & Typography

Never use the em dash or the en dash in any text: code comments, commit messages, UI copy, docs, replies.
Use a plain hyphen or a middle dot. UI copy is Turkish.

Hooks run `.claude/slop/slop_check.py` on every edit and commit message (comments in .cpp/.h/.mm count). Rewrite
the sentence plainly instead of swapping in a synonym. For a genuine false positive put `slop-ok` on that line.

---

# Verification

The core has unit tests because a wrong byte count is the worst bug a disk tool can have. The UI has none;
every UI change ends with a look at what the user will see:

1. `./build/fsz-tests` passes. For scanner changes also `./build/fsz-cli scan <dir>` and compare the
   `1K blocks` line with `du -sk <dir>`: they must match exactly.
2. `scripts/snapshot.sh <view> <dir> out.png` for each affected view, then read the PNG. Never capture the
   screen: other windows may be on top and are the user's business.
3. Read it for things that cannot all be true: a folder's size differing between the table, the treemap
   tooltip and the path bar; percentages that do not add up; category totals above the scan total; sizes in
   the cleanup summary that do not equal the sum of its cards; untranslated or English copy; clipped text.
4. Report every finding with where it is and why it is wrong. Fix it only after the user agrees.

---

# Never Do Without Explicit Confirmation

- Fix any bug: diagnose first, present file:line, cause and proposed fix; wait for approval.
- `git commit`: show the message and file list; wait. Push: never without being asked.
- Move anything of the user's to the Trash or delete it, including while testing the basket. Use a
  scratch folder you created.
- Widen `isProtectedPath` exceptions or let the basket accept a protected path.
- Change the scanner's counting rules (hardlinks once, allocated size, firmlink skip) without a test.

# Always Safe To Do

- Read the code, run the tests, the CLI and `scripts/snapshot.sh`.
- Scan any folder read-only.
