module scanforge;

import std.compat;
import :source;
import :octree;
import :las;
import :bytes;
import :json;

namespace fs = std::filesystem;

namespace scanforge {

namespace {
/// Several clouds under one root: the nodes of a member carry its number.
class ComposedSource final : public NodeSource {
   public:
    ComposedSource(std::vector<std::shared_ptr<NodeSource>> p, std::string name) : parts(std::move(p)) {
        description = parts.front()->info();
        description.name = std::move(name);
        description.points = 0;
        for (const auto& part : parts) {
            description.bounds.extend(part->info().bounds);
            description.points += part->info().points;
        }
        description.parts = static_cast<std::uint32_t>(parts.size());
        describeCrs(description);
    }
    void warn(std::string what) { description.warning = std::move(what); }
    const CloudInfo& info() const override { return description; }
    std::vector<NodeDesc> roots() const override {
        std::vector<NodeDesc> out;
        for (std::uint32_t i = 0; i < parts.size(); ++i)
            for (auto& node : mark(parts[i]->roots(), i))
                out.push_back(node);
        return out;
    }
    io::Result<std::vector<NodeDesc>> expand(const NodeDesc& node) override {
        auto out = parts.at(node.part)->expand(node);
        if (out) *out = mark(std::move(*out), node.part);
        return out;
    }
    io::Result<PointBatch> load(const NodeDesc& node) override { return parts.at(node.part)->load(node); }
    void cancel() noexcept override {
        for (const auto& part : parts)
            part->cancel();
    }

