#include "PluginApiTestSupport.h"

#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/BossEventPacket.h"
#include "Protocol/Packets/CameraInstructionPacket.h"
#include "Protocol/Packets/CameraShakePacket.h"
#include "Protocol/Packets/LevelEventGenericPacket.h"
#include "Protocol/Packets/PlaySoundPacket.h"
#include "Protocol/Packets/PlayerFogPacket.h"
#include "Protocol/Packets/SetHudPacket.h"
#include "Protocol/Packets/SetTitlePacket.h"
#include "Protocol/Packets/SpawnParticleEffectPacket.h"
#include "Protocol/Packets/StopSoundPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/ToastRequestPacket.h"
#include "World/Level/MusicEvents.h"

namespace PluginApiTests {
    namespace {
        using falcon::Player;
        using falcon::Translatable;

        uint32_t id(MinecraftPacketIds packet) {
            return (uint32_t) packet;
        }

        // the titles of one kind sent since the last clear
        std::vector<std::string> titles(Server &server, SetTitlePacket::Type type) {
            std::vector<std::string> texts;
            for (const SentPacket &sent: server.mSent) {
                if (sent.mId != id(MinecraftPacketIds::SetTitle))
                    continue;
                SetTitlePacket packet;
                decode(server.mOwner, sent, packet);
                if (packet.mType == type)
                    texts.push_back(packet.mText);
            }
            return texts;
        }

        void texts(Server &server) {
            const Player player = server.player();
            player.sendMessage("private");
            auto text = server.sent<TextPacket>();
            require(text.mType == TextPacket::Type::Raw && text.mMessage == "private", "the message sent");
            falcon::Server::broadcast("everyone");
            require(server.lastSent(id(MinecraftPacketIds::Text)).mBody.find("everyone") != std::string::npos,
                    "the broadcast did not reach the player");
            require(player.sendText(falcon::TextKind::Popup, "popup"), "the popup was refused");
            text = server.sent<TextPacket>();
            require(text.mType == TextPacket::Type::Popup && text.mMessage == "popup", "the popup sent");
            require(player.sendText(falcon::TextKind::Tip, "tip"), "the tip was refused");
            text = server.sent<TextPacket>();
            require(text.mType == TextPacket::Type::Tip && text.mMessage == "tip", "the tip sent");
            require(!player.sendText((falcon::TextKind) 2, "x"), "an unknown kind of text was sent");

            require(player.sendToast("Well", "done"), "the toast was refused");
            const auto toast = server.sent<ToastRequestPacket>();
            require(toast.mTitle == "Well" && toast.mContent == "done", "the toast sent");

            using Type = SetTitlePacket::Type;
            player.sendTitle("Big", "small");
            require(titles(server, Type::Title) == std::vector<std::string>{"Big"}
                            && titles(server, Type::Subtitle) == std::vector<std::string>{"small"},
                    "the title sent");
            player.sendActionBar("bar");
            require(titles(server, Type::Actionbar) == std::vector<std::string>{"bar"}, "the action bar sent");
            server.mSent.clear();
            require(player.sendTitle("Timed", "sub", 1, 2, 3) && !player.sendTitle("Timed", "sub", -1, 2, 3),
                    "the times taken");
            bool timed = false;
            for (const SentPacket &sent: server.mSent) {
                SetTitlePacket packet;
                decode(server.mOwner, sent, packet);
                timed = timed
                        || (packet.mType == Type::Times && packet.mFadeInTime == 1 && packet.mStayTime == 2
                            && packet.mFadeOutTime == 3);
            }
            require(timed && titles(server, Type::Title) == std::vector<std::string>{"Timed"}
                            && titles(server, Type::Subtitle) == std::vector<std::string>{"sub"},
                    "the timed title sent");
            server.mSent.clear();
            require(player.sendTitle("", "", 1, 2, 3) && titles(server, Type::Clear).size() == 1,
                    "the title was not cleared");
        }

