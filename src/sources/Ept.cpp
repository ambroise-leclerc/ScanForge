module scanforge;

import std.compat;
import :source;
import :las;
import :bytes;
import :json;
import :compression;

// Entwine Point Tiles 1.x, https://entwine.io/entwine-point-tile.html: ept.json, ept-hierarchy/D-X-Y-Z.json and ept-data/D-X-Y-Z.*

namespace scanforge {

namespace {
using io::readAt;

struct Dimension {
    std::string name, type;
    std::size_t size{0}, offset{0};
    double scale{1}, shift{0};
};

double readNumber(const std::uint8_t* p, const Dimension& d) {
    const auto raw = [&]() -> double {
        if (d.type == "float") return d.size == 4 ? static_cast<double>(readAt<float>(p, d.offset)) : readAt<double>(p, d.offset);
        if (d.type == "signed") switch (d.size) {
                case 1: return readAt<std::int8_t>(p, d.offset);
                case 2: return readAt<std::int16_t>(p, d.offset);
                case 4: return readAt<std::int32_t>(p, d.offset);
                default: return static_cast<double>(readAt<std::int64_t>(p, d.offset));
            }
        switch (d.size) {
            case 1: return readAt<std::uint8_t>(p, d.offset);
            case 2: return readAt<std::uint16_t>(p, d.offset);
            case 4: return readAt<std::uint32_t>(p, d.offset);
            default: return static_cast<double>(readAt<std::uint64_t>(p, d.offset));
        }
    }();
    return raw * d.scale + d.shift;
}

class EptSource final : public NodeSource {
   public:
    static io::Result<std::shared_ptr<NodeSource>> open(const std::string& uri) {
        auto self = std::make_shared<EptSource>();
        self->base = uri;
        self->options.cancellation = self->cancellation;
        const auto text = io::readAll(uri, self->options);
        if (!text) return std::unexpected(text.error());
        const auto document = json::parse(io::asText(*text));
        if (!document) return std::unexpected(std::format("{}: {}", uri, document.error()));
        const auto& j = *document;
        const auto cube = j["bounds"].numbers(), tight = j["boundsConforming"].numbers();
        if (cube.size() != 6 || cube[3] <= cube[0]) return std::unexpected(std::format("{}: not an EPT description (no bounds)", uri));
        self->corner = {cube[0], cube[1], cube[2]};
        self->side = cube[3] - cube[0];
        self->span = std::max(1.0, j["span"].number(j["ticks"].number(256)));
        self->dataType = j["dataType"].string();
        if (self->dataType != "laszip" && self->dataType != "binary" && self->dataType != "zstandard")
            return std::unexpected(std::format("{}: EPT data of type '{}' are not supported", uri, self->dataType));
        auto& d = self->description;
        std::size_t offset = 0;
        for (const auto& s : j["schema"].array()) {
            Dimension dim{s["name"].string(), s["type"].string(), static_cast<std::size_t>(s["size"].integer()), offset, s["scale"].number(1), s["offset"].number(0)};
            offset += dim.size;
            if (dim.name == "Red") d.attributes.rgb = true;
            if (dim.name == "Intensity") d.attributes.intensity = true;
            if (dim.name == "Classification") d.attributes.classification = true;
            if (dim.name == "ReturnNumber") d.attributes.returns = true;
            if (dim.name == "PointSourceId") d.attributes.sourceId = true;
            if (dim.name == "GpsTime") d.attributes.gpsTime = true;
            self->schema.push_back(std::move(dim));
        }
        self->recordSize = offset;
        d.bounds = tight.size() == 6 ? Box3d{{tight[0], tight[1], tight[2]}, {tight[3], tight[4], tight[5]}}
                                     : Box3d{self->corner, self->corner + Vec3d{self->side, self->side, self->side}};
        d.points = static_cast<std::uint64_t>(std::max<std::int64_t>(0, j["points"].integer()));
        d.format = "EPT";
        d.wkt = j["srs"]["wkt"].string();
        std::from_chars(j["srs"]["horizontal"].string().data(), j["srs"]["horizontal"].string().data() + j["srs"]["horizontal"].string().size(), d.epsg);
        const auto directory = uri.substr(0, uri.rfind('/'));
        d.name = directory.substr(directory.rfind('/') + 1);
        describeCrs(d);
        if (const auto root = self->readHierarchy({}); !root) return std::unexpected(root.error());
        if (!self->find({})) return std::unexpected(std::format("{}: the EPT hierarchy has no root", uri));
        return self;
    }

    const CloudInfo& info() const override { return description; }
    std::vector<NodeDesc> roots() const override { return {describe({}, *find({}))}; }
    io::Result<std::vector<NodeDesc>> expand(const NodeDesc& node) override {
        std::vector<NodeDesc> out;
        for (int octant = 0; octant < 8; ++octant) {
            const auto key = node.key.child(octant);
            auto count = find(key);
            if (count && *count < 0) {  // the subtree has a file of its own
                if (const auto read = readHierarchy(key); !read) return std::unexpected(read.error());
                count = find(key);
                if (count && *count < 0) return std::unexpected(std::string("a file of the EPT hierarchy does not hold its own root"));
            }
            if (count) out.push_back(describe(key, *count));
        }
        return out;
    }
    io::Result<PointBatch> load(const NodeDesc& node) override {
        const char* extension = dataType == "laszip" ? "laz" : dataType == "binary" ? "bin" : "zst";
        auto bytes = io::readAll(io::resolve(base, std::format("ept-data/{}.{}", nameOf(node.key), extension)), options);
        if (!bytes) return std::unexpected(bytes.error());
        if (dataType == "laszip") return las::decodeFile(*bytes);
        if (dataType == "zstandard") {
            bytes = io::inflateZstd(*bytes);
            if (!bytes) return std::unexpected(bytes.error());
        }
        return decodeBinary(*bytes);
    }