   private:
    static std::vector<NodeDesc> mark(std::vector<NodeDesc> nodes, std::uint32_t part) {
        for (auto& n : nodes)
            n.part = part;
        return nodes;
    }
    std::vector<std::shared_ptr<NodeSource>> parts;
    CloudInfo description;
};

std::string fileName(const std::string& uri) { return fs::path(uri.substr(0, io::isRemote(uri) ? uri.find_first_of("?#") : std::string::npos)).filename().string(); }
}  // namespace

std::shared_ptr<NodeSource> compose(std::vector<std::shared_ptr<NodeSource>> parts, std::string name) {
    return std::make_shared<ComposedSource>(std::move(parts), std::move(name));
}

io::Result<std::shared_ptr<NodeSource>> openLidarHd(double xmin, double ymin, double xmax, double ymax, const OpenOptions& options) {
    if (!(xmax > xmin) || !(ymax > ymin) || xmax - xmin > 20'000 || ymax - ymin > 20'000) return std::unexpected(std::string("ign: the rectangle is empty or wider than 20 km"));
    // The index of the programme gives, for each square kilometre, the address of its COPC file.
    const auto query = std::format("https://data.geopf.fr/wfs/ows?SERVICE=WFS&VERSION=2.0.0&REQUEST=GetFeature&TYPENAMES=IGNF_LIDAR-HD_METADONNEE:metadata"
                                   "&OUTPUTFORMAT=application/json&SRSNAME=EPSG:2154&PROPERTYNAME=url_npl,coordonnees_nw&BBOX={},{},{},{},EPSG:2154&COUNT=400",
                                   xmin + 1, ymin + 1, xmax - 1, ymax - 1);
    if (options.progress) options.progress("catalogue", 0);
    const auto text = io::fetch(query, {.cancellation = options.cancellation});
    if (!text) return std::unexpected(text.error());
    const auto index = json::parse(io::asText(*text));
    if (!index) return std::unexpected(std::format("the LiDAR HD index: {}", index.error()));
    std::vector<std::string> urls;
    for (const auto& f : (*index)["features"].array())
        if (const auto& url = f["properties"]["url_npl"].string(); url.ends_with(".laz")) {
            // "0367-6847": the north west corner, in kilometres. The server also answers with the neighbours.
            const auto& corner = f["properties"]["coordonnees_nw"].string();
            double x = 0, y = 0;
            const auto dash = corner.find('-');
            if (dash == std::string::npos) continue;
            std::from_chars(corner.data(), corner.data() + dash, x);
            std::from_chars(corner.data() + dash + 1, corner.data() + corner.size(), y);
            if (x * 1000 + 1000 > xmin && x * 1000 < xmax && y * 1000 > ymin && y * 1000 - 1000 < ymax) urls.push_back(url);
        }
    if (urls.empty()) return std::unexpected(std::string("the LiDAR HD programme has published nothing here yet"));
    std::vector<std::shared_ptr<NodeSource>> parts(urls.size());
    std::atomic<std::size_t> done{0};
    std::mutex mutex;
    std::string why;
    // Twice: the second pass, with less haste, for those that a busy server refused.
    for (const std::size_t together : {std::size_t{10}, std::size_t{3}}) {
        std::atomic<std::size_t> next{0};
        std::vector<std::jthread> openers;
        for (std::size_t t = 0; t < std::min(urls.size(), together); ++t)
            openers.emplace_back([&] {
                for (std::size_t i; (i = next++) < urls.size() && !options.cancellation.cancelled();) {
                    if (parts[i]) continue;
                    auto part = openCopc(urls[i]);
                    const std::scoped_lock lock{mutex};
                    if (!part) {
                        why = part.error();
                        continue;
                    }
                    parts[i] = *part;
                    if (options.progress) options.progress("catalogue", static_cast<double>(++done) / static_cast<double>(urls.size()));
                }
            });
    }
    std::erase(parts, nullptr);
    if (parts.empty()) return std::unexpected(why.empty() ? std::string("cancelled") : why);
    const auto missing = urls.size() - parts.size();
    auto whole = std::make_shared<ComposedSource>(std::move(parts), "LiDAR HD");
    if (missing > 0) whole->warn(std::format("{} of the {} files of this place could not be opened: {}", missing, urls.size(), why));
    return whole;
}

bool isSupportedFile(const fs::path& path) {
    static const std::set<std::string> extensions{".las", ".laz", ".pcd", ".ply", ".e57", ".xyz", ".pts", ".csv", ".txt", ".asc"};
    const auto name = path.filename().string();
    return name == "ept.json" || name == "tileset.json" || name == "metadata.json" || extensions.contains(io::extensionOf(name));
}

io::Result<std::shared_ptr<NodeSource>> openSource(const std::string& given, const OpenOptions& options) {
    auto uri = given;
    if (uri.starts_with("ign:")) {
        std::array<double, 4> r{};
        const char* at = uri.data() + 4;
        const char* end = uri.data() + uri.size();
        for (auto& v : r) {
            const auto read = std::from_chars(at, end, v);
            if (read.ec != std::errc{}) return std::unexpected(std::string("expected ign:xmin,ymin,xmax,ymax in Lambert 93 metres"));
            at = std::min(read.ptr + 1, end);
        }
        return openLidarHd(r[0], r[1], r[2], r[3], options);
    }
    if (!io::isRemote(uri)) {
        if (uri.starts_with("file://")) uri.erase(0, 7);
        std::error_code error;
        if (!fs::exists(uri, error)) return std::unexpected(std::format("{}: no such file", uri));
        if (fs::is_directory(uri, error)) {
            const fs::path directory(uri);
            for (const char* name : {"ept.json", "tileset.json", "metadata.json"})
                if (fs::exists(directory / name, error)) return openSource((directory / name).string(), options);
            return std::unexpected(std::format("{}: no ept.json, tileset.json or metadata.json in this directory", uri));
        }
    }
    const auto name = fileName(uri), extension = io::extensionOf(uri);
    if (name == "ept.json") return openEpt(uri);
    if (name == "metadata.json") return openPotree(uri);
    if (extension == ".json") return openTileset(uri);
    if (extension == ".laz") {
        // A COPC file says so in its first record, whatever its name.
        const auto file = io::ByteSource::open(uri, options.cancellation);
        if (!file) return std::unexpected(file.error());
        const auto head = (*file)->read(0, 589);
        if (!head) return std::unexpected(head.error());
        if (head->size() >= 381 && std::memcmp(head->data() + 377, "copc", 4) == 0) return openCopc(uri);
    }
    auto points = loadFlat(uri, options);
    if (!points) return std::unexpected(points.error());
    if (points->size() > std::numeric_limits<std::uint32_t>::max()) return std::unexpected(std::format("{}: convert a cloud of more than 4 billion points to COPC first", uri));
    CloudInfo info;
    info.name = name;
    info.format = extension.empty() ? "" : extension.substr(1);
    for (auto& c : info.format)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (extension == ".las" || extension == ".laz")
        if (const auto file = io::ByteSource::open(uri); file)
            if (const auto head = (*file)->read(0, 1 << 16); head)
                if (const auto header = las::parseHeader(*head); header) {
                    info.software = header->software;
                    for (const auto& v : las::parseVlrs(*head, *header))
                        if (v.user == "LASF_Projection" && v.record == 2112) info.wkt = std::string(io::asText(v.data)).c_str();
                }
    return std::make_shared<MemorySource>(std::move(*points), std::move(info), options);
}

io::Result<PointBatch> loadAll(NodeSource& source, int maxDepth, const OpenOptions& options) {
    std::vector<NodeDesc> nodes;
    auto front = source.roots();
    while (!front.empty()) {
        std::vector<std::vector<NodeDesc>> found(front.size());
        std::mutex mutex;
        std::string why;
        parallelChunks(front.size(), 1, [&](std::size_t b, std::size_t e) {
            for (auto i = b; i < e; ++i) {
                if (!front[i].expandable || front[i].key.depth >= maxDepth) continue;
                if (auto children = source.expand(front[i])) found[i] = std::move(*children);
                else {
                    const std::scoped_lock lock{mutex};
                    why = children.error();
                }
            }
        });
        if (!why.empty()) return std::unexpected(why);
        std::vector<NodeDesc> next;
        for (std::size_t i = 0; i < front.size(); ++i) {
            // A tile that its children replace repeats their points.
            if (front[i].content && !(front[i].replaces && !found[i].empty())) nodes.push_back(front[i]);
            next.append_range(found[i]);
        }
        front = std::move(next);
    }
    std::vector<PointBatch> parts(nodes.size());
    std::mutex mutex;
    std::string why;
    std::atomic<std::size_t> done{0};
    parallelChunks(nodes.size(), 1, [&](std::size_t b, std::size_t e) {
        for (auto i = b; i < e; ++i) {
            if (auto part = source.load(nodes[i])) parts[i] = std::move(*part);
            else {
                const std::scoped_lock lock{mutex};
                why = part.error();
            }
            if (options.progress) options.progress("read", static_cast<double>(++done) / static_cast<double>(nodes.size()));
        }
    });
    if (!why.empty()) return std::unexpected(why);
    PointBatch out;
    Attributes shared{true, true, true, true, true, true};
    std::size_t total = 0;
    for (const auto& p : parts) {
        if (p.empty()) continue;
        const auto a = p.attributes();
        shared = {shared.rgb && a.rgb, shared.intensity && a.intensity, shared.classification && a.classification, shared.returns && a.returns, shared.sourceId && a.sourceId, shared.gpsTime && a.gpsTime};
        total += p.size();
    }
    out.positions.reserve(total);
    for (auto& p : parts) {
        out.positions.append_range(p.positions);
        if (shared.rgb) out.rgb.append_range(p.rgb);
        if (shared.intensity) out.intensity.append_range(p.intensity);
        if (shared.classification) out.classification.append_range(p.classification);
        if (shared.returns) out.returns.append_range(p.returns);
        if (shared.sourceId) out.sourceId.append_range(p.sourceId);
        if (shared.gpsTime) out.gpsTime.append_range(p.gpsTime);
        p = {};
    }
    return out;
}

}  // namespace scanforge
