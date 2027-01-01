#include "PluginApiTestSupport.h"

#include "Core/Event/EventBus.h"
#include "Network/ConnectionDefinition.h"
#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/SpawnParticleEffectPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        void ticks(Server &server) {
            std::vector<uint64_t> heard;
            Watch<falcon::ServerTickEvent> tick([&](falcon::ServerTickEvent &event) { heard.push_back(event.tick()); });
            server.tick(3);
            tick.expect(3, "the ticks");
            require(heard[1] == heard[0] + 1 && heard[2] == heard[0] + 2, "the ticks do not follow");
        }

        void consoleCommands(Server &server) {
            bool refuse = true;
            Watch<falcon::ServerCommandEvent> command([&](falcon::ServerCommandEvent &event) {
                same(event.command(), std::string("tag Tester add one"), "the line");
                event.setCommand("tag Tester add two");
                event.setCancelled(refuse);
            });
            server.mOwner.executeConsoleCommand("tag Tester add one");
            require(server.player().entity().tags().empty(), "a refused command ran");
            refuse = false;
            server.mOwner.executeConsoleCommand("tag Tester add one");
            command.expect(2, "the commands");
            require(server.player().entity().tags() == std::vector<std::string>{"two"},
                    "the plugin's line did not run");
        }

        void weather(Server &server) {
            bool refuse = true;
            bool on = true;
            Watch<falcon::WeatherChangeEvent> rain([&](falcon::WeatherChangeEvent &event) {
                require(event.level().handle() == server.world().handle() && event.isRaining() == on, "the rain");
                event.setCancelled(refuse);
            });
            Watch<falcon::ThunderChangeEvent> thunder([&](falcon::ThunderChangeEvent &event) {
                require(event.level().handle() == server.world().handle() && event.isThundering() == on, "the thunder");
                event.setCancelled(refuse);
            });
            server.world().setRaining(true);
            rain.expect(1, "the refused rain");
            require(!server.world().isRaining(), "a refused rain falls");
            refuse = false;
            server.world().setRaining(true);
            rain.expect(1, "the rain");
            refuse = true;
            server.world().setThundering(true);
            thunder.expect(1, "the refused thunder");
            require(!server.world().isThundering(), "a refused thunder rolls");
            refuse = false;
            server.world().setThundering(true);
            thunder.expect(1, "the thunder");
            on = false;
            server.world().setThundering(false);
            thunder.expect(1, "the end of the thunder");
        }

        void worldSettings(Server &server) {
            require(falcon::Server::setDifficulty(falcon::Difficulty::Easy), "the difficulty was refused");
            Watch<falcon::WorldDifficultyChangeEvent> difficulty([&](falcon::WorldDifficultyChangeEvent &event) {
                require(event.level().handle() == server.world().handle() && event.difficulty() == 3
                                && event.previousDifficulty() == 1,
                        "the difficulties");
            });
            require(falcon::Server::setDifficulty(falcon::Difficulty::Hard), "the difficulty was refused");
            difficulty.expect(1, "the difficulty");

            Watch<falcon::SpawnChangeEvent> spawn([&](falcon::SpawnChangeEvent &event) {
                require(event.level().handle() == server.world().handle()
                                && event.previousSpawn() == falcon::BlockPos(500, 64, 500)
                                && event.level().spawnPosition() == falcon::Vec3(400, 70, 400),
                        "the spawns");
            });
            require(server.world().setSpawnPosition({400, 70, 400}), "the spawn was refused");
            spawn.expect(1, "the spawn");

            bool refuse = true;
            Watch<falcon::GameRuleChangeEvent> rule([&](falcon::GameRuleChangeEvent &event) {
                require(event.rule() == "randomtickspeed" && event.value() == "9"
                                && event.worldName() == falcon::Server::defaultWorld()
                                && event.level().handle() == server.world().handle(),
                        "the rule: " + event.rule() + " " + event.value());
                event.setCancelled(refuse);
            });
            const std::string before = server.world().gameRule("randomtickspeed").value_or("");
            require(!server.world().setGameRule("randomtickspeed", "9")
                            && server.world().gameRule("randomtickspeed") == before,
                    "a refused rule changed");
            refuse = false;
            require(server.world().setGameRule("randomtickspeed", "9")
                            && server.world().gameRule("randomtickspeed") == "9",
                    "the rule was refused");
            rule.expect(2, "the rules");
        }

        void soundsAndParticles(Server &server) {
            server.join("Listener", 7002, Vector3f(4.5f, 100, 4.5f));
            bool refuse = false;
            std::string only;
            Watch<falcon::WorldSoundEvent> sound([&](falcon::WorldSoundEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == falcon::Vec3(1, 100, 2)
                                && event.packetId() == (uint32_t) MinecraftPacketIds::PlaySound
                                && !event.packet().empty() && event.recipients() == "[7001]",
                        "the sound for " + event.recipients());
                event.setCancelled(refuse);
                if (!only.empty())
                    event.setRecipients(only);
            });
            const auto heard = [&](const std::string &name) {
                return server.sentCount((uint32_t) MinecraftPacketIds::PlaySound, name);
            };
            server.player().playSound("random.levelup", {1, 100, 2});
            require(heard("Tester") == 1 && heard("Listener") == 0, "who heard it");
            only = "[7002]";
            server.player().playSound("random.levelup", {1, 100, 2});
            require(heard("Tester") == 1 && heard("Listener") == 1, "the plugin's listeners did not hear it");
            refuse = true;
            server.player().playSound("random.levelup", {1, 100, 2});
            require(heard("Tester") == 1 && heard("Listener") == 1, "a refused sound was heard");
            sound.expect(3, "the sounds");

            refuse = false;
            only.clear();
            Watch<falcon::WorldParticleEvent> particle([&](falcon::WorldParticleEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == falcon::Vec3(1, 101, 2)
                                && event.packetId() == (uint32_t) MinecraftPacketIds::SpawnParticleEffect
                                && !event.packet().empty() && event.recipients().find("7001") != std::string::npos
                                && event.recipients().find("7002") != std::string::npos,
                        "the particle for " + event.recipients());
                event.setCancelled(refuse);
                event.setRecipients("[7002]");
            });
            const auto seen = [&](const std::string &name) {
                return server.sentCount((uint32_t) MinecraftPacketIds::SpawnParticleEffect, name);
            };
            server.world().spawnParticle("minecraft:heart_particle", {1, 101, 2});
            require(seen("Tester") == 0 && seen("Listener") == 1, "the plugin's viewers did not see it");
            refuse = true;
            server.world().spawnParticle("minecraft:heart_particle", {1, 101, 2});
            require(seen("Listener") == 1, "a refused particle was seen");
            particle.expect(2, "the particles");
        }

        void packets(Server &server) {
            const uint32_t text = (uint32_t) MinecraftPacketIds::Text;
            bool refuse = true;
            bool rewrite = false;
            TextPacket line;
            line.mType = TextPacket::Type::Chat;
            line.mSourceName = "Tester";
            line.mMessage = "hello";
            Watch<falcon::DataPacketReceiveEvent> receive([&](falcon::DataPacketReceiveEvent &event) {
                require(event.player().name() == "Tester" && event.packetId() == text && !event.data().empty()
                                && event.dataView().find("hello") != std::string_view::npos,
                        "the packet received");
                if (rewrite) {
                    std::string body(event.dataView());
                    body.replace(body.find("hello"), 5, "howdy");
                    event.setData(std::string_view(body));
                }
                event.setCancelled(refuse);
            });
            std::string said;
            Watch<falcon::PlayerChatEvent> chat([&](falcon::PlayerChatEvent &event) { said = event.message(); });
            server.receive(server.mPlayer, line);
            chat.expect(0, "a refused packet");
            refuse = false;
            server.receive(server.mPlayer, line);
            chat.expect(1, "the packet");
            rewrite = true;
            server.receive(server.mPlayer, line);
            receive.expect(3, "the packets received");
            same(said, std::string("howdy"), "the rewritten packet");

            refuse = true;
            rewrite = false;
            Watch<falcon::DataPacketSendEvent> send([&](falcon::DataPacketSendEvent &event) {
                if (event.packetId() != text)
                    return;
                require(event.player().name() == "Tester" && event.dataView().find("secret") != std::string_view::npos,
                        "the packet sent");
                if (rewrite) {
                    std::string body(event.dataView());
                    body.replace(body.find("secret"), 6, "public");
                    const std::vector<uint8_t> bytes(body.begin(), body.end());
                    event.setData(bytes);
                }
                event.setCancelled(refuse);
            });
            std::string last;
            const auto after = [&] {
                // what is left once every listener answered
                Watch<falcon::DataPacketSendEvent> monitor(
                        [&](falcon::DataPacketSendEvent &event) {
                            last = event.isCancelled() ? "refused" : std::string(event.dataView());
                        },
                        falcon::EventPriority::Monitor);
                server.player().sendMessage("secret");
                monitor.atLeastOnce("the message");
            };
            after();
            same(last, std::string("refused"), "a refused packet");
            refuse = false;
            rewrite = true;
            after();
            require(last.find("public") != std::string::npos, "the packet was not rewritten");
            send.expect(2, "the packets sent");
        }

        void chunks(Server &server) {
            const falcon::Level nether = *falcon::Server::level(falcon::Dimension::Nether);
            std::vector<std::string> heard;
            const auto write = [&](const char *what, const falcon::Level &level, int32_t x, int32_t z) {
                require(level.handle() == nether.handle() && x == 4 && z == -3,
                        std::string(what) + " of another chunk");
                heard.emplace_back(what);
            };
            Watch<falcon::ChunkLoadEvent> load([&](falcon::ChunkLoadEvent &event) {
                write("load", event.level(), event.chunkX(), event.chunkZ());
                require(event.isNewChunk(), "a generated chunk is old");
            });
            Watch<falcon::ChunkPopulateEvent> populate([&](falcon::ChunkPopulateEvent &event) {
                write("populate", event.level(), event.chunkX(), event.chunkZ());
                require(event.isNewChunk(), "a populated chunk is old");
            });
            Watch<falcon::ChunkUnloadEvent> unload([&](falcon::ChunkUnloadEvent &event) {
                write("unload", event.level(), event.chunkX(), event.chunkZ());
            });
            Level &level = *reinterpret_cast<Level *>(nether.handle());
            level.setOwner(&server.mOwner);
            LevelChunk fresh(4, -3);
            fresh.setPopulated(true);
            LevelPersistenceProbe::generated(level, std::move(fresh));
            load.expect(1, "the loads");
            populate.expect(1, "the populations");
            level.peekChunkPtr(4, -3)->clearDirty();
            level.releaseChunkIfUnused(4, -3);
            level.processChunkUnloads();
            unload.expect(1, "the unloads");
            require(heard == std::vector<std::string>{"load", "populate", "unload"}, "the order of a chunk's events");
        }

        void plugins(Server &server) {
            std::vector<std::string> states;
            Watch<falcon::PluginEnableEvent> enable([&](falcon::PluginEnableEvent &event) {
                states.push_back("+" + event.pluginName() + " " + event.pluginVersion());
            });
            Watch<falcon::PluginDisableEvent> disable([&](falcon::PluginDisableEvent &event) {
                states.push_back("-" + event.pluginName() + " " + event.pluginVersion());
            });
            PluginManager &manager = server.mOwner.getPluginManager();
            auto &loaded = const_cast<std::vector<std::unique_ptr<LoadedPlugin>> &>(manager.getPlugins());
            loaded.push_back(std::make_unique<LoadedPlugin>());
            loaded.back()->mDescription.mName = "Other";
            loaded.back()->mDescription.mVersion = "0.1.0";
            loaded.back()->mDescription.mRuntime = "native";
            manager.enableAll();
            manager.disableAll();
            require(states == std::vector<std::string>{"+Other 0.1.0", "-Other 0.1.0"},
                    "the plugins that came and went");
            loaded.clear();
        }

        // the update check asks GitHub: what it found is handed over here
        void updateNotice(Server &server) {
            Watch<falcon::UpdateNotifyEvent> notice([](falcon::UpdateNotifyEvent &event) {
                same(event.release(), std::string("9.9.9"), "the release");
            });
            UpdateNotifyAfterEvent found("9.9.9");
            server.mOwner.getEventBus().after().mUpdateNotify.emit(found);
            notice.expect(1, "the notice");
        }

        // last: starting a server closes the registration of custom content for good
        void startAndStop(Server &server) {
            Watch<falcon::ServerStartedEvent> started([&](falcon::ServerStartedEvent &event) {
                require(!event.isCancellable() && !falcon::Server::defaultWorld().empty(), "the started server");
            });
            Watch<falcon::ServerStoppingEvent> stopping([&](falcon::ServerStoppingEvent &event) {
                require(!event.isCancellable() && falcon::Server::findPlayer("Tester").has_value(),
                        "the players left already");
            });
            ConnectionDefinition definition = ConnectionDefinition::createFromPorts(0, 0, 20);
            definition.mIPv4Address = "127.0.0.1";
            definition.mNeedsHostDiscovery = false;
            require(server.mOwner.startServerListening(definition), "the server did not start");
            started.expect(1, "the start");
            server.mOwner.stopServerListening();
            stopping.expect(1, "the stop");
        }
    }

    std::vector<Case> serverEventCases() {
        return {{"ticks", &ticks},
                {"console-commands", &consoleCommands},
                {"weather", &weather},
                {"world-settings", &worldSettings},
                {"sounds-and-particles", &soundsAndParticles},
                {"packets", &packets},
                {"chunks", &chunks},
                {"plugins", &plugins},
                {"update-notice", &updateNotice},
                {"start-and-stop", &startAndStop}};
    }
}
