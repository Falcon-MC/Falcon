#include "Server/Commands/TestForBlockCommand.h"

#include "Server/Commands/BlockStatesArgument.h"
#include "Server/Commands/CommandEnums.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"

#include <cmath>

TestForBlockCommand::TestForBlockCommand()
        : Command("testforblock", "commands.testforblock.description", "/testforblock <position> <tileName> [blockStates]") {}

std::vector<CommandOverloadData> TestForBlockCommand::getOverloads() const {
    CommandOverloadData overload;
    overload.mParameters = {makeTypedParameter("position", CommandParamType::BlockPosition),
                            makeEnumParameter("tileName", "Block", CommandEnums::blockValues()),
                            makeTypedParameter("blockStates", CommandParamType::BlockStates, true)};
    return {overload};
}

bool TestForBlockCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    Level *level = sender.getLevel();
    if (level == nullptr) {
        sender.sendTranslation("commands.generic.targetNotPlayer", {});
        return false;
    }

    const Vector3f origin = sender.getPosition();
    const Vector3f rotation = sender.getRotation();

    Vector3i position;
    if (arguments.size() < 4 || !parseBlockPosition(arguments, 0, origin, rotation, position)) {
        sendUsageError(sender);
        return false;
    }

    if (position.y < LevelChunk::MIN_Y || position.y > LevelChunk::MAX_Y) {
        sender.sendTranslation("commands.testforblock.outOfWorld", {});
        return false;
    }

    BlockState named;
    if (!CommandEnums::parseBlock(arguments[3], named)) {
        sender.sendTranslation("commands.setblock.notFound", {arguments[3]});
        return false;
    }
    Tag states = Tag::ofCompound();
    if (arguments.size() > 5 || (arguments.size() == 5 && !BlockStatesArgument::parse(arguments[4], named, states))) {
        sendUsageError(sender);
        return false;
    }

    const BlockState actual = level->getBlockState(position.x, position.y, position.z);
    const std::vector<std::string> coordinates = {std::to_string(position.x), std::to_string(position.y),
                                                  std::to_string(position.z)};

    if (actual.mName != named.mName || !BlockStatesArgument::matches(actual, states)) {
        sender.sendTranslation("commands.testforblock.failed.data", coordinates);
        return false;
    }

    sender.sendTranslation("commands.testforblock.success", coordinates);
    return true;
}
