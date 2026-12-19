// The window of the viewer: GTK 4, Cocoa or Win32 lends its surface to the engine through WebFront, and the page is drawn over it.
// This unit includes WebFront and knows nothing of the modules: see Backend.hpp.
#include "../Viewer.hpp"
#include "Backend.hpp"
#include "Interface.hpp"

#include <webfront/Callers.hpp>
#include <webfront/WebFront.hpp>
#include <webfront/components/graphics/Desktop.hpp>
#include <webfront/components/graphics/ImageSink.hpp>
#include <webfront/components/graphics/RegionChannel.hpp>
#include <webfront/components/graphics/Session.hpp>
#if defined(_WIN32)
#include <webfront/frontend/WebView2Surface.hpp>
#elif defined(__APPLE__)
#include <webfront/frontend/WKWebViewSurface.hpp>
#else
#include <webfront/frontend/WebKitGTKSurface.hpp>
#endif

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#if !defined(_WIN32) && !defined(__APPLE__)
#include <dlfcn.h>
#endif

namespace gfx = webfront::graphics;
#if defined(_WIN32)
namespace desktop = webfront::frontend::win32surface;
#elif defined(__APPLE__)
namespace desktop = webfront::frontend::cocoasurface;
#else
namespace desktop = webfront::frontend::gtksurface;
#endif
namespace sv = scanforge::viewer;

// What crosses the bridge, described field by field: in the page each is an array in this order, which `wf check` verifies.
template <>
struct webfront::bridge::Struct<sv::CatalogueEntry> {
    static constexpr std::string_view name = "CatalogueEntry";
    static constexpr auto fields = std::tuple{field("id", &sv::CatalogueEntry::id), field("title", &sv::CatalogueEntry::title), field("place", &sv::CatalogueEntry::place),
                                              field("description", &sv::CatalogueEntry::description), field("uri", &sv::CatalogueEntry::uri), field("format", &sv::CatalogueEntry::format),
                                              field("licence", &sv::CatalogueEntry::licence), field("thumbnail", &sv::CatalogueEntry::thumbnail), field("points", &sv::CatalogueEntry::points),
                                              field("tags", &sv::CatalogueEntry::tags)};
};
template <>
struct webfront::bridge::Struct<sv::FileEntry> {
    static constexpr std::string_view name = "FileEntry";
    static constexpr auto fields = std::tuple{field("name", &sv::FileEntry::name), field("path", &sv::FileEntry::path), field("directory", &sv::FileEntry::directory),
                                              field("cloud", &sv::FileEntry::cloud), field("size", &sv::FileEntry::size)};
};
template <>
struct webfront::bridge::Struct<sv::ViewSettings> {
    static constexpr std::string_view name = "ViewSettings";
    static constexpr auto fields =
        std::tuple{field("colour", &sv::ViewSettings::colour, 0, 7),           field("palette", &sv::ViewSettings::palette, 0, 7),
                   field("theme", &sv::ViewSettings::theme, 0, 4),             field("pointSize", &sv::ViewSettings::pointSize, 0.2, 5.0),
                   field("shade", &sv::ViewSettings::shade, 0.0, 3.0),         field("saturation", &sv::ViewSettings::saturation, 0.0, 3.0),
                   field("gamma", &sv::ViewSettings::gamma, 0.2, 4.0),         field("haze", &sv::ViewSettings::haze, 0.0, 2.0),
                   field("tiltShift", &sv::ViewSettings::tiltShift, 0.0, 1.0), field("glow", &sv::ViewSettings::glow, 0.0, 2.0),
                   field("sliceLow", &sv::ViewSettings::sliceLow, 0.0, 1.0),   field("sliceHigh", &sv::ViewSettings::sliceHigh, 0.0, 1.0),
                   field("rotation", &sv::ViewSettings::rotation, -90.0, 90.0)};
};
template <>
struct webfront::bridge::Struct<sv::CloudSummary> {
    static constexpr std::string_view name = "CloudSummary";
    static constexpr auto fields = std::tuple{field("name", &sv::CloudSummary::name),     field("title", &sv::CloudSummary::title),           field("format", &sv::CloudSummary::format),
                                              field("crs", &sv::CloudSummary::crs),       field("credit", &sv::CloudSummary::credit),         field("uri", &sv::CloudSummary::uri),
                                              field("points", &sv::CloudSummary::points), field("width", &sv::CloudSummary::width),           field("depth", &sv::CloudSummary::depth),
                                              field("height", &sv::CloudSummary::height), field("lowest", &sv::CloudSummary::lowest),         field("parts", &sv::CloudSummary::parts),
                                              field("colourings", &sv::CloudSummary::colourings), field("classes", &sv::CloudSummary::classes)};
};

