module scanforge;

import std.compat;
import :source;
import :bytes;
import :json;

// OGC 3D Tiles: tileset.json 1.0 and 1.1, point clouds as .pnts and as glTF (.glb, .gltf) primitives of mode POINTS.

namespace scanforge {

namespace {
using io::readAt;

struct Span {
    const std::uint8_t* data{nullptr};
    std::size_t size{0};
    [[nodiscard]] bool holds(std::size_t offset, std::size_t bytes) const { return offset <= size && bytes <= size - offset; }
};

std::size_t componentSize(std::int64_t type) {
    switch (type) {
        case 5120: case 5121: return 1;
        case 5122: case 5123: return 2;
        case 5125: case 5126: return 4;
        default: return 0;
    }
}
/// A glTF component as a number; `normalized` maps integers to [0, 1] or [-1, 1].
double component(const std::uint8_t* p, std::int64_t type, bool normalized) {
    switch (type) {
        case 5120: return normalized ? std::max(readAt<std::int8_t>(p) / 127.0, -1.0) : readAt<std::int8_t>(p);
        case 5121: return normalized ? p[0] / 255.0 : p[0];
        case 5122: return normalized ? std::max(readAt<std::int16_t>(p) / 32767.0, -1.0) : readAt<std::int16_t>(p);
        case 5123: return normalized ? readAt<std::uint16_t>(p) / 65535.0 : readAt<std::uint16_t>(p);
        case 5125: return readAt<std::uint32_t>(p);
        default: return static_cast<double>(readAt<float>(p));
    }
}

Mat4d matrixOf(const json::Value& v) {
    Mat4d m;
    if (const auto n = v.numbers(); n.size() == 16) std::ranges::copy(n, m.m.begin());
    return m;
}

io::Result<PointBatch> decodePnts(std::span<const std::uint8_t> b, const Mat4d& place) {
    if (b.size() < 28) return std::unexpected(std::string("a .pnts tile is truncated"));
    const std::uint64_t featureJson = readAt<std::uint32_t>(b.data(), 12), featureBinary = readAt<std::uint32_t>(b.data(), 16);
    const std::uint64_t batchJson = readAt<std::uint32_t>(b.data(), 20), batchBinary = readAt<std::uint32_t>(b.data(), 24);
    if (28 + featureJson + featureBinary + batchJson + batchBinary > b.size()) return std::unexpected(std::string("a .pnts tile is truncated"));
    const auto table = json::parse({reinterpret_cast<const char*>(b.data()) + 28, featureJson});
    if (!table) return std::unexpected(table.error());
    const auto& f = *table;
    if (f["extensions"]["3DTILES_draco_point_compression"]) return std::unexpected(std::string("this tile is compressed with Draco, which is not supported"));
    const Span bin{b.data() + 28 + featureJson, featureBinary};
    const auto n = static_cast<std::size_t>(std::max<std::int64_t>(0, f["POINTS_LENGTH"].integer()));
    const auto at = [&](std::string_view name, std::size_t stride) -> const std::uint8_t* {
        if (!f[name]) return nullptr;
        const auto offset = static_cast<std::size_t>(f[name]["byteOffset"].integer());
        return n <= bin.size && bin.holds(offset, n * stride) ? bin.data + offset : nullptr;
    };
    PointBatch out;
    Vec3d center;
    if (const auto c = f["RTC_CENTER"].numbers(); c.size() == 3) center = {c[0], c[1], c[2]};
    if (const auto* p = at("POSITION", 12)) {
        out.positions.resize(n);
        for (std::size_t i = 0; i < n; ++i, p += 12)
            out.positions[i] = place.transform(Vec3d{static_cast<double>(readAt<float>(p, 0)), static_cast<double>(readAt<float>(p, 4)), static_cast<double>(readAt<float>(p, 8))} + center);
    } else if (const auto* q = at("POSITION_QUANTIZED", 6)) {
        const auto o = f["QUANTIZED_VOLUME_OFFSET"].numbers(), s = f["QUANTIZED_VOLUME_SCALE"].numbers();
        if (o.size() != 3 || s.size() != 3) return std::unexpected(std::string("a quantized .pnts tile has no volume"));
        out.positions.resize(n);
        for (std::size_t i = 0; i < n; ++i, q += 6)
            out.positions[i] = place.transform(Vec3d{readAt<std::uint16_t>(q, 0) / 65535.0 * s[0] + o[0], readAt<std::uint16_t>(q, 2) / 65535.0 * s[1] + o[1],
                                                     readAt<std::uint16_t>(q, 4) / 65535.0 * s[2] + o[2]} + center);
    } else
        return std::unexpected(std::string("a .pnts tile has no position"));
    if (const auto* rgb = at("RGB", 3); rgb || at("RGBA", 4)) {
        const std::size_t stride = rgb ? 3 : 4;
        const auto* c = rgb ? rgb : at("RGBA", 4);
        out.rgb.resize(n);
        for (std::size_t i = 0; i < n; ++i, c += stride)
            out.rgb[i] = packRgb(c[0], c[1], c[2]);
    } else if (const auto* c565 = at("RGB565", 2)) {
        out.rgb.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint32_t c = readAt<std::uint16_t>(c565, i * 2);
            out.rgb[i] = packRgb((c >> 11) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31);
        }
    } else if (const auto k = f["CONSTANT_RGBA"].numbers(); k.size() >= 3)
        out.rgb.assign(n, packRgb(static_cast<std::uint32_t>(k[0]), static_cast<std::uint32_t>(k[1]), static_cast<std::uint32_t>(k[2])));
    // Per-point properties of the batch table, under the names the converters give them.
    if (batchJson > 0 && !f["BATCH_LENGTH"])
        if (const auto batch = json::parse({reinterpret_cast<const char*>(b.data()) + 28 + featureJson + featureBinary, batchJson})) {
            const Span values{b.data() + 28 + featureJson + featureBinary + batchJson, batchBinary};
            for (const auto& [name, reference] : batch->object()) {
                if (reference["type"].string() != "SCALAR") continue;
                static const std::unordered_map<std::string, std::pair<std::size_t, std::int64_t>> types{
                    {"BYTE", {1, 5120}}, {"UNSIGNED_BYTE", {1, 5121}}, {"SHORT", {2, 5122}}, {"UNSIGNED_SHORT", {2, 5123}}, {"UNSIGNED_INT", {4, 5125}}, {"FLOAT", {4, 5126}}};
                const auto type = types.find(reference["componentType"].string());
                const auto offset = static_cast<std::size_t>(reference["byteOffset"].integer());
                if (type == types.end() || !values.holds(offset, n * type->second.first)) continue;
                const auto each = [&](auto& to) {
                    to.resize(n);
                    for (std::size_t i = 0; i < n; ++i)
                        to[i] = static_cast<std::remove_reference_t<decltype(to[0])>>(std::max(0.0, component(values.data + offset + i * type->second.first, type->second.second, false)));
                };
                const auto key = io::lower(name);
                if (key == "intensity") each(out.intensity);
                else if (key == "classification") each(out.classification);
            }
        }
    return out;
}

/// The points of a glTF asset, in the coordinates of the tile (z up).
io::Result<PointBatch> decodeGltf(const io::Bytes& file, const std::string& uri, const Mat4d& place, const io::FetchOptions& options) {
    std::string_view text = io::asText(file);
    Span glbChunk;
    if (text.starts_with("glTF")) {
        if (file.size() < 20) return std::unexpected(std::string("a .glb tile is truncated"));
        const std::size_t length = readAt<std::uint32_t>(file.data(), 12);
        if (20 + length > file.size()) return std::unexpected(std::string("a .glb tile is truncated"));
        text = text.substr(20, length);
        if (28 + length <= file.size()) glbChunk = {file.data() + 28 + length, std::min<std::size_t>(readAt<std::uint32_t>(file.data(), 20 + length), file.size() - 28 - length)};
    }
    const auto parsed = json::parse(text);
    if (!parsed) return std::unexpected(parsed.error());
    const auto& g = *parsed;
    for (const auto& needed : g["extensionsRequired"].array())
        if (const auto& e = needed.string(); e != "KHR_mesh_quantization" && e != "KHR_materials_unlit")
            return std::unexpected(std::format("this glTF tile needs the extension {}, which is not supported", e));
    std::vector<io::Bytes> external;
    external.reserve(g["buffers"].array().size());
    std::vector<Span> buffers;
    for (const auto& b : g["buffers"].array()) {
        if (!b["uri"]) {
            buffers.push_back(glbChunk);
            continue;
        }
        if (b["uri"].string().starts_with("data:")) return std::unexpected(std::string("glTF buffers inside the JSON are not supported"));
        auto bytes = io::readAll(io::resolve(uri, b["uri"].string()), options);
        if (!bytes) return std::unexpected(bytes.error());
        external.push_back(std::move(*bytes));
        buffers.push_back({external.back().data(), external.back().size()});
    }
    struct View { const std::uint8_t* at{nullptr}; std::size_t count{0}, stride{0}, components{0}; std::int64_t type{0}; bool normalized{false}; };
    const auto accessor = [&](const json::Value& index) -> std::optional<View> {
        if (!index.isNumber()) return std::nullopt;
        const auto& a = g["accessors"][static_cast<std::size_t>(index.integer())];
        const auto& v = g["bufferViews"][static_cast<std::size_t>(a["bufferView"].integer(-1))];
        const auto buffer = static_cast<std::size_t>(v["buffer"].integer(-1));
        if (!a || !v || buffer >= buffers.size()) return std::nullopt;
        View out{.count = static_cast<std::size_t>(a["count"].integer()), .type = a["componentType"].integer(), .normalized = a["normalized"].boolean()};
        const auto& shape = a["type"].string();
        out.components = shape == "VEC3" ? 3 : shape == "VEC4" ? 4 : shape == "VEC2" ? 2 : 1;
        const auto bytes = componentSize(out.type) * out.components;
        out.stride = static_cast<std::size_t>(v["byteStride"].integer(static_cast<std::int64_t>(bytes)));
        const auto offset = static_cast<std::size_t>(v["byteOffset"].integer() + a["byteOffset"].integer());
        if (bytes == 0 || out.count == 0 || out.count > buffers[buffer].size || !buffers[buffer].holds(offset, (out.count - 1) * out.stride + bytes)) return std::nullopt;
        out.at = buffers[buffer].data + offset;
        return out;
    };
    PointBatch out;
    bool coloured = false;
    const auto visit = [&](auto& self, std::size_t index, const Mat4d& parent, int depth) -> void {
        if (depth > 64) return;
        const auto& node = g["nodes"][index];
        Mat4d local = matrixOf(node["matrix"]);
        if (!node["matrix"]) {
            const auto t = node["translation"].numbers(), r = node["rotation"].numbers(), s = node["scale"].numbers();
            const double x = r.size() == 4 ? r[0] : 0, y = r.size() == 4 ? r[1] : 0, z = r.size() == 4 ? r[2] : 0, w = r.size() == 4 ? r[3] : 1;
            const double sx = s.size() == 3 ? s[0] : 1, sy = s.size() == 3 ? s[1] : 1, sz = s.size() == 3 ? s[2] : 1;
            local.m = {(1 - 2 * (y * y + z * z)) * sx, 2 * (x * y + z * w) * sx, 2 * (x * z - y * w) * sx, 0, 2 * (x * y - z * w) * sy, (1 - 2 * (x * x + z * z)) * sy,
                       2 * (y * z + x * w) * sy, 0, 2 * (x * z + y * w) * sz, 2 * (y * z - x * w) * sz, (1 - 2 * (x * x + y * y)) * sz, 0,
                       t.size() == 3 ? t[0] : 0, t.size() == 3 ? t[1] : 0, t.size() == 3 ? t[2] : 0, 1};
        }
        const auto world = parent * local;
        if (node["mesh"])
            for (const auto& primitive : g["meshes"][static_cast<std::size_t>(node["mesh"].integer())]["primitives"].array()) {
                if (primitive["mode"].integer(4) != 0) continue;
                const auto position = accessor(primitive["attributes"]["POSITION"]);
                if (!position || position->components != 3) continue;
                const auto first = out.positions.size();
                const auto size = componentSize(position->type);
                for (std::size_t i = 0; i < position->count; ++i) {
                    const auto* p = position->at + i * position->stride;
                    out.positions.push_back(world.transform({component(p, position->type, position->normalized), component(p + size, position->type, position->normalized),
                                                             component(p + 2 * size, position->type, position->normalized)}));
                }
                const auto colour = accessor(primitive["attributes"]["COLOR_0"]);
                out.rgb.resize(out.positions.size(), packRgb(220, 220, 220));
                if (colour && colour->components >= 3 && colour->count == position->count) {
                    coloured = true;
                    const auto width = componentSize(colour->type);
                    const bool integer = colour->type != 5126;
                    for (std::size_t i = 0; i < colour->count; ++i) {
                        const auto channel = [&](std::size_t c) {
                            const double v = std::clamp(component(colour->at + i * colour->stride + c * width, colour->type, integer), 0.0, 1.0);
                            // glTF vertex colours are linear.
                            return static_cast<std::uint32_t>(std::lround(255 * (v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055)));
                        };
                        out.rgb[first + i] = packRgb(channel(0), channel(1), channel(2));
                    }
                }
            }
        for (const auto& child : node["children"].array())
            self(self, static_cast<std::size_t>(child.integer()), world, depth + 1);
    };
    // glTF is y up, the tiles are z up.
    Mat4d up;
    up.m = {1, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1};
    const auto& scene = g["scenes"][static_cast<std::size_t>(g["scene"].integer(0))];
    for (const auto& root : scene["nodes"].array())
        visit(visit, static_cast<std::size_t>(root.integer()), place * up, 0);
    if (!coloured) out.rgb.clear();
    return out;
}

class TilesetSource final : public NodeSource {
   public:
    static io::Result<std::shared_ptr<NodeSource>> open(const std::string& uri) {
        auto self = std::make_shared<TilesetSource>();
        self->options.cancellation = self->cancellation;
        auto root = self->readTileset(uri, Mat4d{}, 0, true);
        if (!root) return std::unexpected(root.error());
        self->root = *root;
        auto& d = self->description;
        d.format = "3D Tiles";
        const auto directory = uri.substr(0, uri.rfind('/'));
        d.name = directory.substr(directory.rfind('/') + 1);
        d.bounds = self->tiles[self->root].box;
        if (d.bounds.empty()) return std::unexpected(std::format("{}: the root tile has no volume", uri));
        // What the cloud carries is only written in its tiles: the first one with points says it.
        auto node = self->describe(self->root);
        std::vector<NodeDesc> front{node};
        for (int looked = 0; looked < 12 && !front.empty(); ++looked) {
            node = front.front();
            front.erase(front.begin());
            if (node.content)
                if (const auto batch = self->load(node); batch && !batch->empty()) {
                    d.attributes = batch->attributes();
                    break;
                }
            if (const auto children = self->expand(node)) front.insert(front.end(), children->begin(), children->end());
        }
        return self;
    }

