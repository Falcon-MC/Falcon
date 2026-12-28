#include "Server/Commands/FillCommand.h"

#include "Server/Commands/BlockStatesArgument.h"
#include "Server/Commands/CommandEnums.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Server/Commands/SetBlockCommand.h"
#include "World/Level/Block/Systems/LiquidPhysicsSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>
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
    if (next < arguments.size() && BlockStatesArgument::isToken(arguments[next])) {
        Tag ignored = Tag::ofCompound();
        if (!BlockStatesArgument::parse(arguments[next], state, ignored)) {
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
                if (!BlockStatesArgument::parse(arguments[next], filterBlock, replaceFilterStates)) {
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

    mHandler.loadColumnContents(*level, minimum, maximum);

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
                        && (current->mName != replaceFilter->mName || !BlockStatesArgument::matches(*current, replaceFilterStates)))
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
