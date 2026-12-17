module scanforge;

import std.compat;
import :source;
import :bytes;
import :json;
import :compression;

// Potree 2.0: metadata.json, hierarchy.bin and octree.bin, uncompressed (DEFAULT, UNCOMPRESSED) or BROTLI.

namespace scanforge {

namespace {
using io::readAt;

/// Every third bit of 24, gathered: one axis of a Morton code.
constexpr std::uint32_t dealign24(std::uint32_t code) {
    std::uint32_t out = 0;
    for (std::uint32_t bit = 0; bit < 8; ++bit)
        out |= ((code >> (3 * bit)) & 1U) << bit;
    return out;
}

class PotreeSource final : public NodeSource {
   public:
    static io::Result<std::shared_ptr<NodeSource>> open(const std::string& uri) {
        auto self = std::make_shared<PotreeSource>();
        const auto text = io::readAll(uri, {.cancellation = self->cancellation});
        if (!text) return std::unexpected(text.error());
        const auto document = json::parse(io::asText(*text));
        if (!document) return std::unexpected(std::format("{}: {}", uri, document.error()));
        const auto& j = *document;
        if (!j["version"].string().starts_with("2")) return std::unexpected(std::format("{}: not a Potree 2 cloud", uri));
        auto& d = self->description;
        const auto vector = [](const json::Value& v) {
            const auto n = v.numbers();
            return n.size() == 3 ? Vec3d{n[0], n[1], n[2]} : Vec3d{};
        };
        self->scale = vector(j["scale"]);
        self->offset = vector(j["offset"]);
        self->spacing = j["spacing"].number(1);
        self->brotli = j["encoding"].string() == "BROTLI";
        const auto low = vector(j["boundingBox"]["min"]), high = vector(j["boundingBox"]["max"]);
        self->corner = low;
        self->side = high.x - low.x;
        d.bounds = {low, high};
        std::size_t offset = 0;
        for (const auto& a : j["attributes"].array()) {
            Attribute attribute{a["name"].string(), a["type"].string(), static_cast<std::size_t>(a["size"].integer()), offset};
            offset += attribute.size;
            if (attribute.name == "position") {
                const auto lo = vector(a["min"]), hi = vector(a["max"]);
                if (hi.x > lo.x) d.bounds = {lo, hi};
            }
            if (attribute.name == "rgb") d.attributes.rgb = true;
            if (attribute.name == "intensity") d.attributes.intensity = true;
            if (attribute.name == "classification") d.attributes.classification = true;
            if (attribute.name == "return number") d.attributes.returns = true;
            if (attribute.name == "point source id") d.attributes.sourceId = true;
            self->attributes.push_back(std::move(attribute));
        }
        self->recordSize = offset;
        if (offset == 0 || !(self->side > 0)) return std::unexpected(std::format("{}: the Potree metadata is incomplete", uri));
        d.points = static_cast<std::uint64_t>(std::max<std::int64_t>(0, j["points"].integer()));
        d.name = j["name"].string();
        d.format = "Potree 2";
        d.wkt = j["projection"].string();
        describeCrs(d);
        auto hierarchy = io::ByteSource::open(io::resolve(uri, "hierarchy.bin"), self->cancellation);
        auto data = io::ByteSource::open(io::resolve(uri, "octree.bin"), self->cancellation);
        if (!hierarchy) return std::unexpected(hierarchy.error());
        if (!data) return std::unexpected(data.error());
        self->hierarchy = *hierarchy;
        self->data = *data;
        if (const auto read = self->readChunk({}, 0, static_cast<std::uint64_t>(j["hierarchy"]["firstChunkSize"].integer())); !read) return std::unexpected(read.error());
        return self;
    }

