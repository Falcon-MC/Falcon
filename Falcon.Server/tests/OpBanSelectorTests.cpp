#include "Network/ServerNetworkHandler.h"
#include "Server/BanList.h"
#include "Server/Commands/BanCommand.h"
#include "Server/Commands/CommandOrigin.h"
#include "Server/Commands/DeopCommand.h"
#include "Server/Commands/OpCommand.h"
#include "Server/OpList.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class RecordingOrigin : public CommandOrigin {
    public:
        std::string mLast;

        std::string getSenderName() const override {
            return "selector-test";
        }

        bool isPlayer() const override {
            return false;
        }

        ServerPlayer *asPlayer() override {
            return nullptr;
        }

        void sendMessage(const std::string &message) override {
            (void) message;
        }

        void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) override {
            mLast = key;
            for (const std::string &parameter: parameters)
                mLast += "|" + parameter;
        }

        CommandPermission getCommandPermission() const override {
            return CommandPermission::Internal;
        }
    };

    std::string run(Command &command, const std::vector<std::string> &arguments) {
        RecordingOrigin origin;
        command.execute(origin, arguments);
        return origin.mLast;
    }

    // op, deop and ban take a selector as the players it picks, as the game does, never as a name "@a"
    void selectorsNamePlayers(ServerNetworkHandler &owner) {
        const NetworkIdentifier id("selector", 1);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1).first->second;
        player.setName("Steve");
        player.setXuid("1000");
        player.moveToLevel(owner.getWorlds().getDefault().getLevel(DimensionType::Overworld));
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        OpCommand op(owner);
        require(run(op, {"@a"}) == "commands.op.success|Steve", "op @a did not report Steve");
        require(player.isOp(), "op @a did not op the online player");
        require(owner.getOpList().isOp("1000"), "op @a did not keep Steve in the op list");
        require(owner.getOpList().getNames() == std::vector<std::string>{"steve"}, "op @a kept a player named \"@a\"");

        DeopCommand deop(owner);
        require(run(deop, {"@a"}) == "commands.deop.success|Steve", "deop @a did not report Steve");
        require(!player.isOp() && !owner.getOpList().isOp("1000"), "deop @a left Steve an operator");

        // a selector matching nobody changes nothing
        require(run(op, {"@e[type=cow]"}) == "commands.generic.noTargetMatch", "op of nobody did not say so");
        require(owner.getOpList().getNames().empty(), "op of nobody kept the selector");

        BanCommand ban(owner);
        require(run(ban, {"@e[type=cow]"}) == "commands.generic.noTargetMatch", "ban of nobody did not say so");
        require(owner.getBanList().find("@e[type=cow]") == nullptr, "ban of nobody kept the selector as a name");

        require(run(op, {"Alex"}) == "commands.generic.noTargetMatch", "op accepted an unverified offline name");
        require(owner.getOpList().getNames().empty(), "an offline name received a persistent operator entry");

        owner.getOpList().addOp("Steve", "1000");
        player.setXuid("");
        require(run(op, {"Steve"}) == "commands.op.success|Steve" && player.isOp(),
                "the console did not grant transient operator permission");
        require(run(deop, {"Steve"}) == "commands.deop.success|Steve" && !player.isOp(),
                "the console did not revoke transient operator permission");
        require(owner.getOpList().isOp("1000"), "modifying a transient grant changed the account's rank");
        owner.getOpList().removeOp("Steve", "1000");
    }

    // a name in the list only makes an operator of the account that comes with it
    void namesGoToTheirAccount(ServerNetworkHandler &owner) {
        ServerPlayer *player = owner.getPlayerByExactName("Steve");
        require(player != nullptr, "Steve left");

        owner.getOpList().addOp("Steve");
        player->setXuid("");
        require(owner.resolveOpLevel(*player) == CommandPermission::Any, "a name nobody verified made an operator");
        player->setXuid("1000");
        require(owner.resolveOpLevel(*player) == CommandPermission::GameDirectors, "a listed name did nothing");
        player->setXuid("3000");
        require(owner.resolveOpLevel(*player) == CommandPermission::Any, "a second account took the same line");
        owner.getOpList().removeOp("Steve");
        player->setXuid("1000");
    }

    // without online-mode a name is all the server knows: op keeps it, unless an account holds it
    void namesAreEnoughWithoutOnlineMode() {
        ServerNetworkHandler owner("Op names", "", 1);
        PropertiesSettings settings;
        settings.setProperty("online-mode", "false");
        owner.setProperties(settings);

        const NetworkIdentifier id("names", 1);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1).first->second;
        player.setName("Bob");
        player.moveToLevel(owner.getWorlds().getDefault().getLevel(DimensionType::Overworld));
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        OpCommand op(owner);
        DeopCommand deop(owner);
        run(op, {"Bob"});
        require(OpList(ServerPaths::file("ops.txt")).getNameLevel("Bob") == CommandPermission::GameDirectors,
                "op did not write a player without an account");
        require(owner.resolveOpLevel(player) == CommandPermission::GameDirectors, "the operator is lost on rejoining");
        run(deop, {"Bob"});
        require(owner.resolveOpLevel(player) == CommandPermission::Any, "deop left the name in the list");

        owner.getOpList().addOp("Bob", "1001");
        require(owner.resolveOpLevel(player) == CommandPermission::Any, "a name took the rank of an account");
        run(op, {"Bob"});
        run(deop, {"Bob"});
        require(owner.getOpList().isOp("1001"), "a player without an account changed the rank of one");
    }

    // the client is offered a selector for deop, not only the names in the op list
    void deopAdvertisesASelector(ServerNetworkHandler &owner) {
        DeopCommand deop(owner);
        bool target = false;
        bool names = false;
        for (const CommandOverloadData &overload: deop.getOverloads()) {
            require(overload.mParameters.size() == 1, "a deop overload with other than one parameter");
            const CommandParamData &parameter = overload.mParameters[0];
            target = target || (parameter.mHasType && parameter.mType == CommandParamType::Target);
            names = names || (parameter.mHasEnumData && parameter.mEnumData.mName == "OperatorTarget");
        }
        require(target, "deop offers no selector overload");
        require(names, "deop no longer suggests the operators' names");
    }

    // ban @a bans every player it picks, each under their own name and account, with the reason
    void banSelectorBansEveryone(ServerNetworkHandler &owner) {
        const NetworkIdentifier second("selector", 2);
        ServerPlayer &alex = owner.getPlayers().try_emplace(second, second, 2).first->second;
        alex.setName("Alex");
        alex.setXuid("2000");
        alex.moveToLevel(owner.getWorlds().getDefault().getLevel(DimensionType::Overworld));
        alex.setLoginState(ServerPlayer::LoginState::Spawned);
        for (auto &entry: owner.getPlayers()) {
            if (entry.second.getName() == "Steve")
                entry.second.setXuid("1000");
        }
        require(owner.getPlayers().size() == 2, "the test needs two players online");

        BanCommand ban(owner);
        run(ban, {"@a", "griefing", "spawn"});
        const BanEntry *steve = owner.getBanList().find("Steve");
        const BanEntry *banned = owner.getBanList().find("Alex");
        require(steve != nullptr && banned != nullptr, "ban @a did not ban both players");
        require(steve->mXuid == "1000" && banned->mXuid == "2000", "ban @a did not keep each player's account");
        require(steve->mReason == "griefing spawn" && banned->mReason == "griefing spawn", "ban @a lost the reason");
        require(owner.getBanList().find("@a") == nullptr, "ban @a kept \"@a\" as a name");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-op-selectors-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        {
            ServerNetworkHandler owner("Op selectors", "", 1);
            selectorsNamePlayers(owner);
            namesGoToTheirAccount(owner);
            deopAdvertisesASelector(owner);
            banSelectorBansEveryone(owner);
        }
        namesAreEnoughWithoutOnlineMode();
        std::cout << "op and ban selector checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
