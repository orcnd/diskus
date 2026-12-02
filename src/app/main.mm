// Cocoa + Metal host for the ImGui UI. Draws only while something changes: input, a running scan or an
// animation. An idle window costs no CPU.
#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#import <ImageIO/ImageIO.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "imgui.h"
#include "imgui_impl_metal.h"
#include "imgui_impl_osx.h"
#include "platform/mac.h"
#include "ui.h"

static id<MTLDevice> g_device;
static NSMutableArray<id<MTLTexture>>* g_textures;
static MTKView* g_view;
static CFTimeInterval g_lastActivity = 0;

// Automated screenshot: DISKUS_SNAPSHOT=/path.png writes the first settled frame and quits.
static NSString* g_snapshotPath;
static NSString* g_snapshotView;
static CFTimeInterval g_settledSince = 0;
static int g_frames = 0;

static void writeSnapshot(id<MTLTexture> src, id<MTLCommandQueue> queue) {
    NSUInteger w = src.width, h = src.height;
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:src.pixelFormat width:w height:h mipmapped:NO];
    d.storageMode = MTLStorageModeShared;
    id<MTLTexture> copy = [src.device newTextureWithDescriptor:d];
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
    [blit copyFromTexture:src toTexture:copy];
    [blit endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    NSMutableData* data = [NSMutableData dataWithLength:w * h * 4];
    [copy getBytes:data.mutableBytes bytesPerRow:w * 4 fromRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0];
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef ctx = CGBitmapContextCreate(data.mutableBytes, w, h, 8, w * 4, cs,
                                             kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGImageRef img = CGBitmapContextCreateImage(ctx);
    CGImageDestinationRef dest = CGImageDestinationCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:g_snapshotPath],
                                                                 (__bridge CFStringRef)UTTypePNG.identifier, 1, nil);
    CGImageDestinationAddImage(dest, img, nil);
    CGImageDestinationFinalize(dest);
    CFRelease(dest);
    CGImageRelease(img);
    CGContextRelease(ctx);
    CGColorSpaceRelease(cs);
}

static void wake() {
    g_lastActivity = CACurrentMediaTime();
    if (g_view.paused) g_view.paused = NO;
}

namespace plat {

uint64_t createTexture(const uint8_t* rgba, int width, int height) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                                                                 width:(NSUInteger)width
                                                                                height:(NSUInteger)height
                                                                             mipmapped:NO];
    d.usage = MTLTextureUsageShaderRead;
    d.storageMode = MTLStorageModeShared;
    id<MTLTexture> tex = [g_device newTextureWithDescriptor:d];
    [tex replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)width, (NSUInteger)height)
           mipmapLevel:0
             withBytes:rgba
           bytesPerRow:(NSUInteger)width * 4];
    [g_textures addObject:tex];  // keeps it alive
    return (uint64_t)(intptr_t)(__bridge void*)tex;
}

void requestRedraw() {
    dispatch_async(dispatch_get_main_queue(), ^{ wake(); });
}

}  // namespace plat

// ---------------------------------------------------------------------------------------------

@interface DiskusView : MTKView
@end

@implementation DiskusView
- (instancetype)initWithFrame:(CGRect)frame device:(id<MTLDevice>)device {
    if ((self = [super initWithFrame:frame device:device])) {
        [self registerForDraggedTypes:@[ NSPasteboardTypeFileURL ]];
    }
    return self;
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)sender {
    wake();
    return NSDragOperationCopy;
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)sender {
    NSArray<NSURL*>* urls = [sender.draggingPasteboard readObjectsForClasses:@[ [NSURL class] ]
                                                                     options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    for (NSURL* u in urls) {
        BOOL isDir = NO;
        if ([[NSFileManager defaultManager] fileExistsAtPath:u.path isDirectory:&isDir] && isDir) {
            app::instance().scanPath(u.path.UTF8String);
            wake();
            return YES;
        }
    }
    return NO;
}
- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }
@end

// ---------------------------------------------------------------------------------------------

@interface ViewController : NSViewController <MTKViewDelegate, NSWindowDelegate>
@property(nonatomic, strong) id<MTLCommandQueue> queue;
@end

@implementation ViewController

- (void)loadView {
    g_device = MTLCreateSystemDefaultDevice();
    if (!g_device) {
        NSLog(@"Metal desteklenmiyor");
        abort();
    }
    g_textures = [NSMutableArray array];
    DiskusView* v = [[DiskusView alloc] initWithFrame:CGRectMake(0, 0, 1320, 840) device:g_device];
    v.delegate = self;
    v.colorPixelFormat = MTLPixelFormatBGRA8Unorm;
    v.clearColor = MTLClearColorMake(0.2, 0.2, 0.22, 1);
    v.preferredFramesPerSecond = 60;
    NSDictionary* env = NSProcessInfo.processInfo.environment;
    g_snapshotPath = env[@"DISKUS_SNAPSHOT"];
    g_snapshotView = env[@"DISKUS_VIEW"];
    if (g_snapshotPath) v.framebufferOnly = NO;
    g_view = v;
    self.view = v;
    self.queue = [g_device newCommandQueue];

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    ImGui_ImplMetal_Init(g_device);
    ImGui_ImplOSX_Init(v);
    app::instance().init();

    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskAny
                                          handler:^NSEvent*(NSEvent* e) {
                                              wake();
                                              return e;
                                          }];
}

- (void)viewWillAppear {
    [super viewWillAppear];
    self.view.window.delegate = self;
}

