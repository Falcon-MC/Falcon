#pragma once

#include "Server/Commands/BranchedCommand.h"
#include "World/Item/Item.h"

class GiveCommand : public LabelledCommand<GiveCommand> {
public:
    explicit GiveCommand(ServerNetworkHandler &handler);

    FALCON_COMMAND(give, "<player: target> <itemName: item> [amount: int] [data: int]")
    bool give(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets, const Item &item,
              std::optional<Ranged<1, 32767>> amount, std::optional<Ranged<0, 32767>> data);
};
