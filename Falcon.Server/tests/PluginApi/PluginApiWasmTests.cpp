#include "PluginApiWasmGuest.h"

#include "BuildInfo.h"
#include "Core/Archive/ZipArchive.h"
#include "Falcon/Plugin/PluginEvent.h"
#include "Falcon/Plugin/WasmServiceValues.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/VirtualContainerClosePacket.h"
#include "Protocol/Packets/VirtualContainerOpenPacket.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Structure/McStructure.h"

#include <cstring>

// the same functions through WebAssembly: what the guest gets is what the C table gives, and what it does happens
namespace PluginApiTests {
    namespace {
        using Guest = WasmGuest;
        using Value = WitValue;
        using Export = WasmPlugin::Export;

        const Value NOTHING;
        const int64_t PLAYER = 7001;

        template <typename... Parts>
        Value rec(Parts &&...parts) {
            return Value::of(std::forward<Parts>(parts)...);
        }

        Value at(int32_t x, int32_t y, int32_t z) {
            return rec(x, y, z);
        }

        Value vec(double x, double y, double z) {
            return rec(x, y, z);
        }

        Value make(Guest &guest, const std::string &item, uint32_t count = 1) {
            const Value handle = guest("item-create", item, count);
            require(handle.present(), item + " was not made");
            return handle;
        }

        std::string nameOf(Guest &guest, const Value &item) {
            return item.present() ? guest("item-identifier", item).text() : "";
        }

        void server(Server &server) {
            Guest guest(server);
            guest.is("Guest", "plugin-name");
            require(guest("plugin-data-folder").text().find("Guest") != std::string::npos, "the folder of the guest");
            guest.is(FalconBuildInfo::kVersion, "server-version");
            guest.is(R"({"value":{"a":1},"lines":[1,2]})", "config-read", FALCON_CONFIG_YAML, "# one\na: 1\n");
            guest.is(R"({"text":"a = 1\n"})", "config-write", FALCON_CONFIG_TOML, R"({"value":{"a":1}})");
            guest("log", 1, "a line of the guest");
            guest.is(1, "online-player-count");
            guest.is(PLAYER, "online-player", 0);
            guest.is(NOTHING, "online-player", 1);
            guest.is(PLAYER, "find-player", "Tester");
            guest.is(NOTHING, "find-player", "Nobody");
            guest.is(PLAYER, "server-entity", PLAYER);
            guest.is(NOTHING, "server-entity", 99);
            guest("broadcast-message", "to all of you");
            require(server.sent<TextPacket>().mMessage == "to all of you", "the broadcast");

            guest.is(1, "server-set-difficulty", FALCON_DIFFICULTY_HARD);
            guest.is(FALCON_DIFFICULTY_HARD, "server-difficulty");
            guest.is(falcon::Server::blockNetworkId("stone"), "server-block-network-id", "stone", NOTHING);
            guest.is(falcon::Server::blockNetworkId("oak_log", R"({"pillar_axis":"x"})"), "server-block-network-id",
                     "oak_log", R"({"pillar_axis":"x"})");
            guest.is(rec("Iron Pickaxe", 1, 250, 3, 5, falcon::Server::itemInfo("iron_pickaxe")->attackDamage, 0, 0, 0,
                         0, 0.0),
                     "server-item-info", "iron_pickaxe");
            guest.is(NOTHING, "server-item-info", "nothing");
            const auto stone = *falcon::Server::blockInfo("stone");
            guest.is(rec("Stone", 1.5, (double) stone.blastResistance, 3, stone.toolTier, 0, 0, 1, 0, 0, 64),
                     "server-block-info", "stone");
            guest.is(NOTHING, "server-block-info", "nothing");

            guest.is(1, "server-ban", "Griefer", "why", "the guest");
            guest.is(1, "server-is-banned", "Griefer");
            guest.is(1, "server-ban-count");
            guest.is("griefer", "server-banned-name", 0);
            guest.is(NOTHING, "server-banned-name", 1);
            guest.is(1, "server-pardon", "Griefer");
            guest.is(0, "server-pardon", "Griefer");
            guest.is(1, "server-mute", "Loud", 60, "noise", "the guest");
            guest.is(1, "server-is-muted", "Loud");
            guest.is(1, "server-mute-count");
            require(guest("server-muted-name", 0).present(), "the muted name");
            guest.is(1, "server-unmute", "Loud");
            guest.is(1, "server-ban-ip", "203.0.113.9", "why", "the guest");
            guest.is(1, "server-is-ip-banned", "203.0.113.9");
            guest.is(1, "server-ip-ban-count");
            guest.is("203.0.113.9", "server-banned-ip", 0);
            guest.is(1, "server-pardon-ip", "203.0.113.9");
            guest.is(1, "server-allow-list-add", "Friend");
            guest.is(1, "server-allow-list-count");
            guest.is("Friend", "server-allow-list-name", 0);
            guest("server-set-allow-list-enabled", true);
            guest.is(1, "server-allow-list-enabled");
            guest("server-set-allow-list-enabled", false);
            guest.is(1, "server-allow-list-remove", "Friend");
            guest("server-set-motd", "Surface");
            guest.is("Surface", "server-motd");
            guest.is(1, "server-set-max-players", 33);
            guest.is(33, "server-max-players");
            guest.is(falcon::Server::tps(), "server-tps");
            guest.is(falcon::Server::millisecondsPerTick(), "server-milliseconds-per-tick");
            guest.is(1, "server-plugin-count");
            guest.is("Guest", "server-plugin-name", 0);
            guest.is("3.2.1", "server-plugin-version", "Guest");
            guest.is(1, "server-plugin-enabled", "Guest");
            guest.is(0, "server-plugin-enabled", "Another");
            guest("server-shutdown");
            require(ServerTickProbe::isStopping(server.mOwner), "the server does not stop");
        }

