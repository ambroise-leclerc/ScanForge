module;
#define VK_NO_PROTOTYPES
#ifdef __APPLE__
#define VK_USE_PLATFORM_METAL_EXT
#define VK_ENABLE_BETA_EXTENSIONS
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif
#include <vulkan/vulkan.h>
#include "Backend.hpp"
#include "Shaders.hpp"
module scanforge.viewer;

import std;
import scanforge;
import :scene;
import :engine;

namespace scanforge::viewer {

#define SF_INSTANCE_FUNCTIONS(X) \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceFeatures2) X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceFormatProperties2) X(vkGetPhysicalDeviceImageFormatProperties2) X(vkEnumerateDeviceExtensionProperties) \
    X(vkCreateDevice) X(vkGetDeviceProcAddr)
/// What presents into a window of Windows.
#define SF_SURFACE_FUNCTIONS(X) X(vkDestroySurfaceKHR) X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR)
#define SF_SWAPCHAIN_FUNCTIONS(X) \
    X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)
#define SF_DEVICE_FUNCTIONS(X) \
    X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueSubmit) X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) \
    X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdPipelineBarrier) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) \
    X(vkCmdDispatch) X(vkCmdCopyBuffer) X(vkCmdCopyBufferToImage) X(vkCmdFillBuffer) X(vkCmdClearColorImage) X(vkCmdWriteTimestamp) X(vkCmdResetQueryPool) X(vkCreateQueryPool) \
    X(vkDestroyQueryPool) X(vkGetQueryPoolResults) X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences) X(vkCreateBuffer) X(vkDestroyBuffer) \
    X(vkGetBufferMemoryRequirements) X(vkGetBufferDeviceAddress) X(vkCreateImage) X(vkDestroyImage) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateSampler) \
    X(vkDestroySampler) X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkGetImageSubresourceLayout) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) \
    X(vkMapMemory) X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreatePipelineLayout) \
    X(vkDestroyPipelineLayout) X(vkCreateComputePipelines) X(vkDestroyPipeline) X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkResetDescriptorPool) \
    X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)

namespace {
template <typename T>
T make(VkStructureType type) {
    T value{};
    value.sType = type;
    return value;
}

struct Mat4f {
    std::array<float, 16> m{};
};
struct Vec3f { float x{0}, y{0}, z{0}; };
struct Vec2f { float x{0}, y{0}; };

struct NodeData {
    Vec3f origin;
    float spacing{0};
    Vec3f extent;
    float fade{1};
    std::uint64_t points{0};
    std::uint32_t count{0}, finer{0}, depth{0}, flags{0};
    Vec2f unused{};
};
static_assert(sizeof(NodeData) == 64);
struct BatchData { std::uint32_t node, first, count, unused; };

struct FrameData {
    Mat4f viewProj, steadyProj, previousProj, toWorld;
    Vec4f skyTop, skyHorizon, skyGround, accent;
    Vec2f size, shown, jitter, pointer;
    float focal{0}, time{0};
    std::uint32_t modeA{0}, modeB{0};
    Vec4f wave, reveal;
    float waveWidth{1}, revealWidth{1}, revealLift{1}, scatter{0};
    float elevationLow{0}, elevationHigh{1}, sliceLow{0}, sliceHigh{1};
    float intensityLow{0}, intensityHigh{1}, gamma{1}, saturation{1};
    float pointScale{1}, shade{1}, fog{0}, history{0};
    float focusDistance{1}, aperture{0}, bloom{0}, vignette{0};
    Vec4f hover;
    float hoverPulse{0}, sceneScale{1};
    std::uint32_t glassCount{0}, lineCount{0}, palette{0}, stars{0};
    std::array<std::uint32_t, 8> visible{};
    // The scalar layout aligns the addresses on 8 bytes.
    std::uint64_t nodes{0}, batches{0}, glasses{0}, lines{0}, palettes{0}, depths{0}, sums{0}, pixels{0}, readback{0};
};

constexpr std::uint32_t pointsPerBatch = 8192;
constexpr std::uint32_t readbackSide = 17;
constexpr VkDeviceSize blockBytes = VkDeviceSize{256} << 20;
constexpr VkDeviceSize stagingBytes = VkDeviceSize{96} << 20;
constexpr std::uint32_t mostImages = 6;
constexpr std::uint32_t blurLevels = 5;
}  // namespace

struct Engine::Impl {
#define X(name) PFN_##name name{nullptr};
    SF_INSTANCE_FUNCTIONS(X)
    SF_DEVICE_FUNCTIONS(X)
#undef X
    PFN_vkGetMemoryFdKHR vkGetMemoryFdKHR{nullptr};
#ifdef _WIN32
#define X(name) PFN_##name name{nullptr};
    SF_SURFACE_FUNCTIONS(X)
    SF_SWAPCHAIN_FUNCTIONS(X)
#undef X
    PFN_vkCreateWin32SurfaceKHR createSurface{nullptr};
#endif
#ifdef __APPLE__
    PFN_vkExportMetalObjectsEXT vkExportMetalObjectsEXT{nullptr};
#endif

    struct Buffer {
        VkBuffer handle{nullptr};
        VkDeviceMemory memory{nullptr};
        VkDeviceSize size{0};
        std::uint64_t address{0};
        std::uint8_t* mapped{nullptr};
        void* metal{nullptr};  ///< The same memory as an `id<MTLBuffer>`, where there is Metal.
    };
    struct Texture {
        VkImage handle{nullptr};
        VkDeviceMemory memory{nullptr};
        std::vector<VkImageView> views;  ///< One for each level.
        VkImageView all{nullptr};
        std::uint32_t width{0}, height{0};
    };
    /// The descriptor outlives the engine while the window still shows the image.
    struct Held {
        explicit Held(int d) : fd(d) {}
        ~Held() {
#ifndef _WIN32
            if (fd >= 0) ::close(fd);
#endif
        }
        Held(const Held&) = delete;
        Held& operator=(const Held&) = delete;
        int fd;
        std::atomic<bool> inUse{false};
    };
    struct Exported {
        VkImage handle{nullptr};
        VkDeviceMemory memory{nullptr};
        std::shared_ptr<Held> held;
        SharedImage description;
    };
    struct Block {
        Buffer buffer;
        std::map<std::uint32_t, std::uint32_t> free;  ///< First point and length of each hole.
        std::uint32_t used{0};
    };

    void* library{nullptr};
    VkInstance instance{nullptr};
    VkPhysicalDevice physical{nullptr};
    VkDevice device{nullptr};
    VkQueue queue{nullptr};
    std::uint32_t family{0};
    std::string name;
    float tick{1};
    bool foreign{false};
    VkPhysicalDeviceMemoryProperties memory{};
    VkCommandPool pool{nullptr};
    VkCommandBuffer commands{nullptr};
    VkFence fence{nullptr};
    VkQueryPool queries{nullptr};
    VkSampler sampler{nullptr};
    VkDescriptorSetLayout setLayout{nullptr};
    VkPipelineLayout layout{nullptr};
    VkDescriptorPool descriptors{nullptr};
    VkPipeline depthPass{nullptr}, colourPass{nullptr}, resolve{nullptr}, accumulate{nullptr}, blur{nullptr}, compose{nullptr};

    std::vector<Block> blocks;
    std::uint32_t mostBlocks{8};
    Buffer staging, frameBuffer, listBuffer, palettes, readback;
    VkDeviceSize staged{0};
    struct Copy { Slice slice; VkDeviceSize from; };
    std::vector<Copy> copies;