        void translated(Server &server) {
            const falcon::Translations &translations = server.plugin().translations();
            require(translations.add("en_US", "surface.hi=Hello %1$s from %2$s\n")
                            && translations.add("fr_FR", "surface.hi=Salut %1$s de %2$s\n")
                            && !translations.add("", "a=b"),
                    "the texts taken");
            const auto message = [] { return Translatable::server("surface.hi", {"Ann", Translatable::raw("Bob")}); };
            same(message().translate("en_US"), std::string("Hello Ann from Bob"), "the English text");
            same(message().translate("fr_FR"), std::string("Salut Ann de Bob"), "the French text");
            same(message().translate("de_DE"), std::string("Hello Ann from Bob"), "a language without the text");

            const Player player = server.player();
            server.mPlayer.setLocale("fr_FR");
            require(player.sendTranslated(message()), "the message was refused");
            require(server.lastSent(id(MinecraftPacketIds::Text)).mBody.find("Salut Ann de Bob") != std::string::npos,
                    "the player was not written to in French");
            server.mSent.clear();
            require(falcon::Server::broadcastTranslated(message()), "the broadcast was refused");
            require(server.lastSent(id(MinecraftPacketIds::Text)).mBody.find("Salut Ann de Bob") != std::string::npos,
                    "the broadcast was not translated");
            require(player.sendTranslated(Translatable::vanilla("item.diamond.name")), "a key of the game was refused");
            require(server.lastSent(id(MinecraftPacketIds::Text)).mBody.find("item.diamond.name") != std::string::npos,
                    "the client did not get the key");
            require(!player.sendTranslated(Translatable("only text")), "a text alone is no message");
            Translatable deep = Translatable::server("surface.hi", {"a", "b"});
            for (int depth = 0; depth < 10; ++depth)
                deep = Translatable::server("surface.hi", {deep, "b"});
            require(!player.sendTranslated(deep) && !falcon::Server::broadcastTranslated(deep),
                    "a message nested too deep");
        }

        void channels(Server &server) {
            const falcon::Channels &channels = server.plugin().channels();
            const Player player = server.player();
            require(channels.add("staff", "surface.staff", "[S] ") && !channels.add("staff", "")
                            && !channels.add("", ""),
                    "the channels taken");
            require(channels.names() == std::vector<std::string>{"staff"}, "the channels listed");
            require(!channels.hasPlayer("staff", player) && !player.setChatChannel("staff"), "the channel is open");
            require(channels.addPlayer("staff", player) && channels.hasPlayer("staff", player)
                            && !channels.addPlayer("nobody", player),
                    "the player did not join");
            same(channels.send("staff", "to the staff"), 1, "the players reached");
            require(server.lastSent(id(MinecraftPacketIds::Text)).mBody.find("to the staff") != std::string::npos,
                    "the message did not arrive");
            same(channels.send("nobody", "x"), -1, "an unknown channel");
            require(server.plugin().translations().add("en_US", "surface.t=Translated\n"), "the text was refused");
            same(channels.sendTranslated("staff", Translatable::server("surface.t")), 1, "the players reached again");
            require(server.lastSent(id(MinecraftPacketIds::Text)).mBody.find("Translated") != std::string::npos,
                    "the translation did not arrive");
            same(channels.sendTranslated("staff", Translatable("text")), -1, "a text alone");

            require(player.chatChannel().empty() && player.setChatChannel("staff") && player.chatChannel() == "staff",
                    "the player does not speak in the channel");
            require(player.setChatChannel("") && player.chatChannel().empty(), "the player does not speak in public");
            require(channels.removePlayer("staff", player) && !channels.removePlayer("staff", player)
                            && !channels.hasPlayer("staff", player),
                    "the player did not leave");
            require(channels.remove("staff") && !channels.remove("staff") && channels.names().empty(),
                    "the channel stayed");
        }

