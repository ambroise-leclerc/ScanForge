module scanforge.viewer;

import std;
import scanforge;
import :scene;

namespace scanforge::viewer {

namespace {
/// Orders the points of a node along a Morton curve: neighbours in space are neighbours in memory, and in the tiles of the
/// frame buffer the shader writes.
std::vector<std::uint32_t> curveOrder(const std::vector<GpuPoint>& points) {
    const auto spread = [](std::uint32_t v) {
        v &= 0x3FF;
        v = (v | v << 16) & 0x030000FF;
        v = (v | v << 8) & 0x0300F00F;
        v = (v | v << 4) & 0x030C30C3;
        return (v | v << 2) & 0x09249249;
    };
    std::vector<std::uint64_t> keys(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        const std::uint64_t code = spread(p.x >> 6U) | spread(p.y >> 6U) << 1 | spread(p.z >> 6U) << 2;
        keys[i] = code << 32 | i;
    }
    std::ranges::sort(keys);
    std::vector<std::uint32_t> order(points.size());
    for (std::size_t i = 0; i < keys.size(); ++i)
        order[i] = static_cast<std::uint32_t>(keys[i]);
    return order;
}
/// The points of an octant lie on surfaces: their number over the area of the cells of a 32 x 32 x 32 grid that they occupy gives
/// their mean distance.
void measureDensity(const std::vector<GpuPoint>& points, double side, double spacing, std::array<std::uint8_t, 8>& out) {
    std::bitset<32 * 32 * 32> seen;
    std::array<double, 8> count{}, cells{};
    for (const auto& p : points) {
        const auto octant = static_cast<std::size_t>(p.x >> 15U) | static_cast<std::size_t>(p.y >> 15U) << 1 | static_cast<std::size_t>(p.z >> 15U) << 2;
        const auto cell = static_cast<std::size_t>(p.x >> 11U) | static_cast<std::size_t>(p.y >> 11U) << 5 | static_cast<std::size_t>(p.z >> 11U) << 10;
        ++count[octant];
        if (!seen[cell]) seen[cell] = true, ++cells[octant];
    }
    for (std::size_t o = 0; o < 8; ++o) {
        if (count[o] < 8) continue;
        const double apart = side / 32 * std::sqrt(cells[o] / count[o]);
        out[o] = static_cast<std::uint8_t>(std::clamp(std::lround(2 * std::log2(spacing / apart)), 0L, 15L));
    }
}
}  // namespace

Scene::Scene(std::shared_ptr<NodeSource> from, std::shared_ptr<OrthoDrape> images, unsigned count) : source(std::move(from)), drape(std::move(images)) {
    const auto& i = source->info();
    center = i.bounds.center();
    scale = i.axisScale;
    for (const auto& root : source->roots())
        roots.push_back(add(root));
    for (unsigned t = 0; t < count; ++t)
        threads.emplace_back([this](const std::stop_token& stop) { work(stop); });
}

Scene::~Scene() {
    source->cancel();
    for (auto& t : threads)
        t.request_stop();
    wake.notify_all();
    threads.clear();
}

Box3d Scene::localBounds() const { return {toLocal(info().bounds.min), toLocal(info().bounds.max)}; }

std::string Scene::lastError() const {
    const std::scoped_lock lock{mutex};
    return error;
}

Scene::Ranges Scene::ranges() const {
    const std::scoped_lock lock{mutex};
    return range;
}

std::uint32_t Scene::add(const NodeDesc& desc) {
    Item item;
    item.desc = desc;
    const auto low = toLocal(desc.box.min), high = toLocal(desc.box.max);
    item.boxCenter = (low + high) * 0.5;
    item.boxHalf = (high - low) * 0.5;
    item.count = static_cast<std::uint32_t>(std::min<std::uint64_t>(desc.points, 1U << 30));
    items.push_back(std::move(item));
    return static_cast<std::uint32_t>(items.size() - 1);
}

/// Of a worker: reads a node, colours it, and packs it for the card.
io::Result<Scene::Packed> Scene::read(const NodeDesc& node) {
    // The photograph is asked for while the points come: both servers are slower than this machine.
    if (drape && !(source->info().attributes.rgb && hasColour && !drapeUsed)) drape->prefetch(node);
    auto batch = source->load(node);
    if (!batch) return std::unexpected(batch.error());
    auto& b = *batch;
    // Some surveys declare colours and leave them at zero: those have none.
    if (std::ranges::all_of(b.rgb, [](auto c) { return c == 0; })) b.rgb.clear();
    if (!b.rgb.empty()) hasColour = true;
    else if (drape && drape->colour(b, node)) hasColour = drapeUsed = true;
    Packed out;
    out.regular = node.regular;
    auto corner = node.origin;
    Vec3d side{node.size, node.size, node.size};
    if (!node.regular) {  // a tile: the box of its points, not of its volume
        const auto box = b.bounds();
        corner = box.min;
        side = box.size() + Vec3d{1e-9, 1e-9, 1e-9};
    }
    out.origin = toLocal(corner);
    out.extent = side * scale;
    out.spacing = node.spacing * scale.x;
    if (!node.regular && b.size() > 32) {
        // Without a regular grid, the points say how far apart they are: they cover a surface.
        auto s = std::array{out.extent.x, out.extent.y, out.extent.z};
        std::ranges::sort(s);
        out.spacing = std::sqrt(s[1] * s[2] / static_cast<double>(b.size()));
    }
    const auto q = [](double v, double low, double size) { return static_cast<std::uint16_t>(std::clamp((v - low) / size * 65535.0 + 0.5, 0.0, 65535.0)); };
    std::vector<GpuPoint> points(b.size());
    for (std::size_t i = 0; i < b.size(); ++i) {
        const auto& p = b.positions[i];
        points[i] = {q(p.x, corner.x, side.x), q(p.y, corner.y, side.y), q(p.z, corner.z, side.z), b.intensity.empty() ? std::uint16_t{0x8000} : b.intensity[i],
                     (b.rgb.empty() ? 0xB4B4B4U : b.rgb[i] & 0xFFFFFFU) | (b.classification.empty() ? 0U : static_cast<std::uint32_t>(b.classification[i]) << 24),
                     (b.returns.empty() ? 0x11U : static_cast<std::uint32_t>(b.returns[i])) | (b.sourceId.empty() ? 0U : static_cast<std::uint32_t>(b.sourceId[i] & 255U) << 8)};
    }
    learn(b, node.key.depth);
    measureDensity(points, std::max({out.extent.x, out.extent.y, out.extent.z}), out.spacing, out.density);
    const auto order = curveOrder(points);
    out.points.resize(points.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        out.points[i] = points[order[i]];
    return out;
}

void Scene::learn(const PointBatch& b, int depth) {
    if (b.empty()) return;
    std::array<std::uint32_t, 256> classes{};
    for (const auto c : b.classification)
        ++classes[c];
    const std::scoped_lock lock{mutex};
    for (std::size_t c = 0; c < classes.size(); ++c)
        range.classes[c] += classes[c];
    if (learnt > 400'000 || (depth > 3 && range.ready)) return;
    const auto step = std::max<std::size_t>(1, b.size() / 8192);
    for (std::size_t i = 0; i < b.size(); i += step) {
        if (!b.classification.empty() && (b.classification[i] == 7 || b.classification[i] == 18)) continue;  // noise
        heights.push_back(static_cast<float>((b.positions[i].z - center.z) * scale.z));
        if (!b.intensity.empty()) intensities.push_back(b.intensity[i]);
    }
    learnt += b.size() / step;
    const auto at = [](std::vector<float>& v, double f) {
        const auto n = v.begin() + static_cast<std::ptrdiff_t>(static_cast<double>(v.size() - 1) * f);
        std::nth_element(v.begin(), n, v.end());
        return static_cast<double>(*n);
    };
    if (!heights.empty()) {
        range.low = at(heights, 0.01);
        range.high = std::max(at(heights, 0.985), range.low + 1e-6);
        range.ready = true;
    }
    if (!intensities.empty()) {
        range.intensityLow = at(intensities, 0.02);
        range.intensityHigh = std::max(at(intensities, 0.97), range.intensityLow + 1);
    }
}

void Scene::work(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
        std::pair<Request, NodeDesc> job;
        {
            std::unique_lock lock{mutex};
            if (!wake.wait(lock, stop, [&] { return !requests.empty(); })) return;
            job = std::move(requests.back());
            requests.pop_back();
        }
        Loaded done{.item = job.first.item, .expand = job.first.expand, .packed = Packed{}, .children = {}};
        try {
            if (done.expand) {
                if (auto children = source->expand(job.second)) done.children = std::move(*children);
                else done.packed = std::unexpected(children.error());
            } else
                done.packed = read(job.second);
        } catch (const std::exception& failure) {
            done.packed = std::unexpected(std::string(failure.what()));
        }
        const std::scoped_lock lock{mutex};
        if (!done.packed && !stop.stop_requested()) error = done.packed.error();
        finished.push_back(std::move(done));
    }
}

/// Takes what the threads finished.
void Scene::integrate() {
    std::vector<Loaded> done;
    {
        const std::scoped_lock lock{mutex};
        done.swap(finished);
        // What they have not started is asked again, or not, by this frame.
        for (const auto& [request, desc] : requests) {
            auto& item = items[request.item];
            (request.expand ? item.hierarchy : item.content) = State::idle;
            --inFlight;
        }
        requests.clear();
    }
    for (auto& d : done) {
        --inFlight;
        auto& state = d.expand ? items[d.item].hierarchy : items[d.item].content;
        if (!d.packed) {
            auto& item = items[d.item];
            state = ++item.retries < 3 ? State::idle : State::failed;
            if (state == State::failed) ++statistics.failed;
            continue;
        }
        if (d.expand) {
            state = State::resident;
            for (const auto& child : d.children) {
                const auto index = add(child);
                items[d.item].children.push_back(index);
            }
        } else {
            auto& item = items[d.item];
            item.packed = std::move(*d.packed);
            item.count = static_cast<std::uint32_t>(item.packed.points.size());
            item.content = State::ready;
        }
    }
}

/// Frees the resident node used the longest ago, unless this frame or the last ones used it.
bool Scene::makeRoom(PointMemory& memory) {
    if (resident.empty()) return false;
    std::size_t oldest = 0;
    for (std::size_t i = 1; i < resident.size(); ++i)
        if (items[resident[i]].used < items[resident[oldest]].used) oldest = i;
    auto& item = items[resident[oldest]];
    if (item.used + 30 > frame) return false;
    memory.release(item.slice);
    statistics.residentPoints -= item.slice.count;
    item.slice = {};
    item.packed = {};
    item.content = State::idle;
    item.fade = 0;
    resident[oldest] = resident.back();
    resident.pop_back();
    return true;
}

void Scene::releaseMemory(PointMemory& memory) {
    for (const auto i : resident)
        memory.release(items[i].slice);
    resident.clear();
    statistics = {};
}

void Scene::update(const View& view, double pixels, std::uint64_t budget, double dt, PointMemory& memory, std::vector<DrawNode>& out) {
    ++frame;
    out.clear();
    integrate();
    statistics.drawnPoints = 0;
    statistics.drawnNodes = 0;
    statistics.waiting = 0;
    statistics.detail = 1e300;
    fading = false;

    const double tanX = view.width * 0.5 / view.focal, tanY = view.height * 0.5 / view.focal;
    const double secX = std::hypot(1.0, tanX), secY = std::hypot(1.0, tanY);
    const auto reach = [](const Vec3d& axis, const Vec3d& half) { return std::abs(axis.x) * half.x + std::abs(axis.y) * half.y + std::abs(axis.z) * half.z; };
    /// The distance of the points of a node on the screen; nothing when it cannot be seen.
    const auto measure = [&](const Item& item) -> std::optional<double> {
        const auto to = item.boxCenter - view.eye;
        const double z = to.dot(view.forward), x = to.dot(view.right), y = to.dot(view.up);
        const double rz = reach(view.forward, item.boxHalf), rx = reach(view.right, item.boxHalf), ry = reach(view.up, item.boxHalf);
        if (z + rz <= 0) return std::nullopt;
        // Against the side planes, with the extent of the box along their normals.
        if ((std::abs(x) - rx - (z + rz) * tanX) / secX > 0 || (std::abs(y) - ry - (z + rz) * tanY) / secY > 0) return std::nullopt;
        const Vec3d gap{std::max(0.0, std::abs(to.x) - item.boxHalf.x), std::max(0.0, std::abs(to.y) - item.boxHalf.y), std::max(0.0, std::abs(to.z) - item.boxHalf.z)};
        const double near = std::max(gap.length(), item.desc.spacing * scale.x * 4);
        // What is on the side of the view matters less than what is ahead.
        const double off = std::clamp(std::hypot(x, y) / std::max(to.length(), 1e-9), 0.0, 1.0);
        return item.desc.spacing * scale.x * view.focal / near * (1.15 - 0.35 * off);
    };

    struct Visit {
        double error;
        std::uint32_t item;
        bool operator<(const Visit& o) const { return error < o.error; }
    };
    std::priority_queue<Visit> queue;
    for (const auto r : roots)
        if (const auto e = measure(items[r])) queue.push({*e * 1000, r});  // the roots before everything
    std::vector<std::pair<Request, NodeDesc>> wanted;
    std::vector<std::uint32_t> drawn;
    while (!queue.empty() && statistics.drawnPoints < budget) {
        const auto [error_, index] = queue.top();
        queue.pop();
        auto& item = items[index];
        item.used = frame;
        item.finer = 0;
        item.drawn = -1;
        if (item.desc.content) {
            if (item.content == State::idle) wanted.push_back({{error_, index, false}, item.desc});
            if (item.content == State::ready) {
                if (item.packed.points.empty()) {
                    item.content = State::resident;
                    item.desc.content = false;
                } else {
                    auto slice = memory.allocate(item.count);
                    while (!slice && makeRoom(memory))
                        slice = memory.allocate(item.count);
                    if (slice) {
                        if (memory.upload(*slice, item.packed.points)) {
                            item.slice = *slice;
                            item.packed.points = {};
                            item.content = State::resident;
                            item.fade = 0;
                            resident.push_back(index);
                            statistics.residentPoints += item.count;
                        } else
                            memory.release(*slice);
                    }
                }
            }
            if (item.content == State::resident && item.slice.count > 0) {
                statistics.drawnPoints += item.slice.count;
                item.drawn = static_cast<std::int32_t>(drawn.size());
                drawn.push_back(index);
            }
        }
        const double gap = error_ >= 1e6 ? error_ / 1000 : error_;
        if (!item.desc.expandable || gap < pixels) continue;
        if (item.hierarchy == State::idle) wanted.push_back({{gap * 1.5, index, true}, item.desc});
        if (item.hierarchy != State::resident) continue;
        for (const auto child : item.children)
            if (const auto e = measure(items[child])) queue.push({*e, child});
    }

    // From the finest to the coarsest: the distance of the points in each octant, once its children are drawn over it. A point covers
    // the gap to its neighbours, whatever their level.
    for (const auto index : drawn | std::views::reverse) {
        auto& item = items[index];
        auto octants = item.packed.density;
        if (item.desc.regular)
            for (const auto child : item.children) {
                const auto& c = items[child];
                if (c.used != frame || c.drawn < 0 || c.fade < 0.35F) continue;
                // Where the child is less refined, its own points cover the gaps: these need not.
                std::uint32_t most = 0;
                for (std::uint32_t o = 0; o < 8; ++o)
                    most = std::max(most, (c.finer >> (o * 4)) & 15U);
                const auto octant = static_cast<std::size_t>((c.desc.key.x & 1) | (c.desc.key.y & 1) << 1 | (c.desc.key.z & 1) << 2);
                octants[octant] = std::max(octants[octant], static_cast<std::uint8_t>(std::min(2 + most, 15U)));
            }
        item.finer = 0;
        for (std::uint32_t o = 0; o < 8; ++o)
            item.finer |= static_cast<std::uint32_t>(octants[o]) << (o * 4);
    }
    const auto step = static_cast<float>(dt / 0.45);
    for (const auto index : drawn) {
        auto& item = items[index];
        if (item.desc.replaces && !item.children.empty() &&
            std::ranges::all_of(item.children, [&](auto c) { return items[c].used == frame ? items[c].drawn >= 0 && items[c].fade >= 1 : items[c].used != frame; }) &&
            std::ranges::any_of(item.children, [&](auto c) { return items[c].used == frame; })) {
            statistics.drawnPoints -= item.slice.count;
            continue;  // its children took its place
        }
        if (item.fade < 1) {
            item.fade = std::min(1.0F, item.fade + step);
            fading = true;
        }
        out.push_back({.origin = item.packed.origin, .extent = item.packed.extent, .spacing = item.packed.spacing, .fade = item.fade, .address = memory.addressOf(item.slice), .count = item.slice.count,
                       .finer = item.finer, .depth = static_cast<std::uint32_t>(item.desc.key.depth), .regular = item.packed.regular});
        statistics.detail = std::min(statistics.detail, item.packed.spacing);
        ++statistics.drawnNodes;
    }
    statistics.residentNodes = static_cast<std::uint32_t>(resident.size());
    statistics.known = static_cast<std::uint32_t>(items.size());

    // The threads take the most urgent first; a few frames of work are enough, the next frame may look elsewhere.
    std::ranges::sort(wanted, {}, [](const auto& w) { return w.first.priority; });
    const std::size_t most = threads.size() * 2;
    statistics.waiting = static_cast<std::uint32_t>(wanted.size());
    if (wanted.size() > most) wanted.erase(wanted.begin(), wanted.end() - static_cast<std::ptrdiff_t>(most));
    if (!wanted.empty()) {
        for (const auto& [request, desc] : wanted) {
            (request.expand ? items[request.item].hierarchy : items[request.item].content) = State::loading;
            ++inFlight;
        }
        {
            const std::scoped_lock lock{mutex};
            requests = std::move(wanted);
        }
        wake.notify_all();
    }
    statistics.loading = inFlight;
}

// ------------------------------------------------------------------------------------------------------------- the galaxy

std::shared_ptr<NodeSource> makeGalaxy(std::size_t count) {
    PointBatch b;
    b.resize(count, {.rgb = true, .intensity = true});
    parallelChunks(count, 1 << 16, [&](std::size_t begin, std::size_t end) {
        std::mt19937_64 engine(begin * 2654435761U + 17);
        std::uniform_real_distribution<double> uniform(0, 1);
        std::normal_distribution<double> normal(0, 1);
        for (auto i = begin; i < end; ++i) {
            const double kind = uniform(engine);
            Vec3d p, colour;
            double light = 0.35 + 0.65 * std::pow(uniform(engine), 3);
            if (kind < 0.20) {  // the bulge
                const double r = 70 * std::pow(uniform(engine), 2.1);
                light = 0.75 + 0.5 * uniform(engine);
                const Vec3d d = Vec3d{normal(engine), normal(engine), normal(engine)}.normalized();
                p = {d.x * r, d.y * r, d.z * r * 0.62};
                const double t = r / 70;
                colour = Vec3d{1.0, 0.80 - 0.18 * t, 0.50 - 0.16 * t};
            } else if (kind < 0.965) {  // four arms, two of them strong
                const double r = 34 + 366 * std::pow(uniform(engine), 0.78);
                const int arm = uniform(engine) < 0.68 ? (uniform(engine) < 0.5 ? 0 : 2) : (uniform(engine) < 0.5 ? 1 : 3);
                const double spread = (0.17 + 0.16 * uniform(engine)) * (uniform(engine) < 0.28 ? 3.4 : 1);
                const double a = arm * std::numbers::pi / 2 + 2.55 * std::log(r / 26) + normal(engine) * spread;
                const double wave = std::sin(a * 11 + r * 0.06) * std::sin(r * 0.083 + arm);
                p = {std::cos(a) * r + normal(engine) * 3, std::sin(a) * r + normal(engine) * 3, normal(engine) * (2.2 + 7.5 * std::exp(-r / 130)) + 4.0 * std::sin(a * 2 + r / 90)};
                const double t = r / 400;
                const Vec3d core{1.0, 0.72, 0.46}, blue{0.36, 0.62, 1.0}, violet{0.62, 0.40, 1.0};
                colour = core * std::max(0.0, 1.15 - t * 2.4) + blue * std::min(1.0, t * 1.9) * (0.86 + 0.14 * wave) + violet * (0.22 * std::max(0.0, wave));
                if (uniform(engine) < 0.020) colour = {1.0, 0.30, 0.52}, light = 1;  // nebulae
                if (uniform(engine) < 0.006) colour = {0.85, 0.95, 1.0}, light = 1.25;
            } else {  // the halo
                const double r = 480 * std::pow(uniform(engine), 0.6);
                const Vec3d d = Vec3d{normal(engine), normal(engine), normal(engine)}.normalized();
                p = d * r;
                colour = {0.55, 0.60, 0.80};
                light *= 0.5;
            }
            b.positions[i] = p;
            const auto c = [&](double v) { return static_cast<std::uint32_t>(std::clamp(v * light * 255, 0.0, 255.0)); };
            b.rgb[i] = packRgb(c(colour.x), c(colour.y), c(colour.z));
            b.intensity[i] = static_cast<std::uint16_t>(std::clamp(light, 0.0, 1.0) * 65535);
        }
    });
    CloudInfo info;
    info.name = "genesis";
    info.format = "GENERATED";
    return std::make_shared<MemorySource>(std::move(b), std::move(info));
}

}  // namespace scanforge::viewer
