#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "mac.h"

#include <sys/mount.h>
#include <unistd.h>

#include <cstdio>

namespace plat {

namespace {

NSString* ns(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }
std::string str(NSString* s) { return s ? std::string(s.UTF8String) : std::string(); }

Volume describe(NSURL* url) {
    Volume v;
    v.path = str(url.path);
    NSDictionary* vals = [url resourceValuesForKeys:@[
        NSURLVolumeLocalizedNameKey, NSURLVolumeTotalCapacityKey, NSURLVolumeAvailableCapacityKey,
        NSURLVolumeAvailableCapacityForImportantUsageKey, NSURLVolumeIsInternalKey, NSURLVolumeIsRootFileSystemKey
    ] error:nil];
    v.name = str(vals[NSURLVolumeLocalizedNameKey]);
    if (v.name.empty()) v.name = v.path;
    v.total = [vals[NSURLVolumeTotalCapacityKey] unsignedLongLongValue];
    v.available = [vals[NSURLVolumeAvailableCapacityKey] unsignedLongLongValue];
    v.availableImportant = [vals[NSURLVolumeAvailableCapacityForImportantUsageKey] unsignedLongLongValue];
    if (v.availableImportant < v.available) v.availableImportant = v.available;
    v.internal = [vals[NSURLVolumeIsInternalKey] boolValue];
    v.isRoot = [vals[NSURLVolumeIsRootFileSystemKey] boolValue];
    return v;
}

}  // namespace

std::vector<Volume> volumes() {
    std::vector<Volume> out;
    @autoreleasepool {
        NSArray<NSURL*>* urls = [[NSFileManager defaultManager]
            mountedVolumeURLsIncludingResourceValuesForKeys:@[ NSURLVolumeLocalizedNameKey ]
                                                    options:NSVolumeEnumerationSkipHiddenVolumes];
        for (NSURL* u in urls) {
            Volume v = describe(u);
            if (v.total == 0) continue;
            out.push_back(v);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Volume& a, const Volume& b) { return a.isRoot > b.isRoot; });
    return out;
}

Volume volumeFor(const std::string& path) {
    @autoreleasepool {
        NSURL* u = [NSURL fileURLWithPath:ns(path)];
        NSURL* vol = nil;
        [u getResourceValue:&vol forKey:NSURLVolumeURLKey error:nil];
        return describe(vol ?: [NSURL fileURLWithPath:@"/"]);
    }
}

bool moveToTrash(const std::string& path, std::string& error) {
    @autoreleasepool {
        NSError* err = nil;
        BOOL ok = [[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:ns(path)]
                                                resultingItemURL:nil
                                                           error:&err];
        if (!ok) error = str(err.localizedDescription);
        return ok;
    }
}

void revealInFinder(const std::string& path) {
    @autoreleasepool {
        [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ [NSURL fileURLWithPath:ns(path)] ]];
    }
}

void openPath(const std::string& path) {
    @autoreleasepool {
        [[NSWorkspace sharedWorkspace] openURL:[NSURL fileURLWithPath:ns(path)]];
    }
}

void copyToClipboard(const std::string& text) {
    @autoreleasepool {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        [pb clearContents];
        [pb setString:ns(text) forType:NSPasteboardTypeString];
    }
}

std::string chooseFolder() {
    @autoreleasepool {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        panel.canChooseDirectories = YES;
        panel.canChooseFiles = NO;
        panel.allowsMultipleSelection = NO;
        panel.prompt = @"Tara";
        panel.message = @"Taranacak klasörü seç";
        if ([panel runModal] == NSModalResponseOK) return str(panel.URL.path);
        return {};
    }
}

bool hasFullDiskAccess() {
    // TCC protects these; reading them works only with Full Disk Access.
    std::string home = str(NSHomeDirectory());
    for (const char* p : {"/Library/Safari", "/Library/Mail", "/Library/Messages"}) {
        std::string full = home + p;
        if (access(full.c_str(), F_OK) != 0) continue;
        NSError* err = nil;
        NSArray* items = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:ns(full) error:&err];
        return items != nil;
    }
    return true;  // nothing protected to test against
}

void openFullDiskAccessSettings() {
    @autoreleasepool {
        [[NSWorkspace sharedWorkspace]
            openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_AllFiles"]];
    }
}

std::string appSupportDir() {
    @autoreleasepool {
        NSURL* base = [[NSFileManager defaultManager] URLForDirectory:NSApplicationSupportDirectory
                                                             inDomain:NSUserDomainMask
                                                    appropriateForURL:nil
                                                               create:YES
                                                                error:nil];
        NSURL* dir = [base URLByAppendingPathComponent:@"Diskus" isDirectory:YES];
        [[NSFileManager defaultManager] createDirectoryAtURL:dir withIntermediateDirectories:YES attributes:nil error:nil];
        return str(dir.path);
    }
}

int localSnapshotCount() {
    FILE* f = popen("/usr/bin/tmutil listlocalsnapshots / 2>/dev/null", "r");
    if (!f) return -1;
    int n = 0;
    char line[512];
    while (fgets(line, sizeof line, f))
        if (strstr(line, "com.apple.TimeMachine")) ++n;
    int rc = pclose(f);
    return rc == 0 ? n : -1;
}

}  // namespace plat