        void players(Server &server) {
            Guest guest(server);
            const falcon::Player player = server.player();
            guest.is("Tester", "player-name", PLAYER);
            guest.is("", "player-name", 99);
            guest("player-set-operator", PLAYER, true);
            guest.is(1, "player-is-operator", PLAYER);
            guest("player-set-operator", PLAYER, false);
            guest.is(0, "player-is-operator", PLAYER);
            guest.is(PLAYER, "player-entity", PLAYER);
            guest.is(PLAYER, "entity-player", PLAYER);
            guest("player-set-game-mode", PLAYER, FALCON_GAME_MODE_CREATIVE);
            guest.is(FALCON_GAME_MODE_CREATIVE, "player-game-mode", PLAYER);
            guest("player-set-game-mode", PLAYER, FALCON_GAME_MODE_SURVIVAL);
            guest.is(player.xuid(), "player-xuid", PLAYER);
            guest.is(player.uuid(), "player-uuid", PLAYER);
            guest.is(player.address(), "player-address", PLAYER);
            guest.is(player.language(), "player-language", PLAYER);
            guest.is(player.deviceOs(), "player-device-os", PLAYER);
            guest.is(player.protocolVersion(), "player-protocol-version", PLAYER);
            guest.is(player.uniqueId(), "player-unique-id", PLAYER);
            guest.is(player.viewDistance(), "player-view-distance", PLAYER);
            guest.is(-1, "player-ping", 99);
            guest.is(player.ping(), "player-ping", PLAYER);
            guest.is(1, "player-has-chunk", PLAYER, 0, 0);
            guest.is(0, "player-has-chunk", PLAYER, 90, 0);
            guest.is(1, "player-set-name-tag", PLAYER, "Queen");
            guest.is("Queen", "entity-name-tag", PLAYER);

            guest("player-set-food", PLAYER, 11.0);
            guest.is(11.0, "player-food", PLAYER);
            server.mPlayer.setSaturation(3);
            guest.is(3.0, "player-saturation", PLAYER);
            server.mPlayer.setExhaustion(1.5f);
            guest.is(1.5, "player-exhaustion", PLAYER);
            guest("player-set-xp-level", PLAYER, 0);
            guest.is(10, "player-add-experience", PLAYER, 10);
            guest.is(1, "player-xp-level", PLAYER);
            guest.is(3, "player-experience", PLAYER, FALCON_XP_AT_LEVEL);
            guest.is(5, "player-add-levels", PLAYER, 4);

            guest("player-set-allow-flight", PLAYER, true);
            guest.is(1, "player-allow-flight", PLAYER);
            guest("player-set-flying", PLAYER, true);
            guest.is(1, "player-is-flying", PLAYER);
            guest.is(1, "player-set-fly-speed", PLAYER, 0.125);
            guest.is(0.125, "player-fly-speed", PLAYER);
            guest.is(1, "player-set-scale", PLAYER, 0.5);
            guest.is(0.5, "player-scale", PLAYER);

            const Value nether = guest("server-level", FALCON_DIMENSION_NETHER);
            guest.is(1, "player-set-spawn-point", PLAYER, nether, at(3, 90, -4));
            guest.is(rec(at(3, 90, -4), FALCON_DIMENSION_NETHER), "player-spawn-point", PLAYER);
            guest("player-clear-spawn-point", PLAYER);
            guest.is(NOTHING, "player-spawn-point", PLAYER);

            const std::string pixels(64 * 64 * 4, '\x7f');
            guest.is(1, "player-set-skin", PLAYER, "guest.skin", rec(64, 64, pixels));
            guest.is("guest.skin", "player-skin-id", PLAYER);
            guest.is(rec(64, 64, pixels), "player-skin-image", PLAYER);

            const Value pearl = make(guest, "ender_pearl");
            guest.is(1, "player-start-item-cooldown", PLAYER, pearl, 20);
            guest.is(20, "player-item-cooldown", PLAYER, pearl);

            server.join("Viewer", 7002, Vector3f(4.5f, 100, 4.5f));
            guest("player-spawn-to", PLAYER, 7002);
            guest.is(1, "player-is-spawned-to", PLAYER, 7002);
            guest("player-despawn-from", PLAYER, 7002, true);
            guest.is(0, "player-is-spawned-to", PLAYER, 7002);
            guest("player-spawn-to", PLAYER, 7002);
            guest("player-set-visible-to", PLAYER, 7002, false);
            guest.is(0, "player-is-spawned-to", PLAYER, 7002);

            const Value bot = guest("server-spawn-simulated-player", "Bot",
                                    guest("server-level", FALCON_DIMENSION_OVERWORLD), vec(4.5, 100, 4.5), 90.0,
                                    FALCON_GAME_MODE_CREATIVE);
            require(bot.present() && falcon::Server::findPlayer("Bot").has_value(), "no simulated player");
            guest.is(1, "player-is-simulated", bot);
            guest.is(1, "player-remove-simulated", bot);
            guest.is(0, "player-remove-simulated", PLAYER);

            guest.is(1, "player-set-chat-style", PLAYER, FALCON_CHAT_NAME_PREFIX, "[G] ");
            guest.is("[G] ", "player-chat-style", PLAYER, FALCON_CHAT_NAME_PREFIX);
            guest.is(1, "player-chat", PLAYER, "hello");
            require(server.lastSent((uint32_t) MinecraftPacketIds::Text).mBody.find("hello") != std::string::npos,
                    "the line was not said");
            guest("player-set-operator", PLAYER, true);
            guest.is(1, "player-execute-command", PLAYER, "tag @s add guest");
            guest.is(1, "entity-has-tag", PLAYER, "guest");

            server.mPlayer.getInputState().mInputMode = 3;
            server.mPlayer.getInputState().mJumpHeld = true;
            server.mPlayer.getInputState().mMoveX = -1;
            server.mPlayer.getInputState().mMoveY = 0.5f;
            guest.is(FALCON_INPUT_MODE_GAMEPAD, "player-input-mode", PLAYER);
            guest.is(1, "player-button-pressed", PLAYER, FALCON_BUTTON_JUMP);
            guest.is(0, "player-button-pressed", PLAYER, FALCON_BUTTON_SNEAK);
            guest.is(rec(-1.0, 0.5), "player-movement-vector", PLAYER);

            guest.is(1, "player-transfer", PLAYER, "example.org", 19133);
            guest("player-kick", 7002, "enough");
            server.flush();
            require(server.lastSent((uint32_t) MinecraftPacketIds::Transfer).mBody.find("example.org")
                            != std::string::npos,
                    "the transfer");
            require(server.lastSent((uint32_t) MinecraftPacketIds::Disconnect, "Viewer").mBody.find("enough")
                            != std::string::npos,
                    "the kick");
        }

        // what a player is shown: each call leaves a packet that holds what the guest said
        void screens(Server &server) {
            Guest guest(server);
            const falcon::Entity pig = server.spawn("pig", {6.5, 100, 7.5});
            const auto pigId = (int64_t) pig.runtimeId();
            const auto shows = [&](const Value &expected, MinecraftPacketIds packet, const std::string &text,
                                   const std::string &function, auto &&...arguments) {
                server.mSent.clear();
                guest.is(expected, function, std::forward<decltype(arguments)>(arguments)...);
                server.flush();
                require(server.lastSent((uint32_t) packet).mBody.find(text) != std::string::npos,
                        function + " sent something else");
            };
            using Id = MinecraftPacketIds;
            shows(NOTHING, Id::Text, "private", "player-send-message", PLAYER, "private");
            shows(1, Id::Text, "popup", "player-send-text", PLAYER, FALCON_TEXT_POPUP, "popup");
            shows(1, Id::ToastRequest, "done", "player-send-toast", PLAYER, "Well", "done");
            shows(NOTHING, Id::SetTitle, "", "player-send-title", PLAYER, "Big", "small");
            shows(NOTHING, Id::SetTitle, "bar", "player-send-action-bar", PLAYER, "bar");
            shows(1, Id::SetTitle, "", "player-send-title-timed", PLAYER, "Timed", "sub", 1, 2, 3);
            guest.is(0, "player-send-title-timed", PLAYER, "Timed", NOTHING, -1, 2, 3);

            guest.is(0, "player-has-scoreboard", PLAYER);
            shows(1, Id::SetScore, "two", "player-send-scoreboard", PLAYER, "Title", rec("one", "two"));
            guest.is(1, "player-has-scoreboard", PLAYER);
            shows(1, Id::SetScore, "deux", "player-set-scoreboard-line", PLAYER, 1, "deux");
            guest.is(1, "player-remove-scoreboard", PLAYER);
            guest.is(0, "player-has-scoreboard", PLAYER);

            const Value bar = guest("player-add-boss-bar", PLAYER, "Boss", 0.5, 2);
            require(bar.integer() != 0, "no boss bar");
            server.tick();
            require(server.lastSent((uint32_t) Id::BossEvent).mBody.find("Boss") != std::string::npos, "the boss bar");
            guest.is(1, "player-update-boss-bar", PLAYER, bar, "Weaker", 0.25, 3);
            server.tick();
            guest.is(1, "player-remove-boss-bar", PLAYER, bar);
            guest.is(0, "player-remove-boss-bar", PLAYER, bar);

            shows(1, Id::SetHud, "", "player-set-hud-visible", PLAYER, false, rec(FALCON_HUD_HOTBAR));
            guest.is(1, "player-is-hud-element-hidden", PLAYER, FALCON_HUD_HOTBAR);
            shows(1, Id::SetHud, "", "player-set-hud-visible", PLAYER, true, NOTHING);
            guest.is(0, "player-is-hud-element-hidden", PLAYER, FALCON_HUD_HOTBAR);
            shows(0, Id::PlayerFog, "fog_hell", "player-push-fog", PLAYER, "minecraft:fog_hell", "a");
            guest.is(1, "player-push-fog", PLAYER, "minecraft:fog_ocean", NOTHING);
            guest.is("minecraft:fog_ocean", "player-pop-fog", PLAYER, NOTHING);
            guest.is(1, "player-remove-fog", PLAYER, "a");
            guest.is(-1, "player-push-fog", 99, "minecraft:fog_hell", NOTHING);

            shows(1, Id::CameraInstruction, "", "player-set-camera", PLAYER, "minecraft:free", vec(1, 110, 2),
                  vec(30, 90, 0), 1.5, FALCON_CAMERA_EASE_LINEAR);
            guest.is(0, "player-set-camera", PLAYER, "minecraft:nothing", NOTHING, NOTHING, 0.0, 0);
            shows(1, Id::CameraInstruction, "", "player-set-camera-facing", PLAYER, "minecraft:free", vec(1, 105, 1),
                  NOTHING, pigId, 0.0, FALCON_CAMERA_EASE_LINEAR);
            shows(1, Id::CameraInstruction, "", "player-fade-camera", PLAYER, 0.5, 1.0, 2.0, 0xff8000);
            guest.is(0, "player-fade-camera", PLAYER, -0.5, 1.0, 2.0, 0xff8000);
            shows(1, Id::CameraInstruction, "", "player-set-camera-fov", PLAYER, 70.0, 1.0, 0);
            shows(1, Id::CameraInstruction, "", "player-attach-camera", PLAYER, pigId);
            shows(1, Id::CameraInstruction, "", "player-attach-camera", PLAYER, NOTHING);
            shows(NOTHING, Id::CameraInstruction, "", "player-clear-camera", PLAYER);
            shows(1, Id::CameraShake, "", "player-shake-camera", PLAYER, 2.0, 1.5, FALCON_CAMERA_SHAKE_ROTATIONAL);
            shows(1, Id::CameraShake, "", "player-stop-camera-shake", PLAYER);

            shows(1, Id::UpdateClientInputLocks, "", "player-set-input-permission", PLAYER, FALCON_INPUT_JUMP, false);
            guest.is(0, "player-input-permission", PLAYER, FALCON_INPUT_JUMP);
            guest.is(1, "player-input-permission", PLAYER, FALCON_INPUT_CAMERA);
            guest.is(-1, "player-input-permission", PLAYER, 3);

            shows(NOTHING, Id::PlaySound, "random.levelup", "player-play-sound", PLAYER, "random.levelup",
                  vec(1, 100, 2), 0.5, 1.5);
            shows(NOTHING, Id::StopSound, "random.levelup", "player-stop-sound", PLAYER, "random.levelup");
            shows(NOTHING, Id::StopSound, "", "player-stop-sound", PLAYER, NOTHING);
            shows(NOTHING, Id::SpawnParticleEffect, "heart", "player-spawn-particle", PLAYER,
                  "minecraft:heart_particle", vec(1, 101, 2));
            shows(1, Id::LevelEventGeneric, "record.cat", "player-play-music", PLAYER, "record.cat", 0.5, 2.0, true,
                  false);
            shows(1, Id::LevelEventGeneric, "", "player-stop-music", PLAYER, 1.0);

            shows(1, Id::Animate, std::string("\x01\x02\x00", 3), "player-send-packet", PLAYER, (uint32_t) Id::Animate,
                  std::string("\x01\x02\x00", 3));
            shows(1, Id::AvailableCommands, "", "player-send-commands", PLAYER);
            shows(1, Id::UpdateBlock, "", "player-send-block", PLAYER, at(5, 102, 5), 0, "glass", NOTHING);
            guest.is(0, "player-send-block", PLAYER, at(5, 102, 5), 0, "nothing", NOTHING);
            shows(1, Id::UpdateBlock, "", "player-reset-block", PLAYER, at(5, 102, 5));
            require(guest("player-send-form", PLAYER, R"({"type":"form","title":"T","content":"","buttons":[]})")
                                    .integer()
                            != 0,
                    "no form");
            server.flush();
            shows(1, Id::ClientboundCloseForm, "", "player-close-forms", PLAYER);
        }

