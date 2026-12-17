module scanforge;

import std.compat;
import :source;
import :bytes;
import :las;
import :pcd;
import :types;

// Files without a hierarchy, read whole: PLY, XYZ/PTS/CSV, E57, PCD, LAS/LAZ.

namespace scanforge {

namespace {
using io::readAt;
using io::Result;

// ---------------------------------------------------------------------------------------------------------------- PLY

struct PlyProperty {
    std::string name;
    int type{0};  ///< Index in `plySizes`; -1 for a list.
    std::size_t offset{0};
};
constexpr std::array<std::size_t, 8> plySizes{1, 1, 2, 2, 4, 4, 4, 8};

int plyType(std::string_view t) {
    static const std::unordered_map<std::string_view, int> types{{"char", 0}, {"int8", 0}, {"uchar", 1}, {"uint8", 1}, {"short", 2}, {"int16", 2}, {"ushort", 3}, {"uint16", 3},
                                                                 {"int", 4}, {"int32", 4}, {"uint", 5}, {"uint32", 5}, {"float", 6}, {"float32", 6}, {"double", 7}, {"float64", 7}};
    const auto found = types.find(t);
    return found == types.end() ? -1 : found->second;
}
double plyNumber(const std::uint8_t* p, int type, bool swap) {
    std::array<std::uint8_t, 8> b{};
    const auto size = plySizes[static_cast<std::size_t>(type)];
    for (std::size_t i = 0; i < size; ++i)
        b[i] = p[swap ? size - 1 - i : i];
    switch (type) {
        case 0: return readAt<std::int8_t>(b.data());
        case 1: return b[0];
        case 2: return readAt<std::int16_t>(b.data());
        case 3: return readAt<std::uint16_t>(b.data());
        case 4: return readAt<std::int32_t>(b.data());
        case 5: return readAt<std::uint32_t>(b.data());
        case 6: return static_cast<double>(readAt<float>(b.data()));
        default: return readAt<double>(b.data());
    }
}

std::vector<std::string_view> words(std::string_view line, std::string_view separators = " \t\r") {
    std::vector<std::string_view> out;
    for (std::size_t at = 0; (at = line.find_first_not_of(separators, at)) != std::string_view::npos;) {
        const auto end = std::min(line.find_first_of(separators, at), line.size());
        out.push_back(line.substr(at, end - at));
        at = end;
    }
    return out;
}
std::optional<double> number(std::string_view word) {
    if (word.starts_with('+')) word.remove_prefix(1);
    double v = 0;
    const auto r = std::from_chars(word.data(), word.data() + word.size(), v);
    return r.ec == std::errc{} && r.ptr == word.data() + word.size() ? std::optional{v} : std::nullopt;
}

/// Intensities have no common unit: some files write 0 to 1, others -2048 to 2047 (PTS). They are spread over 16 bits.
void spreadIntensity(std::span<const double> in, std::vector<std::uint16_t>& out) {
    out.clear();
    if (in.empty()) return;
    const auto [low, high] = std::ranges::minmax(in);
    const double range = high > low ? 65535.0 / (high - low) : 0;
    out.reserve(in.size());
    for (const double v : in)
        out.push_back(static_cast<std::uint16_t>((v - low) * range));
}

Result<PointBatch> loadPly(const io::Bytes& file) {
    const auto text = io::asText(file);
    if (!text.starts_with("ply")) return std::unexpected(std::string("not a PLY file"));
    const auto mark = text.find("end_header");
    const auto body = mark == std::string_view::npos ? mark : text.find('\n', mark);
    if (body == std::string_view::npos) return std::unexpected(std::string("the PLY header does not end"));
    std::string format;
    std::size_t count = 0, record = 0;
    std::vector<PlyProperty> properties;
    bool inVertex = false, before = true;
    for (const auto part : std::views::split(text.substr(0, mark), '\n')) {
        const auto w = words(std::string_view(part));
        if (w.empty()) continue;
        if (w[0] == "format" && w.size() > 1) format = w[1];
        if (w[0] == "element" && w.size() > 2) {
            inVertex = w[1] == "vertex";
            if (inVertex) {
                count = static_cast<std::size_t>(number(w[2]).value_or(0));
                before = false;
            } else if (before)
                return std::unexpected(std::string("PLY files whose vertices do not come first are not supported"));
        }
        if (w[0] == "property" && inVertex && w.size() > 2) {
            const int type = plyType(w[1]);
            if (type < 0) return std::unexpected(std::string("a list property of the PLY vertices is not supported"));
            properties.push_back({std::string(w[2]), type, record});
            record += plySizes[static_cast<std::size_t>(type)];
        }
    }
    const auto find = [&](std::initializer_list<std::string_view> names) {
        for (const auto name : names)
            for (std::size_t i = 0; i < properties.size(); ++i)
                if (io::lower(properties[i].name) == name) return static_cast<int>(i);
        return -1;
    };
    const int x = find({"x"}), y = find({"y"}), z = find({"z"});
    const int r = find({"red", "r", "diffuse_red"}), g = find({"green", "g", "diffuse_green"}), b = find({"blue", "b", "diffuse_blue"});
    const int intensity = find({"intensity", "scalar_intensity", "reflectance"}), label = find({"classification", "scalar_classification", "label"});
    // Gaussian splats carry their colour in the first spherical harmonic.
    const int dc = find({"f_dc_0"});
    if (x < 0 || y < 0 || z < 0) return std::unexpected(std::string("the PLY vertices have no x, y, z"));
    const bool ascii = format == "ascii", swap = format == "binary_big_endian";
    const auto* data = file.data() + body + 1;
    const std::size_t left = file.size() - body - 1;
    if (record == 0 || count > left / (ascii ? properties.size() : record)) return std::unexpected(std::string("the PLY file is truncated"));
    PointBatch out;
    out.resize(count, {.rgb = (r >= 0 && g >= 0 && b >= 0) || dc >= 0, .intensity = intensity >= 0, .classification = label >= 0});
    const bool realIntensity = intensity >= 0 && properties[static_cast<std::size_t>(intensity)].type >= 6;
    std::vector<double> strength(realIntensity ? count : 0);
    const auto store = [&](std::size_t i, auto&& value) {
        out.positions[i] = {value(x), value(y), value(z)};
        if (r >= 0 && !out.rgb.empty()) {
            const double k = properties[static_cast<std::size_t>(r)].type >= 6 ? 255.0 : properties[static_cast<std::size_t>(r)].type >= 2 ? 1.0 / 257 : 1.0;
            const auto c = [&](int p) { return static_cast<std::uint32_t>(std::clamp(value(p) * k, 0.0, 255.0)); };
            out.rgb[i] = packRgb(c(r), c(g), c(b));
        } else if (dc >= 0) {
            const auto c = [&](int p) { return static_cast<std::uint32_t>(std::clamp((0.5 + 0.28209479177387814 * value(p)) * 255, 0.0, 255.0)); };
            out.rgb[i] = packRgb(c(dc), c(dc + 1), c(dc + 2));
        }
        if (intensity >= 0) {
            if (realIntensity) strength[i] = value(intensity);
            else out.intensity[i] = static_cast<std::uint16_t>(std::clamp(value(intensity), 0.0, 65535.0));
        }
        if (label >= 0) out.classification[i] = static_cast<std::uint8_t>(value(label));
    };
    if (!ascii) {
        parallelChunks(count, 1 << 16, [&](std::size_t from, std::size_t to) {
            for (auto i = from; i < to; ++i)
                store(i, [&](int p) { return plyNumber(data + i * record + properties[static_cast<std::size_t>(p)].offset, properties[static_cast<std::size_t>(p)].type, swap); });
        });
        if (realIntensity) spreadIntensity(strength, out.intensity);
        return out;
    }
    const char* at = reinterpret_cast<const char*>(data);
    const char* end = at + left;
    std::vector<double> values(properties.size());
    for (std::size_t i = 0; i < count; ++i) {
        for (auto& v : values) {
            while (at < end && static_cast<unsigned char>(*at) <= ' ')
                ++at;
            const auto read = std::from_chars(at, end, v);
            if (read.ec != std::errc{}) return std::unexpected(std::format("vertex {} of the PLY file cannot be read", i));
            at = read.ptr;
        }
        store(i, [&](int p) { return values[static_cast<std::size_t>(p)]; });
    }
    if (realIntensity) spreadIntensity(strength, out.intensity);
    return out;
}

// ---------------------------------------------------------------------------------------------------------- XYZ, PTS, CSV

Result<PointBatch> loadText(const io::Bytes& file) {
    const auto text = io::asText(file);
    constexpr std::string_view separators = " \t\r,;";
    // A header names the columns; without one the usual order of x y z [intensity] [r g b] is guessed from their number.
    int cx = 0, cy = 1, cz = 2, ci = -1, cr = -1, cg = -1, cb = -1, cl = -1;
    std::size_t at = 0, columns = 0;
    while (at < text.size()) {
        const auto end = std::min(text.find('\n', at), text.size());
        const auto line = text.substr(at, end - at);
        const auto w = words(line, separators);
        if (w.size() >= 3 && std::ranges::all_of(w | std::views::take(3), [](auto v) { return number(v).has_value(); })) {
            columns = w.size();
            break;
        }
        if (w.size() >= 3)
            for (std::size_t i = 0; i < w.size(); ++i) {
                auto name = io::lower(w[i]);
                std::erase_if(name, [](char c) { return c == '"' || c == '/' || c == '#'; });
                const int c = static_cast<int>(i);
                if (name == "x" || name == "easting") cx = c;
                else if (name == "y" || name == "northing") cy = c;
                else if (name == "z" || name == "height") cz = c;
                else if (name == "intensity" || name == "i") ci = c;
                else if (name == "r" || name == "red") cr = c;
                else if (name == "g" || name == "green") cg = c;
                else if (name == "b" || name == "blue") cb = c;
                else if (name == "classification" || name == "class" || name == "label") cl = c;
            }
        at = end + 1;
    }
    if (columns < 3) return std::unexpected(std::string("no line of three numbers was found"));
    if (cr < 0 && ci < 0) {
        if (columns == 4) ci = 3;
        else if (columns == 6) cr = 3, cg = 4, cb = 5;
        else if (columns >= 7) ci = 3, cr = 4, cg = 5, cb = 6;
    }
    // Blocks of lines, read in parallel and put together in order.
    constexpr std::size_t block = 8 << 20;
    std::vector<std::size_t> cuts{at};
    while (cuts.back() < text.size()) {
        const auto next = std::min(cuts.back() + block, text.size());
        const auto newline = text.find('\n', next);
        cuts.push_back(newline == std::string_view::npos ? text.size() : newline + 1);
    }
    struct Part { std::vector<Vec3d> p; std::vector<std::array<double, 3>> c; std::vector<double> i; std::vector<std::uint8_t> l; };
    std::vector<Part> parts(cuts.size() - 1);
    const int last = std::max({cx, cy, cz, ci, cr, cg, cb, cl});
    parallelChunks(parts.size(), 1, [&](std::size_t from, std::size_t to) {
        std::vector<double> v(static_cast<std::size_t>(last) + 1);
        for (auto n = from; n < to; ++n) {
            const char* p = text.data() + cuts[n];
            const char* end = text.data() + cuts[n + 1];
            while (p < end) {
                const char* eol = static_cast<const char*>(std::memchr(p, '\n', static_cast<std::size_t>(end - p)));
                if (!eol) eol = end;
                std::size_t got = 0;
                while (got < v.size()) {
                    while (p < eol && separators.contains(*p))
                        ++p;
                    if (p < eol && *p == '+') ++p;
                    const auto r = std::from_chars(p, eol, v[got]);
                    if (r.ec != std::errc{}) break;
                    p = r.ptr;
                    ++got;
                }
                if (got == v.size()) {
                    const auto at2 = [&](int c) { return v[static_cast<std::size_t>(c)]; };
                    parts[n].p.push_back({at2(cx), at2(cy), at2(cz)});
                    if (cr >= 0) parts[n].c.push_back({at2(cr), at2(cg), at2(cb)});
                    if (ci >= 0) parts[n].i.push_back(at2(ci));
                    if (cl >= 0) parts[n].l.push_back(static_cast<std::uint8_t>(at2(cl)));
                }
                p = eol + 1;
            }
        }
    });
    PointBatch out;
    std::vector<std::array<double, 3>> colours;
    std::vector<double> intensities;
    for (auto& part : parts) {
        out.positions.append_range(part.p);
        colours.append_range(part.c);
        intensities.append_range(part.i);
        out.classification.append_range(part.l);
        part = {};
    }
    double most = 0;
    for (const auto& c : colours)
        most = std::max({most, c[0], c[1], c[2]});
    const double k = most <= 1.0 ? 255 : most > 255 ? 255.0 / 65535 : 1;
    for (const auto& c : colours)
        out.rgb.push_back(packRgb(static_cast<std::uint32_t>(c[0] * k), static_cast<std::uint32_t>(c[1] * k), static_cast<std::uint32_t>(c[2] * k)));
    spreadIntensity(intensities, out.intensity);
    return out;
}

// ---------------------------------------------------------------------------------------------------------------- E57

/// The elements of an XML document, without namespaces, comments or mixed content: what the index of an E57 file uses.
struct Element {
    std::string name, text;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<std::unique_ptr<Element>> children;

