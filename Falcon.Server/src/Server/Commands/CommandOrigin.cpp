#include "Server/Commands/CommandOrigin.h"

#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginPermissions.h"
#include "Server/Commands/Command.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Server/Localization.h"
#include "Server/Translatable.h"

std::string CommandOrigin::getLocale() const {
    return Localization::getServerLocale();
}

void CommandOrigin::sendLocalized(const std::string &key, const std::vector<std::string> &parameters) {
    sendMessage(Localization::getInstance().translate(getLocale(), key, parameters));
}

void CommandOrigin::sendTranslatable(const Translatable &translatable) {
    const Localization &localization = Localization::getInstance();
    const Localization::LocaleId locale = localization.resolveLocale(getLocale());
    if (translatable.mClientSide && isPlayer())
        sendTranslation(translatable.mKey, localization.clientParameters(translatable, locale));
    else
        sendMessage(localization.resolveTranslatable(translatable, locale));
}

Vector3f CommandOrigin::getPosition() {
    const ServerPlayer *player = asPlayer();
    return player == nullptr ? Vector3f(0.0f, 0.0f, 0.0f) : player->getPosition();
}

Vector3f CommandOrigin::getRotation() {
    const ServerPlayer *player = asPlayer();
    return player == nullptr ? Vector3f(0.0f, 0.0f, 0.0f) : player->getRotation();
}

Level *CommandOrigin::getLevel() {
    return nullptr;
}

Actor *CommandOrigin::getEntity() {
    return asPlayer();
}

bool CommandOrigin::getSourceBlock(Level *&, Vector3i &) {
    return false;
}

void CommandOrigin::sendError(const std::string &message) {
    sendMessage(message);
}

bool CommandOrigin::canExecuteCommand(const Command &command) const {
    if (command.managesServer() && !canManageServer())
        return false;
    return getCommandPermission() >= command.getRequiredPermission();
}

bool CommandOrigin::hasPermission(const std::string &node) {
    const ServerPlayer *player = permissionPlayer();
    if (player != nullptr)
        return PluginManager::getInstance().getPermissions().hasPermission(*player, node);
    return getCommandPermission() >= CommandPermission::GameDirectors;
}