        void windows(Server &server) {
            Guest guest(server);
            std::vector<std::pair<Export, uint64_t>> closes;
            guest.handle([&](const Guest::Callback &callback) -> uint64_t {
                same(callback.mArguments[1], (uint64_t) PLAYER, "who closed");
                closes.emplace_back(callback.mExport, callback.mArguments[0]);
                return 0;
            });
            const Value window = guest("player-open-window", PLAYER, rec(0, at(2, 102, 2), 0, 27, 41));
            require(window.integer() != 0, "no window");
            guest.is(1, "player-set-window-item", PLAYER, window, 26, make(guest, "diamond", 5));
            const Value diamonds = guest("player-window-item", PLAYER, window, 26);
            guest.is(5, "item-count", diamonds);
            guest.is(1, "player-set-window-item", PLAYER, window, 26, NOTHING);
            guest.is(1, "item-is-empty", guest("player-window-item", PLAYER, window, 26));
            guest.is(NOTHING, "player-window-item", PLAYER, 99, 26);
            guest("player-close-window", PLAYER, window);
            require(closes == std::vector<std::pair<Export, uint64_t>>{{Export::WindowClose, 41}},
                    "the window's close");

            guest.is(0, "container-create", 0);
            const Value container = guest("container-create", 54);
            guest.is(54, "container-size", container);
            guest.is(1, "container-set-item", container, 53, make(guest, "diamond", 5));
            guest.is(5, "item-count", guest("container-item", container, 53));
            guest.is(0, "container-set-item", container, 54, NOTHING);
            guest.is(1, "player-supports-containers", PLAYER);
            server.mPlayer.setSpawnChunksReady(true);
            InventoryManager &inventories = server.mPlayer.getInventoryManager();
            inventories.onClientRemoveWindow((int) window.integer());
            guest.is(FALCON_CONTAINER_OPENED, "player-open-container", PLAYER, container, "Menu", 42);
            guest.is(1, "player-close-container", PLAYER, container);
            inventories.onClientCloseVirtualContainer(server.sent<VirtualContainerOpenPacket>().mSessionId,
                                                      VirtualContainerCloseCause::UserClosed);
            require(closes.size() == 2 && closes[1] == std::pair<Export, uint64_t>{Export::ContainerClose, 42},
                    "the container's close");
            const Value chest = guest("player-open-container-window", PLAYER, container,
                                      rec(0, at(2, 102, 2), 0, 0, 43));
            require(chest.integer() != 0, "no window of the container");
            guest.is(1, "container-destroy", container);
            guest.is(0, "container-size", container);
            require(closes.size() == 3 && closes[2] == std::pair<Export, uint64_t>{Export::WindowClose, 43},
                    "the last close");
        }

