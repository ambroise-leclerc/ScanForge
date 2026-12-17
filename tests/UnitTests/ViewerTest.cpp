// The engine of the viewer, without a window: images are drawn, read back and looked at. Needs a Vulkan driver, lavapipe included.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "Backend.hpp"

import std;
import scanforge;

using namespace scanforge;
using Catch::Matchers::WithinRel;

namespace {
constexpr std::uint32_t width = 640, height = 400;

struct Screen {
    std::unique_ptr<viewer::Backend> backend;
    std::vector<std::uint8_t> image;
    std::string error, missing;
    viewer::CloudSummary cloud;
    std::vector<viewer::MeasureLabel> labels;
    viewer::Telemetry telemetry;
    viewer::Present present;

    Screen() {
        backend = viewer::Backend::create(missing, 20);
        if (!missing.empty()) return;
        backend->fixedStep(1.0 / 30);
        backend->presentAs(std::nullopt);
        backend->onError = [this](const std::string& why) { error = why; };
        backend->onCloud = [this](const viewer::CloudSummary& c) { cloud = c; };
        backend->onFrame = [this](const viewer::Telemetry& t, const std::vector<viewer::MeasureLabel>& l) { telemetry = t, labels = l; };
        present.copied = [this](std::uint32_t w, std::uint32_t h, const std::uint8_t* bgra) -> std::expected<void, std::string> {
            image.assign(bgra, bgra + std::size_t{w} * h * 4);
            return {};
        };
    }
    void draw(int frames) {
        for (int i = 0; i < frames; ++i)
            static_cast<void>(backend->frame(width, height, 1, present));
    }
    bool settle(const std::function<bool()>& reached) {
        for (int i = 0; i < 3000; ++i) {
            draw(1);
            if (reached() && backend->settled()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    }
    [[nodiscard]] std::array<int, 3> at(std::uint32_t x, std::uint32_t y) const {
        const auto* p = image.data() + (std::size_t{y} * width + x) * 4;
        return {p[2], p[1], p[0]};
    }
};

/// A flat square of 100 m, red on one half and green on the other, with a classification.
std::string writePlate(const std::filesystem::path& path) {
    PointBatch b;
    const int side = 700;
    b.resize(static_cast<std::size_t>(side * side), {.rgb = true, .classification = true});
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const auto i = static_cast<std::size_t>(y * side + x);
            b.positions[i] = {650'000 + x * 100.0 / (side - 1), 6'860'000 + y * 100.0 / (side - 1), 30};
            b.rgb[i] = x < side / 2 ? packRgb(230, 20, 20) : packRgb(20, 230, 20);
            b.classification[i] = x < side / 2 ? 2 : 6;
        }
    REQUIRE(las::write(path, b, true));
    return path.string();
}
}  // namespace

TEST_CASE("The viewer draws a cloud, hides classes and measures it", "[viewer]") {
    Screen screen;
    if (!screen.missing.empty()) SKIP(screen.missing);
    const auto path = std::filesystem::temp_directory_path() / std::format("scanforge-plate-{}.laz", std::random_device{}());
    const auto uri = writePlate(path);
    screen.backend->open(uri, "Plate");
    REQUIRE(screen.settle([&] { return screen.cloud.uri == uri; }));
    CHECK(screen.error.empty());
    CHECK(screen.cloud.title == "Plate");
    CHECK(screen.cloud.points == 490'000);
    CHECK_THAT(screen.cloud.width, WithinRel(100.0, 0.01));

    // From above, north up: red on the left, green on the right, the sky in the corner.
    screen.backend->viewpoint("top");
    screen.backend->viewpoint("north");
    screen.draw(150);
    REQUIRE(screen.settle([] { return true; }));
    const auto left = screen.at(width / 2 - 60, height / 2), right = screen.at(width / 2 + 60, height / 2), sky = screen.at(4, 4);
    CHECK(left[0] > left[1] + 60);
    CHECK(right[1] > right[0] + 60);
    CHECK(sky[0] + sky[1] < 160);

    // At rest, nothing is drawn any more.
    screen.draw(90);
    CHECK_FALSE(screen.backend->frame(width, height, 1, screen.present));

    // Two clicks 120 pixels apart: their distance on the plate, seen from straight above, follows from the scale.
    screen.backend->measureTool(1);
    const auto click = [&](double x, double y) {
        using Kind = viewer::PointerInput::Kind;
        screen.backend->input({.kind = Kind::move, .x = x, .y = y});
        screen.draw(3);
        screen.backend->input({.kind = Kind::down, .contact = 1, .x = x, .y = y, .buttons = 1});
        screen.draw(1);
        screen.backend->input({.kind = Kind::up, .contact = 1, .x = x, .y = y});
        screen.draw(20);
    };
    click(width / 2 - 60, height / 2);
    click(width / 2 + 60, height / 2);
    const auto length = std::ranges::find(screen.labels, 1.0, &viewer::MeasureLabel::kind);
    REQUIRE(length != screen.labels.end());
    CHECK_THAT(length->value, WithinRel(120 * screen.telemetry.metresPerPixel, 0.03));

    screen.backend->clearMeasures();
    screen.backend->measureTool(0);
    screen.backend->showClasses({6});
    screen.draw(40);
    const auto hidden = screen.at(width / 2 + 60, height / 2);
    CHECK(hidden[1] < 120);
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

TEST_CASE("A cloud that cannot be opened leaves the scene in place", "[viewer]") {
    Screen screen;
    if (!screen.missing.empty()) SKIP(screen.missing);
    screen.backend->open("/nowhere/at/all.laz", "");
    for (int i = 0; i < 400 && screen.error.empty(); ++i) {
        screen.draw(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(screen.error.contains("no such file"));
    for (int i = 0; i < 2000 && screen.telemetry.drawnPoints == 0; ++i) {
        screen.draw(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(screen.telemetry.drawnPoints > 0);  // the opening scene is there, even when the first file of all is wrong
    // Opened and closed quickly, one after the other: the last one wins and nothing is left behind.
    for (int i = 0; i < 6; ++i) {
        screen.backend->open("tests/data/sample.pcd", "");
        screen.draw(2);
    }
    const bool settled = screen.settle([&] { return screen.cloud.uri == "tests/data/sample.pcd"; });
    INFO("cloud '" << screen.cloud.uri << "' state " << screen.telemetry.state << " loading " << screen.telemetry.loading << " waiting " << screen.telemetry.waiting << " samples " << screen.telemetry.samples << " flying "
                   << screen.telemetry.flying << " nodes " << screen.telemetry.drawnNodes << " error " << screen.error);
    CHECK(settled);
}
