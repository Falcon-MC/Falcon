#include "PluginApiTestSupport.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/ActorPickRequestPacket.h"
#include "Protocol/Packets/BlockActorDataPacket.h"
#include "Protocol/Packets/BlockPickRequestPacket.h"
#include "Protocol/Packets/BookEditPacket.h"
#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/EmotePacket.h"
#include "Protocol/Packets/ModalFormResponsePacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/PlayerSkinPacket.h"
#include "Protocol/Packets/RequestChunkRadiusPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/FishingHookActor.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/EnchantmentData.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/SignBlockActor.h"

namespace PluginApiTests {
    namespace {
        using falcon::BlockPos;
        using falcon::Item;
        using falcon::Vec3;
        using Input = PlayerAuthInputData;

        void input(Server &server, std::vector<Input> flags) {
            PlayerAuthInputPacket packet;
            packet.mPosition = server.mPlayer.getEyePosition();
            packet.mRotation = server.mPlayer.getRotation();
            for (const Input flag: flags)
                packet.mInputData.push_back((int32_t) flag);
            MovementHandler::handlePlayerAuthInput(server.mOwner, server.mPlayer.getNetworkIdentifier(), server.mPlayer,
                                                   packet);
        }

        void isTester(const falcon::Player &player) {
            same(player.name(), std::string("Tester"), "the player");
        }

        void toggles(Server &server) {
            bool refuse = false;
            bool last = false;
            Watch<falcon::PlayerToggleSprintEvent> sprint([&](falcon::PlayerToggleSprintEvent &event) {
                isTester(event.player());
                last = event.isSprinting();
                event.setCancelled(refuse);
            });
            input(server, {Input::StartSprinting});
            sprint.expect(1, "the sprint");
            require(last && server.mPlayer.getFlags().get(ActorFlag::Sprinting), "the player does not sprint");
            refuse = true;
            input(server, {Input::StopSprinting});
            sprint.expect(1, "the end of the sprint");
            require(!last && server.mPlayer.getFlags().get(ActorFlag::Sprinting), "a refused stop stopped the sprint");

            refuse = false;
            Watch<falcon::PlayerToggleSneakEvent> sneak([&](falcon::PlayerToggleSneakEvent &event) {
                isTester(event.player());
                last = event.isSneaking();
                event.setCancelled(refuse);
            });
            refuse = true;
            input(server, {Input::SneakDown, Input::StartSneaking});
            sneak.expect(1, "the refused sneak");
            require(last && !server.mPlayer.getFlags().get(ActorFlag::Sneaking), "a refused sneak went on");
            refuse = false;
            input(server, {Input::SneakDown, Input::StartSneaking});
            sneak.expect(1, "the sneak");
            require(server.mPlayer.getFlags().get(ActorFlag::Sneaking), "the player does not sneak");
            input(server, {Input::StopSneaking});
            sneak.expect(1, "the end of the sneak");
            require(!last, "the player still sneaks");

            Watch<falcon::PlayerToggleSwimEvent> swim([&](falcon::PlayerToggleSwimEvent &event) {
                isTester(event.player());
                last = event.isSwimming();
                event.setCancelled(refuse);
            });
            refuse = true;
            input(server, {Input::StartSwimming});
            swim.expect(1, "the refused swim");
            require(last && !server.mPlayer.getFlags().get(ActorFlag::Swimming), "a refused swim went on");
            refuse = false;

            Watch<falcon::PlayerToggleGlideEvent> glide([&](falcon::PlayerToggleGlideEvent &event) {
                isTester(event.player());
                last = event.isGliding();
                event.setCancelled(refuse);
            });
            server.player().inventory().setArmor(falcon::ArmorSlot::Chest, *Item::create("elytra"));
            refuse = true;
            input(server, {Input::StartGliding});
            glide.expect(1, "the refused glide");
            require(last && !server.mPlayer.getFlags().get(ActorFlag::Gliding), "a refused glide went on");
            refuse = false;
            input(server, {Input::StartGliding});
            glide.expect(1, "the glide");
            require(server.mPlayer.getFlags().get(ActorFlag::Gliding), "the player does not glide");

            Watch<falcon::PlayerToggleFlightEvent> flight([&](falcon::PlayerToggleFlightEvent &event) {
                isTester(event.player());
                last = event.isFlying();
                event.setCancelled(refuse);
            });
            server.player().setAllowFlight(true);
            refuse = true;
            server.player().setFlying(true);
            flight.expect(1, "the refused flight");
            require(last && !server.player().isFlying(), "a refused flight went on");
            refuse = false;
            server.player().setFlying(true);
            flight.expect(1, "the flight");
            require(server.player().isFlying(), "the player does not fly");
        }

