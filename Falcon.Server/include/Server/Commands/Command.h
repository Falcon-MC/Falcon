#pragma once

#include "Server/Commands/CommandOrigin.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Protocol/Types/AdventureSettingData.h"
#include "Protocol/Types/CommandData.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

class Server;
class ServerPlayer;

class Command {
public:
    Command(const std::string &name, const std::string &description, const std::string &usage,
            const std::vector<std::string> &aliases = {});

    virtual ~Command() = default;

    virtual bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) = 0;

    virtual CommandPermission getRequiredPermission() const {
        return CommandPermission::GameDirectors;
    }

    // op, stop and the like: the level alone is not enough, the origin must manage the server
    virtual bool managesServer() const {
        return false;
    }

    virtual std::vector<CommandOverloadData> getOverloads() const;

    // whether the one who reads or runs the command holds a permission node
    using PermissionCheck = std::function<bool(const std::string &node)>;

    // the node of each overload, "" for none; empty when no overload asks for one
    virtual std::vector<std::string> getOverloadPermissions() const {
        return {};
    }

    // false without the node of the command, or without that of any overload
    bool isVisible(const PermissionCheck &holds) const;

    std::vector<CommandOverloadData> getVisibleOverloads(const PermissionCheck &holds) const;

    virtual std::string getVisibleUsage(const PermissionCheck &) const {
        return mUsage;
    }

    virtual size_t getRawArgumentIndex() const {
        return (size_t) -1;
    }

    // its arguments after a "run" token are a command of their own, dispatched again
    virtual bool chainsCommands() const {
        return false;
    }

    static CommandParamData makePlayerParameter(const std::string &name);

    static CommandParamData makeTypedParameter(const std::string &name, CommandParamType type, bool optional = false);

    static CommandParamData makeEnumParameter(const std::string &name, const std::string &enumName,
                                              const std::vector<std::string> &values, bool optional = false);

    // a line the overloads do not accept: the game's syntax error at the token where they stop, else the usage
    void sendUsageError(CommandOrigin &sender) const;

    // the same error at a token the overloads accept but its value does not suit; token 0 is the command name
    void sendSyntaxError(CommandOrigin &sender, size_t token) const;

    static std::string joinArguments(const std::vector<std::string> &arguments, size_t first);

    static std::string joinPlayerNames(const std::vector<ServerPlayer *> &players);

    static bool parseCoordinate(const std::string &value, float origin, float &out);

    // three tokens: absolute, ~ relative, or all three ^ local to the rotation (pitch x, yaw y, degrees)
    static bool parsePosition(const std::vector<std::string> &arguments, size_t first, const Vector3f &origin,
                              const Vector3f &rotation, Vector3f &out);

    static bool parseBlockCoordinate(const std::string &value, int32_t origin, int32_t &out);

    // as parsePosition, floored to a block; ~ counts from the block holding origin
    static bool parseBlockPosition(const std::vector<std::string> &arguments, size_t first, const Vector3f &origin,
                                   const Vector3f &rotation, Vector3i &out);

    const std::string &getName() const {
        return mName;
    }

    const std::string &getDescription() const {
        return mDescription;
    }

    const std::string &getUsage() const {
        return mUsage;
    }

    const std::vector<std::string> &getAliases() const {
        return mAliases;
    }

    // asked on top of the level, empty for none
    const std::string &getPermissionNode() const {
        return mPermissionNode;
    }

    void setPermissionNode(std::string node) {
        mPermissionNode = std::move(node);
    }

    // the command map's setAliases keeps its lookup in step
    void setAliases(std::vector<std::string> aliases) {
        mAliases = std::move(aliases);
    }

protected:
    std::string mName;
    std::string mDescription;
    std::string mUsage;
    std::vector<std::string> mAliases;
    std::string mPermissionNode;
};
