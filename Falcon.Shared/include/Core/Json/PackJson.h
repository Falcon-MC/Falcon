#pragma once

#include "Core/Json/Json.h"

#include <memory>
#include <string>

namespace json {
    inline std::string stripComments(const std::string &source) {
        std::string result;
        result.reserve(source.size());
        bool inString = false;
        for (size_t i = 0; i < source.size(); ++i) {
            const char character = source[i];
            if (inString) {
                result.push_back(character);
                if (character == '\\' && i + 1 < source.size())
                    result.push_back(source[++i]);
                else if (character == '"')
                    inString = false;
                continue;
            }
            if (character == '"') {
                inString = true;
                result.push_back(character);
            } else if (character == '/' && i + 1 < source.size() && source[i + 1] == '/') {
                while (i < source.size() && source[i] != '\n' && source[i] != '\r')
                    ++i;
                result.push_back('\n');
            } else if (character == '/' && i + 1 < source.size() && source[i + 1] == '*') {
                i += 2;
                while (i + 1 < source.size() && !(source[i] == '*' && source[i + 1] == '/'))
                    ++i;
                if (i + 1 >= source.size())
                    return {};
                ++i;
                // a comment separates tokens, even between two digits
                result.push_back(' ');
            } else {
                result.push_back(character);
            }
        }
        return result;
    }

    // for the files of a pack only: the game reads // and /* */ comments in them
    inline std::unique_ptr<Value> parsePackFile(const std::string &source) {
        return parse(stripComments(source));
    }
}
