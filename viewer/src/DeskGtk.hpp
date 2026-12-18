#pragma once
// The window on Linux: GTK 4 and WebKitGTK 6, through WebFront. The engine's images go to the window as DMA-BUFs.
#include "Backend.hpp"

#include <webfront/components/graphics/Desktop.hpp>
#include <webfront/components/graphics/ImageSink.hpp>
#include <webfront/components/graphics/Session.hpp>
#include <webfront/frontend/WebKitGTKSurface.hpp>

#include <chrono>
#include <cstdint>
#include <expected>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <dlfcn.h>

namespace scanforge::viewer {

namespace gfx = webfront::graphics;
namespace gtk = webfront::frontend::gtksurface;
using Window = gtk::Window;

class Desk {
   public:
    /// Throws when no window can be made.
    static std::shared_ptr<Window> create(const std::string& title, int width, int height, bool /*recorded*/) {
        gtk::Options options;
        options.title = title;
        options.width = width;
        options.height = height;
        options.layout = gtk::Layout::overlay;
        return Window::create(options);
    }
    explicit Desk(std::shared_ptr<Window> w) : window(std::move(w)) {}

    /// Shows the window, still invisible, and proves what this display can do. Not empty: why the viewer cannot run here.
    std::string prepare(Backend& backend) {
        using namespace std::chrono_literals;
        using Clock = std::chrono::steady_clock;
        if (void* s = settings ? settings() : nullptr; s && set && get) {
            set(s, "gtk-application-prefer-dark-theme", 1, nullptr);
            // A session without a settings service leaves the resolution of the fonts at -1, of which WebKit makes a page scale that is
            // not a number: the page is then laid out on 0 x 0.
            int resolution = 0;
            get(s, "gtk-xft-dpi", &resolution, nullptr);
            if (resolution <= 0) set(s, "gtk-xft-dpi", 96 * 1024, nullptr);
        }
        window->holdSurface(true);
        opacity(0.004);  // the proof of the overlay draws test colours nobody has to see; at 0, GTK would not draw at all
        window->show();
        for (const auto limit = Clock::now() + 10s; Clock::now() < limit && (window->pictureSize().first <= 0 || window->environment().renderer.empty());)
            for (const auto until = Clock::now() + 10ms; Clock::now() < until;)
                if (!window->pump()) std::this_thread::sleep_for(1ms);
        std::string why;
        format = validate(backend, why);
        if (!format) std::cerr << "The images of the card are copied by the processor: " << why << '\n';
        if (const auto proof = window->qualifyOverlay(); !proof) return proof.error();
        window->holdSurface(false);
        return {};
    }
    [[nodiscard]] gfx::Request request() const {
        return {.preferred = {gfx::Composition::overlay, format ? gfx::Presentation::imageImport : gfx::Presentation::cpuImageCopy, gfx::InputRouting::regions},
                .fallbacks = {{gfx::Composition::overlay, gfx::Presentation::cpuImageCopy, gfx::InputRouting::regions}}};
    }
    void attached(Backend& backend, const gfx::Session& session) const {
        backend.presentAs(session.selection().configuration.presentation == gfx::Presentation::imageImport ? format : std::nullopt);
    }
    /// Where the engine puts a frame, from what the window lent: its thread calls this.
    static Present present(void* native) {
        auto* sink = static_cast<gfx::ImageSink*>(native);
        Present out;
        out.shared = [sink](const SharedImage& image, std::function<void()> released) {
            gfx::DmabufImage described{.width = image.width, .height = image.height, .fourcc = image.format.fourcc, .modifier = image.format.modifier};
            for (const auto& p : image.planes)
                described.planes.push_back({p.fd, p.offset, p.stride});
            return sink->presentDmabuf(described, std::move(released));
        };
        out.copied = [sink](std::uint32_t width, std::uint32_t height, const std::uint8_t* bgra) { return sink->presentCpu({width, height, std::size_t{width} * 4, bgra}); };
        return out;
    }