    [[nodiscard]] const Element* child(std::string_view key) const {
        for (const auto& c : children)
            if (c->name == key) return c.get();
        return nullptr;
    }
    [[nodiscard]] double attribute(std::string_view key, double fallback) const {
        for (const auto& [n, v] : attributes)
            if (n == key) return number(v).value_or(fallback);
        return fallback;
    }
    [[nodiscard]] std::string_view type() const {
        for (const auto& [n, v] : attributes)
            if (n == "type") return v;
        return {};
    }
    [[nodiscard]] double value(std::string_view key, double fallback) const {
        const auto* c = child(key);
        return c ? number(std::string_view(c->text)).value_or(fallback) : fallback;
    }
};

std::unique_ptr<Element> parseXml(std::string_view s) {
    auto top = std::make_unique<Element>();
    std::vector<Element*> open{top.get()};
    for (std::size_t at = 0; at < s.size();) {
        const auto less = s.find('<', at);
        if (less == std::string_view::npos) break;
        if (auto text = s.substr(at, less - at); text.find_first_not_of(" \t\r\n") != std::string_view::npos) open.back()->text += text;
        at = less + 1;
        const auto skip = [&](std::string_view until) {
            const auto end = s.find(until, at);
            at = end == std::string_view::npos ? s.size() : end + until.size();
        };
        if (s.substr(at).starts_with("!--")) { skip("-->"); continue; }
        if (s.substr(at).starts_with("![CDATA[")) {
            const auto from = at + 8;
            skip("]]>");
            if (at >= from + 3) open.back()->text += s.substr(from, at - 3 - from);
            continue;
        }
        if (at < s.size() && (s[at] == '?' || s[at] == '!')) { skip(">"); continue; }
        if (at < s.size() && s[at] == '/') {
            if (open.size() > 1) open.pop_back();
            skip(">");
            continue;
        }
        const auto word = [&] {
            const auto end = std::min(s.find_first_of(" \t\r\n=/>", at), s.size());
            auto w = s.substr(at, end - at);
            at = end;
            if (const auto colon = w.find(':'); colon != std::string_view::npos) w.remove_prefix(colon + 1);
            return std::string(w);
        };
        auto element = std::make_unique<Element>();
        element->name = word();
        auto* self = element.get();
        open.back()->children.push_back(std::move(element));
        bool closed = false;
        while (at < s.size()) {
            at = std::min(s.find_first_not_of(" \t\r\n", at), s.size());
            if (at >= s.size()) break;
            if (s[at] == '/') { closed = true; ++at; continue; }
            if (s[at] == '>') { ++at; break; }
            auto name = word();
            const auto quote = s.find_first_of("\"'", at);
            if (quote == std::string_view::npos) return top;
            const auto end = s.find(s[quote], quote + 1);
            if (end == std::string_view::npos) return top;
            self->attributes.emplace_back(std::move(name), std::string(s.substr(quote + 1, end - quote - 1)));
            at = end + 1;
        }
        if (!closed) open.push_back(self);
    }
    return top;
}

/// A bytestream of an E57 compressed vector: numbers packed on the bits they need, the lowest first.
struct E57Field {
    std::string name;
    enum class Kind { single, real, integer } kind{Kind::real};
    double scale{1}, offset{0};
    std::int64_t minimum{0}, maximum{0};
    unsigned bits{64};
    io::Bytes stream;

