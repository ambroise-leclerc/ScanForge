module;
#include "Backend.hpp"
module scanforge.viewer;

import std;
import scanforge;
import :catalogue;

namespace scanforge::viewer {

namespace {
Vec3d mercator(double longitude, double latitude, double z) {
    constexpr double radius = 6378137.0, degree = std::numbers::pi / 180;
    return {radius * longitude * degree, radius * std::log(std::tan(std::numbers::pi / 4 + latitude * degree / 2)), z};
}
constexpr const char* usgs = "https://s3-us-west-2.amazonaws.com/usgs-lidar-public/";
const std::string ign = "Licence Ouverte 2.0 — IGN LiDAR HD", usa = "Public domain — USGS 3DEP";
}  // namespace

const std::vector<Place>& places() {
    static const std::vector<Place> list{
        {{"grand-canyon", "Grand Canyon", "Arizona, United States", "Two billion years of rock, in one cloud.", std::string(usgs) + "AZ_GrandCanyonNP_1_2019/ept.json", "EPT", usa, "", 22446573306.0, {"nature"}},
         mercator(-112.065, 36.147, 1500), 8500, 0.9, 0.40},
        {{"paris", "Paris, Île de la Cité", "Paris, France", "Notre-Dame, the Louvre and every roof between them.", "ign:651000,6860000,654000,6863000", "COPC", ign, "", 152364260.0, {"city", "heritage"}},
         {652297, 6861636, 45}, 620, 0.5, 0.42},
        {{"mont-saint-michel", "Mont-Saint-Michel", "Normandie, France", "An abbey on its rock, and the tide around it.", "ign:366000,6845000,370000,6849000", "COPC", ign, "", 226147909.0, {"heritage", "coast"}},
         {367754, 6846807, 45}, 640, 2.2, 0.30},
        {{"san-francisco", "San Francisco", "California, United States", "The hills, the towers and the bridge.", std::string(usgs) + "CA_SanFrancisco_1_B23/ept.json", "EPT", usa, "", 13088433078.0, {"city"}},
         mercator(-122.3985, 37.7925, 60), 2600, 2.5, 0.42},
        {{"carcassonne", "Cité de Carcassonne", "Occitanie, France", "Fifty-two towers and three kilometres of walls.", "ign:647000,6233000,650000,6236000", "COPC", ign, "", 305546268.0, {"heritage"}},
         {648246, 6234296, 150}, 600, 0.4, 0.46},
        {{"tour-eiffel", "Tour Eiffel", "Paris, France", "Iron lace, caught by the laser from 324 metres down.", "ign:647000,6861000,650000,6864000", "COPC", ign, "", 155028693.0, {"city", "heritage"}},
         {648237, 6862272, 130}, 620, 2.4, 0.22},
        {{"new-york", "New York City", "New York, United States", "Manhattan in its own colours.", std::string(usgs) + "NY_NewYorkCity/ept.json", "EPT", usa, "", 4755025996.0, {"city"}},
         mercator(-74.0125, 40.7085, 60), 2400, 1.2, 0.36},
        {{"aiguille-du-midi", "Aiguille du Midi", "Chamonix, France", "Granite and ice at 3 842 metres.", "ign:999000,6536000,1004000,6541000", "COPC", ign, "", 754863928.0, {"nature", "mountain"}},
         {1001399, 6538413, 3500}, 2600, -2.6, 0.34},
        {{"etretat", "Falaises d’Étretat", "Normandie, France", "The arch and the needle, in chalk.", "ign:496000,6958000,499000,6961000", "COPC", ign, "", 179765908.0, {"nature", "coast"}},
         {497479, 6959962, 30}, 640, 0.2, 0.30},
        {{"hawaii", "Big Island", "Hawaii, United States", "Five volcanoes and 113 billion points.", std::string(usgs) + "HI_Hawaii_Island_2017/ept.json", "EPT", usa, "", 113245748447.0, {"nature"}}, mercator(-155.50, 19.62, 1500), 135000, 2.0, 0.62},
        {{"chambord", "Château de Chambord", "Centre-Val de Loire, France", "Renaissance symmetry in its forest.", "ign:587000,6724000,590000,6727000", "COPC", ign, "", 348008411.0, {"heritage"}},
         {588611, 6725015, 88}, 420, -0.9, 0.40},
        {{"gavarnie", "Cirque de Gavarnie", "Pyrénées, France", "A wall of 1 500 metres and its waterfall.", "ign:451000,6179000,456000,6184000", "COPC", ign, "", 685106792.0, {"nature", "mountain"}},
         {453263, 6181688, 1900}, 3600, -1.5, 0.30},
        {{"los-angeles", "Los Angeles", "California, United States", "The largest one here: 217 billion points.", std::string(usgs) + "CA_LosAngeles_1_B23/ept.json", "EPT", usa, "", 216929315374.0, {"city"}},
         mercator(-118.2551, 34.0520, 110), 3200, 0.7, 0.36},
    };
    return list;
}

std::vector<std::uint32_t> paletteTable() {
    using Stop = std::pair<double, std::uint32_t>;  // position, 0xRRGGBB
    const std::array<std::vector<Stop>, 8> ramps{{
        {{0, 0x1B3A4B}, {0.10, 0x2F6B5E}, {0.28, 0x6FA05A}, {0.46, 0xC9BE7B}, {0.62, 0xB98552}, {0.80, 0x8C6A5D}, {0.92, 0xC9C3C0}, {1, 0xFFFFFF}},  // alpine
        {{0, 0x30123B}, {0.13, 0x4662D7}, {0.27, 0x36AAF9}, {0.40, 0x1AE4B6}, {0.52, 0x72FE5E}, {0.65, 0xC8EF34}, {0.75, 0xFABA39}, {0.87, 0xF66B19}, {1, 0x9E1010}},  // turbo
        {{0, 0x440154}, {0.25, 0x3B528B}, {0.5, 0x21918C}, {0.75, 0x5EC962}, {1, 0xFDE725}},  // viridis
        {{0, 0x10081F}, {0.25, 0x51127C}, {0.5, 0xB73779}, {0.75, 0xFC8961}, {1, 0xFCFDBF}},  // magma
        {{0, 0x0A1440}, {0.22, 0x0E5A8A}, {0.42, 0x14B8A6}, {0.60, 0x8BF0A8}, {0.78, 0xFFD166}, {1, 0xFF5D8F}},  // aurora
        {{0, 0x0C0C0E}, {1, 0xFAFAFA}},  // grey
        {{0, 0x2B4C9B}, {0.35, 0x9CC4E4}, {0.5, 0xF3EFE7}, {0.65, 0xF2A97B}, {1, 0xA5202F}},  // ice and fire
        {{0, 0x05060A}, {0.35, 0x3B1E6D}, {0.6, 0xD7377E}, {0.82, 0xFF9E4A}, {1, 0xFFF3C4}},  // ember
    }};
    const auto swap = [](std::uint32_t rgb) { return packRgb(rgb >> 16, (rgb >> 8) & 255, rgb & 255); };
    std::vector<std::uint32_t> out;
    for (const auto& ramp : ramps)
        for (int i = 0; i < 256; ++i) {
            const double t = i / 255.0;
            std::size_t s = 1;
            while (s + 1 < ramp.size() && ramp[s].first < t) ++s;
            const double k = std::clamp((t - ramp[s - 1].first) / (ramp[s].first - ramp[s - 1].first), 0.0, 1.0);
            std::array<std::uint32_t, 3> c{};
            for (std::uint32_t n = 0; n < 3; ++n) {
                const auto shift = 16 - 8 * n;
                // Interpolated in a linear space, so that the middle of two colours is not darker than both.
                const double a = std::pow(((ramp[s - 1].second >> shift) & 255) / 255.0, 2.2), b = std::pow(((ramp[s].second >> shift) & 255) / 255.0, 2.2);
                c[n] = static_cast<std::uint32_t>(std::lround(255 * std::pow(std::lerp(a, b, k), 1 / 2.2)));
            }
            out.push_back(packRgb(c[0], c[1], c[2]));
        }
    std::array<std::uint32_t, 256> classes{};
    for (std::uint32_t c = 0; c < 256; ++c)  // codes nobody described still differ
        classes[c] = packRgb(120 + c * 37 % 120, 120 + c * 61 % 120, 120 + c * 89 % 120);
    for (const auto& [code, colour] : std::initializer_list<std::pair<std::size_t, std::uint32_t>>{
             {0, 0x8A8F98}, {1, 0x9AA1AC}, {2, 0xB9926A}, {3, 0x9BD08A}, {4, 0x5DBB63}, {5, 0x2E8B57}, {6, 0xFF8A65}, {7, 0xFF2D55}, {8, 0xD4B483}, {9, 0x3FA9F5}, {10, 0xA0A7B4}, {11, 0x6E7683},
             {13, 0xFFD54F}, {14, 0xFFC400}, {15, 0xE0B0FF}, {16, 0xFFE082}, {17, 0xC792EA}, {18, 0xFF2D55}, {64, 0xF6C177}, {65, 0x7F5AF0}, {66, 0x56CFE1}, {67, 0xF28482}})
        classes[code] = swap(colour);
    out.append_range(classes);
    return out;
}

const std::vector<Theme>& themes() {
    static const std::vector<Theme> list{
        {{0.0022F, 0.0040F, 0.0120F}, {0.022F, 0.046F, 0.105F}, {0.0060F, 0.0120F, 0.0270F}, {0.16F, 0.60F, 1.00F}, true},   // midnight
        {{0.030F, 0.040F, 0.120F}, {0.78F, 0.34F, 0.20F}, {0.045F, 0.030F, 0.050F}, {1.00F, 0.42F, 0.16F}, false},           // dawn
        {{0.10F, 0.27F, 0.62F}, {0.62F, 0.76F, 0.90F}, {0.30F, 0.36F, 0.42F}, {0.05F, 0.42F, 1.00F}, false},                 // daylight
        {{0.0006F, 0.0006F, 0.0008F}, {0.0030F, 0.0030F, 0.0036F}, {0.0006F, 0.0006F, 0.0008F}, {0.10F, 0.95F, 0.62F}, false},  // void
        {{0.010F, 0.005F, 0.036F}, {0.105F, 0.024F, 0.135F}, {0.010F, 0.004F, 0.024F}, {1.00F, 0.16F, 0.52F}, true},           // nebula
    };
    return list;
}

}  // namespace scanforge::viewer
