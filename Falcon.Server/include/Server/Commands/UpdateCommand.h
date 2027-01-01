#pragma once

#include "Server/Commands/Command.h"

class ServerNetworkHandler;

// installs the newest build for the next start, whatever auto-update says
class UpdateCommand : public Command {
public:
    explicit UpdateCommand(ServerNetworkHandler &handler);

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override;

    bool managesServer() const override {
        return true;
    }

    CommandPermission getRequiredPermission() const override {
        return CommandPermission::GameDirectors;
    }

private:
    ServerNetworkHandler &mHandler;
};