        void jumpsAndSwings(Server &server) {
            Watch<falcon::PlayerJumpEvent> jump([](falcon::PlayerJumpEvent &event) { isTester(event.player()); });
            input(server, {Input::StartJumping});
            jump.expect(1, "the jump");
            Watch<falcon::PlayerMissSwingEvent> swing(
                    [](falcon::PlayerMissSwingEvent &event) { isTester(event.player()); });
            input(server, {Input::MissedSwing});
            swing.expect(1, "the swing");
        }

        void movement(Server &server) {
            bool refuse = true;
            bool redirect = false;
            Watch<falcon::PlayerMoveEvent> move([&](falcon::PlayerMoveEvent &event) {
                isTester(event.player());
                require(event.from() == Vec3(2.5, 100, 2.5) && event.to() == Vec3(2.75, 100, 2.5),
                        "where the player goes");
                event.setCancelled(refuse);
                if (redirect)
                    event.setTo({8.5, 100, 8.5});
            });
            const auto walk = [&] {
                server.mPlayer.clearMovementSimulation();
                server.mPlayer.setPosition(Vector3f(2.5f, 100, 2.5f));
                server.mPlayer.queueMove(Vector3f(2.75f, 100, 2.5f), Vector3f());
                ServerTickProbe::applyPendingMove(server.mOwner, server.mPlayer);
            };
            walk();
            move.expect(1, "the refused step");
            require(server.player().entity().position() == Vec3(2.5, 100, 2.5), "a refused step was made");
            refuse = false;
            redirect = true;
            walk();
            move.expect(1, "the changed step");
            require(server.player().entity().position() == Vec3(8.5, 100, 8.5), "the step went elsewhere");
            redirect = false;
            walk();
            move.expect(1, "the step");
            require(server.player().entity().position() == Vec3(2.75, 100, 2.5), "the step was not made");
        }

        void teleports(Server &server) {
            enum class Answer { Allow, Refuse, Move, Nether };
            Answer answer = Answer::Allow;
            const falcon::Level nether = *falcon::Server::level(falcon::Dimension::Nether);
            require(nether.loadChunk(0, 0), "the nether is not loaded");
            Watch<falcon::PlayerTeleportEvent> teleport([&](falcon::PlayerTeleportEvent &event) {
                isTester(event.player());
                same(event.cause(), std::string("plugin"), "the cause");
                require(event.to() == Vec3(6.5, 100, 6.5) && event.level()
                                && event.level()->handle() == server.world().handle(),
                        "where the player goes");
                near(event.from().y, 100, "where the player was");
                if (answer == Answer::Refuse)
                    event.cancel();
                if (answer == Answer::Move)
                    event.setTo({9.5, 100, 9.5});
                if (answer == Answer::Nether)
                    require(event.setLevel(nether), "the level was refused");
            });
            const falcon::Entity body = server.player().entity();
            answer = Answer::Refuse;
            require(!body.teleport({6.5, 100, 6.5}, server.world(), {0, 0, 0})
                            && body.position() == Vec3(2.5, 100, 2.5),
                    "a refused teleport was made");
            answer = Answer::Move;
            body.teleport({6.5, 100, 6.5});
            require(body.position() == Vec3(9.5, 100, 9.5), "the teleport went elsewhere");
            teleport.expect(2, "the teleports");

            bool refuseDimension = true;
            Watch<falcon::PlayerChangeDimensionEvent> dimension([&](falcon::PlayerChangeDimensionEvent &event) {
                isTester(event.player());
                require(event.dimension() == falcon::Dimension::Nether
                                && event.previousDimension() == falcon::Dimension::Overworld
                                && event.from() == Vec3(9.5, 100, 9.5) && event.to() == Vec3(6.5, 100, 6.5),
                        "the dimensions");
                event.setCancelled(refuseDimension);
                event.setTo({3.5, 90, 3.5});
            });
            answer = Answer::Nether;
            body.teleport({6.5, 100, 6.5});
            dimension.expect(1, "the refused dimension");
            require(body.level().handle() == server.world().handle(), "a refused change of dimension was made");
            refuseDimension = false;
            body.teleport({6.5, 100, 6.5});
            dimension.expect(1, "the dimension");
            require(body.level().handle() == nether.handle() && body.position() == Vec3(3.5, 90, 3.5),
                    "the player is not in the nether");
            teleport.expect(2, "the teleports to the nether");
        }

