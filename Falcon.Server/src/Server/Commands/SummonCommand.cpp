#include "Server/Commands/SummonCommand.h"

#include "Scripting/Content/CustomContentRegistry.h"

#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/VanillaActorTable.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <string>

namespace {
    bool isSummonable(const std::string &identifier) {
        const char *const *identifiers = VanillaActorTable::getIdentifiers();

        for (size_t index = 0; index < VanillaActorTable::getCount(); ++index) {
            if (identifier == identifiers[index])
                return true;
        }

        const CustomActorDefinition *definition =
                CustomContentRegistry::getInstance().getActorDefinition(identifier);
        return definition != nullptr && definition->mIsSummonable;
    }
}

SummonCommand::SummonCommand(ServerNetworkHandler &handler)
        : Command("summon", "commands.summon.description", "/summon <entityType> [x y z] [nameTag]"),
          mHandler(handler) {}

std::vector<CommandOverloadData> SummonCommand::getOverloads() const {
    CommandParamData entityType;
    entityType.mName = "entityType";
    entityType.mHasEnumData = true;
    entityType.mEnumData.mName = "EntityType";
    entityType.mEnumData.mIsSoft = true;

    const char *const *identifiers = VanillaActorTable::getIdentifiers();
    for (size_t index = 0; index < VanillaActorTable::getCount(); ++index)
        entityType.mEnumData.mValues.push_back(identifiers[index]);

    CommandParamData position;
    position.mName = "spawnPos";
    position.mOptional = true;
    position.mHasType = true;
    position.mType = CommandParamType::Position;

    CommandOverloadData overload;
    overload.mParameters.push_back(entityType);
    overload.mParameters.push_back(position);

    return {overload};
}

bool SummonCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.empty() || arguments.size() == 3 || arguments.size() > 5) {
        sendUsageError(sender);
        return false;
    }

    Level *level = sender.getLevel();
    if (level == nullptr) {
        sender.sendTranslation("commands.generic.targetNotPlayer", {});
        return false;
    }

    std::string identifier = arguments[0];
    if (identifier.find(':') == std::string::npos)
        identifier = "minecraft:" + identifier;

    if (!isSummonable(identifier)) {
        sender.sendTranslation("commands.summon.failed", {});
        return false;
    }

    Vector3f position = sender.getPosition();
    std::string nameTag;

    if (arguments.size() == 2) {
        nameTag = arguments[1];
    } else if (arguments.size() >= 4) {
        if (!parsePosition(arguments, 1, sender.getPosition(), sender.getRotation(), position)) {
            sendUsageError(sender);
            return false;
        }

        if (arguments.size() == 5)
            nameTag = arguments[4];
    }

    if (position.y < (float) level->getMinY() || position.y > (float) level->getMaxY()) {
        sender.sendTranslation("commands.summon.outOfWorld", {});
        return false;
    }

    ServerActor *actor = mHandler.spawnActor(*level, identifier, position);
    if (actor == nullptr) {
        sender.sendTranslation("commands.summon.failed", {});
        return false;
    }

    if (!nameTag.empty()) {
        actor->setNameTag(nameTag);
        mHandler.sendActorNameTag(*actor);
    }

    sender.sendTranslation("commands.summon.success", {});
    return true;
}
