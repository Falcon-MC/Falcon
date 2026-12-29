#include "Server/Commands/FillCommand.h"

#include "Server/Commands/CommandEnums.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Server/Commands/SetBlockCommand.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/Systems/LiquidPhysicsSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
    const std::vector<std::string> MODES = {"replace", "destroy", "keep", "hollow", "outline"};

    bool isShell(const Vector3i &position, const Vector3i &minimum, const Vector3i &maximum) {
        return position.x == minimum.x || position.x == maximum.x || position.y == minimum.y || position.y == maximum.y
               || position.z == minimum.z || position.z == maximum.z;
    }

    bool isBlockStatesToken(const std::string &token) {
        return token.size() >= 2 && token.front() == '[' && token.back() == ']';
    }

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

    bool parseBlockStates(const std::string &token, BlockState &block, Tag &specified) {
        if (!isBlockStatesToken(token))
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

    bool matchesStates(const BlockState &actual, const Tag &expected) {
        for (size_t index = 0; index < expected.getKeys().size(); ++index) {
            const Tag *field = actual.mStates.get(expected.getKeys()[index]);
            if (field == nullptr || !tagsEqual(*field, expected.getValues()[index]))
                return false;
        }
        return true;
    }
}

FillCommand::FillCommand(ServerNetworkHandler &handler)
        : Command("fill", "commands.fill.description",
                  "/fill <x1> <y1> <z1> <x2> <y2> <z2> <block> [replace|destroy|keep|hollow|outline]"),
          mHandler(handler) {}

std::vector<CommandOverloadData> FillCommand::getOverloads() const {
    CommandParamData from;
    from.mName = "from";
    from.mHasType = true;
    from.mType = CommandParamType::BlockPosition;

    CommandParamData to;
    to.mName = "to";
    to.mHasType = true;
    to.mType = CommandParamType::BlockPosition;

    const CommandParamData block = makeEnumParameter("block", "Block", CommandEnums::blockValues());
    const CommandParamData blockStates = makeTypedParameter("blockStates", CommandParamType::BlockStates);
    const CommandParamData replaceKeyword = makeEnumParameter("oldBlockHandling", "FillModeReplace", {"replace"});
    const CommandParamData replaceBlock = makeEnumParameter("replaceTileName", "Block", CommandEnums::blockValues());
    const CommandParamData replaceStates = makeTypedParameter("replaceBlockStates", CommandParamType::BlockStates, true);

    CommandParamData mode;
    mode.mName = "mode";
    mode.mOptional = true;
    mode.mHasEnumData = true;
    mode.mEnumData.mName = "FillMode";
    mode.mEnumData.mValues = MODES;

    CommandOverloadData plain;
    plain.mParameters = {from, to, block, mode};

    CommandOverloadData withStates;
    withStates.mParameters = {from, to, block, blockStates, mode};

    CommandOverloadData replacePlain;
    replacePlain.mParameters = {from, to, block, replaceKeyword, replaceBlock, replaceStates};

    CommandOverloadData replaceWithStates;
    replaceWithStates.mParameters = {from, to, block, blockStates, replaceKeyword, replaceBlock, replaceStates};

    return {plain, withStates, replacePlain, replaceWithStates};
}

