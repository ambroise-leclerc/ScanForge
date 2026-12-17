export module scanforge.viewer:scene;

import std;
import scanforge;

export namespace scanforge::viewer {

/// A point as the shader reads it: 16 bytes, its position on 16 bits in the cube of its node.
struct GpuPoint {
    std::uint16_t x, y, z, intensity;
    std::uint32_t rgbClass;
    std::uint32_t extra;  ///< Return number, number of returns, the low byte of the flight line.
};
static_assert(sizeof(GpuPoint) == 16);

/// Colours taken from the open orthophotos of the country, for the surveys that carry none.
class OrthoDrape {
   public:
    virtual ~OrthoDrape() = default;
    /// Starts to fetch what `colour` will need for this node, and returns at once.
    virtual void prefetch(const NodeDesc& node) = 0;
    /// Fills the colours of the points of `node`; false when no image could be had.
    virtual bool colour(PointBatch& points, const NodeDesc& node) = 0;
    [[nodiscard]] virtual std::string credit() const = 0;
    /// None for a coordinate system that no known service covers.
    [[nodiscard]] static std::shared_ptr<OrthoDrape> forCloud(const CloudInfo& info, const std::string& uri, io::Cancellation cancellation);
};

/// A range of the memory of the graphics card, in points.
struct Slice {
    std::uint32_t block{0}, first{0}, count{0};
};
/// What the scene asks of the engine: memory, and copies into it.
class PointMemory {
   public:
    virtual ~PointMemory() = default;
    [[nodiscard]] virtual std::optional<Slice> allocate(std::uint32_t points) = 0;
    virtual void release(const Slice& slice) = 0;
    /// Copies points before the next frame; false when this frame cannot take more.
    [[nodiscard]] virtual bool upload(const Slice& slice, std::span<const GpuPoint> points) = 0;
    [[nodiscard]] virtual std::uint64_t addressOf(const Slice& slice) const = 0;
};

/// What the traversal needs of the camera; positions are local to the scene.
struct View {
    Vec3d eye, forward, right, up;
    double focal{1000};  ///< Pixels per unit at a distance of one.
    double width{1600}, height{1000};
};

struct DrawNode {
    Vec3d origin;
    Vec3d extent;
    double spacing{1};
    float fade{1};
    std::uint64_t address{0};
    std::uint32_t count{0}, finer{0}, depth{0};
    bool regular{true};
};

struct SceneStats {
    std::uint64_t drawnPoints{0}, residentPoints{0};
    std::uint32_t drawnNodes{0}, residentNodes{0}, waiting{0}, loading{0}, known{0}, failed{0};
    double detail{0};  ///< Finest spacing drawn, in metres.
};

/// A cloud being streamed: the part of its tree that is known, the threads that read it, and what must be drawn of it.
class Scene {
   public:
    Scene(std::shared_ptr<NodeSource> source, std::shared_ptr<OrthoDrape> drape, unsigned threads);
    ~Scene();
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    /// Chooses what to draw: the coarse nodes first, then the ones whose points are the farthest apart on the screen, until they
    /// are closer than `pixels` or `budget` points are reached. Asks the threads for what is missing.
    void update(const View& view, double pixels, std::uint64_t budget, double dt, PointMemory& memory, std::vector<DrawNode>& out);
    /// Gives back all the memory of the card. The scene can only be destroyed after.
    void releaseMemory(PointMemory& memory);

    [[nodiscard]] const CloudInfo& info() const { return source->info(); }
    [[nodiscard]] Box3d localBounds() const;
    [[nodiscard]] Vec3d toLocal(const Vec3d& p) const { return (p - center) * scale; }
    [[nodiscard]] Vec3d toCloud(const Vec3d& p) const { return {p.x / scale.x + center.x, p.y / scale.y + center.y, p.z / scale.z + center.z}; }
    [[nodiscard]] SceneStats stats() const { return statistics; }
    [[nodiscard]] bool settling() const { return fading || statistics.loading + statistics.waiting > 0; }
    [[nodiscard]] std::string lastError() const;

    /// Robust ranges of the first nodes, for the colours: local heights and raw intensities. Grows as they arrive.
    struct Ranges {
        double low{0}, high{1};
        double intensityLow{0}, intensityHigh{65535};
        std::array<std::uint32_t, 256> classes{};
        bool ready{false};
    };
    [[nodiscard]] Ranges ranges() const;
    [[nodiscard]] bool coloured() const { return hasColour.load(); }
    [[nodiscard]] bool draped() const { return drapeUsed.load(); }

   private:
    struct Packed {
        std::vector<GpuPoint> points;
        Vec3d origin, extent;  ///< Local.
        double spacing{0};
        bool regular{true};
        /// How much closer than `spacing` the points really are in each octant, in half octaves: what the laser gave there.
        std::array<std::uint8_t, 8> density{};
    };
    enum class State : std::uint8_t { idle, loading, ready, resident, failed };
    struct Item {
        NodeDesc desc;
        std::vector<std::uint32_t> children;
        State content{State::idle};
        State hierarchy{State::idle};  ///< resident: the children are known.
        Packed packed;
        Slice slice;
        Vec3d boxCenter, boxHalf;
        float fade{0};
        std::uint32_t count{0}, retries{0};
        std::uint64_t used{0};
        std::uint32_t finer{0};  ///< `density`, and that of the children drawn over it: 4 bits for each octant.
        std::int32_t drawn{-1};
    };
    struct Request {
        double priority;
        std::uint32_t item;
        bool expand;
    };
    struct Loaded {
        std::uint32_t item;
        bool expand;
        io::Result<Packed> packed;
        std::vector<NodeDesc> children;
    };

    void work(const std::stop_token& stop);
    [[nodiscard]] io::Result<Packed> read(const NodeDesc& node);
    void learn(const PointBatch& points, int depth);
    std::uint32_t add(const NodeDesc& desc);
    void integrate();
    bool makeRoom(PointMemory& memory);

    std::shared_ptr<NodeSource> source;
    std::shared_ptr<OrthoDrape> drape;
    Vec3d center, scale;
    std::deque<Item> items;  ///< Of the render thread.
    std::vector<std::uint32_t> roots, resident;
    std::uint64_t frame{0};
    SceneStats statistics;
    bool fading{false};
    std::uint32_t inFlight{0};

    mutable std::mutex mutex;  ///< What follows is shared with the threads.
    std::condition_variable_any wake;
    std::vector<std::pair<Request, NodeDesc>> requests;  ///< Most urgent last.
    std::vector<Loaded> finished;
    std::vector<float> heights, intensities;
    Ranges range;
    std::uint64_t learnt{0};
    std::string error;
    std::atomic<bool> hasColour{false}, drapeUsed{false};
    std::vector<std::jthread> threads;
};

/// The scene behind the gallery: a spiral galaxy made on the spot, so that the viewer opens on something without a network.
[[nodiscard]] std::shared_ptr<NodeSource> makeGalaxy(std::size_t points);

}  // namespace scanforge::viewer