        void worldChange(Server &server) {
            require(falcon::Server::createWorld("Second", "void", "1"), "no second world");
            const falcon::Level second = *falcon::Server::level("Second", falcon::Dimension::Overworld);
            require(second.loadChunk(0, 0), "the second world is not loaded");
            bool refuse = true;
            Watch<falcon::PlayerChangeWorldEvent> change([&](falcon::PlayerChangeWorldEvent &event) {
                isTester(event.player());
                require(event.world() == "Second" && event.previousWorld() == falcon::Server::defaultWorld()
                                && event.level().handle() == second.handle() && event.from() == Vec3(2.5, 100, 2.5)
                                && event.to() == Vec3(6.5, 100, 6.5),
                        "the worlds");
                event.setCancelled(refuse);
                event.setTo({7.5, 80, 7.5});
            });
            const falcon::Entity body = server.player().entity();
            body.teleport({6.5, 100, 6.5}, second);
            change.expect(1, "the refused world");
            require(body.level().handle() == server.world().handle(), "a refused change of world was made");
            refuse = false;
            body.teleport({6.5, 100, 6.5}, second);
            change.expect(1, "the world");
            require(body.level().handle() == second.handle() && body.position() == Vec3(7.5, 80, 7.5),
                    "the player is not in the second world");
        }

        void life(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerFoodChangeEvent> food([&](falcon::PlayerFoodChangeEvent &event) {
                isTester(event.player());
                near(event.previousFood(), 10, "the food before");
                near(event.food(), 14, "the food after");
                event.setCancelled(refuse);
                event.setFood(15);
            });
            server.player().setFood(10);
            server.mPlayer.consumeFood(4, 0);
            near(server.player().food(), 10, "the food after a refused change");
            refuse = false;
            server.mPlayer.consumeFood(4, 0);
            near(server.player().food(), 15, "the food a plugin chose");
            food.expect(2, "the changes of food");

            refuse = true;
            Watch<falcon::PlayerExperienceChangeEvent> experience([&](falcon::PlayerExperienceChangeEvent &event) {
                isTester(event.player());
                same(event.amount(), 5, "the experience");
                event.setCancelled(refuse);
                event.setAmount(9);
            });
            same(server.player().addXp(5), 0, "the experience after a refused change");
            refuse = false;
            same(server.player().addXp(5), 9, "the experience a plugin chose");
            require(server.plugin().commands().execute("xp 5 Tester"), "the command failed");
            same(server.player().totalXp(), 18, "the experience of the command");
            experience.expect(3, "the changes of experience");

            refuse = true;
            Watch<falcon::PlayerExhaustEvent> exhaust([&](falcon::PlayerExhaustEvent &event) {
                isTester(event.player());
                near(event.amount(), 0.5, "the exhaustion");
                event.setCancelled(refuse);
                event.setAmount(1.25);
            });
            server.mPlayer.setExhaustion(0);
            server.mPlayer.exhaust(0.5f);
            near(server.player().exhaustion(), 0, "the exhaustion after a refusal");
            refuse = false;
            server.mPlayer.exhaust(0.5f);
            near(server.player().exhaustion(), 1.25, "the exhaustion a plugin chose");
            exhaust.expect(2, "the exhaustions");
        }

        void gameModes(Server &server) {
            using falcon::GameMode;
            bool refuse = true;
            Watch<falcon::PlayerGameModeChangeEvent> change([&](falcon::PlayerGameModeChangeEvent &event) {
                isTester(event.player());
                require(event.gameMode() == GameMode::Creative && event.previousGameMode() == GameMode::Survival,
                        "the modes");
                event.setCancelled(refuse);
            });
            Watch<falcon::PlayerGameModeChangeAfterEvent> after([&](falcon::PlayerGameModeChangeAfterEvent &event) {
                isTester(event.player());
                require(event.gameMode() == GameMode::Creative && event.previousGameMode() == GameMode::Survival
                                && server.player().gameMode() == GameMode::Creative,
                        "the modes after");
                require(!event.isCancellable(), "what happened can be cancelled");
            });
            server.player().setGameMode(GameMode::Creative);
            change.expect(1, "the refused mode");
            after.expect(0, "a mode that did not change");
            require(server.player().gameMode() == GameMode::Survival, "a refused mode was taken");
            refuse = false;
            server.player().setGameMode(GameMode::Creative);
            change.expect(1, "the mode");
            after.expect(1, "the changed mode");
        }

