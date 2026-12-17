module;
#include "Images.hpp"
module scanforge.viewer;

import std;
import scanforge;
import :scene;

// Colours from the air. France: BD ORTHO of IGN (Licence Ouverte 2.0), in Lambert 93. United States: the imagery of the National Map
// of USGS (public domain), in web Mercator. Both are asked for the rectangle of a cell of the octree: no image is ever resampled.

namespace scanforge::viewer {

namespace {
class WebDrape final : public OrthoDrape {
   public:
    enum class Service { ign, usgs };
    WebDrape(Service s, io::Cancellation c) : service(s), cancellation(std::move(c)) {}

    ~WebDrape() override { downloads.clear(); }

    void prefetch(const NodeDesc& node) override {
        const auto c = cellOf(node);
        static_cast<void>(get(c.x, c.y, c.size, false));
    }
    bool colour(PointBatch& points, const NodeDesc& node) override {
        auto cell = cellOf(node);
        auto image = get(cell.x, cell.y, cell.size, true);
        // A server that refuses an image often has the one around it: coarser colours are better than none.
        for (int wider = 1; !image && wider <= 3; ++wider) {
            cell = cellOf(node, wider);
            image = get(cell.x, cell.y, cell.size, true);
        }
        if (!image) return false;
        const auto [x0, y0, size] = cell;
        const auto& px = image->rgb;
        points.rgb.resize(points.size());
        const double k = side / size;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto& p = points.positions[i];
            // Bilinear: the points are denser than the pixels.
            const double u = std::clamp((p.x - x0) * k - 0.5, 0.0, side - 1.001), v = std::clamp(side - (p.y - y0) * k - 0.5, 0.0, side - 1.001);
            const auto iu = static_cast<std::size_t>(u), iv = static_cast<std::size_t>(v);
            const double fu = u - static_cast<double>(iu), fv = v - static_cast<double>(iv);
            std::array<std::uint32_t, 3> c{};
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const auto at = [&](std::size_t a, std::size_t b) { return static_cast<double>(px[((iv + b) * side_ + iu + a) * 3 + channel]); };
                c[channel] = static_cast<std::uint32_t>(std::lerp(std::lerp(at(0, 0), at(1, 0), fu), std::lerp(at(0, 1), at(1, 1), fu), fv));
            }
            if (service == Service::ign) {
                // The shadows of BD ORTHO lean to violet: they are brought back towards grey, and opened a little.
                const double light = (0.30 * c[0] + 0.59 * c[1] + 0.11 * c[2]) / 255, cast = std::clamp(0.75 - light * 1.5, 0.0, 0.7), open = 1 + 0.35 * std::clamp(0.6 - light, 0.0, 0.6);
                for (auto& channel : c)
                    channel = static_cast<std::uint32_t>(std::clamp(std::lerp(static_cast<double>(channel), light * 255, cast) * open, 0.0, 255.0));
            }
            points.rgb[i] = packRgb(c[0], c[1], c[2]);
        }
        return true;
    }
    std::string credit() const override { return service == Service::ign ? "BD ORTHO © IGN, Licence Ouverte 2.0" : "USGS The National Map, public domain"; }

   private:
    struct Cell {
        double x, y, size;
    };
    [[nodiscard]] Cell cellOf(const NodeDesc& node, int wider = 0) const {
        // One image for the four columns of children of a cell, and never finer than the photographs themselves.
        const double finest = (service == Service::ign ? 0.20 : 0.60) * side;
        auto x = node.key.x, y = node.key.y, depth = node.key.depth;
        double size = node.size;
        for (int climbed = 0; depth > 0 && (size < finest || climbed <= wider); ++climbed) {
            x >>= 1;
            y >>= 1;
            --depth;
            size *= 2;
        }
        return {node.origin.x - (node.key.x - std::ldexp(x, node.key.depth - depth)) * node.size, node.origin.y - (node.key.y - std::ldexp(y, node.key.depth - depth)) * node.size, size};
    }

    static constexpr std::size_t side_ = 512;
    static constexpr double side = 512;
    using Image = std::shared_ptr<const Picture>;

    /// The image of a cell, downloaded once whoever asks; null when `wait` is false, or when the server has none.
    Image get(double x, double y, double size, bool wait) {
        const auto key = std::tuple{std::llround(x * 100), std::llround(y * 100), std::llround(size * 100)};
        std::shared_future<Image> shared;
        {
            const std::scoped_lock lock{mutex};
            if (const auto found = images.find(key); found != images.end()) shared = found->second;
            else {
                shared = std::async(std::launch::async, [this, x, y, size] {
                             const std::unique_lock turn{slots_[static_cast<std::size_t>(std::llround((x + y * 7) / size)) % slots_.size()]};  // a dozen at once, at most
                             return download(x, y, size);
                         }).share();
                images.emplace(key, shared);
                order.push_back(key);
                if (order.size() > 320) {
                    downloads.push_back(std::move(images.at(order.front())));  // it may still be running: its end is awaited elsewhere
                    images.erase(order.front());
                    order.pop_front();
                    std::erase_if(downloads, [](const auto& d) { return d.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
                }
            }
        }
        return wait ? shared.get() : nullptr;
    }
    Image download(double x, double y, double size) const {
        std::string url;
        if (service == Service::ign)
            url = std::format("https://data.geopf.fr/wms-r?SERVICE=WMS&VERSION=1.3.0&REQUEST=GetMap&LAYERS=ORTHOIMAGERY.ORTHOPHOTOS&FORMAT=image/jpeg&STYLES=&CRS=EPSG:2154"
                              "&BBOX={:.2f},{:.2f},{:.2f},{:.2f}&WIDTH=512&HEIGHT=512", x, y, x + size, y + size);
        else
            url = std::format("https://{}/exportImage?bbox={:.2f},{:.2f},{:.2f},{:.2f}&bboxSR=3857&imageSR=3857&size=512,512&format=jpg&f=image",
                              "imagery.nationalmap.gov/arcgis/rest/services/USGSNAIPPlus/ImageServer", x, y, x + size, y + size);
        const auto file = io::fetch(url, {.timeoutSeconds = 40, .cancellation = cancellation});
        if (!file) return nullptr;
        auto picture = decodePicture(*file);
        if (!picture || picture->width != 512 || picture->height != 512) return nullptr;
        return std::make_shared<const Picture>(std::move(*picture));
    }

    Service service;
    io::Cancellation cancellation;
    std::array<std::mutex, 12> slots_;
    std::mutex mutex;
    std::vector<std::shared_future<Image>> downloads;
    std::map<std::tuple<long long, long long, long long>, std::shared_future<Image>> images;
    std::deque<std::tuple<long long, long long, long long>> order;
};
}  // namespace

std::shared_ptr<OrthoDrape> OrthoDrape::forCloud(const CloudInfo& info, const std::string& uri, io::Cancellation cancellation) {
    if (info.epsg == 2154) return std::make_shared<WebDrape>(WebDrape::Service::ign, std::move(cancellation));
    // Web Mercator covers the world, the imagery of USGS the United States.
    if (info.epsg == 3857 && (uri.contains("usgs") || uri.contains("hobu"))) return std::make_shared<WebDrape>(WebDrape::Service::usgs, std::move(cancellation));
    return nullptr;
}

}  // namespace scanforge::viewer
