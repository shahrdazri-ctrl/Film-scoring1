#pragma once
#include "strata/patch.h"

#include <charconv>
#include <string>

namespace strata {

// A complete versioned snapshot. Parameter keys and normalized decimal
// values make the file locale independent and easy to diff. Only the UI or
// offline tools should use these helpers. No file IO on the audio thread.
inline std::string encodePatch(const Patch& patch, std::string_view name) {
    std::string result = "STRATA 2\nName=";
    const bool valid =
        !name.empty() && name.size() <= 128 &&
        std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32 || c == 127; });
    result += valid ? name : "Untitled";
    result += '\n';
    Patch p = patch;
    p.normalize();
    for (int i = 0; i < parameterCount; ++i) {
        char buf[48];
        auto out = std::to_chars(buf, buf + sizeof(buf), p.values[i], std::chars_format::general, 9);
        result += parameters[i].key;
        result += '=';
        result.append(buf, out.ptr);
        result += '\n';
    }
    return result;
}

inline bool decodePatch(std::string_view text, Patch& patch, std::string& name) {
    if (text.size() > 16384)
        return false;
    const auto line = [&] {
        const auto pos = text.find('\n');
        auto token = text.substr(0, pos);
        text.remove_prefix(pos == text.npos ? text.size() : pos + 1);
        if (token.ends_with('\r'))
            token.remove_suffix(1);
        return token;
    };
    const auto version = line();
    const int count = version == "STRATA 1" ? legacyCount : parameterCount;
    if (version != "STRATA 1" && version != "STRATA 2")
        return false;
    auto title = line();
    if (!title.starts_with("Name="))
        return false;
    title.remove_prefix(5);
    if (title.empty() || title.size() > 128 ||
        std::any_of(title.begin(), title.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        return false;
    Patch next;
    std::array<bool, parameterCount> found{};
    for (int n = 0; n < count; ++n) {
        const auto row = line();
        const auto sep = row.find('=');
        if (sep == row.npos)
            return false;
        const auto key = row.substr(0, sep);
        const auto value = row.substr(sep + 1);
        int i = 0;
        while (i < count && key != parameters[i].key)
            ++i;
        if (i == count || found[i])
            return false;
        float v = 0;
        const auto end = value.data() + value.size();
        auto parsed = std::from_chars(value.data(), end, v);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !(v >= 0 && v <= 1))
            return false;
        next.set(static_cast<Param>(i), v);
        found[i] = true;
    }
    if (!text.empty())
        return false;
    patch = next;
    name = title;
    return true;
}

} // namespace strata