        void death(Server &server) {
            server.hold("diamond", 3);
            server.player().setXpLevel(5);
            bool keep = false;
            Watch<falcon::PlayerDeathEvent> death([&](falcon::PlayerDeathEvent &event) {
                isTester(event.player());
                require(!event.keepInventory() && !event.keepExperience(), "the rules are on");
                require(event.drops().size() == 1 && event.drops()[0].identifier() == "minecraft:diamond"
                                && event.drops()[0].count() == 3 && event.experience() > 0,
                        "what drops");
                require(event.message().find("Tester") != std::string::npos || !event.message().empty(), "the message");
                event.setMessage("fell silent");
                event.setDrops({*Item::create("emerald", 2)});
                event.setExperience(0);
                event.setKeepInventory(keep);
                event.setKeepExperience(true);
                require(event.keepInventory() == keep && event.keepExperience(), "what the player keeps");
            });
            Watch<falcon::EntityDieAfterEvent> died([&](falcon::EntityDieAfterEvent &event) {
                isTester(event.player());
                require(!event.cause().empty(), "the cause");
            });
            Watch<falcon::EntityHurtAfterEvent> hurt([&](falcon::EntityHurtAfterEvent &event) {
                isTester(event.player());
                near(event.damage(), 2, "the damage");
                same(event.cause(), std::string("death.fell.accident.generic"), "the cause");
            });
            require(server.player().entity().damage(2, "fall"), "the player took no damage");
            hurt.expect(1, "the damage");
            server.player().entity().kill();
            death.expect(1, "the death");
            died.expect(1, "the end of it");
            require(server.lastSent((uint32_t) MinecraftPacketIds::Text).mBody.find("fell silent") != std::string::npos,
                    "the message a plugin wrote was not sent");
            const auto &items = server.mOwner.getItemEntities();
            require(items.size() == 1 && items[0]->getItem().mDefinition->getIdentifier() == "minecraft:emerald",
                    "the drops are not the plugin's");
            same(server.player().xpLevel(), 5, "the experience kept");

            Watch<falcon::PlayerRespawnEvent> respawn([&](falcon::PlayerRespawnEvent &event) {
                isTester(event.player());
                // somewhere around the spawn of the world
                require(std::fabs(event.position().x - 500) < 64 && std::fabs(event.position().z - 500) < 64,
                        "where the player comes back");
                event.setPosition({5.5, 100, 5.5});
            });
            Watch<falcon::PlayerSpawnEvent> spawn([&](falcon::PlayerSpawnEvent &event) {
                isTester(event.player());
                require(!event.initialSpawn(), "a respawn is a first spawn");
            });
            RespawnPacket ready;
            ready.mState = RespawnPacket::State::ClientReady;
            ready.mRuntimeActorId = 7001;
            ready.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            respawn.expect(1, "the respawn");
            spawn.expect(1, "the spawn after it");
            require(server.player().entity().isAlive() && server.player().entity().position() == Vec3(5.5, 100, 5.5),
                    "the player is not where the plugin put it");
        }

        void chat(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerChatEvent> said([&](falcon::PlayerChatEvent &event) {
                isTester(event.player());
                require(event.message() == "hello" && event.channel().empty(), "the line");
                event.setMessage("changed");
                event.setCancelled(refuse);
            });
            bool privately = false;
            std::string expected = "changed";
            Watch<falcon::PlayerChatAfterEvent> after([&](falcon::PlayerChatAfterEvent &event) {
                isTester(event.player());
                require(event.message() == expected && event.isPrivate() == privately && event.channel().empty(),
                        "the line said: " + event.message());
            });
            server.player().chat("hello");
            said.expect(1, "the refused line");
            after.expect(0, "a line nobody said");
            refuse = false;
            server.player().chat("hello");
            said.expect(1, "the line");
            after.expect(1, "the line said");
            require(server.lastSent((uint32_t) MinecraftPacketIds::Text).mBody.find("changed") != std::string::npos,
                    "the line was not changed");
            server.join("Friend", 7002, Vector3f(4.5f, 100, 4.5f));
            privately = true;
            expected = "psst";
            require(server.player().executeCommand("tell Friend psst"), "the whisper failed");
            said.expect(0, "a whisper in the chat");
            after.expect(1, "the whisper");

            std::string channel;
            require(server.plugin().channels().add("staff", ""), "no channel");
            require(server.plugin().channels().addPlayer("staff", server.player())
                            && server.player().setChatChannel("staff"),
                    "the player does not speak in the channel");
            Watch<falcon::PlayerChatEvent> spoken([&](falcon::PlayerChatEvent &event) { channel = event.channel(); });
            server.player().chat("hello");
            spoken.expect(1, "the line of the channel");
            same(channel, std::string("staff"), "the channel");
        }

