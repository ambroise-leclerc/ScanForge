#ifdef SCANFORGE_VIEWER
#include "Viewer.hpp"
#endif

#include <CLI/CLI.hpp>

import std;
import scanforge;

namespace fs = std::filesystem;
using namespace scanforge;
using tooling::Log;
using tooling::Logger;
using tooling::LogLevel;

namespace {

struct AppConfig {
    std::string input, output, format, pcdVariant = "ascii";
    bool info = false, stats = false, verbose = false;
};

/// The format of the output: what `-f` says, or else what the name of the file says.
std::string outputFormat(const AppConfig& config) {
    if (!config.format.empty()) return config.format;
    const auto name = io::lower(config.output);
    if (name.ends_with(".copc.laz")) return "copc";
    for (const auto* extension : {"las", "laz", "ply"})
        if (name.ends_with(std::string(".") + extension)) return extension;
    if (name.ends_with("ept.json") || name.ends_with(".ept") || name.ends_with("-ept")) return "ept";
    if (name.ends_with("tileset.json")) return "3dtiles";
    return "pcd";
}

void printInfo(const CloudInfo& info) {
    const auto& b = info.bounds;
    const auto size = b.size() * info.axisScale;
    std::string attributes;
    for (const auto& [present, name] : {std::pair{info.attributes.rgb, "RGB"}, {info.attributes.intensity, "intensity"}, {info.attributes.classification, "classification"},
                                        {info.attributes.returns, "returns"}, {info.attributes.sourceId, "source id"}, {info.attributes.gpsTime, "GPS time"}})
        if (present) attributes += (attributes.empty() ? "" : ", ") + std::string(name);
    std::println("\n{}\n{}", info.name, std::string(std::max<std::size_t>(info.name.size(), 24), '='));
    std::println("Format:       {}{}", info.format, info.parts > 1 ? std::format(" ({} files)", info.parts) : "");
    std::println("Points:       {}", info.points ? std::format("{}", info.points) : "unknown before reading");
    std::println("Attributes:   XYZ{}{}", attributes.empty() ? "" : ", ", attributes);
    std::println("CRS:          {}", info.crs.empty() ? "not specified" : info.crs);
    std::println("Bounding box: ({:.3f}, {:.3f}, {:.3f}) to ({:.3f}, {:.3f}, {:.3f})", b.min.x, b.min.y, b.min.z, b.max.x, b.max.y, b.max.z);
    std::println("Size:         {:.2f} x {:.2f} x {:.2f} m", size.x, size.y, size.z);
    if (!info.warning.empty()) Log::warning("{}", info.warning);
    if (!info.software.empty()) std::println("Software:     {}", info.software);
}

void printStatistics(const PointBatch& points) {
    Vec3d sum;
    for (const auto& p : points.positions)
        sum += p;
    const auto b = points.bounds();
    const auto centroid = sum * (1.0 / static_cast<double>(std::max<std::size_t>(points.size(), 1)));
    std::println("\nStatistics\n==========\nPoints read:  {}\nCentroid:     ({:.3f}, {:.3f}, {:.3f})\nExtent:       {:.3f} x {:.3f} x {:.3f}", points.size(), centroid.x, centroid.y, centroid.z, b.size().x,
                 b.size().y, b.size().z);
    if (!points.classification.empty()) {
        std::array<std::uint64_t, 256> classes{};
        for (const auto c : points.classification)
            ++classes[c];
        std::println("Classes:");
        for (std::size_t c = 0; c < classes.size(); ++c)
            if (classes[c]) std::println("  {:3}         {:>12}  {:5.1f} %", c, classes[c], 100.0 * static_cast<double>(classes[c]) / static_cast<double>(points.size()));
    }
}

PointCloudXYZRGB toLegacy(const PointBatch& points) {
    PointCloudXYZRGB cloud(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& p = points.positions[i];
        const auto c = points.rgb.empty() ? 0xFFFFFFU : points.rgb[i];
        cloud.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), static_cast<std::uint8_t>(c), static_cast<std::uint8_t>(c >> 8), static_cast<std::uint8_t>(c >> 16)});
    }
    cloud.width = static_cast<std::uint32_t>(cloud.size());
    cloud.height = 1;
    return cloud;
}

io::Result<void> writePcd(const std::string& path, const PointBatch& points, const std::string& variant) {
    if (points.bounds().maxExtent() > 0 && std::max(std::abs(points.bounds().max.x), std::abs(points.bounds().max.y)) > 1e5)
        Log::warning("PCD stores coordinates as 32-bit floats: projected coordinates lose precision. Prefer LAS, LAZ, COPC or PLY.");
    const auto cloud = toLegacy(points);
    PCDProcessor processor;
    const auto header = PCDProcessor::createXYZRGBHeader(cloud, variant);
    const bool done = variant == "ascii" ? processor.savePCD_ASCII(path, header, cloud) : variant == "binary" ? processor.savePCD_Binary(path, header, cloud) : processor.savePCD_BinaryCompressed(path, header, cloud);
    if (!done) return std::unexpected(std::format("{}: cannot be written", path));
    return {};
}

