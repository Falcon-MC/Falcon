#include "Server/Commands/FogCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/FogStack.h"

namespace {
    template<typename Change>
    bool changeStacks(ServerNetworkHandler &handler, CommandOrigin &sender, const std::vector<ServerPlayer *> &victims,
                      const std::string &userId, const std::string &success, const std::string &failure,
                      Change change) {
        bool changed = false;
        for (ServerPlayer *victim: victims) {
            if (!change(victim->getFogStack())) {
                sender.sendTranslation(failure, {victim->getName(), userId});
                continue;
            }
            FogStack::send(handler, *victim);
            sender.sendTranslation(success, {victim->getName(), userId});
            changed = true;
        }
        return changed;
    }
}

FogCommand::FogCommand(ServerNetworkHandler &handler)
        : LabelledCommand(handler, "fog", "commands.fog.description") {}

bool FogCommand::push(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims, const std::string &fogId,
                      const std::string &userId) {
    if (!FogStack::isValidId(fogId)) {
        sender.sendTranslation("commands.fog.invalidFogId", {fogId});
        return false;
    }
    return changeStacks(mHandler, sender, victims, userId, "commands.fog.success.push", "commands.fog.limitReached",
                        [&](FogStack::Entries &stack) {
                            return FogStack::push(stack, fogId,
                                                  userId.empty() ? std::string(FogStack::UNTAGGED) : userId);
                        });
}

bool FogCommand::pop(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims, const std::string &userId) {
    return changeStacks(mHandler, sender, victims, userId, "commands.fog.success.pop", "commands.fog.invalidUserId",
                        [&](FogStack::Entries &stack) { return !FogStack::pop(stack, &userId).empty(); });
}

bool FogCommand::remove(CommandOrigin &sender, const std::vector<ServerPlayer *> &victims, const std::string &userId) {
    return changeStacks(mHandler, sender, victims, userId, "commands.fog.success.remove", "commands.fog.invalidUserId",
                        [&](FogStack::Entries &stack) { return FogStack::remove(stack, &userId); });
}
