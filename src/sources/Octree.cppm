export module scanforge:octree;

import std.compat;
import :geometry;
import :points;
import :source;
import :bytes;

export namespace scanforge {

/// An octree built in memory over a flat cloud, additive as EPT and COPC are: a node keeps one point in each cell of a
/// 128 x 128 x 128 grid of its cube, the others go down.
class MemorySource final : public NodeSource {
   public:
    struct Node {
        NodeKey key;
        std::size_t first{0}, count{0};  ///< In `order`.
        std::array<std::int32_t, 8> children{-1, -1, -1, -1, -1, -1, -1, -1};
    };

    MemorySource(PointBatch points, CloudInfo info, const OpenOptions& options = {});

    [[nodiscard]] const CloudInfo& info() const override { return description; }
    [[nodiscard]] std::vector<NodeDesc> roots() const override;
    [[nodiscard]] io::Result<std::vector<NodeDesc>> expand(const NodeDesc& node) override;
    [[nodiscard]] io::Result<PointBatch> load(const NodeDesc& node) override;

    [[nodiscard]] const std::vector<Node>& nodes() const { return tree; }
    [[nodiscard]] PointBatch pointsOf(const Node& node) const { return cloud.gather(std::span(order).subspan(node.first, node.count)); }
    [[nodiscard]] const PointBatch& points() const { return cloud; }
    [[nodiscard]] Vec3d origin() const { return corner; }
    [[nodiscard]] double cubeSize() const { return side; }
    static constexpr int gridBits = 7;
    [[nodiscard]] double spacing() const { return side / (1 << gridBits); }

   private:
    [[nodiscard]] NodeDesc describe(std::size_t index) const;

    PointBatch cloud;
    CloudInfo description;
    std::vector<std::uint32_t> order;
    std::vector<Node> tree;
    Vec3d corner;
    double side{1};
};

/// Hierarchical formats a cloud can be written to; each of them is read back by `openSource`.
[[nodiscard]] io::Result<void> writeCopc(const std::filesystem::path& path, const MemorySource& source);
/// A directory: ept.json, ept-data/ and ept-hierarchy/, with laszip tiles.
[[nodiscard]] io::Result<void> writeEpt(const std::filesystem::path& directory, const MemorySource& source);
/// A directory: tileset.json and one .pnts (version 1.0) or .glb (version 1.1) for each node.
[[nodiscard]] io::Result<void> writeTileset(const std::filesystem::path& directory, const MemorySource& source, bool gltf);
[[nodiscard]] io::Result<void> writePly(const std::filesystem::path& path, const PointBatch& points);

}  // namespace scanforge