        void entities(Server &server) {
            Guest guest(server);
            const Value world = guest("server-level", FALCON_DIMENSION_OVERWORLD);
            const Value pig = guest("level-spawn-entity", world, "pig", vec(6.5, 100, 6.5));
            require(pig.present(), "no pig");
            const falcon::Entity body = *falcon::Server::entity((uint64_t) pig.integer());
            guest.is("minecraft:pig", "entity-type", pig);
            guest.is(pig, "entity-runtime-id", pig);
            guest.is(FALCON_DIMENSION_OVERWORLD, "level-dimension", guest("entity-level", pig));
            guest.is(vec(6.5, 100, 6.5), "entity-position", pig);
            guest.is(vec(0, 0, 0), "entity-position", 99);
            guest.is(32.0, "entity-distance-squared", pig, PLAYER);
            guest.is(-1.0, "entity-distance-squared", pig, 99);
            guest.is((double) body.width(), "entity-width", pig);
            guest.is((double) body.height(), "entity-height", pig);
            guest.is(1, "entity-set-rotation", pig, 10.0, 45.0);
            require(guest("entity-rotation", pig)[1] == 45.0, "the rotation");
            guest.is(1, "entity-look-at", pig, vec(6.5, 100, 16.5));
            guest.is(1, "entity-state", PLAYER, FALCON_ENTITY_STATE_ON_GROUND);
            guest.is(0, "entity-state", PLAYER, FALCON_ENTITY_STATE_SNEAKING);
            guest.is(-1, "entity-state", PLAYER, 99);
            guest("entity-set-motion", pig, vec(0.25, 0.5, 0));
            guest.is(vec(0.25, 0.5, 0), "entity-motion", pig);
            guest.is(1, "entity-apply-impulse", pig, vec(0.25, 0, 0));
            guest.is(vec(0.5, 0.5, 0), "entity-motion", pig);
            guest.is(1, "entity-apply-knockback", pig, 1.0, 0.0, 0.25);
            guest("entity-teleport", pig, NOTHING, vec(7.5, 100, 6.5));
            guest.is(vec(7.5, 100, 6.5), "entity-position", pig);
            guest("entity-teleport", pig, world, vec(8.5, 100, 6.5));
            guest.is(1, "entity-teleport-with-rotation", pig, world, vec(6.5, 100, 6.5), vec(20, 30, 30));
            guest.is(vec(20, 30, 30), "entity-rotation", pig);

            guest.is(1, "entity-set-max-health", pig, 50.0);
            guest.is(50.0, "entity-max-health", pig);
            guest("entity-set-health", pig, 40.0);
            guest.is(40.0, "entity-health", pig);
            guest.is(1, "entity-damage", pig, 4.0, "magic", NOTHING);
            guest.is(36.0, "entity-health", pig);
            require(guest("entity-immunity-ticks", pig).integer() > 0, "no immunity");
            guest("entity-set-immunity-ticks", pig, 0);
            guest.is(0, "entity-immunity-ticks", pig);
            guest.is(1, "entity-damage", pig, 4.0, NOTHING, PLAYER);
            guest("entity-set-on-fire", pig, 100);
            guest.is(1, "entity-is-on-fire", pig);
            guest("entity-set-invisible", pig, true);
            guest.is(1, "entity-is-invisible", pig);
            guest("entity-set-name-tag", pig, "Bacon");
            guest.is("Bacon", "entity-name-tag", pig);
            guest.is(1, "entity-play-animation", pig, "animation.pig.test");

            guest.is(1, "entity-add-effect", pig, FALCON_EFFECT_SPEED, 200, 1, false);
            guest.is(rec(FALCON_EFFECT_SPEED, 200, 1, 0, 0), "entity-effect", pig, FALCON_EFFECT_SPEED);
            guest.is(NOTHING, "entity-effect", pig, FALCON_EFFECT_HASTE);
            guest.is(1, "entity-effect-count", pig);
            guest.is(rec(FALCON_EFFECT_SPEED, 200, 1, 0, 0), "entity-effect-at", pig, 0);
            guest.is(1, "entity-remove-effect", pig, FALCON_EFFECT_SPEED);
            guest.is(1, "entity-add-effect", pig, FALCON_EFFECT_HASTE, 20, 0, true);
            guest("entity-clear-effects", pig);
            guest.is(0, "entity-effect-count", pig);

            require(guest("entity-attribute-count", pig).integer() > 0
                            && guest("entity-attribute-name", pig, 0).present(),
                    "no attributes");
            guest.is(1, "entity-set-attribute", pig, "minecraft:movement", 0.5);
            const falcon::Attribute movement = *body.attribute("minecraft:movement");
            guest.is(rec(0.5, movement.minimum, movement.maximum, movement.defaultValue), "entity-attribute", pig,
                     "minecraft:movement");
            guest.is(NOTHING, "entity-attribute", pig, "nothing");

            guest.is(1, "entity-set-data", pig, "key", "value");
            guest.is("value", "entity-data", pig, "key");
            guest.is(1, "entity-data-count", pig);
            guest.is("key", "entity-data-key", pig, 0);
            require(!body.data("key"), "the data of another plugin");
            const Value saved = guest("entity-nbt", pig);
            require(!saved.text().empty(), "nothing to save");
            guest.is(1, "entity-set-data", pig, "key", NOTHING);
            guest.is(NOTHING, "entity-data", pig, "key");
            guest.is(1, "entity-set-nbt", pig, saved);
            guest.is("value", "entity-data", pig, "key");

            guest.is(1, "entity-add-tag", pig, "boss");
            guest.is(1, "entity-has-tag", pig, "boss");
            guest.is(1, "entity-tag-count", pig);
            guest.is("boss", "entity-tag", pig, 0);
            guest.is(1, "entity-remove-tag", pig, "boss");
            const Value zombie = guest("level-spawn-entity", world, "zombie", vec(9.5, 100, 6.5));
            guest.is(1, "entity-set-attack-target", zombie, PLAYER);
            guest.is(PLAYER, "entity-attack-target", zombie);
            guest.is(1, "entity-set-attack-target", zombie, NOTHING);
            guest.is(NOTHING, "entity-attack-target", zombie);
            guest.is(1, "entity-set-equipment", zombie, FALCON_EQUIPMENT_HEAD, make(guest, "iron_helmet"));
            same(nameOf(guest, guest("entity-equipment", zombie, FALCON_EQUIPMENT_HEAD)), "minecraft:iron_helmet",
                 "the helmet");
            guest.is(1, "entity-set-equipment", zombie, FALCON_EQUIPMENT_HEAD, NOTHING);
            guest.is(NOTHING, "entity-equipment", zombie, FALCON_EQUIPMENT_HEAD);

            const Value boat = guest("level-spawn-entity", world, "boat", vec(6.5, 100, 9.5));
            guest.is(1, "entity-mount", PLAYER, boat);
            guest.is(boat, "entity-vehicle", PLAYER);
            guest.is(1, "entity-passenger-count", boat);
            guest.is(PLAYER, "entity-passenger", boat, 0);
            guest("entity-dismount", PLAYER);
            guest.is(NOTHING, "entity-vehicle", PLAYER);
            guest.is(1, "entity-mount", PLAYER, boat);
            guest("entity-eject-passengers", boat);
            guest.is(0, "entity-passenger-count", boat);

            server.tick();
            guest.is(1, "entity-has-component", zombie, "minecraft:movement");
            guest.is(1, "entity-set-component", zombie, "minecraft:scale", R"({"value":2.0})");
            guest.is(1, "entity-own-component-count", zombie);
            guest.is("minecraft:scale", "entity-own-component-name", zombie, 0);
            require(guest("entity-own-component", zombie, "minecraft:scale").text().find("2") != std::string::npos,
                    "the scale");
            guest.is(1, "entity-remove-component", zombie, "minecraft:scale");
            guest.is(1, "entity-set-component", zombie, "minecraft:movement", NOTHING);
            guest.is(0, "entity-has-component", zombie, "minecraft:movement");
            const Value bee = guest("level-spawn-entity", world, "bee", vec(6.5, 103, 6.5));
            guest.is(1, "entity-set-property", bee, "minecraft:has_nectar", "true");
            guest.is("true", "entity-property", bee, "minecraft:has_nectar");
            guest.is(1, "entity-reset-property", bee, "minecraft:has_nectar");
            guest.is("false", "entity-property", bee, "minecraft:has_nectar");
            const Value wolf = guest("level-spawn-entity", world, "wolf", vec(3.5, 100, 9.5));
            guest.is(1, "entity-trigger-event", wolf, "minecraft:become_angry");
            guest.is(0, "entity-trigger-event", wolf, "minecraft:no_such_event");
            guest.is(1, "entity-execute-command", zombie, "setblock ~ ~3 ~ gold_block");
            guest.is(-1, "entity-execute-command", zombie, "nosuchcommand");

            const Value dropped = guest("level-spawn-item", world, vec(6.5, 101, 2.5), make(guest, "diamond", 3),
                                        vec(0, 0.25, 0), 33);
            guest.is(33, "item-entity-pickup-delay", dropped);
            guest("item-entity-set-pickup-delay", dropped, 5);
            guest.is(5, "item-entity-pickup-delay", dropped);
            guest.is(3, "item-count", guest("item-entity-item", dropped));
            guest.is(NOTHING, "item-entity-item", zombie);

            guest("entity-kill", zombie);
            guest.is(0, "entity-is-alive", zombie);
            guest.is(1, "entity-is-alive", PLAYER);
            guest("entity-remove", bee);
            server.flush();
            guest.is(NOTHING, "server-entity", bee);
        }

