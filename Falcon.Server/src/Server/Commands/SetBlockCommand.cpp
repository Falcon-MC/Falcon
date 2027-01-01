#include "Server/Commands/SetBlockCommand.h"

#include "Server/Commands/BlockStatesArgument.h"
#include "Server/Commands/CommandEnums.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/DoorOrientationBlock.h"
#include "World/Level/Block/DoubleBlock.h"
#include "World/Level/Block/VanillaBlocks.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace {
    const std::vector<std::string> MODES = {"replace", "destroy", "keep"};
}

SetBlockCommand::SetBlockCommand(ServerNetworkHandler &handler)
        : Command("setblock", "commands.setblock.description", "/setblock <x> <y> <z> <block> [blockStates] [replace|destroy|keep]"),
          mHandler(handler) {}

std::vector<CommandOverloadData> SetBlockCommand::getOverloads() const {
    CommandParamData position;
    position.mName = "position";
    position.mHasType = true;
    position.mType = CommandParamType::BlockPosition;

    const CommandParamData block = makeEnumParameter("block", "Block", CommandEnums::blockValues());

    CommandParamData mode;
    mode.mName = "mode";
    mode.mOptional = true;
    mode.mHasEnumData = true;
    mode.mEnumData.mName = "SetBlockMode";
    mode.mEnumData.mValues = MODES;

    CommandOverloadData plain;
    plain.mParameters = {position, block, mode};

    CommandOverloadData withStates;
    withStates.mParameters = {position, block, makeTypedParameter("blockStates", CommandParamType::BlockStates), mode};

    return {plain, withStates};
}

bool SetBlockCommand::resolveBlock(const std::string &name, BlockState &out) {
    std::string identifier = name;
    if (identifier.find(':') == std::string::npos)
        identifier = "minecraft:" + identifier;
    // the old name of the grass block
    if (identifier == "minecraft:grass")
        identifier = BlockNames::GRASS_BLOCK;

    BlockPaletteRegistry &registry = BlockPaletteRegistry::getInstance();
    registry.initialize();

    const Tag *states = registry.getCommandStates(identifier);
    if (states == nullptr) {
        // the game takes a custom block wherever it takes a vanilla one
        const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(identifier);
        if (custom == nullptr)
            return false;

        out = BlockState(identifier, CustomContentRegistry::defaultStatesOf(*custom));
        return true;
    }

    out = BlockState(identifier, *states);
    return true;
}

bool SetBlockCommand::placeBlock(ServerNetworkHandler &handler, Level &level, const Vector3i &position,
                                 const BlockState &state, const std::string &mode, bool updateNeighbours) {
    if (position.y < level.getMinY() || position.y > level.getMaxY())
        return false;

    if (!level.isChunkResident(position.x >> 4, position.z >> 4))
        return false;

    const BlockState *current = level.peekBlockPtr(position.x, position.y, position.z);
    if (current == nullptr)
        return false;

    // interned states survive replacement, but copying an unknown block drops its preserved storage tag
    std::optional<BlockState> snapshot;
    if (current->getPreserved() != nullptr)
        current = &snapshot.emplace(*current);
    const BlockState &existing = *current;

    // keep places into air only: grass, water or a snow layer stay
    if (mode == "keep" && existing.mName != BlockNames::AIR)
        return false;

    // the game reports no change when the same block, states included, is already there; destroy breaks it first
    if (mode != "destroy" && existing == state)
        return false;

    // a door comes whole, its upper half with the lower one; the upper half alone is refused
    const auto *door = VanillaBlocks::getAs<DoorOrientationBlock>(state.mName);
    if (door != nullptr && DoubleBlock::isUpperHalf(state))
        return false;

    if (mode == "destroy" && existing.mName != BlockNames::AIR) {
        BlockActionHandler::destroyBlockByServer(handler, level, position, existing, true, ItemStack::air());
    } else {
        level.onBlockBroken(position, existing);
    }

    // the game closes a paired chest and splits it before a command swaps its block, another chest included
    ChestBlockActor *chest = level.getBlockActors().find<ChestBlockActor>(position);
    if (chest != nullptr && !(existing == state))
        chest->forceClose();

    level.setBlock(position, state, false);
    BlockActionHandler::keepReplacedWater(handler, level, position, existing);
    BlockActionHandler::fillWaterPlant(handler, level, position);
    if (door != nullptr) {
        for (const BlockPlacementEntry &upper: door->getPlacementBlocks(level, position, state, 0)) {
            if (upper.mPosition.y <= level.getMaxY())
                level.setBlock(upper.mPosition, upper.mState, false);
        }
    }
    level.onBlockPlaced(position, state);
    if (updateNeighbours)
        level.updateAround(position);
    return true;
}

bool SetBlockCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.size() < 4 || arguments.size() > 6) {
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

    Vector3i position;
    if (!parseBlockPosition(arguments, 0, origin, rotation, position)) {
        sendUsageError(sender);
        return false;
    }

    BlockState state;
    if (!CommandEnums::parseBlock(arguments[3], state)) {
        sender.sendTranslation("commands.setblock.notFound", {arguments[3]});
        return false;
    }

    size_t next = 4;
    if (next < arguments.size() && BlockStatesArgument::isToken(arguments[next])) {
        Tag specified = Tag::ofCompound();
        if (!BlockStatesArgument::parse(arguments[next], state, specified)) {
            sendUsageError(sender);
            return false;
        }
        ++next;
    }

    const std::string mode = next < arguments.size() ? arguments[next++] : "replace";
    if (next != arguments.size() || std::find(MODES.begin(), MODES.end(), mode) == MODES.end()) {
        sendUsageError(sender);
        return false;
    }

    if (position.y < level->getMinY() || position.y > level->getMaxY()) {
        sender.sendTranslation("commands.setblock.outOfWorld", {});
        return false;
    }

    mHandler.loadColumnContents(*level, position, position);
    if (!placeBlock(mHandler, *level, position, state, mode)) {
        sender.sendTranslation("commands.setblock.noChange", {});
        return false;
    }

    sender.sendTranslation("commands.setblock.success", {});
    return true;
}
