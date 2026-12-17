module scanforge;

import std.compat;
import :octree;
import :las;
import :bytes;
import :json;

namespace fs = std::filesystem;

namespace scanforge {

namespace {
using io::append;
using io::Bytes;
using io::Result;

std::string nameOf(const NodeKey& k) { return std::format("{}-{}-{}-{}", k.depth, k.x, k.y, k.z); }
std::span<const std::uint8_t> bytesOf(std::string_view s) { return {reinterpret_cast<const std::uint8_t*>(s.data()), s.size()}; }

las::Header headerFor(const MemorySource& s) {
    las::Header h;
    h.format = las::formatFor(s.info().attributes);
    h.recordLength = h.baseLength();
    h.compressed = true;
    h.points = s.points().size();
    h.bounds = s.info().bounds;
    const auto c = h.bounds.center();
    h.offset = {std::floor(c.x), std::floor(c.y), std::floor(c.z)};
    const double extent = std::max(h.bounds.maxExtent(), 1e-6);
    const double finest = std::max(std::pow(10.0, std::floor(std::log10(extent / 1e8))), 1e-9);
    h.scale = Vec3d{1, 1, 1} * (extent > 10 ? std::max(0.001, finest) : finest);
    return h;
}

/// Runs `body(i)` for each node; the first error it returns ends up as the result.
template <typename Body>
Result<void> forEachNode(const MemorySource& source, Body&& body) {
    std::mutex mutex;
    std::string why;
    parallelChunks(source.nodes().size(), 1, [&](std::size_t b, std::size_t e) {
        for (auto i = b; i < e; ++i)
            if (const Result<void> done = body(i); !done) {
                const std::scoped_lock lock{mutex};
                why = done.error();
            }
    });
    if (!why.empty()) return std::unexpected(why);
    return {};
}
Result<void> makeDirectories(std::initializer_list<fs::path> directories) {
    for (const auto& d : directories) {
        std::error_code error;
        fs::create_directories(d, error);
        if (error) return std::unexpected(std::format("{}: {}", d.string(), error.message()));
    }
    return {};
}
}  // namespace

Result<void> writeCopc(const fs::path& path, const MemorySource& source) {
    auto h = headerFor(source);
    const auto& nodes = source.nodes();
    std::vector<Bytes> chunks(nodes.size());
    if (const auto done = forEachNode(source, [&](std::size_t i) -> Result<void> {
            const auto points = source.pointsOf(nodes[i]);
            auto chunk = las::encodeChunk(las::encodeRecords(points, h), points.size(), h);
            if (!chunk) return std::unexpected(chunk.error());
            chunks[i] = std::move(*chunk);
            return {};
        });
        !done)
        return done;
    Bytes info;
    const double half = source.cubeSize() / 2;
    append(info, source.origin() + Vec3d{half, half, half});
    append(info, half);
    append(info, source.spacing());
    info.resize(160);
    const auto& gps = source.points().gpsTime;
    const auto [first, last] = gps.empty() ? std::pair{0.0, 0.0} : std::pair{*std::ranges::min_element(gps), *std::ranges::max_element(gps)};
    std::memcpy(info.data() + 56, &first, 8);
    std::memcpy(info.data() + 64, &last, 8);
    std::vector<las::Vlr> vlrs{{"copc", 1, info}, las::laszipVlr(h.format, 0xFFFFFFFF)};
    if (const auto& wkt = source.info().wkt; !wkt.empty() && wkt.size() < 65'000) vlrs.push_back({"LASF_Projection", 2112, Bytes(wkt.begin(), wkt.end())});
    const auto returns = las::countReturns(source.points());
    const auto headSize = las::encodeHeader(h, vlrs, returns).size();
    // The layout: header, offset of the chunk table, chunks, chunk table, then the hierarchy in an extended record.
    std::uint64_t at = headSize + 8;
    Bytes hierarchy;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> table;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& k = nodes[i].key;
        append(hierarchy, std::array<std::int32_t, 4>{k.depth, k.x, k.y, k.z});
        append(hierarchy, at);
        append(hierarchy, static_cast<std::int32_t>(chunks[i].size()));
        append(hierarchy, static_cast<std::int32_t>(nodes[i].count));
        table.emplace_back(nodes[i].count, chunks[i].size());
        at += chunks[i].size();
    }
    const auto tableAt = at;
    const auto tableBytes = las::encodeChunkTable(table, true);
    h.evlrOffset = tableAt + tableBytes.size();
    h.evlrCount = 1;
    const std::uint64_t rootAt = h.evlrOffset + 60, rootSize = hierarchy.size();
    std::memcpy(vlrs[0].data.data() + 40, &rootAt, 8);
    std::memcpy(vlrs[0].data.data() + 48, &rootSize, 8);
    Bytes record(60);
    std::memcpy(record.data() + 2, "copc", 4);
    const std::uint16_t id = 1000;
    std::memcpy(record.data() + 18, &id, 2);
    std::memcpy(record.data() + 20, &rootSize, 8);
    std::ofstream file(path, std::ios::binary);
    const auto put = [&](const Bytes& b) { file.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); };
    put(las::encodeHeader(h, vlrs, returns));
    Bytes where;
    append(where, tableAt);
    put(where);
    for (const auto& c : chunks)
        put(c);
    put(tableBytes);
    put(record);
    put(hierarchy);
    file.close();
    if (!file) return std::unexpected(std::format("{}: cannot be written", path.string()));
    return {};
}

