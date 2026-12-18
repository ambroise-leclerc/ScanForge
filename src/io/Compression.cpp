module;
#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#define SCANFORGE_POSIX 1
#endif
module scanforge;

import std.compat;
import :compression;

namespace scanforge::io {

namespace {
template <typename Function>
Function symbol([[maybe_unused]] std::initializer_list<const char*> libraries, [[maybe_unused]] const char* name) {
#ifdef SCANFORGE_POSIX
    for (const char* library : libraries)
        if (void* handle = dlopen(library, RTLD_NOW | RTLD_LOCAL))
            if (void* found = dlsym(handle, name)) return reinterpret_cast<Function>(found);
#endif
    return nullptr;
}
// Homebrew is not where the system looks: both of its prefixes are named.
constexpr std::initializer_list<const char*> zstdNames{"libzstd.so.1", "libzstd.1.dylib", "/opt/homebrew/lib/libzstd.1.dylib", "/usr/local/lib/libzstd.1.dylib"};
constexpr std::initializer_list<const char*> brotliNames{"libbrotlidec.so.1", "libbrotlidec.1.dylib", "/opt/homebrew/lib/libbrotlidec.1.dylib", "/usr/local/lib/libbrotlidec.1.dylib"};
}  // namespace

Result<Bytes> inflateZstd(std::span<const std::uint8_t> in, std::size_t most) {
    using Size = unsigned long long (*)(const void*, std::size_t);
    using Run = std::size_t (*)(void*, std::size_t, const void*, std::size_t);
    static const auto size = symbol<Size>(zstdNames, "ZSTD_getFrameContentSize");
    static const auto run = symbol<Run>(zstdNames, "ZSTD_decompress");
    if (!size || !run) return std::unexpected(std::string("this cloud is compressed with zstd, and libzstd is not installed"));
    const auto bytes = size(in.data(), in.size());
    if (bytes > most) return std::unexpected(std::string("a zstd block without a plausible size"));
    Bytes out(bytes);
    if (run(out.data(), out.size(), in.data(), in.size()) != out.size()) return std::unexpected(std::string("a zstd block is damaged"));
    return out;
}

Result<Bytes> inflateBrotli(std::span<const std::uint8_t> in, std::size_t most) {
    using Run = int (*)(std::size_t, const std::uint8_t*, std::size_t*, std::uint8_t*);
    static const auto run = symbol<Run>(brotliNames, "BrotliDecoderDecompress");
    if (!run) return std::unexpected(std::string("this cloud is compressed with brotli, and libbrotlidec is not installed"));
    Bytes out(most);
    std::size_t size = out.size();
    if (run(in.size(), in.data(), &size, out.data()) != 1) return std::unexpected(std::string("a brotli block is damaged"));
    out.resize(size);
    return out;
}

}  // namespace scanforge::io