    /// What depends on the size of the passes. There are two: that of the window, and a smaller one for the frames of a movement.
    struct Targets {
        std::uint32_t width{0}, height{0};
        Buffer depths, sums;
        Texture hdr, down, up;
        std::array<Texture, 2> history;
        std::uint32_t current{0};
        bool fresh{true};
    };
    std::array<Targets, 2> targets;
    Targets* last{nullptr};  ///< The one of the previous frame: its history is read whatever its size.
    std::uint32_t width{0}, height{0};  ///< Of the window.
    Buffer pixels;
    std::uint32_t samples{0};
    Vec3d lastEye;
    Mat4f lastSteady;
    std::uint64_t frames{0};
    EngineTimes measured;

    std::optional<PixelFormat> format;
    std::vector<Exported> images;

#ifdef _WIN32
    /// The swapchain of a window of the system, made again when the window or its size changes.
    struct Window {
        void* native{nullptr};
        VkSurfaceKHR surface{nullptr};
        VkSwapchainKHR chain{nullptr};
        std::vector<VkImage> images;
        VkExtent2D extent{};
        VkFence acquired{nullptr};
    } window;

    void dropChain() {
        if (window.chain) vkDestroySwapchainKHR(device, window.chain, nullptr);
        window.chain = nullptr;
        window.images.clear();
    }
    void dropWindow() {
        if (!window.surface) return;
        vkDeviceWaitIdle(device);
        dropChain();
        vkDestroySurfaceKHR(instance, window.surface, nullptr);
        window.surface = nullptr;
        window.native = nullptr;
    }
    std::expected<void, std::string> prepareWindow(void* native, std::uint32_t w, std::uint32_t h) {
        if (native != window.native) {
            dropWindow();
            auto info = make<VkWin32SurfaceCreateInfoKHR>(VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR);
            info.hinstance = GetModuleHandleW(nullptr);
            info.hwnd = static_cast<HWND>(native);
            if (!createSurface || createSurface(instance, &info, nullptr, &window.surface) != VK_SUCCESS)
                return std::unexpected(std::string("the window gives no Vulkan surface"));
            window.native = native;
            VkBool32 supported = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(physical, family, window.surface, &supported);
            if (!supported) return std::unexpected(std::string("the card cannot present into this window"));
        }
        VkSurfaceCapabilitiesKHR can{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, window.surface, &can) != VK_SUCCESS)
            return std::unexpected(std::string("the window says nothing of its surface"));
        VkExtent2D extent = can.currentExtent;
        if (extent.width == UINT32_MAX)
            extent = {std::clamp(w, can.minImageExtent.width, can.maxImageExtent.width), std::clamp(h, can.minImageExtent.height, can.maxImageExtent.height)};
        if (window.chain && extent.width == window.extent.width && extent.height == window.extent.height) return {};
        vkDeviceWaitIdle(device);
        dropChain();
        if (extent.width == 0 || extent.height == 0) return {};
        auto info = make<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
        info.surface = window.surface;
        info.minImageCount = can.maxImageCount ? std::min(can.minImageCount + 1, can.maxImageCount) : can.minImageCount + 1;
        info.imageFormat = VK_FORMAT_B8G8R8A8_UNORM;  // the order of the bytes of `pixels`
        info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.preTransform = can.currentTransform;
        info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        info.clipped = VK_TRUE;
        if (vkCreateSwapchainKHR(device, &info, nullptr, &window.chain) != VK_SUCCESS)
            return std::unexpected(std::string("the window refused a swapchain"));
        window.extent = extent;
        std::uint32_t count = 0;
        vkGetSwapchainImagesKHR(device, window.chain, &count, nullptr);
        window.images.resize(count);
        vkGetSwapchainImagesKHR(device, window.chain, &count, window.images.data());
        return {};
    }
    /// Copies `pixels` to the next image of the swapchain and shows it. A swapchain out of date is dropped: the next frame makes another.
    std::expected<void, std::string> showInWindow() {
        if (!window.chain) return {};
        std::uint32_t index = 0;
        vkResetFences(device, 1, &window.acquired);
        const auto got = vkAcquireNextImageKHR(device, window.chain, 1'000'000'000ULL, nullptr, window.acquired, &index);
        if (got != VK_SUCCESS && got != VK_SUBOPTIMAL_KHR) {
            dropChain();
            return {};
        }
        vkWaitForFences(device, 1, &window.acquired, VK_TRUE, 1'000'000'000ULL);
        begin();
        // The pixels were written by an earlier submission: a fence orders it, it does not make them readable by a copy.
        barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        const auto image = window.images[index];
        transition(image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy region{};
        region.bufferRowLength = width;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {std::min(width, window.extent.width), std::min(height, window.extent.height), 1};
        vkCmdCopyBufferToImage(commands, pixels.handle, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        transition(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_WRITE_BIT, 0);
        if (!submitAndWait()) return std::unexpected(std::string("the card did not finish a frame: the device is lost"));
        auto info = make<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
        info.swapchainCount = 1;
        info.pSwapchains = &window.chain;
        info.pImageIndices = &index;
        if (vkQueuePresentKHR(queue, &info) != VK_SUCCESS) dropChain();
        return {};
    }
#endif

    ~Impl() { destroy(); }

    // ---- objects

    std::uint32_t memoryType(std::uint32_t bits, VkMemoryPropertyFlags wanted) const {
        for (std::uint32_t t = 0; t < memory.memoryTypeCount; ++t)
            if ((bits & (1U << t)) && (memory.memoryTypes[t].propertyFlags & wanted) == wanted) return t;
        return VK_MAX_MEMORY_TYPES;
    }
    Buffer makeBuffer(VkDeviceSize size, bool host, bool cached = false, [[maybe_unused]] bool shown = false) {
        Buffer b;
        auto info = make<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        info.size = size;
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (vkCreateBuffer(device, &info, nullptr, &b.handle) != VK_SUCCESS) return {};
        VkMemoryRequirements needs{};
        vkGetBufferMemoryRequirements(device, b.handle, &needs);
        auto flags = make<VkMemoryAllocateFlagsInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO);
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        auto allocate = make<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        allocate.pNext = &flags;
#ifdef __APPLE__
        auto exportable = make<VkExportMetalObjectCreateInfoEXT>(VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECT_CREATE_INFO_EXT);
        exportable.exportObjectType = VK_EXPORT_METAL_OBJECT_TYPE_METAL_BUFFER_BIT_EXT;
        shown = shown && vkExportMetalObjectsEXT;
        if (shown) flags.pNext = &exportable;
#endif
        allocate.allocationSize = needs.size;
        constexpr VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        allocate.memoryTypeIndex = !host ? memoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
                                         : memoryType(needs.memoryTypeBits, visible | (cached ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        if (host && allocate.memoryTypeIndex == VK_MAX_MEMORY_TYPES) allocate.memoryTypeIndex = memoryType(needs.memoryTypeBits, visible);
        if (allocate.memoryTypeIndex == VK_MAX_MEMORY_TYPES || vkAllocateMemory(device, &allocate, nullptr, &b.memory) != VK_SUCCESS) {
            vkDestroyBuffer(device, b.handle, nullptr);
            return {};
        }
        vkBindBufferMemory(device, b.handle, b.memory, 0);
        auto where = make<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO);
        where.buffer = b.handle;
        b.address = vkGetBufferDeviceAddress(device, &where);
        b.size = size;
        if (host) {
            void* mapped = nullptr;
            vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &mapped);
            b.mapped = static_cast<std::uint8_t*>(mapped);
        }
#ifdef __APPLE__
        if (shown) {
            auto buffer = make<VkExportMetalBufferInfoEXT>(VK_STRUCTURE_TYPE_EXPORT_METAL_BUFFER_INFO_EXT);
            buffer.memory = b.memory;
            auto objects = make<VkExportMetalObjectsInfoEXT>(VK_STRUCTURE_TYPE_EXPORT_METAL_OBJECTS_INFO_EXT);
            objects.pNext = &buffer;
            vkExportMetalObjectsEXT(device, &objects);
            b.metal = buffer.mtlBuffer;
        }
#endif
        return b;
    }
    void destroyBuffer(Buffer& b) {
        if (b.handle) vkDestroyBuffer(device, b.handle, nullptr);
        if (b.memory) vkFreeMemory(device, b.memory, nullptr);
        b = {};
    }
    Texture makeTexture(std::uint32_t w, std::uint32_t h, std::uint32_t levels) {
        Texture t;
        t.width = w;
        t.height = h;
        auto info = make<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        info.extent = {w, h, 1};
        info.mipLevels = levels;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (vkCreateImage(device, &info, nullptr, &t.handle) != VK_SUCCESS) return {};
        VkMemoryRequirements needs{};
        vkGetImageMemoryRequirements(device, t.handle, &needs);
        auto allocate = make<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = memoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(device, &allocate, nullptr, &t.memory) != VK_SUCCESS) return {};
        vkBindImageMemory(device, t.handle, t.memory, 0);
        auto view = make<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        view.image = t.handle;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = info.format;
        view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1};
        vkCreateImageView(device, &view, nullptr, &t.all);
        for (std::uint32_t level = 0; level < levels; ++level) {
            view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, 1, 0, 1};
            VkImageView one = nullptr;
            vkCreateImageView(device, &view, nullptr, &one);
            t.views.push_back(one);
        }
        return t;
    }
    void destroyTexture(Texture& t) {
        for (auto v : t.views)
            vkDestroyImageView(device, v, nullptr);
        if (t.all) vkDestroyImageView(device, t.all, nullptr);
        if (t.handle) vkDestroyImage(device, t.handle, nullptr);
        if (t.memory) vkFreeMemory(device, t.memory, nullptr);
        t = {};
    }
    void destroyExported(Exported& e) {
        if (e.handle) vkDestroyImage(device, e.handle, nullptr);
        if (e.memory) vkFreeMemory(device, e.memory, nullptr);
        e = {};
    }
    VkPipeline makePipeline(std::span<const std::uint32_t> code, std::uint32_t constant) {
        auto moduleInfo = make<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        moduleInfo.codeSize = code.size_bytes();
        moduleInfo.pCode = code.data();
        VkShaderModule shader = nullptr;
        if (vkCreateShaderModule(device, &moduleInfo, nullptr, &shader) != VK_SUCCESS) return nullptr;
        const VkSpecializationMapEntry entry{0, 0, 4};
        const VkSpecializationInfo special{1, &entry, 4, &constant};
        auto info = make<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
        info.stage = make<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
        info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        info.stage.module = shader;
        info.stage.pName = "main";
        info.stage.pSpecializationInfo = &special;
        info.layout = layout;
        VkPipeline pipeline = nullptr;
        vkCreateComputePipelines(device, nullptr, 1, &info, nullptr, &pipeline);
        vkDestroyShaderModule(device, shader, nullptr);
        return pipeline;
    }

    std::string start() {
#ifdef __APPLE__
        // MoltenVK, beside the program or from Homebrew; then the loader of an SDK.
        for (const char* path : {"@executable_path/../Frameworks/libMoltenVK.dylib", "@executable_path/../lib/libMoltenVK.dylib", "/opt/homebrew/lib/libMoltenVK.dylib",
                                 "/usr/local/lib/libMoltenVK.dylib", "libMoltenVK.dylib", "/usr/local/lib/libvulkan.1.dylib", "libvulkan.1.dylib"})
            if ((library = dlopen(path, RTLD_NOW | RTLD_LOCAL))) break;
        if (!library) return "MoltenVK is not installed (brew install molten-vk)";
#elif defined(_WIN32)
        library = LoadLibraryA("vulkan-1.dll");
        if (!library) return "the Vulkan loader (vulkan-1.dll) is not installed";
#else
        library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!library) return "the Vulkan loader (libvulkan.so.1) is not installed";
