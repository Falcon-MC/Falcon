#pragma once

#include "Falcon/Plugin/LoadedPlugin.h"
#include "Protocol/Types/AdventureSettingData.h"

#include <falcon/falcon_api.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class ServerPlayer;
class Command;

class PluginPermissions {
public:
    PluginPermissions();

    ~PluginPermissions();

    // the first registration of a node wins; the plugin that made it drops it when it stops
    bool registerPermission(const std::string &node, FalconPermissionDefault defaultValue,
                            const LoadedPlugin *owner = nullptr);

    std::optional<bool> permissionOverride(const ServerPlayer &player, const std::string &node) const;

    bool hasPermission(const ServerPlayer &player, const std::string &node) const;

    void setPermission(LoadedPlugin &plugin, const ServerPlayer &player, const std::string &node, bool value);

    void unsetPermission(LoadedPlugin &plugin, const ServerPlayer &player, const std::string &node);

    void clearPlugin(LoadedPlugin &plugin);

    // attachments are kept by name: they go with the session, spawned or not, before another player takes it
    void forgetPlayer(const std::string &name);

    bool reloadGroups();
    bool updateGroups(const std::vector<std::string> &arguments);
    std::vector<std::string> groupNames() const;
    std::optional<bool> commandPermission(const ServerPlayer &player, const Command &command) const;

    // changes with every permission, attachment or group: an answer kept from hasPermission is good until then
    uint64_t getRevision() const {
        return mRevision;
    }

    // whose permissions changed since the last call
    struct Changes {
        bool mEveryone = false;
        std::unordered_set<std::string> mPlayers;
    };

    Changes takeChanges();

    // the highest rank granted through falcon.level.<rank> nodes, Any when none holds
    CommandPermission groupLevelGrant(const ServerPlayer &player) const;

private:
    using Attachments = std::unordered_map<std::string, std::unordered_map<LoadedPlugin *, bool>>;

    struct Group {
        std::set<std::string> mParents;
        std::map<std::string, bool> mNodes;
    };

    struct Groups {
        std::map<std::string, Group> mGroups;
        std::map<std::string, std::set<std::string>> mPlayers;
        std::string mDefault;

        bool valid() const;
        bool save(const std::filesystem::path &path) const;
    };

    std::optional<bool> _groupPermission(const ServerPlayer &player, const std::string &node) const;

    void _changed();

    void _changed(const ServerPlayer &player);

    uint64_t mRevision = 0;
    Changes mChanges;
    std::filesystem::path mGroupsPath;
    Groups mGroups;
    bool mGroupsLoaded = false;
    std::unordered_map<std::string, FalconPermissionDefault> mDefaults;
    std::unordered_map<std::string, const LoadedPlugin *> mDefaultOwners;
    std::unordered_map<std::string, Attachments> mPlayers;
};