namespace scanforge::viewer {

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

/// The application only serves the page: the window belongs to this program.
struct ServerOnly {
    static constexpr webfront::frontend::Action action = webfront::frontend::Action::keepServerRunning;
    static void initialize() {}
    static void open(std::string_view, std::string_view) {}
    static void launch(std::string_view, std::string_view port, std::string_view) {
        const std::scoped_lock lock{mutex};
        bound = std::string(port);
    }
    static std::string port() {
        const std::scoped_lock lock{mutex};
        return bound;
    }
    static inline std::mutex mutex;
    static inline std::string bound;
};
using App = webfront::BasicWF<webfront::NetProvider, webfront::fs::DefaultFSWith<ScanForgeUI, ViewerAssets>, webfront::http::DefaultBuffersPolicy, ServerOnly>;

#if defined(_WIN32)
/// What the adapter does not expose: the window over the whole screen, and back.
class Toolkit {
   public:
    void opacity(desktop::Window&, double) const {}
    void fullscreen(desktop::Window& window, bool on) {
        const HWND handle = window.nativeWindow();
        if (!handle || on == full) return;
        full = on;
        if (on) {
            MONITORINFO monitor{.cbSize = sizeof(MONITORINFO)};
            if (!GetWindowPlacement(handle, &placement) || !GetMonitorInfoW(MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor)) return;
            style = GetWindowLongPtrW(handle, GWL_STYLE);
            SetWindowLongPtrW(handle, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            const RECT& r = monitor.rcMonitor;
            SetWindowPos(handle, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(handle, GWL_STYLE, style);
            SetWindowPlacement(handle, &placement);
            SetWindowPos(handle, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        }
    }
    void prepare() const {}

   private:
    bool full{false};
    LONG_PTR style{0};
    WINDOWPLACEMENT placement{.length = sizeof(WINDOWPLACEMENT)};
};
#elif defined(__APPLE__)
/// What the adapter does not expose: the window over the whole screen, and back.
class Toolkit {
   public:
    void opacity(desktop::Window& window, double value) const {
        using webfront::frontend::detail::cocoawindow::msg;
        if (const id handle = window.nativeWindow()) msg<void>(handle, "setAlphaValue:", static_cast<CGFloat>(value));
    }
    void fullscreen(desktop::Window& window, bool on) {
        using webfront::frontend::detail::cocoawindow::msg;
        const id handle = window.nativeWindow();
        if (!handle || on == full) return;
        full = on;
        msg<void>(handle, "toggleFullScreen:", static_cast<id>(nullptr));
    }
    void prepare() const {}

   private:
    bool full{false};
};
#else
/// GTK functions the adapter does not expose: the window hidden while the overlay is being proved, then shown at once.
class Toolkit {
   public:
    void opacity(desktop::Window&, double value) const {
        if (!toplevels || !item || !setOpacity) return;
        if (void* window = item(toplevels(), 0)) setOpacity(window, value);
    }
    void fullscreen(desktop::Window&, bool on) const {
        if (void* window = toplevels && item ? item(toplevels(), 0) : nullptr)
            if (const auto call = on ? enter : leave) call(window);
    }
    void prepare() const {
        void* s = settings ? settings() : nullptr;
        if (!s || !set || !get) return;
        set(s, "gtk-application-prefer-dark-theme", 1, nullptr);
        // A session without a settings service leaves the resolution of the fonts at -1, of which WebKit makes a page scale that is
        // not a number: the page is then laid out on 0 x 0.
        int resolution = 0;
        get(s, "gtk-xft-dpi", &resolution, nullptr);
        if (resolution <= 0) set(s, "gtk-xft-dpi", 96 * 1024, nullptr);
    }

   private:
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
};
#endif

void pumpFor(desktop::Window& window, std::chrono::milliseconds duration) {
    for (const auto until = Clock::now() + duration; Clock::now() < until;)
        if (!window.pump()) std::this_thread::sleep_for(1ms);
}

#if !defined(_WIN32) && !defined(__APPLE__)
/// Gives the engine's images to the window without a copy, if this display can read one back as it was drawn.
std::optional<PixelFormat> validate(desktop::Window& window, Backend& backend, std::string& why) {
    for (std::size_t index = 0;; ++index) {
        PixelFormat tried{};
        bool more = false;
        const auto result = window.validateImport([&](const std::vector<gfx::DmabufFormat>& accepted) -> std::expected<desktop::Window::Probe, std::string> {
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
            return desktop::Window::Probe{std::move(described), colour, std::move(released)};
        });
        if (result) return tried;
        why = result.error();
        if (!more) return std::nullopt;
    }
}
#endif

PointerInput translate(const gfx::SceneInput& input) {
    using Kind = PointerInput::Kind;
    PointerInput out;
    const auto place = [&](const gfx::ScenePoint& at) {
        out.x = at.pixelX;
        out.y = at.pixelY;
    };
    if (const auto* pointer = std::get_if<gfx::ScenePointer>(&input)) {
        const auto& e = pointer->event;
        place(pointer->at);
        out.contact = e.contact;
        out.buttons = e.buttons;
        out.touch = e.type == gfx::PointerType::touch;
        switch (e.phase) {
            case gfx::PointerPhase::began: out.kind = Kind::down; break;
            case gfx::PointerPhase::ended: out.kind = Kind::up; break;
            case gfx::PointerPhase::cancelled: out.kind = Kind::cancel; break;
            case gfx::PointerPhase::left: out.kind = Kind::leave; break;
            default: out.kind = Kind::move; break;
        }
    } else if (const auto* wheel = std::get_if<gfx::SceneWheel>(&input)) {
        place(wheel->at);
        out.kind = Kind::wheel;
        out.dx = wheel->event.deltaX;
        out.dy = wheel->event.deltaY;
    } else if (const auto* gesture = std::get_if<gfx::SceneGesture>(&input)) {
        place(gesture->at);
        out.kind = gesture->event.kind == gfx::GestureKind::magnify ? Kind::pinch : Kind::twist;
        out.dx = gesture->event.delta;
    }
    return out;
}

/// The thread of the engine: it borrows the surface, draws and waits for nothing of the page.
class Loop {
   public:
    Loop(gfx::Surface s, Backend& b, gfx::SceneInputQueue& q) : surface(std::move(s)), backend(b), queue(q), worker([this](const std::stop_token& stop) { run(stop); }) {}
    void stop() {
        worker.request_stop();
        if (worker.joinable()) worker.join();
    }

   private:
    void run(const std::stop_token& stop) {
        std::uint64_t seen = 0;
        auto next = Clock::now();
        while (!stop.stop_requested()) {
            auto lease = surface.borrow();
            if (!lease || !lease->current()) {
                backend.releaseWindow();  // while the lease, if any, still keeps the window's surface
                const auto state = surface.wait(seen, 50ms);
                seen = state.revision;
                if (state.state == gfx::SurfaceState::detached) return;
                continue;
            }
            const auto geometry = surface.snapshot().geometry;
            const auto pixels = geometry ? geometry->pixels() : gfx::PixelRect{};
            for (const auto& input : queue.drain())
                backend.input(translate(input));
            Present present;
#if defined(_WIN32) || defined(__APPLE__)
            present.window = lease->native();
#else
            auto* sink = static_cast<gfx::ImageSink*>(lease->native());
            present.shared = [&](const SharedImage& image, std::function<void()> released) {
                gfx::DmabufImage described{.width = image.width, .height = image.height, .fourcc = image.format.fourcc, .modifier = image.format.modifier};
                for (const auto& p : image.planes)
                    described.planes.push_back({p.fd, p.offset, p.stride});
                return sink->presentDmabuf(described, std::move(released));
            };
            present.copied = [&](std::uint32_t width, std::uint32_t height, const std::uint8_t* bgra) { return sink->presentCpu({width, height, std::size_t{width} * 4, bgra}); };
#endif
            if (pixels.width > 0 && pixels.height > 0)
                static_cast<void>(backend.frame(static_cast<std::uint32_t>(pixels.width), static_cast<std::uint32_t>(pixels.height), geometry->scale, present));
            lease->release();
            const double rate = geometry && geometry->refreshHz ? std::clamp(*geometry->refreshHz, 30.0, 360.0) : 60.0;
            next += std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1 / rate));
            if (const auto now = Clock::now(); next < now) next = now;
            std::this_thread::sleep_until(next);
        }
        backend.releaseWindow();
    }

    gfx::Surface surface;
    Backend& backend;
    gfx::SceneInputQueue& queue;
    std::jthread worker;
};

/// What the page is told, whichever thread it comes from.
class Page {
   public:
    void attach(App::UI next) {
        const std::scoped_lock lock{mutex};
        ui = std::move(next);
    }
    template <typename... Arguments>
    void call(const char* function, const Arguments&... arguments) {
        std::optional<App::UI> target;
        {
            const std::scoped_lock lock{mutex};
            target = ui;
        }
        if (!target) return;
        try {
            target->jsFunction(function)(arguments...);
        } catch (...) {
            // A page that closed has nothing to receive; the engine goes on.
        }
    }