        void sidebar(Server &server) {
            const Player player = server.player();
            require(!player.hasScoreboard() && !player.removeScoreboard() && !player.setScoreboardLine(0, "x"),
                    "a sidebar out of nowhere");
            require(player.sendScoreboard("Title", {"one", "two"}) && player.hasScoreboard(),
                    "the sidebar was refused");
            require(server.lastSent(id(MinecraftPacketIds::SetScore)).mBody.find("two") != std::string::npos,
                    "the lines were not sent");
            require(player.setScoreboardLine(1, "deux") && !player.setScoreboardLine(2, "x"),
                    "the lines of the sidebar");
            require(server.lastSent(id(MinecraftPacketIds::SetScore)).mBody.find("deux") != std::string::npos,
                    "the new line was not sent");
            require(!player.sendScoreboard("", {"x"}) && !player.sendScoreboard("T", std::vector<std::string>(16, "x"))
                            && !player.sendScoreboard("T", {std::string(1025, 'x')}),
                    "a sidebar that is too much was sent");
            require(player.removeScoreboard() && !player.hasScoreboard(), "the sidebar stayed");
        }

        void bossBars(Server &server) {
            const Player player = server.player();
            const uint32_t bar = player.addBossBar("Boss", 0.5f, 2);
            require(bar != 0, "the bar was refused");
            server.tick();
            auto shown = server.sent<BossEventPacket>();
            require(shown.mAction == BossEventPacket::Action::Create && shown.mTitle == "Boss"
                            && shown.mHealthPercentage == 0.5f && shown.mColor == 2,
                    "the bar sent");
            server.mSent.clear();
            require(player.updateBossBar(bar, "Weaker", 0.25f, 3) && !player.updateBossBar(bar + 9, "x", 1),
                    "the bars updated");
            server.tick();
            bool title = false;
            bool percent = false;
            for (const SentPacket &sent: server.mSent) {
                if (sent.mId != id(MinecraftPacketIds::BossEvent))
                    continue;
                BossEventPacket packet;
                decode(server.mOwner, sent, packet);
                title = title || packet.mTitle == "Weaker";
                percent = percent || packet.mHealthPercentage == 0.25f;
            }
            require(title && percent, "the update was not sent");
            require(player.removeBossBar(bar) && !player.removeBossBar(bar), "the bar was not removed once");
            server.tick();
            require(server.sent<BossEventPacket>().mAction == BossEventPacket::Action::Remove,
                    "the removal was not sent");
        }

        void hud(Server &server) {
            using falcon::HudElement;
            const Player player = server.player();
            require(player.setHudVisible(false, {HudElement::Hotbar, HudElement::Health}), "the elements were refused");
            require(player.isHudElementHidden(HudElement::Hotbar) && player.isHudElementHidden(HudElement::Health)
                            && !player.isHudElementHidden(HudElement::Hunger),
                    "other elements are hidden");
            const auto hidden = server.sent<SetHudPacket>();
            require(hidden.mElements.size() == 2 && hidden.mVisibility == SetHudPacket::HudVisibility::Hide,
                    "the elements sent");
            require(!player.setHudVisible(false, {(HudElement) 13}), "an element past the last one was hidden");
            require(player.setHudVisible(true) && !player.isHudElementHidden(HudElement::Hotbar),
                    "the hud stayed hidden");
        }

        void fog(Server &server) {
            const Player player = server.player();
            same(player.pushFog("minecraft:fog_hell", "a"), 0, "the first fog");
            same(player.pushFog("minecraft:fog_ocean", "b"), 1, "the second fog");
            same(player.pushFog("minecraft:fog_ocean", "a"), 2, "the third fog");
            same(player.pushFog("no id"), -1, "a fog that is no identifier");
            same(server.sent<PlayerFogPacket>().mFogStack.size(), (size_t) 3, "the fogs sent");
            require(player.popFog("b") == "minecraft:fog_ocean" && !player.popFog("b"), "the popped fog");
            require(player.removeFog("a") && !player.removeFog("a"), "the fogs were not removed once");
            require(server.sent<PlayerFogPacket>().mFogStack.empty(), "the client keeps a fog");
            for (int index = 0; index < 16; ++index)
                same(player.pushFog("minecraft:fog_hell"), index, "the fog pushed");
            same(player.pushFog("minecraft:fog_hell"), -1, "a fog past the last place");
            require(player.popFog().has_value() && player.removeFog(), "the untagged fogs");
        }