- (void)drawInMTKView:(MTKView*)view {
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)view.bounds.size.width, (float)view.bounds.size.height);
    CGFloat scale = view.window.screen.backingScaleFactor ?: NSScreen.mainScreen.backingScaleFactor;
    io.DisplayFramebufferScale = ImVec2((float)scale, (float)scale);

    id<MTLCommandBuffer> cb = [self.queue commandBuffer];
    MTLRenderPassDescriptor* rp = view.currentRenderPassDescriptor;
    if (!rp) {
        [cb commit];
        return;
    }
    ImGui_ImplMetal_NewFrame(rp);
    ImGui_ImplOSX_NewFrame(view);
    ImGui::NewFrame();
    app::instance().frame();
    ImGui::Render();

    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
    ImGui_ImplMetal_RenderDrawData(ImGui::GetDrawData(), cb, enc);
    [enc endEncoding];
    if (g_snapshotPath) {
        ++g_frames;
        if (g_frames == 5 && g_snapshotView) app::instance().debugSetView(g_snapshotView.UTF8String);
        if (g_frames > 6 && g_snapshotView) app::instance().debugSetView(g_snapshotView.UTF8String);
        bool settled = g_frames > 10 && !app::instance().busy();
        CFTimeInterval t = CACurrentMediaTime();
        if (!settled) g_settledSince = 0;
        else if (g_settledSince == 0) g_settledSince = t;
        if (settled && t - g_settledSince > 1.5) {
            id<MTLTexture> tex = view.currentDrawable.texture;
            [cb commit];
            [cb waitUntilCompleted];
            writeSnapshot(tex, self.queue);
            exit(0);
        }
        g_lastActivity = t;  // keep drawing until the snapshot is taken
    }
    [cb presentDrawable:view.currentDrawable];
    [cb commit];

    // Pause when idle; any event or worker callback wakes the view again.
    if (!app::instance().wantsAnimation() && CACurrentMediaTime() - g_lastActivity > 0.6) view.paused = YES;
}

- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size {
    wake();
}

- (void)windowWillClose:(NSNotification*)notification {
    ImGui_ImplMetal_Shutdown();
    ImGui_ImplOSX_Shutdown();
    ImGui::DestroyContext();
}

- (void)windowDidBecomeKey:(NSNotification*)notification { wake(); }
- (void)windowDidResize:(NSNotification*)notification { wake(); }

@end

// ---------------------------------------------------------------------------------------------

@interface AppDelegate : NSObject <NSApplicationDelegate>
@property(nonatomic, strong) NSWindow* window;
@end

@implementation AppDelegate

- (void)applicationDidFinishLaunching:(NSNotification*)n {
    NSMenu* bar = [[NSMenu alloc] init];
    NSMenuItem* appItem = [[NSMenuItem alloc] init];
    NSMenu* appMenu = [[NSMenu alloc] initWithTitle:@"Diskus"];
    [appMenu addItemWithTitle:@"Diskus Hakkında" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [appMenu addItem:[NSMenuItem separatorItem]];
    [appMenu addItemWithTitle:@"Diskus'u Gizle" action:@selector(hide:) keyEquivalent:@"h"];
    [appMenu addItemWithTitle:@"Diskus'tan Çık" action:@selector(terminate:) keyEquivalent:@"q"];
    appItem.submenu = appMenu;
    [bar addItem:appItem];
    NSMenuItem* winItem = [[NSMenuItem alloc] init];
    NSMenu* winMenu = [[NSMenu alloc] initWithTitle:@"Pencere"];
    [winMenu addItemWithTitle:@"Küçült" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [winMenu addItemWithTitle:@"Kapat" action:@selector(performClose:) keyEquivalent:@"w"];
    [winMenu addItemWithTitle:@"Tam Ekran" action:@selector(toggleFullScreen:) keyEquivalent:@"f"].keyEquivalentModifierMask =
        NSEventModifierFlagCommand | NSEventModifierFlagControl;
    winItem.submenu = winMenu;
    [bar addItem:winItem];
    NSApp.mainMenu = bar;
    [NSApp activateIgnoringOtherApps:YES];

    // A folder passed on the command line (or via `open --args`) is scanned right away.
    NSArray<NSString*>* args = NSProcessInfo.processInfo.arguments;
    for (NSUInteger i = 1; i < args.count; ++i) {
        NSString* a = args[i];
        if ([a hasPrefix:@"-"]) { ++i; continue; }  // skip -NSDocumentRevisionsDebugMode YES and friends
        BOOL isDir = NO;
        if ([[NSFileManager defaultManager] fileExistsAtPath:a isDirectory:&isDir] && isDir) {
            app::instance().scanPath(a.UTF8String);
            break;
        }
    }
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender { return YES; }

- (instancetype)init {
    if ((self = [super init])) {
        ViewController* vc = [[ViewController alloc] initWithNibName:nil bundle:nil];
        NSWindowStyleMask mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable |
                                 NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskFullSizeContentView;
        self.window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1320, 840)
                                                  styleMask:mask
                                                    backing:NSBackingStoreBuffered
                                                      defer:NO];
        self.window.title = @"Diskus";
        self.window.titlebarAppearsTransparent = YES;
        self.window.titleVisibility = NSWindowTitleHidden;
        self.window.contentViewController = vc;
        self.window.contentMinSize = NSMakeSize(1080, 680);
        [self.window setContentSize:NSMakeSize(1320, 840)];
        self.window.frameAutosaveName = @"DiskusMain";
        [self.window center];
        [self.window makeKeyAndOrderFront:nil];
        wake();
    }
    return self;
}

@end

int main(int, const char**) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        AppDelegate* d = [[AppDelegate alloc] init];
        NSApp.delegate = d;
        [NSApp run];
    }
    return 0;
}
