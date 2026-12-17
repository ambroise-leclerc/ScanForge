export module scanforge:geometry;

import std.compat;

export namespace scanforge {

/// A position or a vector in the coordinate system of the data. Double precision: projected coordinates
/// (Lambert 93, web Mercator) need more digits than a float holds.
struct Vec3d {
    double x{0}, y{0}, z{0};

    constexpr Vec3d operator+(const Vec3d& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3d operator-(const Vec3d& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3d operator*(double s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3d operator*(const Vec3d& o) const { return {x * o.x, y * o.y, z * o.z}; }
    constexpr Vec3d& operator+=(const Vec3d& o) { return *this = *this + o; }
    constexpr bool operator==(const Vec3d&) const = default;
    [[nodiscard]] constexpr double dot(const Vec3d& o) const { return x * o.x + y * o.y + z * o.z; }
    [[nodiscard]] constexpr Vec3d cross(const Vec3d& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    [[nodiscard]] double length() const { return std::sqrt(dot(*this)); }
    [[nodiscard]] Vec3d normalized() const {
        const double l = length();
        return l > 0 ? *this * (1.0 / l) : Vec3d{};
    }
};

struct Box3d {
    Vec3d min{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    Vec3d max{std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest(), std::numeric_limits<double>::lowest()};

    [[nodiscard]] constexpr bool empty() const { return min.x > max.x; }
    [[nodiscard]] constexpr Vec3d size() const { return empty() ? Vec3d{} : max - min; }
    [[nodiscard]] constexpr Vec3d center() const { return empty() ? Vec3d{} : (min + max) * 0.5; }
    [[nodiscard]] double maxExtent() const {
        const auto s = size();
        return std::max({s.x, s.y, s.z});
    }
    constexpr void extend(const Vec3d& p) {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }
    constexpr void extend(const Box3d& b) {
        if (!b.empty()) {
            extend(b.min);
            extend(b.max);
        }
    }
    [[nodiscard]] constexpr bool contains(const Vec3d& p) const {
        return p.x >= min.x && p.y >= min.y && p.z >= min.z && p.x <= max.x && p.y <= max.y && p.z <= max.z;
    }
};

/// Column-major 4x4 matrix, as 3D Tiles and glTF write them.
struct Mat4d {
    std::array<double, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    [[nodiscard]] constexpr Vec3d transform(const Vec3d& p) const {
        return {m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13],
                m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14]};
    }
    [[nodiscard]] constexpr Vec3d rotate(const Vec3d& v) const {
        return {m[0] * v.x + m[4] * v.y + m[8] * v.z, m[1] * v.x + m[5] * v.y + m[9] * v.z, m[2] * v.x + m[6] * v.y + m[10] * v.z};
    }
    [[nodiscard]] constexpr Mat4d operator*(const Mat4d& o) const {
        Mat4d r;
        for (std::size_t c = 0; c < 4; ++c)
            for (std::size_t l = 0; l < 4; ++l) {
                r.m[c * 4 + l] = 0;
                for (std::size_t k = 0; k < 4; ++k)
                    r.m[c * 4 + l] += m[k * 4 + l] * o.m[c * 4 + k];
            }
        return r;
    }
    /// The longest axis: how much a length can grow.
    [[nodiscard]] double maxScale() const {
        return std::max({Vec3d{m[0], m[1], m[2]}.length(), Vec3d{m[4], m[5], m[6]}.length(), Vec3d{m[8], m[9], m[10]}.length()});
    }
};

}  // namespace scanforge