    const CloudInfo& info() const override { return description; }
    std::vector<NodeDesc> roots() const override { return {describe(root)}; }
    io::Result<std::vector<NodeDesc>> expand(const NodeDesc& node) override {
        Tile tile;
        {
            const std::scoped_lock lock{mutex};
            tile = tiles.at(node.where);
        }
        if (tile.external && !tile.expanded) {
            const auto inner = readTileset(tile.uri, tile.placeLocal, tile.depth + 1, false);
            if (!inner) return std::unexpected(inner.error());
            const std::scoped_lock lock{mutex};
            auto& stored = tiles.at(node.where);
            if (!stored.expanded) {
                stored.expanded = true;
                stored.children.push_back(*inner);
            }
            tile = stored;
        }
        std::vector<NodeDesc> out;
        for (const auto child : tile.children)
            out.push_back(describe(child));
        return out;
    }
    io::Result<PointBatch> load(const NodeDesc& node) override {
        Tile tile;
        {
            const std::scoped_lock lock{mutex};
            tile = tiles.at(node.where);
        }
        const auto bytes = io::readAll(tile.uri, options);
        if (!bytes) return std::unexpected(bytes.error());
        return decode(*bytes, tile.uri, toLocal * tile.placeLocal, 0);
    }

   private:
    struct Tile {
        Box3d box;
        Mat4d placeLocal;  ///< From the tile to the tileset, before `toLocal`.
        double error{0};
        bool replaces{false}, external{false}, expanded{false};
        int depth{0};
        std::string uri;
        std::vector<std::size_t> children;
    };

