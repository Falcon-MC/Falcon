#pragma once

#include "Server/Commands/BranchedCommand.h"

class FogCommand : public LabelledCommand<FogCommand> {
public:
    explicit FogCommand(ServerNetworkHandler &handler);

    FALCON_COMMAND(push, "<victim: target> push <fogId: string> <userProvidedId: string>")
    bool push(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims, const std::string &fogId,
              const std::string &userId);

    FALCON_COMMAND(pop, "<victim: target> pop <userProvidedId: string>")
    bool pop(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims, const std::string &userId);

    FALCON_COMMAND(remove, "<victim: target> remove <userProvidedId: string>")
    bool remove(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims, const std::string &userId);
};
