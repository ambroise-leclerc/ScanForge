#include <catch2/catch_test_macros.hpp>

import std;
import scanforge;

using namespace scanforge;
namespace fs = std::filesystem;

// A Potree 2 cloud of two levels written by hand: the root, and the octant of high x, low y, low z, that Potree numbers 4.
TEST_CASE("Potree 2 nodes are found under their own octant", "[potree]") {
    const auto directory = fs::temp_directory_path() / std::format("scanforge-potree-{}", std::random_device{}());
    fs::create_directories(directory);
    io::Bytes octree, hierarchy;
    const auto point = [&](std::int32_t x, std::int32_t y, std::int32_t z, std::uint16_t red) {
        for (const auto v : {x, y, z}) io::append(octree, v);
        for (const auto v : {red, std::uint16_t{0}, std::uint16_t{0}}) io::append(octree, v);
    };
    point(0, 0, 0, 65'280);
    point(1000, 1000, 1000, 0);
    point(900, 100, 100, 65'280);
    const auto node = [&](std::uint8_t type, std::uint8_t children, std::uint32_t count, std::uint64_t offset, std::uint64_t size) {
        hierarchy.push_back(type);
        hierarchy.push_back(children);
        io::append(hierarchy, count);
        io::append(hierarchy, offset);
        io::append(hierarchy, size);
    };
    node(0, 1U << 4, 2, 0, 36);
    node(1, 0, 1, 36, 18);
    const std::string metadata = R"({"version": "2.0", "name": "hand", "points": 3, "hierarchy": {"firstChunkSize": 44, "stepSize": 4, "depth": 1},
        "offset": [10, 20, 30], "scale": [0.01, 0.01, 0.01], "spacing": 0.1, "boundingBox": {"min": [10, 20, 30], "max": [20, 30, 40]}, "encoding": "DEFAULT",
        "attributes": [{"name": "position", "size": 12, "type": "int32", "min": [10, 20, 30], "max": [20, 30, 40]}, {"name": "rgb", "size": 6, "type": "uint16"}]})";
    REQUIRE(io::writeFile(directory / "octree.bin", octree));
    REQUIRE(io::writeFile(directory / "hierarchy.bin", hierarchy));
    REQUIRE(io::writeFile(directory / "metadata.json", io::Bytes(metadata.begin(), metadata.end())));

    const auto source = openSource(directory.string());
    REQUIRE(source.has_value());
    const auto root = (*source)->roots().at(0);
    const auto children = (*source)->expand(root);
    REQUIRE(children.has_value());
    REQUIRE(children->size() == 1);
    CHECK(children->front().origin == Vec3d{15, 20, 30});
    const auto points = (*source)->load(children->front());
    REQUIRE(points.has_value());
    CHECK(points->positions.at(0) == Vec3d{19, 21, 31});
    CHECK(points->rgb.at(0) == packRgb(255, 0, 0));
    std::error_code ignored;
    fs::remove_all(directory, ignored);
}
