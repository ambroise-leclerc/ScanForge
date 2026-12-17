#include "Images.hpp"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <memory>

namespace scanforge::viewer {

std::optional<Picture> decodePicture(std::span<const std::uint8_t> file) {
    Picture out;
    int channels = 0;
    const std::unique_ptr<stbi_uc, void (*)(void*)> pixels(stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &out.width, &out.height, &channels, 3), stbi_image_free);
    if (!pixels || out.width <= 0 || out.height <= 0) return std::nullopt;
    out.rgb.assign(pixels.get(), pixels.get() + static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 3);
    return out;
}

bool writePicture(const std::string& path, int width, int height, const std::uint8_t* bgra) {
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
    for (std::size_t i = 0; i < rgb.size() / 3; ++i) {
        rgb[i * 3] = bgra[i * 4 + 2];
        rgb[i * 3 + 1] = bgra[i * 4 + 1];
        rgb[i * 3 + 2] = bgra[i * 4];
    }
    if (path.ends_with(".jpg")) return stbi_write_jpg(path.c_str(), width, height, 3, rgb.data(), 92) != 0;
    stbi_write_png_compression_level = 4;
    return stbi_write_png(path.c_str(), width, height, 3, rgb.data(), width * 3) != 0;
}

}  // namespace scanforge::viewer
