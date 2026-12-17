export module scanforge:las;

import std.compat;
import :geometry;
import :points;
import :bytes;

export namespace scanforge::las {

/// The public header block of LAS 1.0 to 1.4, with what the decoders need.
struct Header {
    std::uint8_t major{1}, minor{4};
    std::uint8_t format{0};      ///< Point data record format, without the compression bits.
    bool compressed{false};
    std::uint16_t recordLength{0};
    std::uint16_t headerSize{0};
    std::uint32_t pointOffset{0};
    std::uint32_t vlrCount{0};
    std::uint64_t evlrOffset{0};
    std::uint32_t evlrCount{0};
    std::uint64_t points{0};
    Vec3d scale{0.001, 0.001, 0.001}, offset{};
    Box3d bounds;
    std::string software;

    [[nodiscard]] bool hasRgb() const { return format == 2 || format == 3 || format == 5 || format == 7 || format == 8 || format == 10; }
    [[nodiscard]] bool hasGps() const { return format == 1 || format >= 3; }
    [[nodiscard]] Attributes attributes() const { return {hasRgb(), true, true, true, true, hasGps()}; }
    /// The size of the record without its extra bytes.
    [[nodiscard]] std::uint16_t baseLength() const;
};

struct Vlr {
    std::string user;
    std::uint16_t record{0};
    io::Bytes data;
};

[[nodiscard]] io::Result<Header> parseHeader(std::span<const std::uint8_t> bytes);
/// The variable length records that follow the header; `bytes` starts at the beginning of the file.
[[nodiscard]] std::vector<Vlr> parseVlrs(std::span<const std::uint8_t> bytes, const Header& header);

/// Decodes `count` uncompressed records.
[[nodiscard]] io::Result<PointBatch> decodeRecords(std::span<const std::uint8_t> records, std::size_t count, const Header& header);
/// Decodes one LAZ chunk (a COPC node, or a chunk of a LAZ file).
[[nodiscard]] io::Result<PointBatch> decodeChunk(std::span<const std::uint8_t> chunk, std::size_t count, const Header& header);
/// A whole LAS or LAZ file held in memory, such as an EPT tile; its chunks are decoded on the machine's threads.
[[nodiscard]] io::Result<PointBatch> decodeFile(std::span<const std::uint8_t> file, bool parallel = false, const std::function<void(double)>& progress = {});

/// The point record format that keeps the attributes of `a`: 6 or 7, the formats COPC requires.
[[nodiscard]] constexpr std::uint8_t formatFor(const Attributes& a) { return a.rgb ? 7 : 6; }
/// Records of `format` 6 or 7, as `decodeRecords` reads them.
[[nodiscard]] io::Bytes encodeRecords(const PointBatch& points, const Header& header);
/// One LAZ chunk of those records.
[[nodiscard]] io::Result<io::Bytes> encodeChunk(std::span<const std::uint8_t> records, std::size_t count, const Header& header);
/// The header and what a writer puts after it: the laszip VLR of variable-size chunks when `compressed`.
[[nodiscard]] io::Bytes encodeHeader(const Header& header, std::span<const Vlr> vlrs, const std::array<std::uint64_t, 15>& returns);
[[nodiscard]] Vlr laszipVlr(std::uint8_t format, std::uint32_t chunkSize);
[[nodiscard]] io::Bytes encodeChunkTable(std::span<const std::pair<std::uint64_t, std::uint64_t>> countsAndSizes, bool variable);
/// Histogram of the return numbers, for the header.
[[nodiscard]] std::array<std::uint64_t, 15> countReturns(const PointBatch& points);

/// A LAS 1.4 file, or a LAZ one when `compressed`.
[[nodiscard]] io::Result<void> write(const std::filesystem::path& path, const PointBatch& points, bool compressed, const std::string& wkt = {});

}  // namespace scanforge::las
