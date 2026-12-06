export module core.text;

import std;

export template <typename Value>
using result = std::expected<Value, std::string>;

export using status = std::expected<void, std::string>;
export using key_value_map = std::unordered_map<std::string, std::string>;

export std::unexpected<std::string> fail(std::string message) {
    return std::unexpected(std::move(message));
}

export template <typename... Args>
    requires (sizeof...(Args) > 0)
std::unexpected<std::string> fail(std::format_string<Args...> fmt, Args&&... args) {
    return std::unexpected(std::format(fmt, std::forward<Args>(args)...));
}

// --- Diagnostics (core emits structured messages; host decides formatting) ---

export enum class diag_level {
    info,
    ok,
    warn,
    error
};

export struct diag_message {
    diag_level level = diag_level::info;
    std::string text;
};

export using diag_sink = std::function<void(const diag_message&)>;

std::mutex diag_mutex;
diag_sink active_diag_sink;

export void set_diag_sink(diag_sink sink) {
    std::lock_guard lock(diag_mutex);
    active_diag_sink = std::move(sink);
}

export void emit(diag_level level, std::string text) {
    diag_sink sink;
    {
        std::lock_guard lock(diag_mutex);
        sink = active_diag_sink;
    }
    if (sink) sink(diag_message{level, std::move(text)});
}

export template <typename... Args>
    requires (sizeof...(Args) > 0)
void emit(diag_level level, std::format_string<Args...> fmt, Args&&... args) {
    emit(level, std::format(fmt, std::forward<Args>(args)...));
}

// --- Endian-safe binary helpers ---

export template <typename T>
    requires (std::integral<T> || std::floating_point<T>) && (!std::same_as<T, bool>)
T read_le(const void* source) noexcept {
    T value{};
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(&value, source, sizeof(T));
    } else if constexpr (std::integral<T>) {
        std::memcpy(&value, source, sizeof(T));
        value = std::byteswap(value);
    } else {
        using bits_t = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
        static_assert(sizeof(T) == 4 || sizeof(T) == 8);
        bits_t bits{};
        std::memcpy(&bits, source, sizeof(bits_t));
        value = std::bit_cast<T>(std::byteswap(bits));
    }
    return value;
}

export template <typename T>
    requires (std::integral<T> || std::floating_point<T>) && (!std::same_as<T, bool>)
void write_le(void* dest, T value) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(dest, &value, sizeof(T));
    } else if constexpr (std::integral<T>) {
        value = std::byteswap(value);
        std::memcpy(dest, &value, sizeof(T));
    } else {
        using bits_t = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
        static_assert(sizeof(T) == 4 || sizeof(T) == 8);
        bits_t bits = std::byteswap(std::bit_cast<bits_t>(value));
        std::memcpy(dest, &bits, sizeof(bits_t));
    }
}

// --- Text & parsing utilities ---

export std::string trim(std::string_view text) {
    auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    auto last = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(first, last - first + 1));
}

export std::string to_lower(std::string text) {
    for (char& ch : text) {
        if (ch >= 'A' && ch <= 'Z') ch += 32;
    }
    return text;
}

export std::string to_upper(std::string text) {
    for (char& ch : text) {
        if (ch >= 'a' && ch <= 'z') ch -= 32;
    }
    return text;
}

export std::string format_number(double value, int precision = 3) {
    return std::format("{:.{}f}", value, precision);
}

export std::string format_signed(double value, int precision = 1) {
    return std::format("{:+.{}f}", value, precision);
}

export template <typename Number>
    requires (std::integral<Number> || std::floating_point<Number>) && (!std::same_as<Number, bool>)
result<Number> parse_number(std::string_view text, std::string_view context) {
    std::string trimmed = trim(text);
    std::string_view slice = trimmed;
    if (slice.empty()) return fail("Expected number ({})", context);

    if (slice.front() == '+') {
        slice.remove_prefix(1);
        if (slice.empty() || slice.front() == '+' || slice.front() == '-') {
            return fail("Invalid number '{}' ({})", trimmed, context);
        }
    }

    Number value{};
    auto [end, code] = std::from_chars(slice.data(), slice.data() + slice.size(), value);
    if (code != std::errc{} || end != slice.data() + slice.size()) {
        return fail("Invalid number '{}' ({})", trimmed, context);
    }
    if constexpr (std::floating_point<Number>) {
        if (!std::isfinite(value)) return fail("Non-finite number '{}' ({})", trimmed, context);
    }
    return value;
}

