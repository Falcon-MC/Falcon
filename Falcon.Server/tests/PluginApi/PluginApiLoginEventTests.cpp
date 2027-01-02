#include "PluginApiTestSupport.h"

#include "Core/NBT/NbtIo.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Network/Crypto/Base64.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/LoginHandler.h"
#include "Protocol/Codec/ProtocolCodecRegistry.h"
#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/LoginPacket.h"
#include "Protocol/Packets/RequestNetworkSettingsPacket.h"
#include "Protocol/Packets/SetLocalPlayerAsInitializedPacket.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        // one line of an offline client's login: nobody signed it
        std::string token(const std::string &payload) {
            std::string part = Base64::encode(payload);
            for (char &character: part)
                character = character == '+' ? '-' : character == '/' ? '_' : character;
            part.erase(part.find_last_not_of('=') + 1);
            return "eyJhbGciOiJub25lIn0." + part + ".c2lnbmF0dXJl";
        }

        LoginPacket loginOf(const std::string &name) {
            LoginPacket packet;
            packet.mProtocolVersion = ProtocolCodecRegistry::instance().getProtocolVersions().back();
            packet.mAuthJwt = "{\"chain\":[\""
                              + token("{\"extraData\":{\"displayName\":\"" + name
                                      + "\",\"identity\":\"01234567-89ab-cdef-0123-456789abcdef\",\"XUID\":\"\"}}")
                              + "\"]}";
            packet.mClientJwt = token(
                    R"({"ThirdPartyName":")" + name
                    + R"(","LanguageCode":"fr_FR","DeviceOS":7,"DeviceModel":"Desk","GameVersion":"1.26.70",)"
                      R"("ServerAddress":"play.example:19132"})");
            return packet;
        }

        struct Connection {
            NetworkIdentifier mId;

            Connection(Server &server, const std::string &address) : mId(address, 19999) {
                RequestNetworkSettingsPacket hello;
                hello.mProtocolVersion = ProtocolCodecRegistry::instance().getProtocolVersions().back();
                LoginHandler::handleRequestNetworkSettings(server.mOwner, mId, hello);
            }

            ServerPlayer *player(Server &server) const {
                const auto found = server.mOwner.getPlayers().find(mId);
                return found == server.mOwner.getPlayers().end() ? nullptr : &found->second;
            }

            void login(Server &server, const std::string &name) const {
                require(player(server) != nullptr, "the connection has no session");
                LoginHandler::handleLogin(server.mOwner, mId, *player(server), loginOf(name));
            }
        };

        void connection(Server &server) {
            bool refuse = false;
            std::string transport = "nethernet";
            uint64_t guid = 0;
            Watch<falcon::ConnectionOpenEvent> open([&](falcon::ConnectionOpenEvent &event) {
                require(event.address().find("192.0.2.7") != std::string::npos && event.transport() == transport
                                && event.clientGuid() == guid && event.mtuSize() == 1400,
                        "the connection: " + event.address() + " " + event.transport());
                event.setCancelled(refuse);
            });
            auto &listener = static_cast<NetworkHandler::Listener &>(server.mOwner);
            listener.onNewIncomingConnection(NetworkIdentifier("192.0.2.7", 77), 1400);
            open.expect(1, "the connection");
            transport = "raknet";
            guid = 77;
            refuse = true;
            listener.onNewIncomingConnection(
                    NetworkIdentifier(RakNet::RakNetGUID(77), RakNet::SystemAddress("192.0.2.7", 19132)), 1400);
            open.expect(1, "the refused connection");
        }

        void attempts(Server &server) {
            enum class Answer { Refuse, Authenticate, Allow };
            Answer answer = Answer::Refuse;
            Watch<falcon::PlayerLoginAttemptEvent> attempt([&](falcon::PlayerLoginAttemptEvent &event) {
                const std::vector<uint8_t> data = event.clientData();
                require(!event.requiresAuthentication() && event.port() == event.port()
                                && std::string(data.begin(), data.end()).find("play.example") != std::string::npos
                                && event.identity().find(Base64::encode(std::string("Newcomer"))) != std::string::npos
                                && !event.kickReason().empty(),
                        "the login");
                if (answer == Answer::Refuse) {
                    event.setKickReason("not today");
                    event.cancel();
                } else if (answer == Answer::Authenticate) {
                    event.requireAuthentication();
                    require(event.requiresAuthentication(), "the requirement was lost");
                }
            });
            {
                const Connection refused(server, "192.0.2.10");
                refused.login(server, "Newcomer");
                attempt.expect(1, "the refused login");
                require(refused.player(server) == nullptr, "a refused login has a session");
            }
            answer = Answer::Authenticate;
            {
                const Connection unsigned_(server, "192.0.2.11");
                unsigned_.login(server, "Newcomer");
                attempt.expect(1, "the login that has to be signed");
                require(unsigned_.player(server) == nullptr, "an unsigned login got in");
            }
            answer = Answer::Allow;
            const Connection allowed(server, "192.0.2.12");
            allowed.login(server, "Newcomer");
            attempt.expect(1, "the login");
            require(allowed.player(server) != nullptr && allowed.player(server)->getName() == "Newcomer",
                    "the login was refused");
        }

        void preLogin(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerPreLoginEvent> login([&](falcon::PlayerPreLoginEvent &event) {
                require(event.player().name() == "Newcomer" && event.serverAddress() == "play.example:19132"
                                && event.gameVersion() == "1.26.70" && event.deviceModel() == "Desk"
                                && event.deviceOS() == "7" && event.thirdPartyName() == "Newcomer"
                                && event.clientDataField("nothing").empty()
                                && event.clientData().find("fr_FR") != std::string::npos
                                && event.port() == event.port(),
                        "what the client says");
                event.setKickMessage("full");
                same(event.kickMessage(), std::string("full"), "the message");
                event.setCancelled(refuse);
            });
            const Connection refused(server, "192.0.2.20");
            refused.login(server, "Newcomer");
            require(refused.player(server) == nullptr, "a refused login has a session");
            refuse = false;
            const Connection allowed(server, "192.0.2.21");
            allowed.login(server, "Newcomer");
            login.expect(2, "the logins");
            require(allowed.player(server) != nullptr, "the login was refused");
        }

        void duplicates(Server &server) {
            Watch<falcon::PlayerDuplicateLoginEvent> duplicate([&](falcon::PlayerDuplicateLoginEvent &event) {
                require(event.player().name() == "Tester" && event.existing()
                                && event.existing()->handle() == server.player().entity().handle()
                                && !event.sameAccount() && event.port() == event.port(),
                        "the two players");
                event.setKickReason("already here");
                same(event.kickReason(), std::string("already here"), "the reason");
            });
            const Connection second(server, "192.0.2.30");
            second.login(server, "Tester");
            duplicate.expect(1, "the second login");
            require(second.player(server) == nullptr && falcon::Server::findPlayer("Tester").has_value(),
                    "an unproven name took the session");
        }

        // from the login to the save a player leaves behind
        // what a listener before this one left: the message said is that one, and a signed login stays required
        void leftBehind(Server &server) {
            std::string message;
            bool written = false;
            Watch<falcon::PlayerJoinEvent> join(
                    [&](falcon::PlayerJoinEvent &event) {
                        message = event.message();
                        written = !event.messageIsDefault();
                    },
                    falcon::EventPriority::Monitor);
            Watch<falcon::PlayerQuitEvent> quit(
                    [&](falcon::PlayerQuitEvent &event) {
                        message = event.message();
                        written = !event.messageIsDefault();
                    },
                    falcon::EventPriority::Monitor);
            const auto said = [&](const std::string &player) {
                require(!message.empty()
                                && (!written
                                    || server.lastSent((uint32_t) MinecraftPacketIds::Text, player).mBody.find(message)
                                               != std::string::npos),
                        "the message left was not said: " + message);
            };
            const Connection connection(server, "192.0.2.50");
            connection.login(server, "Newcomer");
            require(connection.player(server) != nullptr, "the login was refused");
            LoginHandler::sendStartGame(server.mOwner, *connection.player(server));
            SetLocalPlayerAsInitializedPacket ready;
            ready.handle(connection.mId, server.mOwner);
            join.expect(1, "the join");
            said("Newcomer");
            static_cast<NetworkHandler::Listener &>(server.mOwner)
                    .onConnectionClosed(connection.mId, DisconnectFailReason::Disconnected, "");
            quit.expect(1, "the leave");
            said("Tester");

            bool strict = false;
            Watch<falcon::PlayerLoginAttemptEvent> attempt(
                    [&](falcon::PlayerLoginAttemptEvent &event) { strict = event.requiresAuthentication(); },
                    falcon::EventPriority::Monitor);
            const Connection stranger(server, "192.0.2.51");
            stranger.login(server, "Stranger");
            attempt.expect(1, "the login of the stranger");
            require((stranger.player(server) == nullptr) == strict, "an unsigned login against the requirement");
        }

        void session(Server &server) {
            const Connection connection(server, "192.0.2.40");
            connection.login(server, "Newcomer");
            ServerPlayer *player = connection.player(server);
            require(player != nullptr, "the login was refused");

            Watch<falcon::PlayerCreationEvent> creation([&](falcon::PlayerCreationEvent &event) {
                require(event.player().name() == "Newcomer" && event.port() == event.port(), "who was created");
            });
            LoginHandler::sendStartGame(server.mOwner, *player);
            creation.expect(1, "the creation");

            std::string joinMessage;
            Watch<falcon::PlayerJoinEvent> join([&](falcon::PlayerJoinEvent &event) {
                require(event.player().name() == "Newcomer" && event.messageIsDefault()
                                && event.message().find("Newcomer joined the game") != std::string::npos
                                && !event.isCancellable(),
                        "who joins");
                event.setMessage("welcome Newcomer");
                require(!event.messageIsDefault(), "the message is still the game's");
            });
            Watch<falcon::PlayerJoinAfterEvent> joined([&](falcon::PlayerJoinAfterEvent &event) {
                same(event.player().name(), std::string("Newcomer"), "who joined");
            });
            Watch<falcon::PlayerSpawnEvent> spawned([&](falcon::PlayerSpawnEvent &event) {
                require(event.player().name() == "Newcomer" && event.initialSpawn(), "who spawned");
            });
            SetLocalPlayerAsInitializedPacket ready;
            ready.handle(connection.mId, server.mOwner);
            join.expect(1, "the join");
            joined.expect(1, "the join after it");
            spawned.expect(1, "the first spawn");
            require(server.lastSent((uint32_t) MinecraftPacketIds::Text, "Newcomer").mBody.find("welcome Newcomer")
                            != std::string::npos,
                    "the plugin's message was not sent");

            // what a plugin puts on the player here is part of the save that follows
            Watch<falcon::PlayerDataPrepareEvent> prepare([&](falcon::PlayerDataPrepareEvent &event) {
                require(event.player().name() == "Newcomer" && !event.isLeaving(), "who is about to be read");
                event.player().inventory().setArmor(falcon::ArmorSlot::Feet, *falcon::Item::create("diamond_boots"));
            });
            Watch<falcon::PlayerDataSaveEvent> save([&](falcon::PlayerDataSaveEvent &event) {
                require(event.player().name() == "Newcomer" && event.name() == "Newcomer" && !event.data().empty(),
                        "what is saved");
                const std::vector<uint8_t> bytes = event.data();
                ReadOnlyBinaryStream stream(std::string(bytes.begin(), bytes.end()));
                Tag data = NbtIo::readTag(stream, NbtVariant::LittleEndian);
                data.putString("SurfaceMark", "kept");
                BinaryStream changed;
                NbtIo::writeTag(changed, data, NbtVariant::LittleEndian);
                const std::string buffer = changed.getBuffer();
                event.setData(std::vector<uint8_t>(buffer.begin(), buffer.end()));
            });
            const Tag saved = ServerTickProbe::writePlayerData(server.mOwner, *player);
            save.expect(1, "the save");
            prepare.expect(1, "the reading of a player");
            BinaryStream written;
            NbtIo::writeTag(written, saved, NbtVariant::LittleEndian);
            require(written.getBuffer().find("minecraft:diamond_boots") != std::string::npos,
                    "what a plugin gave before the save is not in it");
            same(saved.getString("SurfaceMark"), std::string("kept"), "what the plugin wrote in the save");

            Watch<falcon::PlayerQuitEvent> quit([&](falcon::PlayerQuitEvent &event) {
                require(event.player().name() == "Newcomer" && event.messageIsDefault()
                                && event.reason() == "gone fishing"
                                && event.message().find("Newcomer left the game") != std::string::npos,
                        "who leaves: " + event.reason());
                event.setMessage("bye Newcomer");
            });
            Watch<falcon::PlayerLeaveAfterEvent> left([&](falcon::PlayerLeaveAfterEvent &event) {
                same(event.name(), std::string("Newcomer"), "who left");
                (void) event.player();
            });
            static_cast<NetworkHandler::Listener &>(server.mOwner)
                    .onConnectionClosed(connection.mId, DisconnectFailReason::Disconnected, "gone fishing");
            quit.expect(1, "the leave");
            left.expect(1, "the leave after it");
            require(server.lastSent((uint32_t) MinecraftPacketIds::Text).mBody.find("bye Newcomer")
                            != std::string::npos,
                    "the plugin's message was not sent to who stays");
            require(!falcon::Server::findPlayer("Newcomer"), "the player is still online");
        }

        void chunkSends(Server &server) {
            server.mPlayer.resetChunkStreaming();
            std::vector<std::pair<int32_t, int32_t>> sent;
            Watch<falcon::PlayerPostChunkSendEvent> send([&](falcon::PlayerPostChunkSendEvent &event) {
                require(event.player().name() == "Tester" && event.level().handle() == server.world().handle()
                                && event.player().hasChunk(event.chunkX(), event.chunkZ()),
                        "the chunk sent");
                sent.emplace_back(event.chunkX(), event.chunkZ());
            });
            server.mPlayer.setLastChunkPosition(0, 0);
            server.mPlayer.getChunkStreamState().mRadius = 1;
            server.tick(10);
            send.atLeastOnce("the chunks");
            std::sort(sent.begin(), sent.end());
            require(std::adjacent_find(sent.begin(), sent.end()) == sent.end(), "a chunk was sent twice");
            require(std::find(sent.begin(), sent.end(), std::pair<int32_t, int32_t>(0, 0)) != sent.end(),
                    "the player's own chunk");
        }
    }

    std::vector<Case> loginEventCases() {
        return {{"connection", &connection}, {"attempts", &attempts}, {"pre-login", &preLogin},
                {"duplicates", &duplicates}, {"session", &session},   {"chunk-sends", &chunkSends},
                {"left-behind", &leftBehind}};
    }
}
