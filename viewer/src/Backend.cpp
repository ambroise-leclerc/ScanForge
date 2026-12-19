module;
#include "Backend.hpp"
#include "Images.hpp"
module scanforge.viewer;

import std;
import scanforge;
import :camera;
import :catalogue;
import :engine;
import :scene;

namespace fs = std::filesystem;

namespace scanforge::viewer {

namespace {
using Clock = std::chrono::steady_clock;

double smooth(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

#if defined(_WIN32)
constexpr const char* homeVariable = "USERPROFILE";
#else
constexpr const char* homeVariable = "HOME";
#endif

class ViewerBackend final : public Backend {
   public:
    explicit ViewerBackend(int millions) : askedBudget(millions) {}
    ~ViewerBackend() override {
        openCancellation.cancel();
        opener = {};
        if (scene) scene->releaseMemory(engine);
        scene.reset();
        graveyard.clear();
    }
    std::string start() {
        auto why = engine.start();
        if (!why.empty()) return why;
        engine.setPalettes(paletteTable());
        budget = askedBudget > 0 ? static_cast<std::uint64_t>(askedBudget) * 1'000'000 : std::min<std::uint64_t>(engine.memoryBudget() * 7 / 10, 160'000'000);
        showGalaxy();
        return {};
    }

    std::string deviceName() const override { return engine.deviceName(); }
    std::vector<PixelFormat> exportableFormats(const std::vector<PixelFormat>& accepted) override { return engine.exportableFormats(accepted); }
    std::expected<SharedImage, std::string> renderProbe(const PixelFormat& f, std::uint32_t& colour, std::function<void()>& released) override { return engine.renderProbe(f, colour, released); }
    void presentAs(std::optional<PixelFormat> f) override { engine.presentAs(f); }
    void releaseWindow() override { engine.releaseWindow(); }

    // ------------------------------------------------------------------------------------------------- from any thread

    void input(const PointerInput& event) override {
        const std::scoped_lock lock{mutex};
        inputs.push_back(event);
    }
    void open(const std::string& uri, const std::string& title) override {
        post([this, uri, title] { beginOpen(uri, title); });
    }
    void home() override {
        post([this] { beginOpen("", ""); });
    }
    void set(const ViewSettings& next) override {
        post([this, next] { apply(next); });
        const std::scoped_lock lock{mutex};
        asked = next;
    }
    ViewSettings settings() const override {
        const std::scoped_lock lock{mutex};
        return asked;
    }
    void showClasses(const std::vector<int>& hidden) override {
        post([this, hidden] {
            visible.fill(~0U);
            for (const auto c : hidden)
                if (c >= 0 && c < 256) visible[static_cast<std::size_t>(c >> 5)] &= ~(1U << (c & 31));
            dirty = true;
        });
    }
    void setPanels(std::vector<PagePanel> next) override {
        const std::scoped_lock lock{mutex};
        askedPanels = std::move(next);
        panelsChanged = true;
    }
    void walk(double right, double ahead, double up) override {
        post([this, right, ahead, up] { camera.walk({right, ahead, up}); });
    }
    void viewpoint(const std::string& name) override {
        post([this, name] { look(name); });
    }
    void tour(bool playing) override {
        post([this, playing] {
            touring = playing;
            tourStep = 0;
            tourWait = 0;
            if (!playing) camera.setAutoRotate(view_.rotation * std::numbers::pi / 180);
        });
    }
    void measureTool(int next) override {
        post([this, next] {
            if (next != 0 && !measures.empty() && measures.back().points.empty()) measures.pop_back();
            tool = next;
            if (tool != 0) measures.push_back({tool, {}});
            dirty = true;
        });
    }
    void clearMeasures() override {
        post([this] {
            measures.clear();
            if (tool != 0) measures.push_back({tool, {}});
            dirty = true;
        });
    }
    void undoMeasure() override {
        post([this] {
            while (!measures.empty() && measures.back().points.empty()) measures.pop_back();
            if (!measures.empty()) measures.back().points.pop_back();
            if (tool != 0 && measures.empty()) measures.push_back({tool, {}});
            dirty = true;
        });
    }
    void setBudget(double millions) override {
        post([this, millions] {
            budget = static_cast<std::uint64_t>(std::clamp(millions, 1.0, static_cast<double>(engine.memoryBudget()) * 1e-6) * 1e6);
            dirty = true;
        });
    }
    std::string takePicture() override {
        const char* home = std::getenv(homeVariable);
        auto directory = fs::path(home ? home : ".") / "Pictures" / "ScanForge";
        std::error_code error;
        fs::create_directories(directory, error);
        if (error) directory = fs::temp_directory_path();
        const auto path = (directory / std::format("ScanForge-{:%Y%m%d-%H%M%S}.png", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()))).string();
        post([this, path] { picture = path; });
        return path;
    }
    std::vector<CatalogueEntry> catalogue() const override {
        std::vector<CatalogueEntry> out;
        for (const auto& p : places()) {
            out.push_back(p.entry);
            out.back().thumbnail = "thumbnails/" + p.entry.id + ".webp";
        }
        return out;
    }
    std::vector<FileEntry> listFiles(const std::string& directory, std::string& absolute) const override {
        std::error_code error;
        const char* home = std::getenv(homeVariable);
        fs::path where = directory.empty() ? fs::path(home ? home : "/") : fs::path(directory);
        where = fs::weakly_canonical(where, error);
        absolute = where.string();
        std::vector<FileEntry> out;
        for (auto it = fs::directory_iterator(where, fs::directory_options::skip_permission_denied, error); !error && it != fs::directory_iterator(); it.increment(error)) {
            const auto name = it->path().filename().string();
            std::error_code ignored;
            const bool isDirectory = it->is_directory(ignored);
            if (name.starts_with(".")) continue;
            FileEntry e{.name = name, .path = it->path().string(), .directory = isDirectory, .cloud = false, .size = 0};
            if (isDirectory)
                e.cloud = fs::exists(it->path() / "ept.json", ignored) || fs::exists(it->path() / "tileset.json", ignored) || (fs::exists(it->path() / "metadata.json", ignored) && fs::exists(it->path() / "octree.bin", ignored));
            else {
                if (!isSupportedFile(it->path())) continue;
                e.cloud = true;
                e.size = static_cast<double>(it->file_size(ignored));
            }
            out.push_back(std::move(e));
        }
        std::ranges::sort(out, [](const FileEntry& a, const FileEntry& b) {
            return std::tuple{!a.cloud && a.directory, io::lower(a.name)} < std::tuple{!b.cloud && b.directory, io::lower(b.name)};
        });
        return out;
    }
    void fixedStep(double seconds) override {
        post([this, seconds] { step = seconds; });
    }
    bool settled() const override { return isSettled.load(); }

    // ---------------------------------------------------------------------------------------- from the thread that draws

    bool frame(std::uint32_t width, std::uint32_t height, double ratio, const Present& present) override {
        const auto began = Clock::now();
        const double wall = std::chrono::duration<double>(began - last).count();
        last = began;
        const double dt = step > 0 ? step : std::clamp(wall, 0.001, 0.05);
        time += dt;
        if (width != size.first || height != size.second) dirty = true, cut = true;
        size = {width, height};
        pixelRatio = ratio;

        run();
        handleInputs();
        animate(dt);
        const bool moved = camera.update(dt);
        const auto view = currentView();
        if (moved) stillFrames = 0;

        std::vector<DrawNode> nodes;
        bool changing = false;
        if (scene) {
            // Moving, the frame must fit in its time; still, the detail may cost more: these frames are not awaited by anyone.
            const double aim = stillFrames > 12 ? 14.0 : 11.5;
            // Only the number of points is traded for time: close to a coarse node it is the size of its points that costs, and less
            // detail would make them larger still.
            if (gpuSmooth > aim * 1.12 && scene->stats().drawnPoints > 25'000'000) threshold = std::min(threshold * 1.035, 5.0);
            else if (gpuSmooth < aim * 0.8 || scene->stats().drawnPoints < 12'000'000) threshold = std::max(threshold * 0.985, stillFrames > 12 ? 0.62 : 0.85);
            const auto before = scene->stats().drawnNodes;
            scene->update(view, threshold, budget, dt, engine, nodes);
            changing = scene->settling() || scene->stats().drawnNodes != before;
        }
        const bool animated = leaving > 0 || revealing || wave >= 0 || (hoverShown && tool != 0) || dirty;
        const bool still = !moved && !changing && !animated;
        stillFrames = still ? stillFrames + 1 : (moved ? 0 : stillFrames);
        const bool converged = still && quietFrames > 66;
        quietFrames = still ? quietFrames + 1 : 0;
        isSettled = still && quietFrames > 24 && !opening;
        if (converged && !pointerMoved && !panelsMoved && picture.empty()) {
            publish(0, false);
            return false;
        }

        auto look = makeLook(view, still && !panelsMoved);
        if (!picture.empty()) look.glass.clear();
        // A movement on a large screen is drawn with fewer pixels; the first frames at rest bring them back.
        const double pixels = view.width * view.height;
        if (moved && fullMs * pixels / std::max(fullPixels, 1.0) > 12.5 && pixels > mostInMotion && picture.empty()) look.resolution = std::max(std::sqrt(mostInMotion / pixels), 0.5);
        dirty = false;
        panelsMoved = false;
        pointerMoved = false;
        const auto drawn = engine.render(view, look, nodes, present);
        cut = false;
        // A surface is replaced now and then, and the frame that was going to it is lost: only what lasts is worth telling.
        failures = drawn ? 0 : failures + 1;
        if (failures == 5 && onError) onError(drawn.error());
        const auto times = engine.times();
        gpuSmooth = std::lerp(gpuSmooth, times.gpuMs, 0.12);
        if (look.resolution >= 1) fullMs = std::lerp(fullMs, times.gpuMs, 0.3), fullPixels = pixels;
        locate(view);
        if (!picture.empty()) savePicture();
        const double cpu = std::chrono::duration<double, std::milli>(Clock::now() - began).count() - times.waitMs;
        publish(cpu, true);
        return true;
    }

   private:
    struct Measure {
        int kind;
        std::vector<Vec3d> points;  ///< Local.
    };
    struct Opened {
        std::uint64_t ticket;
        std::shared_ptr<Scene> scene;
        std::string uri, title, credit;
    };

    void post(std::function<void()> job) {
        const std::scoped_lock lock{mutex};
        jobs.push_back(std::move(job));
    }
    void run() {
        std::vector<std::function<void()>> now;
        {
            const std::scoped_lock lock{mutex};
            now.swap(jobs);
            if (panelsChanged) {
                panels = askedPanels;
                panelsChanged = false;
                panelsMoved = true;
            }
        }
        for (const auto& job : now)
            job();
        std::erase_if(graveyard, [](const auto& burial) { return burial.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    }

    // ---- scenes

    void bury(std::shared_ptr<Scene> old) {
        // Its threads may wait for the network a little longer: not on this thread.
        graveyard.push_back(std::async(std::launch::async, [held = std::move(old)]() mutable { held.reset(); }));
    }
    /// The openings end in any order: only the last one asked for is wanted.
    void receive(Opened next) {
        if (next.ticket != tickets) bury(std::move(next.scene));
        else arrived = std::move(next);
    }
    /// Lets the previous opening end on its own: it may be waiting for a server.
    void retireOpener() {
        openCancellation.cancel();
        openCancellation = {};
        if (opener.joinable()) graveyard.push_back(std::async(std::launch::async, [old = std::move(opener)]() mutable { old.join(); }));
    }
    void showGalaxy() {
        retireOpener();
        const auto ticket = ++tickets;
        opening = true;
        opener = std::jthread([this, ticket] {
            static const auto galaxy = makeGalaxy(9'000'000);
            auto made = std::make_shared<Scene>(galaxy, nullptr, 4U);
            post([this, ticket, made] { receive({ticket, made, "", "", ""}); });
        });
    }
    void beginOpen(const std::string& uri, const std::string& title) {
        if (uri.empty()) {
            if (current.uri.empty() && !opening) return;
            leaving = std::max(leaving, 1e-3);
            showGalaxy();
            return;
        }
        const auto ticket = ++tickets;
        retireOpener();
        opening = true;
        progress = 0;
        if (onProgress) onProgress("open", 0);
        opener = std::jthread([this, uri, title, ticket, cancellation = openCancellation] {
            OpenOptions options;
            options.cancellation = cancellation;
            options.progress = [this, ticket](std::string_view stage, double f) {
                progress = f;
                if (ticket == tickets && onProgress) onProgress(std::string(stage), f);
            };
            auto source = openSource(uri, options);
            if (!source) {
                post([this, ticket, why = source.error()] {
                    if (ticket != tickets) return;
                    opening = false;
                    if (onError) onError(why);
                    if (!scene) showGalaxy();
                });
                return;
            }
            const auto drape = OrthoDrape::forCloud((*source)->info(), uri, cancellation);
            auto made = std::make_shared<Scene>(*source, drape, uri.starts_with("ign:") ? 20U /* more makes the server of IGN slower */ : io::isRemote(uri) ? 48U : std::max(4U, std::thread::hardware_concurrency() * 3 / 4));
            post([this, ticket, made, uri, title, credit = drape ? drape->credit() : std::string{}] { receive({ticket, made, uri, title, credit}); });
        });
        // What is shown only leaves once something is ready to come: a failure leaves it there.
    }
    void enter() {
        if (scene) {
            scene->releaseMemory(engine);
            bury(std::move(scene));
        }
        current = std::move(*arrived);
        arrived.reset();
        scene = std::move(current.scene);
        opening = false;
        if (const auto& warning = scene->info().warning; !warning.empty() && onError) onError(warning);
        leaving = 0;
        cut = true;
        revealing = true;
        reveal = -1;
        revealWait = 0;
        wave = -1;
        measures.clear();
        tool = 0;
        hovered.reset();
        visible.fill(~0U);
        visible[0] &= ~(1U << 7 | 1U << 18);  // noise, low and high: the page starts with them hidden too
        announced = false;
        touring = false;
        const auto box = scene->localBounds();
        extent = std::max(box.maxExtent(), 1e-6);
        camera.setScene(box);
        const bool galaxy = current.uri.empty();
        auto pose = camera.overview();
        home_ = pose;
        revealCentre = box.center();
        sceneScale = std::hypot(box.size().x, box.size().y) * 0.5;
        if (galaxy) {
            pose = {.target = {0, 0, 0}, .distance = 560, .yaw = 0.6, .pitch = 0.52};
            home_ = pose;
            auto from = pose;
            from.distance = 1500;
            from.pitch = 1.1;
            from.yaw = -0.6;
            camera.jump(from);
            camera.fly(pose, 3.6);
            camera.setAutoRotate(0.035);
            mode = modeFrom = 8;
        } else {
            const auto* place = placeOf(current.uri);
            if (place && place->distance > 0) {
                pose = {.target = scene->toLocal(place->focus), .distance = place->distance, .yaw = place->yaw, .pitch = place->pitch};
                revealCentre = pose.target;
                sceneScale = std::min(sceneScale, place->distance * 1.6);
            } else if (place) pose.yaw = place->yaw, pose.pitch = place->pitch;
            home_ = pose;
            auto from = pose;
            from.distance *= 2.4;
            from.pitch = std::min(1.35, pose.pitch + 0.55);
            from.yaw -= 0.9;
            camera.jump(from);
            camera.fly(pose, 4.2);
            camera.setAutoRotate(view_.rotation * std::numbers::pi / 180);
            view_.sliceLow = 0;
            view_.sliceHigh = 1;
            mode = modeFrom = bestColour();
            view_.colour = mode;
            const std::scoped_lock lock{mutex};
            asked = view_;
        }
    }
    static const Place* placeOf(const std::string& uri) {
        for (const auto& p : places())
            if (p.entry.uri == uri) return &p;
        return nullptr;
    }
    [[nodiscard]] int bestColour() const {
        if (const auto* place = placeOf(current.uri); place && place->colour >= 0) return place->colour;
        const auto& a = scene->info().attributes;
        return a.rgb || !current.credit.empty() ? 0 : a.intensity ? 7 : 1;
    }
    void announce() {
        if (!scene || !onCloud) return;
        const auto& i = scene->info();
        CloudSummary s;
        const auto* place = placeOf(current.uri);
        s.name = i.name;
        s.title = place ? place->entry.title : !current.title.empty() ? current.title : i.name;
        s.format = current.uri.empty() ? "" : i.format;
        s.crs = i.crs;
        s.credit = (place ? place->entry.licence : std::string{}) + (current.credit.empty() || !scene->draped() ? "" : (place ? " · " : "") + current.credit);
        s.uri = current.uri;
        s.points = static_cast<double>(i.points);
        const auto size_ = scene->localBounds().size();
        s.width = size_.x, s.depth = size_.y, s.height = size_.z;
        s.lowest = i.bounds.min.z;
        s.parts = i.parts;
        const bool rgb = scene->coloured();
        for (const auto& [present, mode_] : {std::pair{rgb, 0}, {i.attributes.intensity, 7}, {true, 1}, {i.attributes.intensity, 2}, {i.attributes.classification, 3}, {i.attributes.returns, 4},
                                             {i.attributes.sourceId, 5}, {true, 6}})
            if (present) s.colourings.push_back(mode_);
        const auto ranges = scene->ranges();
        double total = 0;
        for (const auto n : ranges.classes)
            total += n;
        for (int c = 0; c < 256; ++c)
            if (const auto n = ranges.classes[static_cast<std::size_t>(c)]) s.classes.emplace_back(c, static_cast<double>(n) / total);
        std::ranges::sort(s.classes, std::greater{}, [](const auto& c) { return c.second; });
        onCloud(s);
    }

    // ---- what moves by itself

    void animate(double dt) {
        if (arrived && arrived->ticket != tickets) {
            bury(std::move(arrived->scene));
            arrived.reset();
        }
        if (arrived || (opening && leaving > 0)) {
            leaving = scene ? std::min(1.0, leaving + dt / 1.15) : 1;
            if (leaving >= 1 && arrived) enter();
        }
        if (revealing && scene) {
            const auto stats = scene->stats();
            revealWait += dt;
            const bool ready = stats.residentNodes >= 9 || (stats.residentNodes > 0 && (revealWait > 1.6 || !scene->settling()));
            if (reveal < 0 && ready) {
                reveal = 0;
                revealAt = 0;
            }
            if (reveal >= 0) {
                revealAt += dt / (current.uri.empty() ? 2.4 : 3.2);
                const auto box = scene->localBounds();
                const double far = std::hypot(box.size().x, box.size().y) * 0.75 + (revealCentre - box.center()).length();
                const double t = std::clamp(revealAt, 0.0, 1.0);
                // Around the place first, then to the horizon.
                const double near = std::min(far, sceneScale * 2.2);
                reveal = t < 0.78 ? near * std::pow(t / 0.78, 1.7) : std::lerp(near, far * 1.2, std::pow((t - 0.78) / 0.22, 2));
                if (revealAt >= 1) revealing = false;
            }
        }
        if (scene && time - announcedAt > (announced ? 2.0 : 0.25)) {
            const auto ranges = scene->ranges();
            if (ranges.ready) {
                announce();
                announced = true;
            }
            announcedAt = time;
        }
        if (wave >= 0) {
            wave += dt / 1.5;
            if (wave >= 1) wave = -1, modeFrom = mode;
        }
        // The light changes as at dusk, not as with a switch.
        const auto& wanted = themes()[static_cast<std::size_t>(std::clamp(view_.theme, 0, static_cast<int>(themes().size()) - 1))];
        const auto k = static_cast<float>(1 - std::exp(-dt * 4.5));
        float left = 0;
        for (auto [now, to] : {std::pair{&light.top, &wanted.top}, {&light.horizon, &wanted.horizon}, {&light.ground, &wanted.ground}, {&light.accent, &wanted.accent}})
            for (std::size_t c = 0; c < 3; ++c) {
                left = std::max(left, std::abs((*to)[c] - (*now)[c]));
                (*now)[c] += ((*to)[c] - (*now)[c]) * k;
            }
        if (left > 2e-3F) dirty = true;
        else light = wanted;
        light.stars = wanted.stars;
        hoverPulse = std::fmod(hoverPulse + dt * 0.7, 1.0);
        if (touring && scene && !camera.flying()) {
            tourWait -= dt;
            if (tourWait <= 0) nextStop();
        }
    }
    /// The tour goes from a place of the cloud to another, low and then high, always moving.
    void nextStop() {
        const auto box = scene->localBounds();
        std::mt19937 engine_(static_cast<unsigned>(tourStep * 7919 + 11));
        std::uniform_real_distribution<double> uniform(0, 1);
        const double reach = std::min(sceneScale * 0.55, std::hypot(box.size().x, box.size().y) * 0.35);
        auto pose = home_;
        const bool wide = tourStep % 4 == 3;
        const double a = 2.4 * tourStep + 0.5, r = wide ? 0 : reach * (0.25 + 0.75 * uniform(engine_));
        pose.target += Vec3d{std::cos(a) * r, std::sin(a) * r, 0};
        pose.distance = home_.distance * (wide ? 1.15 : 0.30 + 0.35 * uniform(engine_));
        pose.yaw = camera.view().yaw + (uniform(engine_) < 0.5 ? -1 : 1) * (0.7 + 0.8 * uniform(engine_));
        pose.pitch = wide ? 0.62 : 0.24 + 0.28 * uniform(engine_);
        camera.fly(pose, 5.5);
        camera.setAutoRotate(0.06);
        tourWait = 2.2;
        ++tourStep;
    }

    void apply(const ViewSettings& next) {
        if (next.colour != mode && scene && !current.uri.empty()) {
            // The new colours spread from what is looked at.
            modeFrom = mode;
            mode = next.colour;
            wave = 0;
            waveCentre = hovered.value_or(camera.view().target);
        }
        view_ = next;
        if (!touring && !current.uri.empty()) camera.setAutoRotate(next.rotation * std::numbers::pi / 180);
        dirty = true;
    }
    void look(const std::string& name) {
        auto p = camera.destination();
        const double quarter = std::numbers::pi / 2;
        if (name == "overview") p = home_;
        else if (name == "all") p = camera.overview(p.yaw);
        else if (name == "top") p.pitch = 1.56;
        else if (name == "north") p.yaw = quarter;
        else if (name == "low") p.pitch = 0.16;
        else if (name == "closer") p.distance *= 0.5;
        else if (name == "farther") p.distance *= 2;
        else if (name == "left") p.yaw += quarter / 2;
        else if (name == "right") p.yaw -= quarter / 2;
        else return;
        touring = false;
        camera.fly(p, name == "overview" ? 0 : 1.2);
    }

    // ---- gestures

    [[nodiscard]] View currentView() const {
        const auto& p = camera.view();
        View v;
        v.width = static_cast<double>(size.first);
        v.height = static_cast<double>(size.second);
        v.focal = v.height * 0.5 / std::tan(Camera::fieldOfView / 2);
        v.forward = p.forward();
        v.right = p.right();
        v.up = p.up();
        v.eye = p.eye();
        return v;
    }
    /// The point of the cloud under the pointer, from the depth the engine read back.
    void locate(const View& v) {
        hovered.reset();
        if (!pointerInside || !scene) return;
        if (const auto depth = engine.depthAtPointer()) {
            const double x = (pointer.first + 0.5 - v.width / 2) / v.focal, y = -(pointer.second + 0.5 - v.height / 2) / v.focal;
            hovered = v.eye + (v.forward + v.right * x + v.up * y) * *depth;
            hoverDepth = *depth;
        }
    }
    void handleInputs() {
        std::vector<PointerInput> events;
        {
            const std::scoped_lock lock{mutex};
            events.swap(inputs);
        }
        const double focal = currentView().focal;
        for (const auto& e : events) {
            using Kind = PointerInput::Kind;
            switch (e.kind) {
                case Kind::down:
                    contacts[e.contact] = {e.x, e.y, e.x, e.y, e.buttons, time, false};
                    setPointer(e.x, e.y);
                    camera.grab(hovered);
                    touring = false;
                    break;
                case Kind::move: {
                    const auto found = contacts.find(e.contact);
                    if (found == contacts.end()) {
                        setPointer(e.x, e.y);
                        break;
                    }
                    auto& c = found->second;
                    const double dx = e.x - c.x, dy = e.y - c.y;
                    if (std::hypot(e.x - c.startX, e.y - c.startY) > 5 * pixelRatio) c.dragged = true;
                    if (contacts.size() >= 2) {
                        const auto& other = std::ranges::find_if(contacts, [&](const auto& o) { return o.first != e.contact; })->second;
                        const double before = std::hypot(c.x - other.x, c.y - other.y), after = std::hypot(e.x - other.x, e.y - other.y);
                        const double turned = std::atan2(e.y - other.y, e.x - other.x) - std::atan2(c.y - other.y, c.x - other.x);
                        if (before > 1 && after > 1) camera.zoom(before / after, hovered);
                        camera.orbit(std::remainder(turned, 2 * std::numbers::pi), 0);
                        camera.pan(dx / 2, dy / 2, focal);
                    } else if (c.dragged) {
                        if (c.buttons & 1U) camera.orbit(-dx * 2.6 / static_cast<double>(size.second), dy * 2.0 / static_cast<double>(size.second));
                        else camera.pan(dx, dy, focal);
                    }
                    c.x = e.x;
                    c.y = e.y;
                    break;
                }
                case Kind::up:
                case Kind::cancel: {
                    const auto found = contacts.find(e.contact);
                    if (found == contacts.end()) break;
                    const auto c = found->second;
                    contacts.erase(found);
                    camera.release();
                    if (e.kind == Kind::up && !c.dragged && time - c.since < 0.45) click(e, c.buttons);
                    break;
                }
                case Kind::wheel:
                    setPointer(e.x, e.y);
                    touring = false;
                    camera.zoom(std::exp(std::clamp(e.dy, -240.0, 240.0) * 0.0026), hovered);
                    break;
                case Kind::pinch: camera.zoom(1 / std::max(1 + e.dx, 0.2), hovered); break;
                case Kind::twist: camera.orbit(e.dx * std::numbers::pi / 180, 0); break;
                case Kind::leave: pointerInside = false; pointerMoved = true; break;
            }
        }
        hoverShown = pointerInside && contacts.empty() && hovered.has_value();
    }
    void setPointer(double x, double y) {
        pointer = {x, y};
        pointerInside = true;
        pointerMoved = true;
    }
    void click(const PointerInput& e, std::uint32_t buttons) {
        const bool twice = time - clickedAt < 0.40 && std::hypot(e.x - clicked.first, e.y - clicked.second) < 12 * pixelRatio;
        clickedAt = twice ? -1 : time;
        clicked = {e.x, e.y};
        if (!hovered || !(buttons & 1U)) return;
        if (tool != 0) {
            if (measures.empty()) measures.push_back({tool, {}});
            if (twice) {
                if (!measures.back().points.empty() && tool == 1) measures.push_back({tool, {}});
                return;
            }
            if (tool == 2 && measures.back().points.size() >= 2) measures.push_back({tool, {}});
            measures.back().points.push_back(*hovered);
            dirty = true;
            return;
        }
        if (twice) {
            auto p = camera.view();
            p.target = *hovered;
            p.distance = std::max(hoverDepth * 0.32, extent * 1e-4);
            camera.fly(p);
        }
    }

    // ---- the image

    [[nodiscard]] Look makeLook(const View& v, bool still) {
        Look l;
        const auto& theme = light;
        const auto colour = [](const std::array<float, 3>& c) { return Vec4f{c[0], c[1], c[2], 1}; };
        l.skyTop = colour(theme.top), l.skyHorizon = colour(theme.horizon), l.skyGround = colour(theme.ground), l.accent = colour(theme.accent);
        l.stars = theme.stars;
        l.modeA = static_cast<std::uint32_t>(modeFrom), l.modeB = static_cast<std::uint32_t>(mode);
        l.palette = static_cast<std::uint32_t>(std::clamp(view_.palette, 0, 7));
        const bool galaxy = current.uri.empty();
        if (wave >= 0) {
            const double reach = std::max(extent, sceneScale) * 1.6;
            l.waveCentre = waveCentre;
            l.waveRadius = std::pow(wave, 2.2) * reach + wave * camera.view().distance * 1.2;
            l.waveWidth = std::max(l.waveRadius * 0.14, camera.view().distance * 0.05);
        }
        if (revealing || !scene) {
            l.revealCentre = revealCentre;
            l.revealRadius = std::max(reveal, 0.0);
            l.revealWidth = std::max(std::max(reveal, 0.0) * 0.28, sceneScale * 0.12);
            l.revealLift = sceneScale * (galaxy ? 0.30 : 0.16);
        }
        if (leaving > 0) {
            l.scatter = smooth(leaving) * 0.999 + 0.001;
            l.revealCentre = galaxy ? Vec3d{} : camera.view().target;
        }
        if (scene) {
            const auto ranges = scene->ranges();
            const auto box = scene->localBounds();
            l.elevationLow = ranges.low, l.elevationHigh = ranges.high;
            l.intensityLow = ranges.intensityLow, l.intensityHigh = ranges.intensityHigh;
            const double top = std::max(ranges.high + (ranges.high - ranges.low) * 0.35, ranges.low + 1), bottom = ranges.low - (ranges.high - ranges.low) * 0.02;
            if (view_.sliceLow > 0.001) l.sliceLow = std::lerp(bottom, top, view_.sliceLow);
            if (view_.sliceHigh < 0.999) l.sliceHigh = std::lerp(bottom, top, view_.sliceHigh);
            static_cast<void>(box);
        }
        l.sceneScale = std::max(std::min(sceneScale, camera.view().distance * 3), 1e-6);
        l.pointScale = galaxy ? 0.0F : static_cast<float>(1.5 * view_.pointSize);
        l.shade = galaxy ? 0.0F : static_cast<float>(view_.shade);
        l.saturation = static_cast<float>(view_.saturation);
        l.gamma = static_cast<float>(1 / std::max(view_.gamma, 0.2));
        l.fog = galaxy ? 0.0F : static_cast<float>(view_.haze * 0.5);
        l.bloom = static_cast<float>(view_.glow * (galaxy ? 1.1 : 1.0));
        l.aperture = galaxy ? 0.16F : static_cast<float>(view_.tiltShift * 2.2);
        l.focusDistance = camera.view().distance;
        l.visible = visible;
        if (hoverShown && tool != 0 && hovered) {
            l.hover = *hovered;
            l.hoverRadius = hoverDepth / v.focal * 13 * pixelRatio;
            l.hoverPulse = static_cast<float>(hoverPulse);
        }
        l.pointerX = pointerInside ? pointer.first : -1000;
        l.pointerY = pointerInside ? pointer.second : -1000;
        l.time = static_cast<float>(time);
        l.still = still;
        l.cut = cut;
        const auto k = static_cast<float>(pixelRatio);
        for (const auto& p : panels)
            l.glass.push_back({{p.x * k, p.y * k, p.width * k, p.height * k}, {p.radius * k, p.blur, p.refraction * k, p.opacity}, {p.red, p.green, p.blue, p.strength}});
        labels.clear();
        for (const auto& m : measures)
            draw(m, v, l);
        return l;
    }
    struct Projected {
        double x, y, depth;
    };
    [[nodiscard]] static std::optional<Projected> project(const Vec3d& p, const View& v) {
        const auto to = p - v.eye;
        const double z = to.dot(v.forward);
        if (z <= 1e-6) return std::nullopt;
        return Projected{v.width / 2 + to.dot(v.right) / z * v.focal, v.height / 2 - to.dot(v.up) / z * v.focal, z};
    }
    void segment(const Vec3d& a, const Vec3d& b, const View& v, Look& l, const Vec4f& colour, double width) const {
        auto p = a, q = b;
        // What is behind the eye is cut off.
        const double near = camera.view().distance * 1e-3, za = (p - v.eye).dot(v.forward), zb = (q - v.eye).dot(v.forward);
        if (za < near && zb < near) return;
        if (za < near) p = p + (q - p) * ((near - za) / (zb - za));
        if (zb < near) q = q + (p - q) * ((near - zb) / (za - zb));
        const auto s = project(p, v), t = project(q, v);
        if (!s || !t) return;
        l.lines.push_back({{static_cast<float>(s->x), static_cast<float>(s->y), static_cast<float>(t->x), static_cast<float>(t->y)},
                           {static_cast<float>(s->depth), static_cast<float>(t->depth), static_cast<float>(width * pixelRatio), 0}, colour});
    }
    void label(const Vec3d& at, double value, double kind, const View& v) {
        const auto p = project(at, v);
        const bool shown = p && p->x > 0 && p->y > 0 && p->x < v.width && p->y < v.height;
        labels.push_back({p ? p->x / pixelRatio : 0, p ? p->y / pixelRatio : 0, shown ? 1.0 : 0.0, value, kind});
    }
    void draw(const Measure& m, const View& v, Look& l) {
        const auto accent = l.accent;
        const Vec4f white{1, 1, 1, 1};
        auto points = m.points;
        const bool open = tool == m.kind && &m == &measures.back() && !points.empty();
        if (open && hoverShown && hovered && !(m.kind == 2 && points.size() >= 2)) points.push_back(*hovered);
        double total = 0;
        if (m.kind == 2) {
            if (points.size() >= 2) {
                const auto &a = points[0], &b = points[1];
                const auto &low = a.z < b.z ? a : b, &high = a.z < b.z ? b : a;
                const Vec3d corner{low.x, low.y, high.z};
                segment(low, corner, v, l, accent, 1.8);
                segment(corner, high, v, l, white, 1.1);
                segment(low, high, v, l, {1, 1, 1, 0.45F}, 0.9);
                label((low + corner) * 0.5, high.z - low.z, 3, v);
                label((corner + high) * 0.5, std::hypot(high.x - low.x, high.y - low.y), 1, v);
            }
        } else
            for (std::size_t i = 1; i < points.size(); ++i) {
                const double d = (points[i] - points[i - 1]).length();
                total += d;
                segment(points[i - 1], points[i], v, l, accent, 1.8);
                label((points[i - 1] + points[i]) * 0.5, d, 1, v);
            }
        for (const auto& p : m.points) {
            segment(p, p, v, l, white, 4.2);
            segment(p, p, v, l, accent, 2.6);
            label(p, 0, 0, v);
        }
        if (m.kind == 1 && points.size() > 2) label(points.back(), total, 2, v);
    }
    void savePicture() {
        std::uint32_t w = 0, h = 0;
        auto pixels = engine.readImage(w, h);
        const auto path = std::exchange(picture, {});
        dirty = true;
        if (pixels.empty()) return;
        graveyard.push_back(std::async(std::launch::async, [this, path, w, h, image = std::move(pixels)] {
            if (!writePicture(path, static_cast<int>(w), static_cast<int>(h), image.data()) && onError) onError(std::format("{}: cannot be written", path));
        }));
    }

    void publish(double cpu, bool presented) {
        const auto now = Clock::now();
        const double since = std::chrono::duration<double>(now - rateAt).count();
        // The pace while images follow each other: a scene at rest draws none, which is not slowness.
        if (presented) {
            const double gap = std::chrono::duration<double>(now - shownAt).count();
            if (gap > 0 && gap < 0.25) paceSmooth = paceSmooth > 0 ? std::lerp(paceSmooth, gap, 0.06) : gap;
            rate = paceSmooth > 0 ? 1 / paceSmooth : 0;
            shownAt = now;
        }
        if (since > 0.5) {
            const auto network = io::networkStats();
            networkRate = static_cast<double>(network.bytes - networkBefore) / since;
            networkBefore = network.bytes;
            rateAt = now;
        }
        if (presented) cpuSmooth = std::lerp(cpuSmooth, cpu, 0.1);
        if (!onFrame || (!presented && now - publishedAt < std::chrono::milliseconds(120))) return;
        publishedAt = now;
        Telemetry t;
        const auto times = engine.times();
        t.time = time;
        t.framesPerSecond = rate;
        t.gpuMs = times.gpuMs, t.pointsMs = times.pointsMs, t.cpuMs = cpuSmooth;
        if (scene) {
            const auto s = scene->stats();
            t.drawnPoints = static_cast<double>(s.drawnPoints), t.residentPoints = static_cast<double>(s.residentPoints);
            t.drawnNodes = s.drawnNodes, t.knownNodes = s.known, t.loading = s.loading, t.waiting = s.waiting;
            t.detail = s.detail < 1e200 ? s.detail : 0;
        }
        t.videoMemory = static_cast<double>(engine.memoryUsed());
        const auto network = io::networkStats();
        t.networkRate = networkRate, t.networkTotal = static_cast<double>(network.bytes), t.cacheTotal = static_cast<double>(network.cachedBytes);
        t.samples = presented ? times.samples : 64;
        const auto& p = camera.view();
        t.yaw = p.yaw, t.pitch = p.pitch, t.distance = p.distance;
        const double focal = currentView().focal;
        t.metresPerPixel = p.distance / focal * pixelRatio;
        if (hovered && scene && pointerInside) {
            const auto c = scene->toCloud(*hovered);
            t.hover = 1, t.hoverX = c.x, t.hoverY = c.y, t.hoverZ = c.z;
        }
        t.width = static_cast<double>(size.first) / pixelRatio, t.height = static_cast<double>(size.second) / pixelRatio;
        t.budget = static_cast<double>(budget);
        t.flying = camera.flying() ? 1 : 0;
        t.progress = opening ? progress.load() : 1;
        t.state = opening ? 1 : revealing ? 2 : current.uri.empty() ? 0 : 3;
        t.presented = presented ? 1 : 0;
        t.onScene = pointerInside ? 1 : 0;
        onFrame(t, labels);
    }

    Engine engine;
    Camera camera;
    std::shared_ptr<Scene> scene;
    Opened current{};
    std::optional<Opened> arrived;
    std::vector<std::future<void>> graveyard;
    std::atomic<std::uint64_t> tickets{0};
    io::Cancellation openCancellation;
    std::atomic<double> progress{0};
    int askedBudget;
    std::uint64_t budget{50'000'000};

    mutable std::mutex mutex;
    std::vector<std::function<void()>> jobs;
    std::vector<PointerInput> inputs;
    std::vector<PagePanel> askedPanels, panels;
    bool panelsChanged{false}, panelsMoved{false};
    ViewSettings asked;

    // Of the thread that draws.
    ViewSettings view_;
    Theme light{themes().front()};  ///< The one shown, on its way to the one chosen.
    std::array<std::uint32_t, 8> visible{~0U, ~0U, ~0U, ~0U, ~0U, ~0U, ~0U, ~0U};
    Clock::time_point last{Clock::now()}, rateAt{Clock::now()}, publishedAt{};
    double time{0}, step{0}, rate{0}, cpuSmooth{0}, gpuSmooth{6}, networkRate{0};
    std::uint64_t networkBefore{0};
    Clock::time_point shownAt{};
    double paceSmooth{0}, fullMs{0}, fullPixels{1};
    static constexpr double mostInMotion = 2.7e6;
    int stillFrames{0}, quietFrames{0};
    std::pair<std::uint32_t, std::uint32_t> size{0, 0};
    double pixelRatio{1}, threshold{1.2};
    bool opening{false}, revealing{false}, announced{false}, cut{true}, dirty{true};
    double leaving{0}, reveal{-1}, revealAt{0}, revealWait{0}, announcedAt{0}, wave{-1};
    Vec3d revealCentre, waveCentre;
    Pose home_;
    double sceneScale{100}, extent{100};
    int mode{8}, modeFrom{8};
    bool touring{false};
    int tourStep{0};
    double tourWait{0};
    struct Contact {
        double x, y, startX, startY;
        std::uint32_t buttons;
        double since;
        bool dragged;
    };
    std::map<std::uint64_t, Contact> contacts;
    std::pair<double, double> pointer{-1000, -1000}, clicked{};
    bool pointerInside{false}, pointerMoved{false}, hoverShown{false};
    double clickedAt{-1}, hoverDepth{0}, hoverPulse{0};
    std::optional<Vec3d> hovered;
    int tool{0};
    std::vector<Measure> measures;
    std::vector<MeasureLabel> labels;
    std::string picture;
    int failures{0};
    std::atomic<bool> isSettled{false};
    std::jthread opener;  ///< Last: it uses what is above.
};
}  // namespace

std::unique_ptr<Backend> makeBackend(std::string& why, int budgetMillions) {
    auto made = std::make_unique<ViewerBackend>(budgetMillions);
    why = made->start();
    return made;
}

}  // namespace scanforge::viewer
