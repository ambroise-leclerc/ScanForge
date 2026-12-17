module scanforge;

import std.compat;
import :source;
import :las;
import :bytes;

// COPC 1.0, https://copc.io: a LAZ 1.4 file whose chunks are the nodes of an octree, with its hierarchy in an EVLR made of pages.

namespace scanforge {

namespace {
using io::readAt;

class CopcSource final : public NodeSource {
   public:
    static io::Result<std::shared_ptr<NodeSource>> open(const std::string& uri) {
        auto self = std::make_shared<CopcSource>();
        auto file = io::ByteSource::open(uri, self->cancellation);
        if (!file) return std::unexpected(file.error());
        self->file = std::move(*file);
        auto head = self->file->read(0, 1 << 16);
        if (!head) return std::unexpected(head.error());
        auto header = las::parseHeader(*head);
        if (!header) return std::unexpected(std::format("{}: {}", uri, header.error()));
        if (header->pointOffset > head->size() && header->pointOffset < (16U << 20)) {
            head = self->file->read(0, header->pointOffset);
            if (!head) return std::unexpected(head.error());
        }
        self->header = *header;
        auto& d = self->description;
        const std::uint8_t* copc = nullptr;
        const auto vlrs = las::parseVlrs(*head, *header);
        for (const auto& v : vlrs) {
            if (v.user == "copc" && v.record == 1 && v.data.size() >= 72) copc = v.data.data();
            if (v.user == "LASF_Projection" && v.record == 2112) d.wkt = std::string(io::asText(v.data)).c_str();
        }
        if (!copc) return std::unexpected(std::format("{}: no COPC record: this is a plain LAZ file", uri));
        const Vec3d center{readAt<double>(copc, 0), readAt<double>(copc, 8), readAt<double>(copc, 16)};
        const double half = readAt<double>(copc, 24);
        if (!(half > 0) || !std::isfinite(half)) return std::unexpected(std::format("{}: the COPC cube is not plausible", uri));
        self->corner = center - Vec3d{half, half, half};
        self->side = 2 * half;
        self->spacing = readAt<double>(copc, 32);
        d.name = std::filesystem::path(uri.substr(0, uri.find('?'))).filename().string();
        d.format = "COPC";
        d.software = header->software;
        d.bounds = header->bounds;
        d.points = header->points;
        d.attributes = header->attributes();
        describeCrs(d);
        if (auto page = self->readPage(readAt<std::uint64_t>(copc, 40), readAt<std::uint64_t>(copc, 48)); !page) return std::unexpected(page.error());
        if (!self->entries.contains(NodeKey{})) return std::unexpected(std::format("{}: the COPC hierarchy has no root", uri));
        return self;
    }

    const CloudInfo& info() const override { return description; }
    std::vector<NodeDesc> roots() const override {
        const std::scoped_lock lock{mutex};
        return {describe({}, entries.at({}))};
    }
    io::Result<std::vector<NodeDesc>> expand(const NodeDesc& node) override {
        std::vector<NodeDesc> out;
        for (int octant = 0; octant < 8; ++octant) {
            const auto key = node.key.child(octant);
            std::optional<Entry> entry = find(key);
            if (entry && entry->count < 0) {  // another page of the hierarchy
                if (const auto page = readPage(entry->offset, static_cast<std::uint64_t>(entry->size)); !page) return std::unexpected(page.error());
                entry = find(key);
                if (entry && entry->count < 0) return std::unexpected(std::string("a page of the COPC hierarchy does not hold its own root"));
            }
            if (entry) out.push_back(describe(key, *entry));
        }
        return out;
    }
    io::Result<PointBatch> load(const NodeDesc& node) override {
        auto chunk = file->read(node.where, node.length);
        if (!chunk) return std::unexpected(chunk.error());
        if (chunk->size() != node.length) return std::unexpected(std::string("a COPC node is truncated"));
        return las::decodeChunk(*chunk, node.points, header);
    }

   private:
    struct Entry {
        std::uint64_t offset;
        std::int32_t size, count;
    };

    std::optional<Entry> find(const NodeKey& key) const {
        const std::scoped_lock lock{mutex};
        const auto found = entries.find(key);
        return found == entries.end() ? std::nullopt : std::optional{found->second};
    }
    io::Result<void> readPage(std::uint64_t offset, std::uint64_t size) {
        if (size % 32 != 0 || size > (std::uint64_t{1} << 28)) return std::unexpected(std::string("a page of the COPC hierarchy is not plausible"));
        const auto page = file->read(offset, size);
        if (!page) return std::unexpected(page.error());
        if (page->size() != size) return std::unexpected(std::string("a page of the COPC hierarchy is truncated"));
        const std::scoped_lock lock{mutex};
        for (std::size_t at = 0; at < size; at += 32) {
            const auto* p = page->data() + at;
            const NodeKey key{readAt<std::int32_t>(p, 0), readAt<std::int32_t>(p, 4), readAt<std::int32_t>(p, 8), readAt<std::int32_t>(p, 12)};
            const Entry entry{readAt<std::uint64_t>(p, 16), readAt<std::int32_t>(p, 24), readAt<std::int32_t>(p, 28)};
            if (key.depth < 0 || key.depth > 30 || entry.size < 0) return std::unexpected(std::string("an entry of the COPC hierarchy is not plausible"));
            entries.insert_or_assign(key, entry);
        }
        return {};
    }
    NodeDesc describe(const NodeKey& key, const Entry& e) const {
        NodeDesc d;
        d.key = key;
        const double scale = std::ldexp(1.0, -key.depth);
        d.size = side * scale;
        d.origin = corner + Vec3d{static_cast<double>(key.x), static_cast<double>(key.y), static_cast<double>(key.z)} * d.size;
        const auto& b = description.bounds;
        d.box = {{std::max(d.origin.x, b.min.x), std::max(d.origin.y, b.min.y), std::max(d.origin.z, b.min.z)},
                 {std::min(d.origin.x + d.size, b.max.x), std::min(d.origin.y + d.size, b.max.y), std::min(d.origin.z + d.size, b.max.z)}};
        d.spacing = spacing * scale;
        d.points = static_cast<std::uint64_t>(std::max(0, e.count));
        d.content = e.count > 0;
        d.where = e.offset;
        d.length = static_cast<std::uint64_t>(e.size);
        d.expandable = true;
        return d;
    }

    std::shared_ptr<io::ByteSource> file;
    las::Header header;
    CloudInfo description;
    Vec3d corner;
    double side{1}, spacing{1};
    mutable std::mutex mutex;
    std::unordered_map<NodeKey, Entry, NodeKeyHash> entries;
};
}  // namespace

io::Result<std::shared_ptr<NodeSource>> openCopc(const std::string& uri) { return CopcSource::open(uri); }

}  // namespace scanforge