bool FillCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.size() < 7) {
        sendUsageError(sender);
        return false;
    }

    Level *level = sender.getLevel();
    if (level == nullptr) {
        sender.sendTranslation("commands.generic.targetNotPlayer", {});
        return false;
    }

    const Vector3f origin = sender.getPosition();
    const Vector3f rotation = sender.getRotation();

    Vector3i from;
    Vector3i to;
    if (!parseBlockPosition(arguments, 0, origin, rotation, from)
        || !parseBlockPosition(arguments, 3, origin, rotation, to)) {
        sendUsageError(sender);
        return false;
    }

    BlockState state;
    if (!CommandEnums::parseBlock(arguments[6], state)) {
        sender.sendTranslation("commands.setblock.notFound", {arguments[6]});
        return false;
    }

    size_t next = 7;
    if (next < arguments.size() && isBlockStatesToken(arguments[next])) {
        Tag ignored = Tag::ofCompound();
        if (!parseBlockStates(arguments[next], state, ignored)) {
            sendUsageError(sender);
            return false;
        }
        ++next;
    }

    std::string mode = "replace";
    std::optional<BlockState> replaceFilter;
    Tag replaceFilterStates = Tag::ofCompound();
    if (next < arguments.size()) {
        mode = arguments[next++];
        if (std::find(MODES.begin(), MODES.end(), mode) == MODES.end()) {
            sendUsageError(sender);
            return false;
        }
        if (mode == "replace" && next < arguments.size()) {
            BlockState filterBlock;
            if (!CommandEnums::parseBlock(arguments[next], filterBlock)) {
                sender.sendTranslation("commands.setblock.notFound", {arguments[next]});
                return false;
            }
            ++next;
            if (next < arguments.size()) {
                if (!parseBlockStates(arguments[next], filterBlock, replaceFilterStates)) {
                    sendUsageError(sender);
                    return false;
                }
                ++next;
            }
            replaceFilter = std::move(filterBlock);
        }
    }
    if (next != arguments.size()) {
        sendUsageError(sender);
        return false;
    }

    const Vector3i minimum(std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z));
    const Vector3i maximum(std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z));

    if (minimum.y < level->getMinY() || maximum.y > level->getMaxY()) {
        sender.sendTranslation("commands.fill.outOfWorld", {});
        return false;
    }

    const int64_t width = (int64_t) maximum.x - minimum.x + 1;
    const int64_t height = (int64_t) maximum.y - minimum.y + 1;
    const int64_t depth = (int64_t) maximum.z - minimum.z + 1;
    const int64_t volume = width * height * depth;

    if (volume > MAX_BLOCKS) {
        sender.sendTranslation("commands.fill.tooManyBlocks", {std::to_string(volume), std::to_string(MAX_BLOCKS)});
        return false;
    }

    const BlockState air("minecraft:air");
    const std::string placementMode = mode == "destroy" ? "destroy" : (mode == "keep" ? "keep" : "replace");

    // every block first, then the neighbours of each in placing order; a block that ticks at
    // random gets a tick one later, so still lava starts flowing at once
    std::vector<std::pair<Vector3i, bool>> placed;
    LiquidPhysicsSystem &liquids = level->getLiquidPhysics();
    {
        const LiquidPhysicsSystem::QuietWrites quiet(liquids);
        for (int32_t x = minimum.x; x <= maximum.x; ++x) {
            for (int32_t y = minimum.y; y <= maximum.y; ++y) {
                for (int32_t z = minimum.z; z <= maximum.z; ++z) {
                    const Vector3i position(x, y, z);
                    const bool shell = isShell(position, minimum, maximum);

                    if (mode == "outline" && !shell)
                        continue;

                    const BlockState &target = mode == "hollow" && !shell ? air : state;
                    // an unchanged block neither counts nor updates its neighbours; peek: a chunk not loaded
                    // is not placed into, and reading it would load or generate it
                    const BlockState *current = level->peekBlockPtr(x, y, z);
                    if (current == nullptr || *current == target)
                        continue;
                    if (replaceFilter.has_value()
                        && (current->mName != replaceFilter->mName || !matchesStates(*current, replaceFilterStates)))
                        continue;
                    const Block *block = VanillaBlocks::fromIdentifier(target.mName);
                    const bool randomTick = block != nullptr && block->hasRandomTick();

                    if (SetBlockCommand::placeBlock(mHandler, *level, position, target, placementMode, false))
                        placed.emplace_back(position, randomTick);
                }
            }
        }
    }
    for (const std::pair<Vector3i, bool> &entry: placed) {
        liquids.updateNeighbours(entry.first);
        level->updateAround(entry.first);
        if (entry.second)
            level->scheduleFluidTick(entry.first, 1);
    }

    // the game fails with its usual count: "0 blocks filled"
    if (placed.empty()) {
        sender.sendTranslation("commands.fill.success", {"0"});
        return false;
    }

    sender.sendTranslation("commands.fill.success", {std::to_string(placed.size())});
    return true;
}
