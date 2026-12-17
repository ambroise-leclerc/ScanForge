module;
#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>
#define SCANFORGE_POSIX 1
#endif
module scanforge;

import std.compat;
import :bytes;

namespace fs = std::filesystem;

namespace scanforge::io {

namespace {
std::atomic<std::uint64_t> received{0}, fromCache{0};
std::atomic<std::uint32_t> active{0}, requests{0};

/// The few entry points of libcurl this needs. The library's C ABI has been stable since 2006 (libcurl.so.4).
struct Curl {
    using Handle = void*;
    int (*globalInit)(long){nullptr};
    Handle (*init)(){nullptr};
    void (*cleanup)(Handle){nullptr};
    void (*reset)(Handle){nullptr};
    int (*setopt)(Handle, int, ...){nullptr};
    int (*perform)(Handle){nullptr};
    int (*getinfo)(Handle, int, ...){nullptr};
    const char* (*strerror)(int){nullptr};
    std::string why{"HTTP is not supported on this platform"};

    static const Curl& get() {
        static const Curl instance;
        return instance;
    }
    [[nodiscard]] bool ready() const { return why.empty(); }

   private:
    Curl() {
#ifdef SCANFORGE_POSIX
        void* library = nullptr;
        for (const char* name : {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.4.dylib"})
            if ((library = dlopen(name, RTLD_NOW | RTLD_LOCAL))) break;
        if (!library) {
            why = "libcurl is not installed (libcurl.so.4): only local files can be opened";
            return;
        }
        const auto load = [&](auto& function, const char* name) { return (function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(dlsym(library, name))) != nullptr; };
        if (load(globalInit, "curl_global_init") && load(init, "curl_easy_init") && load(cleanup, "curl_easy_cleanup") && load(reset, "curl_easy_reset") &&
            load(setopt, "curl_easy_setopt") && load(perform, "curl_easy_perform") && load(getinfo, "curl_easy_getinfo") && load(strerror, "curl_easy_strerror") &&
            globalInit(3) == 0)
            why.clear();
        else
            why = "libcurl lacks a function ScanForge needs";
#endif
    }
};

enum : int { optWriteData = 10001, optUrl = 10002, optRange = 10007, optUserAgent = 10018, optProgressData = 10057, optAcceptEncoding = 10102,
             optTimeout = 13, optLowSpeedLimit = 19, optLowSpeedTime = 20, optNoProgress = 43, optFollow = 52, optConnectTimeout = 78, optNoSignal = 99,
             optWriteFunction = 20011, optProgressFunction = 20219, optProtocols = 10318, optRedirectProtocols = 10319, infoResponse = 0x200002 };

struct Transfer {
    Bytes body;
    const Cancellation* cancellation{nullptr};
};

/// One connection per thread, kept alive: the workers of the streamer fetch many small ranges from the same server.
struct Easy {
    Curl::Handle handle{Curl::get().ready() ? Curl::get().init() : nullptr};
    ~Easy() {
        if (handle) Curl::get().cleanup(handle);
    }
};

fs::path cacheDirectory() {
    static const fs::path directory = [] {
        fs::path base;
        if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) base = xdg;
        else if (const char* home = std::getenv("HOME"); home && *home) base = fs::path(home) / ".cache";
        else if (const char* local = std::getenv("LOCALAPPDATA"); local && *local) base = local;
        else return fs::path{};
        base /= "scanforge";
        std::error_code error;
        fs::create_directories(base, error);
        if (error) return fs::path{};
        // Least recently written first, once per process: the cache stays under 8 GiB.
        struct Entry { fs::path path; std::uintmax_t size; fs::file_time_type when; };
        std::vector<Entry> entries;
        std::uintmax_t total = 0;
        for (auto it = fs::recursive_directory_iterator(base, error); !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
            std::error_code ignored;
            if (!it->is_regular_file(ignored)) continue;
            entries.push_back({it->path(), it->file_size(ignored), it->last_write_time(ignored)});
            total += entries.back().size;
        }
        constexpr std::uintmax_t most = 8ULL << 30;
        if (total > most) {
            std::ranges::sort(entries, {}, &Entry::when);
            for (const auto& e : entries) {
                if (total <= most * 3 / 4) break;
                fs::remove(e.path, error);
                total -= e.size;
            }
        }
        return base;
    }();
    return directory;
}

std::uint64_t fnv(std::string_view text, std::uint64_t h) {
    for (const char c : text)
        h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3ULL;
    return h ^ (h >> 29);
}

fs::path cachePath(const std::string& url, const FetchOptions& options) {
    const auto directory = cacheDirectory();
    if (directory.empty()) return {};
    std::string key = url;
    if (options.range) key += std::format("#{}+{}", options.range->first, options.range->second);
    const auto a = fnv(key, 0xcbf29ce484222325ULL), b = fnv(key, 0x84222325cbf29ce4ULL);
    return directory / std::format("{:02x}", a & 255) / std::format("{:016x}{:016x}", a, b);
}

std::optional<Bytes> readLocal(const fs::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return std::nullopt;
    Bytes bytes(static_cast<std::size_t>(std::max<std::streamoff>(0, file.tellg())));
    file.seekg(0);
    if (!bytes.empty() && !file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) return std::nullopt;
    return bytes;
}

Result<Bytes> transfer(const std::string& url, const FetchOptions& options) {
    const auto& curl = Curl::get();
    if (!curl.ready()) return std::unexpected(curl.why);
    thread_local Easy easy;
    if (!easy.handle) return std::unexpected(std::string("libcurl could not start a transfer"));
    curl.reset(easy.handle);
    Transfer state{.body = {}, .cancellation = options.cancellation ? &*options.cancellation : nullptr};
    using Write = std::size_t (*)(char*, std::size_t, std::size_t, void*);
    using Progress = int (*)(void*, std::int64_t, std::int64_t, std::int64_t, std::int64_t);
    const Write write = [](char* data, std::size_t size, std::size_t count, void* to) -> std::size_t {
        auto& t = *static_cast<Transfer*>(to);
        const auto n = size * count;
        if (t.body.size() + n > (std::size_t{1} << 31)) return 0;
        t.body.insert(t.body.end(), data, data + n);
        received += n;
        return n;
    };
    const Progress progress = [](void* to, std::int64_t, std::int64_t, std::int64_t, std::int64_t) -> int {
        const auto* c = static_cast<Transfer*>(to)->cancellation;
        return c && c->cancelled() ? 1 : 0;
    };
    const auto h = easy.handle;
    curl.setopt(h, optUrl, url.c_str());
    curl.setopt(h, optProtocols, "http,https");
    curl.setopt(h, optRedirectProtocols, "http,https");
    curl.setopt(h, optWriteFunction, write);
    curl.setopt(h, optWriteData, &state);
    curl.setopt(h, optProgressFunction, progress);
    curl.setopt(h, optProgressData, &state);
    curl.setopt(h, optNoProgress, 0L);
    curl.setopt(h, optFollow, 1L);
    curl.setopt(h, optNoSignal, 1L);
    curl.setopt(h, optUserAgent, "ScanForge/2");
    curl.setopt(h, optConnectTimeout, 15L);
    curl.setopt(h, optTimeout, static_cast<long>(options.timeoutSeconds));
    curl.setopt(h, optLowSpeedLimit, 200L);
    curl.setopt(h, optLowSpeedTime, 20L);
    std::string range;
    if (options.range) {
        range = std::format("{}-{}", options.range->first, options.range->first + options.range->second - 1);
        curl.setopt(h, optRange, range.c_str());
    } else
        curl.setopt(h, optAcceptEncoding, "");
    ++active;
    ++requests;
    const int code = curl.perform(h);
    --active;
    if (code != 0) return std::unexpected(std::format("{}: {}", url, curl.strerror(code)));
    long status = 0;
    curl.getinfo(h, infoResponse, &status);
    if (status == 200 && options.range) {  // the server ignored the range: keep what was asked
        const auto [offset, length] = *options.range;
        if (offset >= state.body.size()) return std::unexpected(std::format("{}: the server does not answer range requests", url));
        state.body = Bytes(state.body.begin() + static_cast<std::ptrdiff_t>(offset),
                           state.body.begin() + static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(offset + length, state.body.size())));
    } else if (status != 200 && status != 206)
        return std::unexpected(std::format("{}: HTTP {}", url, status));
    return std::move(state.body);
}

class FileSource final : public ByteSource {
   public:
    explicit FileSource(const std::string& path) : name(path) {
#ifdef SCANFORGE_POSIX
        descriptor = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
#else
        file.open(path, std::ios::binary);
#endif
    }
    ~FileSource() override {
#ifdef SCANFORGE_POSIX
        if (descriptor >= 0) ::close(descriptor);
#endif
    }
    [[nodiscard]] bool good() const {
#ifdef SCANFORGE_POSIX
        return descriptor >= 0;
#else
        return file.good();
#endif
    }
    Result<Bytes> read(std::uint64_t offset, std::uint64_t length) override {
        if (length > (std::uint64_t{1} << 32)) return std::unexpected(std::format("{}: a block of {} bytes is not plausible", name, length));
        Bytes out(length);
#ifdef SCANFORGE_POSIX
        std::uint64_t done = 0;
        while (done < length) {
            const auto n = ::pread(descriptor, out.data() + done, length - done, static_cast<off_t>(offset + done));
            if (n <= 0) break;
            done += static_cast<std::uint64_t>(n);
        }
#else
        const std::scoped_lock lock{mutex};
        file.clear();
        file.seekg(static_cast<std::streamoff>(offset));
        file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(length));
        const auto done = static_cast<std::uint64_t>(std::max<std::streamsize>(0, file.gcount()));
#endif
        out.resize(done);
        return out;
    }