        void levels(Server &server) {
            Guest guest(server);
            const Value world = guest("server-level", FALCON_DIMENSION_OVERWORLD);
            guest.is(server.world().name(), "level-name", world);
            guest.is(server.world().name(), "server-default-world-name");
            guest.is(1, "server-world-count");
            guest.is(server.world().name(), "server-world-name", 0);
            guest.is(FALCON_DIMENSION_THE_END, "level-dimension",
                     guest("world-level", server.world().name(), FALCON_DIMENSION_THE_END));
            guest.is(NOTHING, "world-level", "nowhere", FALCON_DIMENSION_OVERWORLD);
            guest.is(NOTHING, "server-level", 7);

            guest.is(1, "level-set-block", world, at(5, 100, 5), "oak_log", R"({"pillar_axis":"x"})");
            guest.is("minecraft:oak_log", "level-get-block", world, at(5, 100, 5));
            guest.is(R"({"pillar_axis":"x"})", "level-get-block-states", world, at(5, 100, 5));
            guest.is(0, "level-set-block", world, at(5, 100, 5), "nothing", NOTHING);
            guest.is(1, "level-set-block", world, at(3, 100, 9), "oak_stairs", NOTHING);
            guest.is(1, "level-set-block-layer", world, at(3, 100, 9), 1, "water", NOTHING);
            require(guest("level-get-block-layer", world, at(3, 100, 9), 1)[0] == "minecraft:water", "the water");
            guest.is(NOTHING, "level-get-block-layer", world, at(3, 100, 9), 2);
            guest.is(1, "level-break-block", world, at(5, 100, 5), true);
            guest.is(0, "level-break-block", world, at(5, 100, 5), true);
            guest.is(1, "level-is-chunk-loaded", world, 0, 0);
            guest.is(0, "level-is-chunk-loaded", world, 90, 90);
            guest.is(99, "level-highest-block-y", world, 1, 1);
            guest.is(-64, "level-min-height", world);
            guest.is(319, "level-max-height", world);
            guest.is(99, "level-top-block-y", world, 1, 1, true);
            guest.is(NOTHING, "level-top-block-y", world, 5000, 1, true);
            guest.is(server.world().biome({1, 100, 1}), "level-biome", world, at(1, 100, 1));
            guest.is(15, "level-light-level", world, at(5, 200, 5), true);
            guest.is(-1, "level-light-level", world, at(5000, 200, 5), true);

            guest("level-set-time", world, 6000);
            guest.is(6000, "level-time", world);
            guest("level-set-raining", world, true);
            guest.is(1, "level-is-raining", world);
            guest("level-set-thundering", world, true);
            guest.is(1, "level-is-thundering", world);
            guest("level-set-thundering", world, false);
            guest("level-set-raining", world, false);
            guest.is(1, "level-set-spawn-position", world, at(300, 70, 300));
            guest.is(vec(300, 70, 300), "level-spawn-position", world);
            require(guest("level-game-rule-count", world).integer() > 20
                            && guest("level-game-rule-name", world, 0).present(),
                    "the game rules");
            guest.is(1, "level-set-game-rule", world, "keepinventory", "true");
            guest.is("true", "level-game-rule", world, "keepinventory");
            guest.is(NOTHING, "level-game-rule", world, "nothing");

            const Value pig = guest("level-spawn-entity", world, "pig", vec(10.5, 100, 2.5));
            const Value hit = guest("level-raycast-block", world, vec(8.5, 105, 8.5), vec(0, -3, 0), 20.0, false,
                                    false);
            require(hit == rec(at(8, 99, 8), FALCON_FACE_UP, vec(8.5, 100, 8.5), 5.0), "the ray: " + hit.describe());
            guest.is(NOTHING, "level-raycast-block", world, vec(8.5, 105, 8.5), vec(0, -1, 0), 3.0, false, false);
            require(guest("level-raycast-entity", world, vec(6.5, 100.4, 2.5), vec(1, 0, 0), 10.0, NOTHING)[0] == pig,
                    "the ray at the pig");
            guest.is(NOTHING, "level-raycast-entity", world, vec(6.5, 100.4, 2.5), vec(1, 0, 0), 10.0, pig);
            guest.is(rec(pig), "level-entities-in-box", world, vec(10, 100, 2), vec(11, 101, 3));
            guest.is(3, "level-entity-count", world);
            require(guest("level-entity", world, 0).present() && !guest("level-entity", world, 3).present(),
                    "the entities");
            guest.is(rec(pig), "level-query-entities", world,
                     rec("pig", "", "", "", vec(0, 0, 0), -1.0, FALCON_ENTITY_SORT_NONE, 0, false));
            guest.is(rec(PLAYER), "level-query-entities", world,
                     rec("", "", "", "", vec(2.5, 100, 2.5), 1.0, FALCON_ENTITY_SORT_NEAREST, 1, false));
            guest.is(1, "level-set-block", world, at(5, 101, 5), "smooth_stone_slab", NOTHING);
            guest.is(rec(rec(vec(5, 101, 5), vec(6, 101.5, 6))), "level-collision-boxes", world, vec(5, 101, 5),
                     vec(6, 102, 6));

            const Value none = rec(rec(), rec(), false);
            const Value stone = rec(rec("stone"), rec(), false);
            guest.is(27, "level-fill-blocks", world, at(8, 110, 8), at(10, 112, 10), "stone", "", none);
            guest.is(-1, "level-fill-blocks", world, at(8, 110, 8), at(10, 112, 10), "nothing", "", none);
            const Value blocks = guest("level-get-blocks", world, at(8, 110, 8), at(10, 112, 10), stone);
            require(blocks.list().size() == 27 && blocks[0] == at(8, 110, 8), "the blocks found");
            guest.is(1, "level-clone-blocks", world, at(8, 110, 8), at(10, 112, 10), at(12, 110, 12), FALCON_CLONE_MOVE,
                     stone);
            guest.is("minecraft:stone", "level-get-block", world, at(14, 112, 14));
            guest.is("minecraft:air", "level-get-block", world, at(8, 110, 8));

            guest.is(1, "level-set-block", world, at(6, 100, 6), "chest", NOTHING);
            guest.is(27, "level-container-size", world, at(6, 100, 6));
            guest.is(1, "level-set-container-item", world, at(6, 100, 6), 26, make(guest, "diamond", 9));
            guest.is(9, "item-count", guest("level-container-item", world, at(6, 100, 6), 26));
            guest.is(1, "level-set-container-item", world, at(6, 100, 6), 26, NOTHING);
            guest.is(NOTHING, "level-container-item", world, at(6, 100, 6), 26);
            guest.is(1, "level-set-block", world, at(8, 100, 6), "standing_sign", NOTHING);
            guest.is(1, "level-set-sign-text", world, at(8, 100, 6), FALCON_SIGN_BACK, "back");
            guest.is("back", "level-sign-text", world, at(8, 100, 6), FALCON_SIGN_BACK);
            guest.is(NOTHING, "level-sign-text", world, at(6, 100, 6), FALCON_SIGN_BACK);

            const size_t drops = server.mOwner.getItemEntities().size();
            guest("level-drop-item", world, vec(2.5, 101, 9.5), make(guest, "emerald"));
            same(server.mOwner.getItemEntities().size(), drops + 1, "the items dropped");
            guest("level-play-sound", world, "mob.wolf.bark", vec(3, 100, 3), 1.0, 1.0);
            require(server.sentCount((uint32_t) MinecraftPacketIds::PlaySound) == 1, "no sound");
            guest("level-spawn-particle", world, "minecraft:lava_particle", vec(3, 100, 3));
            require(server.sentCount((uint32_t) MinecraftPacketIds::SpawnParticleEffect) == 1, "no particle");

            guest.is(1, "level-set-block", world, at(8, 120, 8), "gold_block", NOTHING);
            guest.is(1, "structure-save", "guest:one", world, at(8, 120, 8), at(8, 120, 8), false, false);
            guest.is(1, "structure-count");
            guest.is("guest:one", "structure-id", 0);
            guest.is(1, "level-place-structure", world, "guest:one", at(4, 120, 4), 0, FALCON_MIRROR_NONE, false, 1.0);
            guest.is("minecraft:gold_block", "level-get-block", world, at(4, 120, 4));
            guest.is(1, "structure-delete", "guest:one");
            McStructure single(Vector3i(1, 1, 1));
            const BlockState gold("minecraft:gold_block");
            single.setBlock(Vector3i(), &gold);
            guest.is(1, "level-import-structure", world, "guest:file", single.serialize(), false);
            guest.is(1, "level-delete-structure", world, "guest:file");

            guest.is(1, "level-add-ticking-area", world, "farm", at(0, 0, 0), at(31, 0, 31), false);
            guest.is(1, "level-ticking-area-count", world);
            guest.is("farm", "level-ticking-area-name", world, 0);
            guest.is(1, "level-remove-ticking-area", world, "farm");

            const Value pickaxe = make(guest, "iron_pickaxe");
            const Value loot = guest("loot-from-block", world, at(5, 99, 5), pickaxe);
            require(loot.list().size() == 1 && nameOf(guest, loot[0]) == "minecraft:cobblestone", "the loot of stone");
            guest.is(rec(), "loot-from-block", world, at(5, 99, 5), NOTHING);
            require(!guest("loot-from-table", "loot_tables/chests/simple_dungeon", NOTHING).list().empty(),
                    "the dungeon's loot");
            guest.is(rec(), "loot-from-entity-type", "no_such_entity", NOTHING);

            const Value nether = guest("server-level", FALCON_DIMENSION_NETHER);
            guest.is(1, "level-load-chunk", nether, 3, 3);
            guest.is(1, "level-is-chunk-loaded", nether, 3, 3);
            guest.is(1, "level-set-block", world, at(10, 100, 10), "dirt", NOTHING);
            guest("level-create-explosion", world, vec(10.5, 101.5, 10.5), 3.0, true);
            guest.is("minecraft:air", "level-get-block", world, at(10, 100, 10));
            guest("level-strike-lightning", world, vec(12.5, 100, 2.5));

            guest.is(1, "server-create-world", "Flat", "7", "flat");
            guest.is(0, "server-create-world", "Flat", NOTHING, "flat");
            guest.is(2, "server-world-count");
            guest.is(1, "server-unload-world", "Flat");
            for (int tick = 0; tick < 200 && guest("server-world-count").integer() == 2; ++tick)
                server.tick();
            guest.is(1, "server-world-count");
            guest.is(1, "server-load-world", "Flat", false, NOTHING);
            guest.is(0, "server-load-world", "Nowhere", false, NOTHING);
            guest("[resource-drop]level", world);
            guest.is("", "level-name", world);
        }

        void scoreboard(Server &server) {
            Guest guest(server);
            guest.is(1, "scoreboard-add-objective", "kills", "Kills");
            guest.is(0, "scoreboard-add-objective", "kills", "Kills");
            guest.is(1, "scoreboard-objective-count");
            guest.is("kills", "scoreboard-objective-name", 0);
            guest.is("Kills", "scoreboard-objective-display-name", "kills");
            guest.is(NOTHING, "scoreboard-entity-score", "kills", PLAYER);
            guest.is(1, "scoreboard-set-entity-score", "kills", PLAYER, 7);
            guest.is(7, "scoreboard-entity-score", "kills", PLAYER);
            guest.is(1, "scoreboard-score-count", "kills");
            guest.is(rec("Tester", 7), "scoreboard-score-at", "kills", 0);
            guest.is(PLAYER, "scoreboard-score-entity", "kills", 0);
            guest.is(1, "scoreboard-set-fake-player-score", "kills", "Ghost", -3);
            guest.is(-3, "scoreboard-fake-player-score", "kills", "Ghost");
            guest.is(1, "scoreboard-reset-fake-player-score", "kills", "Ghost");
            guest.is(1, "scoreboard-reset-entity-score", "kills", PLAYER);
            guest.is(0, "scoreboard-reset-entity-score", "kills", PLAYER);
            guest.is(1, "scoreboard-set-display", FALCON_DISPLAY_SLOT_SIDEBAR, "kills", true);
            guest.is("kills", "scoreboard-display-objective", FALCON_DISPLAY_SLOT_SIDEBAR);
            guest.is(1, "scoreboard-set-display", FALCON_DISPLAY_SLOT_SIDEBAR, NOTHING, true);
            guest.is(NOTHING, "scoreboard-display-objective", FALCON_DISPLAY_SLOT_SIDEBAR);
            guest.is(1, "scoreboard-remove-objective", "kills");
            require(falcon::Scoreboard::objectives().empty(), "the objective stayed");
        }