#endif
#ifdef _WIN32
        const auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(static_cast<HMODULE>(library), "vkGetInstanceProcAddr"));
#else
        const auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(library, "vkGetInstanceProcAddr"));
#endif
        const auto create = getProc ? reinterpret_cast<PFN_vkCreateInstance>(getProc(nullptr, "vkCreateInstance")) : nullptr;
        if (!create) return "the Vulkan loader cannot create an instance";
        auto application = make<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
        application.pApplicationName = "ScanForge";
        application.apiVersion = VK_API_VERSION_1_3;
        auto instanceInfo = make<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
        instanceInfo.pApplicationInfo = &application;
#ifdef __APPLE__
        // The loader hides a driver that is not entirely conformant from who does not ask for it; MoltenVK alone needs nothing.
        const char* const portable = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
        const auto enumerate = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(getProc(nullptr, "vkEnumerateInstanceExtensionProperties"));
        std::uint32_t offered = 0;
        if (enumerate) enumerate(nullptr, &offered, nullptr);
        std::vector<VkExtensionProperties> instanceExtensions(offered);
        if (enumerate) enumerate(nullptr, &offered, instanceExtensions.data());
        if (std::ranges::any_of(instanceExtensions, [&](const auto& e) { return std::string_view(e.extensionName) == portable; })) {
            instanceInfo.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
            instanceInfo.enabledExtensionCount = 1;
            instanceInfo.ppEnabledExtensionNames = &portable;
        }
#endif
#ifdef _WIN32
        const std::array windowExtensions{VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
        instanceInfo.enabledExtensionCount = static_cast<std::uint32_t>(windowExtensions.size());
        instanceInfo.ppEnabledExtensionNames = windowExtensions.data();
#endif
        if (create(&instanceInfo, nullptr, &instance) != VK_SUCCESS) return "there is no Vulkan 1.3 driver";
#define X(function) function = reinterpret_cast<PFN_##function>(getProc(instance, #function));
        SF_INSTANCE_FUNCTIONS(X)
#undef X
        std::uint32_t count = 0;
        vkEnumeratePhysicalDevices(instance, &count, nullptr);
        std::vector<VkPhysicalDevice> devices(count);
        vkEnumeratePhysicalDevices(instance, &count, devices.data());
        int best = -1;
        std::string lacking = "there is no Vulkan device";
        const char* chosen = std::getenv("SCANFORGE_GPU");
        for (const auto candidate : devices) {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);
            if (properties.apiVersion < VK_API_VERSION_1_3) continue;
            if (chosen && !std::string_view(properties.deviceName).contains(chosen)) continue;
            auto features12 = make<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
            auto features = make<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            features.pNext = &features12;
            vkGetPhysicalDeviceFeatures2(candidate, &features);
            if (!features12.bufferDeviceAddress || !features12.scalarBlockLayout) {
                lacking = std::format("{} lacks buffer addresses, which the rasteriser of points needs", properties.deviceName);
                continue;
            }
            std::uint32_t families = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, nullptr);
            std::vector<VkQueueFamilyProperties> queueFamilies(families);
            vkGetPhysicalDeviceQueueFamilyProperties(candidate, &families, queueFamilies.data());
            for (std::uint32_t f = 0; f < families; ++f) {
                if (!(queueFamilies[f].queueFlags & VK_QUEUE_COMPUTE_BIT) || queueFamilies[f].timestampValidBits == 0) continue;
                const int rank = properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
                if (rank > best) best = rank, physical = candidate, family = f, name = properties.deviceName, tick = properties.limits.timestampPeriod;
                break;
            }
        }
        if (!physical) return lacking;
        vkGetPhysicalDeviceMemoryProperties(physical, &memory);
        std::uint32_t extensionCount = 0;
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &extensionCount, nullptr);
        std::vector<VkExtensionProperties> available(extensionCount);
        vkEnumerateDeviceExtensionProperties(physical, nullptr, &extensionCount, available.data());
        const auto has = [&](std::string_view wanted) { return std::ranges::any_of(available, [&](const auto& e) { return wanted == e.extensionName; }); };
        std::vector<const char*> extensions;
        bool exports = true;
        for (const char* e : {"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf", "VK_EXT_image_drm_format_modifier"})
            exports = exports && has(e);
        if (exports) extensions = {"VK_KHR_external_memory_fd", "VK_EXT_external_memory_dma_buf", "VK_EXT_image_drm_format_modifier"};
        foreign = exports && has("VK_EXT_queue_family_foreign");
        if (foreign) extensions.push_back("VK_EXT_queue_family_foreign");