   private:
    std::mutex mutex;
    std::optional<App::UI> ui;
};

struct Shared {
    std::mutex mutex;
    std::condition_variable published;
    std::shared_ptr<gfx::Session> session;
    std::shared_ptr<gfx::Session> get() {
        const std::scoped_lock lock{mutex};
        return session;
    }
};

void installCommands(App& app, Backend& backend, Page& page, Shared& shared, const std::function<void(bool)>& fullscreen) {
    // Only the view of this window may command the engine: a page of the browser that finds the port proves nothing.
    const auto own = webfront::callers::localClient;
    app.cppFunction("viewer.attach", [&](App::UI ui) {
        page.attach(ui);
        return backend.deviceName();
    }, own);
    app.cppFunction("viewer.catalogue", [&] { return backend.catalogue(); }, own);
    app.cppFunction("viewer.open", [&](std::string uri, std::string title) { backend.open(uri, title); }, own);
    app.cppFunction("viewer.home", [&] { backend.home(); }, own);
    app.cppFunction("viewer.files", [&](std::string directory) {
        std::string absolute;
        auto files = backend.listFiles(directory, absolute);
        return std::tuple{absolute, std::move(files)};
    }, own);
    app.cppFunction("viewer.settings", [&] { return backend.settings(); }, own);
    app.cppFunction("viewer.set", [&](const ViewSettings& settings) { backend.set(settings); }, own);
    app.cppFunction("viewer.hideClasses", [&](std::vector<int> hidden) { backend.showClasses(hidden); }, own);
    app.cppFunction("viewer.panels", [&](std::vector<float> values) {
        // x, y, width, height, radius, blur, refraction, opacity, red, green, blue, strength: numbers of a typed array.
        if (values.size() % 12 != 0 || values.size() > 12 * 32) throw std::invalid_argument("each panel takes twelve numbers");
        std::vector<PagePanel> panels;
        for (std::size_t i = 0; i < values.size(); i += 12) {
            const auto* v = values.data() + i;
            if (!std::all_of(v, v + 12, [](float f) { return std::isfinite(f); })) throw std::invalid_argument("a panel is not finite");
            panels.push_back({v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]});
        }
        backend.setPanels(std::move(panels));
    }, own);
    app.cppFunction("viewer.walk", [&](double right, double ahead, double up) { backend.walk(right, ahead, up); }, own);
    app.cppFunction("viewer.viewpoint", [&](std::string name) { backend.viewpoint(name); }, own);
    app.cppFunction("viewer.tour", [&](bool playing) { backend.tour(playing); }, own);
    app.cppFunction("viewer.measure", [&](int tool) { backend.measureTool(tool); }, own);
    app.cppFunction("viewer.clearMeasures", [&] { backend.clearMeasures(); }, own);
    app.cppFunction("viewer.undoMeasure", [&] { backend.undoMeasure(); }, own);
    app.cppFunction("viewer.budget", [&](double millions) { backend.setBudget(millions); }, own);
    app.cppFunction("viewer.picture", [&] { return backend.takePicture(); }, own);
    app.cppFunction("viewer.fullscreen", [&shared, fullscreen](App::UI ui, bool on) {
        if (const auto session = shared.get()) static_cast<void>(session->defer(ui.viewGrant(), [fullscreen, on] { fullscreen(on); }));
    }, own);

