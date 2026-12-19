#pragma once
// What the window and the interface see of the engine: ordinary C++, without a module. The unit that includes WebFront is
// compiled apart from the modules (GCC 16 does not compile its senders with -fmodules), and this header is the only bridge.
#include <array>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace scanforge::viewer {

struct PixelFormat {
    std::uint32_t fourcc{0};
    std::uint64_t modifier{0};
    bool operator==(const PixelFormat&) const = default;
};
/// An image of the card that another program may read (DMA-BUF).
struct SharedImage {
    struct Plane {
        int fd{-1};
        std::uint32_t offset{0}, stride{0};
    };
    std::uint32_t width{0}, height{0};
    PixelFormat format;
    std::vector<Plane> planes;
};
/// Where a frame goes: one of the three functions is called, or the engine presents into `window`.
struct Present {
    std::function<std::expected<void, std::string>(const SharedImage&, std::function<void()> released)> shared;
    std::function<std::expected<void, std::string>(std::uint32_t width, std::uint32_t height, const std::uint8_t* bgra)> copied;
    /// macOS: the image is in an `id<MTLBuffer>`, rows of `width` BGRA pixels, until the call returns.
    std::function<std::expected<void, std::string>(std::uint32_t width, std::uint32_t height, void* buffer)> metal;
    /// Windows: the HWND to present into.
    void* window{nullptr};
};

struct PointerInput {
    enum class Kind { down, move, up, cancel, wheel, pinch, twist, leave } kind{Kind::move};
    std::uint64_t contact{0};
    double x{0}, y{0};  ///< Pixels.
    double dx{0}, dy{0};  ///< Of a wheel; `dx` is the growth of a pinch, the angle of a twist.
    std::uint32_t buttons{0};
    bool touch{false};
};

/// A panel of the page under which the scene shows through glass; in CSS pixels.
struct PagePanel {
    float x{0}, y{0}, width{0}, height{0}, radius{0}, blur{1}, refraction{18}, opacity{1};
    float red{0}, green{0}, blue{0}, strength{0};
};

struct CloudSummary {
    std::string name, title, format, crs, credit, uri;
    double points{0};
    double width{0}, depth{0}, height{0};  ///< Metres.
    double lowest{0};                      ///< Height of the bottom, in the units of the file.
    std::uint32_t parts{1};
    /// Colourings that mean something for it: see `ViewSettings::colour`.
    std::vector<int> colourings;
    /// Codes of the classes met so far, most frequent first, with their share.
    std::vector<std::pair<int, double>> classes;
};

struct CatalogueEntry {
    std::string id, title, place, description, uri, format, licence, thumbnail;
    double points{0};
    std::vector<std::string> tags;
};

struct FileEntry {
    std::string name, path;
    bool directory{false}, cloud{false};
    double size{0};
};

struct ViewSettings {
    int colour{0};            ///< 0 RGB, 1 height, 2 intensity, 3 class, 4 returns, 5 flight lines, 6 level of detail, 7 relief
    int palette{0};
    int theme{0};
    double pointSize{1}, shade{0.75}, saturation{1}, gamma{1}, haze{0.12}, tiltShift{0}, glow{0.35};
    double sliceLow{0}, sliceHigh{1};  ///< Parts of the height.
    double rotation{0};       ///< Degrees per second.
};

/// What changes at every frame, sent to the page as one array of numbers. The order is that of `fields()`.
struct Telemetry {
    double time{0}, framesPerSecond{0}, gpuMs{0}, pointsMs{0}, cpuMs{0};
    double drawnPoints{0}, residentPoints{0}, drawnNodes{0}, knownNodes{0}, loading{0}, waiting{0};
    double videoMemory{0}, networkRate{0}, networkTotal{0}, cacheTotal{0}, samples{0};
    double yaw{0}, pitch{0}, distance{0}, metresPerPixel{0}, detail{0};
    double hover{0}, hoverX{0}, hoverY{0}, hoverZ{0};  ///< In the coordinates of the cloud.
    double width{0}, height{0}, budget{0}, flying{0}, progress{1}, state{0}, presented{0};
    double onScene{0};  ///< The pointer is over the scene: the window does not tell the page that it left its panels.
};

/// Labels of the measures: where they are on the screen, in CSS pixels, and whether they can be seen.
struct MeasureLabel {
    double x{0}, y{0}, visible{0}, value{0};
    double kind{0};  ///< 0 a vertex, 1 a length, 2 a total, 3 a height difference
};

class Backend {
   public:
    virtual ~Backend() = default;
    /// Never null; `why` is not empty when no engine can run.
    [[nodiscard]] static std::unique_ptr<Backend> create(std::string& why, int budgetMillions);

    // The engine, from the thread that draws; the probe before that thread starts.
    [[nodiscard]] virtual std::string deviceName() const = 0;
    [[nodiscard]] virtual std::vector<PixelFormat> exportableFormats(const std::vector<PixelFormat>& accepted) = 0;
    [[nodiscard]] virtual std::expected<SharedImage, std::string> renderProbe(const PixelFormat& format, std::uint32_t& colour, std::function<void()>& released) = 0;
    virtual void releaseWindow() = 0;
    virtual void presentAs(std::optional<PixelFormat> format) = 0;
    /// Draws a frame if something changed; false when the image on screen is still right.
    [[nodiscard]] virtual bool frame(std::uint32_t width, std::uint32_t height, double pixelRatio, const Present& present) = 0;

    // From any thread.
    virtual void input(const PointerInput& event) = 0;
    virtual void open(const std::string& uri, const std::string& title) = 0;
    virtual void home() = 0;  ///< Back to the opening scene.
    virtual void set(const ViewSettings& settings) = 0;
    [[nodiscard]] virtual ViewSettings settings() const = 0;
    virtual void showClasses(const std::vector<int>& hidden) = 0;
    virtual void setPanels(std::vector<PagePanel> panels) = 0;
    virtual void walk(double right, double ahead, double up) = 0;
    virtual void viewpoint(const std::string& name) = 0;  ///< "overview", "top", "north", "low", "closer", "farther", "left", "right"
    virtual void tour(bool playing) = 0;
    /// 0 none, 1 distances, 2 heights; leaving the tool keeps what was measured until `clearMeasures`.
    virtual void measureTool(int tool) = 0;
    virtual void clearMeasures() = 0;
    virtual void undoMeasure() = 0;
    virtual void setBudget(double millions) = 0;
    /// Writes the next image without the interface; returns the path.
    [[nodiscard]] virtual std::string takePicture() = 0;
    [[nodiscard]] virtual std::vector<CatalogueEntry> catalogue() const = 0;
    [[nodiscard]] virtual std::vector<FileEntry> listFiles(const std::string& directory, std::string& absolute) const = 0;
    /// Freezes the time of the engine to a fixed step, for a recording.
    virtual void fixedStep(double seconds) = 0;
    [[nodiscard]] virtual bool settled() const = 0;

    // Told from the thread that draws, or from a worker.
    std::function<void(const Telemetry&, const std::vector<MeasureLabel>&)> onFrame;
    std::function<void(const CloudSummary&)> onCloud;
    std::function<void(const std::string& stage, double fraction)> onProgress;
    std::function<void(const std::string& message)> onError;
};

}  // namespace scanforge::viewer
