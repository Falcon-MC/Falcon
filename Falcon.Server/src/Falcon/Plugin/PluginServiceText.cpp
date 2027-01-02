#include "Falcon/Plugin/PluginServiceText.h"

#include "Core/Json/Json.h"

#include <cmath>
#include <locale>
#include <sstream>

namespace {
    std::string textOf(const void *data, uint32_t size) {
        return size == 0 ? std::string() : std::string(static_cast<const char *>(data), size);
    }

    std::string numberOf(double value, int precision) {
        // JSON has no NaN and no infinity
        if (!std::isfinite(value))
            return "null";
        std::ostringstream text;
        text.imbue(std::locale::classic());
        text.precision(precision);
        text << value;
        return text.str();
    }

    std::string jsonOf(uint8_t value) {
        return std::to_string(value);
    }

    std::string jsonOf(int32_t value) {
        return std::to_string(value);
    }

    std::string jsonOf(int64_t value) {
        return std::to_string(value);
    }

    std::string jsonOf(float value) {
        return numberOf(value, 9);
    }

    std::string jsonOf(double value) {
        return numberOf(value, 17);
    }

    std::string jsonOf(const FalconServiceText &value) {
        return json::quote(textOf(value.data, value.size));
    }

    template <typename T>
    std::string listOf(const FalconServiceValue &value) {
        const auto *elements = static_cast<const T *>(value.data);
        std::string text = "[";
        for (uint32_t index = 0; index < value.count; ++index) {
            if (index != 0)
                text += ',';
            text += jsonOf(elements[index]);
        }
        return text + "]";
    }

    std::optional<std::string> jsonOf(const FalconServiceValue &value) {
        switch (value.type) {
            case FALCON_SERVICE_VALUE_NULL:
                return "null";
            case FALCON_SERVICE_VALUE_BOOL:
                return value.integer != 0 ? "true" : "false";
            case FALCON_SERVICE_VALUE_INTEGER:
                return jsonOf(value.integer);
            case FALCON_SERVICE_VALUE_NUMBER:
                return jsonOf(value.number);
            case FALCON_SERVICE_VALUE_TEXT:
                return json::quote(textOf(value.data, value.count));
            case FALCON_SERVICE_VALUE_BYTES:
                return listOf<uint8_t>(value);
            case FALCON_SERVICE_VALUE_INTS:
                return listOf<int32_t>(value);
            case FALCON_SERVICE_VALUE_LONGS:
                return listOf<int64_t>(value);
            case FALCON_SERVICE_VALUE_FLOATS:
                return listOf<float>(value);
            case FALCON_SERVICE_VALUE_DOUBLES:
                return listOf<double>(value);
            case FALCON_SERVICE_VALUE_TEXTS:
                return listOf<FalconServiceText>(value);
            default:
                return std::nullopt;
        }
    }
}

bool PluginServiceText::isValid(const FalconServiceValue &value) {
    if (value.type < FALCON_SERVICE_VALUE_TEXT)
        return true;
    if (value.type > FALCON_SERVICE_VALUE_MUTABLE_OBJECT || (value.count != 0 && value.data == nullptr))
        return false;
    if (value.type != FALCON_SERVICE_VALUE_TEXTS)
        return true;

    const auto *texts = static_cast<const FalconServiceText *>(value.data);
    for (uint32_t index = 0; index < value.count; ++index) {
        if (texts[index].size != 0 && texts[index].data == nullptr)
            return false;
    }
    return true;
}

std::optional<std::string> PluginServiceText::ofArguments(const FalconServiceValue *arguments, uint32_t count) {
    if (count == 0)
        return std::string();
    if (count == 1 && arguments[0].type == FALCON_SERVICE_VALUE_TEXT)
        return textOf(arguments[0].data, arguments[0].count);

    std::string text = "[";
    for (uint32_t index = 0; index < count; ++index) {
        const std::optional<std::string> value = jsonOf(arguments[index]);
        if (!value)
            return std::nullopt;
        if (index != 0)
            text += ',';
        text += *value;
    }
    return text + "]";
}

std::optional<std::string> PluginServiceText::ofAnswer(const FalconServiceValue &value) {
    if (value.type == FALCON_SERVICE_VALUE_NULL)
        return std::string();
    if (value.type == FALCON_SERVICE_VALUE_TEXT)
        return textOf(value.data, value.count);
    return jsonOf(value);
}
