#pragma once

#include "Server/Commands/Command.h"

class ServerNetworkHandler;

class MuteCommand : public Command {
public:
    explicit MuteCommand(ServerNetworkHandler &handler, bool unmute = false);

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override;

    bool managesServer() const override {
        return true;
    }

    std::vector<CommandOverloadData> getOverloads() const override;

private:
    ServerNetworkHandler &mHandler;
    bool mUnmute;
};

class MuteListCommand : public Command {
public:
    explicit MuteListCommand(ServerNetworkHandler &handler);

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override;

    bool managesServer() const override {
        return true;
    }

    std::vector<CommandOverloadData> getOverloads() const override {
        return {CommandOverloadData{}};
    }

private:
    ServerNetworkHandler &mHandler;
};
