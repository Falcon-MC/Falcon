#include "Server/Commands/CommandArgument.h"

#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/Command.h"
#include "Server/Commands/CommandEnums.h"
#include "Server/Commands/CommandMap.h"
#include "World/Item/Item.h"
#include "World/Level/Block/BlockState.h"

#include <algorithm>
#include <cctype>
#include <charconv>

void CommandInput::sendSyntaxError() const {
    mCommand.sendSyntaxError(mSender, mFirst);
}

std::optional<int64_t> CommandInput::readInteger(int64_t min, int64_t max) const {
    const std::string &token = text();
    // from_chars takes no plus sign
    const char *begin = token.data() + (token.starts_with('+') ? 1 : 0);
    const char *end = token.data() + token.size();
    int64_t value = 0;
    const std::from_chars_result result = std::from_chars(begin, end, value);
    if (result.ec != std::errc() || result.ptr != end || value < min || value > max) {
        sendSyntaxError();
        return std::nullopt;
    }
    return value;
}

std::optional<float> CommandInput::readNumber() const {
    float value = 0.0f;
    if (!Command::parseCoordinate(text(), 0.0f, value)) {
        sendSyntaxError();
        return std::nullopt;
    }
    return value;
}

std::string CommandInput::restOfLine() const {
    const CommandMap::DispatchContext *context = CommandMap::currentDispatch();
    if (context != nullptr && context->mCommand == &mCommand && mFirst < context->mStarts.size())
        return context->mLine.substr(context->mStarts[mFirst]);
    return Command::joinArguments(mTokens, mFirst);
}

namespace {
    // the word of a list as the list writes it: the syntax takes it in any case, and minecraft:add for add
    std::string choice(std::string value) {
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char character) { return (char) std::tolower(character); });
        if (value.starts_with("minecraft:"))
            value.erase(0, 10);
        return value;
    }
}

std::vector<std::string> CommandArgument<bool>::values() {
    return {"true", "false"};
}

std::optional<bool> CommandArgument<bool>::read(const CommandInput &input) {
    return choice(input.text()) == "true";
}

std::optional<std::string> CommandArgument<std::string>::read(const CommandInput &input) {
    if (input.mParameter.mHasEnumData)
        return choice(input.text());
    if (input.mParameter.mType == CommandParamType::Message)
        return input.restOfLine();
    return input.text();
}

std::optional<std::vector<ServerPlayer *>>
CommandArgument<std::vector<ServerPlayer *>>::read(const CommandInput &input) {
    std::vector<ServerPlayer *> targets = input.mHandler.resolveTargets(input.mSender, input.text());
    if (targets.empty()) {
        input.mSender.sendTranslation("commands.generic.noTargetMatch", {});
        return std::nullopt;
    }
    return targets;
}

std::optional<Vector3i> CommandArgument<Vector3i>::read(const CommandInput &input) {
    Vector3i position;
    if (!Command::parseBlockPosition(input.mTokens, input.mFirst, input.mSender.getPosition(),
                                     input.mSender.getRotation(), position)) {
        input.sendSyntaxError();
        return std::nullopt;
    }
    return position;
}

std::vector<std::string> CommandArgument<Item>::values() {
    return CommandEnums::itemValues();
}

std::optional<Item> CommandArgument<Item>::read(const CommandInput &input) {
    Item item;
    if (!CommandEnums::parseItem(input.text(), item)) {
        input.mSender.sendTranslation("commands.give.item.notFound", {input.text()});
        return std::nullopt;
    }
    return item;
}

std::vector<std::string> CommandArgument<BlockState>::values() {
    return CommandEnums::blockValues();
}

std::optional<BlockState> CommandArgument<BlockState>::read(const CommandInput &input) {
    BlockState block;
    if (!CommandEnums::parseBlock(input.text(), block)) {
        input.mSender.sendTranslation("commands.setblock.notFound", {input.text()});
        return std::nullopt;
    }
    return block;
}
