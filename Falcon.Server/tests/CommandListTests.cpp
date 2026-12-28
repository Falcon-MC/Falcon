#include "Network/Handler/LoginHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/BranchedCommand.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Localization.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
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

    // the command list an operator is sent
    void operatorList() {
        ServerNetworkHandler owner("Command list", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4201).first->second;
        player.setName("Operator");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setOp(true);

        std::vector<std::string> sent;
        owner.getNetworkHandler().setOutboundFilter([&sent](const NetworkIdentifier &, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) == MinecraftPacketIds::AvailableCommands)
                sent.push_back(data);
            return false;
        });
        LoginHandler::sendAvailableCommands(owner, player);
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        require(sent.size() == 1, "no command list was sent");

        // the whole list holds more enum values than the packet reader takes: the descriptions are looked for
        // in the bytes instead
        require(owner.getCommands().getCommand("help") == nullptr, "help is still registered");
        // the client keeps its own help: a second one makes it drop the arguments of every other command
        require(sent[0].find("commands.help.description") == std::string::npos, "help was sent to the client");
        require(sent[0].find("commands.gamemode.description") != std::string::npos, "an operator was not sent gamemode");
    }

    // a description that is a key of the server's own texts goes out in the player's language
    void translatedDescriptions() {
        ServerNetworkHandler owner("Command descriptions", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        for (const auto &[name, description]:
             {std::pair{"kits", "test.kits.description"}, std::pair{"sale", "50%% off, not a key"},
              std::pair{"lost", "test.lost.description"}}) {
            auto command = std::make_shared<BranchedCommand>(owner, name, description);
            command->branch("", [](CommandOrigin &) { return true; });
            owner.getCommands().registerCommand(command);
        }

        Localization &localization = Localization::getInstance();
        const uint32_t texts = localization.openSource();
        localization.registerSource(texts, "en_US", "test.kits.description=Opens your kits\n");
        localization.registerSource(texts, "fr_FR", "test.kits.description=Ouvre tes kits\n");

        uint64_t session = 4300;
        const auto listOf = [&](const std::string &locale) {
            NetworkIdentifier id("command-descriptions", (unsigned short) ++session);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, session).first->second;
            player.setName("Player" + std::to_string(session));
            player.setLocale(locale);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(level);
            player.setOp(true);
            std::string sent;
            owner.getNetworkHandler().setOutboundFilter([&sent](const NetworkIdentifier &, std::string &data) {
                ReadOnlyBinaryStream header(data);
                unsigned char sender = 0, recipient = 0;
                if (Packet::peekId(header, sender, recipient) == MinecraftPacketIds::AvailableCommands)
                    sent = data;
                return false;
            });
            LoginHandler::sendAvailableCommands(owner, player);
            owner.getNetworkHandler().setOutboundFilter(nullptr);
            return sent;
        };
        const auto has = [](const std::string &list, const std::string &text) {
            return list.find(text) != std::string::npos;
        };

        const std::string french = listOf("fr_FR");
        const std::string canadian = listOf("fr_CA");
        const std::string english = listOf("en_GB");
        const std::string japanese = listOf("ja_JP");
        require(has(french, "Ouvre tes kits") && !has(french, "Opens your kits"), "a French player read no French");
        require(has(canadian, "Ouvre tes kits"), "fr_CA did not fall back to French");
        require(has(english, "Opens your kits"), "an English player read no English");
        require(has(japanese, "Opens your kits"), "a language without the text did not fall back to English");
        for (const std::string &list: {french, english, japanese}) {
            require(has(list, "50%% off, not a key"), "a plain description was changed");
            require(has(list, "test.lost.description"), "a key without a text was changed");
            require(has(list, "commands.gamemode.description"), "a key of the game was not left to the client");
        }

        localization.registerSource(texts, "fr_FR", "commands.gamemode.description=Change de mode\n");
        require(has(listOf("fr_FR"), "Change de mode"), "a text given for a key of the game was ignored");
        require(has(listOf("ja_JP"), "commands.gamemode.description"), "a French text reached a Japanese player");
        localization.unregisterSource(texts);
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-command-list-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        operatorList();
        translatedDescriptions();
        std::cout << "command list checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