    backend.onFrame = [&page](const Telemetry& t, const std::vector<MeasureLabel>& labels) {
        static_assert(sizeof(Telemetry) % sizeof(double) == 0);
        std::vector<double> values(sizeof(Telemetry) / sizeof(double));
        std::memcpy(values.data(), &t, sizeof(t));
        for (const auto& l : labels)
            values.insert(values.end(), {l.x, l.y, l.visible, l.value, l.kind});
        page.call("scanforge.onFrame", values);
    };
    backend.onCloud = [&page](const CloudSummary& cloud) { page.call("scanforge.onCloud", cloud); };
    backend.onProgress = [&page](const std::string& stage, double fraction) { page.call("scanforge.onProgress", stage, fraction); };
    backend.onError = [&page](const std::string& message) {
        std::cerr << "scanforge: " << message << '\n';
        page.call("scanforge.onError", message);
    };
}

#if !defined(_WIN32) && !defined(__APPLE__)
/// Plays a scenario and records the window, page included, as the renderer of GTK composes it (docs/CAPTURE.md). The gestures
/// enter where those of the window do; a ring on the page shows where the finger is.
class Scenario {
   public:
    Scenario(desktop::Window& w, Backend& b, std::string directory) : window(w), backend(b), output(std::move(directory)) { std::filesystem::create_directories(output); }

