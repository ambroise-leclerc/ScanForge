module;
#include "Backend.hpp"
export module scanforge.viewer:engine;

import std;
import scanforge;
import :scene;

export namespace scanforge::viewer {

/// The same structures as in shaders/frame.glsl, with the scalar layout.
struct Vec4f { float x{0}, y{0}, z{0}, w{0}; };
struct GlassPanel { Vec4f rect, shape, tint; };
struct ScreenLine { Vec4f ends, depths, colour; };

/// What a frame looks like, apart from its points.
struct Look {
    std::uint32_t modeA{0}, modeB{0}, palette{0};
    Vec3d waveCentre{}, revealCentre{};
    double waveRadius{-1}, waveWidth{1}, revealRadius{-1}, revealWidth{1}, revealLift{1}, scatter{0};
    double elevationLow{0}, elevationHigh{1}, sliceLow{-1e30}, sliceHigh{1e30}, intensityLow{0}, intensityHigh{65535};
    float gamma{1}, saturation{1}, pointScale{1.15F}, shade{0.75F}, fog{0.12F}, aperture{0}, bloom{0.35F}, vignette{0.35F};
    double focusDistance{1};
    Vec4f skyTop, skyHorizon, skyGround, accent;
    bool stars{false};
    std::array<std::uint32_t, 8> visible{~0U, ~0U, ~0U, ~0U, ~0U, ~0U, ~0U, ~0U};
    Vec3d hover{};
    double hoverRadius{0};
    float hoverPulse{0};
    double sceneScale{100};
    double pointerX{-100}, pointerY{-100};
    float time{0};
    double resolution{1};    ///< Of the passes, as a part of the window's: less, the frames of a movement come in time.
    bool still{false};       ///< Neither the view nor the scene changed: the image may converge.
    bool cut{false};         ///< Nothing of the previous image is worth keeping.
    std::vector<GlassPanel> glass;
    std::vector<ScreenLine> lines;
};

struct EngineTimes {
    double gpuMs{0}, pointsMs{0}, waitMs{0};
    std::uint32_t samples{0};  ///< Frames gathered in the image.
};

/// The Vulkan device and the passes of a frame. One thread uses it.
class Engine final : public PointMemory {
   public:
    Engine();
    ~Engine() override;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    /// Empty when the engine can run, else why it cannot.
    [[nodiscard]] std::string start();
    [[nodiscard]] std::string deviceName() const;
    [[nodiscard]] std::uint64_t memoryBudget() const;  ///< Points that fit at most.
    [[nodiscard]] std::uint64_t memoryUsed() const;    ///< Bytes of the blocks in use.

    [[nodiscard]] std::vector<PixelFormat> exportableFormats(const std::vector<PixelFormat>& accepted);
    [[nodiscard]] std::expected<SharedImage, std::string> renderProbe(const PixelFormat& format, std::uint32_t& colour, std::function<void()>& released);
    void presentAs(std::optional<PixelFormat> format);
    void releaseWindow();

    [[nodiscard]] std::optional<Slice> allocate(std::uint32_t points) override;
    void release(const Slice& slice) override;
    [[nodiscard]] bool upload(const Slice& slice, std::span<const GpuPoint> points) override;
    [[nodiscard]] std::uint64_t addressOf(const Slice& slice) const override;

    void setPalettes(std::span<const std::uint32_t> colours);  ///< 8 x 256 colours, then 256 of classes.

    /// Draws and hands the image over; waits for the card. An error is a reason to show, not the end.
    [[nodiscard]] std::expected<void, std::string> render(const View& view, const Look& look, std::span<const DrawNode> nodes, const Present& present);
    /// The depths around the pointer in the last image, the nearest to it that is a surface; nothing on the sky.
    [[nodiscard]] std::optional<double> depthAtPointer() const;
    /// The last image, B G R A, for a picture.
    [[nodiscard]] std::vector<std::uint8_t> readImage(std::uint32_t& width, std::uint32_t& height);
    [[nodiscard]] EngineTimes times() const;

   private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace scanforge::viewer