#ifdef __APPLE__
        for (const char* e : {VK_EXT_METAL_OBJECTS_EXTENSION_NAME, VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME})
            if (has(e)) extensions.push_back(e);
#endif
#ifdef _WIN32
        if (!has("VK_KHR_swapchain")) return "the card cannot present into a window";
        extensions.push_back("VK_KHR_swapchain");
#endif
        const float priority = 1;
        auto queueInfo = make<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
        queueInfo.queueFamilyIndex = family;
        queueInfo.queueCount = 1;
        queueInfo.pQueuePriorities = &priority;
        auto features12 = make<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
        features12.bufferDeviceAddress = features12.scalarBlockLayout = VK_TRUE;
        auto features = make<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
        features.pNext = &features12;
        auto deviceInfo = make<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        deviceInfo.pNext = &features;
        deviceInfo.queueCreateInfoCount = 1;
        deviceInfo.pQueueCreateInfos = &queueInfo;
        deviceInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
        deviceInfo.ppEnabledExtensionNames = extensions.data();
        if (vkCreateDevice(physical, &deviceInfo, nullptr, &device) != VK_SUCCESS) return "the Vulkan device could not be created";
#define X(function) function = reinterpret_cast<PFN_##function>(vkGetDeviceProcAddr(device, #function));
        SF_DEVICE_FUNCTIONS(X)
#undef X
        if (exports) vkGetMemoryFdKHR = reinterpret_cast<PFN_vkGetMemoryFdKHR>(vkGetDeviceProcAddr(device, "vkGetMemoryFdKHR"));
#ifdef __APPLE__
        if (has(VK_EXT_METAL_OBJECTS_EXTENSION_NAME)) vkExportMetalObjectsEXT = reinterpret_cast<PFN_vkExportMetalObjectsEXT>(vkGetDeviceProcAddr(device, "vkExportMetalObjectsEXT"));
#endif
#ifdef _WIN32
#define X(function) function = reinterpret_cast<PFN_##function>(getProc(instance, #function));
        SF_SURFACE_FUNCTIONS(X)
#undef X
        createSurface = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(getProc(instance, "vkCreateWin32SurfaceKHR"));
#define X(function) function = reinterpret_cast<PFN_##function>(vkGetDeviceProcAddr(device, #function));
        SF_SWAPCHAIN_FUNCTIONS(X)
#undef X
#endif
        vkGetDeviceQueue(device, family, 0, &queue);

        auto poolInfo = make<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = family;
        vkCreateCommandPool(device, &poolInfo, nullptr, &pool);
        auto commandInfo = make<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        commandInfo.commandPool = pool;
        commandInfo.commandBufferCount = 1;
        vkAllocateCommandBuffers(device, &commandInfo, &commands);
        const auto fenceInfo = make<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        vkCreateFence(device, &fenceInfo, nullptr, &fence);
#ifdef _WIN32
        vkCreateFence(device, &fenceInfo, nullptr, &window.acquired);