        void commandsAndForms(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerCommandEvent> command([&](falcon::PlayerCommandEvent &event) {
                isTester(event.player());
                require(event.command().find("tag @s add one") != std::string::npos, "the line: " + event.command());
                event.setCommand("tag @s add two");
                event.setCancelled(refuse);
            });
            server.player().setOperator(true);
            CommandRequestPacket request;
            request.mCommand = "/tag @s add one";
            server.receive(server.mPlayer, request);
            command.expect(1, "the refused command");
            require(server.player().entity().tags().empty(), "a refused command ran");
            refuse = false;
            server.receive(server.mPlayer, request);
            command.expect(1, "the command");
            require(server.player().entity().tags() == std::vector<std::string>{"two"},
                    "the plugin's line did not run");

            const uint32_t form = server.player().sendForm(R"({"type":"modal"})");
            const uint32_t second = server.player().sendForm(R"({"type":"modal"})");
            server.flush();
            bool closed = false;
            uint32_t expected = form;
            Watch<falcon::PlayerFormResponseEvent> answer([&](falcon::PlayerFormResponseEvent &event) {
                isTester(event.player());
                same(event.formId(), expected, "the form");
                closed = event.closed();
                same(event.response(), std::string(closed ? "" : "true"), "the answer");
            });
            ModalFormResponsePacket response;
            response.mFormId = form;
            response.mHasFormData = true;
            response.mFormData = "true";
            response.mHasCancelReason = false;
            server.receive(server.mPlayer, response);
            answer.expect(1, "the answer");
            require(!closed, "the answer closed the form");
            server.receive(server.mPlayer, response);
            answer.expect(0, "a second answer");
            expected = second;
            response.mFormId = second;
            response.mHasFormData = false;
            response.mHasCancelReason = true;
            response.mCancelReason = ModalFormResponsePacket::CancelReason::UserClosed;
            server.receive(server.mPlayer, response);
            answer.expect(1, "the closed form");
            require(closed, "the form was not closed");
        }

        void emotesAndSkins(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerEmoteEvent> emote([&](falcon::PlayerEmoteEvent &event) {
                isTester(event.player());
                same(event.emote(), std::string("wave-id"), "the emote");
                event.setCancelled(refuse);
            });
            server.join("Friend", 7002, Vector3f(4.5f, 100, 4.5f));
            server.player().spawnTo(Server::of(*server.mOwner.getPlayerByName("Friend")));
            EmotePacket packet;
            packet.mRuntimeActorId = 7001;
            packet.mEmoteId = "wave-id";
            server.receive(server.mPlayer, packet);
            require(server.sentCount((uint32_t) MinecraftPacketIds::Emote, "Friend") == 0, "a refused emote was shown");
            refuse = false;
            server.receive(server.mPlayer, packet);
            emote.expect(2, "the emotes");
            require(server.sentCount((uint32_t) MinecraftPacketIds::Emote, "Friend") == 1, "the emote was not shown");

            falcon::SkinImage image;
            image.width = 64;
            image.height = 64;
            image.rgba.assign(64 * 64 * 4, 0x11);
            require(server.player().setSkin("first", image), "the skin was refused");
            PlayerSkinPacket change;
            change.mSkin = server.mPlayer.getSkin();
            change.mSkin.mSkinId = "second";
            change.mSkin.mFullSkinId = "second";
            refuse = true;
            std::string rewritten;
            Watch<falcon::PlayerChangeSkinEvent> skin([&](falcon::PlayerChangeSkinEvent &event) {
                isTester(event.player());
                // "first" and "second" in base64
                require(event.skins().find("Zmlyc3Q=") != std::string::npos
                                && event.skins().find("c2Vjb25k") != std::string::npos,
                        "the skins: " + event.skins().substr(0, 80));
                event.setCancelled(refuse);
                if (!rewritten.empty())
                    event.setSkins(rewritten);
            });
            change.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            skin.expect(1, "the refused skin");
            same(server.player().skinId(), std::string("first"), "the skin after a refusal");
            refuse = false;
            // "third", 64 x 32 pixels of zeros, no cape, no geometry
            std::string pixels((64 * 32 * 4 + 2) / 3 * 4, 'A');
            pixels.replace(pixels.size() - 1, 1, "=");
            rewritten = "[\"dGhpcmQ=\",\"" + pixels + "\",\"\",\"\",\"\"]";
            change.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            skin.expect(1, "the changed skin");
            require(server.player().skinId() == "third" && server.player().skinImage().height == 32,
                    "the plugin's skin: " + server.player().skinId());
        }