        void items(Server &server) {
            Guest guest(server);
            guest.is(NOTHING, "item-create", "nothing", 1);
            const Value sword = make(guest, "diamond_sword");
            guest.is("minecraft:diamond_sword", "item-identifier", sword);
            guest.is(0, "item-is-empty", sword);
            guest.is(rec(falcon::Item::create("diamond_sword")->networkId(), 0), "item-network-id", sword);
            guest.is(1, "item-max-stack-size", sword);
            guest.is(1561, "item-max-durability", sword);
            guest("item-set-damage", sword, 40);
            guest.is(40, "item-damage", sword);
            guest("item-set-custom-name", sword, "Excalibur");
            guest.is("Excalibur", "item-custom-name", sword);
            guest("item-set-custom-name", sword, NOTHING);
            guest.is(NOTHING, "item-custom-name", sword);
            guest("item-set-lore", sword, rec("one", "", "three"));
            guest.is(3, "item-lore-count", sword);
            guest.is("three", "item-lore", sword, 2);
            guest.is(1, "item-can-enchant", sword, 9, 5);
            guest("item-set-enchantment-level", sword, 9, 3);
            guest.is(3, "item-enchantment-level", sword, 9);
            guest.is(1, "item-set-data", sword, "key", "value");
            guest.is("value", "item-data", sword, "key");
            guest.is(1, "item-data-count", sword);
            guest.is("key", "item-data-key", sword, 0);
            const Value tag = guest("item-nbt", sword);
            guest.is(1, "item-set-nbt", sword, "");
            guest.is(NOTHING, "item-data", sword, "key");
            guest.is(1, "item-set-nbt", sword, tag);
            guest.is("value", "item-data", sword, "key");
            guest.is(0, "item-set-nbt", sword, std::string("\x0a\x00", 2));
            guest.is(1, "item-set-flag", sword, FALCON_ITEM_UNBREAKABLE, true);
            guest.is(1, "item-flag", sword, FALCON_ITEM_UNBREAKABLE);
            guest.is(0, "item-flag", sword, FALCON_ITEM_KEEP_ON_DEATH);
            guest.is(1, "item-set-lock-mode", sword, FALCON_ITEM_LOCK_SLOT);
            guest.is(FALCON_ITEM_LOCK_SLOT, "item-lock-mode", sword);
            guest.is(1, "item-set-block-list", sword, FALCON_ITEM_CAN_DESTROY, rec("stone", "dirt"));
            guest.is(2, "item-block-list-count", sword, FALCON_ITEM_CAN_DESTROY);
            guest.is("minecraft:dirt", "item-block-list-at", sword, FALCON_ITEM_CAN_DESTROY, 1);
            const Value helmet = make(guest, "leather_helmet");
            guest.is(-1, "item-dye-color", helmet);
            guest.is(1, "item-set-dye-color", helmet, 0x112233);
            guest.is(0x112233, "item-dye-color", helmet);

            const Value stone = make(guest, "stone", 5);
            guest("item-set-count", stone, 12);
            const Value copy = guest("item-copy", stone);
            guest("item-set-count", stone, 1);
            guest.is(12, "item-count", copy);
            guest("[resource-drop]item", stone);
            guest.is("minecraft:air", "item-identifier", stone);

            guest.is(36, "player-inventory-size", PLAYER);
            guest("player-set-inventory-item", PLAYER, 7, copy);
            guest.is(12, "item-count", guest("player-inventory-item", PLAYER, 7));
            same(server.player().inventory().item(7)->count(), (uint32_t) 12, "the stone in the slot");
            guest("player-set-selected-slot", PLAYER, 7);
            guest.is(7, "player-selected-slot", PLAYER);
            guest("player-set-inventory-item", PLAYER, 7, NOTHING);
            guest.is(1, "item-is-empty", guest("player-inventory-item", PLAYER, 7));
            guest.is(1, "player-give-item", PLAYER, copy);
            guest("player-set-armor-item", PLAYER, FALCON_ARMOR_HEAD, helmet);
            same(nameOf(guest, guest("player-armor-item", PLAYER, FALCON_ARMOR_HEAD)), "minecraft:leather_helmet",
                 "the helmet");
            guest("player-set-offhand-item", PLAYER, make(guest, "shield"));
            same(nameOf(guest, guest("player-offhand-item", PLAYER)), "minecraft:shield", "the off hand");
            guest.is(27, "player-ender-chest-size", PLAYER);
            guest.is(1, "player-set-ender-chest-item", PLAYER, 26, copy);
            guest.is(12, "item-count", guest("player-ender-chest-item", PLAYER, 26));
            guest("player-clear-inventory", PLAYER);
            guest.is(1, "item-is-empty", guest("player-offhand-item", PLAYER));
        }

        // what the server calls: with the value the guest gave, and what the guest answers counts
        void callbacks(Server &server) {
            Guest guest(server);
            std::string log;
            guest.handle([&](const Guest::Callback &callback) -> uint64_t {
                switch (callback.mExport) {
                    case Export::Event: {
                        const int64_t kind = guest("event-type").integer();
                        if (kind == FALCON_EVENT_CUSTOM) {
                            guest.is("guest:news", "event-name");
                            log += "news " + guest("event-data").text() + ";";
                            guest("event-set-data", "changed");
                            guest.is(1, "event-is-cancellable");
                            guest("event-set-cancelled", true);
                            guest.is(1, "event-is-cancelled");
                        } else {
                            log += "food;";
                        }
                        return 0;
                    }
                    case Export::Command: {
                        uint32_t words[2] = {};
                        std::memcpy(words, guest.readText(callback.mArguments[1], 8).data(), 8);
                        log += "command " + std::to_string(callback.mArguments[0]) + " "
                               + std::to_string(callback.mArguments[2]) + " " + guest.readText(words[0], words[1])
                               + ";";
                        guest.is("Tester", "sender-name");
                        guest.is(PLAYER, "sender-player");
                        guest.is(0, "sender-has-permission", "guest.probe");
                        guest.is("two three", "sender-argument-text", 1);
                        guest("sender-send-message", "answer");
                        guest.is(1, "sender-send-translated", rec(rec(2, 0, "item.diamond.name")));
                        return 1;
                    }
                    case Export::Task:
                        log += "task " + std::to_string(callback.mArguments[0]) + ";";
                        return 0;
                    case Export::Service:
                        log += "service " + guest.readText(callback.mArguments[0], callback.mArguments[1]) + ";";
                        return guest.returnText("<" + guest.readText(callback.mArguments[2], callback.mArguments[3])
                                                + ">");
                    default:
                        return 0;
                }
            });
            const auto logged = [&](const std::string &expected) {
                same(log, expected, "what the guest heard");
                log.clear();
            };

            const Value food = guest("subscribe", FALCON_EVENT_PLAYER_FOOD_CHANGE, FALCON_PRIORITY_NORMAL, false);
            const Value news = guest("subscribe-custom-event", "guest:news", FALCON_PRIORITY_LOW, false);
            require(food.integer() != 0 && news.integer() != 0, "the subscriptions");
            server.mPlayer.setFood(10);
            server.mPlayer.consumeFood(2, 0);
            logged("food;");
            guest.is(rec("changed", 1), "fire-custom-event", "guest:news", "first", true);
            logged("news first;");
            guest("unsubscribe", food);
            guest("unsubscribe", news);
            server.mPlayer.consumeFood(2, 0);
            guest.is(rec("again", 0), "fire-custom-event", "guest:news", "again", false);
            logged("");

            guest.is(1, "register-command", rec("probe", "Probes", "/probe", FALCON_PERMISSION_ANY, 51));
            guest.is(0, "register-command", rec("", "Probes", "/probe", FALCON_PERMISSION_ANY, 51));
            guest.is(1, "command-add-overload", "probe",
                     rec(rec("mode", FALCON_COMMAND_PARAM_ENUM, false, rec("one", "fast")),
                         rec("text", FALCON_COMMAND_PARAM_RAWTEXT, true, rec())));
            guest.is(1, "register-permission", "guest.probe", FALCON_PERMISSION_DEFAULT_FALSE);
            require(server.player().executeCommand("probe one two three"), "the command failed");
            logged("command 51 3 one;");
            guest.is(1, "command-set-aliases", "probe", rec("pr"));
            require(server.player().executeCommand("pr one two three"), "the alias failed");
            log.clear();
            guest.is(1, "command-set-permission", "probe", -1, "guest.probe");
            require(!server.player().executeCommand("probe one"), "the command is open to all");
            guest.is(0, "player-has-permission", PLAYER, "guest.probe");
            guest("player-set-permission", PLAYER, "guest.probe", true);
            guest.is(1, "player-has-permission", PLAYER, "guest.probe");
            guest.is(1, "player-permission-override", PLAYER, "guest.probe");
            guest("player-unset-permission", PLAYER, "guest.probe");
            guest.is(0, "player-permission-override", PLAYER, "guest.probe");
            guest.is(0, "execute-command", "nosuchcommand");
            logged("");

            require(guest("schedule-task", 61, 1, 0).integer() != 0, "no task");
            guest("cancel-task", guest("schedule-task", 62, 1, 0));
            for (int tick = 0; tick < 3; ++tick)
                server.mOwner.getPluginManager().tick();
            logged("task 61;");

            guest.is(1, "register-service", "guest:echo");
            guest.is(1, "has-service", "guest:echo");
            guest.is("Guest", "service-provider", "guest:echo");
            require(server.plugin().services().call("guest:echo", "hi") == "<hi>", "the guest's service");
            guest.is("<self>", "call-service", "guest:echo", "self");
            logged("service guest:echo;service guest:echo;");
            guest("unregister-service", "guest:echo");
            guest.is(0, "has-service", "guest:echo");
            guest.is(NOTHING, "call-service", "guest:echo", "gone");
        }