    const CloudInfo& info() const override { return description; }
    std::vector<NodeDesc> roots() const override {
        const std::scoped_lock lock{mutex};
        return {describe({}, entries.at({}))};
    }
    io::Result<std::vector<NodeDesc>> expand(const NodeDesc& node) override {
        auto self = find(node.key);
        if (self && self->proxy) {
            if (const auto read = readChunk(node.key, self->offset, self->size); !read) return std::unexpected(read.error());
            self = find(node.key);
        }
        std::vector<NodeDesc> out;
        if (!self) return out;
        for (int octant = 0; octant < 8; ++octant) {
            const auto key = node.key.child(octant);
            auto entry = find(key);
            if (entry && entry->proxy) {
                if (const auto read = readChunk(key, entry->offset, entry->size); !read) return std::unexpected(read.error());
                entry = find(key);
            }
            if (entry) out.push_back(describe(key, *entry));
        }
        return out;
    }
    io::Result<PointBatch> load(const NodeDesc& node) override {
        auto bytes = data->read(node.where, node.length);
        if (!bytes) return std::unexpected(bytes.error());
        const auto n = static_cast<std::size_t>(node.points);
        PointBatch out;
        out.resize(n, description.attributes);
        std::size_t stream = 0;
        if (brotli) {
            bytes = io::inflateBrotli(*bytes, n * (recordSize + 32) + 1024);
            if (!bytes) return std::unexpected(bytes.error());
        } else if (bytes->size() < n * recordSize)
            return std::unexpected(std::string("a Potree node is truncated"));
        for (const auto& a : attributes) {
            // BROTLI stores one attribute after the other, positions and colours as Morton codes.
            const std::size_t stored = !brotli ? recordSize : a.name == "position" ? 16 : a.name == "rgb" ? 8 : a.size;
            const std::size_t start = brotli ? stream : a.offset;
            if (brotli) stream += stored * n;
            if (start + (n ? (n - 1) * stored : 0) + (brotli ? stored : a.size) > bytes->size()) return std::unexpected(std::string("a Potree node is truncated"));
            const auto* p = bytes->data() + start;
            for (std::size_t i = 0; i < n; ++i, p += stored) {
                if (a.name == "position") {
                    std::array<std::uint32_t, 3> v{};
                    if (brotli) {
                        const auto c0 = readAt<std::uint32_t>(p, 4), c1 = readAt<std::uint32_t>(p, 0), c2 = readAt<std::uint32_t>(p, 12), c3 = readAt<std::uint32_t>(p, 8);
                        for (std::uint32_t axis = 0; axis < 3; ++axis)
                            v[axis] = dealign24((c3 & 0xFFFFFF) >> axis) | dealign24(((c3 >> 24) | (c2 << 8)) >> axis) << 8 | dealign24((c1 & 0xFFFFFF) >> axis) << 16 |
                                      dealign24(((c1 >> 24) | (c0 << 8)) >> axis) << 24;
                    } else
                        v = readAt<std::array<std::uint32_t, 3>>(p);
                    out.positions[i] = Vec3d{static_cast<double>(static_cast<std::int32_t>(v[0])), static_cast<double>(static_cast<std::int32_t>(v[1])),
                                             static_cast<double>(static_cast<std::int32_t>(v[2]))} * scale + offset;
                } else if (a.name == "rgb") {
                    std::array<std::uint32_t, 3> c{};
                    if (brotli) {
                        const auto c0 = readAt<std::uint32_t>(p, 4), c1 = readAt<std::uint32_t>(p, 0);
                        for (std::uint32_t axis = 0; axis < 3; ++axis)
                            c[axis] = dealign24((c1 & 0xFFFFFF) >> axis) | dealign24(((c1 >> 24) | (c0 << 8)) >> axis) << 8;
                    } else
                        for (std::uint32_t axis = 0; axis < 3; ++axis)
                            c[axis] = readAt<std::uint16_t>(p, axis * 2);
                    const int shift = (c[0] | c[1] | c[2]) > 255 ? 8 : 0;
                    out.rgb[i] = packRgb(c[0] >> shift, c[1] >> shift, c[2] >> shift);
                } else if (a.name == "intensity" && a.size == 2) out.intensity[i] = readAt<std::uint16_t>(p);
                else if (a.name == "classification" && a.size == 1) out.classification[i] = *p;
                else if (a.name == "return number" && a.size == 1) out.returns[i] = static_cast<std::uint8_t>((out.returns[i] & 0xF0) | (*p & 15));
                else if (a.name == "number of returns" && a.size == 1 && !out.returns.empty()) out.returns[i] = static_cast<std::uint8_t>((out.returns[i] & 15) | (*p & 15) << 4);
                else if (a.name == "point source id" && a.size == 2) out.sourceId[i] = readAt<std::uint16_t>(p);
                else break;
            }
        }
        return out;
    }

