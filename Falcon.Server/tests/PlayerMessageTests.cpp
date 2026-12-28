#include "Core/Event/EventBus.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/PlayerCommandOrigin.h"
#include "Server/MuteList.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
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

    // Sam types commands, Alex reads
    struct MessageFixture {
        ServerNetworkHandler mOwner{"Player messages", "", 1};
        ServerPlayer *mSam = nullptr;
        ServerPlayer *mAlex = nullptr;
        std::vector<TextPacket> mRead;

        explicit MessageFixture(const std::filesystem::path &directory, const std::string &properties = "") {
            const std::filesystem::path path = directory / "messages.properties";
            std::ofstream(path) << properties;
            mOwner.setProperties(PropertiesSettings(path.string()));
            mOwner.getWorlds().getDefault().getOverworld().insertChunk(LevelChunk(0, 0));
            mSam = &addPlayer("Sam", 4301);
            mAlex = &addPlayer("Alex", 4302);
            mOwner.getNetworkHandler().setOutboundFilter([this](const NetworkIdentifier &id, std::string &data) {
                ReadOnlyBinaryStream header(data);
                unsigned char sender = 0, recipient = 0;
                if (id != mAlex->getNetworkIdentifier()
                    || Packet::peekId(header, sender, recipient) != MinecraftPacketIds::Text)
                    return false;
                ReadOnlyBinaryStream stream(data);
                TextPacket text;
                text.readHeader(stream);
                text.read(stream, mOwner.getCodecContext());
                mRead.push_back(text);
                return false;
            });
        }

        ~MessageFixture() {
            mOwner.getNetworkHandler().setOutboundFilter(nullptr);
        }

        ServerPlayer &addPlayer(const std::string &name, uint64_t runtimeId) {
            const NetworkIdentifier id("messages", runtimeId);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, runtimeId, &mOwner).first->second;
            player.setName(name);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mOwner.getWorlds().getDefault().getOverworld());
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            return player;
        }

        void type(const std::string &command) {
            CommandRequestPacket request;
            request.mCommand = command;
            request.handle(mSam->getNetworkIdentifier(), mOwner);
        }
    };

    void whisperRecipients(const std::filesystem::path &directory) {
        MessageFixture fixture(directory, "max-chat-messages-per-second=20\n");
        fixture.mSam->setOp(true);
        int notifications = 0;
        auto &signal = fixture.mOwner.getEventBus().after().mChatSend;
        const auto token = signal.subscribe([&](PlayerChatAfterEvent &event) {
            ++notifications;
            require(event.mTargets && event.mTargets->size() == 1 && event.mTargets->front() == fixture.mAlex,
                    "the whisper included a player who did not receive it");
        });
        fixture.type("/tell Sam hello");
        require(notifications == 0, "a rejected whisper was reported as sent");
        fixture.type("/tell @a hello");
        signal.unsubscribe(token);
        require(notifications == 1 && fixture.mRead.size() == 1, "the selector did not deliver exactly once");
    }

    void clientTranslations(const std::filesystem::path &directory) {
        MessageFixture fixture(directory);
        fixture.mAlex->setLocale("fr_FR");
        fixture.type("/tell Alex hello");
        fixture.type("/me waves");
        require(fixture.mRead.size() == 2, "the whisper or action did not reach Alex");
        const auto &whisper = fixture.mRead[0];
        require(whisper.mType == TextPacket::Type::Translation && whisper.mNeedsTranslation
                        && whisper.mMessage == "commands.message.display.incoming"
                        && whisper.mParameters == std::vector<std::string>{"Sam", "hello"},
                "the recipient's resource pack could not translate the whisper");
        const auto &action = fixture.mRead[1];
        require(action.mType == TextPacket::Type::Translation && action.mNeedsTranslation
                        && action.mMessage == "chat.type.emote"
                        && action.mParameters == std::vector<std::string>{"Sam", "waves"},
                "the recipient's resource pack could not translate the action");
    }

    void sentAsPlainText(const std::filesystem::path &directory) {
        MessageFixture fixture(directory);
        fixture.type("/tell Alex hi %1$s %commands.tell.description");
        require(fixture.mRead.size() == 1, "the whisper did not reach Alex");
        const TextPacket whisper = fixture.mRead[0];
        require(whisper.mType == TextPacket::Type::Raw && !whisper.mNeedsTranslation && whisper.mParameters.empty(),
                "the whisper was left for the client to translate");
        require(whisper.mMessage.find("Sam") != std::string::npos
                        && whisper.mMessage.find("hi %1$s %commands.tell.description") != std::string::npos,
                "the whisper changed on its way: " + whisper.mMessage);

        fixture.mRead.clear();
        fixture.type("/me waves %commands.tell.description");
        require(fixture.mRead.size() == 1, "the action did not reach Alex");
        require(fixture.mRead[0].mType == TextPacket::Type::Raw && !fixture.mRead[0].mNeedsTranslation
                        && fixture.mRead[0].mMessage == "* Sam waves %commands.tell.description",
                "the action changed on its way: " + fixture.mRead[0].mMessage);
    }

    void limitedLikeTheChat(const std::filesystem::path &directory) {
        {
            MessageFixture fixture(directory);
            fixture.type("/tell Alex " + std::string(600, 'a'));
            fixture.type("/me " + std::string(600, 'a'));
            require(fixture.mRead.empty(), "a message past the longest chat message was sent");
        }
        {
            MessageFixture fixture(directory, "max-chat-messages-per-second=1\n");
            for (int i = 0; i < 4; ++i) {
                fixture.type("/tell Alex hi");
                fixture.type("/me waves");
            }
            require(!fixture.mRead.empty() && fixture.mRead.size() < 8,
                    "whispers and actions went past the chat's rate");
        }
        {
            // a plugin or a script that runs the command for the player has no limit
            MessageFixture fixture(directory, "max-chat-messages-per-second=1\n");
            PlayerCommandOrigin origin(fixture.mOwner, *fixture.mSam, CommandOriginData());
            for (int i = 0; i < 8; ++i)
                fixture.mOwner.getCommands().dispatch(origin, "tell Alex hi");
            require(fixture.mRead.size() == 8, "a whisper of the server itself was dropped");
        }
    }

    void mutedRecipients(const std::filesystem::path &directory) {
        MessageFixture fixture(directory, "max-chat-messages-per-second=20\n");
        fixture.mSam->setOp(true);
        ServerPlayer &steve = fixture.addPlayer("Steve", 4303);
        MuteList &mutes = fixture.mOwner.getMuteList();
        require(mutes.mute("Alex", 0, "", "Test"), "could not mute Alex");
        fixture.mRead.clear();
        fixture.type("/tell Alex hello");
        fixture.type("/msg Alex hello");
        fixture.type("/w Alex hello");
        require(fixture.mRead.empty(), "a private message reached a muted recipient");

        auto &events = fixture.mOwner.getEventBus();
        bool before = false, after = false;
        const auto onlySteve = [&](const auto &event) {
            return event.mTargets && event.mTargets->size() == 1 && event.mTargets->front() == &steve;
        };
        const auto start = events.before().mChatSend.subscribe([&](PlayerChatBeforeEvent &event) {
            before = onlySteve(event);
        });
        const auto end = events.after().mChatSend.subscribe([&](PlayerChatAfterEvent &event) {
            after = onlySteve(event);
        });
        fixture.type("/tell @a[name=!Sam] hello");
        events.before().mChatSend.unsubscribe(start);
        events.after().mChatSend.unsubscribe(end);
        require(before && after && fixture.mRead.empty(), "the selector did not skip just the muted recipient");

        require(mutes.unmute("Alex"), "could not unmute Alex");
        fixture.mRead.clear();
        fixture.type("/w Alex welcome back");
        require(fixture.mRead.size() == 1 && fixture.mRead.front().mMessage == "commands.message.display.incoming"
                        && fixture.mRead.front().mParameters == std::vector<std::string>{"Sam", "welcome back"},
                "unmute did not restore incoming whispers");
    }

    void disabledCommands(const std::filesystem::path &directory) {
        MessageFixture fixture(directory, "disabled-commands=me, w\n");
        fixture.type("/me waves");
        fixture.type("/tell Alex hi");
        fixture.type("/msg Alex hi");
        require(fixture.mRead.empty(), "a disabled command still ran");

        fixture.mSam->setOp(true);
        fixture.type("/me waves");
        require(fixture.mRead.size() == 1, "an operator could not use a disabled command");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-messages-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        whisperRecipients(directory);
        clientTranslations(directory);
        sentAsPlainText(directory);
        limitedLikeTheChat(directory);
        disabledCommands(directory);
        mutedRecipients(directory);
        std::cout << "player message checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