#endif
        auto queryInfo = make<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
        queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
        queryInfo.queryCount = 4;
        vkCreateQueryPool(device, &queryInfo, nullptr, &queries);
        auto samplerInfo = make<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
        samplerInfo.magFilter = samplerInfo.minFilter = VK_FILTER_LINEAR;
        samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        samplerInfo.addressModeU = samplerInfo.addressModeV = samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
        vkCreateSampler(device, &samplerInfo, nullptr, &sampler);
        std::array<VkDescriptorSetLayoutBinding, 4> bindings{};
        for (std::uint32_t b = 0; b < 4; ++b)
            bindings[b] = {b, b < 3 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
        auto setInfo = make<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
        setInfo.bindingCount = 4;
        setInfo.pBindings = bindings.data();
        vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &setLayout);
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
        auto layoutInfo = make<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &setLayout;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &range;
        vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout);
        const std::array sizes{VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 96}, VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 32}};
        auto descriptorInfo = make<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
        descriptorInfo.maxSets = 32;
        descriptorInfo.poolSizeCount = 2;
        descriptorInfo.pPoolSizes = sizes.data();
        vkCreateDescriptorPool(device, &descriptorInfo, nullptr, &descriptors);

        depthPass = makePipeline(shaders::points, 0);
        colourPass = makePipeline(shaders::points, 1);
        resolve = makePipeline(shaders::resolve, 0);
        accumulate = makePipeline(shaders::accumulate, 0);
        blur = makePipeline(shaders::blur, 0);
        compose = makePipeline(shaders::compose, 0);
        if (!depthPass || !colourPass || !resolve || !accumulate || !blur || !compose) return "the driver refused a shader";

        staging = makeBuffer(stagingBytes, true);
        frameBuffer = makeBuffer(64 << 10, true);
        listBuffer = makeBuffer(VkDeviceSize{12} << 20, true);
        palettes = makeBuffer((8 * 256 + 256) * 4, true);
        readback = makeBuffer(readbackSide * readbackSide * 4, true, true);
        if (!staging.mapped || !frameBuffer.mapped || !listBuffer.mapped || !palettes.mapped || !readback.mapped) return "the card has no memory left";
        // Half of the memory of the card at most, and never more than 12 GiB: other programs use it too.
        VkDeviceSize local = 0;
        for (std::uint32_t h = 0; h < memory.memoryHeapCount; ++h)
            if (memory.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) local = std::max(local, memory.memoryHeaps[h].size);
        mostBlocks = static_cast<std::uint32_t>(std::clamp<VkDeviceSize>(local / 2 / blockBytes, 2, 48));
        return {};
    }

    void destroy() {
        if (device) {
            vkDeviceWaitIdle(device);
#ifdef _WIN32
            dropWindow();
            if (window.acquired) vkDestroyFence(device, window.acquired, nullptr);
#endif
            dropSizes();
            for (auto& image : images)
                destroyExported(image);
            for (auto& b : blocks)
                destroyBuffer(b.buffer);
            for (auto* b : {&staging, &frameBuffer, &listBuffer, &palettes, &readback})
                destroyBuffer(*b);
            for (auto p : {depthPass, colourPass, resolve, accumulate, blur, compose})
                if (p) vkDestroyPipeline(device, p, nullptr);
            if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
            if (setLayout) vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
            if (descriptors) vkDestroyDescriptorPool(device, descriptors, nullptr);
            if (sampler) vkDestroySampler(device, sampler, nullptr);
            if (queries) vkDestroyQueryPool(device, queries, nullptr);
            if (fence) vkDestroyFence(device, fence, nullptr);
            if (pool) vkDestroyCommandPool(device, pool, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance) vkDestroyInstance(instance, nullptr);
        device = nullptr;
        instance = nullptr;
    }

    void drop(Targets& t) {
        destroyBuffer(t.depths);
        destroyBuffer(t.sums);
        for (auto* texture : {&t.hdr, &t.down, &t.up, &t.history[0], &t.history[1]})
            destroyTexture(*texture);
        if (last == &t) last = nullptr;
        t = {};
    }
    void dropSizes() {
        for (auto& t : targets)
            drop(t);
        destroyBuffer(pixels);
        width = height = 0;
    }
    std::expected<void, std::string> prepare(Targets& t, std::uint32_t w, std::uint32_t h) {
        if (t.width == w && t.height == h) return {};
        drop(t);
        const auto count = static_cast<VkDeviceSize>(w) * h;
        t.depths = makeBuffer(count * 4, false);
        t.sums = makeBuffer(count * 16, false);
        t.hdr = makeTexture(w, h, 1);
        t.history = {makeTexture(w, h, 1), makeTexture(w, h, 1)};
        t.down = makeTexture(std::max(1U, w / 2), std::max(1U, h / 2), blurLevels);
        t.up = makeTexture(std::max(1U, w / 2), std::max(1U, h / 2), blurLevels);
        if (!t.depths.handle || !t.sums.handle || !t.hdr.handle || !t.history[0].handle || !t.history[1].handle || !t.down.handle || !t.up.handle) {
            drop(t);
            return std::unexpected(std::format("the card has no memory for an image of {} x {}", w, h));
        }
        t.width = w;
        t.height = h;
        return {};
    }
    std::expected<void, std::string> resize(std::uint32_t w, std::uint32_t h) {
        if (w == width && h == height) return {};
        dropSizes();
        // Read by the processor when the window cannot take the image of the card.
        bool read = !format;
#ifdef _WIN32
        read = read && !window.surface;  // a swapchain takes them on the card
#endif
        pixels = makeBuffer(static_cast<VkDeviceSize>(w) * h * 4, read, read, !format);
        if (!pixels.handle) return std::unexpected(std::format("the card has no memory for an image of {} x {}", w, h));
        width = w;
        height = h;
        return {};
    }

    // ---- commands

    void barrier(VkPipelineStageFlags from, VkPipelineStageFlags to, VkAccessFlags wrote, VkAccessFlags reads) {
        auto b = make<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        b.srcAccessMask = wrote;
        b.dstAccessMask = reads;
        vkCmdPipelineBarrier(commands, from, to, 0, 1, &b, 0, nullptr, 0, nullptr);
    }
    void between() {
        barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    }
    void transition(VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags before, VkAccessFlags after, std::uint32_t source = VK_QUEUE_FAMILY_IGNORED, std::uint32_t target = VK_QUEUE_FAMILY_IGNORED) {
        auto b = make<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
        b.srcAccessMask = before;
        b.dstAccessMask = after;
        b.oldLayout = from;
        b.newLayout = to;
        b.srcQueueFamilyIndex = source;
        b.dstQueueFamilyIndex = target;
        b.image = image;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }
    void handOver(VkImage image) {
        transition(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_WRITE_BIT, 0, foreign ? family : VK_QUEUE_FAMILY_IGNORED,
                   foreign ? VK_QUEUE_FAMILY_FOREIGN_EXT : VK_QUEUE_FAMILY_IGNORED);
    }
    void begin() {
        vkResetCommandBuffer(commands, 0);
        auto info = make<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commands, &info);
    }
    bool submitAndWait() {
        vkEndCommandBuffer(commands);
        vkResetFences(device, 1, &fence);
        auto info = make<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        info.commandBufferCount = 1;
        info.pCommandBuffers = &commands;
        return vkQueueSubmit(queue, 1, &info, fence) == VK_SUCCESS && vkWaitForFences(device, 1, &fence, VK_TRUE, 10'000'000'000ULL) == VK_SUCCESS;
    }
    struct Push {
        std::uint64_t frame;
        std::uint32_t value, unused;
    };
    void bind(VkPipeline pipeline, std::uint32_t value, std::initializer_list<VkImageView> sources, VkImageView target) {
        VkDescriptorSet set = nullptr;
        auto allocate = make<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
        allocate.descriptorPool = descriptors;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &setLayout;
        vkAllocateDescriptorSets(device, &allocate, &set);
        std::array<VkDescriptorImageInfo, 4> infos{};
        std::array<VkWriteDescriptorSet, 4> writes{};
        std::uint32_t count = 0;
        const auto write = [&](std::uint32_t binding, VkImageView view) {
            infos[count] = {binding < 3 ? sampler : nullptr, view, VK_IMAGE_LAYOUT_GENERAL};
            writes[count] = make<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            writes[count].dstSet = set;
            writes[count].dstBinding = binding;
            writes[count].descriptorCount = 1;
            writes[count].descriptorType = binding < 3 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            writes[count].pImageInfo = &infos[count];
            ++count;
        };
        std::uint32_t binding = 0;
        for (const auto view : sources)
            write(binding++, view);
        if (target) write(3, target);
        if (count) vkUpdateDescriptorSets(device, count, writes.data(), 0, nullptr);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
        push(value);
    }
    void push(std::uint32_t value) {
        const Push constants{frameBuffer.address, value, 0};
        vkCmdPushConstants(commands, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
    }

    // ---- images for the window

    std::vector<std::pair<std::uint64_t, std::uint32_t>> modifiers() const {
        if (!vkGetMemoryFdKHR) return {};
        auto list = make<VkDrmFormatModifierPropertiesListEXT>(VK_STRUCTURE_TYPE_DRM_FORMAT_MODIFIER_PROPERTIES_LIST_EXT);
        auto properties = make<VkFormatProperties2>(VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2);
        properties.pNext = &list;
        vkGetPhysicalDeviceFormatProperties2(physical, VK_FORMAT_B8G8R8A8_UNORM, &properties);
        std::vector<VkDrmFormatModifierPropertiesEXT> entries(list.drmFormatModifierCount);
        list.pDrmFormatModifierProperties = entries.data();
        vkGetPhysicalDeviceFormatProperties2(physical, VK_FORMAT_B8G8R8A8_UNORM, &properties);
        std::vector<std::pair<std::uint64_t, std::uint32_t>> out;
        for (const auto& e : entries) {
            if (!(e.drmFormatModifierTilingFeatures & VK_FORMAT_FEATURE_TRANSFER_DST_BIT)) continue;
            auto modifier = make<VkPhysicalDeviceImageDrmFormatModifierInfoEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_DRM_FORMAT_MODIFIER_INFO_EXT);
            modifier.drmFormatModifier = e.drmFormatModifier;
            auto external = make<VkPhysicalDeviceExternalImageFormatInfo>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO);
            external.pNext = &modifier;
            external.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
            auto info = make<VkPhysicalDeviceImageFormatInfo2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2);
            info.pNext = &external;
            info.format = VK_FORMAT_B8G8R8A8_UNORM;
            info.type = VK_IMAGE_TYPE_2D;
            info.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
            info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            auto externalProperties = make<VkExternalImageFormatProperties>(VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES);
            auto image = make<VkImageFormatProperties2>(VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2);
            image.pNext = &externalProperties;
            if (vkGetPhysicalDeviceImageFormatProperties2(physical, &info, &image) == VK_SUCCESS &&
                (externalProperties.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT))
                out.emplace_back(e.drmFormatModifier, e.drmFormatModifierPlaneCount);
        }
        return out;
    }
    std::optional<Exported> makeExported(const PixelFormat& wanted, std::uint32_t w, std::uint32_t h) {
        std::uint32_t planes = 0;
        for (const auto& [modifier, count] : modifiers())
            if (modifier == wanted.modifier) planes = count;
        if (planes == 0 || planes > 4) return std::nullopt;
        Exported e;
        auto list = make<VkImageDrmFormatModifierListCreateInfoEXT>(VK_STRUCTURE_TYPE_IMAGE_DRM_FORMAT_MODIFIER_LIST_CREATE_INFO_EXT);
        list.drmFormatModifierCount = 1;
        list.pDrmFormatModifiers = &wanted.modifier;
        auto external = make<VkExternalMemoryImageCreateInfo>(VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO);
        external.pNext = &list;
        external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        auto info = make<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        info.pNext = &external;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_B8G8R8A8_UNORM;
        info.extent = {w, h, 1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_DRM_FORMAT_MODIFIER_EXT;
        info.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (vkCreateImage(device, &info, nullptr, &e.handle) != VK_SUCCESS) return std::nullopt;
        VkMemoryRequirements needs{};
        vkGetImageMemoryRequirements(device, e.handle, &needs);
        auto dedicated = make<VkMemoryDedicatedAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO);
        dedicated.image = e.handle;
        auto exported = make<VkExportMemoryAllocateInfo>(VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO);
        exported.pNext = &dedicated;
        exported.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        auto allocate = make<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        allocate.pNext = &exported;
        allocate.allocationSize = needs.size;
        allocate.memoryTypeIndex = memoryType(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        int fd = -1;
        auto get = make<VkMemoryGetFdInfoKHR>(VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR);
        get.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_DMA_BUF_BIT_EXT;
        const bool made = allocate.memoryTypeIndex != VK_MAX_MEMORY_TYPES && vkAllocateMemory(device, &allocate, nullptr, &e.memory) == VK_SUCCESS;
        get.memory = e.memory;
        if (!made || vkBindImageMemory(device, e.handle, e.memory, 0) != VK_SUCCESS || vkGetMemoryFdKHR(device, &get, &fd) != VK_SUCCESS || fd < 0) {
            destroyExported(e);
            return std::nullopt;
        }
        e.held = std::make_shared<Held>(fd);
        e.description = {.width = w, .height = h, .format = wanted, .planes = {}};
        for (std::uint32_t plane = 0; plane < planes; ++plane) {
            const VkImageSubresource where{static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_MEMORY_PLANE_0_BIT_EXT << plane), 0, 0};
            VkSubresourceLayout l{};
            vkGetImageSubresourceLayout(device, e.handle, &where, &l);
            e.description.planes.push_back({fd, static_cast<std::uint32_t>(l.offset), static_cast<std::uint32_t>(l.rowPitch)});
        }
        return e;
    }
    /// An image that the window does not read any more, of the size of the frame.
    Exported* freeImage() {
        for (int tries = 0; tries < 40; ++tries) {
            for (auto it = images.begin(); it != images.end();) {
                const bool idle = !it->held->inUse;
                if (idle && (it->description.width != width || it->description.height != height || it->description.format != *format)) {
                    destroyExported(*it);
                    it = images.erase(it);
                } else if (idle) return &*it;
                else ++it;
            }
            if (images.size() < mostImages) {
                auto made = makeExported(*format, width, height);
                if (!made) return nullptr;
                images.push_back(std::move(*made));
                return &images.back();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return nullptr;
    }
};

// ------------------------------------------------------------------------------------------------------------------------

Engine::Engine() : impl(std::make_unique<Impl>()) {}
Engine::~Engine() = default;
std::string Engine::start() { return impl->start(); }
std::string Engine::deviceName() const { return impl->name.substr(0, impl->name.find(" (")); }
std::uint64_t Engine::memoryBudget() const { return impl->mostBlocks * (blockBytes / sizeof(GpuPoint)); }
std::uint64_t Engine::memoryUsed() const {
    std::uint64_t bytes = 0;
    for (const auto& b : impl->blocks)
        bytes += static_cast<std::uint64_t>(b.used) * sizeof(GpuPoint);
    return bytes;
}
EngineTimes Engine::times() const { return impl->measured; }
void Engine::presentAs(std::optional<PixelFormat> format) { impl->format = format; }
void Engine::releaseWindow() {
#ifdef _WIN32
    impl->dropWindow();
#endif
}

std::vector<PixelFormat> Engine::exportableFormats(const std::vector<PixelFormat>& accepted) {
    std::vector<PixelFormat> out;
    const auto own = impl->modifiers();
    for (const bool linear : {false, true})                // tiled images first
        for (const std::uint32_t fourcc : {0x34325258U, 0x34325241U})  // XRGB first: the scene is opaque
            for (const auto& [modifier, planes] : own)
                if ((modifier == 0) == linear && std::ranges::find(accepted, PixelFormat{fourcc, modifier}) != accepted.end()) out.push_back({fourcc, modifier});
    return out;
}

std::expected<SharedImage, std::string> Engine::renderProbe(const PixelFormat& format, std::uint32_t& colour, std::function<void()>& released) {
    auto image = impl->makeExported(format, 64, 64);
    if (!image) return std::unexpected(std::string("an image could not be exported in this format"));
    impl->begin();
    impl->transition(image->handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    const VkClearColorValue value{{0x33 / 255.F, 0x66 / 255.F, 0xCC / 255.F, 1.F}};
    const VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    impl->vkCmdClearColorImage(impl->commands, image->handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &whole);
    impl->handOver(image->handle);
    if (!impl->submitAndWait()) return std::unexpected(std::string("the probe did not complete"));
    colour = 0xFF3366CC;
    released = [held = image->held] { held->inUse = false; };
    const auto description = image->description;
    const auto held = image->held;  // the descriptor keeps the memory until the window lets go
    impl->destroyExported(*image);
    static_cast<void>(held);
    return description;
}

std::optional<Slice> Engine::allocate(std::uint32_t points) {
    constexpr auto perBlock = static_cast<std::uint32_t>(blockBytes / sizeof(GpuPoint));
    if (points == 0 || points > perBlock) return std::nullopt;
    for (std::uint32_t b = 0;; ++b) {
        if (b == impl->blocks.size()) {
            if (b >= impl->mostBlocks) return std::nullopt;
            auto buffer = impl->makeBuffer(blockBytes, false);
            if (!buffer.handle) {
                impl->mostBlocks = b;  // the card is full: this is all there will be
                return std::nullopt;
            }
            impl->blocks.push_back({.buffer = buffer, .free = {{0, perBlock}}});
        }
        auto& block = impl->blocks[b];
        for (auto hole = block.free.begin(); hole != block.free.end(); ++hole) {
            if (hole->second < points) continue;
            const Slice slice{b, hole->first, points};
            if (hole->second > points) block.free.emplace(hole->first + points, hole->second - points);
            block.free.erase(hole);
            block.used += points;
            return slice;
        }
    }
}

void Engine::release(const Slice& slice) {
    if (slice.count == 0) return;
    auto& block = impl->blocks[slice.block];
    block.used -= slice.count;
    auto [it, inserted] = block.free.emplace(slice.first, slice.count);
    if (const auto next = std::next(it); next != block.free.end() && it->first + it->second == next->first) {
        it->second += next->second;
        block.free.erase(next);
    }
    if (it != block.free.begin())
        if (const auto before = std::prev(it); before->first + before->second == it->first) {
            before->second += it->second;
            block.free.erase(it);
        }
    std::erase_if(impl->copies, [&](const auto& c) { return c.slice.block == slice.block && c.slice.first == slice.first; });
}

bool Engine::upload(const Slice& slice, std::span<const GpuPoint> points) {
    const auto bytes = points.size_bytes();
    if (impl->staged + bytes > stagingBytes) return false;
    std::memcpy(impl->staging.mapped + impl->staged, points.data(), bytes);
    impl->copies.push_back({slice, impl->staged});
    impl->staged += bytes;
    return true;
}
std::uint64_t Engine::addressOf(const Slice& slice) const { return impl->blocks[slice.block].buffer.address + std::uint64_t{slice.first} * sizeof(GpuPoint); }
void Engine::setPalettes(std::span<const std::uint32_t> colours) { std::memcpy(impl->palettes.mapped, colours.data(), std::min<std::size_t>(colours.size_bytes(), impl->palettes.size)); }

std::expected<void, std::string> Engine::render(const View& view, const Look& look, std::span<const DrawNode> nodes, const Present& present) {
    auto& v = *impl;
    const auto w = static_cast<std::uint32_t>(view.width), h = static_cast<std::uint32_t>(view.height);
    if (w == 0 || h == 0) return {};
#ifdef _WIN32
    // Before resize(), which keeps the pixels on the card when a swapchain takes them from there.
    if (present.window)
        if (const auto ready = v.prepareWindow(present.window, w, h); !ready) return ready;
#endif
    if (const auto sized = v.resize(w, h); !sized) return sized;
    const bool reduced = look.resolution < 0.99;
    const auto iw = reduced ? std::max(16U, static_cast<std::uint32_t>(view.width * look.resolution)) : w, ih = reduced ? std::max(16U, static_cast<std::uint32_t>(view.height * look.resolution)) : h;
    auto& t = v.targets[reduced ? 1 : 0];
    if (const auto sized = v.prepare(t, iw, ih); !sized) return sized;
    const double focal = view.focal * ih / view.height;  // of the passes

    // ---- what the shaders read
    FrameData f;
    const auto project = [&](double jx, double jy) {
        Mat4f m;
        const double kx = 2 * view.focal / view.width, ky = -2 * view.focal / view.height;  // a part of the image, whatever its size
        const std::array axes{std::array{view.right.x, view.right.y, view.right.z}, std::array{view.up.x, view.up.y, view.up.z}, std::array{view.forward.x, view.forward.y, view.forward.z}};
        for (std::size_t c = 0; c < 3; ++c) {
            m.m[c * 4] = static_cast<float>(axes[0][c] * kx + axes[2][c] * jx * 2 / iw);
            m.m[c * 4 + 1] = static_cast<float>(axes[1][c] * ky + axes[2][c] * jy * 2 / ih);
            m.m[c * 4 + 2] = 0;
            m.m[c * 4 + 3] = static_cast<float>(axes[2][c]);
        }
        m.m[14] = 1;
        return m;
    };
    if (look.cut || !v.last) v.samples = 0;
    else if (v.last != &t) v.samples = std::min(v.samples, 4U);  // what the other size gathered is a start, no more
    else v.samples = look.still ? std::min(v.samples + 1, 64U) : std::min(v.samples, 8U);
    const auto halton = [](std::uint64_t i, unsigned base) {
        double r = 0, k = 1;
        for (; i > 0; i /= base)
            k /= base, r += k * static_cast<double>(i % base);
        return r - 0.5;
    };
    const auto turn = v.frames % 64 + 1;
    const double jx = halton(turn, 2), jy = halton(turn, 3);
    f.viewProj = project(jx, jy);
    f.steadyProj = project(0, 0);
    // The previous frame saw a point of this one from its own eye.
    f.previousProj = v.lastSteady;
    const auto moved = view.eye - v.lastEye;
    const std::array<double, 3> shift{moved.x, moved.y, moved.z};
    for (std::size_t row = 0; row < 4; ++row) {
        double s = static_cast<double>(v.lastSteady.m[12 + row]);
        for (std::size_t c = 0; c < 3; ++c)
            s += static_cast<double>(v.lastSteady.m[c * 4 + row]) * shift[c];
        f.previousProj.m[12 + row] = static_cast<float>(s);
    }
    const double tx = view.width * 0.5 / view.focal, ty = -view.height * 0.5 / view.focal;
    const auto column = [&](std::size_t c, const Vec3d& a, double k, float last) {
        f.toWorld.m[c * 4] = static_cast<float>(a.x * k);
        f.toWorld.m[c * 4 + 1] = static_cast<float>(a.y * k);
        f.toWorld.m[c * 4 + 2] = static_cast<float>(a.z * k);
        f.toWorld.m[c * 4 + 3] = last;
    };
    column(0, view.right, tx, 0);
    column(1, view.up, ty, 0);
    column(3, view.forward, 1, 1);
    const auto relative = [&](const Vec3d& p, double last) {
        const auto r = p - view.eye;
        return Vec4f{static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.z), static_cast<float>(last)};
    };
    f.skyTop = look.skyTop, f.skyHorizon = look.skyHorizon, f.skyGround = look.skyGround, f.accent = look.accent;
    f.size = {static_cast<float>(iw), static_cast<float>(ih)};
    f.shown = {static_cast<float>(w), static_cast<float>(h)};
    f.jitter = {static_cast<float>(-jx), static_cast<float>(-jy)};
    f.pointer = {static_cast<float>(look.pointerX), static_cast<float>(look.pointerY)};
    f.focal = static_cast<float>(focal);
    f.time = look.time;
    f.modeA = look.modeA, f.modeB = look.modeB;
    f.wave = relative(look.waveCentre, look.waveRadius);
    f.reveal = relative(look.revealCentre, look.revealRadius);
    f.waveWidth = static_cast<float>(look.waveWidth), f.revealWidth = static_cast<float>(look.revealWidth), f.revealLift = static_cast<float>(look.revealLift);
    f.scatter = static_cast<float>(look.scatter);
    f.elevationLow = static_cast<float>(look.elevationLow - view.eye.z), f.elevationHigh = static_cast<float>(look.elevationHigh - view.eye.z);
    f.sliceLow = static_cast<float>(look.sliceLow - view.eye.z), f.sliceHigh = static_cast<float>(look.sliceHigh - view.eye.z);
    f.intensityLow = static_cast<float>(look.intensityLow), f.intensityHigh = static_cast<float>(look.intensityHigh);
    f.gamma = look.gamma, f.saturation = look.saturation, f.pointScale = look.pointScale, f.shade = look.shade, f.fog = look.fog;
    f.history = v.samples == 0 ? -1.0F : look.still ? std::max(0.90F, 1.0F - 1.0F / static_cast<float>(v.samples + 1)) : 0.86F;
    if (look.still && v.samples > 34) f.history = std::max(f.history, 0.9705F);
    f.focusDistance = static_cast<float>(look.focusDistance), f.aperture = look.aperture, f.bloom = look.bloom, f.vignette = look.vignette;
    f.hover = relative(look.hover, look.hoverRadius);
    f.hoverPulse = look.hoverPulse;
    f.sceneScale = static_cast<float>(look.sceneScale);
    f.palette = look.palette;
    f.stars = look.stars ? 1 : 0;
    f.visible = look.visible;

    const auto mostNodes = std::min<std::size_t>(nodes.size(), 40'000);
    const std::size_t batchesAt = (mostNodes * sizeof(NodeData) + 255) / 256 * 256;
    const std::size_t mostBatches = (v.listBuffer.size - batchesAt - 64 * 1024) / sizeof(BatchData);
    std::size_t batchCount = 0;
    for (std::size_t i = 0; i < mostNodes; ++i) {
        const auto& n = nodes[i];
        const auto o = relative(n.origin, 0);
        const NodeData data{.origin = {o.x, o.y, o.z}, .spacing = static_cast<float>(n.spacing), .extent = {static_cast<float>(n.extent.x), static_cast<float>(n.extent.y), static_cast<float>(n.extent.z)},
                            .fade = n.fade, .points = n.address, .count = n.count, .finer = n.finer, .depth = n.depth, .flags = n.regular ? 1U : 0U};
        std::memcpy(v.listBuffer.mapped + i * sizeof(NodeData), &data, sizeof(data));
        for (std::uint32_t first = 0; first < n.count && batchCount < mostBatches; first += pointsPerBatch) {
            const BatchData batch{static_cast<std::uint32_t>(i), first, std::min(pointsPerBatch, n.count - first), 0};
            std::memcpy(v.listBuffer.mapped + batchesAt + batchCount++ * sizeof(BatchData), &batch, sizeof(batch));
        }
    }
    f.nodes = v.listBuffer.address;
    f.batches = v.listBuffer.address + batchesAt;
    f.glassCount = static_cast<std::uint32_t>(std::min<std::size_t>(look.glass.size(), 32));
    f.lineCount = static_cast<std::uint32_t>(std::min<std::size_t>(look.lines.size(), 128));
    if (f.glassCount) std::memcpy(v.frameBuffer.mapped + 4096, look.glass.data(), f.glassCount * sizeof(GlassPanel));
    if (f.lineCount) std::memcpy(v.frameBuffer.mapped + 8192, look.lines.data(), f.lineCount * sizeof(ScreenLine));
    f.glasses = v.frameBuffer.address + 4096;
    f.lines = v.frameBuffer.address + 8192;
    f.palettes = v.palettes.address;
    f.depths = t.depths.address, f.sums = t.sums.address, f.pixels = v.pixels.address, f.readback = v.readback.address;
    static_assert(sizeof(FrameData) < 4096 && offsetof(FrameData, nodes) % 8 == 0);
    std::memcpy(v.frameBuffer.mapped, &f, sizeof(f));

    Impl::Exported* target = nullptr;
    if (v.format && present.shared) {
        target = v.freeImage();
        if (!target) return std::unexpected(std::string("the window still holds every image"));
    }

    // ---- the passes
    v.vkResetDescriptorPool(v.device, v.descriptors, 0);
    v.begin();
    const auto c = v.commands;
    v.vkCmdResetQueryPool(c, v.queries, 0, 4);
    v.vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, v.queries, 0);
    if (t.fresh)
        for (auto* texture : {&t.hdr, &t.history[0], &t.history[1], &t.down, &t.up})
            v.transition(texture->handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT);
    for (const auto& copy : v.copies) {
        const VkBufferCopy region{copy.from, VkDeviceSize{copy.slice.first} * sizeof(GpuPoint), VkDeviceSize{copy.slice.count} * sizeof(GpuPoint)};
        v.vkCmdCopyBuffer(c, v.staging.handle, v.blocks[copy.slice.block].buffer.handle, 1, &region);
    }
    v.copies.clear();
    v.staged = 0;
    v.vkCmdFillBuffer(c, t.depths.handle, 0, VK_WHOLE_SIZE, ~0U);
    v.vkCmdFillBuffer(c, t.sums.handle, 0, VK_WHOLE_SIZE, 0);
    v.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
    for (const auto pass : {v.depthPass, v.colourPass}) {
        v.bind(pass, 0, {}, nullptr);
        constexpr std::size_t mostGroups = 65'535;
        for (std::size_t first = 0; first < batchCount; first += mostGroups) {
            v.push(static_cast<std::uint32_t>(first));
            v.vkCmdDispatch(c, static_cast<std::uint32_t>(std::min(mostGroups, batchCount - first)), 1, 1);
        }
        v.between();
    }
    v.vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, v.queries, 1);
    const auto tiles = [&](std::uint32_t pw, std::uint32_t ph) { v.vkCmdDispatch(c, (pw + 7) / 8, (ph + 7) / 8, 1); };
    v.bind(v.resolve, 0, {}, t.hdr.views[0]);
    tiles(iw, ih);
    v.between();
    const auto before_ = (v.last ? v.last->history[v.last->current] : t.history[t.current]).views[0];
    t.current ^= 1U;
    v.bind(v.accumulate, 0, {t.hdr.views[0], before_}, t.history[t.current].views[0]);
    tiles(iw, ih);
    v.between();
    const auto level = [&](std::uint32_t l) { return std::pair{std::max(1U, t.down.width >> l), std::max(1U, t.down.height >> l)}; };
    for (std::uint32_t l = 0; l < blurLevels; ++l) {
        v.bind(v.blur, l == 0 ? 0 : 1, {l == 0 ? t.history[t.current].views[0] : t.down.views[l - 1], t.down.views[l]}, t.down.views[l]);
        const auto [lw, lh] = level(l);
        tiles(lw, lh);
        v.between();
    }
    for (std::uint32_t l = blurLevels; l-- > 0;) {
        const bool last = l + 1 == blurLevels;
        v.bind(v.blur, 2, {t.down.views[l], last ? t.down.views[l] : t.up.views[l + 1]}, t.up.views[l]);
        const auto [lw, lh] = level(l);
        tiles(lw, lh);
        v.between();
    }
    v.bind(v.compose, 0, {t.history[t.current].views[0], t.up.all}, nullptr);
    tiles(w, h);
    if (target) {
        v.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        v.transition(target->handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {w, h, 1};
        v.vkCmdCopyBufferToImage(c, v.pixels.handle, target->handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        v.handOver(target->handle);
    }
    v.barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    v.vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, v.queries, 2);
    const auto before = std::chrono::steady_clock::now();
    if (!v.submitAndWait()) return std::unexpected(std::string("the card did not finish a frame: the device is lost"));
    v.measured.waitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
    std::array<std::uint64_t, 3> stamps{};
    if (v.vkGetQueryPoolResults(v.device, v.queries, 0, 3, sizeof(stamps), stamps.data(), 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        const auto since = [&](std::size_t i) { return stamps[i] > stamps[0] ? static_cast<double>(stamps[i] - stamps[0]) * static_cast<double>(v.tick) * 1e-6 : 0.0; };
        v.measured.pointsMs = since(1);
        v.measured.gpuMs = since(2);
        // Metal dates a whole command buffer, not its middle: the time waited is then the best that is known.
        if (v.measured.gpuMs <= 0) v.measured.gpuMs = v.measured.waitMs;
    }
    v.measured.samples = v.samples;
    t.fresh = false;
    v.last = &t;
    v.lastEye = view.eye;
    v.lastSteady = f.steadyProj;
    ++v.frames;

    if (target) {
        target->held->inUse = true;
        const auto held = target->held;
        const auto shown = present.shared(target->description, [held] { held->inUse = false; });
        if (!shown) {
            held->inUse = false;
            return shown;
        }
    } else if (present.metal && v.pixels.metal)
        return present.metal(w, h, v.pixels.metal);
#ifdef _WIN32
    else if (present.window)
        return v.showInWindow();
#endif
    else if (present.copied && v.pixels.mapped)
        return present.copied(w, h, v.pixels.mapped);
    return {};
}

std::optional<double> Engine::depthAtPointer() const {
    const auto* values = reinterpret_cast<const float*>(impl->readback.mapped);
    constexpr auto side = static_cast<int>(readbackSide);
    double best = 1e9;
    std::optional<double> depth;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            const auto d = static_cast<double>(values[y * side + x]);
            const double away = std::hypot(x - side / 2, y - side / 2);
            if (d > 0 && away < best - 0.5) best = away, depth = d;
        }
    return depth;
}

std::vector<std::uint8_t> Engine::readImage(std::uint32_t& width, std::uint32_t& height) {
    auto& v = *impl;
    width = v.width;
    height = v.height;
    const auto bytes = VkDeviceSize{v.width} * v.height * 4;
    if (bytes == 0) return {};
    if (v.pixels.mapped) return {v.pixels.mapped, v.pixels.mapped + bytes};
    auto host = v.makeBuffer(bytes, true, true);
    if (!host.mapped) return {};
    v.begin();
    const VkBufferCopy region{0, 0, bytes};
    v.vkCmdCopyBuffer(v.commands, v.pixels.handle, host.handle, 1, &region);
    v.barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT);
    std::vector<std::uint8_t> out;
    if (v.submitAndWait()) out.assign(host.mapped, host.mapped + bytes);
    v.destroyBuffer(host);
    return out;
}

}  // namespace scanforge::viewer
