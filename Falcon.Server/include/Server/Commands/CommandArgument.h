#pragma once

#include "Core/Math/Vector3i.h"
#include "Protocol/Types/CommandData.h"
#include "Server/Commands/CommandPattern.h"

#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

class BlockState;
class Command;
class CommandOrigin;
class Item;
class ServerNetworkHandler;
class ServerPlayer;

// what was typed for one parameter of a branch
struct CommandInput {
    ServerNetworkHandler &mHandler;
    CommandOrigin &mSender;
    const Command &mCommand;
    const CommandParamData &mParameter;
    // token 0 is the command name
    const std::vector<std::string> &mTokens;
    // past the last token for an optional parameter left out
    size_t mFirst;

    bool isGiven() const {
        return mFirst < mTokens.size();
    }

    const std::string &text() const {
        return mTokens[mFirst];
    }

    void sendSyntaxError() const;

    std::optional<int64_t> readInteger(int64_t min, int64_t max) const;

    // finite and within the reach of a float
    std::optional<float> readNumber() const;

    // from this parameter to the end of the line, quotes and spaces as typed
    std::string restOfLine() const;
};

// A type a branch function can take. NAME is what the text of the branch says; the client shows TYPE, or the list
// ENUM_NAME and values(); read answers the sender itself when it returns nothing. A new type is a new specialisation.
template<typename T>
struct CommandArgument;

template<std::signed_integral T>
struct CommandArgument<T> {
    static constexpr std::string_view NAME = "int";
    static constexpr CommandParamType TYPE = CommandParamType::Int;

    static std::optional<T> read(const CommandInput &input) {
        const std::optional<int64_t> value =
                input.readInteger(std::numeric_limits<T>::min(), std::numeric_limits<T>::max());
        return value.has_value() ? std::optional<T>((T) *value) : std::nullopt;
    }
};

template<std::floating_point T>
struct CommandArgument<T> {
    static constexpr std::string_view NAME = "float";
    static constexpr CommandParamType TYPE = CommandParamType::Float;

    static std::optional<T> read(const CommandInput &input) {
        const std::optional<float> value = input.readNumber();
        return value.has_value() ? std::optional<T>((T) *value) : std::nullopt;
    }
};

template<>
struct CommandArgument<bool> {
    static constexpr std::string_view NAME = "bool";
    static constexpr const char *ENUM_NAME = "Boolean";

    static std::vector<std::string> values();

    static std::optional<bool> read(const CommandInput &input);
};

// an int the command only takes between two bounds
template<int64_t Min, int64_t Max = INT64_MAX>
class Ranged {
public:
    explicit Ranged(int64_t value) : mValue(value) {}

    operator int64_t() const {
        return mValue;
    }

private:
    int64_t mValue;
};

template<int64_t Min, int64_t Max>
struct CommandArgument<Ranged<Min, Max>> {
    static constexpr std::string_view NAME = "int";
    static constexpr CommandParamType TYPE = CommandParamType::Int;

    static std::optional<Ranged<Min, Max>> read(const CommandInput &input) {
        const std::optional<int64_t> value = input.readInteger(Min, Max);
        return value.has_value() ? std::optional<Ranged<Min, Max>>(*value) : std::nullopt;
    }
};

// also the inline choices a|b|c, in lower case whatever was typed, and a message
template<>
struct CommandArgument<std::string> {
    static constexpr std::string_view NAME = "string";
    static constexpr CommandParamType TYPE = CommandParamType::String;

    static std::optional<std::string> read(const CommandInput &input);
};

// never empty: no match is an error of its own
template<>
struct CommandArgument<std::vector<ServerPlayer *>> {
    static constexpr std::string_view NAME = "target";
    static constexpr CommandParamType TYPE = CommandParamType::Target;

    static std::optional<std::vector<ServerPlayer *>> read(const CommandInput &input);
};

template<>
struct CommandArgument<Vector3i> {
    static constexpr std::string_view NAME = "block_pos";
    static constexpr CommandParamType TYPE = CommandParamType::BlockPosition;

    static std::optional<Vector3i> read(const CommandInput &input);
};

template<>
struct CommandArgument<Item> {
    static constexpr std::string_view NAME = "item";
    static constexpr const char *ENUM_NAME = "Item";

    static std::vector<std::string> values();

    static std::optional<Item> read(const CommandInput &input);
};

template<>
struct CommandArgument<BlockState> {
    static constexpr std::string_view NAME = "block";
    static constexpr const char *ENUM_NAME = "Block";

    static std::vector<std::string> values();

    static std::optional<BlockState> read(const CommandInput &input);
};

template<typename T>
struct CommandArgument<std::optional<T>> : CommandArgument<T> {
    static std::optional<std::optional<T>> read(const CommandInput &input) {
        if (!input.isGiven())
            return std::optional<std::optional<T>>(std::in_place, std::nullopt);
        std::optional<T> value = CommandArgument<T>::read(input);
        if (!value.has_value())
            return std::nullopt;
        return std::optional<std::optional<T>>(std::in_place, std::move(value));
    }
};
