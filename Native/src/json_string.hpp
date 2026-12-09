#pragma once

#include <string>
#include <string_view>

inline std::string jsonString(std::string_view value)
{
    constexpr std::string_view hex = "0123456789abcdef";
    std::string encoded = "\"";
    for (const unsigned char ch : value) {
        if (ch == '"' || ch == '\\')
            encoded += '\\';
        if (ch < 32) {
            encoded += "\\u00";
            encoded += hex[ch >> 4];
            encoded += hex[ch & 15];
        } else {
            encoded += static_cast<char>(ch);
        }
    }
    encoded += '"';
    return encoded;
}
