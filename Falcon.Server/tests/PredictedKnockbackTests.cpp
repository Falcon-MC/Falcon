#include "Core/Utility/BinaryStream.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/MovePlayerPacket.h"
#include "Protocol/Packets/NetworkStackLatencyPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <deque>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

class MovementInputProbe {
public:
    static void step(ServerNetworkHandler &owner, ServerPlayer &player, int64_t tick) {
        owner.mCurrentTick = tick;
        player.setLastChunkPosition((int32_t) std::floor(player.getPosition().x) >> 4,
                                    (int32_t) std::floor(player.getPosition().z) >> 4);
        owner._tickPlayer(player);
    }
};

namespace {
    const float FLOOR_Y = 100.0f;
    const int32_t LIQUID_DEPTH = 8;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    float distance(const Vector3f &a, const Vector3f &b) {
        return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
    }

    enum class Around { Air, Water, Lava };

    // the walk and the fall of a client over a stone floor, written apart from the server's
    struct Client {
        Vector3f mFeet = Vector3f(0.5f, FLOOR_Y, 0.5f);
        Vector3f mVelocity;
        bool mGrounded = true;
        Around mAround = Around::Air;

        // under a still liquid, no key held
        void drift() {
            const bool water = mAround == Around::Water;
            const float drag = water ? 0.8f : 0.5f;
            mFeet = Vector3f(mFeet.x + mVelocity.x, mFeet.y + mVelocity.y, mFeet.z + mVelocity.z);
            mGrounded = false;
            if (mFeet.y <= FLOOR_Y) {
                mFeet.y = FLOOR_Y;
                mGrounded = mVelocity.y <= 0.0f;
                mVelocity.y = 0.0f;
            }
            mVelocity = Vector3f(mVelocity.x * drag, mVelocity.y * drag - (water ? 0.005f : 0.02f),
                                 mVelocity.z * drag);
        }

        void move(float forward) {
            if (mAround != Around::Air) {
                drift();
                return;
            }
            const float friction = mGrounded ? 0.91f * 0.6f : 0.91f;
            mVelocity.z += forward * 0.98f * (mGrounded ? 0.1f : 0.02f);
            mFeet = Vector3f(mFeet.x + mVelocity.x, mFeet.y + mVelocity.y, mFeet.z + mVelocity.z);
            mGrounded = false;
            if (mFeet.y <= FLOOR_Y) {
                mFeet.y = FLOOR_Y;
                mGrounded = mVelocity.y <= 0.0f;
                mVelocity.y = 0.0f;
            }
            mVelocity = Vector3f(mVelocity.x * friction, (mVelocity.y - 0.08f) * 0.98f, mVelocity.z * friction);
        }
    };

    struct Arena {
        ServerNetworkHandler mOwner{"Predicted knockback", "", 2};
        Level *mLevel = nullptr;
        ServerPlayer *mVictim = nullptr;
        ServerPlayer *mAttacker = nullptr;
        Client mClient;
        // the same player had it no ping at all
        Client mInstant;
        float mForward = 0.0f;
        bool mTakesKnockback = true;
        int64_t mTick = 0;
        int64_t mDelay = 4;
        uint64_t mLastTimestamp = 0;

        struct OnItsWay {
            int64_t mDue;
            uint64_t mTimestamp;
            Vector3f mMotion;
        };
        std::deque<OnItsWay> mOnTheirWay;

        explicit Arena(bool predicted, Around around = Around::Air) {
            mClient.mAround = mInstant.mAround = around;
            PropertiesSettings settings;
            settings.setProperty("predicted-knockback", predicted ? "true" : "false");
            mOwner.setProperties(settings);
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            for (int32_t chunkX = -1; chunkX <= 1; ++chunkX) {
                for (int32_t chunkZ = -1; chunkZ <= 1; ++chunkZ) {
                    mLevel->dropChunk(chunkX, chunkZ);
                    LevelChunk &chunk = mLevel->insertChunk(LevelChunk(chunkX, chunkZ));
                    for (int32_t x = 0; x < 16; ++x) {
                        for (int32_t z = 0; z < 16; ++z)
                            chunk.setBlock(x, (int32_t) FLOOR_Y - 1, z, VanillaBlocks::STONE().toBlockState());
                    }
                    if (around != Around::Air)
                        flood(chunk, around == Around::Water ? VanillaBlocks::WATER() : VanillaBlocks::LAVA());
                    chunk.setPopulated(true);
                }
            }
            mOwner.getNetworkHandler().setOutboundFilter([this](const NetworkIdentifier &, std::string &bytes) {
                ReadOnlyBinaryStream header(bytes);
                unsigned char sender = 0, recipient = 0;
                if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::NetworkStackLatency)
                    return false;
                ReadOnlyBinaryStream body(bytes);
                NetworkStackLatencyPacket packet;
                packet.readHeader(body);
                packet.read(body, mOwner.getCodecContext());
                mLastTimestamp = packet.mTimestamp;
                return false;
            });
            mVictim = &player(7001, mClient.mFeet);
            mAttacker = &player(7002, Vector3f(-1.5f, FLOOR_Y, 0.5f));
            // the lava must not end the push
            if (around == Around::Lava)
                mVictim->setGameType((int32_t) GameType::Creative);
        }

