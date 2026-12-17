export module scanforge:points;

import std.compat;
import :geometry;

export namespace scanforge {

/// Which attributes a cloud really carries: an interface offers only the colourings that mean something.
struct Attributes {
    bool rgb{false}, intensity{false}, classification{false}, returns{false}, sourceId{false}, gpsTime{false};
};

/// Points as a structure of arrays. `positions` sizes the batch; every other array is either empty or of the same size.
struct PointBatch {
    std::vector<Vec3d> positions;
    std::vector<std::uint32_t> rgb;  ///< 0x00BBGGRR
    std::vector<std::uint16_t> intensity;
    std::vector<std::uint8_t> classification;
    std::vector<std::uint8_t> returns;  ///< Return number in the low 4 bits, number of returns in the high 4.
    std::vector<std::uint16_t> sourceId;
    std::vector<double> gpsTime;

    [[nodiscard]] std::size_t size() const noexcept { return positions.size(); }
    [[nodiscard]] bool empty() const noexcept { return positions.empty(); }
    [[nodiscard]] Attributes attributes() const noexcept {
        return {!rgb.empty(), !intensity.empty(), !classification.empty(), !returns.empty(), !sourceId.empty(), !gpsTime.empty()};
    }
    void resize(std::size_t n, const Attributes& a) {
        positions.resize(n);
        if (a.rgb) rgb.resize(n);
        if (a.intensity) intensity.resize(n);
        if (a.classification) classification.resize(n);
        if (a.returns) returns.resize(n);
        if (a.sourceId) sourceId.resize(n);
        if (a.gpsTime) gpsTime.resize(n);
    }
    /// The points of `order`, in that order.
    [[nodiscard]] PointBatch gather(std::span<const std::uint32_t> order) const {
        PointBatch out;
        const auto pick = [&](const auto& from, auto& to) {
            if (from.empty()) return;
            to.resize(order.size());
            for (std::size_t i = 0; i < order.size(); ++i)
                to[i] = from[order[i]];
        };
        pick(positions, out.positions);
        pick(rgb, out.rgb);
        pick(intensity, out.intensity);
        pick(classification, out.classification);
        pick(returns, out.returns);
        pick(sourceId, out.sourceId);
        pick(gpsTime, out.gpsTime);
        return out;
    }
    [[nodiscard]] Box3d bounds() const {
        Box3d b;
        for (const auto& p : positions)
            b.extend(p);
        return b;
    }
};

constexpr std::uint32_t packRgb(std::uint32_t r, std::uint32_t g, std::uint32_t b) noexcept {
    return (r & 255U) | ((g & 255U) << 8) | ((b & 255U) << 16);
}

/// LAS stores colours on 16 bits, but many writers leave 8-bit values there: the batch says which, and is normalised.
inline void normalizeRgb16(std::span<const std::array<std::uint16_t, 3>> in, std::vector<std::uint32_t>& out, std::optional<bool> wide = {}) {
    if (!wide)
        wide = std::ranges::any_of(in, [](const auto& c) { return c[0] > 255 || c[1] > 255 || c[2] > 255; });
    const int shift = *wide ? 8 : 0;
    out.resize(in.size());
    for (std::size_t i = 0; i < in.size(); ++i)
        out[i] = packRgb(std::uint32_t{in[i][0]} >> shift, std::uint32_t{in[i][1]} >> shift, std::uint32_t{in[i][2]} >> shift);
}

/// Runs `body(begin, end)` over [0, count) on the machine's threads.
template <typename Body>
void parallelChunks(std::size_t count, std::size_t grain, Body&& body) {
    const std::size_t threads = std::min<std::size_t>(std::max(1U, std::thread::hardware_concurrency()), (count + grain - 1) / std::max<std::size_t>(grain, 1));
    if (threads <= 1) {
        if (count) body(std::size_t{0}, count);
        return;
    }
    std::atomic<std::size_t> next{0};
    std::vector<std::jthread> workers;
    workers.reserve(threads);
    for (std::size_t t = 0; t < threads; ++t)
        workers.emplace_back([&] {
            for (std::size_t begin; (begin = next.fetch_add(grain)) < count;)
                body(begin, std::min(begin + grain, count));
        });
}

}  // namespace scanforge
