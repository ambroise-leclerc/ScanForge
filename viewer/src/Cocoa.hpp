#pragma once
// What the viewer asks AppKit and Metal directly, on macOS: Cocoa.mm is the only Objective-C++ of the program. Pointers are the
// Objective-C objects themselves, not retained by the caller.
#include <cstdint>
#include <expected>
#include <string>

namespace scanforge::viewer::cocoa {

/// Makes a `WKWebView` draw no background, so that the scene shows through the page. This is not public API (the key
/// `drawsBackground`): WebFront offers the overlay only once it has measured that the view really is transparent.
void transparent(void* webView);
/// The dark appearance, full screen allowed, and the menus without which Quit, Copy and Paste have no shortcut.
void dress(void* window);
void opacity(void* window, double value);
void fullscreen(void* window, bool on);
/// Copies an image of the card (an `id<MTLBuffer>`, rows of `width` BGRA pixels) into the next drawable of a `CAMetalLayer` and
/// presents it; returns once the copy has completed. From the thread of the engine.
std::expected<void, std::string> show(void* layer, void* buffer, std::uint32_t width, std::uint32_t height);
/// Posts an event of the left button to the application, at a point of the content counted from its top left corner: AppKit
/// routes it as one of the mouse. 0 press, 1 drag, 2 release, 3 move.
void mouse(void* window, int step, double x, double y);
/// The window as the system composes it, without its title bar: rows of red, green, blue.
std::expected<void, std::string> picture(void* window, int& width, int& height, std::string& rgb);

}  // namespace scanforge::viewer::cocoa