        void camera(Server &server) {
            const Player player = server.player();
            using falcon::CameraEase;
            const auto last = [&] { return server.sent<CameraInstructionPacket>(); };
            require(player.setCamera("minecraft:free", {1, 110, 2}, {30, 90, 0}, 1.5f, CameraEase::InOutSine),
                    "the free camera was refused");
            auto sent = last();
            require(sent.mHasSetInstruction && sent.mSetInstruction.mHasPos && sent.mSetInstruction.mPos.y == 110
                            && sent.mSetInstruction.mHasRot && sent.mSetInstruction.mRot.x == 30
                            && sent.mSetInstruction.mRot.y == 90 && sent.mSetInstruction.mEase.mTime == 1.5f
                            && (uint32_t) sent.mSetInstruction.mEase.mEaseType == FALCON_CAMERA_EASE_IN_OUT_SINE,
                    "the camera sent");
            require(player.setCamera("minecraft:first_person") && !last().mSetInstruction.mHasPos, "the preset alone");
            require(!player.setCamera("minecraft:nothing") && !player.setCamera("minecraft:free", 1, (CameraEase) 32),
                    "a camera that is none was set");

            require(player.setCameraFacing("minecraft:free", falcon::Vec3(4, 100, 4), falcon::Vec3(1, 105, 1)),
                    "the facing camera was refused");
            sent = last();
            require(sent.mSetInstruction.mHasFacing && sent.mSetInstruction.mFacing.x == 4
                            && sent.mSetInstruction.mPos.y == 105,
                    "the facing camera sent");
            const falcon::Entity pig = server.spawn("pig", {6.5, 100, 7.5});
            require(player.setCameraFacing("minecraft:free", pig) && last().mSetInstruction.mFacing.z == 7.5f,
                    "the camera does not face the pig");

            require(player.fadeCamera(0.5f, 1, 2, 0xff8000), "the fade was refused");
            sent = last();
            const auto &fade = sent.mFadeInstruction;
            require(sent.mHasFadeInstruction && fade.mTimeData.mFadeInTime == 0.5f && fade.mTimeData.mWaitTime == 1
                            && fade.mTimeData.mFadeOutTime == 2 && fade.mColor.mRed == 1 && fade.mColor.mBlue == 0,
                    "the fade sent");
            require(!player.fadeCamera(-1, 0, 0), "a fade of a negative time was sent");
            require(player.setCameraFov(70, 1) && last().mHasFovInstruction && last().mFovInstruction.mFov == 70,
                    "the field of view");
            require(player.setCameraFov(0) && last().mFovInstruction.mClear, "the field of view was not given back");
            require(!player.setCameraFov(29) && !player.setCameraFov(111), "a field of view out of its bounds");
            require(player.attachCamera(pig)
                            && last().mAttachInstruction.mUniqueActorId == Server::actorOf(pig).getUniqueId(),
                    "the camera was not attached");
            require(player.detachCamera() && last().mHasDetachFromActor, "the camera was not detached");
            player.clearCamera();
            require(last().mHasClear && last().mClear, "the camera was not cleared");

            require(player.shakeCamera(2, 1.5f, falcon::CameraShake::Rotational), "the shake was refused");
            auto shake = server.sent<CameraShakePacket>();
            require(shake.mIntensity == 2 && shake.mDuration == 1.5f
                            && shake.mShakeType == CameraShakePacket::ShakeType::Rotational
                            && shake.mShakeAction == CameraShakePacket::ShakeAction::Add,
                    "the shake sent");
            require(!player.shakeCamera(0, 1) && !player.shakeCamera(5, 1) && !player.shakeCamera(1, 0), "a bad shake");
            require(player.stopCameraShake()
                            && server.sent<CameraShakePacket>().mShakeAction == CameraShakePacket::ShakeAction::Stop,
                    "the shake goes on");
        }

