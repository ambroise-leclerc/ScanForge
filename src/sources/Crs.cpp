module scanforge;

import std.compat;
import :source;

namespace scanforge {

int epsgOfWkt(std::string_view wkt) {
    // WKT 1 ends each object with its AUTHORITY["EPSG","n"], WKT 2 with ID["EPSG",n]. The one wanted belongs to the first PROJCS or
    // GEOGCS object: the last authority at the depth of its members.
    const auto start = std::min({wkt.find("PROJCS["), wkt.find("PROJCRS["), wkt.find("GEOGCS["), wkt.find("GEOGCRS[")});
    if (start == std::string_view::npos) return 0;
    int depth = 0, found = 0;
    bool quoted = false;
    for (auto i = start; i < wkt.size(); ++i) {
        const char c = wkt[i];
        if (c == '"') quoted = !quoted;
        if (quoted) continue;
        if (c == '[') ++depth;
        else if (c == ']' && --depth == 0) break;
        if (depth != 1) continue;
        const auto rest = wkt.substr(i + 1);
        if (!rest.starts_with("AUTHORITY[\"EPSG\"") && !rest.starts_with("ID[\"EPSG\"")) continue;
        const auto digit = rest.find_first_of("0123456789");
        if (digit != std::string_view::npos) std::from_chars(rest.data() + digit, rest.data() + rest.size(), found);
    }
    return found;
}

void describeCrs(CloudInfo& info) {
    if (info.epsg == 0) info.epsg = epsgOfWkt(info.wkt);
    if (info.epsg == 0 && info.wkt.contains("Lambert-93")) info.epsg = 2154;
    if (info.crs.empty() && info.epsg) info.crs = std::format("EPSG:{}", info.epsg);
    info.axisScale = {1, 1, 1};
    const auto c = info.bounds.center();
    if (info.epsg == 3857 || info.epsg == 900913) {
        const double k = 1.0 / std::cosh(c.y / 6378137.0);
        info.axisScale = {k, k, 1};
    } else if (info.epsg == 4326 || info.epsg == 4979) {
        constexpr double metres = 111'320;
        info.axisScale = {metres * std::cos(c.y * std::numbers::pi / 180), metres, 1};
    } else if (info.wkt.contains("UNIT[\"US survey foot\"") || info.wkt.contains("UNIT[\"foot") || info.wkt.contains("LENGTHUNIT[\"foot") ||
               info.wkt.contains("LENGTHUNIT[\"US survey foot\""))
        info.axisScale = {0.3048, 0.3048, 0.3048};
}

}  // namespace scanforge