        void picks(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerBlockPickEvent> block([&](falcon::PlayerBlockPickEvent &event) {
                isTester(event.player());
                require(event.level().handle() == server.world().handle() && event.position() == BlockPos(4, 99, 2)
                                && event.item().identifier() == "minecraft:stone",
                        "the block picked");
                event.setItem(*Item::create("gold_block"));
                event.setCancelled(refuse);
            });
            server.player().setGameMode(falcon::GameMode::Creative);
            BlockPickRequestPacket request;
            request.mBlockPosition = Vector3i(4, 99, 2);
            request.mAddUserData = false;
            request.mMaxSlots = 9;
            server.receive(server.mPlayer, request);
            require(server.player().inventory().heldItem()->isEmpty(), "a refused pick was given");
            refuse = false;
            server.receive(server.mPlayer, request);
            block.expect(2, "the picks");
            same(server.player().inventory().heldItem()->identifier(), std::string("minecraft:gold_block"),
                 "the item picked");

            const falcon::Entity pig = server.spawn("pig", {5.5, 100, 2.5});
            refuse = true;
            Watch<falcon::PlayerEntityPickEvent> entity([&](falcon::PlayerEntityPickEvent &event) {
                isTester(event.player());
                require(event.entity().handle() == pig.handle()
                                && event.item().identifier() == "minecraft:pig_spawn_egg",
                        "the entity picked");
                event.setItem(*Item::create("cow_spawn_egg"));
                event.setCancelled(refuse);
            });
            ActorPickRequestPacket pick;
            pick.mUniqueActorId = Server::actorOf(pig).getUniqueId();
            pick.mMaxSlots = 9;
            pick.mWithData = false;
            server.receive(server.mPlayer, pick);
            same(server.player().inventory().heldItem()->identifier(), std::string("minecraft:gold_block"),
                 "after a refusal");
            refuse = false;
            server.receive(server.mPlayer, pick);
            entity.expect(2, "the entity picks");
            bool egg = false;
            for (uint32_t slot = 0; slot < 9; ++slot)
                egg = egg || server.player().inventory().item(slot)->identifier() == "minecraft:cow_spawn_egg";
            require(egg, "the plugin's egg was not given");
        }

