#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace minisearch::test {

// Decodes numerically, without ICU. Returns the first invalid sequence offset or npos.
inline std::size_t first_invalid_sequence(std::string_view text) {
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const auto lead = static_cast<unsigned char>(text[cursor]);
        std::size_t length = 1;
        std::uint32_t value = lead;
        std::uint32_t minimum = 0;
        if (lead >= 0x80) {
            if ((lead & 0xE0U) == 0xC0U) {
                length = 2;
                value = lead & 0x1FU;
                minimum = 0x80;
            } else if ((lead & 0xF0U) == 0xE0U) {
                length = 3;
                value = lead & 0x0FU;
                minimum = 0x800;
            } else if ((lead & 0xF8U) == 0xF0U) {
                length = 4;
                value = lead & 0x07U;
                minimum = 0x10000;
            } else {
                return cursor;
            }
        }
        if (length > text.size() - cursor) {
            return cursor;
        }
        for (std::size_t index = 1; index < length; ++index) {
            const auto byte = static_cast<unsigned char>(text[cursor + index]);
            if ((byte & 0xC0U) != 0x80U) {
                return cursor;
            }
            value = (value << 6U) | (byte & 0x3FU);
        }
        if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) {
            return cursor;
        }
        cursor += length;
    }
    return std::string_view::npos;
}

} // namespace minisearch::test
