#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Protocol/Types/AdventureSettingData.h"

#include <string>
#include <vector>

class Actor;
class Command;
class Level;
class ServerPlayer;
struct Translatable;

class CommandOrigin {
public:
    virtual ~CommandOrigin() = default;

    virtual std::string getSenderName() const = 0;

    virtual bool isPlayer() const = 0;

    virtual ServerPlayer *asPlayer() = 0;

    virtual ServerPlayer *permissionPlayer() {
        return asPlayer();
    }

    // the player whose permission groups decide what this origin may run; none: the permission level does
    virtual ServerPlayer *permissionGroupPlayer() {
        return nullptr;
    }

    virtual bool canExecuteCommand(const Command &command) const;

    // a permission node: the player's own, else whether the origin has an operator's level
    bool hasPermission(const std::string &node);

    // the console and operators; scripts, blocks and pack functions never run server management commands
    virtual bool canManageServer() const {
        return false;
    }

    virtual void sendMessage(const std::string &message) = 0;

    virtual void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) = 0;

    virtual std::string getLocale() const;

    void sendLocalized(const std::string &key, const std::vector<std::string> &parameters = {});

    // in the sender's language, as ServerPlayer::sendTranslatable; whole for a sender without a client
    void sendTranslatable(const Translatable &translatable);

    virtual CommandPermission getCommandPermission() const = 0;

    virtual Vector3f getPosition();

    virtual Vector3f getRotation();

    virtual Level *getLevel();

    // the entity running the command, a player or not; null for the server and blocks
    virtual Actor *getEntity();

    // the player an npc's dialogue command answers to, @initiator; null outside npc dialogues
    virtual ServerPlayer *getInitiator() {
        return nullptr;
    }

    // command blocks: false for any other origin
    virtual bool getSourceBlock(Level *&level, Vector3i &position);

    // the dedicated server, scripts, automation and tests run cheat commands without cheats
    virtual bool canUseCommandsWithoutCheats() const {
        return false;
    }

    // whether a text of this origin may go to other players; only one typed by a client has limits, which can cut it
    virtual bool acceptsMessage(std::string &) {
        return true;
    }

    // error output; only origins with a client tell it apart
    virtual void sendError(const std::string &message);
};
