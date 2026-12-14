#include "json_lite.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace auction {
namespace {

std::string escape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char c : text) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c;
        }
    }
    return out;
}

std::string unescape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\' || i + 1 >= text.size()) {
            out += text[i];
            continue;
        }
        const char next = text[++i];
        switch (next) {
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case '\\': out += '\\'; break;
            case '"': out += '"'; break;
            default: out += next;
        }
    }
    return out;
}

}  // namespace

void Json::set_int(const std::string& key, long long value) {
    fields_[key] = std::to_string(value);
}

bool Json::has(const std::string& key) const {
    return fields_.find(key) != fields_.end();
}

std::string Json::get(const std::string& key, const std::string& fallback) const {
    const auto it = fields_.find(key);
    return it == fields_.end() ? fallback : it->second;
}

long long Json::get_int(const std::string& key, long long fallback) const {
    const auto it = fields_.find(key);
    if (it == fields_.end() || it->second.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const long long value = std::strtoll(it->second.c_str(), &end, 10);
    return (end && *end == '\0') ? value : fallback;
}

std::string Json::dump() const {
    std::string out = "{";
    bool first = true;
    for (const auto& item : fields_) {
        if (!first) {
            out += ",";
        }
        first = false;
        out += "\"" + escape(item.first) + "\":\"" + escape(item.second) + "\"";
    }
    out += "}";
    return out;
}

bool Json::parse(const std::string& line, Json& out) {
    out = Json();
    size_t i = 0;
    const size_t n = line.size();
    auto skip_space = [&]() {
        while (i < n && std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        }
    };
    auto read_string = [&](std::string& value) -> bool {
        skip_space();
        if (i >= n || line[i] != '"') {
            return false;
        }
        ++i;
        std::string raw;
        while (i < n) {
            const char c = line[i];
            if (c == '\\' && i + 1 < n) {
                raw += c;
                raw += line[i + 1];
                i += 2;
                continue;
            }
            if (c == '"') {
                ++i;
                value = unescape(raw);
                return true;
            }
            raw += c;
            ++i;
        }
        return false;
    };

    skip_space();
    if (i >= n || line[i] != '{') {
        return false;
    }
    ++i;

    while (true) {
        skip_space();
        if (i < n && line[i] == '}') {
            ++i;
            return true;
        }
        std::string key;
        std::string value;
        if (!read_string(key)) {
            return false;
        }
        skip_space();
        if (i >= n || line[i] != ':') {
            return false;
        }
        ++i;
        if (!read_string(value)) {
            return false;
        }
        out.fields_[key] = value;
        skip_space();
        if (i < n && line[i] == ',') {
            ++i;
            continue;
        }
        if (i < n && line[i] == '}') {
            ++i;
            return true;
        }
        return false;
    }
}

}  // namespace auction