   private:
    struct Attribute {
        std::string name, type;
        std::size_t size, offset;
    };
    struct Entry {
        std::uint64_t offset{0}, size{0};
        std::uint32_t count{0};
        bool proxy{false};
        std::uint8_t children{0};
    };
    /// Potree numbers the octants with x in the high bit; the keys here have it in the low one.
    static constexpr int octantOf(int potree) { return ((potree >> 2) & 1) | (potree & 2) | ((potree & 1) << 2); }

    std::optional<Entry> find(const NodeKey& key) const {
        const std::scoped_lock lock{mutex};
        const auto found = entries.find(key);
        return found == entries.end() ? std::nullopt : std::optional{found->second};
    }
    /// A chunk of the hierarchy: its nodes breadth first from `top`.
    io::Result<void> readChunk(const NodeKey& top, std::uint64_t at, std::uint64_t size) {
        constexpr std::size_t record = 22;
        if (size > (std::uint64_t{1} << 28)) return std::unexpected(std::string("a chunk of the Potree hierarchy is not plausible"));
        const auto bytes = hierarchy->read(at, size);
        if (!bytes) return std::unexpected(bytes.error());
        std::vector<NodeKey> keys{top};
        const std::scoped_lock lock{mutex};
        for (std::size_t i = 0; i < keys.size() && (i + 1) * record <= bytes->size(); ++i) {
            const auto* p = bytes->data() + i * record;
            const Entry e{readAt<std::uint64_t>(p, 6), readAt<std::uint64_t>(p, 14), readAt<std::uint32_t>(p, 2), p[0] == 2, p[1]};
            const auto key = keys[i];
            entries.insert_or_assign(key, e);
            if (e.proxy) continue;
            for (int child = 0; child < 8; ++child)
                if (e.children & (1 << child)) keys.push_back(key.child(octantOf(child)));
        }
        if (const auto found = entries.find(top); found == entries.end() || found->second.proxy) return std::unexpected(std::string("a chunk of the Potree hierarchy does not hold its root"));
        return {};
    }
    NodeDesc describe(const NodeKey& key, const Entry& e) const {
        NodeDesc d;
        d.key = key;
        d.size = std::ldexp(side, -key.depth);
        d.origin = corner + Vec3d{static_cast<double>(key.x), static_cast<double>(key.y), static_cast<double>(key.z)} * d.size;
        const auto& b = description.bounds;
        d.box = {{std::max(d.origin.x, b.min.x), std::max(d.origin.y, b.min.y), std::max(d.origin.z, b.min.z)},
                 {std::min(d.origin.x + d.size, b.max.x), std::min(d.origin.y + d.size, b.max.y), std::min(d.origin.z + d.size, b.max.z)}};
        d.spacing = std::ldexp(spacing, -key.depth);
        d.points = e.count;
        d.content = e.count > 0 && e.size > 0;
        d.where = e.offset;
        d.length = e.size;
        d.expandable = e.children != 0;
        return d;
    }

    std::shared_ptr<io::ByteSource> hierarchy, data;
    CloudInfo description;
    std::vector<Attribute> attributes;
    std::size_t recordSize{0};
    Vec3d scale, offset, corner;
    double side{1}, spacing{1};
    bool brotli{false};
    mutable std::mutex mutex;
    std::unordered_map<NodeKey, Entry, NodeKeyHash> entries;
};
}  // namespace

io::Result<std::shared_ptr<NodeSource>> openPotree(const std::string& uri) { return PotreeSource::open(uri); }

}  // namespace scanforge
