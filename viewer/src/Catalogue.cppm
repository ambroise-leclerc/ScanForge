module;
#include "Backend.hpp"
export module scanforge.viewer:catalogue;

import std;
import scanforge;
import :camera;

export namespace scanforge::viewer {

/// A cloud of the gallery: open data, with where to look from first.
struct Place {
    CatalogueEntry entry;
    Vec3d focus;             ///< In the coordinates of the cloud; zero: the whole cloud.
    double distance{0}, yaw{-2.2}, pitch{0.5};
    int colour{-1};          ///< The colouring that suits it; -1: the best it carries.
};
[[nodiscard]] const std::vector<Place>& places();

/// 8 palettes of 256 colours, then the colours of the 256 classes of points: what the engine is given once.
[[nodiscard]] std::vector<std::uint32_t> paletteTable();

/// The light of the scene, in linear colours.
struct Theme {
    std::array<float, 3> top, horizon, ground, accent;
    bool stars;
};
[[nodiscard]] const std::vector<Theme>& themes();

/// The implementation behind `Backend::create`.
[[nodiscard]] std::unique_ptr<Backend> makeBackend(std::string& why, int budgetMillions);

}  // namespace scanforge::viewer
