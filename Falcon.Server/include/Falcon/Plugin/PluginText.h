#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace PluginText {
    inline bool isUtf8(std::string_view text) {
        std::size_t index = 0;
        while (index < text.size()) {
            const auto lead = (uint8_t) text[index];
            std::size_t length = 0;
            uint32_t codePoint = 0;
            if (lead < 0x80) {
                index++;
                continue;
            }
            if ((lead & 0xE0) == 0xC0) {
                length = 2;
                codePoint = lead & 0x1F;
            } else if ((lead & 0xF0) == 0xE0) {
                length = 3;
                codePoint = lead & 0x0F;
            } else if ((lead & 0xF8) == 0xF0) {
                length = 4;
                codePoint = lead & 0x07;
            } else {
                return false;
            }
            if (index + length > text.size())
                return false;
            for (std::size_t offset = 1; offset < length; offset++) {
                const auto next = (uint8_t) text[index + offset];
                if ((next & 0xC0) != 0x80)
                    return false;
                codePoint = (codePoint << 6) | (next & 0x3F);
            }
            const uint32_t minimum = length == 2 ? 0x80 : length == 3 ? 0x800 : 0x10000;
            if (codePoint < minimum || codePoint > 0x10FFFF || (codePoint >= 0xD800 && codePoint <= 0xDFFF))
                return false;
            index += length;
        }
        return true;
    }
}