    [[nodiscard]] std::size_t available() const { return bits == 0 ? std::numeric_limits<std::size_t>::max() : stream.size() * 8 / bits; }
    [[nodiscard]] double at(std::size_t i) const {
        if (kind == Kind::single) return static_cast<double>(readAt<float>(stream.data(), i * 4));
        if (kind == Kind::real) return readAt<double>(stream.data(), i * 8);
        std::uint64_t raw = 0;
        const auto bit = i * bits;
        unsigned done = 0;
        for (auto byte = bit / 8; done < bits; ++byte) {
            const unsigned skip = done == 0 ? static_cast<unsigned>(bit % 8) : 0U;
            raw |= static_cast<std::uint64_t>(stream[byte] >> skip) << done;
            done += 8 - skip;
        }
        if (bits < 64) raw &= (std::uint64_t{1} << bits) - 1;
        return static_cast<double>(minimum + static_cast<std::int64_t>(raw)) * scale + offset;
    }
};

Result<PointBatch> loadE57(const io::Bytes& file) {
    if (file.size() < 48 || std::memcmp(file.data(), "ASTM-E57", 8) != 0) return std::unexpected(std::string("not an E57 file"));
    const auto xmlAt = readAt<std::uint64_t>(file.data(), 24), xmlLength = readAt<std::uint64_t>(file.data(), 32), page = readAt<std::uint64_t>(file.data(), 40);
    if (page < 64 || page > (1U << 20)) return std::unexpected(std::string("the pages of the E57 file are not plausible"));
    // Each page ends with a checksum of 4 bytes, which the logical offsets do not count.
    const std::uint64_t payload = page - 4;
    const auto logical = [&](std::uint64_t physical) { return physical / page * payload + std::min(physical % page, payload); };
    io::Bytes data;
    data.reserve(file.size());
    for (std::uint64_t at = 0; at < file.size(); at += page)
        data.insert(data.end(), file.begin() + static_cast<std::ptrdiff_t>(at), file.begin() + static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(at + payload, file.size())));
    const auto xmlStart = logical(xmlAt);
    if (xmlStart > data.size() || xmlLength > data.size() - xmlStart) return std::unexpected(std::string("the index of the E57 file is out of it"));
    const auto xml = parseXml(io::asText(data).substr(xmlStart, xmlLength));
    const auto* root = xml->child("e57Root");
    const auto* scans = root ? root->child("data3D") : nullptr;
    if (!scans) return std::unexpected(std::string("the E57 file holds no 3D data"));
    PointBatch out;
    Attributes wanted{.rgb = true, .intensity = true};
    for (const auto& scan : scans->children) {
        const auto* points = scan->child("points");
        const auto* prototype = points ? points->child("prototype") : nullptr;
        if (!prototype) continue;
        const auto count = static_cast<std::size_t>(points->attribute("recordCount", 0));
        std::vector<E57Field> fields;
        for (const auto& p : prototype->children) {
            E57Field f;
            f.name = p->name;
            if (p->type() == "Float") {
                f.kind = std::ranges::any_of(p->attributes, [](const auto& a) { return a.first == "precision" && a.second == "single"; }) ? E57Field::Kind::single : E57Field::Kind::real;
                f.bits = f.kind == E57Field::Kind::single ? 32 : 64;
            } else if (p->type() == "Integer" || p->type() == "ScaledInteger") {
                f.kind = E57Field::Kind::integer;
                const auto integer = [&](std::string_view key, std::int64_t fallback) {
                    for (const auto& [n, v] : p->attributes)
                        if (n == key) std::from_chars(v.data(), v.data() + v.size(), fallback);
                    return fallback;
                };
                f.minimum = integer("minimum", std::numeric_limits<std::int64_t>::min());
                f.maximum = integer("maximum", std::numeric_limits<std::int64_t>::max());
                f.scale = p->attribute("scale", 1);
                f.offset = p->attribute("offset", 0);
                f.bits = static_cast<unsigned>(std::bit_width(static_cast<std::uint64_t>(f.maximum) - static_cast<std::uint64_t>(f.minimum)));
            } else
                return std::unexpected(std::format("the E57 field {} has a type that is not supported", p->name));
            fields.push_back(std::move(f));
        }
        // The section: a header of 32 bytes, then packets; those of type 1 hold a piece of each bytestream.
        const auto section = logical(static_cast<std::uint64_t>(points->attribute("fileOffset", 0)));
        if (section + 32 > data.size()) return std::unexpected(std::string("the points of the E57 file are out of it"));
        const auto sectionEnd = std::min<std::uint64_t>(data.size(), section + readAt<std::uint64_t>(data.data(), section + 8));
        for (auto at = logical(readAt<std::uint64_t>(data.data(), section + 16)); at + 6 <= sectionEnd;) {
            const std::uint64_t length = readAt<std::uint16_t>(data.data(), at + 2) + std::uint64_t{1};
            if (at + length > sectionEnd) break;
            if (data[at] == 1) {
                const std::size_t streams = readAt<std::uint16_t>(data.data(), at + 4);
                if (streams != fields.size()) return std::unexpected(std::string("a packet of the E57 file does not match its prototype"));
                auto from = at + 6 + 2 * streams;
                for (std::size_t i = 0; i < streams; ++i) {
                    const std::uint64_t bytes = readAt<std::uint16_t>(data.data(), at + 6 + 2 * i);
                    if (from + bytes > at + length) return std::unexpected(std::string("a packet of the E57 file is damaged"));
                    fields[i].stream.insert(fields[i].stream.end(), data.begin() + static_cast<std::ptrdiff_t>(from), data.begin() + static_cast<std::ptrdiff_t>(from + bytes));
                    from += bytes;
                }
            }
            at += length;
        }
        const auto field = [&](std::string_view name) -> const E57Field* {
            const auto found = std::ranges::find(fields, name, &E57Field::name);
            return found == fields.end() || found->available() < count ? nullptr : &*found;
        };
        const auto *x = field("cartesianX"), *y = field("cartesianY"), *z = field("cartesianZ");
        const auto *range = field("sphericalRange"), *azimuth = field("sphericalAzimuth"), *elevation = field("sphericalElevation");
        const bool cartesian = x && y && z;
        if (!cartesian && !(range && azimuth && elevation)) return std::unexpected(std::string("the points of the E57 file are truncated or have no coordinates"));
        const auto* invalid = cartesian ? field("cartesianInvalidState") : field("sphericalInvalidState");
        const auto *r = field("colorRed"), *g = field("colorGreen"), *b = field("colorBlue"), *intensity = field("intensity");
        wanted.rgb = wanted.rgb && r && g && b;
        wanted.intensity = wanted.intensity && intensity;
        // The pose: a quaternion and a translation.
        Mat4d pose;
        if (const auto* p = scan->child("pose")) {
            if (const auto* q = p->child("rotation")) {
                const double w = q->value("w", 1), i = q->value("x", 0), j = q->value("y", 0), k = q->value("z", 0);
                pose.m = {1 - 2 * (j * j + k * k), 2 * (i * j + k * w), 2 * (i * k - j * w), 0, 2 * (i * j - k * w), 1 - 2 * (i * i + k * k), 2 * (j * k + i * w), 0,
                          2 * (i * k + j * w), 2 * (j * k - i * w), 1 - 2 * (i * i + j * j), 0, 0, 0, 0, 1};
            }
            if (const auto* t = p->child("translation")) pose.m[12] = t->value("x", 0), pose.m[13] = t->value("y", 0), pose.m[14] = t->value("z", 0);
        }
        const auto first = out.size();
        const auto limits = [&](const char* group, const char* low, const char* high, double fallback) {
            const auto* l = scan->child(group);
            return l ? std::pair{l->value(low, 0), l->value(high, fallback)} : std::pair{0.0, fallback};
        };
        const auto [redLow, redHigh] = limits("colorLimits", "colorRedMinimum", "colorRedMaximum", r && r->kind == E57Field::Kind::integer ? static_cast<double>(r->maximum) : 255.0);
        const auto [dark, bright] = limits("intensityLimits", "intensityMinimum", "intensityMaximum", 1);
        for (std::size_t i = 0; i < count; ++i) {
            if (invalid && invalid->at(i) != 0) continue;
            Vec3d p;
            if (cartesian) p = {x->at(i), y->at(i), z->at(i)};
            else {
                const double d = range->at(i), a = azimuth->at(i), e = elevation->at(i);
                p = {d * std::cos(e) * std::cos(a), d * std::cos(e) * std::sin(a), d * std::sin(e)};
            }
            out.positions.push_back(pose.transform(p));
            if (wanted.rgb) {
                const auto c = [&](const E57Field* f) { return static_cast<std::uint32_t>(std::clamp((f->at(i) - redLow) / std::max(redHigh - redLow, 1e-9) * 255, 0.0, 255.0)); };
                out.rgb.push_back(packRgb(c(r), c(g), c(b)));
            }
            if (wanted.intensity) out.intensity.push_back(static_cast<std::uint16_t>(std::clamp((intensity->at(i) - dark) / std::max(bright - dark, 1e-12) * 65535, 0.0, 65535.0)));
        }
        if (first == out.size() && count > 0) continue;
    }
    // Scans that do not carry the same attributes keep what they share.
    if (!wanted.rgb) out.rgb.clear();
    if (!wanted.intensity) out.intensity.clear();
    if (out.empty()) return std::unexpected(std::string("the E57 file holds no valid point"));
    return out;
}

Result<PointBatch> loadPcdFile(const std::string& path) {
    PCDProcessor processor;
    const auto [header, cloud] = processor.loadPCD(path);
    if (cloud.empty()) return std::unexpected(std::format("{}: not a readable PCD file", path));
    PointBatch out;
    out.positions.reserve(cloud.size());
    for (const auto& p : cloud) {
        if (!std::isfinite(p.position.x) || !std::isfinite(p.position.y) || !std::isfinite(p.position.z)) continue;
        out.positions.push_back({static_cast<double>(p.position.x), static_cast<double>(p.position.y), static_cast<double>(p.position.z)});
        if (header.hasRGB()) out.rgb.push_back(packRgb(p.color.r, p.color.g, p.color.b));
    }
    return out;
}
}  // namespace

