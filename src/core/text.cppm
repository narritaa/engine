export module core.text;

import std;

export template <typename Value>
using Result = std::expected<Value, std::string>;

export using Status = std::expected<void, std::string>;

export using KeyValueMap = std::unordered_map<std::string, std::string>;

export std::unexpected<std::string> fail(std::string message) {
    return std::unexpected(std::move(message));
}

export std::string trim(std::string_view text) {
    auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    auto last = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(first, last - first + 1));
}

export std::string to_lower(std::string text) {
    for (char& character : text) {
        if (character >= 'A' && character <= 'Z') character += 32;
    }
    return text;
}

export std::string to_upper(std::string text) {
    for (char& character : text) {
        if (character >= 'a' && character <= 'z') character -= 32;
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
Result<Number> parse_number(std::string_view text, std::string_view context) {
    std::string trimmed = trim(text);
    std::string_view slice = trimmed;
    if (slice.empty()) {
        return fail(std::format("Expected number ({})", context));
    }
    if (slice.front() == '+') {
        slice.remove_prefix(1);
        if (slice.empty() || slice.front() == '+' || slice.front() == '-') {
            return fail(std::format("Invalid number '{}' ({})", trimmed, context));
        }
    }

    Number value{};
    auto [end, code] = std::from_chars(slice.data(), slice.data() + slice.size(), value);
    if (code != std::errc{} || end != slice.data() + slice.size()) {
        return fail(std::format("Invalid number '{}' ({})", trimmed, context));
    }
    if constexpr (std::floating_point<Number>) {
        if (!std::isfinite(value)) {
            return fail(std::format("Non-finite number '{}' ({})", trimmed, context));
        }
    }
    return value;
}

export std::vector<std::string> split(std::string_view text, char delimiter) {
    std::vector<std::string> parts;
    std::string current;
    for (std::size_t index = 0; index < text.size(); ++index) {
        if (text[index] == '\\' && index + 1 < text.size() && text[index + 1] == delimiter) {
            current.push_back(delimiter);
            ++index;
        } else if (text[index] == delimiter) {
            parts.push_back(trim(current));
            current.clear();
        } else {
            current.push_back(text[index]);
        }
    }
    parts.push_back(trim(current));
    return parts;
}

std::vector<std::string> tokenize_key_values(std::string_view text) {
    std::vector<std::string> tokens;
    std::size_t index = 0;
    std::size_t length = text.size();

    while (index < length) {
        while (index < length && (text[index] == ' ' || text[index] == '\t' || text[index] == '\r' || text[index] == '\n')) {
            ++index;
        }
        if (index >= length) break;

        std::string token;
        bool in_quote = false;
        while (index < length) {
            char character = text[index];
            if (character == '\\' && in_quote && index + 1 < length && text[index + 1] == '"') {
                token.push_back('"');
                index += 2;
                continue;
            }
            if (character == '"') {
                in_quote = !in_quote;
                ++index;
                continue;
            }
            if (!in_quote && (character == ' ' || character == '\t' || character == '\r' || character == '\n')) {
                break;
            }
            token.push_back(character);
            ++index;
        }
        if (!token.empty()) tokens.push_back(std::move(token));
    }
    return tokens;
}

export KeyValueMap parse_key_values(std::string_view text) {
    KeyValueMap result;
    for (const auto& token : tokenize_key_values(text)) {
        if (auto equals = token.find('='); equals != std::string::npos && equals > 0) {
            result[to_lower(token.substr(0, equals))] = token.substr(equals + 1);
        }
    }
    return result;
}

export bool is_key_values(std::string_view text) {
    auto tokens = tokenize_key_values(text);
    if (tokens.empty()) return false;
    for (const auto& token : tokens) {
        auto equals = token.find('=');
        if (equals == std::string::npos || equals == 0) return false;
    }
    return true;
}

export std::string escape_concat(std::string_view text) {
    std::string output;
    output.reserve(text.size() + 8);
    for (char character : text) {
        if (character == '\'') output += "'\\''";
        else output.push_back(character);
    }
    return output;
}

export std::string escape_filter(std::string_view text) {
    std::string output;
    output.reserve(text.size() + 8);
    for (char character : text) {
        if (character == '\\' || character == ':' || character == '\'' ||
            character == '[' || character == ']' || character == ',' || character == ';') {
            output.push_back('\\');
        }
        output.push_back(character);
    }
    return output;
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