    void opacity(double value) const {
        if (!toplevels || !item || !setOpacity) return;
        if (void* top = item(toplevels(), 0)) setOpacity(top, value);
    }
    void fullscreen(bool on) const {
        if (void* top = toplevels && item ? item(toplevels(), 0) : nullptr)
            if (const auto call = on ? enter : leave) call(top);
    }
    /// An event of the system's mouse: on Linux the compositor makes them, not the program (docs/CAPTURE.md).
    [[nodiscard]] bool mouse(int /*step*/, double /*x*/, double /*y*/) const { return false; }
    /// The window as it is composed, page included: rows of red, green, blue.
    std::expected<void, std::string> picture(int& width, int& height, std::string& rgb) const {
        const auto image = window->renderContent();
        if (!image) return std::unexpected(image.error());
        width = image->width;
        height = image->height;
        const auto count = image->pixels.size() / 4;
        rgb.assign(count * 3, '\0');
        for (std::size_t i = 0; i < count; ++i) {
            rgb[i * 3] = static_cast<char>(image->pixels[i * 4 + 2]);
            rgb[i * 3 + 1] = static_cast<char>(image->pixels[i * 4 + 1]);
            rgb[i * 3 + 2] = static_cast<char>(image->pixels[i * 4]);
        }
        return {};
    }

   private:
    /// Gives the engine's images to the window without a copy, if this display can read one back as it was drawn.
    std::optional<PixelFormat> validate(Backend& backend, std::string& why) {
        for (std::size_t index = 0;; ++index) {
            PixelFormat tried{};
            bool more = false;
            const auto result = window->validateImport([&](const std::vector<gfx::DmabufFormat>& accepted) -> std::expected<gtk::Window::Probe, std::string> {
                std::vector<PixelFormat> known;
                for (const auto& f : accepted)
                    known.push_back({f.fourcc, f.modifier});
                const auto formats = backend.exportableFormats(known);
                if (index >= formats.size()) return std::unexpected("the card and the display share no image format");
                tried = formats[index];
                more = index + 1 < formats.size();
                std::uint32_t colour = 0;
                std::function<void()> released;
                const auto image = backend.renderProbe(tried, colour, released);
                if (!image) return std::unexpected(image.error());
                gfx::DmabufImage described{.width = image->width, .height = image->height, .fourcc = image->format.fourcc, .modifier = image->format.modifier};
                for (const auto& p : image->planes)
                    described.planes.push_back({p.fd, p.offset, p.stride});
                return gtk::Window::Probe{std::move(described), colour, std::move(released)};
            });
            if (result) return tried;
            why = result.error();
            if (!more) return std::nullopt;
        }
    }

    // GTK functions the adapter does not expose.
    template <typename F>
    static F find(const char* name) {
        static void* library = dlopen("libgtk-4.so.1", RTLD_NOW | RTLD_LOCAL);
        static void* objects = dlopen("libgobject-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
        static void* models = dlopen("libgio-2.0.so.0", RTLD_NOW | RTLD_LOCAL);
        for (void* where : {library, objects, models})
            if (where)
                if (void* found = dlsym(where, name)) return reinterpret_cast<F>(found);
        return nullptr;
    }
    void* (*toplevels)() = find<void* (*)()>("gtk_window_get_toplevels");
    void* (*item)(void*, unsigned) = find<void* (*)(void*, unsigned)>("g_list_model_get_item");
    void (*setOpacity)(void*, double) = find<void (*)(void*, double)>("gtk_widget_set_opacity");
    void (*enter)(void*) = find<void (*)(void*)>("gtk_window_fullscreen");
    void (*leave)(void*) = find<void (*)(void*)>("gtk_window_unfullscreen");
    void* (*settings)() = find<void* (*)()>("gtk_settings_get_default");
    void (*set)(void*, const char*, ...) = find<void (*)(void*, const char*, ...)>("g_object_set");
    void (*get)(void*, const char*, ...) = find<void (*)(void*, const char*, ...)>("g_object_get");

    std::shared_ptr<Window> window;
    std::optional<PixelFormat> format;
};

}  // namespace scanforge::viewer