        void input(Server &server) {
            using falcon::InputButton;
            using falcon::InputMode;
            using falcon::InputPermission;
            const Player player = server.player();
            for (const InputPermission category:
                 {InputPermission::Camera, InputPermission::Movement, InputPermission::LateralMovement,
                  InputPermission::Sneak, InputPermission::Jump, InputPermission::Mount, InputPermission::Dismount,
                  InputPermission::MoveForward, InputPermission::MoveBackward, InputPermission::MoveLeft,
                  InputPermission::MoveRight}) {
                const std::string name = "category " + std::to_string((int) category);
                require(player.inputPermission(category), name + " starts locked");
                require(player.setInputPermission(category, false) && !player.inputPermission(category),
                        name + " was not locked");
                require(server.sentCount(id(MinecraftPacketIds::UpdateClientInputLocks)) > 0, name + " was not sent");
                require(player.setInputPermission(category, true) && player.inputPermission(category),
                        name + " stayed locked");
            }
            require(!player.setInputPermission((InputPermission) 3, false), "a category nobody has was locked");

            ServerPlayer::InputState &state = server.mPlayer.getInputState();
            require(player.inputMode() == InputMode::Unknown, "an input mode out of nowhere");
            state.mInputMode = 3;
            require(player.inputMode() == InputMode::Gamepad, "the input mode");
            require(!player.buttonPressed(InputButton::Jump) && !player.buttonPressed(InputButton::Sneak),
                    "buttons held");
            state.mJumpHeld = true;
            require(player.buttonPressed(InputButton::Jump) && !player.buttonPressed(InputButton::Sneak), "jump alone");
            state.mSneakHeld = true;
            require(player.buttonPressed(InputButton::Sneak) && !player.buttonPressed((InputButton) 2), "sneak too");
            state.mMoveX = -1;
            state.mMoveY = 0.5f;
            require(player.movementVector() == std::pair<float, float>(-1, 0.5f), "the movement");
        }

        void soundsAndParticles(Server &server) {
            const Player player = server.player();
            ServerPlayer &other = server.join("Listener", 7002, Vector3f(4.5f, 100.0f, 4.5f));
            player.playSound("random.levelup", {1, 100, 2}, 0.5f, 1.5f);
            auto sound = server.sent<PlaySoundPacket>();
            require(sound.mSound == "random.levelup" && sound.mPosition.x == 1 && sound.mPosition.z == 2
                            && sound.mVolume == 0.5f && sound.mPitch == 1.5f,
                    "the sound sent");
            same(server.sentCount(id(MinecraftPacketIds::PlaySound), "Listener"), (size_t) 0,
                 "the other player's sounds");
            server.world().playSound("mob.wolf.bark", {3, 100, 3});
            require(server.sent<PlaySoundPacket>().mSound == "mob.wolf.bark"
                            && server.sent<PlaySoundPacket>("Listener").mSound == "mob.wolf.bark",
                    "the level's sound did not reach everyone");
            player.playSound("", {1, 100, 2});
            require(server.sent<PlaySoundPacket>().mSound == "mob.wolf.bark", "a sound without a name was sent");
            player.stopSound("mob.wolf.bark");
            require(server.sent<StopSoundPacket>().mSoundName == "mob.wolf.bark"
                            && !server.sent<StopSoundPacket>().mStoppingAllSound,
                    "the sound stopped");
            player.stopSound();
            require(server.sent<StopSoundPacket>().mStoppingAllSound, "every sound stopped");

            player.spawnParticle("minecraft:heart_particle", {1, 101, 2});
            const auto particle = server.sent<SpawnParticleEffectPacket>();
            require(particle.mIdentifier == "minecraft:heart_particle" && particle.mPosition.y == 101,
                    "the particle sent");
            same(server.sentCount(id(MinecraftPacketIds::SpawnParticleEffect), "Listener"), (size_t) 0,
                 "the other player's particles");
            server.world().spawnParticle("minecraft:lava_particle", {1, 101, 2});
            require(server.sent<SpawnParticleEffectPacket>("Listener").mIdentifier == "minecraft:lava_particle",
                    "the level's particle did not reach everyone");

            require(player.playMusic("record.cat", 0.5f, 2, true) && !player.playMusic("record.cat", -1),
                    "the music taken");
            same(server.sent<LevelEventGenericPacket>().mEventId, MusicEvents::PLAY, "the music sent");
            require(server.lastSent(id(MinecraftPacketIds::LevelEventGeneric)).mBody.find("record.cat")
                            != std::string::npos,
                    "another track was sent");
            require(player.playMusic("record.cat", 1, 0, false, true), "the queued music was refused");
            same(server.sent<LevelEventGenericPacket>().mEventId, MusicEvents::QUEUE, "the queued music");
            require(player.stopMusic(1) && !player.stopMusic(-1), "the music stopped");
            same(server.sent<LevelEventGenericPacket>().mEventId, MusicEvents::STOP, "the stop sent");
            (void) other;
        }