    int play(const std::string& path) {
        std::ifstream file(path);
        if (!file) {
            std::cerr << path << ": cannot be read\n";
            return 1;
        }
        int number = 0;
        for (std::string line; std::getline(file, line) && !window.closed();) {
            ++number;
            std::istringstream words(line);
            std::string command, rest;
            if (!(words >> command) || command.starts_with('#')) continue;
            std::getline(words >> std::ws, rest);
            if (!run(command, rest)) {
                std::cerr << path << ':' << number << ": '" << line << "' failed\n";
                return 1;
            }
        }
        finish();
        return failed ? 1 : 0;
    }

   private:
    using Kind = PointerInput::Kind;

    bool run(const std::string& command, const std::string& rest) {
        std::istringstream words(rest);
        std::vector<double> n;
        if (command != "js" && command != "open" && command != "shot" && command != "begin" && command != "print")
            for (double v; words >> v;) n.push_back(v);
        const auto given = [&](std::size_t count) { return n.size() >= count; };
        if (command == "open") backend.open(rest, "");
        else if (command == "js") {
            const auto answer = window.evaluate("(() => { " + rest + " })(); 1");
            if (!answer) std::cerr << "the page refused: " << rest << '\n';
        } else if (command == "print") {
            std::printf("%s\n", window.evaluate("String(" + rest + ")").value_or("no answer").c_str());
            std::fflush(stdout);
        }
        else if (command == "wait" && given(1)) idle(n[0]);
        else if (command == "settle" && given(1)) {
            for (const auto limit = Clock::now() + std::chrono::duration<double>(n[0]); Clock::now() < limit && !backend.settled();)
                idle(0.05);
        } else if (command == "shot") return shoot(rest + ".ppm");
        else if (command == "begin") {
            std::string name;
            words >> name >> rate;
            recording = name;
            images = 0;
            started = Clock::now();
            std::filesystem::create_directories(std::filesystem::path(output) / name);
        } else if (command == "end") finish();
        else if (command == "hover" && given(2)) finger(Kind::move, n[0], n[1], 0);
        else if (command == "click" && given(2)) {
            finger(Kind::move, n[0], n[1], 0);
            idle(0.12);
            finger(Kind::down, n[0], n[1], 1);
            idle(0.06);
            finger(Kind::up, n[0], n[1], 0);
        } else if (command == "drag" && given(5)) {  // x0 y0 x1 y1 seconds [button]
            const std::uint32_t button = n.size() > 5 ? static_cast<std::uint32_t>(n[5]) : 1U;
            finger(Kind::move, n[0], n[1], 0);
            idle(0.10);
            finger(Kind::down, n[0], n[1], button);
            glide(n[4], [&](double t) { finger(Kind::move, std::lerp(n[0], n[2], t), std::lerp(n[1], n[3], t), button); });
            finger(Kind::up, n[2], n[3], 0);
        } else if (command == "wheel" && given(4)) {  // x y amount seconds
            finger(Kind::move, n[0], n[1], 0);
            double before = 0;
            glide(n[3], [&](double t) {
                backend.input({.kind = Kind::wheel, .x = n[0] * ratio(), .y = n[1] * ratio(), .dy = (t - before) * n[2]});
                before = t;
            });
        } else return false;
        return !failed;
    }