export result<bool> parse_bool(std::string_view value, std::string_view context) {
    std::string low = to_lower(trim(value));
    if (low == "1" || low == "true" || low == "yes" || low == "on") return true;
    if (low == "0" || low == "false" || low == "no" || low == "off") return false;
    return fail("Invalid boolean '{}' ({})", value, context);
}

export std::vector<std::string> split(std::string_view text, char delimiter) {
    std::vector<std::string> parts;
    std::string current;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == delimiter) {
            current.push_back(delimiter);
            ++i;
        } else if (text[i] == delimiter) {
            parts.push_back(trim(current));
            current.clear();
        } else {
            current.push_back(text[i]);
        }
    }
    parts.push_back(trim(current));
    return parts;
}

export std::vector<std::string> tokenize_key_values(std::string_view text) {
    std::vector<std::string> tokens;
    std::size_t i = 0;
    std::size_t length = text.size();

    while (i < length) {
        while (i < length && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n')) {
            ++i;
        }
        if (i >= length) break;

        std::string token;
        bool in_quote = false;
        while (i < length) {
            char ch = text[i];
            if (ch == '\\' && in_quote && i + 1 < length && text[i + 1] == '"') {
                token.push_back('"');
                i += 2;
                continue;
            }
            if (ch == '"') {
                in_quote = !in_quote;
                ++i;
                continue;
            }
            if (!in_quote && (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')) {
                break;
            }
            token.push_back(ch);
            ++i;
        }
        if (!token.empty()) tokens.push_back(std::move(token));
    }
    return tokens;
}

export key_value_map parse_key_values(std::string_view text) {
    key_value_map out;
    for (const auto& token : tokenize_key_values(text)) {
        if (auto eq = token.find('='); eq != std::string::npos && eq > 0) {
            out[to_lower(token.substr(0, eq))] = token.substr(eq + 1);
        }
    }
    return out;
}

export result<key_value_map> parse_key_values_strict(std::string_view text,
                                                     std::string_view context,
                                                     std::initializer_list<std::string_view> allowed = {}) {
    key_value_map out;
    for (const auto& token : tokenize_key_values(text)) {
        auto eq = token.find('=');
        if (eq == std::string::npos || eq == 0) {
            return fail("{}: invalid option '{}' (expected key=value)", context, token);
        }
        std::string key = to_lower(token.substr(0, eq));
        if (allowed.size() > 0 && std::ranges::find(allowed, std::string_view(key)) == allowed.end()) {
            return fail("{}: unknown option '{}'", context, key);
        }
        out[std::move(key)] = token.substr(eq + 1);
    }
    return out;
}

export bool is_key_values(std::string_view text,
                          std::initializer_list<std::string_view> allowed = {}) {
    auto tokens = tokenize_key_values(text);
    if (tokens.empty()) return false;
    for (const auto& token : tokens) {
        auto eq = token.find('=');
        if (eq == std::string::npos || eq == 0) return false;
        if (allowed.size() > 0) {
            std::string key = to_lower(token.substr(0, eq));
            if (std::ranges::find(allowed, std::string_view(key)) == allowed.end()) return false;
        }
    }
    return true;
}

export std::string escape_concat(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char ch : text) {
        if (ch == '\'') out += "'\\''";
        else out.push_back(ch);
    }
    return out;
}

export std::string escape_filter(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char ch : text) {
        if (ch == '\\' || ch == ':' || ch == '\'' ||
            ch == '[' || ch == ']' || ch == ',' || ch == ';') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
    return out;
}

export std::string hash12(std::string_view text) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char byte : text) {
        hash ^= byte;
        hash *= 1099511628211ULL;
    }
    return std::format("{:016x}", hash).substr(0, 12);
}

export int even_size(int value) {
    return std::max(16, ((value + 1) / 2) * 2);
}
