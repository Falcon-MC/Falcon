#pragma once

#include <falcon/falcon_api.h>

#include <cstdint>
#include <optional>
#include <string>

// service values for a plugin that only takes texts
namespace PluginServiceText {
    // false for an unknown type or a null address: the other functions trust the value
    bool isValid(const FalconServiceValue &value);

    // a lone text as it is, nothing as an empty one, the rest as a JSON array; empty with an object in it
    std::optional<std::string> ofArguments(const FalconServiceValue *arguments, uint32_t count);

    // a text as it is, null as an empty one, the rest as JSON; empty for an object
    std::optional<std::string> ofAnswer(const FalconServiceValue &value);
}
