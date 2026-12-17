module;
#include <lazperf/lazperf.hpp>
#include <lazperf/vlr.hpp>
module scanforge;

import std.compat;
import :las;

namespace scanforge::las {

using io::append;
using io::Bytes;
using io::readAt;
using io::Result;

namespace {
constexpr std::array<std::uint16_t, 11> baseLengths{20, 28, 26, 34, 57, 63, 30, 36, 38, 59, 67};

std::string fixedText(const std::uint8_t* from, std::size_t most) {
    std::string_view v(reinterpret_cast<const char*>(from), most);
    return std::string(v.substr(0, v.find('\0')));
}

/// Reads compressed bytes for lazperf without ever leaving `data`.
struct Feed {
    std::span<const std::uint8_t> data;
    std::size_t at{0};
    void operator()(unsigned char* to, std::size_t count) {
        if (at + count > data.size()) throw std::runtime_error("the compressed chunk is truncated");
        std::memcpy(to, data.data() + at, count);
        at += count;
    }
};

/// Decompresses `count` records of a chunk into `out`.
void inflate(std::span<const std::uint8_t> chunk, std::size_t count, const Header& h, std::uint8_t* out) {
    auto feed = std::make_shared<Feed>(Feed{chunk});
    const auto decoder = lazperf::build_las_decompressor([feed](unsigned char* to, std::size_t n) { (*feed)(to, n); }, h.format,
                                                         static_cast<std::size_t>(h.recordLength - h.baseLength()));
    if (!decoder) throw std::runtime_error(std::format("LAZ point format {} is not supported", h.format));
    for (std::size_t i = 0; i < count; ++i)
        decoder->decompress(reinterpret_cast<char*>(out + i * h.recordLength));
}

/// Fills [first, first + count) of a batch already sized; returns whether a colour uses more than 8 bits.
bool decodeInto(const std::uint8_t* r, std::size_t count, const Header& h, PointBatch& out, std::vector<std::array<std::uint16_t, 3>>& rgb, std::size_t first) {
    const bool modern = h.format >= 6;
    const std::size_t gpsAt = modern ? 22 : 20;
    const std::size_t rgbAt = modern ? 30 : (h.format == 2 ? 20 : 28);
    const bool hasGps = h.hasGps(), hasRgb = h.hasRgb();
    bool wide = false;
    for (std::size_t i = first; i < first + count; ++i, r += h.recordLength) {
        out.positions[i] = {readAt<std::int32_t>(r, 0) * h.scale.x + h.offset.x, readAt<std::int32_t>(r, 4) * h.scale.y + h.offset.y,
                            readAt<std::int32_t>(r, 8) * h.scale.z + h.offset.z};
        out.intensity[i] = readAt<std::uint16_t>(r, 12);
        if (modern) {
            out.returns[i] = r[14];
            out.classification[i] = r[16];
            out.sourceId[i] = readAt<std::uint16_t>(r, 20);
        } else {
            out.returns[i] = static_cast<std::uint8_t>((r[14] & 7) | (((r[14] >> 3) & 7) << 4));
            out.classification[i] = r[15] & 31;
            out.sourceId[i] = readAt<std::uint16_t>(r, 18);
        }
        if (hasGps) out.gpsTime[i] = readAt<double>(r, gpsAt);
        if (hasRgb) {
            rgb[i] = {readAt<std::uint16_t>(r, rgbAt), readAt<std::uint16_t>(r, rgbAt + 2), readAt<std::uint16_t>(r, rgbAt + 4)};
            wide = wide || rgb[i][0] > 255 || rgb[i][1] > 255 || rgb[i][2] > 255;
        }
    }
    return wide;
}

Result<void> plausible(const Header& h) {
    if (h.format >= baseLengths.size()) return std::unexpected(std::format("unknown LAS point format {}", h.format));
    if (h.recordLength < h.baseLength()) return std::unexpected(std::format("a record of {} bytes is too short for the LAS point format {}", h.recordLength, h.format));
    return {};
}
}  // namespace

std::uint16_t Header::baseLength() const { return format < baseLengths.size() ? baseLengths[format] : std::uint16_t{0}; }

Result<Header> parseHeader(std::span<const std::uint8_t> b) {
    if (b.size() < 227 || std::memcmp(b.data(), "LASF", 4) != 0) return std::unexpected(std::string("not a LAS file"));
    Header h;
    const auto* p = b.data();
    h.major = p[24];
    h.minor = p[25];
    h.software = fixedText(p + 58, 32);
    h.headerSize = readAt<std::uint16_t>(p, 94);
    h.pointOffset = readAt<std::uint32_t>(p, 96);
    h.vlrCount = readAt<std::uint32_t>(p, 100);
    h.compressed = (p[104] & 0xC0) != 0;
    h.format = p[104] & 0x3F;
    h.recordLength = readAt<std::uint16_t>(p, 105);
    h.points = readAt<std::uint32_t>(p, 107);
    h.scale = {readAt<double>(p, 131), readAt<double>(p, 139), readAt<double>(p, 147)};
    h.offset = {readAt<double>(p, 155), readAt<double>(p, 163), readAt<double>(p, 171)};
    h.bounds.max = {readAt<double>(p, 179), readAt<double>(p, 195), readAt<double>(p, 211)};
    h.bounds.min = {readAt<double>(p, 187), readAt<double>(p, 203), readAt<double>(p, 219)};
    if (h.minor >= 4 && h.headerSize >= 375 && b.size() >= 375) {
        h.evlrOffset = readAt<std::uint64_t>(p, 235);
        h.evlrCount = readAt<std::uint32_t>(p, 243);
        if (const auto n = readAt<std::uint64_t>(p, 247); n > 0) h.points = n;
    }
    if (const auto ok = plausible(h); !ok) return std::unexpected(ok.error());
    return h;
}

std::vector<Vlr> parseVlrs(std::span<const std::uint8_t> b, const Header& h) {
    std::vector<Vlr> out;
    std::size_t at = h.headerSize;
    for (std::uint32_t i = 0; i < h.vlrCount && at + 54 <= b.size(); ++i) {
        Vlr v{fixedText(b.data() + at + 2, 16), readAt<std::uint16_t>(b.data(), at + 18), {}};
        const std::size_t length = readAt<std::uint16_t>(b.data(), at + 20);
        at += 54;
        if (at + length > b.size()) break;
        v.data.assign(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + length));
        at += length;
        out.push_back(std::move(v));
    }
    return out;
}

