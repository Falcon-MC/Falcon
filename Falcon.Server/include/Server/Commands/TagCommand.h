#pragma once

#include "Server/Commands/BranchedCommand.h"

class TagCommand : public LabelledCommand<TagCommand> {
public:
    explicit TagCommand(ServerNetworkHandler &handler);

    FALCON_COMMAND(add, "<targets: target> add <name: string>")
    bool add(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets, const std::string &name);

    FALCON_COMMAND(remove, "<targets: target> remove <name: string>")
    bool remove(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets, const std::string &name);

    FALCON_COMMAND(list, "<targets: target> list")
    bool list(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets);
};