        void serviceValues(Server &server) {
            Guest guest(server);
            const falcon::Services &services = server.plugin().services();
            Value heard;
            guest.handle([&](const Guest::Callback &callback) -> uint64_t {
                require(callback.mExport == Export::ServiceValues, "another callback ran");
                same(guest.readText(callback.mArguments[0], callback.mArguments[1]), "guest:values", "the service");
                heard = guest.readServiceValues(callback.mArguments[2], callback.mArguments[3]);
                return guest.returnServiceValue(heard.list().empty() ? rec(0) : heard[0]);
            });
            const auto passed = [&](const Value &expected) {
                require(heard == expected, "the guest got " + heard.describe() + " instead of " + expected.describe());
            };

            guest.is(1, "register-service-values", "guest:values");
            guest.is("Guest", "service-provider", "guest:values");
            require(services.call<int64_t>("guest:values", -5, "hi", 1.5, true, nullptr) == -5, "the integer");
            passed(rec(rec(2, -5), rec(4, "hi"), rec(3, 1.5), rec(1, 1), rec(0)));
            const std::vector<std::string> names = {"a", "", "c"};
            const std::vector<int64_t> longs = {1, INT64_MAX};
            require(services.call<std::vector<std::string>>("guest:values", names, longs, std::vector<int>{-1, 2},
                                                            std::vector<float>{0.5f}, std::vector<double>{2.5},
                                                            std::vector<uint8_t>{7, 0, 9})
                            == names,
                    "the texts");
            passed(rec(rec(10, rec("a", "", "c")), rec(7, rec(1, INT64_MAX)), rec(6, rec(-1, 2)), rec(8, rec(0.5)),
                       rec(9, rec(2.5)), rec(5, std::vector<uint8_t>{7, 0, 9})));
            require(services.call<std::vector<int64_t>>("guest:values", longs) == longs, "the longs");
            const std::map<std::string, int> object = {{"a", 1}};
            require(services.call<void>("guest:values", object) && heard == rec(rec(0)), "an object entered the guest");
            require(services.call("guest:values", "text") == "text", "the text call");
            require(services.call<void>("guest:values") && heard == rec(), "no arguments");

            services.provideValues("surface:values", [](const falcon::ServiceArguments &arguments) {
                require(arguments.get<std::string>(0) == "hi" && arguments.get<falcon::ServiceArray<double>>(1)
                                && arguments.get<falcon::ServiceArray<double>>(1)->size() == 2,
                        "what the guest passed");
                return std::vector<std::string>{"x", "yz"};
            });
            guest.is(rec(10, rec("x", "yz")), "call-service-values", "surface:values",
                     rec(rec(4, "hi"), rec(9, rec(1.5, 2.5))));
            guest.is(rec(2, 7), "call-service-values", "guest:values", rec(rec(2, 7)));
            services.provide("surface:text", [](const std::string &request) { return "<" + request + ">"; });
            guest.is(rec(4, "<[1,\"a\"]>"), "call-service-values", "surface:text", rec(rec(2, 1), rec(4, "a")));
            guest.is(NOTHING, "call-service-values", "nobody", rec());

            // 100 lists over the same memory: the server must not copy it 100 times
            constexpr uint32_t LISTS = 4 * 1024 * 1024;
            size_t size = 0;
            uint8_t *memory = guest.plugin().memoryData(size);
            for (uint32_t index = 0; index < 100; ++index) {
                const uint32_t entry[] = {FALCON_SERVICE_VALUE_BYTES, 0, 0, (uint32_t) size};
                std::memcpy(memory + LISTS + index * sizeof(entry), entry, sizeof(entry));
            }
            require(WasmServiceValues().read(guest.plugin(), LISTS, 1) == nullptr
                            && WasmServiceValues().read(guest.plugin(), LISTS, 100) != nullptr
                            && WasmServiceValues().read(guest.plugin(), (uint32_t) size - 8, 1) != nullptr,
                    "the limits of what the server copies");
            guest("unregister-service", "guest:values");
            require(!services.call<int>("guest:values", 1), "the service stayed");
            services.withdraw("surface:values");
            services.withdraw("surface:text");
        }

        void messages(Server &server) {
            Guest guest(server);
            guest.is(1, "register-translations", "en_US", "guest.hi=Hello %1$s\n");
            guest.is(0, "register-translations", "", "a=b");
            const Value hello = rec(rec(1, 1, "guest.hi"), rec(0, 0, "Ann"));
            guest.is("Hello Ann", "translate", "en_US", hello);
            guest.is(NOTHING, "translate", "en_US", rec(rec(0, 0, "only text")));
            const auto arrived = [&](const std::string &text) {
                require(server.lastSent((uint32_t) MinecraftPacketIds::Text).mBody.find(text) != std::string::npos,
                        text + " did not arrive");
                server.mSent.clear();
            };
            guest.is(1, "player-send-translated", PLAYER, hello);
            arrived("Hello Ann");
            guest.is(1, "broadcast-translated", hello);
            arrived("Hello Ann");
            guest.is(1, "register-channel", "staff", "guest.staff", "[S] ");
            guest.is(0, "register-channel", "staff", NOTHING, NOTHING);
            guest.is(1, "channel-count");
            guest.is("staff", "channel-name", 0);
            guest.is(1, "channel-add-player", "staff", PLAYER);
            guest.is(1, "channel-has-player", "staff", PLAYER);
            guest.is(1, "channel-send-message", "staff", "to the staff");
            arrived("to the staff");
            guest.is(-1, "channel-send-message", "nobody", "x");
            guest.is(1, "channel-send-translated", "staff", hello);
            arrived("Hello Ann");
            guest.is(1, "player-set-chat-channel", PLAYER, "staff");
            guest.is("staff", "player-chat-channel", PLAYER);
            guest.is(1, "player-set-chat-channel", PLAYER, NOTHING);
            guest.is(NOTHING, "player-chat-channel", PLAYER);
            guest.is(1, "channel-remove-player", "staff", PLAYER);
            guest.is(1, "unregister-channel", "staff");
        }

        void content(Server &server) {
            Guest guest(server);
            std::vector<std::pair<Export, uint64_t>> calls;
            guest.handle([&](const Guest::Callback &callback) -> uint64_t {
                calls.emplace_back(callback.mExport, callback.mArguments[0]);
                if (callback.mExport == Export::ItemUse || callback.mExport == Export::ItemUseOnBlock)
                    same(nameOf(guest, (int64_t) callback.mArguments[2]), "guest:wand", "the item used");
                if (callback.mExport == Export::EntityTick || callback.mExport == Export::EntityInteract)
                    guest.is("guest:ghost", "entity-type", callback.mArguments[1]);
                return 1;
            });
            const auto heard = [&](Export which, uint64_t handler) {
                require(!calls.empty() && calls.back() == std::pair<Export, uint64_t>{which, handler},
                        "callback " + std::to_string((int) which) + " did not run last");
                calls.clear();
            };
            const Value wand = rec("guest:wand", "Wand", "", "", 12, 31, false, 71, 72);
            guest.is(1, "register-custom-item", wand);
            guest.is(0, "register-custom-item", wand);
            guest.is(1, "register-custom-item-with-components",
                     rec(rec("guest:snack", "Snack", "", "", 0, 0, false, NOTHING, NOTHING),
                         R"({"minecraft:food":{"nutrition":4}})"));
            same(falcon::Server::itemInfo("guest:snack")->nutrition, 4, "the components of the snack");
            server.hold("guest:wand");
            ServerTickProbe::useItem(server.mOwner, server.mPlayer);
            heard(Export::ItemUse, 71);
            server.clickBlock(server.mPlayer, Vector3i(4, 99, 2));
            heard(Export::ItemUseOnBlock, 72);

            const Value lamp = rec("guest:lamp", "Lamp", "", "", 0.5, 0.0, 9, 0.6, "minecraft:glowstone_dust", 73, 74);
            guest.is(1, "register-custom-block", lamp);
            guest.is(1, "register-custom-block-with-components",
                     rec(rec("guest:ice", "Ice", "", "", 0.0, 0.0, 0, 0.6, NOTHING, NOTHING, NOTHING),
                         R"({"minecraft:light_emission":3})"));
            same(falcon::Server::blockInfo("guest:ice")->lightEmission, 3, "the components of the ice");
            server.hold("air", 1);
            server.setBlock(Vector3i(4, 100, 2), "guest:lamp");
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 2));
            heard(Export::BlockInteract, 73);
            BlockActionHandler::breakBlock(server.mOwner, server.mPlayer, Vector3i(4, 100, 2));
            heard(Export::BlockBreak, 74);

