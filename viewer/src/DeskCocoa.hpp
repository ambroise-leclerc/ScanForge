#pragma once
// The window on macOS: AppKit and a WKWebView, through WebFront. The window lends a CAMetalLayer; the engine, which runs Vulkan
// over Metal, hands its image over as a Metal buffer that Cocoa.mm copies into the layer.
#include "Backend.hpp"
#include "Cocoa.hpp"

#include <webfront/components/graphics/Desktop.hpp>
#include <webfront/components/graphics/Session.hpp>
#include <webfront/frontend/WKWebViewSurface.hpp>

#include <chrono>
#include <cstdint>
#include <expected>
#include <memory>
#include <string>

namespace scanforge::viewer {

namespace gfx = webfront::graphics;
using Window = webfront::frontend::cocoasurface::Window;

class Desk {
   public:
    /// Throws when no window can be made. `recorded`: a scenario plays, perhaps in a session whose screen nobody sees.
    static std::shared_ptr<Window> create(const std::string& title, int width, int height, bool recorded) {
        webfront::frontend::cocoasurface::Options options;
        options.title = title;
        options.width = width;
        options.height = height;
        options.layout = webfront::frontend::cocoasurface::Layout::overlay;
        options.ignoreOcclusion = recorded;
        options.configureView = [](void* view) { cocoa::transparent(view); };
        return Window::create(options);
    }
    explicit Desk(std::shared_ptr<Window> w) : window(std::move(w)) {}

    /// Shows the window, still invisible, and proves that the page lets the scene through. Not empty: why the viewer cannot run here.
    std::string prepare(Backend&) {
        cocoa::dress(window->nativeWindow());
        opacity(0);  // the proof draws test colours nobody has to see; it reads what AppKit composes, not the screen
        window->show();
        window->pumpFor(std::chrono::milliseconds(200));
        if (const auto proof = window->qualifyOverlay(); !proof) return proof.error();
        return {};
    }
    [[nodiscard]] gfx::Request request() const { return {.preferred = {gfx::Composition::overlay, gfx::Presentation::nativeTarget, gfx::InputRouting::regions}, .fallbacks = {}}; }
    void attached(Backend& backend, const gfx::Session&) const { backend.presentAs(std::nullopt); }
    /// Where the engine puts a frame, from what the window lent: its thread calls this.
    static Present present(void* layer) {
        Present out;
        out.metal = [layer](std::uint32_t width, std::uint32_t height, void* buffer) { return cocoa::show(layer, buffer, width, height); };
        out.copied = [](std::uint32_t, std::uint32_t, const std::uint8_t*) -> std::expected<void, std::string> {
            return std::unexpected("this Vulkan driver does not share its images with Metal (VK_EXT_metal_objects)");
        };
        return out;
    }

    void opacity(double value) const { cocoa::opacity(window->nativeWindow(), value); }
    void fullscreen(bool on) const { cocoa::fullscreen(window->nativeWindow(), on); }
    /// An event of the mouse given to AppKit, which routes it as one of the system: 0 press, 1 drag, 2 release, 3 move; in points.
    [[nodiscard]] bool mouse(int step, double x, double y) const {
        cocoa::mouse(window->nativeWindow(), step, x, y);
        return true;
    }
    std::expected<void, std::string> picture(int& width, int& height, std::string& rgb) const { return cocoa::picture(window->nativeWindow(), width, height, rgb); }

   private:
    std::shared_ptr<Window> window;
};

}  // namespace scanforge::viewer