        static void flood(LevelChunk &chunk, const Block &liquid) {
            for (int32_t x = 0; x < 16; ++x) {
                for (int32_t z = 0; z < 16; ++z) {
                    for (int32_t y = 0; y < LIQUID_DEPTH; ++y)
                        chunk.setBlock(x, (int32_t) FLOOR_Y + y, z, liquid.toBlockState());
                }
            }
        }

        ~Arena() {
            mOwner.getNetworkHandler().setOutboundFilter(nullptr);
        }

        ServerPlayer &player(uint64_t runtimeId, const Vector3f &position) {
            const NetworkIdentifier id(std::to_string(runtimeId), runtimeId);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.setName("Player" + std::to_string(runtimeId));
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(*mLevel);
            player.setPosition(position);
            player.setOnGround(true);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            return player;
        }

        void push(float x, float z) {
            mOwner.knockBack(*mVictim, x, z, 0.4f, 0.4f);
            mOnTheirWay.push_back({mTick + mDelay, 0, mVictim->getMotion()});
            mInstant.mVelocity = mVictim->getMotion();
        }

        // one tick of the server, then of the client whose answers are all late
        void tick() {
            mVictim->getAcknowledgements().flush(mOwner, mVictim->getNetworkIdentifier());
            for (OnItsWay &sent: mOnTheirWay) {
                if (sent.mTimestamp == 0)
                    sent.mTimestamp = mLastTimestamp;
            }

            mVictim->getPredictedKnockback().tick(mOwner, *mVictim);
            ++mTick;
            while (!mOnTheirWay.empty() && mOnTheirWay.front().mDue <= mTick) {
                require(mVictim->getAcknowledgements().acknowledge(mOnTheirWay.front().mTimestamp),
                        "the push was not followed by a request to acknowledge");
                if (mTakesKnockback)
                    mClient.mVelocity = mOnTheirWay.front().mMotion;
                mOnTheirWay.pop_front();
            }
            mClient.move(mForward);
            mInstant.move(mForward);
            PlayerAuthInputPacket input;
            input.mTick = mTick;
            input.mPosition = Vector3f(mClient.mFeet.x, mClient.mFeet.y + 1.62f, mClient.mFeet.z);
            input.mMotionY = mForward;
            require(mVictim->getMovementInputs().enqueue(input), "an input was refused");
            MovementInputProbe::step(mOwner, *mVictim, mTick);
            require(distance(mVictim->getPosition(), mClient.mFeet) < 0.001f,
                    "the victim is not where its client says");
        }
    };

    // seen flying off in the tick of the hit, on the way it would take without ping, until its client has caught up
    void fliesOffAtOnce() {
        for (const int64_t delay: {2, 4, 8}) {
            Arena arena(true);
            arena.mDelay = delay;
            for (int32_t tick = 0; tick < 5; ++tick)
                arena.tick();

            const Vector3f start = arena.mVictim->getPosition();
            arena.push(1.0f, 0.0f);
            const std::string late = " with an answer " + std::to_string(delay) + " ticks late";
            for (int32_t tick = 0; tick < 60; ++tick) {
                Client expected = arena.mInstant;
                expected.move(0.0f);
                arena.tick();
                if (tick == 0)
                    require(arena.mVictim->getShownPosition().x > start.x + 0.35f
                                    && distance(arena.mVictim->getPosition(), start) < 0.001f,
                            "the others did not see the push at once" + late);
                if (tick < 8)
                    require(distance(arena.mVictim->getShownPosition(), expected.mFeet) < 0.1f,
                            "the push shown is not the one the client makes" + late);
            }
            require(!arena.mVictim->getPredictedKnockback().isActive(), "the prediction never ended" + late);
            require(distance(arena.mVictim->getShownPosition(), arena.mClient.mFeet) < 0.001f,
                    "the player was left away from its real place" + late);
        }
    }

    // the drag of the liquid, not the one of the air
    void liquidsSlowThePush() {
        for (const Around around: {Around::Water, Around::Lava}) {
            Arena arena(true, around);
            for (int32_t tick = 0; tick < 5; ++tick)
                arena.tick();

            const std::string where = around == Around::Water ? " in water" : " in lava";
            const Vector3f start = arena.mVictim->getPosition();
            arena.push(1.0f, 0.0f);
            for (int32_t tick = 0; tick < 60; ++tick) {
                Client expected = arena.mInstant;
                expected.move(0.0f);
                arena.tick();
                if (tick == 0)
                    require(arena.mVictim->getShownPosition().x > start.x + 0.2f
                                    && distance(arena.mVictim->getPosition(), start) < 0.05f,
                            "the others did not see the push at once" + where);
                if (tick < 8)
                    require(distance(arena.mVictim->getShownPosition(), expected.mFeet) < 0.1f,
                            "the push shown is not the one the client makes" + where);
            }
            require(!arena.mVictim->getPredictedKnockback().isActive(), "the prediction never ended" + where);
        }
    }

    // a wrong guess slides back: a client that ignores the push, or that was walking against it
    void wrongGuessesSlideBack() {
        for (const bool ignores: {true, false}) {
            Arena arena(true);
            arena.mTakesKnockback = !ignores;
            arena.mForward = ignores ? 0.0f : 1.0f;
            for (int32_t tick = 0; tick < 10; ++tick)
                arena.tick();

            arena.push(0.0f, -1.0f);
            arena.tick();
            Vector3f previous = arena.mVictim->getShownPosition();
            for (int32_t tick = 0; tick < 60; ++tick) {
                arena.tick();
                const Vector3f shown = arena.mVictim->getShownPosition();
                require(distance(shown, previous) < 0.8f, "the shown player jumped");
                previous = shown;
            }
            require(!arena.mVictim->getPredictedKnockback().isActive()
                            && distance(previous, arena.mClient.mFeet) < 0.001f,
                    "a wrong guess was never made up for");
        }
    }

    // a combo: the second hit lands on the player the attacker sees, and pushes it on from there
    void hitsFollowWhatTheAttackerSees() {
        Arena arena(true);
        arena.mDelay = 9;
        for (int32_t tick = 0; tick < 3; ++tick)
            arena.tick();
        arena.push(1.0f, 0.0f);
        for (int32_t tick = 0; tick < 7; ++tick)
            arena.tick();

        ServerPlayer &attacker = *arena.mAttacker;
        ServerPlayer &victim = *arena.mVictim;
        const Vector3f shown = victim.getShownPosition();
        require(shown.x > victim.getPosition().x + 1.2f, "the victim is not shown away from its real place");

        // so close that the real place is well off its look
        attacker.setPosition(Vector3f(shown.x, FLOOR_Y, shown.z - 1.5f));
        attacker.setRotation(Vector3f(0.0f, 180.0f, 180.0f));
        require(!attacker.attackActor(arena.mOwner, victim.getRuntimeId(), true), "a player looking away hit");
        attacker.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        const float health = victim.getHealth();
        require(attacker.attackActor(arena.mOwner, victim.getRuntimeId(), true) && victim.getHealth() < health,
                "a hit on the player the attacker sees was refused");
        require(victim.getMotion().z > 0.3f, "the hit did not push away from the attacker as it sees the victim");
    }

    void observerSeesThePush(bool predicted) {
        Arena arena(predicted);
        ServerPlayer &victim = *arena.mVictim;
        ServerPlayer &viewer = *arena.mAttacker;
        viewer.getVisiblePlayers().insert(victim.getRuntimeId());
        int pushes = 0, remotePushes = 0, moves = 0;
        arena.mOwner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            const auto type = Packet::peekId(header, sender, recipient);
            if (type == MinecraftPacketIds::SetActorMotion) {
                if (id == victim.getNetworkIdentifier())
                    ++pushes;
                else
                    ++remotePushes;
            }
            if (type == MinecraftPacketIds::MovePlayer && id == viewer.getNetworkIdentifier())
                ++moves;
            return false;
        });
        victim.markMoveBroadcast();
        arena.mOwner.knockBack(victim, 1.0f, 0.0f, 0.4f, 0.4f);
        victim.getPredictedKnockback().tick(arena.mOwner, victim);
        victim.setPosition(Vector3f(0.9f, FLOOR_Y + 0.4f, 0.5f));
        arena.mOwner.broadcastPlayerMove(victim);
        arena.mOwner.getNetworkHandler().setOutboundFilter(nullptr);
        require(pushes == 1 && remotePushes == (predicted ? 0 : 1), "a viewer did not get the push with the moves");
        require(moves == 1, "the viewer missed the resulting movement");
    }

    // two inputs that arrive together are two moves for who watches, each with its own tick
    void oneMoveForEachInput() {
        Arena arena(false);
        ServerPlayer &victim = *arena.mVictim;
        ServerPlayer &viewer = *arena.mAttacker;
        viewer.getVisiblePlayers().insert(victim.getRuntimeId());
        std::vector<int64_t> ticks;
        arena.mOwner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (!(id == viewer.getNetworkIdentifier())
                || Packet::peekId(header, sender, recipient) != MinecraftPacketIds::MovePlayer)
                return false;
            ReadOnlyBinaryStream body(bytes);
            MovePlayerPacket packet;
            packet.readHeader(body);
            packet.read(body, arena.mOwner.getCodecContext());
            ticks.push_back(packet.mTick);
            return false;
        });
        PlayerAuthInputPacket input;
        for (const int64_t tick: {42, 43}) {
            input.mTick = tick;
            input.mPosition = Vector3f(0.5f + 0.1f * (float) (tick - 41), FLOOR_Y + 1.62f, 0.5f);
            require(victim.getMovementInputs().enqueue(input), "a movement was refused");
        }
        MovementInputProbe::step(arena.mOwner, victim, 5000);
        MovementInputProbe::step(arena.mOwner, victim, 5001);
        arena.mOwner.broadcastPlayerMove(victim);
        arena.mOwner.getNetworkHandler().setOutboundFilter(nullptr);
        std::string shown;
        for (const int64_t tick: ticks)
            shown += " " + std::to_string(tick);
        require(shown == " 42 43", "two inputs were not shown as two moves on their own ticks:" + shown);
    }

    void motionUsesProcessedInput(bool predicted) {
        Arena arena(predicted);
        ServerPlayer &victim = *arena.mVictim;
        MovementInputProbe::step(arena.mOwner, victim, 5000);
        std::deque<uint64_t> ticks;
        arena.mOwner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &bytes) {
            if (!(id == victim.getNetworkIdentifier()))
                return false;
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::SetActorMotion)
                return false;
            ReadOnlyBinaryStream body(bytes);
            SetActorMotionPacket packet;
            packet.readHeader(body);
            packet.read(body, arena.mOwner.getCodecContext());
            if (packet.mRuntimeActorId == victim.getRuntimeId())
                ticks.push_back(packet.mTick);
            return false;
        });

        arena.mOwner.knockBack(victim, 1.0f, 0.0f, 0.4f, 0.4f);
        require(ticks.size() == 1 && ticks.front() == 0, "a push before the first input used the server tick");

        PlayerAuthInputPacket input;
        input.mTick = 42;
        input.mPosition = Vector3f(0.5f, FLOOR_Y + 1.62f, 0.5f);
        require(victim.getMovementInputs().enqueue(input), "first movement refused");
        MovementInputProbe::step(arena.mOwner, victim, 5001);
        input.mTick = 43;
        require(victim.getMovementInputs().enqueue(input), "second movement refused");
        arena.mOwner.knockBack(victim, 1.0f, 0.0f, 0.4f, 0.4f);
        require(ticks.size() == 2 && ticks.back() == 42, "a push did not use the last processed player input");
    }

    void queuedInputBeforeTheHit(bool predicted) {
        Arena arena(predicted);
        PropertiesSettings settings;
        settings.setProperty("movement-simulation", "true");
        settings.setProperty("predicted-knockback", predicted ? "true" : "false");
        arena.mOwner.setProperties(settings);
        arena.tick();
        ServerPlayer &victim = *arena.mVictim;
        const Vector3f before = victim.getPosition();
        arena.mOwner.knockBack(victim, 1.0f, 0.0f, 0.4f, 0.4f);
        arena.mClient.mVelocity = victim.getMotion();
        PlayerAuthInputPacket input;
        input.mTick = 2;
        input.mPosition = Vector3f(before.x, before.y + 1.62f, before.z);
        require(victim.getMovementInputs().enqueue(input), "the pre-hit input was refused");
        victim.getAcknowledgements().acknowledgeAll();
        MovementInputProbe::step(arena.mOwner, victim, 2);
        require(distance(victim.getPosition(), before) < 0.001f, "a queued input took the hit early");

        arena.mClient.move(0.0f);
        const Vector3f after = arena.mClient.mFeet;
        input.mTick = 3;
        input.mPosition = Vector3f(after.x, after.y + 1.62f, after.z);
        require(victim.getMovementInputs().enqueue(input), "the post-hit input was refused");
        MovementInputProbe::step(arena.mOwner, victim, 3);
        require(distance(victim.getPosition(), after) < 0.001f, "the first input after the reply missed the hit");
    }

    void consecutivePushes() {
        Arena arena(false);
        ServerPlayer &victim = *arena.mVictim;
        const Vector3f first(0.4f, 0.4f, 0.0f);
        const Vector3f second(0.0f, 0.4f, 0.4f);
        PlayerAuthInputPacket input;
        input.mTick = 10;
        require(victim.getMovementInputs().enqueue(input), "first input refused");
        victim.scheduleKnockback(first);
        victim.getAcknowledgements().acknowledgeAll();
        input.mTick = 11;
        require(victim.getMovementInputs().enqueue(input), "second input refused");
        victim.scheduleKnockback(first);
        victim.scheduleKnockback(second);
        victim.getAcknowledgements().acknowledgeAll();
        Vector3f motion;
        require(!victim.takeKnockback(10, motion), "the first push arrived too soon");
        require(victim.takeKnockback(11, motion) && motion == first, "the second push replaced the first");
        require(victim.takeKnockback(14, motion) && motion == second, "skipping inputs lost the final velocity");
        require(!victim.takeKnockback(15, motion), "the same push was applied twice");
    }

    void teleportsEndIt() {
        Arena arena(true);
        arena.tick();
        arena.push(1.0f, 0.0f);
        arena.tick();
        require(arena.mVictim->getPredictedKnockback().isActive(), "the push was not predicted");
        arena.mVictim->teleport(arena.mOwner, Vector3f(8.5f, FLOOR_Y, 8.5f));
        require(!arena.mVictim->getPredictedKnockback().isActive()
                        && distance(arena.mVictim->getShownPosition(), Vector3f(8.5f, FLOOR_Y, 8.5f)) < 0.001f,
                "a teleported player is still shown on the way of a push");
        arena.mVictim->getAcknowledgements().acknowledgeAll();
        Vector3f motion;
        require(!arena.mVictim->takeKnockback(10, motion), "a late reply restored a push after teleporting");
    }

    void onlyWhereItHelps() {
        PredictedKnockback still;
        PropertiesSettings settings;
        const int maxPing = settings.getPredictedKnockbackMaxPing();
        for (const int ping: {-1, 50, 200, 500})
            require(still.helpsAtPing(ping, maxPing), "no prediction at a ping of " + std::to_string(ping));
        for (const int ping: {0, 49, 501, 2000})
            require(!still.helpsAtPing(ping, maxPing), "a prediction at a ping of " + std::to_string(ping));

        settings.setProperty("predicted-knockback-max-ping", "300");
        require(settings.getPredictedKnockbackMaxPing() == 300, "the longest ping is not read from the settings");

        Arena arena(true);
        arena.tick();
        arena.push(1.0f, 0.0f);
        const PredictedKnockback &pushed = arena.mVictim->getPredictedKnockback();
        require(pushed.helpsAtPing(49, maxPing) && !pushed.helpsAtPing(501, maxPing),
                "a second hit is judged as the first one");
    }

    void offByDefault() {
        PropertiesSettings defaults;
        require(!defaults.getPredictedKnockback(), "the experiment is on by default");

        Arena arena(false);
        arena.tick();
        arena.push(1.0f, 0.0f);
        arena.tick();
        require(!arena.mVictim->getPredictedKnockback().isActive()
                        && distance(arena.mVictim->getShownPosition(), arena.mVictim->getPosition()) == 0.0f,
                "a push was predicted with the setting off");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-knockback-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        fliesOffAtOnce();
        liquidsSlowThePush();
        wrongGuessesSlideBack();
        hitsFollowWhatTheAttackerSees();
        observerSeesThePush(false);
        observerSeesThePush(true);
        oneMoveForEachInput();
        motionUsesProcessedInput(false);
        motionUsesProcessedInput(true);
        queuedInputBeforeTheHit(false);
        queuedInputBeforeTheHit(true);
        consecutivePushes();
        teleportsEndIt();
        onlyWhereItHelps();
        offByDefault();
        std::cout << "predicted knockback checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