            guest.is(1, "register-custom-entity", rec("guest:ghost", 1.0, 2.0, 33.0, true, 75, 76));
            guest.is(1, "register-custom-entity-with-components",
                     rec(rec("guest:boss", 1.0, 2.0, 20.0, true, NOTHING, NOTHING),
                         R"({"minecraft:health":{"value":60,"max":80}})"));
            const falcon::Entity ghost = server.spawn("guest:ghost", {4.5, 100, 2.5});
            static_cast<ServerActor &>(Server::actorOf(ghost)).tick(server.mOwner);
            heard(Export::EntityTick, 75);
            server.clickEntity(server.mPlayer, ghost, false);
            heard(Export::EntityInteract, 76);
            same(server.spawn("guest:boss", {6.5, 100, 2.5}).maxHealth(), 80.0f, "the components of the boss");
            const auto ghostId = (int64_t) ghost.runtimeId();
            guest.is(1, "entity-set-size", ghostId, 3.0, 0.5);
            guest.is(3.0, "entity-width", ghostId);
            guest.is(1, "entity-set-plugin-drawn", ghostId, true);
            guest.is(1, "entity-is-plugin-drawn", ghostId);

            guest.is(1, "register-generator", "guest:islands", rec(rec("minecraft:stone", NOTHING)),
                     rec("minecraft:desert"), 77);
            guest.is(0, "register-generator", "flat", rec(), rec(), 77);
            guest.is(1, "server-create-world", "Islands", "7", "guest:islands");
            const Value islands = guest("world-level", "Islands", FALCON_DIMENSION_OVERWORLD);
            guest.is(1, "level-load-chunk", islands, 2, 2);
            guest.is("minecraft:stone", "level-get-block", islands, at(40, 0, 40));
            guest.is("minecraft:air", "level-get-block", islands, at(40, 1, 40));
            guest.is("minecraft:desert", "level-biome", islands, at(40, 0, 40));

            guest.is(1, "register-recipe",
                     rec("guest:cross", true, 2, 1, rec("minecraft:stick", ""), "minecraft:diamond", 2));
            guest.is(0, "register-recipe",
                     rec("guest:cross", true, 2, 1, rec("minecraft:stick", ""), "minecraft:diamond", 2));
            guest.is(1, "remove-recipe", "guest:cross");
            guest.is(0, "remove-recipe", "guest:cross");

            ZipWriter writer;
            writer.addFile("manifest.json", R"({"header":{"uuid":"a3d60853-adde-4a23-a8a9-5e50aa433a77",
                                               "version":[1,2,3],"name":"Guest pack"}})");
            guest.is(1, "resource-packs-replace", rec(rec(writer.finish(), "key")), true);
            guest.is(0, "resource-packs-replace", rec(rec("no archive", NOTHING)), true);
            guest.is(1, "resource-packs-replace", rec(), false);
        }

        void maps(Server &server) {
            Guest guest(server);
            const Value world = guest("server-level", FALCON_DIMENSION_OVERWORLD);
            const std::string red(128 * 128 * 4, '\xff');
            const Value map = guest("map-create-image", world, red);
            guest.is(1, "map-is-image", world, map);
            guest.is(-1, "map-create-image", world, "abc");
            require(!guest("map-last-error").text().empty(), "no reason");
            guest.is(1, "player-give-map", PLAYER, map);
            guest.is(1, "map-update-image", world, map, 120, 0, 8, 2, std::string(8 * 2 * 4, '\x10'));
            guest.is(0, "map-update-image", world, map, 121, 0, 8, 2, std::string(8 * 2 * 4, '\x10'));
            const Value grid = guest("map-create-image-grid", world, std::string(64 * 32 * 4, '\x80'), 64, 32, 2, 1, 0);
            require(grid[0].list().size() == 2 && grid[1] == 2 && grid[2] == 1, "the grid: " + grid.describe());
            guest.is(NOTHING, "map-create-image-grid-from-png", world, "abc", 1, 1, 0);
            for (int32_t x = 4; x <= 5; ++x)
                server.setBlock(Vector3i(x, 101, 10), "stone");
            require(guest("map-place-image-grid", world, at(5, 101, 9), FALCON_FACE_NORTH, grid, true).integer() == 1
                            || guest("map-place-image-grid", world, at(4, 101, 9), FALCON_FACE_NORTH, grid, true)
                                               .integer()
                                       == 1,
                    "the picture was not hung: " + guest("map-last-error").text());
            guest.is(1, "map-delete-image", world, map);
            guest.is(0, "map-is-image", world, map);
        }

        void middlewares(Server &server) {
            Guest guest(server);
            std::vector<Guest::Callback> held;
            std::string data;
            guest.handle([&](const Guest::Callback &callback) -> uint64_t {
                held.push_back(callback);
                data = guest.readText(callback.mArguments[5], callback.mArguments[6]);
                return 0;
            });
            const auto text = (uint32_t) MinecraftPacketIds::Text;
            const Value chat = rec("chat", FALCON_MIDDLEWARE_PACKET, rec(text), FALCON_PRIORITY_NORMAL, false, 0, 81);
            const Value everyone = guest("register-middleware", chat);
            require(everyone.integer() != 0, "the middleware was refused");
            Watch<falcon::PlayerChatEvent> said;
            TextPacket line;
            line.mType = TextPacket::Type::Chat;
            line.mSourceName = "Tester";
            line.mMessage = "hello";
            server.receive(server.mPlayer, line);
            said.expect(0, "the held line");
            require(held.size() == 1 && held[0].mArguments[0] == 81 && held[0].mArguments[2] == (uint64_t) PLAYER
                            && held[0].mArguments[3] == FALCON_MIDDLEWARE_PACKET && held[0].mArguments[4] == text
                            && data.find("hello") != std::string::npos,
                    "what the middleware was given");
            guest.is(1, "middleware-settle", held[0].mArguments[1], FALCON_MIDDLEWARE_NEXT, NOTHING);
            guest.is(0, "middleware-settle", held[0].mArguments[1], FALCON_MIDDLEWARE_NEXT, NOTHING);
            said.expect(1, "the released line");
            guest.is(1, "remove-middleware", everyone);
            guest.is(0, "remove-middleware", everyone);
            require(guest("player-register-middleware", PLAYER, chat).integer() != 0,
                    "the player's middleware was refused");
            server.receive(server.mPlayer, line);
            guest.is(1, "middleware-settle", held.at(1).mArguments[1], FALCON_MIDDLEWARE_DISCONNECT, "enough");
            require(server.mOwner.isLeaving(server.mPlayer.getNetworkIdentifier()), "the player was not disconnected");
        }

        void signatures(Server &) {
            Guest::checkSignatures();
        }

        // words no compiler would make, to every function: a wrong pointer stops the guest, never the server
        void anyWords(Server &server) {
            const auto bits = [](double value) {
                uint64_t word = 0;
                std::memcpy(&word, &value, 8);
                return word;
            };
            for (const uint64_t word:
                 {(uint64_t) 0, (uint64_t) 64, UINT64_MAX, (uint64_t) PLAYER, bits(std::nan(""))}) {
                for (size_t index = 0; index < WasmImports::all().size(); ++index)
                    Guest::callWith(index, word);
                server.flush();
                server.tick();
            }
            require(server.player().valid(), "the player did not live through it");
        }

        // the guard: last, once every other case of this file ran
        void everyImport(Server &) {
            std::string missing;
            for (const auto &import: WasmImports::all()) {
                if (!Guest::called().contains(import.mName))
                    missing += std::string("\n  ") + import.mName;
            }
            require(missing.empty(), "no test calls these functions of falcon.wit:" + missing);
        }
    }

    std::vector<Case> wasmCases() {
        std::vector<Case> cases = {{"signatures", &signatures},
                                   {"server", &server},
                                   {"players", &players},
                                   {"screens", &screens},
                                   {"windows", &windows},
                                   {"entities", &entities},
                                   {"levels", &levels},
                                   {"scoreboard", &scoreboard},
                                   {"items", &items},
                                   {"callbacks", &callbacks},
                                   {"service-values", &serviceValues},
                                   {"messages", &messages},
                                   {"content", &content},
                                   {"maps", &maps},
                                   {"middlewares", &middlewares},
                                   {"any-words", &anyWords}};
        for (const Case &entry: wasmEventCases())
            cases.push_back(entry);
        cases.push_back({"every-import", &everyImport});
        return cases;
    }
}