    [[nodiscard]] double ratio() { return window.publishedGeometry() ? window.publishedGeometry()->scale : 1.0; }
    void finger(Kind kind, double x, double y, std::uint32_t buttons) {
        backend.input({.kind = kind, .contact = 1, .x = x * ratio(), .y = y * ratio(), .buttons = buttons});
        char script[512];
        std::snprintf(script, sizeof(script),
                      "{let f=document.getElementById('finger');if(!f){f=document.createElement('div');f.id='finger';f.style.cssText='position:fixed;left:-17px;top:-17px;width:34px;height:34px;"
                      "border-radius:50%%;border:2px solid #fff;background:rgba(255,255,255,.22);box-shadow:0 2px 14px rgba(0,0,0,.45);z-index:99;pointer-events:none;transition:scale .18s';document.body.append(f);}"
                      "f.style.transform='translate(%.1fpx,%.1fpx)';f.style.scale='%s';}1",
                      x, y, buttons ? "0.72" : "1");
        static_cast<void>(window.evaluate(script));
    }
    /// `body` with a progress that starts and ends gently.
    template <typename Body>
    void glide(double seconds, Body&& body) {
        const auto start = Clock::now();
        for (double t = 0; t < 1;) {
            t = std::min(1.0, std::chrono::duration<double>(Clock::now() - start).count() / std::max(seconds, 1e-3));
            body(t * t * (3 - 2 * t));
            idle(0.012);
        }
    }
    /// Serves the window, and takes the images that are due: in real time, at the pace the window has.
    void idle(double seconds) {
        const auto until = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
        do {
            if (!recording.empty() && Clock::now() >= started + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(images / rate))) {
                char file[64];
                std::snprintf(file, sizeof(file), "/%05d.ppm", images++);
                failed = !shoot(recording + file) || failed;
            }
            if (!window.pump()) std::this_thread::sleep_for(1ms);
        } while (Clock::now() < until && !window.closed());
    }
    void finish() {
        if (recording.empty()) return;
        const double took = std::chrono::duration<double>(Clock::now() - started).count();
        std::printf("%s: %d images in %.1f s\n", recording.c_str(), images, took);
        recording.clear();
    }
    bool shoot(const std::string& name) {
        const auto image = window.renderContent();
        if (!image) {
            std::cerr << "no image: " << image.error() << '\n';
            return false;
        }
        std::ofstream file(std::filesystem::path(output) / name, std::ios::binary);
        file << "P6\n" << image->width << ' ' << image->height << "\n255\n";
        const auto count = image->pixels.size() / 4;
        std::string rgb(count * 3, '\0');
        for (std::size_t i = 0; i < count; ++i) {
            rgb[i * 3] = static_cast<char>(image->pixels[i * 4 + 2]);
            rgb[i * 3 + 1] = static_cast<char>(image->pixels[i * 4 + 1]);
            rgb[i * 3 + 2] = static_cast<char>(image->pixels[i * 4]);
        }
        file.write(rgb.data(), static_cast<std::streamsize>(rgb.size()));
        return static_cast<bool>(file);
    }

