// AppKit and Metal for the viewer: see Cocoa.hpp. Compiled with ARC.
#include "Cocoa.hpp"

#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <dlfcn.h>
#include <mutex>

namespace scanforge::viewer::cocoa {

void transparent(void* webView) {
    NSView* view = (__bridge NSView*)webView;
    @try {
        [view setValue:@NO forKey:@"drawsBackground"];
    } @catch (NSException*) {
        // A system without the key leaves the view opaque: the overlay is then refused, with the measure.
    }
}

void dress(void* handle) {
    NSWindow* window = (__bridge NSWindow*)handle;
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    window.collectionBehavior |= NSWindowCollectionBehaviorFullScreenPrimary;
    window.backgroundColor = NSColor.blackColor;
    window.minSize = NSMakeSize(640, 420);
    if (NSApp.mainMenu) return;

    NSMenu* bar = [NSMenu new];
    const auto menu = [&](NSString* title) {
        NSMenuItem* item = [bar addItemWithTitle:title action:nil keyEquivalent:@""];
        item.submenu = [[NSMenu alloc] initWithTitle:title];
        return item.submenu;
    };
    NSMenu* application = menu(@"ScanForge");
    [application addItemWithTitle:@"Hide ScanForge" action:@selector(hide:) keyEquivalent:@"h"];
    [application addItemWithTitle:@"Hide Others" action:@selector(hideOtherApplications:) keyEquivalent:@"h"].keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagOption;
    [application addItem:[NSMenuItem separatorItem]];
    // Closing the window is what ends the program in order: the engine returns what it borrowed first.
    [application addItemWithTitle:@"Quit ScanForge" action:@selector(performClose:) keyEquivalent:@"q"];
    NSMenu* edit = menu(@"Edit");
    [edit addItemWithTitle:@"Undo" action:@selector(undo:) keyEquivalent:@"z"];
    [edit addItemWithTitle:@"Redo" action:@selector(redo:) keyEquivalent:@"Z"];
    [edit addItem:[NSMenuItem separatorItem]];
    [edit addItemWithTitle:@"Cut" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"Copy" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Paste" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"Select All" action:@selector(selectAll:) keyEquivalent:@"a"];
    NSMenu* windows = menu(@"Window");
    [windows addItemWithTitle:@"Minimize" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [windows addItemWithTitle:@"Enter Full Screen" action:@selector(toggleFullScreen:) keyEquivalent:@"f"].keyEquivalentModifierMask = NSEventModifierFlagCommand | NSEventModifierFlagControl;
    [windows addItemWithTitle:@"Close" action:@selector(performClose:) keyEquivalent:@"w"];
    NSApp.mainMenu = bar;
    NSApp.windowsMenu = windows;
}

void opacity(void* window, double value) { ((__bridge NSWindow*)window).alphaValue = value; }

void fullscreen(void* handle, bool on) {
    NSWindow* window = (__bridge NSWindow*)handle;
    if (((window.styleMask & NSWindowStyleMaskFullScreen) != 0) != on) [window toggleFullScreen:nil];
}

std::expected<void, std::string> show(void* layerHandle, void* bufferHandle, std::uint32_t width, std::uint32_t height) {
    @autoreleasepool {
        CAMetalLayer* layer = (__bridge CAMetalLayer*)layerHandle;
        id<MTLBuffer> buffer = (__bridge id<MTLBuffer>)bufferHandle;
        // One thread draws; the queue is that of the device the image is on.
        static id<MTLCommandQueue> queue;
        static void* dressed = nullptr;
        if (!queue || queue.device != buffer.device) queue = [buffer.device newCommandQueue];
        if (layer.device.registryID != buffer.device.registryID) return std::unexpected("the window and the engine are on two different cards");
        if (dressed != layerHandle) {  // the colours of the scene are sRGB, whatever the screen
            dressed = layerHandle;
            if (CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB)) {
                layer.colorspace = space;
                CGColorSpaceRelease(space);
            }
        }
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        if (!drawable) return std::unexpected("the window gave no image to draw into");
        id<MTLTexture> target = drawable.texture;
        // A resize may be a frame ahead of the engine, or behind it.
        const NSUInteger columns = std::min<NSUInteger>(width, target.width), rows = std::min<NSUInteger>(height, target.height);
        id<MTLCommandBuffer> commands = [queue commandBuffer];
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        [blit copyFromBuffer:buffer sourceOffset:0 sourceBytesPerRow:NSUInteger{width} * 4 sourceBytesPerImage:NSUInteger{width} * 4 * height sourceSize:MTLSizeMake(columns, rows, 1)
                   toTexture:target destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
        [blit endEncoding];
        [commands presentDrawable:drawable];
        [commands commit];
        [commands waitUntilCompleted];  // the window has its layer back only after the last command that uses it
        if (commands.status == MTLCommandBufferStatusError) return std::unexpected(std::string("Metal refused the image: ") + (commands.error.localizedDescription.UTF8String ?: "no reason given"));
        return {};
    }
}

void mouse(void* handle, int step, double x, double y) {
    NSWindow* window = (__bridge NSWindow*)handle;
    static NSInteger number = 0;
    const NSEventType type = step == 0 ? NSEventTypeLeftMouseDown : step == 1 ? NSEventTypeLeftMouseDragged : step == 2 ? NSEventTypeLeftMouseUp : NSEventTypeMouseMoved;
    const NSPoint at = NSMakePoint(x, window.contentLayoutRect.size.height - y);
    NSEvent* event = [NSEvent mouseEventWithType:type location:at modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:window.windowNumber context:nil
                                     eventNumber:++number clickCount:1 pressure:step == 2 || step == 3 ? 0 : 1];
    [NSApp postEvent:event atStart:NO];
}

std::expected<void, std::string> picture(void* handle, int& width, int& height, std::string& rgb) {
    @autoreleasepool {
        NSWindow* window = (__bridge NSWindow*)handle;
        // The composition of the system is the only one that holds the Metal layer and the page together. A program may read its
        // own windows without the screen recording permission; the function left the SDK, not the system.
        using Capture = CGImageRef (*)(CGRect, std::uint32_t, std::uint32_t, std::uint32_t);
        static const auto capture = reinterpret_cast<Capture>(dlsym(RTLD_DEFAULT, "CGWindowListCreateImage"));
        if (!capture) return std::unexpected("this system cannot read a window back");
        CGImageRef image = capture(CGRectNull, 1U << 3 /* this window only */, static_cast<std::uint32_t>(window.windowNumber), 1U << 0 /* without its shadow */);
        if (!image) return std::unexpected("the system gave no image of the window");
        const std::size_t all = CGImageGetHeight(image), wide = CGImageGetWidth(image);
        const double scale = static_cast<double>(wide) / window.frame.size.width;
        const auto high = std::min(all, static_cast<std::size_t>(window.contentLayoutRect.size.height * scale + 0.5));
        std::string pixels(wide * high * 4, '\0');
        CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef context = CGBitmapContextCreate(pixels.data(), wide, high, 8, wide * 4, space, static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipLast) | kCGBitmapByteOrderDefault);
        CGColorSpaceRelease(space);
        if (!context) {
            CGImageRelease(image);
            return std::unexpected("no memory for the image of the window");
        }
        // The content is at the bottom of the window, which is where the origin of a bitmap context is.
        CGContextDrawImage(context, CGRectMake(0, 0, static_cast<CGFloat>(wide), static_cast<CGFloat>(all)), image);
        CGContextRelease(context);
        CGImageRelease(image);
        width = static_cast<int>(wide);
        height = static_cast<int>(high);
        rgb.resize(wide * high * 3);
        for (std::size_t i = 0; i < wide * high; ++i)
            rgb[i * 3] = pixels[i * 4], rgb[i * 3 + 1] = pixels[i * 4 + 1], rgb[i * 3 + 2] = pixels[i * 4 + 2];
        return {};
    }
}

}  // namespace scanforge::viewer::cocoa
