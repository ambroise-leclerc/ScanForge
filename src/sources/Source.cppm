export module scanforge:source;

import std.compat;
import :geometry;
import :points;
import :bytes;

export namespace scanforge {

struct NodeKey {
    std::int32_t depth{0}, x{0}, y{0}, z{0};
    auto operator<=>(const NodeKey&) const = default;
    [[nodiscard]] NodeKey child(int octant) const { return {depth + 1, x * 2 + (octant & 1), y * 2 + ((octant >> 1) & 1), z * 2 + ((octant >> 2) & 1)}; }
};
struct NodeKeyHash {
    std::size_t operator()(const NodeKey& k) const noexcept {
        std::uint64_t h = static_cast<std::uint32_t>(k.depth);
        for (const auto v : {k.x, k.y, k.z})
            h = (h ^ static_cast<std::uint32_t>(v)) * 0x9E3779B97F4A7C15ULL, h ^= h >> 32;
        return static_cast<std::size_t>(h);
    }
};

/// One node of a multi-resolution cloud, whatever the format it comes from: an octree node, or a tile of a 3D Tiles tree.
struct NodeDesc {
    NodeKey key{};
    Vec3d origin{};          ///< Lowest corner of the node's cube.
    double size{0};          ///< Side of the cube.
    Box3d box{};             ///< What the node may hold: the cube cut by the bounds of the cloud.
    double spacing{0};       ///< Mean distance of its points: what the level of detail is chosen from.
    std::uint64_t points{0}; ///< 0 when only the content tells.
    bool regular{true};      ///< An octree node: its children are the octants of its cube.
    bool replaces{false};    ///< Its children take its place (REPLACE refinement) instead of adding to it.
    bool expandable{false};  ///< It may have children.
    bool content{true};      ///< It has points to load.
    std::uint32_t part{0};   ///< Which member of a composed cloud.
    std::uint64_t where{0}, length{0};  ///< The source's own.
};

struct CloudInfo {
    std::string name, format, software, crs;
    std::string wkt;
    int epsg{0};
    Box3d bounds;
    std::uint64_t points{0};
    Attributes attributes;
    Vec3d axisScale{1, 1, 1};  ///< Metres per unit on each axis: web Mercator stretches x and y with the latitude.
    std::uint32_t parts{1};
    std::string warning;       ///< What is missing from it, to be told to whoever looks at it.
};

/// A cloud that is read by pieces. `expand` and `load` are called from several threads at once, and may wait for the network.
class NodeSource {
   public:
    virtual ~NodeSource() = default;
    [[nodiscard]] virtual const CloudInfo& info() const = 0;
    [[nodiscard]] virtual std::vector<NodeDesc> roots() const = 0;
    [[nodiscard]] virtual io::Result<std::vector<NodeDesc>> expand(const NodeDesc& node) = 0;
    [[nodiscard]] virtual io::Result<PointBatch> load(const NodeDesc& node) = 0;
    /// Ends the requests in flight: the cloud is being closed.
    virtual void cancel() noexcept { cancellation.cancel(); }

   protected:
    io::Cancellation cancellation;
};

/// The EPSG code of a WKT description: the code of its outermost, horizontal system; 0 when it says none.
[[nodiscard]] int epsgOfWkt(std::string_view wkt);
/// Fills `crs` and `axisScale` from `epsg`, `wkt` and `bounds`.
void describeCrs(CloudInfo& info);

struct OpenOptions {
    /// Told what is going on, from 0 to 1, while a file is read and indexed.
    std::function<void(std::string_view stage, double fraction)> progress{};
    io::Cancellation cancellation{};
};

/// Opens whatever `uri` names: a file, a directory that holds an ept.json, tileset.json or metadata.json, a URL, or
/// `ign:xmin,ymin,xmax,ymax`, the tiles of the LiDAR HD programme of IGN that cover this Lambert 93 rectangle (in metres).
[[nodiscard]] io::Result<std::shared_ptr<NodeSource>> openSource(const std::string& uri, const OpenOptions& options = {});

[[nodiscard]] io::Result<std::shared_ptr<NodeSource>> openCopc(const std::string& uri);
[[nodiscard]] io::Result<std::shared_ptr<NodeSource>> openEpt(const std::string& uri);
[[nodiscard]] io::Result<std::shared_ptr<NodeSource>> openTileset(const std::string& uri);
[[nodiscard]] io::Result<std::shared_ptr<NodeSource>> openPotree(const std::string& uri);
/// Several clouds of one coordinate system shown as one.
[[nodiscard]] std::shared_ptr<NodeSource> compose(std::vector<std::shared_ptr<NodeSource>> parts, std::string name);
[[nodiscard]] io::Result<std::shared_ptr<NodeSource>> openLidarHd(double xmin, double ymin, double xmax, double ymax, const OpenOptions& options = {});

/// Reads every point of a file that has no hierarchy: LAS, LAZ, PCD, PLY, E57, XYZ, PTS, CSV, TXT.
[[nodiscard]] io::Result<PointBatch> loadFlat(const std::string& path, const OpenOptions& options = {});
/// Reads every point of a source, down to `maxDepth`.
[[nodiscard]] io::Result<PointBatch> loadAll(NodeSource& source, int maxDepth = std::numeric_limits<int>::max(), const OpenOptions& options = {});
/// Extensions `openSource` reads, for a file browser.
[[nodiscard]] bool isSupportedFile(const std::filesystem::path& path);

}  // namespace scanforge
