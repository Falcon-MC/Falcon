#include "Server/Commands/BlockStatesArgument.h"

#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/BlockPaletteRegistry.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace {
    std::string trimAndUnquote(std::string value) {
        const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
        value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
        value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        return value;
    }

    bool tagsEqual(const Tag &left, const Tag &right) {
        if (left.getType() != right.getType())
            return false;
        switch (left.getType()) {
            case Tag::Type::Byte:
                return left.asByte() == right.asByte();
            case Tag::Type::Int:
                return left.asInt() == right.asInt();
            case Tag::Type::String:
                return left.asString() == right.asString();
            default:
                return false;
        }
    }

    bool isValidStateValue(const std::string &blockName, const std::string &key, const Tag &value) {
        const std::vector<Tag> *permutations = BlockPaletteRegistry::getInstance().getPermutations(blockName);
        if (permutations != nullptr) {
            for (const Tag &candidate: *permutations) {
                const Tag *field = candidate.get(key);
                if (field != nullptr && tagsEqual(*field, value))
                    return true;
            }
            return false;
        }
        const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(blockName);
        if (custom != nullptr) {
            for (const Tag &candidate: CustomContentRegistry::permutationsOf(*custom)) {
                const Tag *field = candidate.get(key);
                if (field != nullptr && tagsEqual(*field, value))
                    return true;
            }
            return false;
        }
        return true;
    }
}

bool BlockStatesArgument::isToken(const std::string &token) {
    return token.size() >= 2 && token.front() == '[' && token.back() == ']';
}

bool BlockStatesArgument::parse(const std::string &token, BlockState &block, Tag &specified) {
    if (!isToken(token))
        return false;

    const std::string body = token.substr(1, token.size() - 2);
    if (body.find_first_not_of(" \t\r\n") == std::string::npos)
        return true;

    Tag updated = block.mStates;
    size_t pos = 0;
    while (pos < body.size()) {
        const size_t comma = body.find(',', pos);
        const std::string entry = comma == std::string::npos ? body.substr(pos) : body.substr(pos, comma - pos);
        const size_t eq = entry.find('=');
        if (eq == std::string::npos)
            return false;

        const std::string key = trimAndUnquote(entry.substr(0, eq));
        const std::string rawValue = trimAndUnquote(entry.substr(eq + 1));
        const Tag *existing = updated.get(key);
        if (key.empty() || existing == nullptr)
            return false;

        Tag parsed;
        switch (existing->getType()) {
            case Tag::Type::Byte:
                if (rawValue == "true" || rawValue == "1")
                    parsed = Tag::ofByte(1);
                else if (rawValue == "false" || rawValue == "0")
                    parsed = Tag::ofByte(0);
                else
                    return false;
                break;
            case Tag::Type::Int: {
                char *end = nullptr;
                const long number = std::strtol(rawValue.c_str(), &end, 10);
                if (end == rawValue.c_str() || *end != '\0')
                    return false;
                parsed = Tag::ofInt((int32_t) number);
                break;
            }
            case Tag::Type::String:
                parsed = Tag::ofString(rawValue);
                break;
            default:
                return false;
        }

        if (!isValidStateValue(block.mName, key, parsed))
            return false;

        updated.put(key, parsed);
        specified.put(key, parsed);

        if (comma == std::string::npos)
            break;
        pos = comma + 1;
    }

    block = BlockState(block.mName, updated);
    return true;
}

bool BlockStatesArgument::matches(const BlockState &actual, const Tag &expected) {
    for (size_t index = 0; index < expected.getKeys().size(); ++index) {
        const Tag *field = actual.mStates.get(expected.getKeys()[index]);
        if (field == nullptr || !tagsEqual(*field, expected.getValues()[index]))
            return false;
    }
    return true;
}