    io::Result<PointBatch> decode(const io::Bytes& bytes, const std::string& uri, const Mat4d& place, int depth) const {
        const auto magic = io::asText(bytes).substr(0, 4);
        if (magic == "pnts") return decodePnts(bytes, place);
        if (magic == "cmpt" && bytes.size() >= 16 && depth < 8) {  // a composite tile: the points of its members
            PointBatch out;
            std::size_t at = 16;
            for (auto n = readAt<std::uint32_t>(bytes.data(), 12); n > 0 && at + 12 <= bytes.size(); --n) {
                const std::size_t length = readAt<std::uint32_t>(bytes.data(), at + 8);
                if (length < 12 || at + length > bytes.size()) break;
                const io::Bytes member(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + length));
                if (auto part = decode(member, uri, place, depth + 1)) {
                    if (out.empty()) out = std::move(*part);
                    else if (part->rgb.empty() == out.rgb.empty()) {
                        out.positions.append_range(part->positions);
                        out.rgb.append_range(part->rgb);
                        out.intensity.clear();
                        out.classification.clear();
                    }
                }
                at += length;
            }
            return out;
        }
        if (magic == "b3dm" || magic == "i3dm") return PointBatch{};  // meshes: nothing to show here
        return decodeGltf(bytes, uri, place, options);
    }