   private:
    std::string name;
#ifdef SCANFORGE_POSIX
    int descriptor{-1};
#else
    std::ifstream file;
    std::mutex mutex;
#endif
};

class HttpSource final : public ByteSource {
   public:
    HttpSource(std::string u, std::optional<Cancellation> c) : url(std::move(u)), cancellation(std::move(c)) {}
    Result<Bytes> read(std::uint64_t offset, std::uint64_t length) override {
        return fetch(url, {.range = std::pair{offset, length}, .cancellation = cancellation});
    }

   private:
    std::string url;
    std::optional<Cancellation> cancellation;
};

std::string localPath(std::string_view uri) {
    if (uri.starts_with("file://")) uri.remove_prefix(7);
    return std::string(uri);
}
}  // namespace

bool isRemote(std::string_view uri) noexcept { return uri.starts_with("http://") || uri.starts_with("https://"); }

std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string extensionOf(std::string_view uri) {
    if (isRemote(uri)) uri = uri.substr(0, uri.find_first_of("?#"));
    const auto slash = uri.find_last_of("/\\");
    const auto dot = uri.rfind('.');
    return dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash) ? std::string{} : lower(uri.substr(dot));
}

std::string resolve(std::string_view base, std::string_view relative) {
    if (isRemote(relative) || relative.starts_with("file://")) return std::string(relative);
    if (isRemote(base)) {
        const auto query = base.find_first_of("?#");
        const auto origin = base.find('/', base.find("://") + 3);
        if (relative.starts_with("/")) return std::string(base.substr(0, origin)) + std::string(relative);
        std::string path(base.substr(0, query));
        path.resize(path.rfind('/') + 1);
        while (relative.starts_with("./")) relative.remove_prefix(2);
        while (relative.starts_with("../")) {
            relative.remove_prefix(3);
            if (path.size() > 1)
                if (const auto up = path.rfind('/', path.size() - 2); up != std::string::npos && up >= origin) path.resize(up + 1);
        }
        return path + std::string(relative);
    }
    const fs::path r{std::string(relative.substr(0, relative.find('?')))};
    return r.is_absolute() ? r.string() : (fs::path(localPath(base)).parent_path() / r).lexically_normal().string();
}

