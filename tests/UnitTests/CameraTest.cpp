#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

import std;
import scanforge;
import scanforge.viewer;

using namespace scanforge;
using namespace scanforge::viewer;
using Catch::Matchers::WithinAbs;

namespace {
Camera cameraAt(const Pose& pose) {
    Camera c;
    c.setScene({{-500, -500, 0}, {500, 500, 100}});
    c.jump(pose);
    return c;
}
void run(Camera& c, double seconds) {
    for (double t = 0; t < seconds; t += 1.0 / 60) c.update(1.0 / 60);
}
/// Turns by `total` in half a second, told by `events` events, and lets go: where the coast ends.
double coast(int events, double total) {
    auto c = cameraAt({.target = {}, .distance = 300, .yaw = 0, .pitch = 0.6});
    c.grab(std::nullopt);
    int sent = 0;
    for (int frame = 1; frame <= 30; ++frame) {
        for (; sent < events * frame / 30; ++sent) c.orbit(total / events, 0);
        c.update(1.0 / 60);
    }
    c.release();
    run(c, 4);
    return c.view().yaw;
}
}  // namespace

TEST_CASE("The coast of the camera depends on the hand, not on the number of events", "[camera]") {
    const double few = coast(15, 0.6), many = coast(240, 0.6);
    CHECK(few > 0.6);
    CHECK(few < 1.2);
    CHECK_THAT(few, WithinAbs(many, 0.12));
    // A hand that stops before it lets go leaves the view where it is.
    auto c = cameraAt({.target = {}, .distance = 300, .yaw = 0, .pitch = 0.6});
    c.grab(std::nullopt);
    for (int i = 0; i < 20; ++i) c.orbit(0.02, 0), c.update(1.0 / 60);
    run(c, 0.6);
    c.release();
    run(c, 3);
    CHECK_THAT(c.view().yaw, WithinAbs(0.4, 0.02));
}

TEST_CASE("Turning keeps the grabbed point at its place on the screen", "[camera]") {
    auto c = cameraAt({.target = {10, 20, 5}, .distance = 300, .yaw = 0.4, .pitch = 0.7});
    const Vec3d point{60, -30, 12};
    const auto place = [&] {
        const auto& p = c.view();
        const auto to = point - p.eye();
        return std::array{to.dot(p.right()), to.dot(p.up()), to.dot(p.forward())};
    };
    const auto before = place();
    c.grab(point);
    c.orbit(0.5, 0.2);
    run(c, 0.2);
    for (int i = 0; i < 60; ++i) c.update(1.0 / 60);
    const auto after = place();
    for (std::size_t i = 0; i < 3; ++i) CHECK_THAT(after[i], WithinAbs(before[i], 1.0));
}

TEST_CASE("A flight arrives, the short way round, and zooming stays in bounds", "[camera]") {
    auto c = cameraAt({.target = {}, .distance = 300, .yaw = 3.0, .pitch = 0.6});
    c.fly({.target = {200, 100, 0}, .distance = 50, .yaw = -3.0, .pitch = 0.3});
    double turned = 0, last = c.view().yaw;
    for (int i = 0; i < 600; ++i) {
        c.update(1.0 / 60);
        turned += std::abs(c.view().yaw - last);
        last = c.view().yaw;
    }
    CHECK_FALSE(c.flying());
    CHECK(turned < 0.5);
    CHECK_THAT(c.view().distance, WithinAbs(50, 0.5));
    for (int i = 0; i < 200; ++i) c.zoom(0.5, Vec3d{200, 100, 0});
    run(c, 2);
    CHECK(c.view().distance > 0);
    CHECK(std::isfinite(c.view().target.x));
}
