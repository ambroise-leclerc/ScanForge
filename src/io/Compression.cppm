export module scanforge:compression;

import std.compat;
import :bytes;

export namespace scanforge::io {

/// The zstd and brotli decoders of the system (libzstd.so.1, libbrotlidec.so.1), loaded the first time a cloud needs one.
[[nodiscard]] Result<Bytes> inflateZstd(std::span<const std::uint8_t> in, std::size_t mostBytes = std::size_t{1} << 30);
[[nodiscard]] Result<Bytes> inflateBrotli(std::span<const std::uint8_t> in, std::size_t mostBytes);

}  // namespace scanforge::io
