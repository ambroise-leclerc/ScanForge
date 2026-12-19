#pragma once
// The window on Windows: Win32 and WebView2, through WebFront. The window lends itself (an HWND): the engine presents into it with a
// Vulkan swapchain.
#include "Backend.hpp"

#include <webfront/components/graphics/Desktop.hpp>
#include <webfront/components/graphics/Session.hpp>
#include <webfront/frontend/WebView2Surface.hpp>

#include <chrono>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace scanforge::viewer {

namespace gfx = webfront::graphics;
using Window = webfront::frontend::win32surface::Window;

class Desk {
   public:
    /// Throws when no window can be made. `title` is ASCII.
    static std::shared_ptr<Window> create(const std::string& title, int width, int height, bool /*recorded*/) {
        webfront::frontend::win32surface::Options options;
        options.title.assign(title.begin(), title.end());
        options.width = width;
        options.height = height;
        options.layout = webfront::frontend::win32surface::Layout::overlay;
        return Window::create(options);
    }
    explicit Desk(std::shared_ptr<Window> w) : window(std::move(w)) {}

    /// Shows the window and proves that the page lets the scene through. Not empty: why the viewer cannot run here.
    std::string prepare(Backend&) {
        using Clock = std::chrono::steady_clock;
        window->holdSurface(true);
        window->show();
        for (const auto until = Clock::now() + std::chrono::milliseconds(500); Clock::now() < until;)
            if (!window->pump()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (const auto proof = window->qualifyOverlay(); !proof) return proof.error();
        window->holdSurface(false);
        return {};
    }
    [[nodiscard]] gfx::Request request() const { return {.preferred = {gfx::Composition::overlay, gfx::Presentation::nativeTarget, gfx::InputRouting::regions}, .fallbacks = {}}; }
    void attached(Backend& backend, const gfx::Session&) const { backend.presentAs(std::nullopt); }
    /// Where the engine puts a frame, from what the window lent: its thread calls this.
    static Present present(void* handle) {
        Present out;
        out.window = handle;
        return out;
    }

    void opacity(double) const {}  // the proof reads the screen: the window stays visible while it runs
    void fullscreen(bool on) {
        const HWND handle = window->nativeWindow();
        if (!handle || on == full) return;
        if (on) {
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(MONITORINFO);
            if (!GetWindowPlacement(handle, &placement) || !GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor)) return;
            style = GetWindowLongPtrW(handle, GWL_STYLE);
            SetWindowLongPtrW(handle, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_OVERLAPPEDWINDOW));
            const RECT& r = monitor.rcMonitor;
            SetWindowPos(handle, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(handle, GWL_STYLE, style);
            SetWindowPlacement(handle, &placement);
            SetWindowPos(handle, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
        full = on;
    }
    /// Scenarios are not played on Windows.
    [[nodiscard]] bool mouse(int /*step*/, double /*x*/, double /*y*/) const { return false; }
    std::expected<void, std::string> picture(int&, int&, std::string&) const { return std::unexpected(std::string("the window is not recorded on Windows")); }

   private:
    std::shared_ptr<Window> window;
    bool full{false};
    LONG_PTR style{0};
    WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
};

}  // namespace scanforge::viewer
