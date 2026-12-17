#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

import std;
import scanforge;

using namespace scanforge;
namespace fs = std::filesystem;
using Catch::Matchers::WithinAbs;

namespace {

/// A directory of its own for each test, removed at its end.
struct Workspace {
    fs::path path;
    explicit Workspace(std::string_view name) : path(fs::temp_directory_path() / std::format("scanforge-{}-{}", name, std::random_device{}())) { fs::create_directories(path); }
    ~Workspace() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    [[nodiscard]] std::string operator/(std::string_view name) const { return (path / name).string(); }
};

/// Hills in Lambert 93: coordinates that a float cannot hold, and every attribute.
PointBatch hills(std::size_t count) {
    PointBatch b;
    b.resize(count, {true, true, true, true, true, true});
    std::mt19937 engine(7);
    std::uniform_real_distribution<double> uniform(0, 1);
    for (std::size_t i = 0; i < count; ++i) {
        const double x = uniform(engine) * 800, y = uniform(engine) * 600;
        b.positions[i] = {652'000 + std::round(x * 1000) / 1000, 6'861'000 + std::round(y * 1000) / 1000, std::round((40 + 20 * std::sin(x / 60) * std::cos(y / 45)) * 1000) / 1000};
        b.rgb[i] = packRgb(static_cast<std::uint32_t>(i % 256), static_cast<std::uint32_t>(i / 7 % 256), static_cast<std::uint32_t>(i / 31 % 256));
        b.intensity[i] = static_cast<std::uint16_t>(i % 65'536);
        b.classification[i] = static_cast<std::uint8_t>(i % 3 == 0 ? 6 : i % 100 == 1 ? 66 : 2);
        b.returns[i] = static_cast<std::uint8_t>(1 + i % 2 + (2 << 4));
        b.sourceId[i] = static_cast<std::uint16_t>(i % 9);
        b.gpsTime[i] = static_cast<double>(i) * 0.5;
    }
    return b;
}

/// What two batches with the same points in any order share.
struct Digest {
    std::size_t count{0};
    double x{0}, y{0}, z{0};
    std::uint64_t rgb{0}, intensity{0}, classes{0}, joint{0};
};
Digest digest(const PointBatch& b) {
    Digest d{.count = b.size()};
    for (std::size_t i = 0; i < b.size(); ++i) {
        const auto& p = b.positions[i];
        d.x += p.x - 652'000, d.y += p.y - 6'861'000, d.z += p.z;
        if (!b.rgb.empty()) d.rgb += b.rgb[i];
        if (!b.intensity.empty()) d.intensity += b.intensity[i];
        if (!b.classification.empty()) d.classes += b.classification[i];
        // Attributes stay with their point.
        if (!b.intensity.empty()) d.joint += static_cast<std::uint64_t>(std::llround((p.x - 652'000) * 1000)) * b.intensity[i];
    }
    return d;
}
void requireSame(const PointBatch& a, const PointBatch& b, double tolerance, bool attributes = true) {
    const auto x = digest(a), y = digest(b);
    REQUIRE(x.count == y.count);
    const double n = static_cast<double>(x.count);
    CHECK_THAT(x.x / n, WithinAbs(y.x / n, tolerance));
    CHECK_THAT(x.y / n, WithinAbs(y.y / n, tolerance));
    CHECK_THAT(x.z / n, WithinAbs(y.z / n, tolerance));
    if (!attributes) return;
    CHECK(x.intensity == y.intensity);
    CHECK(x.classes == y.classes);
}

PointBatch readBack(const std::string& uri) {
    auto source = openSource(uri);
    REQUIRE(source.has_value());
    auto points = loadAll(**source);
    REQUIRE(points.has_value());
    return std::move(*points);
}
}  // namespace

TEST_CASE("The octree keeps every point once, in the cube of its node", "[octree]") {
    const auto cloud = hills(120'000);
    const MemorySource octree(cloud, {});
    std::size_t total = 0;
    for (const auto& node : octree.nodes()) {
        total += node.count;
        const double size = octree.cubeSize() / (1 << node.key.depth);
        const auto low = octree.origin() + Vec3d{static_cast<double>(node.key.x), static_cast<double>(node.key.y), static_cast<double>(node.key.z)} * size;
        const Box3d cube{low - Vec3d{1e-3, 1e-3, 1e-3}, low + Vec3d{size + 1e-3, size + 1e-3, size + 1e-3}};
        const auto points = octree.pointsOf(node);
        CHECK(std::ranges::all_of(points.positions, [&](const Vec3d& p) { return cube.contains(p); }));
    }
    CHECK(total == cloud.size());
    CHECK(octree.nodes().size() > 8);
    auto all = octree.roots();
    CHECK(all.size() == 1);
}

TEST_CASE("Formats give back what was written", "[formats]") {
    const Workspace workspace("formats");
    const auto cloud = hills(60'000);
    const MemorySource octree(cloud, {});

    SECTION("LAS and LAZ") {
        for (const bool compressed : {false, true}) {
            const auto path = workspace / (compressed ? "a.laz" : "a.las");
            REQUIRE(las::write(path, cloud, compressed));
            const auto read = readBack(path);
            requireSame(cloud, read, 1e-6);
            CHECK(digest(read).rgb == digest(cloud).rgb);
            CHECK(digest(read).joint == digest(cloud).joint);
            CHECK(std::ranges::max(read.gpsTime) == std::ranges::max(cloud.gpsTime));
        }
    }
    SECTION("COPC") {
        const auto path = workspace / "a.copc.laz";
        REQUIRE(writeCopc(path, octree));
        const auto source = openSource(path);
        REQUIRE(source.has_value());
        CHECK((*source)->info().format == "COPC");
        const auto read = readBack(path);
        requireSame(cloud, read, 1e-6);
        CHECK(digest(read).joint == digest(cloud).joint);
        // A COPC file is also an ordinary LAZ file.
        const auto flat = loadFlat(path);
        REQUIRE(flat.has_value());
        requireSame(cloud, *flat, 1e-6);
    }
    SECTION("EPT") {
        REQUIRE(writeEpt(workspace / "ept", octree));
        requireSame(cloud, readBack(workspace / "ept"), 1e-6);
    }
    SECTION("3D Tiles 1.0, with .pnts") {
        REQUIRE(writeTileset(workspace / "tiles", octree, false));
        const auto read = readBack(workspace / "tiles");
        requireSame(cloud, read, 1e-3);
        CHECK(digest(read).rgb == digest(cloud).rgb);
    }
    SECTION("3D Tiles 1.1, with glTF") {
        REQUIRE(writeTileset(workspace / "gltf", octree, true));
        const auto read = readBack(workspace / "gltf");
        requireSame(cloud, read, 1e-3, false);
        CHECK(digest(read).rgb == digest(cloud).rgb);
    }
    SECTION("PLY") {
        REQUIRE(writePly(workspace / "a.ply", cloud));
        requireSame(cloud, readBack(workspace / "a.ply"), 1e-9);
    }
}

TEST_CASE("Text clouds are read with or without a header", "[formats]") {
    const Workspace workspace("text");
    const auto write = [&](const char* name, std::string_view text) {
        std::ofstream(workspace / name) << text;
        return workspace / name;
    };
    const auto plain = loadFlat(write("a.xyz", "1 2 3 255 0 0\n4 5 6 0 255 0\n"));
    REQUIRE(plain.has_value());
    CHECK(plain->size() == 2);
    CHECK(plain->rgb[0] == packRgb(255, 0, 0));
    const auto named = loadFlat(write("b.csv", "\"Z\",Intensity,X,Y,Classification\n3,10,1,2,6\n6,20,4,5,2\n"));
    REQUIRE(named.has_value());
    CHECK(named->positions[1] == Vec3d{4, 5, 6});
    CHECK(named->classification[0] == 6);
    CHECK_FALSE(loadFlat(write("c.txt", "nothing to see here\n")).has_value());
}

TEST_CASE("The columns of a compressed PCD are read and written as PCL does", "[pcd]") {
    PCDProcessor processor;
    const auto [header, cloud] = processor.loadPCD("tests/data/sample.pcd");
    REQUIRE(cloud.size() > 400'000);
    const auto [low, high] = cloud.getBoundingBox();
    // A table seen by a laser: a few metres. Read as rows, its columns gave a cube of 700.
    CHECK(high.x - low.x < 10);
    CHECK(high.z - low.z < 10);
    const Workspace workspace("pcd");
    const auto path = workspace / "copy.pcd";
    REQUIRE(processor.savePCD_BinaryCompressed(path, PCDProcessor::createXYZRGBHeader(cloud, "binary_compressed"), cloud));
    const auto [again, copy] = processor.loadPCD(path);
    REQUIRE(copy.size() == cloud.size());
    CHECK(copy[1234].position.x == cloud[1234].position.x);
    CHECK(copy[1234].position.z == cloud[1234].position.z);
}

TEST_CASE("Damaged files are refused, not believed", "[robustness]") {
    const Workspace workspace("damaged");
    const auto cloud = hills(30'000);
    const MemorySource octree(cloud, {});
    REQUIRE(writeCopc(workspace / "a.copc.laz", octree));
    REQUIRE(writeTileset(workspace / "t", octree, false));
    REQUIRE(las::write(workspace / "a.laz", cloud, true));
    std::mt19937 engine(3);
    for (const auto& file : {workspace / "a.copc.laz", workspace / "a.laz", workspace / "t/tiles/0-0-0-0.pnts"}) {
        const auto bytes = io::readAll(file);
        REQUIRE(bytes.has_value());
        for (int round = 0; round < 60; ++round) {
            auto damaged = *bytes;
            if (round % 3 == 0) damaged.resize(damaged.size() * static_cast<std::size_t>(round + 1) / 64);
            else
                for (int hit = 0; hit < 12; ++hit)
                    damaged[engine() % std::min<std::size_t>(damaged.size(), round % 2 ? 700 : damaged.size())] = static_cast<std::uint8_t>(engine());
            REQUIRE(io::writeFile(file, damaged));
            // Whatever the answer, it comes: no crash, no endless loop, no allocation of the size a damaged field says.
            if (const auto source = openSource(file.ends_with(".pnts") ? workspace / "t" : file)) static_cast<void>(loadAll(**source));
        }
        REQUIRE(io::writeFile(file, *bytes));
    }
}

TEST_CASE("JSON", "[json]") {
    const auto v = json::parse(R"({"a": [1, -2.5e3, true, null], "b": {"c": "\u00e9\n\"x\""}})");
    REQUIRE(v.has_value());
    CHECK((*v)["a"][1].number() == -2500);
    CHECK((*v)["b"]["c"].string() == "é\n\"x\"");
    CHECK((*v)["none"]["deeper"].isNull());
    for (const auto* bad : {"{", "[1,]", "{\"a\" 1}", "tru", "\"\\x\"", "1 2"})
        CHECK_FALSE(json::parse(bad).has_value());
    CHECK_FALSE(json::parse(std::string(100'000, '[')).has_value());
}

TEST_CASE("Coordinate systems", "[crs]") {
    CHECK(epsgOfWkt(R"(PROJCS["x",GEOGCS["y",DATUM["z",AUTHORITY["EPSG","6171"]],AUTHORITY["EPSG","4171"]],UNIT["metre",1],AUTHORITY["EPSG","2154"]])") == 2154);
    CHECK(epsgOfWkt(R"(COMPD_CS["c",PROJCS["x",GEOGCS["y",AUTHORITY["EPSG","4171"]],AUTHORITY["EPSG","2154"]],VERT_CS["v",AUTHORITY["EPSG","5720"]]])") == 2154);
    CHECK(epsgOfWkt(R"(PROJCRS["x",BASEGEOGCRS["y",ID["EPSG",4171]],ID["EPSG",2154]])") == 2154);
    CHECK(epsgOfWkt("nothing") == 0);
    CloudInfo info;
    info.epsg = 3857;
    info.bounds = {{-13'630'000, 4'540'000, 0}, {-13'620'000, 4'550'000, 100}};
    describeCrs(info);
    CHECK_THAT(info.axisScale.x, WithinAbs(0.79, 0.01));  // web Mercator stretches San Francisco by a quarter
    CHECK(info.axisScale.z == 1);
}

TEST_CASE("Addresses", "[io]") {
    CHECK(io::resolve("https://a.org/x/ept.json?k=1", "ept-data/0.laz") == "https://a.org/x/ept-data/0.laz");
    CHECK(io::resolve("https://a.org/x/y/tileset.json", "../z.pnts") == "https://a.org/x/z.pnts");
    CHECK(io::resolve("https://a.org/x/y.json", "/r.json") == "https://a.org/r.json");
    CHECK(fs::path(io::resolve("/data/ept/ept.json", "ept-data/0.laz")) == fs::path("/data/ept/ept-data/0.laz"));
    CHECK(io::extensionOf("https://a.org/b.LAZ?token=1.2") == ".laz");
}