NetworkStats networkStats() noexcept { return {received.load(), fromCache.load(), active.load(), requests.load()}; }

Result<Bytes> fetch(const std::string& url, const FetchOptions& options) {
    const auto path = options.cache ? cachePath(url, options) : fs::path{};
    if (!path.empty())
        if (auto cached = readLocal(path); cached && !cached->empty()) {
            fromCache += cached->size();
            return std::move(*cached);
        }
    Result<Bytes> answer;
    for (int attempt = 0;; ++attempt) {
        answer = transfer(url, options);
        if (answer || !Curl::get().ready()) break;
        const auto& why = answer.error();
        const auto cancelled = [&] { return options.cancellation && options.cancellation->cancelled(); };
        // A server that is asked too much says so (429) and answers later; what does not exist will not exist later.
        const bool busy = why.contains("HTTP 429") || why.contains("HTTP 503");
        if (cancelled() || (why.contains("HTTP 4") && !busy) || attempt == (busy ? 5 : 2)) break;
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds((busy ? 700 : 200) << attempt) + std::chrono::milliseconds(std::hash<std::thread::id>{}(std::this_thread::get_id()) % 400);
        while (!cancelled() && std::chrono::steady_clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (answer && !path.empty() && !answer->empty()) {
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        // Written aside, then renamed: two processes may share the cache.
        auto aside = path;
        aside += std::format(".{:x}", std::hash<std::thread::id>{}(std::this_thread::get_id()) ^ static_cast<std::size_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
        if (writeFile(aside, *answer)) fs::rename(aside, path, error);
        if (error) fs::remove(aside, error);
    }
    return answer;
}

Result<std::shared_ptr<ByteSource>> ByteSource::open(const std::string& uri, std::optional<Cancellation> cancellation) {
    if (isRemote(uri)) return std::make_shared<HttpSource>(uri, std::move(cancellation));
    auto file = std::make_shared<FileSource>(localPath(uri));
    if (!file->good()) return std::unexpected(std::format("{}: cannot be opened", uri));
    return file;
}

Result<Bytes> readAll(const std::string& uri, const FetchOptions& options) {
    if (isRemote(uri)) return fetch(uri, options);
    if (auto bytes = readLocal(localPath(uri))) return std::move(*bytes);
    return std::unexpected(std::format("{}: cannot be read", uri));
}

Result<void> writeFile(const fs::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file) return std::unexpected(std::format("{}: cannot be written", path.string()));
    return {};
}

}  // namespace scanforge::io
