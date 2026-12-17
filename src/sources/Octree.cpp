module scanforge;

import std.compat;
import :octree;

namespace scanforge {

namespace {
constexpr int codeBits = 20;  ///< Levels of the Morton code: the grid of a node at depth 13 still resolves.
constexpr int deepest = codeBits - MemorySource::gridBits;

constexpr std::uint64_t spread(std::uint64_t v) {
    v &= 0x1FFFFF;
    v = (v | v << 32) & 0x1F00000000FFFFULL;
    v = (v | v << 16) & 0x1F0000FF0000FFULL;
    v = (v | v << 8) & 0x100F00F00F00F00FULL;
    v = (v | v << 4) & 0x10C30C30C30C30C3ULL;
    return (v | v << 2) & 0x1249249249249249ULL;
}
struct Entry {
    std::uint64_t code;
    std::uint32_t index;
};
/// The octree under construction: nodes of one subtree, with the points they kept.
struct Building {
    std::vector<MemorySource::Node> nodes;
    std::vector<std::vector<std::uint32_t>> kept;
};

/// What a node of the octree keeps of `entries`, sorted by code, and what goes down to each octant. A small node keeps all.
std::array<std::vector<Entry>, 8> thin(std::vector<Entry> entries, const NodeKey& key, std::vector<std::uint32_t>& kept) {
    std::array<std::vector<Entry>, 8> down;
    constexpr std::size_t leaf = 12'000;
    const bool all = entries.size() <= leaf || key.depth >= deepest;
    const int shift = 3 * (codeBits - key.depth - MemorySource::gridBits), octantShift = 3 * (codeBits - key.depth - 1);
    for (std::size_t i = 0; i < entries.size();) {
        // Sorted by code, the points of a grid cell follow each other: one of each run stays here.
        auto j = i + 1;
        while (j < entries.size() && (entries[j].code >> shift) == (entries[i].code >> shift))
            ++j;
        const auto chosen = i + static_cast<std::size_t>((entries[i].code * 0x9E3779B97F4A7C15ULL >> 33) % (j - i));
        for (auto k = i; k < j; ++k)
            if (all || k == chosen) kept.push_back(entries[k].index);
            else down[(entries[k].code >> octantShift) & 7].push_back(entries[k]);
        i = j;
    }
    return down;
}

std::int32_t build(std::vector<Entry> entries, const NodeKey& key, Building& out) {
    const auto self = out.nodes.size();
    out.nodes.push_back({.key = key});
    out.kept.emplace_back();
    auto down = thin(std::move(entries), key, out.kept[self]);
    for (std::size_t octant = 0; octant < 8; ++octant)
        if (!down[octant].empty()) {
            const auto child = build(std::move(down[octant]), key.child(static_cast<int>(octant)), out);
            out.nodes[self].children[octant] = child;
        }
    return static_cast<std::int32_t>(self);
}
}  // namespace

MemorySource::MemorySource(PointBatch points, CloudInfo info, const OpenOptions& options) : cloud(std::move(points)), description(std::move(info)) {
    description.bounds = cloud.empty() ? Box3d{{0, 0, 0}, {1, 1, 1}} : cloud.bounds();
    description.points = cloud.size();
    description.attributes = cloud.attributes();
    describeCrs(description);
    side = std::max(description.bounds.maxExtent() * 1.0001, 1e-6);
    corner = description.bounds.center() - Vec3d{side, side, side} * 0.5;
    if (cloud.empty()) return;
    const auto say = [&](double f) {
        if (options.progress) options.progress("index", f);
    };
    say(0);
    // A histogram over the first levels, then each bucket is sorted on its own thread.
    constexpr int bucketBits = 12;
    const double toGrid = static_cast<double>(1 << codeBits) / side;
    std::vector<Entry> entries(cloud.size());
    parallelChunks(cloud.size(), 1 << 18, [&](std::size_t b, std::size_t e) {
        for (auto i = b; i < e; ++i) {
            const auto p = (cloud.positions[i] - corner) * toGrid;
            const auto q = [](double v) { return static_cast<std::uint64_t>(std::clamp(v, 0.0, static_cast<double>((1 << codeBits) - 1))); };
            entries[i] = {spread(q(p.x)) | spread(q(p.y)) << 1 | spread(q(p.z)) << 2, static_cast<std::uint32_t>(i)};
        }
    });
    constexpr int bucketShift = 3 * codeBits - bucketBits;
    std::vector<std::size_t> starts((1 << bucketBits) + 1);
    for (const auto& e : entries)
        ++starts[(e.code >> bucketShift) + 1];
    std::partial_sum(starts.begin(), starts.end(), starts.begin());
    std::vector<Entry> sorted(entries.size());
    {
        auto at = starts;
        for (const auto& e : entries)
            sorted[at[e.code >> bucketShift]++] = e;
    }
    entries = {};
    parallelChunks(1 << bucketBits, 1, [&](std::size_t b, std::size_t e) {
        for (auto i = b; i < e; ++i)
            std::sort(sorted.begin() + static_cast<std::ptrdiff_t>(starts[i]), sorted.begin() + static_cast<std::ptrdiff_t>(starts[i + 1]),
                      [](const Entry& l, const Entry& r) { return l.code < r.code; });
    });
    say(0.4);

    // The first levels here, the subtrees below them in parallel.
    constexpr int splitDepth = 3;
    struct Task {
        std::size_t parent, octant;
        NodeKey key;
        std::vector<Entry> entries;
        Building built;
    };
    std::vector<Task> tasks;
    Building top;
    const auto descend = [&](auto& self, std::vector<Entry> list, const NodeKey& key) -> std::int32_t {
        const auto index = top.nodes.size();
        top.nodes.push_back({.key = key});
        top.kept.emplace_back();
        auto down = thin(std::move(list), key, top.kept[index]);
        for (std::size_t octant = 0; octant < 8; ++octant) {
            if (down[octant].empty()) continue;
            const auto childKey = key.child(static_cast<int>(octant));
            if (childKey.depth >= splitDepth) tasks.push_back({index, octant, childKey, std::move(down[octant]), {}});
            else {
                const auto child = self(self, std::move(down[octant]), childKey);
                top.nodes[index].children[octant] = child;
            }
        }
        return static_cast<std::int32_t>(index);
    };
    descend(descend, std::move(sorted), NodeKey{});
    std::atomic<std::size_t> finished{0};
    parallelChunks(tasks.size(), 1, [&](std::size_t b, std::size_t e) {
        for (auto i = b; i < e; ++i) {
            build(std::move(tasks[i].entries), tasks[i].key, tasks[i].built);
            say(0.4 + 0.6 * static_cast<double>(++finished) / static_cast<double>(tasks.size()));
        }
    });
    tree = std::move(top.nodes);
    order.reserve(cloud.size());
    const auto place = [&](std::size_t node, const std::vector<std::uint32_t>& kept) {
        tree[node].first = order.size();
        tree[node].count = kept.size();
        order.insert(order.end(), kept.begin(), kept.end());
    };
    for (std::size_t i = 0; i < top.kept.size(); ++i)
        place(i, top.kept[i]);
    for (auto& task : tasks) {
        const auto base = static_cast<std::int32_t>(tree.size());
        for (std::size_t i = 0; i < task.built.nodes.size(); ++i) {
            auto node = task.built.nodes[i];
            for (auto& c : node.children)
                if (c >= 0) c += base;
            tree.push_back(node);
            place(tree.size() - 1, task.built.kept[i]);
        }
        tree[task.parent].children[task.octant] = base;
    }
    say(1);
}

NodeDesc MemorySource::describe(std::size_t index) const {
    const auto& n = tree[index];
    NodeDesc d;
    d.key = n.key;
    d.size = side / static_cast<double>(1 << n.key.depth);
    d.origin = corner + Vec3d{static_cast<double>(n.key.x), static_cast<double>(n.key.y), static_cast<double>(n.key.z)} * d.size;
    d.box = {{std::max(d.origin.x, description.bounds.min.x), std::max(d.origin.y, description.bounds.min.y), std::max(d.origin.z, description.bounds.min.z)},
             {std::min(d.origin.x + d.size, description.bounds.max.x), std::min(d.origin.y + d.size, description.bounds.max.y), std::min(d.origin.z + d.size, description.bounds.max.z)}};
    d.spacing = d.size / (1 << gridBits);
    d.points = n.count;
    d.where = index;
    d.expandable = std::ranges::any_of(n.children, [](auto c) { return c >= 0; });
    // A leaf keeps everything it was given: its points may be much closer than the grid.
    if (!d.expandable && n.count > 64) d.spacing = std::min(d.spacing, d.size / std::sqrt(static_cast<double>(n.count)));
    return d;
}

std::vector<NodeDesc> MemorySource::roots() const { return tree.empty() ? std::vector<NodeDesc>{} : std::vector{describe(0)}; }

io::Result<std::vector<NodeDesc>> MemorySource::expand(const NodeDesc& node) {
    std::vector<NodeDesc> out;
    for (const auto child : tree.at(node.where).children)
        if (child >= 0) out.push_back(describe(static_cast<std::size_t>(child)));
    return out;
}

io::Result<PointBatch> MemorySource::load(const NodeDesc& node) { return pointsOf(tree.at(node.where)); }

}  // namespace scanforge
