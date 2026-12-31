#include "Core/Event/EventBus.h"
#include "Network/Handler/ChatHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/BanList.h"
#include "Server/Commands/BanCommand.h"
#include "Server/Commands/BanIpCommand.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/CommandOrigin.h"
#include "Server/Commands/DeopCommand.h"
#include "Server/Commands/OpCommand.h"
#include "Server/Commands/PlayerCommandOrigin.h"
#include "Server/Commands/ServerCommandOrigin.h"
#include "Server/MuteList.h"
#include "Server/OpList.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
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

    void playerMutes(ServerNetworkHandler &owner) {
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto join = [&](const std::string &name, int id) -> ServerPlayer & {
            const NetworkIdentifier network(name, id);
            auto &player = owner.getPlayers().try_emplace(network, network, id).first->second;
            player.setName(name);
            player.setXuid(std::to_string(id));
            player.moveToLevel(level);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            return player;
        };
        ServerPlayer &alex = join("Alex", 100);
        ServerPlayer &steve = join("Steve", 101);
        PlayerCommandOrigin speaker(owner, alex, {});
        PlayerCommandOrigin other(owner, steve, {});
        ServerCommandOrigin console(&owner);
        CommandMap &commands = owner.getCommands();
        MuteList &list = owner.getMuteList();
        require(!commands.dispatch(speaker, "/mute Steve") && !commands.dispatch(speaker, "/mutelist")
                        && !commands.dispatch(speaker, "/unmute Alex"),
                "a player could manage mutes");
        for (const char *bad: {"0m", "-5s", "20x", "99999999999d", "30", "1.5h"})
            require(!commands.dispatch(console, std::string("/mute Alex ") + bad), "invalid time accepted");
        require(list.active().empty(), "a bad duration left a permanent mute");

        require(commands.dispatch(console, "/mute alex 30m chat spam"), "mute failed");
        const auto *mute = list.find(alex);
        require(mute && mute->mReason == "chat spam" && mute->mXuid == "100" && mute->mExpiresAt > 0,
                "the temporary mute lost its reason, account or expiry");
        require(commands.dispatch(console, "/mutelist"), "could not list mutes");
        MuteList restored(owner, ServerPaths::file("muted-players.json"));
        require(restored.find(alex) && restored.find(alex)->mExpiresAt == mute->mExpiresAt,
                "a restart changed the expiry");

        int sent = 0;
        auto &chat = owner.getEventBus().before().mChatSend;
        const auto subscription = chat.subscribe([&](PlayerChatBeforeEvent &) { ++sent; });
        require(!ChatHandler::broadcastChat(owner, alex, "hello"), "public chat accepted a muted player");
        for (const char *line: {"/tell Steve hello", "/w Steve hello", "/msg Steve hello", "/me waves"})
            require(!commands.dispatch(speaker, line), "a muted player could send a message");
        for (const char *line: {"/tell Alex hello", "/w Alex hello", "/msg Alex hello"})
            require(!commands.dispatch(other, line), "a muted player could receive a whisper");
        require(sent == 0, "a blocked message reached the chat event");
        alex.setName("NewAlex");
        list.bindAccount(alex);
        require(list.find(alex) && list.find(alex)->mName == "NewAlex", "changing name removed the mute");
        require(commands.dispatch(console, "/unmute NewAlex") && commands.dispatch(speaker, "/msg Steve hello")
                        && commands.dispatch(other, "/w NewAlex hello") && commands.dispatch(speaker, "/me waves")
                        && sent == 2,
                "unmute did not restore chat");
        chat.unsubscribe(subscription);

        require(commands.dispatch(console, "/mute @a repeated spam") && list.active().size() == 2
                        && list.find(steve) && list.find(steve)->mExpiresAt == 0,
                "a selector did not give each player a permanent mute");
        require(commands.dispatch(console, "/unmute @a") && list.active().empty(), "selector unmute failed");
        require(commands.dispatch(console, "/mute Offline 7d") && list.find("offline"), "offline mute failed");
        ServerPlayer &late = join("Offline", 102);
        list.bindAccount(late);
        require(list.find(late) && list.find(late)->mXuid == "102", "offline mute did not bind on join");
        require(commands.dispatch(console, "/unmute Offline"), "offline mute remained after unmute");
        require(MuteList(owner, ServerPaths::file("muted-players.json")).active().empty(), "unmute was not saved");

        require(list.mute("NewAlex", 0, "spam", "Test") && list.mute("NewAlex", 7200, "new reason", "Test")
                        && list.active().size() == 1 && list.find(alex) && list.find(alex)->mExpiresAt > 0
                        && list.find(alex)->mReason == "new reason",
                "a replacement mute did not replace the duration and reason");
        require(list.unmute("NewAlex"), "could not remove the replacement mute");

        const std::string path = ServerPaths::file("expired.json");
        std::ofstream(path) << R"([{"name":"Alex","expiresAt":1},{"name":"Steve","expiresAt":0}])";
        MuteList expired(owner, path);
        require(!expired.find("Alex") && expired.find(steve) && expired.active().size() == 1,
                "expired mutes reappeared after a restart");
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

    // behind a proxy every connection comes from the same address
    void ipBanTakesThePlayersOwnAddress(ServerNetworkHandler &owner) {
        const auto join = [&owner](const std::string &name, uint64_t runtimeId, const std::string &address) {
            NetworkIdentifier id("proxied-" + name, runtimeId);
            id.setRemoteAddress("192.0.2.10");
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.setName(name);
            player.setForwardedAddress(address);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            return player.getAddress();
        };
        join("Griefer", 9001, "203.0.113.7");
        require(join("Builder", 9002, "") == "192.0.2.10", "a direct player lost their address");

        BanIpCommand ban(owner);
        const std::string answer = run(ban, {"Griefer", "griefing"});
        require(owner.getIpBanList().find("203.0.113.7") != nullptr, "ban-ip did not ban the player's own address");
        require(owner.getIpBanList().find("192.0.2.10") == nullptr, "ban-ip banned the proxy");
        require(answer.find("Griefer") != std::string::npos && answer.find("Builder") == std::string::npos,
                "ban-ip kicked the wrong players: " + answer);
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
            ipBanTakesThePlayersOwnAddress(owner);
        }
        {
            ServerNetworkHandler owner("Player mutes", "", 4);
            playerMutes(owner);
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