io::Result<PointBatch> loadFlat(const std::string& path, const OpenOptions& options) {
    const auto extension = io::extensionOf(path);
    const auto fail = [&](const std::string& why) { return std::unexpected(std::format("{}: {}", path, why)); };
    if (extension == ".pcd" && !io::isRemote(path)) return loadPcdFile(path);
    if (options.progress) options.progress("read", 0);
    const auto file = io::readAll(path, {.timeoutSeconds = 600, .cancellation = options.cancellation});
    if (!file) return std::unexpected(file.error());
    Result<PointBatch> out = std::unexpected(std::format("the format '{}' is not known", extension));
    if (extension == ".las" || extension == ".laz") out = las::decodeFile(*file, true, [&](double f) { if (options.progress) options.progress("decode", f); });
    else if (extension == ".ply") out = loadPly(*file);
    else if (extension == ".e57") out = loadE57(*file);
    else if (extension == ".xyz" || extension == ".txt" || extension == ".csv" || extension == ".pts" || extension == ".asc") out = loadText(*file);
    if (!out) return fail(out.error());
    if (std::ranges::any_of(out->positions, [](const Vec3d& p) { return !std::isfinite(p.x + p.y + p.z); })) {
        std::vector<std::uint32_t> kept;
        for (std::uint32_t i = 0; i < out->size(); ++i)
            if (const auto& p = out->positions[i]; std::isfinite(p.x + p.y + p.z)) kept.push_back(i);
        out = out->gather(kept);
    }
    if (out->empty()) return fail("the file holds no point");
    return out;
}

}  // namespace scanforge