   private:
    static std::string nameOf(const NodeKey& k) { return std::format("{}-{}-{}-{}", k.depth, k.x, k.y, k.z); }
    std::optional<std::int64_t> find(const NodeKey& key) const {
        const std::scoped_lock lock{mutex};
        const auto found = counts.find(key);
        return found == counts.end() ? std::nullopt : std::optional{found->second};
    }
    io::Result<void> readHierarchy(const NodeKey& key) {
        const auto text = io::readAll(io::resolve(base, std::format("ept-hierarchy/{}.json", nameOf(key))), options);
        if (!text) return std::unexpected(text.error());
        const auto document = json::parse(io::asText(*text));
        if (!document) return std::unexpected(document.error());
        const std::scoped_lock lock{mutex};
        for (const auto& [name, count] : document->object()) {
            std::array<std::int32_t, 4> k{};
            const char* at = name.data();
            const char* end = name.data() + name.size();
            for (auto& v : k) {
                const auto r = std::from_chars(at, end, v);
                if (r.ec != std::errc{}) return std::unexpected(std::format("'{}' is not a key of an EPT hierarchy", name));
                at = r.ptr < end ? r.ptr + 1 : end;
            }
            const NodeKey read{k[0], k[1], k[2], k[3]};
            // A file repeats its root with its count; what another file knows better is not replaced by a -1.
            if (const auto n = count.integer(); n >= 0 || !counts.contains(read)) counts.insert_or_assign(read, n);
        }
        return {};
    }
    NodeDesc describe(const NodeKey& key, std::int64_t count) const {
        NodeDesc d;
        d.key = key;
        d.size = std::ldexp(side, -key.depth);
        d.origin = corner + Vec3d{static_cast<double>(key.x), static_cast<double>(key.y), static_cast<double>(key.z)} * d.size;
        const auto& b = description.bounds;
        d.box = {{std::max(d.origin.x, b.min.x), std::max(d.origin.y, b.min.y), std::max(d.origin.z, b.min.z)},
                 {std::min(d.origin.x + d.size, b.max.x), std::min(d.origin.y + d.size, b.max.y), std::min(d.origin.z + d.size, b.max.z)}};
        d.spacing = d.size / span;
        d.points = static_cast<std::uint64_t>(std::max<std::int64_t>(0, count));
        d.content = count > 0;
        d.expandable = true;
        return d;
    }
    io::Result<PointBatch> decodeBinary(const io::Bytes& bytes) const {
        if (recordSize == 0 || bytes.size() % recordSize != 0) return std::unexpected(std::string("an EPT tile does not match its schema"));
        const auto n = bytes.size() / recordSize;
        const auto dimension = [&](std::string_view name) -> const Dimension* {
            const auto found = std::ranges::find(schema, name, &Dimension::name);
            return found == schema.end() ? nullptr : &*found;
        };
        const auto *x = dimension("X"), *y = dimension("Y"), *z = dimension("Z");
        if (!x || !y || !z) return std::unexpected(std::string("the EPT schema has no X, Y, Z"));
        PointBatch out;
        out.resize(n, description.attributes);
        const auto each = [&](const Dimension* d, auto&& store) {
            if (!d) return;
            for (std::size_t i = 0; i < n; ++i)
                store(i, readNumber(bytes.data() + i * recordSize, *d));
        };
        each(x, [&](auto i, double v) { out.positions[i].x = v; });
        each(y, [&](auto i, double v) { out.positions[i].y = v; });
        each(z, [&](auto i, double v) { out.positions[i].z = v; });
        each(dimension("Intensity"), [&](auto i, double v) { out.intensity[i] = static_cast<std::uint16_t>(v); });
        each(dimension("Classification"), [&](auto i, double v) { out.classification[i] = static_cast<std::uint8_t>(v); });
        each(dimension("PointSourceId"), [&](auto i, double v) { out.sourceId[i] = static_cast<std::uint16_t>(v); });
        each(dimension("GpsTime"), [&](auto i, double v) { out.gpsTime[i] = v; });
        each(dimension("ReturnNumber"), [&](auto i, double v) { out.returns[i] = static_cast<std::uint8_t>(static_cast<int>(v) & 15); });
        if (!out.returns.empty()) each(dimension("NumberOfReturns"), [&](auto i, double v) { out.returns[i] |= static_cast<std::uint8_t>((static_cast<int>(v) & 15) << 4); });
        if (description.attributes.rgb) {
            std::vector<std::array<std::uint16_t, 3>> rgb(n);
            std::size_t c = 0;
            for (const auto* name : {"Red", "Green", "Blue"}) {
                each(dimension(name), [&](auto i, double v) { rgb[i][c] = static_cast<std::uint16_t>(v); });
                ++c;
            }
            normalizeRgb16(rgb, out.rgb);
        }
        return out;
    }

    std::string base, dataType;
    io::FetchOptions options;
    CloudInfo description;
    std::vector<Dimension> schema;
    std::size_t recordSize{0};
    Vec3d corner;
    double side{1}, span{256};
    mutable std::mutex mutex;
    std::unordered_map<NodeKey, std::int64_t, NodeKeyHash> counts;
};
}  // namespace

io::Result<std::shared_ptr<NodeSource>> openEpt(const std::string& uri) { return EptSource::open(uri); }

}  // namespace scanforge
