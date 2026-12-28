#pragma once

#include "Server/Commands/Command.h"
#include "Falcon/Plugin/LoadedPlugin.h"

#include <falcon/falcon_api.h>

#include <string>
#include <vector>

class PluginCommand : public Command {
public:
    PluginCommand(LoadedPlugin &plugin, const std::string &name, const FalconCommandDescriptor &descriptor);

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override;

    CommandPermission getRequiredPermission() const override;

    std::vector<CommandOverloadData> getOverloads() const override;

    void addOverload(CommandOverloadData overload);

    std::vector<std::string> getOverloadPermissions() const override {
        return mOverloadPermissions;
    }

    // false for an overload the plugin did not add
    bool setOverloadPermission(size_t index, const std::string &node);

    LoadedPlugin &getPlugin() const {
        return mPlugin;
    }

private:
    LoadedPlugin &mPlugin;
    // true when the line only fits overloads the sender does not hold the node of
    bool _isRefused(CommandOrigin &sender, const std::vector<std::string> &arguments) const;

    std::vector<CommandOverloadData> mOverloads;
    // as long as mOverloads, or empty while no overload asks for a node
    std::vector<std::string> mOverloadPermissions;
    FalconCommandHandler mHandler;
    void *mUserData;
    CommandPermission mPermission;
};
