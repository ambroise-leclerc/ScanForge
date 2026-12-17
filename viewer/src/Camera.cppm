export module scanforge.viewer:camera;

import std;
import scanforge;

export namespace scanforge::viewer {

/// Where one looks from: a target, and the eye on a sphere around it. Metres, z up, relative to the centre of the cloud.
struct Pose {
    Vec3d target{};
    double distance{100}, yaw{-0.9}, pitch{0.6};

    [[nodiscard]] Vec3d forward() const { return {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), -std::sin(pitch)}; }
    [[nodiscard]] Vec3d right() const { return {std::sin(yaw), -std::cos(yaw), 0}; }
    [[nodiscard]] Vec3d up() const { return right().cross(forward()); }
    [[nodiscard]] Vec3d eye() const { return target - forward() * distance; }
};

/// The camera of the viewer: gestures move a goal that the pose follows, a released gesture keeps its speed, and flights go up
/// before they go far.
class Camera {
   public:
    void setScene(const Box3d& box) {
        scene = box;
        extent = std::max(box.maxExtent(), 1e-3);
    }
    /// The pose that shows the whole cloud.
    [[nodiscard]] Pose overview(double yaw = -2.2, double pitch = 0.62, double fill = 1.0) const {
        const auto s = scene.size();
        Pose p{.target = scene.center(), .distance = std::max(std::hypot(s.x, s.y) * 0.5, s.z) / std::tan(fieldOfView / 2) * 0.80 / fill, .yaw = yaw, .pitch = pitch};
        p.target.z = scene.min.z + s.z * 0.25;
        return p;
    }
    void jump(const Pose& p) {
        pose = goal = p;
        flight.reset();
        spin = {};
    }
    void fly(const Pose& to, double seconds = 0) {
        touched();
        Flight f{.from = pose, .to = to};
        // The shorter way round.
        f.to.yaw = f.from.yaw + std::remainder(to.yaw - f.from.yaw, 2 * std::numbers::pi);
        const double far = (to.target - pose.target).length() / std::max(std::max(to.distance, pose.distance), 1e-9);
        f.seconds = seconds > 0 ? seconds : std::clamp(1.1 + 0.55 * std::log2(1 + far) + 0.22 * std::abs(std::log2(to.distance / pose.distance)), 0.9, 4.2);
        f.lift = std::clamp(far * 0.28, 0.0, 1.3);
        flight = f;
    }
    [[nodiscard]] bool flying() const { return flight.has_value(); }

    // Gestures, in radians, in pixels and in ratios.
    void grab(std::optional<Vec3d> on) {
        pivot = on;
        spin = {};
        since = {};
        held = true;
        if (flight) {
            goal = pose;
            flight.reset();
        }
        touched();
    }
    void orbit(double yaw, double pitch) {
        turn(yaw, pitch);
        since.yaw += yaw;
        since.pitch += pitch;
        touched();
    }
    /// Moves the ground with the pointer.
    void pan(double dx, double dy, double focal) {
        const double k = (pivot ? std::max((*pivot - goal.eye()).dot(goal.forward()), goal.distance * 0.05) : goal.distance) / focal;
        const auto ahead = Vec3d{std::cos(goal.yaw), std::sin(goal.yaw), 0};
        const double slope = 1.0 / std::max(std::sin(std::abs(goal.pitch)), 0.35);
        const auto move = goal.right() * (-dx * k) + ahead * (dy * k * slope);
        goal.target += move;
        since.move += move;
        touched();
    }
    void zoom(double factor, std::optional<Vec3d> about) {
        const double next = std::clamp(goal.distance * factor, extent * 2e-5, extent * 6);
        const double k = next / goal.distance;
        if (about) goal.target = *about + (goal.target - *about) * k;
        goal.distance = next;
        if (flight) flight.reset();
        touched();
    }
    void release() {
        held = false;
        pivot.reset();
        coasting = true;
    }
    void walk(const Vec3d& direction) {  ///< Right, ahead, up, from the keyboard; zero to stop.
        stride = direction;
        if (direction.length() > 0) touched();
    }
    void setAutoRotate(double radiansPerSecond) { autoRotate = radiansPerSecond; }
    [[nodiscard]] double autoRotation() const { return autoRotate; }
    [[nodiscard]] double idleSeconds() const { return now - lastTouch; }