        void booksAndSigns(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerEditBookEvent> edit([&](falcon::PlayerEditBookEvent &event) {
                isTester(event.player());
                require(event.book().identifier() == "minecraft:writable_book" && !event.result().nbt().empty()
                                && event.action() == 0 && event.page() == 2,
                        "the edit");
                // a page has no second one unless two swap places
                require(event.secondaryPage() == event.secondaryPage(), "the second page");
                Item changed = event.result();
                changed.setCustomName("Edited");
                event.setResult(changed);
                event.setCancelled(refuse);
            });
            server.hold("writable_book");
            BookEditPacket packet;
            packet.mAction = BookEditPacket::Action::ReplacePage;
            packet.mInventorySlot = server.mPlayer.getInventory().getSelectedSlot();
            packet.mPageNumber = 2;
            packet.mText = "once upon a time";
            packet.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            require(server.player().inventory().heldItem()->nbt().empty(), "a refused edit was written");
            refuse = false;
            packet.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            edit.expect(2, "the edits");
            same(server.player().inventory().heldItem()->customName(), std::string("Edited"),
                 "the book a plugin wrote");

            server.setBlock(Vector3i(4, 100, 2), "standing_sign");
            require(server.world().setSignText({4, 100, 2}, "old"), "no sign");
            refuse = true;
            Watch<falcon::SignChangeEvent> sign([&](falcon::SignChangeEvent &event) {
                isTester(event.player());
                require(event.position() == BlockPos(4, 100, 2) && event.isFrontSide() && event.text() == "new",
                        "the sign");
                event.setText("plugin");
                event.setCancelled(refuse);
            });
            const auto editor = [&] {
                server.mLevel.getBlockActors()
                        .find<SignBlockActor>(Vector3i(4, 100, 2))
                        ->setEditor(server.mPlayer.getUniqueId());
            };
            editor();
            BlockActorDataPacket data;
            data.mBlockPosition = Vector3i(4, 100, 2);
            data.mData = Tag::ofCompound();
            Tag face = Tag::ofCompound();
            face.putString("Text", "new");
            data.mData.put("FrontText", face);
            data.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            sign.expect(1, "the refused sign");
            same(server.world().signText({4, 100, 2}).value_or(""), std::string("old"), "the text after a refusal");
            refuse = false;
            editor();
            data.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            sign.expect(1, "the sign");
            same(server.world().signText({4, 100, 2}).value_or(""), std::string("plugin"), "the text a plugin wrote");
        }

        void kicks(Server &server) {
            bool refuse = true;
            Watch<falcon::PlayerKickEvent> kick([&](falcon::PlayerKickEvent &event) {
                isTester(event.player());
                require(event.reason() == "out" && !event.idle(), "the kick");
                event.setReason("please leave");
                event.setCancelled(refuse);
            });
            server.player().kick("out");
            server.flush();
            kick.expect(1, "the refused kick");
            require(!server.mOwner.isLeaving(server.mPlayer.getNetworkIdentifier()), "a refused kick was made");
            refuse = false;
            server.player().kick("out");
            server.flush();
            kick.expect(1, "the kick");
            require(server.lastSent((uint32_t) MinecraftPacketIds::Disconnect).mBody.find("please leave")
                            != std::string::npos,
                    "the plugin's reason was not sent");
        }

        void viewDistance(Server &server) {
            server.mPlayer.getChunkStreamState().mRadius = 0;
            int previous = 0;
            int distance = 0;
            Watch<falcon::PlayerViewDistanceChangeEvent> change([&](falcon::PlayerViewDistanceChangeEvent &event) {
                isTester(event.player());
                previous = event.previousDistance();
                distance = event.distance();
            });
            RequestChunkRadiusPacket request;
            request.mRadius = 6;
            request.mMaxRadius = 6;
            request.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            change.expect(1, "the first distance");
            require(previous == -1 && distance == 6, "no distance before the first");
            request.mRadius = 5;
            request.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            change.expect(1, "the second distance");
            require(previous == 6 && distance == 5, "the distances");
            request.handle(server.mPlayer.getNetworkIdentifier(), server.mOwner);
            change.expect(0, "the same distance");
        }