Result<void> writeEpt(const fs::path& directory, const MemorySource& source) {
    if (const auto made = makeDirectories({directory / "ept-data", directory / "ept-hierarchy"}); !made) return made;
    const auto h = headerFor(source);
    std::string hierarchy;
    for (const auto& n : source.nodes())
        hierarchy += std::format("{}\n  \"{}\": {}", hierarchy.empty() ? "{" : ",", nameOf(n.key), n.count);
    hierarchy += "\n}\n";
    const auto& d = source.info();
    const auto low = source.origin();
    const double side = source.cubeSize();
    const auto integer = [](const char* name, const char* type, int size) { return std::format("{{\"name\": \"{}\", \"type\": \"{}\", \"size\": {}}}", name, type, size); };
    std::string schema;
    for (int axis = 0; axis < 3; ++axis)
        schema += std::format("{}{{\"name\": \"{}\", \"type\": \"signed\", \"size\": 4, \"scale\": {}, \"offset\": {}}}", axis ? ", " : "", "XYZ"[axis], h.scale.x,
                              axis == 0 ? h.offset.x : axis == 1 ? h.offset.y : h.offset.z);
    for (const auto& [name, size, present] : {std::tuple{"Intensity", 2, true}, {"ReturnNumber", 1, true}, {"NumberOfReturns", 1, true}, {"Classification", 1, true}, {"PointSourceId", 2, true},
                                              {"Red", 2, d.attributes.rgb}, {"Green", 2, d.attributes.rgb}, {"Blue", 2, d.attributes.rgb}})
        if (present) schema += ", " + integer(name, "unsigned", size);
    schema += ", " + integer("GpsTime", "float", 8);
    const auto description = std::format(
        "{{\n  \"version\": \"1.1.0\",\n  \"dataType\": \"laszip\",\n  \"hierarchyType\": \"json\",\n  \"points\": {},\n  \"span\": {},\n"
        "  \"bounds\": [{}, {}, {}, {}, {}, {}],\n  \"boundsConforming\": [{}, {}, {}, {}, {}, {}],\n  \"schema\": [{}],\n  \"srs\": {{{}\"wkt\": {}}}\n}}\n",
        d.points, 1 << MemorySource::gridBits, low.x, low.y, low.z, low.x + side, low.y + side, low.z + side, d.bounds.min.x, d.bounds.min.y, d.bounds.min.z, d.bounds.max.x, d.bounds.max.y,
        d.bounds.max.z, schema, d.epsg ? std::format("\"authority\": \"EPSG\", \"horizontal\": \"{}\", ", d.epsg) : "", json::quote(d.wkt));
    if (const auto done = forEachNode(source, [&](std::size_t i) -> Result<void> {
            const auto& node = source.nodes()[i];
            return las::write(directory / "ept-data" / (nameOf(node.key) + ".laz"), source.pointsOf(node), true, d.wkt);
        });
        !done)
        return done;
    if (const auto done = io::writeFile(directory / "ept-hierarchy" / "0-0-0-0.json", bytesOf(hierarchy)); !done) return done;
    return io::writeFile(directory / "ept.json", bytesOf(description));
}

