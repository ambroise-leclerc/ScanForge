export module scanforge:bytes;

import std.compat;

export namespace scanforge::io {

using Bytes = std::vector<std::uint8_t>;
template <typename T>
using Result = std::expected<T, std::string>;

/// Little-endian reads at an offset, as every format here stores its numbers. The caller checks the bounds.
template <typename T>
    requires std::is_trivially_copyable_v<T>
[[nodiscard]] T readAt(const std::uint8_t* from, std::size_t offset = 0) noexcept {
    T value;
    std::memcpy(&value, from + offset, sizeof(T));
    return value;
}
template <typename T>
    requires std::is_trivially_copyable_v<T>
void append(Bytes& to, const T& value) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&value);
    to.insert(to.end(), p, p + sizeof(T));
}
[[nodiscard]] inline std::string_view asText(const Bytes& b) noexcept { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

[[nodiscard]] bool isRemote(std::string_view uri) noexcept;
/// `relative` as seen from the document `base` (a URL or a path), query strings of the base dropped.
[[nodiscard]] std::string resolve(std::string_view base, std::string_view relative);
[[nodiscard]] std::string lower(std::string_view text);
/// Lower-case extension of a path or URL, without its query: ".laz"; compound ones are the caller's business.
[[nodiscard]] std::string extensionOf(std::string_view uri);

struct NetworkStats {
    std::uint64_t bytes{0};       ///< Received since the start of the process.
    std::uint64_t cachedBytes{0}; ///< Served by the disk cache instead.
    std::uint32_t active{0};      ///< Requests in flight.
    std::uint32_t requests{0};
};
[[nodiscard]] NetworkStats networkStats() noexcept;

/// Makes the requests in flight end early, when the cloud they were for is closed.
class Cancellation {
   public:
    void cancel() noexcept { flag->store(true); }
    [[nodiscard]] bool cancelled() const noexcept { return flag->load(std::memory_order_relaxed); }

   private:
    std::shared_ptr<std::atomic<bool>> flag = std::make_shared<std::atomic<bool>>(false);
};

struct FetchOptions {
    std::optional<std::pair<std::uint64_t, std::uint64_t>> range{};  ///< Offset and length.
    bool cache{true};                                                 ///< Keep the answer on disk.
    int timeoutSeconds{60};
    std::optional<Cancellation> cancellation{};
};
/// GET over HTTP(S), through libcurl loaded at run time, with a disk cache ($XDG_CACHE_HOME/scanforge, 8 GiB at most).
[[nodiscard]] Result<Bytes> fetch(const std::string& url, const FetchOptions& options = {});

/// Random access to a file or to a URL whose server answers range requests.
class ByteSource {
   public:
    virtual ~ByteSource() = default;
    [[nodiscard]] virtual Result<Bytes> read(std::uint64_t offset, std::uint64_t length) = 0;
    [[nodiscard]] static Result<std::shared_ptr<ByteSource>> open(const std::string& uri, std::optional<Cancellation> cancellation = {});
};

/// A whole file or URL.
[[nodiscard]] Result<Bytes> readAll(const std::string& uri, const FetchOptions& options = {});
[[nodiscard]] Result<void> writeFile(const std::filesystem::path& path, std::span<const std::uint8_t> bytes);

}  // namespace scanforge::io