    /// The box of a bounding volume, once placed.
    Box3d volume(const json::Value& v, const Mat4d& place) const {
        Box3d out;
        if (const auto b = v["box"].numbers(); b.size() == 12) {
            for (int corner = 0; corner < 8; ++corner) {
                const double i = corner & 1 ? 1 : -1, j = corner & 2 ? 1 : -1, k = corner & 4 ? 1 : -1;
                out.extend(toLocal.transform(place.transform({b[0] + i * b[3] + j * b[6] + k * b[9], b[1] + i * b[4] + j * b[7] + k * b[10], b[2] + i * b[5] + j * b[8] + k * b[11]})));
            }
        } else if (const auto s = v["sphere"].numbers(); s.size() == 4) {
            const auto c = toLocal.transform(place.transform({s[0], s[1], s[2]}));
            const double r = s[3] * place.maxScale();
            out = {c - Vec3d{r, r, r}, c + Vec3d{r, r, r}};
        } else if (const auto g = v["region"].numbers(); g.size() == 6) {  // west, south, east, north in radians, heights: never transformed
            for (int corner = 0; corner < 27; ++corner) {
                const double lon = std::lerp(g[0], g[2], corner % 3 * 0.5), lat = std::lerp(g[1], g[3], corner / 3 % 3 * 0.5), h = std::lerp(g[4], g[5], corner / 9 * 0.5);
                out.extend(toLocal.transform(geocentric(lon, lat, h)));
            }
        }
        return out;
    }
    static Vec3d geocentric(double lon, double lat, double h) {
        constexpr double a = 6378137.0, e2 = 6.69437999014e-3;
        const double n = a / std::sqrt(1 - e2 * std::sin(lat) * std::sin(lat));
        return {(n + h) * std::cos(lat) * std::cos(lon), (n + h) * std::cos(lat) * std::sin(lon), (n * (1 - e2) + h) * std::sin(lat)};
    }
    /// A tileset placed on the globe is turned to a local frame: east, north, up at its centre.
    void settle(const Vec3d& c, const std::string& crs) {
        description.crs = crs;  // a tileset of ScanForge says which plane it is in
        if (crs.starts_with("EPSG:")) std::from_chars(crs.data() + 5, crs.data() + crs.size(), description.epsg);
        if (!crs.empty()) {
            describeCrs(description);
            return;
        }
        // On the globe, the centre is close to the ellipsoid. Projected coordinates can be as large: Lambert 93 reaches 7 000 km.
        constexpr double a = 6378137.0, b = 6356752.314;
        const double shape = std::hypot(std::hypot(c.x, c.y) / a, c.z / b), height = (shape - 1) * a;
        if (height < -600 || height > 12'000) return;
        const auto up = c.normalized();
        const auto east = Vec3d{-c.y, c.x, 0}.normalized();
        const auto north = up.cross(east);
        toLocal.m = {east.x, north.x, up.x, 0, east.y, north.y, up.y, 0, east.z, north.z, up.z, 0, -east.dot(c), -north.dot(c), -up.dot(c), 1};
        description.crs = "ECEF, local frame";
    }

    io::Result<std::size_t> readTileset(const std::string& uri, const Mat4d& place, int depth, bool first) {
        if (depth > 64) return std::unexpected(std::string("the tilesets are nested too deep"));
        const auto text = io::readAll(uri, options);
        if (!text) return std::unexpected(text.error());
        const auto document = json::parse(io::asText(*text));
        if (!document) return std::unexpected(std::format("{}: {}", uri, document.error()));
        const auto& rootTile = (*document)["root"];
        if (!rootTile) return std::unexpected(std::format("{}: not a 3D Tiles tileset (no root)", uri));
        if (first) settle(volume(rootTile["boundingVolume"], rootTile["transform"] ? matrixOf(rootTile["transform"]) : Mat4d{}).center(), (*document)["asset"]["extras"]["crs"].string());
        const std::scoped_lock lock{mutex};
        return add(rootTile, uri, place, depth, false);
    }
    io::Result<std::size_t> add(const json::Value& v, const std::string& base, const Mat4d& parent, int depth, bool replaces) {
        if (v["implicitTiling"]) return std::unexpected(std::string("implicit tiling (3D Tiles 1.1) is not supported"));
        if (depth > 400) return std::unexpected(std::string("the tiles are nested too deep"));
        Tile tile;
        tile.placeLocal = v["transform"] ? parent * matrixOf(v["transform"]) : parent;
        tile.box = volume(v["boundingVolume"], tile.placeLocal);
        tile.error = v["geometricError"].number();
        tile.depth = depth;
        if (const auto& refine = v["refine"].string(); !refine.empty()) replaces = io::lower(refine) == "replace";
        tile.replaces = replaces;
        std::vector<std::string> contents;
        const auto addContent = [&](const json::Value& c) {
            if (const auto& u = c["uri"] ? c["uri"].string() : c["url"].string(); !u.empty()) contents.push_back(io::resolve(base, u));
        };
        addContent(v["content"]);
        for (const auto& c : v["contents"].array())
            addContent(c);
        if (!contents.empty()) tile.uri = contents.front();
        tile.external = io::extensionOf(tile.uri) == ".json";
        const auto index = tiles.size();
        tiles.push_back(tile);
        // Further contents of a tile are shown as children of the same volume.
        for (std::size_t i = 1; i < contents.size(); ++i) {
            auto more = tile;
            more.uri = contents[i];
            more.external = io::extensionOf(more.uri) == ".json";
            tiles.push_back(more);
            tiles[index].children.push_back(tiles.size() - 1);
        }
        for (const auto& child : v["children"].array()) {
            const auto added = add(child, base, tile.placeLocal, depth + 1, replaces);
            if (!added) return added;
            tiles[index].children.push_back(*added);
        }
        return index;
    }
    NodeDesc describe(std::size_t index) const {
        const std::scoped_lock lock{mutex};
        const auto& t = tiles.at(index);
        NodeDesc d;
        d.key = {t.depth, static_cast<std::int32_t>(index), 0, 0};
        d.box = t.box.empty() ? description.bounds : t.box;
        d.size = std::max(d.box.maxExtent(), 1e-6);
        d.origin = d.box.center() - Vec3d{d.size, d.size, d.size} * 0.5;
        // The geometric error of a point tile is close to the distance of its points; a leaf says 0.
        d.spacing = t.error > 0 ? std::min(t.error, d.size / 8) : d.size / 256;
        d.regular = false;
        d.replaces = t.replaces;
        d.content = !t.uri.empty() && !t.external;
        d.expandable = t.external || !t.children.empty();
        d.where = index;
        return d;
    }

    io::FetchOptions options;
    CloudInfo description;
    Mat4d toLocal;
    std::size_t root{0};
    mutable std::mutex mutex;
    std::vector<Tile> tiles;
};
}  // namespace

io::Result<std::shared_ptr<NodeSource>> openTileset(const std::string& uri) { return TilesetSource::open(uri); }

}  // namespace scanforge