    desktop::Window& window;
    Backend& backend;
    std::string output, recording;
    double rate{30};
    int images{0};
    Clock::time_point started;
    bool failed{false};
};
#endif
}  // namespace

int run(const Options& options) {
    desktop::Options windowOptions;
#if defined(_WIN32)
    windowOptions.title = L"ScanForge";
#else
    windowOptions.title = "ScanForge";
#endif
    windowOptions.layout = desktop::Layout::overlay;
    if (std::sscanf(options.size.c_str(), "%dx%d", &windowOptions.width, &windowOptions.height) != 2 || windowOptions.width < 320 || windowOptions.height < 240) {
        std::cerr << "--size expects a width and a height, as 1600x1000\n";
        return 2;
    }
#if defined(__APPLE__)
    // WebKit has no public API for a page that lets the scene show through: this key is the one WebFront leaves to the application
    // (its docs/NATIVE_RENDERING_MACOS_OVERLAY.md). The overlay is measured afterwards: a system that ignores it is told, not trusted.
    windowOptions.configureView = [](void* view) {
        namespace cocoa = webfront::frontend::detail::cocoawindow;
        cocoa::msg<void>(static_cast<id>(view), "setValue:forKey:", cocoa::msg(cocoa::classNamed("NSNumber"), "numberWithBool:", static_cast<BOOL>(false)),
                         cocoa::string("drawsBackground"));
    };
#endif
    std::shared_ptr<desktop::Window> window;
    try {
        window = desktop::Window::create(windowOptions);
    } catch (const std::exception& error) {
        std::cerr << "The viewer cannot open a window: " << error.what() << '\n';
        return 77;
    }
    // After the window: WebKitGTK repairs the environment of a Snap terminal, which is only safe before the first thread.
    std::string why;
    const auto backend = Backend::create(why, options.budgetMillions);
    if (!why.empty()) {
        std::cerr << "The viewer cannot start: " << why << ".\n";
        return 77;
    }
    Toolkit toolkit;
    toolkit.prepare();
    window->holdSurface(true);
    toolkit.opacity(*window, 0.004);  // the proof of the overlay draws test colours nobody has to see; at 0, nothing may be drawn at all
    window->show();
    std::optional<PixelFormat> format;
#if !defined(_WIN32) && !defined(__APPLE__)
    for (const auto limit = Clock::now() + 10s; Clock::now() < limit && (window->pictureSize().first <= 0 || window->environment().renderer.empty());)
        pumpFor(*window, 10ms);
    format = validate(*window, *backend, why);
    if (!format) std::cerr << "The images of the card are copied by the processor: " << why << '\n';
#else
    pumpFor(*window, 500ms);  // the system finishes showing the window before anything is measured in it
#endif
    if (const auto proof = window->qualifyOverlay(); !proof) {
        std::cerr << "This display cannot draw the interface over the scene: " << proof.error() << '\n';
        return 77;
    }
    window->holdSurface(false);

    // Before the application, which outlives nothing of what its callbacks use.
    Page page;
    Shared shared;
    auto queue = std::make_shared<gfx::SceneInputQueue>(512);
    gfx::InputRouter router{queue};
    App app{webfront::WebFrontConfig{.port = "0"}};
    gfx::RegionChannel<App> regions{router, [&shared] { return shared.get(); }};
    regions.install(app);
    installCommands(app, *backend, page, shared, [&toolkit, &window](bool on) { toolkit.fullscreen(*window, on); });
    app.start();
    const auto port = ServerOnly::port();
    if (port.empty()) {
        std::cerr << "The interface could not be served.\n";
        return 1;
    }

    gfx::AttachOptions attach;
#if defined(_WIN32) || defined(__APPLE__)
    attach.capabilities = {.preferred = {gfx::Composition::overlay, gfx::Presentation::nativeTarget, gfx::InputRouting::regions}, .fallbacks = {}};
#else
    const auto presentation = format ? gfx::Presentation::imageImport : gfx::Presentation::cpuImageCopy;
    attach.capabilities = {.preferred = {gfx::Composition::overlay, presentation, gfx::InputRouting::regions}, .fallbacks = {{gfx::Composition::overlay, gfx::Presentation::cpuImageCopy, gfx::InputRouting::regions}}};
#endif
    attach.url = "http://127.0.0.1:" + port + "/index.html";
    attach.proofs = app.viewProofs();
    auto attaching = gfx::attachDesktop(window->interfaceLoop().executor(), window, std::move(attach));
    while (attaching.wait_for(0s) != std::future_status::ready)
        pumpFor(*window, 5ms);
    auto attached = attaching.get();
    if (!attached) {
        std::cerr << "The window lends no surface: " << attached.error().message << '\n';
        return 1;
    }
    const auto session = std::make_shared<gfx::Session>(std::move(*attached));
    backend->presentAs(session->selection().configuration.presentation == gfx::Presentation::imageImport ? format : std::nullopt);
    {
        const std::scoped_lock lock{shared.mutex};
        shared.session = session;
    }
    window->routeInputs({.router = &router, .synchronize = [&regions] { return regions.synchronize(); }});
    if (!options.input.empty()) backend->open(options.input, "");

    int status = 0;
    {
        Loop loop{session->surface(), *backend, *queue};
        for (int step = 0; step <= 24 && !window->closed(); ++step) {  // the window appears
            toolkit.opacity(*window, step / 24.0);
            pumpFor(*window, 12ms);
        }
#if !defined(_WIN32) && !defined(__APPLE__)
        if (!options.script.empty()) status = Scenario{*window, *backend, options.recordDirectory.empty() ? "." : options.recordDirectory}.play(options.script);
        else
#else
        if (!options.script.empty()) std::cerr << "Scenarios are recorded on Linux only.\n";
#endif
            while (!window->closed()) pumpFor(*window, 20ms);
        window->routeInputs({});
        window->close();
        window->pump();
        loop.stop();
    }
    app.shutdown();
    {
        const std::scoped_lock lock{shared.mutex};
        shared.session.reset();
    }
    static_cast<void>(session->awaitIdle(3s));
    return status;
}

}  // namespace scanforge::viewer