        void scoreboard(Server &server) {
            using falcon::DisplaySlot;
            using falcon::Scoreboard;
            require(Scoreboard::addObjective("kills", "Kills") && !Scoreboard::addObjective("kills")
                            && !Scoreboard::addObjective(""),
                    "the objectives taken");
            require(Scoreboard::objectives() == std::vector<std::string>{"kills"}
                            && Scoreboard::displayName("kills") == "Kills" && !Scoreboard::displayName("none"),
                    "the objective is not listed");
            const falcon::Entity body = server.player().entity();
            require(!Scoreboard::score("kills", body) && Scoreboard::setScore("kills", body, 7)
                            && Scoreboard::score("kills", body) == 7 && !Scoreboard::setScore("none", body, 1),
                    "the player's score");
            require(!Scoreboard::score("kills", "Ghost") && Scoreboard::setScore("kills", "Ghost", -3)
                            && Scoreboard::score("kills", "Ghost") == -3 && !Scoreboard::setScore("kills", "", 1),
                    "the made up player's score");
            const auto scores = Scoreboard::scores("kills");
            same(scores.size(), (size_t) 2, "the scores listed");
            for (const falcon::Score &score: scores) {
                const bool ghost = score.name == "Ghost";
                require(score.value == (ghost ? -3 : 7) && score.entity.handle() == (ghost ? nullptr : body.handle()),
                        "the score of " + score.name);
            }
            for (const DisplaySlot slot: {DisplaySlot::Sidebar, DisplaySlot::List, DisplaySlot::BelowName}) {
                require(!Scoreboard::displayed(slot) && Scoreboard::setDisplay(slot, "kills", true)
                                && Scoreboard::displayed(slot) == "kills",
                        "the objective is not shown");
                Scoreboard::clearDisplay(slot);
                require(!Scoreboard::displayed(slot), "the objective is still shown");
            }
            require(!Scoreboard::setDisplay(DisplaySlot::Sidebar, "none")
                            && !Scoreboard::setDisplay((DisplaySlot) 3, "kills"),
                    "a display that cannot be");
            require(Scoreboard::resetScore("kills", body) && !Scoreboard::resetScore("kills", body)
                            && Scoreboard::resetScore("kills", "Ghost") && !Scoreboard::resetScore("kills", "Ghost"),
                    "the scores were not reset once");
            require(Scoreboard::removeObjective("kills") && !Scoreboard::removeObjective("kills")
                            && Scoreboard::objectives().empty(),
                    "the objective stayed");
        }
    }

    std::vector<Case> presentationCases() {
        return {{"texts", &texts},
                {"translated", &translated},
                {"channels", &channels},
                {"sidebar", &sidebar},
                {"boss-bars", &bossBars},
                {"hud", &hud},
                {"fog", &fog},
                {"camera", &camera},
                {"input", &input},
                {"sounds-and-particles", &soundsAndParticles},
                {"scoreboard", &scoreboard}};
    }
}