int convert(const AppConfig& config, NodeSource& source, PointBatch points) {
    const auto format = outputFormat(config);
    fs::path output(config.output);
    if (output.filename() == "ept.json" || output.filename() == "tileset.json") output = output.parent_path().empty() ? fs::path(".") : output.parent_path();
    if (output.has_parent_path()) {
        std::error_code ignored;
        fs::create_directories(output.parent_path(), ignored);
    }
    const auto started = std::chrono::steady_clock::now();
    const auto count = points.size();
    io::Result<void> done;
    const auto& wkt = source.info().wkt;
    if (format == "pcd") done = writePcd(output.string(), points, config.pcdVariant);
    else if (format == "las" || format == "laz") done = las::write(output, points, format == "laz", wkt);
    else if (format == "ply") done = writePly(output, points);
    else {
        auto info = source.info();
        const MemorySource octree(std::move(points), std::move(info));
        done = format == "copc" ? writeCopc(output, octree) : format == "ept" ? writeEpt(output, octree) : writeTileset(output, octree, format == "3dtiles-gltf");
    }
    if (!done) {
        Log::error("{}", done.error());
        return 1;
    }
    Log::info("Wrote {} points to {} ({}) in {} ms", count, output.string(), format, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
    return 0;
}

int process(const AppConfig& config) {
    const auto started = std::chrono::steady_clock::now();
    auto source = openSource(config.input);
    if (!source) {
        Log::error("{}", source.error());
        return 1;
    }
    Log::info("Opened {} in {} ms", config.input, std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
    if (config.info) printInfo((*source)->info());
    if (!config.stats && config.output.empty()) return 0;
    if ((*source)->info().points > 2'000'000'000) {
        Log::error("{} points do not fit in memory at once: give a smaller cloud to convert or to analyse", (*source)->info().points);
        return 1;
    }
    // A flat file is already in memory; a streamed one is read whole.
    auto points = loadAll(**source);
    if (!points) {
        Log::error("{}", points.error());
        return 1;
    }
    if (config.stats) printStatistics(*points);
    return config.output.empty() ? 0 : convert(config, **source, std::move(*points));
}

}  // namespace

int main(int argc, char* argv[]) {
    CLI::App app{"ScanForge 2.0 - point clouds in modern C++: without an output or a question, opens the viewer"};
    AppConfig config;
    app.add_option("input", config.input,
                   "A file (LAS, LAZ, COPC, PCD, PLY, E57, XYZ, PTS, CSV), a directory or URL of EPT, 3D Tiles or Potree 2, or ign:xmin,ymin,xmax,ymax (LiDAR HD, Lambert 93)");
    app.add_option("-o,--output", config.output, "Convert to this file or directory");
    app.add_option("-f,--format", config.format, "Output format; by default from the name of the output")
        ->check(CLI::IsMember({"pcd", "las", "laz", "copc", "ept", "3dtiles", "3dtiles-gltf", "ply"}));
    app.add_option("--variant", config.pcdVariant, "PCD variant")->check(CLI::IsMember({"ascii", "binary", "compressed"}));
    app.add_flag("-i,--info", config.info, "Show what the cloud is");
    app.add_flag("-s,--stats", config.stats, "Read every point and show statistics");
    app.add_flag("-v,--verbose", config.verbose, "Enable verbose logging");
#ifdef SCANFORGE_VIEWER
    scanforge::viewer::Options view;
    app.add_option("--size", view.size, "Size of the viewer's window, as 1600x1000");
    app.add_option("--budget", view.budgetMillions, "Points drawn at most, in millions")->check(CLI::Range(1, 2000));
    app.add_option("--script", view.script, "Play a scenario in the viewer and record it (docs/CAPTURE.md)");
    app.add_option("--record", view.recordDirectory, "Where the images of --script go");
#endif
    CLI11_PARSE(app, argc, argv);
    if (config.verbose) Logger::setLevel(LogLevel::DEBUG);
    try {
        if (config.output.empty() && !config.info && !config.stats) {
#ifdef SCANFORGE_VIEWER
            view.input = config.input;
            return scanforge::viewer::run(view);
#else
            std::println(std::cerr, "This build of ScanForge has no viewer. Try --info, --stats or --output.\n\n{}", app.help());
            return 2;
#endif
        }
        if (config.input.empty()) {
            Log::error("An input is needed with --output, --info or --stats");
            return 2;
        }
        return process(config);
    } catch (const std::exception& error) {
        Log::error("{}", error.what());
        return 1;
    }
}
