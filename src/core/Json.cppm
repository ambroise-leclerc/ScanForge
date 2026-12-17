export module scanforge:json;

import std.compat;

export namespace scanforge::json {

/// A read-only JSON document, enough for ept.json, hierarchies, tilesets and glTF.
class Value {
   public:
    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;

    Value() = default;
    explicit Value(bool b) : data(b) {}
    explicit Value(double d) : data(d) {}
    explicit Value(std::string s) : data(std::move(s)) {}
    explicit Value(Array a) : data(std::move(a)) {}
    explicit Value(Object o) : data(std::move(o)) {}

    [[nodiscard]] bool isNull() const { return std::holds_alternative<std::nullptr_t>(data); }
    [[nodiscard]] bool isArray() const { return std::holds_alternative<Array>(data); }
    [[nodiscard]] bool isObject() const { return std::holds_alternative<Object>(data); }
    [[nodiscard]] bool isString() const { return std::holds_alternative<std::string>(data); }
    [[nodiscard]] bool isNumber() const { return std::holds_alternative<double>(data); }
    explicit operator bool() const { return !isNull(); }

    [[nodiscard]] double number(double fallback = 0) const {
        const auto* d = std::get_if<double>(&data);
        return d ? *d : fallback;
    }
    [[nodiscard]] std::int64_t integer(std::int64_t fallback = 0) const {
        const auto* d = std::get_if<double>(&data);
        return d && std::abs(*d) < 9.2e18 ? static_cast<std::int64_t>(*d) : fallback;
    }
    [[nodiscard]] bool boolean(bool fallback = false) const {
        const auto* b = std::get_if<bool>(&data);
        return b ? *b : fallback;
    }
    [[nodiscard]] const std::string& string() const {
        static const std::string none;
        const auto* s = std::get_if<std::string>(&data);
        return s ? *s : none;
    }
    [[nodiscard]] const Array& array() const {
        static const Array none;
        const auto* a = std::get_if<Array>(&data);
        return a ? *a : none;
    }
    [[nodiscard]] const Object& object() const {
        static const Object none;
        const auto* o = std::get_if<Object>(&data);
        return o ? *o : none;
    }
    /// Null when absent, so that lookups chain.
    [[nodiscard]] const Value& operator[](std::string_view key) const {
        static const Value none;
        for (const auto& [name, value] : object())
            if (name == key) return value;
        return none;
    }
    [[nodiscard]] const Value& operator[](std::size_t index) const {
        static const Value none;
        return index < array().size() ? array()[index] : none;
    }
    [[nodiscard]] std::vector<double> numbers() const {
        std::vector<double> out;
        for (const auto& v : array())
            out.push_back(v.number());
        return out;
    }

   private:
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> data{nullptr};
};

[[nodiscard]] std::expected<Value, std::string> parse(std::string_view text);
/// `text` between quotes, escaped.
[[nodiscard]] std::string quote(std::string_view text);

}  // namespace scanforge::json

namespace scanforge::json {

class Parser {
   public:
    explicit Parser(std::string_view t) : text(t) {}
    std::expected<Value, std::string> run() {
        Value v;
        if (!value(v, 0)) return std::unexpected(std::format("invalid JSON at byte {}", at));
        space();
        if (at != text.size()) return std::unexpected(std::format("unexpected data after the JSON document at byte {}", at));
        return v;
    }

   private:
    void space() {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\n' || text[at] == '\r' || text[at] == '\t'))
            ++at;
    }
    bool take(char c) {
        space();
        if (at < text.size() && text[at] == c) {
            ++at;
            return true;
        }
        return false;
    }
    bool word(std::string_view w) {
        if (!text.substr(at).starts_with(w)) return false;
        at += w.size();
        return true;
    }
    static void utf8(std::string& out, std::uint32_t c) {
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) (out += static_cast<char>(0xC0 | (c >> 6))) += static_cast<char>(0x80 | (c & 63));
        else if (c < 0x10000) ((out += static_cast<char>(0xE0 | (c >> 12))) += static_cast<char>(0x80 | ((c >> 6) & 63))) += static_cast<char>(0x80 | (c & 63));
        else (((out += static_cast<char>(0xF0 | (c >> 18))) += static_cast<char>(0x80 | ((c >> 12) & 63))) += static_cast<char>(0x80 | ((c >> 6) & 63))) += static_cast<char>(0x80 | (c & 63));
    }
    bool hex4(std::uint32_t& out) {
        if (at + 4 > text.size()) return false;
        const auto r = std::from_chars(text.data() + at, text.data() + at + 4, out, 16);
        at += 4;
        return r.ptr == text.data() + at;
    }
    bool string(std::string& out) {
        if (!take('"')) return false;
        while (at < text.size()) {
            const char c = text[at++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at >= text.size()) return false;
            switch (const char e = text[at++]) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    std::uint32_t c1 = 0, c2 = 0;
                    if (!hex4(c1)) return false;
                    if (c1 >= 0xD800 && c1 < 0xDC00) {
                        if (!word("\\u") || !hex4(c2) || c2 < 0xDC00 || c2 > 0xDFFF) return false;
                        c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                    }
                    utf8(out, c1);
                    break;
                }
                case '"': case '\\': case '/': out += e; break;
                default: return false;
            }
        }
        return false;
    }
    bool value(Value& out, int depth) {
        if (depth > 256) return false;
        space();
        if (at >= text.size()) return false;
        switch (text[at]) {
            case '{': {
                ++at;
                Value::Object o;
                if (!take('}')) {
                    do {
                        std::pair<std::string, Value> item;
                        space();
                        if (!string(item.first) || !take(':') || !value(item.second, depth + 1)) return false;
                        o.push_back(std::move(item));
                    } while (take(','));
                    if (!take('}')) return false;
                }
                out = Value(std::move(o));
                return true;
            }
            case '[': {
                ++at;
                Value::Array a;
                if (!take(']')) {
                    do {
                        a.emplace_back();
                        if (!value(a.back(), depth + 1)) return false;
                    } while (take(','));
                    if (!take(']')) return false;
                }
                out = Value(std::move(a));
                return true;
            }
            case '"': {
                std::string s;
                if (!string(s)) return false;
                out = Value(std::move(s));
                return true;
            }
            case 't': out = Value(true); return word("true");
            case 'f': out = Value(false); return word("false");
            case 'n': out = Value(); return word("null");
            default: {
                double d = 0;
                const auto r = std::from_chars(text.data() + at, text.data() + text.size(), d);
                if (r.ec != std::errc{}) return false;
                at = static_cast<std::size_t>(r.ptr - text.data());
                out = Value(d);
                return true;
            }
        }
    }

    std::string_view text;
    std::size_t at{0};
};

std::expected<Value, std::string> parse(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    return Parser(text).run();
}

std::string quote(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') (out += '\\') += c;
        else if (static_cast<unsigned char>(c) < 0x20) out += std::format("\\u{:04x}", static_cast<unsigned>(static_cast<unsigned char>(c)));
        else out += c;
    }
    return out += '"';
}

}  // namespace scanforge::json