Result<PointBatch> decodeRecords(std::span<const std::uint8_t> records, std::size_t count, const Header& h) {
    if (const auto ok = plausible(h); !ok) return std::unexpected(ok.error());
    if (count > records.size() / h.recordLength) return std::unexpected(std::string("the point records are truncated"));
    PointBatch out;
    out.resize(count, h.attributes());
    std::vector<std::array<std::uint16_t, 3>> rgb(h.hasRgb() ? count : 0);
    const bool wide = decodeInto(records.data(), count, h, out, rgb, 0);
    if (h.hasRgb()) normalizeRgb16(rgb, out.rgb, wide);
    return out;
}

Result<PointBatch> decodeChunk(std::span<const std::uint8_t> chunk, std::size_t count, const Header& h) {
    if (const auto ok = plausible(h); !ok) return std::unexpected(ok.error());
    if (count > 50'000'000) return std::unexpected(std::format("a chunk of {} points is not plausible", count));
    try {
        Bytes raw(count * h.recordLength);
        inflate(chunk, count, h, raw.data());
        return decodeRecords(raw, count, h);
    } catch (const std::exception& error) {
        return std::unexpected(std::string(error.what()));
    }
}

Result<PointBatch> decodeFile(std::span<const std::uint8_t> file, bool parallel, const std::function<void(double)>& progress) {
    const auto header = parseHeader(file);
    if (!header) return std::unexpected(header.error());
    const auto& h = *header;
    if (h.pointOffset > file.size()) return std::unexpected(std::string("the LAS file is truncated"));
    if (!h.compressed && h.points > (file.size() - h.pointOffset) / h.recordLength) return std::unexpected(std::string("the LAS file is truncated"));

    struct Block { std::span<const std::uint8_t> bytes; std::size_t first, count; };
    std::vector<Block> blocks;
    if (h.compressed) {
        std::uint32_t chunkSize = 0;
        for (const auto& v : parseVlrs(file, h))
            if (v.user == "laszip encoded" && v.record == 22204 && v.data.size() >= 34) chunkSize = readAt<std::uint32_t>(v.data.data(), 12);
        if (chunkSize == 0) return std::unexpected(std::string("the LAZ file has no laszip record"));
        if (h.pointOffset + 8 > file.size()) return std::unexpected(std::string("the LAZ file is truncated"));
        const bool variable = chunkSize == 0xFFFFFFFF;
        auto table = readAt<std::uint64_t>(file.data(), h.pointOffset);
        if (table == 0xFFFFFFFFFFFFFFFFULL) table = readAt<std::uint64_t>(file.data(), file.size() - 8);  // written by a stream
        if (table > file.size() - 8 || table < h.pointOffset) return std::unexpected(std::string("the LAZ chunk table is out of the file"));
        const auto chunks = readAt<std::uint32_t>(file.data(), table + 4);
        if (chunks > file.size() / 8) return std::unexpected(std::string("the LAZ chunk table is not plausible"));
        std::vector<lazperf::chunk> entries;
        try {
            if (chunks) entries = lazperf::decompress_chunk_table(Feed{file.subspan(table + 8)}, chunks, variable);
        } catch (const std::exception& error) {
            return std::unexpected(std::string("the LAZ chunk table: ") + error.what());
        }
        std::uint64_t at = h.pointOffset + 8, done = 0;
        for (const auto& e : entries) {
            const auto count = variable ? e.count : std::min<std::uint64_t>(chunkSize, h.points - done);
            if (at + e.offset > file.size() || done + count > h.points) return std::unexpected(std::string("a LAZ chunk is out of the file"));
            blocks.push_back({file.subspan(at, e.offset), done, count});
            at += e.offset;
            done += count;
        }
        if (done != h.points) return std::unexpected(std::format("the LAZ chunks hold {} points, the header says {}", done, h.points));
    } else
        for (std::uint64_t done = 0; done < h.points; done += 250'000) {
            const auto count = std::min<std::uint64_t>(250'000, h.points - done);
            blocks.push_back({file.subspan(h.pointOffset + done * h.recordLength, count * h.recordLength), done, count});
        }

    PointBatch out;
    out.resize(h.points, h.attributes());
    std::vector<std::array<std::uint16_t, 3>> rgb(h.hasRgb() ? h.points : 0);
    std::atomic<bool> wide{false};
    std::atomic<std::size_t> finished{0};
    std::mutex failure;
    std::string why;
    const auto run = [&](std::size_t begin, std::size_t end) {
        Bytes raw;
        for (auto i = begin; i < end; ++i) {
            const auto& block = blocks[i];
            try {
                const auto* records = block.bytes.data();
                if (h.compressed) {
                    raw.resize(block.count * h.recordLength);
                    inflate(block.bytes, block.count, h, raw.data());
                    records = raw.data();
                }
                if (decodeInto(records, block.count, h, out, rgb, block.first)) wide = true;
            } catch (const std::exception& error) {
                const std::scoped_lock lock{failure};
                why = error.what();
            }
            const auto n = ++finished;
            if (progress) progress(static_cast<double>(n) / static_cast<double>(blocks.size()));
        }
    };
    if (parallel) parallelChunks(blocks.size(), 1, run);
    else if (!blocks.empty()) run(0, blocks.size());
    if (!why.empty()) return std::unexpected(why);
    if (h.hasRgb()) normalizeRgb16(rgb, out.rgb, wide.load());
    return out;
}

Bytes encodeRecords(const PointBatch& p, const Header& h) {
    Bytes out(p.size() * h.recordLength);
    auto* r = out.data();
    const auto put = [&](std::size_t at, const auto& value) { std::memcpy(r + at, &value, sizeof(value)); };
    for (std::size_t i = 0; i < p.size(); ++i, r += h.recordLength) {
        const auto& q = p.positions[i];
        put(0, static_cast<std::int32_t>(std::lround((q.x - h.offset.x) / h.scale.x)));
        put(4, static_cast<std::int32_t>(std::lround((q.y - h.offset.y) / h.scale.y)));
        put(8, static_cast<std::int32_t>(std::lround((q.z - h.offset.z) / h.scale.z)));
        put(12, p.intensity.empty() ? std::uint16_t{0} : p.intensity[i]);
        r[14] = p.returns.empty() ? std::uint8_t{0x11} : p.returns[i];
        r[16] = p.classification.empty() ? std::uint8_t{1} : p.classification[i];
        put(20, p.sourceId.empty() ? std::uint16_t{0} : p.sourceId[i]);
        put(22, p.gpsTime.empty() ? 0.0 : p.gpsTime[i]);
        if (h.format == 7) {
            const auto c = p.rgb.empty() ? 0U : p.rgb[i];
            put(30, static_cast<std::uint16_t>((c & 255) * 257));
            put(32, static_cast<std::uint16_t>(((c >> 8) & 255) * 257));
            put(34, static_cast<std::uint16_t>(((c >> 16) & 255) * 257));
        }
    }
    return out;
}

Result<Bytes> encodeChunk(std::span<const std::uint8_t> records, std::size_t count, const Header& h) {
    try {
        auto out = std::make_shared<Bytes>();
        const auto encoder = lazperf::build_las_compressor([out](const unsigned char* from, std::size_t n) { out->insert(out->end(), from, from + n); }, h.format,
                                                           static_cast<std::size_t>(h.recordLength - h.baseLength()));
        if (!encoder) return std::unexpected(std::format("LAZ point format {} cannot be written", h.format));
        for (std::size_t i = 0; i < count; ++i)
            encoder->compress(reinterpret_cast<const char*>(records.data() + i * h.recordLength));
        encoder->done();
        return std::move(*out);
    } catch (const std::exception& error) {
        return std::unexpected(std::string(error.what()));
    }
}

Vlr laszipVlr(std::uint8_t format, std::uint32_t chunkSize) {
    const lazperf::laz_vlr vlr(format, 0, chunkSize);
    const auto data = vlr.data();
    return {"laszip encoded", 22204, Bytes(data.begin(), data.end())};
}

Bytes encodeChunkTable(std::span<const std::pair<std::uint64_t, std::uint64_t>> chunks, bool variable) {
    Bytes out;
    append(out, std::uint32_t{0});
    append(out, static_cast<std::uint32_t>(chunks.size()));
    std::vector<lazperf::chunk> entries;
    for (const auto& [count, size] : chunks)
        entries.push_back({count, size});
    lazperf::compress_chunk_table([&](const unsigned char* from, std::size_t n) { out.insert(out.end(), from, from + n); }, entries, variable);
    return out;
}

std::array<std::uint64_t, 15> countReturns(const PointBatch& p) {
    std::array<std::uint64_t, 15> out{};
    for (const auto r : p.returns)
        if (const int n = r & 15; n > 0) ++out[static_cast<std::size_t>(n - 1)];
    if (p.returns.empty()) out[0] = p.size();
    return out;
}

Bytes encodeHeader(const Header& h, std::span<const Vlr> vlrs, const std::array<std::uint64_t, 15>& returns) {
    Bytes out(375);
    auto* p = out.data();
    const auto put = [&](std::size_t at, const auto& value) { std::memcpy(p + at, &value, sizeof(value)); };
    std::size_t vlrBytes = 0;
    for (const auto& v : vlrs)
        vlrBytes += 54 + v.data.size();
    std::memcpy(p, "LASF", 4);
    put(6, std::uint16_t{16 + 1});  // WKT coordinate system, adjusted GPS time
    p[24] = 1;
    p[25] = 4;
    std::memcpy(p + 26, "ScanForge", 9);
    std::memcpy(p + 58, "ScanForge 2.0", 13);
    const std::chrono::year_month_day today{std::chrono::floor<std::chrono::days>(std::chrono::system_clock::now())};
    const auto firstDay = std::chrono::sys_days{today.year() / 1 / 1};
    put(90, static_cast<std::uint16_t>((std::chrono::sys_days{today} - firstDay).count() + 1));
    put(92, static_cast<std::uint16_t>(static_cast<int>(today.year())));
    put(94, std::uint16_t{375});
    put(96, static_cast<std::uint32_t>(375 + vlrBytes));
    put(100, static_cast<std::uint32_t>(vlrs.size()));
    p[104] = static_cast<std::uint8_t>(h.format | (h.compressed ? 0x80 : 0));
    put(105, h.recordLength);
    put(131, h.scale);
    put(155, h.offset);
    put(179, h.bounds.max.x);
    put(187, h.bounds.min.x);
    put(195, h.bounds.max.y);
    put(203, h.bounds.min.y);
    put(211, h.bounds.max.z);
    put(219, h.bounds.min.z);
    put(235, h.evlrOffset);
    put(243, h.evlrCount);
    put(247, h.points);
    put(255, returns);
    for (const auto& v : vlrs) {
        const auto at = out.size();
        out.resize(at + 54);
        std::memcpy(out.data() + at + 2, v.user.data(), std::min<std::size_t>(16, v.user.size()));
        std::memcpy(out.data() + at + 18, &v.record, 2);
        const auto length = static_cast<std::uint16_t>(v.data.size());
        std::memcpy(out.data() + at + 20, &length, 2);
        out.insert(out.end(), v.data.begin(), v.data.end());
    }
    return out;
}

Result<void> write(const std::filesystem::path& path, const PointBatch& points, bool compressed, const std::string& wkt) {
    Header h;
    h.format = formatFor(points.attributes());
    h.recordLength = h.baseLength();
    h.compressed = compressed;
    h.points = points.size();
    h.bounds = points.empty() ? Box3d{{}, {}} : points.bounds();
    const auto c = h.bounds.center();
    h.offset = {std::floor(c.x), std::floor(c.y), std::floor(c.z)};
    // A millimetre, or finer for a small object: coordinates are 32-bit integers.
    const double step = std::clamp(std::pow(10.0, std::floor(std::log10(std::max(h.bounds.maxExtent(), 1e-6) / 1e8))), 1e-9, 1e3);
    h.scale = Vec3d{1, 1, 1} * std::max(step, h.bounds.maxExtent() > 10 ? 0.001 : step);
    std::vector<Vlr> vlrs;
    constexpr std::uint32_t chunkSize = 50'000;
    if (compressed) vlrs.push_back(laszipVlr(h.format, chunkSize));
    if (!wkt.empty() && wkt.size() < 65'000) vlrs.push_back({"LASF_Projection", 2112, Bytes(wkt.begin(), wkt.end())});
    std::ofstream file(path, std::ios::binary);
    if (!file) return std::unexpected(std::format("{}: cannot be written", path.string()));
    const auto put = [&](const Bytes& b) { file.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); };
    const auto head = encodeHeader(h, vlrs, countReturns(points));
    put(head);
    const auto records = encodeRecords(points, h);
    if (!compressed) put(records);
    else {
        const std::size_t chunks = (points.size() + chunkSize - 1) / chunkSize;
        std::vector<Result<Bytes>> encoded(chunks);
        parallelChunks(chunks, 1, [&](std::size_t begin, std::size_t end) {
            for (auto i = begin; i < end; ++i) {
                const auto first = i * chunkSize, count = std::min<std::size_t>(chunkSize, points.size() - first);
                encoded[i] = encodeChunk(std::span(records).subspan(first * h.recordLength, count * h.recordLength), count, h);
            }
        });
        std::uint64_t table = head.size() + 8;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> sizes;
        for (const auto& e : encoded) {
            if (!e) return std::unexpected(e.error());
            sizes.emplace_back(0, e->size());
            table += e->size();
        }
        Bytes where;
        append(where, table);
        put(where);
        for (const auto& e : encoded)
            put(*e);
        put(encodeChunkTable(sizes, false));
    }
    file.close();
    if (!file) return std::unexpected(std::format("{}: the disk refused the file", path.string()));
    return {};
}

}  // namespace scanforge::las