    /// Advances by `dt`; returns whether the view changed.
    bool update(double dt) {
        now += dt;
        const auto before = pose;
        if (held && dt > 0) {
            // The speed of the hand over the last tenth of a second, however many events tell it: none left when it stopped.
            const double k = 1 - std::exp(-dt * 16);
            spin.yaw = std::lerp(spin.yaw, since.yaw / dt, k);
            spin.pitch = std::lerp(spin.pitch, since.pitch / dt, k);
            spin.move = spin.move + (since.move * (1 / dt) - spin.move) * k;
            since = {};
        }
        if (flight) {
            auto& f = *flight;
            f.at += dt / f.seconds;
            const double t = std::clamp(f.at, 0.0, 1.0);
            const double s = t * t * t * (t * (6 * t - 15) + 10);
            pose.target = f.from.target + (f.to.target - f.from.target) * s;
            pose.distance = std::exp(std::lerp(std::log(f.from.distance), std::log(f.to.distance), s) + f.lift * std::sin(std::numbers::pi * s));
            pose.yaw = std::lerp(f.from.yaw, f.to.yaw, s);
            pose.pitch = std::clamp(std::lerp(f.from.pitch, f.to.pitch, s) + 0.10 * f.lift * std::sin(std::numbers::pi * s), lowest, highest);
            goal = pose;
            if (f.at >= 1) flight.reset();
        } else {
            if (coasting) {
                const double decay = std::exp(-dt * 4.2);
                turn(spin.yaw * dt, spin.pitch * dt);
                goal.target += spin.move * dt;
                spin.yaw *= decay;
                spin.pitch *= decay;
                spin.move = spin.move * decay;
                if (std::abs(spin.yaw) + std::abs(spin.pitch) < 1e-3 && spin.move.length() < goal.distance * 1e-3) spin = {}, coasting = false;
            }
            if (stride.length() > 0) {
                const auto ahead = Vec3d{std::cos(goal.yaw), std::sin(goal.yaw), 0};
                goal.target += (goal.right() * stride.x + ahead * stride.y + Vec3d{0, 0, 1} * stride.z) * (goal.distance * 0.9 * dt);
            }
            if (autoRotate != 0) goal.yaw += autoRotate * dt * std::min(1.0, (now - lastTouch) * 0.7);
            const double k = 1 - std::exp(-dt * 16);
            pose.target = pose.target + (goal.target - pose.target) * k;
            pose.distance = std::exp(std::lerp(std::log(pose.distance), std::log(goal.distance), k));
            pose.yaw = std::lerp(pose.yaw, goal.yaw, k);
            pose.pitch = std::lerp(pose.pitch, goal.pitch, k);
        }
        const double moved = (pose.eye() - before.eye()).length() / std::max(pose.distance, 1e-9) + std::abs(pose.yaw - before.yaw) + std::abs(pose.pitch - before.pitch);
        if (moved < 1e-6) {
            pose = flight ? pose : goal;
            return false;
        }
        return true;
    }

    [[nodiscard]] const Pose& view() const { return pose; }
    [[nodiscard]] const Pose& destination() const { return flight ? flight->to : goal; }
    static constexpr double fieldOfView = 0.82;

   private:
    static constexpr double lowest = -0.25, highest = 1.5607;

    struct Flight {
        Pose from, to;
        double seconds{1}, lift{0}, at{0};
    };
    struct Spin {
        double yaw{0}, pitch{0};
        Vec3d move{};
    };

    void touched() {
        lastTouch = now;
        coasting = false;
    }
    /// Turns around the point that was grabbed, or around the target.
    void turn(double yaw, double pitch) {
        const double tilt = std::clamp(goal.pitch + pitch, lowest, highest) - goal.pitch;
        if (pivot) {
            const auto axis = goal.right();
            auto v = goal.target - *pivot;
            // Rodrigues: the pitch about the horizontal axis of the view, then the yaw about the vertical.
            const double c = std::cos(-tilt), s = std::sin(-tilt);
            v = v * c + axis.cross(v) * s + axis * (axis.dot(v) * (1 - c));
            v = {v.x * std::cos(yaw) - v.y * std::sin(yaw), v.x * std::sin(yaw) + v.y * std::cos(yaw), v.z};
            goal.target = *pivot + v;
        }
        goal.yaw += yaw;
        goal.pitch += tilt;
    }

    Pose pose, goal;
    Box3d scene{{-50, -50, 0}, {50, 50, 20}};
    double extent{100};
    std::optional<Flight> flight;
    std::optional<Vec3d> pivot;
    Spin spin, since;  ///< The speed, and what the gesture did since the last frame.
    bool held{false};
    Vec3d stride{};
    bool coasting{false};
    double autoRotate{0}, now{0}, lastTouch{-10};
};

}  // namespace scanforge::viewer