        void beds(Server &server) {
            require(server.world().setBlock({4, 100, 2}, "bed", R"({"direction":0,"head_piece_bit":false})")
                            && server.world().setBlock({4, 100, 3}, "bed", R"({"direction":0,"head_piece_bit":true})"),
                    "no bed");
            server.world().setTime(18000);
            server.mLevel.updateSkyLightSubtracted();
            bool refuse = true;
            Watch<falcon::PlayerBedEnterEvent> enter([&](falcon::PlayerBedEnterEvent &event) {
                isTester(event.player());
                require(event.bed() == BlockPos(4, 100, 3), "the bed");
                event.setCancelled(refuse);
            });
            Watch<falcon::PlayerBedLeaveEvent> leave([&](falcon::PlayerBedLeaveEvent &event) {
                isTester(event.player());
                require(event.bed() == BlockPos(4, 100, 3), "the bed left");
            });
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 2));
            enter.expect(1, "the refused bed");
            require(!server.mPlayer.isSleeping(), "a refused bed was slept in");
            refuse = false;
            server.clickBlock(server.mPlayer, Vector3i(4, 100, 2));
            enter.expect(1, "the bed");
            require(server.mPlayer.isSleeping() && server.player().entity().is(falcon::EntityState::Sleeping),
                    "nobody sleeps");
            server.mOwner.stopSleep(server.mPlayer);
            leave.expect(1, "the end of the night");
        }

        void fishing(Server &server) {
            server.hold("fishing_rod");
            server.mPlayer.setRotation(Vector3f(20, 0, 0));
            const falcon::Entity pig = server.spawn("pig", {2.5, 100, 5.5});
            bool refuse = true;
            Watch<falcon::PlayerFishEvent> fish([&](falcon::PlayerFishEvent &event) {
                isTester(event.player());
                require(event.hook().type() == "minecraft:fishing_hook" && event.caught()
                                && event.caught()->handle() == pig.handle() && !event.caughtFish(),
                        "the catch");
                event.setCancelled(refuse);
            });
            ServerTickProbe::useItem(server.mOwner, server.mPlayer);
            FishingHookActor *hook = nullptr;
            for (auto &entry: server.mOwner.getActorMap()) {
                if (auto *found = dynamic_cast<FishingHookActor *>(entry.second.get()))
                    hook = found;
            }
            require(hook != nullptr, "the rod threw no hook");
            for (int tick = 0; tick < 20; ++tick)
                hook->tick(server.mOwner);
            pig.setMotion({0, 0, 0});
            ServerTickProbe::useItem(server.mOwner, server.mPlayer);
            fish.expect(1, "the refused catch");
            require(pig.motion() == Vec3(0, 0, 0), "a refused catch pulled the pig");
        }

        void frostWalker(Server &server) {
            Item boots = *Item::create("diamond_boots");
            boots.setEnchantmentLevel(EnchantmentIds::FROST_WALKER, 2);
            server.player().inventory().setArmor(falcon::ArmorSlot::Feet, boots);
            for (int32_t x = -4; x <= 9; ++x) {
                for (int32_t z = -4; z <= 9; ++z)
                    server.mLevel.setBlockState(x, 99, z, BlockState("minecraft:water"));
            }
            // nobody stands on water
            server.mLevel.setBlockState(3, 99, 2, BlockState("minecraft:stone"));
            bool refuse = true;
            bool gold = false;
            Watch<falcon::EntityFrostWalkerEvent> frost([&](falcon::EntityFrostWalkerEvent &event) {
                isTester(event.player());
                require(event.entity().handle() == server.player().entity().handle()
                                && event.level().handle() == server.world().handle()
                                && event.center() == BlockPos(3, 99, 2) && event.radius() == 4
                                && event.blocks().find("frosted_ice") != std::string::npos,
                        "the ice: " + event.blocks());
                event.setRadius(2);
                if (gold)
                    event.setBlocks(
                            R"({"liquid":{"identifier":"minecraft:water","states":{}},"target":{"identifier":"minecraft:gold_block","states":{}}})");
                event.setCancelled(refuse);
            });
            const auto step = [&] {
                server.mPlayer.setPosition(Vector3f(2.5f, 100, 2.5f));
                MovementHandler::handleMovement(server.mOwner, server.mPlayer, Vector3f(3.5f, 100, 2.5f), Vector3f());
            };
            step();
            frost.expect(1, "the refused ice");
            same(server.blockAt(Vector3i(3, 99, 3)), std::string("minecraft:water"), "the water after a refusal");
            refuse = false;
            step();
            frost.expect(1, "the ice");
            require(server.blockAt(Vector3i(3, 99, 3)) == "minecraft:frosted_ice"
                            && server.blockAt(Vector3i(6, 99, 2)) == "minecraft:water",
                    "the ice does not have the plugin's radius");
            server.setBlock(Vector3i(3, 99, 3), "water");
            gold = true;
            step();
            frost.expect(1, "the gold");
            same(server.blockAt(Vector3i(3, 99, 3)), std::string("minecraft:gold_block"), "the plugin's block");
        }
    }

    std::vector<Case> playerEventCases() {
        return {{"toggles", &toggles},
                {"jumps-and-swings", &jumpsAndSwings},
                {"movement", &movement},
                {"teleports", &teleports},
                {"world-change", &worldChange},
                {"life", &life},
                {"game-modes", &gameModes},
                {"death", &death},
                {"chat", &chat},
                {"commands-and-forms", &commandsAndForms},
                {"emotes-and-skins", &emotesAndSkins},
                {"picks", &picks},
                {"books-and-signs", &booksAndSigns},
                {"kicks", &kicks},
                {"view-distance", &viewDistance},
                {"beds", &beds},
                {"fishing", &fishing},
                {"frost-walker", &frostWalker}};
    }
}