Result<void> writeTileset(const fs::path& directory, const MemorySource& source, bool gltf) {
    if (const auto made = makeDirectories({directory / "tiles"}); !made) return made;
    const auto& nodes = source.nodes();
    const auto center = source.info().bounds.center();
    std::vector<Box3d> boxes(nodes.size());
    const auto done = forEachNode(source, [&](std::size_t i) -> Result<void> {
        const auto p = source.pointsOf(nodes[i]);
        boxes[i] = p.bounds();
        const auto c = boxes[i].center();
        Bytes positions, colours;
        Box3d local;
        for (const auto& q : p.positions) {
            const auto v = q - (gltf ? center : c);
            // glTF is y up.
            const std::array<float, 3> f = gltf ? std::array{static_cast<float>(v.x), static_cast<float>(v.z), static_cast<float>(-v.y)}
                                                : std::array{static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
            local.extend(Vec3d{static_cast<double>(f[0]), static_cast<double>(f[1]), static_cast<double>(f[2])});
            append(positions, f);
        }
        for (const auto rgb : p.rgb) {
            if (!gltf) {
                colours.insert(colours.end(), {static_cast<std::uint8_t>(rgb), static_cast<std::uint8_t>(rgb >> 8), static_cast<std::uint8_t>(rgb >> 16)});
                continue;
            }
            for (int s = 0; s < 24; s += 8) {  // linear, on 16 bits
                const double v = ((rgb >> s) & 255) / 255.0;
                append(colours, static_cast<std::uint16_t>(std::lround(65535 * (v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4)))));
            }
            append(colours, std::uint16_t{65535});
        }
        Bytes out;
        if (gltf) {
            const bool coloured = !colours.empty();
            auto text = std::format(
                R"({{"asset":{{"version":"2.0","generator":"ScanForge"}},"scene":0,"scenes":[{{"nodes":[0]}}],"nodes":[{{"mesh":0}}],"meshes":[{{"primitives":[{{"mode":0,"attributes":{{"POSITION":0{}}}}}]}}],)"
                R"("buffers":[{{"byteLength":{}}}],"bufferViews":[{{"buffer":0,"byteLength":{}}}{}],"accessors":[{{"bufferView":0,"componentType":5126,"count":{},"type":"VEC3","min":[{},{},{}],"max":[{},{},{}]}}{}]}})",
                coloured ? ",\"COLOR_0\":1" : "", positions.size() + colours.size(), positions.size(),
                coloured ? std::format(",{{\"buffer\":0,\"byteOffset\":{},\"byteLength\":{}}}", positions.size(), colours.size()) : "", p.size(), static_cast<float>(local.min.x),
                static_cast<float>(local.min.y), static_cast<float>(local.min.z), static_cast<float>(local.max.x), static_cast<float>(local.max.y), static_cast<float>(local.max.z),
                coloured ? std::format(",{{\"bufferView\":1,\"componentType\":5123,\"normalized\":true,\"count\":{},\"type\":\"VEC4\"}}", p.size()) : "");
            text.resize((text.size() + 3) / 4 * 4, ' ');
            const auto binary = static_cast<std::uint32_t>(positions.size() + colours.size());
            for (const char ch : {'g', 'l', 'T', 'F'}) out.push_back(static_cast<std::uint8_t>(ch));
            append(out, std::uint32_t{2});
            append(out, static_cast<std::uint32_t>(12 + 8 + text.size() + 8 + binary));
            append(out, static_cast<std::uint32_t>(text.size()));
            append(out, std::uint32_t{0x4E4F534A});
            out.append_range(bytesOf(text));
            append(out, binary);
            append(out, std::uint32_t{0x004E4942});
        } else {
            auto text = std::format("{{\"POINTS_LENGTH\":{},\"RTC_CENTER\":[{},{},{}],\"POSITION\":{{\"byteOffset\":0}}{}}}", p.size(), c.x - center.x, c.y - center.y, c.z - center.z,
                                    colours.empty() ? "" : std::format(",\"RGB\":{{\"byteOffset\":{}}}", positions.size()));
            text.resize((28 + text.size() + 7) / 8 * 8 - 28, ' ');
            // Intensity and classification go to the batch table.
            Bytes batch;
            std::string batchText;
            if (!p.intensity.empty()) {
                batchText += "\"Intensity\":{\"byteOffset\":0,\"componentType\":\"UNSIGNED_SHORT\",\"type\":\"SCALAR\"}";
                for (const auto v : p.intensity) append(batch, v);
            }
            if (!p.classification.empty()) {
                batchText += std::format("{}\"Classification\":{{\"byteOffset\":{},\"componentType\":\"UNSIGNED_BYTE\",\"type\":\"SCALAR\"}}", batchText.empty() ? "" : ",", batch.size());
                batch.append_range(p.classification);
            }
            while (colours.size() % 8 != (8 - positions.size() % 8) % 8) colours.push_back(0);
            if (!batchText.empty()) {
                batchText = "{" + batchText + "}";
                batchText.resize((batchText.size() + 7) / 8 * 8, ' ');
                batch.resize((batch.size() + 7) / 8 * 8);
            }
            for (const char ch : {'p', 'n', 't', 's'}) out.push_back(static_cast<std::uint8_t>(ch));
            append(out, std::uint32_t{1});
            append(out, static_cast<std::uint32_t>(28 + text.size() + positions.size() + colours.size() + batchText.size() + batch.size()));
            append(out, static_cast<std::uint32_t>(text.size()));
            append(out, static_cast<std::uint32_t>(positions.size() + colours.size()));
            append(out, static_cast<std::uint32_t>(batchText.size()));
            append(out, static_cast<std::uint32_t>(batch.size()));
            out.append_range(bytesOf(text));
            out.append_range(positions);
            out.append_range(colours);
            out.append_range(bytesOf(batchText));
            out.append_range(batch);
            return io::writeFile(directory / "tiles" / (nameOf(nodes[i].key) + ".pnts"), out);
        }
        out.append_range(positions);
        out.append_range(colours);
        return io::writeFile(directory / "tiles" / (nameOf(nodes[i].key) + ".glb"), out);
    });
    if (!done) return done;
    // The volume of a tile holds its children: deepest first, which the order of the nodes gives backwards.
    for (auto i = nodes.size(); i-- > 0;)
        for (const auto child : nodes[i].children)
            if (child >= 0) boxes[i].extend(boxes[static_cast<std::size_t>(child)]);
    const auto tile = [&](auto& self, std::size_t i) -> std::string {
        const auto c = boxes[i].center() - center;
        const auto s = boxes[i].size() * 0.5;
        const bool leaf = std::ranges::all_of(nodes[i].children, [](auto v) { return v < 0; });
        auto out = std::format("{{\"boundingVolume\":{{\"box\":[{},{},{},{},0,0,0,{},0,0,0,{}]}},\"geometricError\":{},\"content\":{{\"uri\":\"tiles/{}.{}\"}}", c.x, c.y, c.z,
                               std::max(s.x, 1e-6), std::max(s.y, 1e-6), std::max(s.z, 1e-6), leaf ? 0.0 : source.spacing() / (1 << nodes[i].key.depth), nameOf(nodes[i].key), gltf ? "glb" : "pnts");
        std::string children;
        for (const auto child : nodes[i].children)
            if (child >= 0) children += (children.empty() ? "" : ",\n") + self(self, static_cast<std::size_t>(child));
        if (!children.empty()) out += ",\"children\":[" + children + "]";
        return out + "}";
    };
    if (nodes.empty()) return std::unexpected(std::string("there is no point to write"));
    auto root = tile(tile, 0);
    root.insert(1, std::format("\"refine\":\"ADD\",\"transform\":[1,0,0,0,0,1,0,0,0,0,1,0,{},{},{},1],", center.x, center.y, center.z));
    const auto text = std::format("{{\"asset\":{{\"version\":\"{}\",\"generator\":\"ScanForge\",\"extras\":{{\"crs\":{}}}}},\"geometricError\":{},\"root\":{}}}\n", gltf ? "1.1" : "1.0",
                                  json::quote(source.info().crs.empty() ? "local" : source.info().crs), source.spacing() * 2, root);
    return io::writeFile(directory / "tileset.json", bytesOf(text));
}

Result<void> writePly(const fs::path& path, const PointBatch& p) {
    std::string head = std::format("ply\nformat binary_little_endian 1.0\ncomment ScanForge\nelement vertex {}\nproperty double x\nproperty double y\nproperty double z\n", p.size());
    if (!p.rgb.empty()) head += "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    if (!p.intensity.empty()) head += "property ushort intensity\n";
    if (!p.classification.empty()) head += "property uchar classification\n";
    head += "end_header\n";
    Bytes out(head.begin(), head.end());
    out.reserve(head.size() + p.size() * 30);
    for (std::size_t i = 0; i < p.size(); ++i) {
        append(out, p.positions[i]);
        if (!p.rgb.empty())
            for (int s = 0; s < 24; s += 8) out.push_back(static_cast<std::uint8_t>(p.rgb[i] >> s));
        if (!p.intensity.empty()) append(out, p.intensity[i]);
        if (!p.classification.empty()) out.push_back(p.classification[i]);
    }
    return io::writeFile(path, out);
}

}  // namespace scanforge
