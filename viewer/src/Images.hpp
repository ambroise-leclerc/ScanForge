#pragma once
// Pictures, through the stb libraries: a classic unit, apart from the modules.
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace scanforge::viewer {

struct Picture {
    int width{0}, height{0};
    std::vector<std::uint8_t> rgb;
};
std::optional<Picture> decodePicture(std::span<const std::uint8_t> file);
/// `bgra` as the engine makes it; a .png or .jpg by the name.
bool writePicture(const std::string& path, int width, int height, const std::uint8_t* bgra);

}  // namespace scanforge::viewer
