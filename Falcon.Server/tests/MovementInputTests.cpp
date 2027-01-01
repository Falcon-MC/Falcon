#include "World/Actor/Component/FallFlyTicksComponent.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/Movement/ActorMovementSystem.h"
#include "World/Actor/Movement/ActorMovementTickNeededComponent.h"
#include "World/Actor/Component/VehicleInputIntentComponent.h"
#include "World/Actor/Movement/MobMovementFrictionSystem.h"
#include "World/Actor/Movement/ServerPlayerMovementComponent.h"
#include "World/Actor/Movement/PlayerMovementSimulator.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Movement/Systems/DolphinBoostSystem.h"
#include "World/Actor/Movement/Systems/MovementInputSystem.h"
#include "World/Actor/Movement/Systems/SwimControlSystem.h"
#include "World/Actor/Movement/Systems/WaterTravelSystem.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Movement/Systems/PlayerPredictionSystem.h"
#include "World/Actor/Movement/Systems/ClientAcceptanceSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Vehicle/BoatActor.h"
#include "World/Actor/Vehicle/MinecartActor.h"
#include "Network/ServerNetworkHandler.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/Handler/NetworkHandler.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "Scripting/BehaviorPackManager.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BaseRailBlock.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Block/LavaBlock.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/ElytraItem.h"
#include "Protocol/Packets/MobEffectPacket.h"
#include "Protocol/Packets/MovementEffectPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/UpdateAttributesPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Core/Debug/BedrockLog.h"
#include "Core/Event/EventBus.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

class MovementInputProbe {
public:
    static void receive(ServerNetworkHandler &owner, const NetworkIdentifier &id, const PlayerAuthInputPacket &packet) {
        owner.handle(id, packet);
    }

    static void step(ServerNetworkHandler &owner, ServerPlayer &player, int64_t tick, double milliseconds = 0,
                     bool runCatchup = true) {
        owner.mCurrentTick = tick;
        // movement only; chunk streaming has its own lifecycle tests
        player.setLastChunkPosition((int32_t) std::floor(player.getPosition().x) >> 4,
                                    (int32_t) std::floor(player.getPosition().z) >> 4);
        owner.mTickDurationSamples.clear();
        owner.mTickDurationSamples.push_back(milliseconds);
        owner.mPlayerMovementCatchup.clear();
        owner._tickPlayer(player);
        if (runCatchup)
            catchup(owner);
    }

    static void catchup(ServerNetworkHandler &owner) {
        owner._tickPlayerMovementCatchup();
    }
};

namespace {
    // the game keeps a mover's horizontal velocity next to a missing chunk: fixtures need their neighbours
    void loadChunksAround(Level &level, int32_t chunkX, int32_t chunkZ) {
        for (int32_t x = chunkX - 1; x <= chunkX + 1; ++x) {
            for (int32_t z = chunkZ - 1; z <= chunkZ + 1; ++z)
                level.getChunk(x, z);
        }
    }

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    PlayerAuthInputPacket input(int64_t tick, float x = 0.5f) {
        PlayerAuthInputPacket packet;
        packet.mTick = tick;
        packet.mPosition = Vector3f(x, 251.62f, 0.5f);
        return packet;
    }

    void enableMovementSimulation(ServerNetworkHandler &owner) {
        PropertiesSettings settings;
        settings.setProperty("movement-simulation", "true");
        owner.setProperties(settings);
    }

    void checkTimeline() {
        PropertiesSettings defaults;
        require(!defaults.getMovementSimulation() && !defaults.getServerAuthoritativeMovementStrict(),
                "Movement simulation and strict mode must be disabled by default");
        require(PropertiesSettings::getDefaultContents().find("movement-simulation=false\n") != std::string::npos,
                "Generated server.properties omitted the movement simulation switch");
        require(PropertiesSettings::getDefaultContents().find("\nsimulation=") == std::string::npos,
                "Generated server.properties kept the former simulation name");
        require(defaults.getPlayerTickThrottledInputBatchSize() == -1
                        && defaults.getPlayerTickThrottledMaxTickCredits() == -1,
                "BDS tick policy defaults differ");
        ServerPlayerMovementComponent timeline;
        auto packet = input(100);
        packet.mInputData = {(int32_t) PlayerAuthInputData::StartJumping};
        require(timeline.enqueue(packet), "First input rejected");
        packet.mInputData.clear();
        require(!timeline.enqueue(input(100)) && !timeline.enqueue(input(99)) && !timeline.enqueue(input(-1)),
                "Duplicate, old or negative tick entered the timeline");
        timeline.beginTick(1, -1, -1);
        const auto stored = timeline.takeNext();
        require(stored != nullptr && stored->mTick == 100
                        && stored->hasInputFlag((int32_t) PlayerAuthInputData::StartJumping),
                "Input was not owned by the queue");
        require(timeline.credits() == 0 && timeline.lastProcessedTick() == 100, "Input did not consume one credit");
        timeline.beginTick(1, -1, -1);
        require(timeline.credits() == 0, "Same server tick minted credits twice");
        timeline.beginTick(0, -1, -1);
        require(timeline.credits() == 0, "Backward server tick minted credits");
        require(timeline.enqueue(input(std::numeric_limits<int64_t>::max())), "Client tick origin was constrained");
        require(timeline.takeNext() == nullptr && timeline.credits() == 0, "A client tick jump minted credits");
        timeline.beginTick(2, -1, -1);
        require(timeline.takeNext() != nullptr, "Next server tick did not replenish a credit");

        ServerPlayerMovementComponent burst;
        burst.beginTick(1, -1, -1);
        for (int64_t tick = 1; tick <= 4; ++tick)
            require(burst.enqueue(input(tick)), "Burst enqueue failed");
        require(burst.takeNext()->mTick == 3, "BDS policy did not discard inputs beyond credits + 1");
        require(burst.takeNext() == nullptr && burst.pendingCount() == 1, "Uncredited tail was not deferred");
        burst.beginTick(2, -1, -1);
        require(burst.takeNext()->mTick == 4, "Deferred tail was lost");
        burst.beginTick(102, 5, 2);
        require(burst.credits() == 5, "Configured credit cap was ignored");
        for (int64_t tick = 5; tick <= 8; ++tick)
            burst.enqueue(input(tick));
        require(burst.takeNext()->mTick == 7 && burst.takeNext()->mTick == 8,
                "Configured batch policy did not retain the newest inputs");
        require(burst.credits() == 3, "Discarded inputs consumed credits");
        burst.enqueue(input(9));
        burst.clearPending();
        require(burst.pendingCount() == 0 && !burst.enqueue(input(9)) && burst.enqueue(input(10)),
                "Clearing pending coordinates reopened old client ticks");

        ServerPlayerMovementComponent full;
        for (size_t i = 0; i < ServerPlayerMovementComponent::MAX_PENDING_INPUTS; ++i)
            require(full.enqueue(input((int64_t) i)), "Queue filled before its bound");
        require(!full.enqueue(input(1000)) && full.pendingCount() == 1000, "Queue exceeded the BDS bound");
        full.beginTick(1, 0, -1);
        require(full.takeNext() == nullptr && full.pendingCount() == 1, "Zero-credit policy differs");
        full.beginTick(2, 1, -1);
        require(full.takeNext()->mTick == 999, "Latest deferred input was not retained");
        require(full.enqueue(input(1000)), "Full-queue rejection advanced the accepted tick");
        full.beginTick(3, 1, 0);
        require(full.takeNext() == nullptr && full.pendingCount() == 0, "Zero-sized batch policy differs");
        require(ServerPlayerMovementComponent::catchupSteps(0) == 1
                        && ServerPlayerMovementComponent::catchupSteps(49.9) == 1
                        && ServerPlayerMovementComponent::catchupSteps(50) == 3
                        && ServerPlayerMovementComponent::catchupSteps(100) == 5
                        && ServerPlayerMovementComponent::catchupSteps(1000000) == 41,
                "BDS catchup budget differs");
        require(ServerPlayerMovementComponent::catchupSteps(std::numeric_limits<double>::infinity()) == 1,
                "Nonfinite timing produced an unbounded catchup budget");
    }

    void checkSprintAttributeSynchronization() {
        auto attributes = ActorAttributes::createPlayerDefaults();
        const auto movement = [](const std::vector<AttributeData> &values) {
            for (const auto &value: values)
                if (value.mName == "minecraft:movement")
                    return value;
            throw std::runtime_error("Missing movement attribute in player update");
        };
        for (float speed: {0.1f, 0.14f, 0.07f}) {
            attributes.set("minecraft:movement", speed);
            const auto sprint = movement(attributes.getPlayerUpdate(true));
            require(std::fabs(sprint.mValue - speed * 1.3f) < 0.000001f && sprint.mModifiers.size() == 1
                            && sprint.mModifiers.front().mId == "d208fc00-42aa-4aad-9276-d5446530de43"
                            && sprint.mModifiers.front().mOperation == AttributeOperation::MultiplyTotal
                            && sprint.mModifiers.front().mOperand == 2
                            && std::fabs(sprint.mModifiers.front().mAmount - 0.3f) < 0.000001f,
                    "Sprint update omitted the BDS movement modifier or effective speed");
            const auto walk = movement(attributes.getPlayerUpdate(false));
            require(walk.mValue == speed && walk.mModifiers.empty() && attributes.get("minecraft:movement") == speed,
                    "Stopping sprint retained the client boost or changed the server base speed");
        }
    }

    void checkPositionReconciliation() {
        const auto close = [](float actual, float expected, const char *message) {
            require(std::fabs(actual - expected) < 0.000001f, message);
        };
        {
            PlayerMovementValidator validator;
            Vector3f position(0, 0, 0);
            validator.allowDismountPosition();
            require(validator.takeDismountPosition(position, Vector3f(14, 0, 0)),
                    "A non strict exit inside 15 blocks was refused");
            require(!validator.takeDismountPosition(position, Vector3f(14, 0, 0)),
                    "The exit tolerance outlived its input");
            validator.allowDismountPosition();
            require(!validator.takeDismountPosition(position, Vector3f(16, 0, 0)),
                    "An exit beyond 15 blocks was accepted");
        }
        for (bool strict: {false, true}) {
            PlayerMovementValidator validator;
            Vector3f position(0, 0, 0);
            require(!validator.reconcile(position, Vector3f(1, 0, 0), 5, 0.5f, strict),
                    "Correction ignored the initial BDS delay");
            require(validator.reconcile(position, Vector3f(1, 0, 0), 6, 0.5f, strict),
                    "Large position error was not corrected in both modes");
            require(!validator.reconcile(position, Vector3f(1, 0, 0), 11, 0.5f, strict)
                            && validator.reconcile(position, Vector3f(1, 0, 0), 12, 0.5f, strict),
                    "Corrections did not respect the strict greater-than-five tick gate");
            validator.reset();
            require(!validator.reconcile(position, Vector3f(0.004f, 0, 0), 100, 0.5f, strict),
                    "Strict mode rejected a position within BDS fine tolerance");
            close(position.x, 0.004f, "Fine tolerance did not adopt the client position");
        }

        PlayerMovementValidator normal;
        PlayerMovementValidator strict;
        Vector3f gradual(0, 0, 0);
        Vector3f authoritative(0, 0, 0);
        require(!normal.reconcile(gradual, Vector3f(0.3f, 0.4f, 0), 100, 0.5f, false),
                "Normal mode corrected instead of gradually reconciling");
        close(gradual.x, 0.003f, "Normal reconciliation was not normalized in 3D");
        close(gradual.y, 0.004f, "Normal reconciliation exceeded the BDS step");
        require(strict.reconcile(authoritative, Vector3f(0.3f, 0.4f, 0), 100, 0.5f, true),
                "Strict mode did not replace gradual adoption with a correction");
        close(authoritative.x, 0.0f, "Strict correction adopted untrusted coordinates");

        normal.reset();
        gradual = Vector3f(0, 0, 0);
        require(!normal.reconcile(gradual, Vector3f(0.6f, 0, 0), 100, 0.5f, false),
                "Acceptance threshold was incorrectly squared a second time");
        require(normal.reconcile(gradual, Vector3f(0.72f, 0, 0), 101, 0.5f, false),
                "Normal mode accepted an error above the squared-distance threshold");
        normal.reset();
        for (uint64_t tick = 100; tick < 110; ++tick) {
            gradual = Vector3f(0, 0, 0);
            require(!normal.reconcile(gradual, Vector3f(0.1f, 0, 0), tick, 0.5f, false),
                    "Gradual reconciliation exhausted its budget too early");
        }
        gradual = Vector3f(0, 0, 0);
        require(normal.reconcile(gradual, Vector3f(0.1f, 0, 0), 110, 0.5f, false),
                "Persistent drift exceeded ten BDS adjustments without a correction");

        strict.reset();
        authoritative = Vector3f(0, 0, 0);
        strict.onMovementEffect(100);
        require(!strict.reconcile(authoritative, Vector3f(0.1f, 0, 0), 120, 0.5f, true),
                "Movement effect grace ended before 20 ticks");
        close(authoritative.x, 0.0f, "Movement effect grace adopted the client position");
        require(strict.reconcile(authoritative, Vector3f(0.1f, 0, 0), 121, 0.5f, true),
                "Movement effect grace did not expire");
        strict.reset();
        strict.onMovementEffect(100);
        require(strict.reconcile(authoritative, Vector3f(1, 0, 0), 101, 0.5f, true),
                "Movement effect grace bypassed the large-error check");
        normal.reset();
        gradual = Vector3f(0, 0, 0);
        require(!normal.reconcile(gradual, Vector3f(0, 0, 0), 100, 0.0f, false),
                "Zero threshold rejected an exact match in normal mode");
        require(normal.reconcile(gradual, Vector3f(0.001f, 0, 0), 101, 0.0f, false),
                "Zero threshold accepted displacement");
    }

    void checkPredictionVelocityFeedback() {
        ServerNetworkHandler owner("Prediction feedback regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer player(id, 7400);
        PlayerAuthInputPacket packet;
        packet.mTick = 100;
        Vector3f reported(10.3f, 80.4f, 20.0f);
        auto &registry = owner.getPlayerMovementRegistry();
        registry.prepare(player.getRuntimeId(), packet, reported, player.getMovementValidator(), false);
        PlayerMovementContext context{owner, id, player, owner.getLevelFor(player), registry, player.getRuntimeId()};
        context.state.simulated = Vector3f(10.0f, 80.0f, 20.0f);
        context.state.velocity = Vector3f(0.1f, 0.2f, 0.3f);
        PlayerPredictionSystem::tick(context);
        require(reported.x == 10.0f && reported.y == 80.0f && reported.z == 20.0f,
                "Soft reconciliation moved the current physical position instead of steering velocity");
        require(std::fabs(player.getSimulatedVelocity().x - 0.103f) < 0.000005f
                        && std::fabs(player.getSimulatedVelocity().y - 0.204f) < 0.000005f
                        && player.getSimulatedVelocity().z == 0.3f,
                "BDS acceptPos displacement was not added to the next tick velocity");
        player.getMovementValidator().reset();
        reported = Vector3f(10.001f, 79.998f, 20.003f);
        context.state.velocity = Vector3f(0.1f, 0.2f, 0.3f);
        PlayerPredictionSystem::tick(context);
        require(reported.x == 10.0f && reported.y == 80.0f && reported.z == 20.0f
                        && std::fabs(player.getSimulatedVelocity().x - 0.101f) < 0.000005f
                        && std::fabs(player.getSimulatedVelocity().y - 0.198f) < 0.000005f
                        && std::fabs(player.getSimulatedVelocity().z - 0.303f) < 0.000005f,
                "Fine-threshold adoption bypassed velocity feedback or lost a signed axis");
        player.getMovementValidator().reset();
        player.getMovementValidator().onMovementEffect(100);
        reported = Vector3f(10.3f, 80.4f, 20.0f);
        context.state.velocity = Vector3f(0.1f, 0.2f, 0.3f);
        PlayerPredictionSystem::tick(context);
        require(player.getSimulatedVelocity().x == 0.1f && player.getSimulatedVelocity().y == 0.2f,
                "Movement-effect grace period still applied acceptance feedback");
        player.getMovementValidator().reset();
        context.prediction.strict = true;
        reported = Vector3f(10.3f, 80.4f, 20.0f);
        PlayerPredictionSystem::tick(context);
        require(player.getSimulatedVelocity().x == 0.1f && player.getSimulatedVelocity().y == 0.2f,
                "A rejected strict-mode position contaminated authoritative velocity");

        player.getMovementValidator().reset();
        context.prediction.strict = false;
        context.state.simulated = Vector3f(10.0f, 80.0f, 20.0f);
        context.state.velocity = Vector3f(0.1f, 0.0f, 0.0f);
        Vector3f clientPosition = context.state.simulated;
        float clientVelocity = 0.11f;
        // a small initial speed mismatch converges instead of exhausting the adjustment budget
        for (int tick = 100; tick < 140; ++tick) {
            packet.mTick = tick;
            clientVelocity += 0.049f;
            clientPosition.x += clientVelocity;
            clientVelocity *= 0.91f;
            context.state.velocity.x += 0.049f;
            context.state.simulated.x += context.state.velocity.x;
            context.state.velocity.x *= 0.91f;
            reported = clientPosition;
            auto comparison = player.getMovementValidator();
            Vector3f checked = context.state.simulated;
            require(!comparison.reconcile(checked, reported, (uint64_t) tick, 0.5f, false),
                    "Small flight speed drift exhausted BDS's acceptance budget instead of converging");
            PlayerPredictionSystem::tick(context);
        }
        require(std::fabs(context.state.simulated.x - clientPosition.x) < 0.005f,
                "Flight reconciliation failed to converge after the initial speed mismatch");
    }

    void checkCorrectionDiagnostics() {
        PlayerMovementValidator validator;
        MovementCorrectionDetails details;
        Vector3f position;
        require(validator.reconcile(position, Vector3f(1, 2, 3), 20, 0.5f, false, &details)
                        && std::string(details.reason) == "position_threshold" && details.error.x == 1.0f
                        && details.error.y == 2.0f && details.error.z == 3.0f && details.distanceSquared == 14.0f
                        && details.threshold == 0.5f && details.previousCorrectionTick == 0,
                "Large-error diagnostics lost the actual comparison or axis error");
        require(!validator.reconcile(position, Vector3f(1, 2, 3), 21, 0.5f, false, &details)
                        && details.reason == nullptr,
                "Correction cooldown retained a stale reason");
        validator.reset();
        require(validator.reconcile(position, Vector3f(0.1f, 0, 0), 20, 0.5f, true, &details)
                        && std::string(details.reason) == "strict_mismatch"
                        && std::fabs(details.fineThreshold - 0.000025f) < 0.00000001f,
                "Strict-mode diagnostics reported the broad threshold as the trigger");
        validator.reset();
        for (uint64_t tick = 20; tick < 30; ++tick) {
            position = Vector3f();
            require(!validator.reconcile(position, Vector3f(0.1f, 0, 0), tick, 0.5f, false, &details)
                            && details.reason == nullptr,
                    "Gradual adjustment was mislabeled as a correction");
        }
        position = Vector3f();
        require(validator.reconcile(position, Vector3f(0.1f, 0, 0), 30, 0.5f, false, &details)
                        && std::string(details.reason) == "adjustment_limit" && details.adjustments == 10,
                "Accumulated-drift diagnostics did not identify the exhausted adjustment budget");

        class CorrectionLog final : public ILogEndPoint {
        public:
            void log(const LogDetails &entry) override {
                if (entry.mMessage.find("[MovementCorrection]") != std::string::npos)
                    messages.push_back(entry.mMessage);
            }

            std::vector<std::string> messages;
        };
        const auto log = std::make_shared<CorrectionLog>();
        BedrockLog::flush();
        BedrockLog::addEndPoint(log);
        ServerNetworkHandler owner("Correction logging regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer player(id, 7200);
        player.setName("CorrectionProbe");
        player.setGameType((int32_t) GameType::Creative);
        player.setFlying(true);
        player.setPosition(Vector3f(134.5f, 250.0f, 2.5f));
        Level &level = owner.getLevelFor(player);
        loadChunksAround(level, 8, 0);
        level.getBlockActors().loadChunk(8, 0, {}, owner.getCodecContext());
        PlayerAuthInputPacket packet;
        packet.mTick = 20;
        packet.mInputData = {(int32_t) PlayerAuthInputData::JumpCurrentRaw,
                             (int32_t) PlayerAuthInputData::SwapOffhand};
        Vector3f reported(135.5f, 252.0f, 5.5f);
        PlayerMovementSimulator::apply(owner, id, player, packet, reported, false);
        BedrockLog::flush();
        BedrockLog::removeEndPoint(log);
        require(log->messages.size() == 1, "A correction did not produce exactly one diagnostic record");
        for (const char *field:
             {"player=CorrectionProbe", "reason=position_threshold", "tick=20 ", "error=(1,2,3)", "distance_squared=14",
              "reported=(135.5,252,5.5)", "predicted=(134.5,250,2.5)", "flags=0000000000000002:2000000000000000",
              "fly=1", "collision=(0,0,0)", "pending_inputs=0"})
            require(log->messages.front().find(field) != std::string::npos,
                    "Movement correction diagnostic omitted or overwrote a measured field");
    }

    void checkStrictReplay(ServerNetworkHandler &owner) {
        const auto path = ServerPaths::getRoot() / "simulation.properties";
        std::ofstream(path) << "server-authoritative-movement-strict=true\n"
                               "player-position-acceptance-threshold=0.000001\n";
        owner.setProperties(PropertiesSettings(path.string()));
        NetworkIdentifier id;
        ServerPlayer immediate(id, 2002);
        const NetworkIdentifier delayedId("strict-replay", 2003);
        ServerPlayer &delayed = owner.getPlayers().try_emplace(delayedId, delayedId, 2003).first->second;
        Level &level = owner.getLevelFor(immediate);
        loadChunksAround(level, 2, 0);
        level.getBlockActors().loadChunk(2, 0, {}, owner.getCodecContext());
        for (int x = 33; x <= 40; ++x)
            for (int y = 245; y <= 253; ++y)
                for (int z = 0; z <= 1; ++z)
                    level.setBlockState(x, y, z, BlockState("minecraft:air"));
        level.setBlockState(34, 248, 0, BlockState("minecraft:stone"));
        level.setBlockState(38, 248, 0, BlockState("minecraft:stone"));
        immediate.setLoginState(ServerPlayer::LoginState::Spawned);
        delayed.setLoginState(ServerPlayer::LoginState::Spawned);
        immediate.setPosition(Vector3f(34.5f, 250.0f, 0.5f));
        delayed.setPosition(Vector3f(38.5f, 250.0f, 0.5f));
        for (int64_t tick = 1; tick <= 10; ++tick) {
            immediate.getMovementInputs().enqueue(input(tick, 34.5f));
            MovementInputProbe::step(owner, immediate, tick);
        }
        for (int64_t tick = 1; tick < 10; ++tick)
            MovementInputProbe::step(owner, delayed, tick);
        for (int64_t tick = 1; tick <= 10; ++tick)
            delayed.getMovementInputs().enqueue(input(tick, 38.5f));
        MovementInputProbe::step(owner, delayed, 10, 1000);
        require(immediate.hasSimulatedPosition() && delayed.hasSimulatedPosition(),
                "Replay equivalence fixture skipped strict physics");
        require(immediate.getSimulatedVelocity().y < 0.0f && immediate.getPosition().y < 250.0f,
                "Replay equivalence fixture did not simulate falling");
        require(std::fabs(immediate.getPosition().y - delayed.getPosition().y) < 0.00001f
                        && std::fabs(immediate.getSimulatedVelocity().y - delayed.getSimulatedVelocity().y) < 0.00001f,
                "Delayed replay diverged from sequential strict simulation");
        require(immediate.isOnGround() && delayed.isOnGround(), "Replay did not preserve landing collision state");
        require(delayed.getMovementInputs().lastProcessedTick() == 10,
                "Catchup used the server tick as the input tick");
    }

    // jump, cooldown, ground/air travel and gravity
    void checkGroundJumpTrajectory() {
        for (bool strict: {false, true}) {
            ServerNetworkHandler owner("Ground trajectory regression", "", 1);
            const auto path = ServerPaths::getRoot() / "ground-trajectory.properties";
            std::ofstream(path) << "simulation=true\nserver-authoritative-movement-strict="
                                << (strict ? "true" : "false") << "\n";
            owner.setProperties(PropertiesSettings(path.string()));
            NetworkIdentifier id;
            ServerPlayer player(id, 5000);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            Level &level = owner.getLevelFor(player);
            for (int chunkZ = 0; chunkZ < 4; ++chunkZ) {
                loadChunksAround(level, 4, chunkZ);
                level.getBlockActors().loadChunk(4, chunkZ, {}, owner.getCodecContext());
            }
            for (int x = 69; x <= 72; ++x)
                for (int z = 0; z < 64; ++z)
                    for (int y = 249; y <= 254; ++y)
                        level.setBlockState(x, y, z, BlockState(y == 249 ? "minecraft:stone" : "minecraft:air"));
            Vector3f expected(70.5f, 250.0f, 2.5f);
            Vector3f velocity;
            bool grounded = true;
            int jumpDelay = 0;
            int jumps = 0;
            player.setPosition(expected);
            player.setOnGround(true);
            // sprints from the first input: started earlier, since the server keeps sprint from StartSprinting
            // and the Sprinting bit alone does not start it
            player.getFlags().set(ActorFlag::Sprinting, true);
            for (int tick = 1; tick <= 60; ++tick) {
                const bool wasGrounded = grounded;
                if (jumpDelay > 0)
                    --jumpDelay;
                const bool jumpHeld = tick > 5;
                const bool takeoff = jumpHeld && grounded && jumpDelay == 0;
                if (takeoff) {
                    velocity.y = std::max(0.42f, velocity.y);
                    velocity.z += 0.2f;
                    jumpDelay = 10;
                    ++jumps;
                }
                velocity.z += (grounded ? 0.13f : 0.026f) * 0.98f;
                const float requestedY = expected.y + velocity.y;
                grounded = requestedY < 250.0f || (grounded && velocity.y == 0.0f);
                expected.y = std::max(250.0f, requestedY);
                expected.z += velocity.z;
                if (grounded)
                    velocity.y = 0.0f;
                velocity.y = (velocity.y - 0.08f) * 0.98f;
                velocity.z *= wasGrounded ? 0.54600006f : 0.91f;
                PlayerAuthInputPacket packet;
                packet.mTick = 100 + tick;
                packet.mPosition = Vector3f(expected.x, expected.y + 1.62f, expected.z);
                packet.mMotionY = 1.0f;
                packet.mInputData = {(int32_t) PlayerAuthInputData::Sprinting};
                if (jumpHeld)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::Jumping);
                // the client flags every takeoff, repeats included
                if (takeoff)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::StartJumping);
                player.getMovementInputs().enqueue(packet);
                MovementInputProbe::step(owner, player, tick);
                require(player.isOnGround() == grounded,
                        "Ground handler overwrote the jump collision state with a block below the player");
                require(std::fabs(player.getPosition().y - expected.y) < 0.00005f
                                && std::fabs(player.getPosition().z - expected.z) < 0.00005f
                                && std::fabs(player.getSimulatedVelocity().z - velocity.z) < 0.00001f,
                        "Held sprint-jump trajectory diverged from the BDS reference");
            }
            require(jumps >= 4, "Trajectory fixture failed to exercise held repeat jumps");
        }
    }

    // a block update arms a movement change on the tick the sprint leaves the edge; the client kept its ground
    // from the Y-first collision and jumps on the next input
    void checkEdgeJumpAfterMovementChange() {
        ServerNetworkHandler owner("Edge jump regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer player(id, 5001);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        Level &level = owner.getLevelFor(player);
        for (int chunkZ = 0; chunkZ < 4; ++chunkZ) {
            loadChunksAround(level, 4, chunkZ);
            level.getBlockActors().loadChunk(4, chunkZ, {}, owner.getCodecContext());
        }
        const float edgeZ = 10.0f;
        for (int x = 69; x <= 72; ++x)
            for (int z = 0; z < 64; ++z)
                for (int y = 240; y <= 254; ++y)
                    level.setBlockState(
                            x, y, z, BlockState(y == 249 && (float) z < edgeZ ? "minecraft:stone" : "minecraft:air"));
        Vector3f expected(70.5f, 250.0f, 2.5f);
        Vector3f velocity;
        bool grounded = true;
        int64_t edgeTick = -1;
        player.setPosition(expected);
        player.setOnGround(true);
        player.getFlags().set(ActorFlag::Sprinting, true);
        for (int tick = 1; tick <= 40 && (edgeTick < 0 || tick <= edgeTick + 3); ++tick) {
            const bool wasGrounded = grounded;
            const bool jump = edgeTick >= 0 && tick == edgeTick + 1;
            if (jump) {
                require(grounded, "Edge fixture lost the Y-first ground before the jump");
                velocity.y = 0.42f;
                velocity.z += 0.2f;
            }
            velocity.z += (grounded ? 0.13f : 0.026f) * 0.98f;
            // Y first: the floor under the box before its horizontal move stops the fall
            const bool supported = expected.z - 0.3f < edgeZ;
            const float requestedY = expected.y + velocity.y;
            const bool collidedY = supported && requestedY < 250.0f;
            grounded = collidedY || (grounded && velocity.y == 0.0f);
            expected.y = collidedY ? 250.0f : requestedY;
            expected.z += velocity.z;
            if (collidedY)
                velocity.y = 0.0f;
            velocity.y = (velocity.y - 0.08f) * 0.98f;
            velocity.z *= wasGrounded ? 0.54600006f : 0.91f;
            const bool leavesEdge = edgeTick < 0 && supported && expected.z - 0.3f >= edgeZ;

            PlayerAuthInputPacket packet;
            packet.mTick = 100 + tick;
            packet.mPosition = Vector3f(expected.x, expected.y + 1.62f, expected.z);
            packet.mDelta = velocity;
            packet.mMotionY = 1.0f;
            packet.mInputData = {(int32_t) PlayerAuthInputData::Sprinting};
            if (jump)
                packet.mInputData.insert(packet.mInputData.end(), {(int32_t) PlayerAuthInputData::Jumping,
                                                                   (int32_t) PlayerAuthInputData::StartJumping});
            if (leavesEdge) {
                edgeTick = tick;
                player.awaitMovementChange();
            }
            player.getMovementInputs().enqueue(packet);
            MovementInputProbe::step(owner, player, tick);
            if (leavesEdge) {
                require(!player.hasSimulatedPosition(), "Pending movement change did not pause the simulation");
                player.getAcknowledgements().flush(owner, id);
                for (uint64_t timestamp = 1; timestamp < 64 && player.hasPendingMovementChange(); ++timestamp)
                    player.getAcknowledgements().acknowledge(timestamp);
                require(!player.hasPendingMovementChange(), "Edge fixture could not acknowledge the movement change");
                require(player.isOnGround(), "Skipped input dropped the ground kept by the Y-first collision");
            }
            require(std::fabs(player.getPosition().y - expected.y) < 0.00005f
                            && std::fabs(player.getPosition().z - expected.z) < 0.00005f,
                    "Sprint jump past an edge after a movement change diverged from the client");
        }
        require(edgeTick > 0, "Edge fixture never left the floor");
    }

    void checkCreativeFlightTrajectory() {
        ServerNetworkHandler owner("Creative flight regression", "", 1);
        const auto path = ServerPaths::getRoot() / "flight.properties";
        std::ofstream(path) << "simulation=true\nserver-authoritative-movement-strict=true\n";
        owner.setProperties(PropertiesSettings(path.string()));
        NetworkIdentifier id;
        ServerPlayer locator(id, 7000);
        Level &level = owner.getLevelFor(locator);
        for (int chunkZ = 0; chunkZ < 4; ++chunkZ) {
            loadChunksAround(level, 6, chunkZ);
            level.getBlockActors().loadChunk(6, chunkZ, {}, owner.getCodecContext());
        }
        for (PlayerInputMode mode: {PlayerInputMode::Mouse, PlayerInputMode::Touch, PlayerInputMode::Gamepad}) {
            ServerPlayer player(id, 7001);
            player.setGameType((int32_t) GameType::Creative);
            player.setFlying(true);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            Vector3f expected(102.5f, 250.0f, 2.5f);
            Vector3f velocity;
            player.setPosition(expected);
            for (int tick = 1; tick <= 100; ++tick) {
                const bool moving = tick <= 30 || tick > 65;
                const bool sprinting = tick >= 16 && tick <= 30;
                const bool ascend = tick <= 10 || (tick >= 41 && tick <= 50);
                const bool descend = tick >= 41 && tick <= 60;
                const bool jumping = tick >= 11 && tick <= 20;
                const bool sneaking = tick >= 21 && tick <= 25;
                if (!moving && mode == PlayerInputMode::Mouse && !ascend && !descend && !jumping && !sneaking)
                    velocity.y *= 0.375f;
                if (ascend && descend)
                    velocity.y = 0.0f;
                else
                    velocity.y += (ascend ? 0.15f : 0.0f) + (jumping ? 0.05f : 0.0f) - (descend ? 0.22f : 0.0f)
                                  - (sneaking ? 0.15f : 0.0f);
                if (moving)
                    velocity.z += (sprinting ? 0.1f : 0.05f) * 0.98f;
                expected.y += velocity.y;
                expected.z += velocity.z;
                velocity.y *= 0.6f;
                velocity.z *= 0.91f * (moving ? 1.0f : mode == PlayerInputMode::Mouse ? 0.375f : 0.75f);
                PlayerAuthInputPacket packet;
                packet.mTick = tick;
                packet.mInputMode = mode;
                packet.mMotionY = moving ? 1.0f : 0.0f;
                packet.mPosition = Vector3f(expected.x, expected.y + 1.62f, expected.z);
                if (ascend)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::WantUp);
                if (descend)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::WantDown);
                if (jumping)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::WantUpSlow);
                if (sneaking)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::WantDownSlow);
                Vector3f feet = expected;
                // isolate travel integration from prediction feedback (own regression above)
                player.getMovementValidator().onMovementEffect((uint64_t) tick);
                PlayerMovementSimulator::apply(owner, id, player, packet, feet, sprinting);
                player.setPosition(feet);
                require(std::fabs(feet.y - expected.y) < 0.00005f && std::fabs(feet.z - expected.z) < 0.00005f
                                && std::fabs(player.getSimulatedVelocity().y - velocity.y) < 0.000002f
                                && std::fabs(player.getSimulatedVelocity().z - velocity.z) < 0.000002f,
                        "Creative flying trajectory differs from BDS vertical control, drag or idle friction");
            }
        }
        for (int x = 101; x <= 104; ++x)
            for (int z = 1; z <= 4; ++z)
                level.setBlockState(x, 249, z, BlockState("minecraft:stone"));
        ServerPlayer grounded(id, 7002);
        grounded.setGameType((int32_t) GameType::Creative);
        grounded.setFlying(true);
        grounded.setPosition(Vector3f(102.5f, 250.0f, 2.5f));
        grounded.setOnGround(true);
        PlayerAuthInputPacket packet;
        packet.mMotionY = 1.0f;
        Vector3f feet = grounded.getPosition();
        PlayerMovementSimulator::apply(owner, id, grounded, packet, feet, false);
        require(!grounded.isSimulatedOnGround() && feet.y == 250.0f
                        && std::fabs(grounded.getSimulatedVelocity().z - 0.026754f) < 0.000002f,
                "Flying player retained ground contact or ignored first-input surface friction");
        grounded.setPosition(feet);
        PlayerMovementSimulator::apply(owner, id, grounded, packet, feet, false);
        require(std::fabs(grounded.getSimulatedVelocity().z - (0.026754f + 0.049f) * 0.91f) < 0.000002f,
                "Flying player reused ground friction after releasing ground contact");

        for (int x = 101; x <= 104; ++x)
            for (int z = 1; z <= 4; ++z)
                level.setBlockState(x, 253, z, BlockState("minecraft:stone"));
        grounded.setPosition(Vector3f(102.5f, 251.0f, 2.5f));
        grounded.setSimulatedPosition(grounded.getPosition());
        grounded.setSimulatedVelocity(Vector3f(0.0f, 0.2f, 0.0f));
        packet.mMotionY = 0.0f;
        packet.mInputData = {(int32_t) PlayerAuthInputData::WantUp};
        feet = Vector3f(102.5f, 251.2f, 2.5f);
        PlayerMovementSimulator::apply(owner, id, grounded, packet, feet, false);
        require(std::fabs(feet.y - 251.2f) < 0.00003f && grounded.getSimulatedVelocity().y == 0.0f,
                "Creative flight penetrated a ceiling or retained blocked vertical velocity");
        grounded.setPosition(Vector3f(102.5f, 250.5f, 2.5f));
        grounded.setSimulatedPosition(grounded.getPosition());
        grounded.setSimulatedVelocity(Vector3f(0.0f, 0.1f, 0.0f));
        grounded.setFlying(false);
        packet.mInputData.clear();
        feet = Vector3f(102.5f, 250.6f, 2.5f);
        PlayerMovementSimulator::apply(owner, id, grounded, packet, feet, false);
        require(std::fabs(grounded.getSimulatedVelocity().y - 0.0196f) < 0.000002f,
                "Stopping creative flight did not restore airborne gravity");
    }

    void checkDolphinSwimBoost() {
        EntityDefinitions::initialize();
        ServerNetworkHandler owner("Dolphin swim boost", "", 1);
        const NetworkIdentifier id;
        ServerPlayer player(id, 7399);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        Level &level = owner.getLevelFor(player);
        loadChunksAround(level, 0, 0);
        player.moveToLevel(level);
        level.setBlockState(5, 250, 2, WaterBlock::source());
        require(owner.spawnActor(level, "minecraft:dolphin", Vector3f(5.5f, 250.0f, 2.5f)) != nullptr,
                "the dolphin could not be spawned for the water travel test");

        PlayerAuthInputPacket packet;
        auto &registry = owner.getPlayerMovementRegistry();
        Vector3f feet(2.5f, 250.0f, 2.5f);
        registry.prepare(player.getRuntimeId(), packet, feet, player.getMovementValidator(), false);
        PlayerMovementContext context{owner, id, player, level, registry, player.getRuntimeId()};
        context.state.start = feet;
        context.waterTravel.active = true;
        context.abilities.swimming = true;
        const auto swim = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick) {
                ++packet.mTick;
                DolphinBoostSystem::tick(context);
                WaterTravelSystem::tick(context);
            }
        };
        swim(59);
        const float baseline = context.travel.acceleration;
        require(std::fabs(baseline - 0.02f) < 0.000002f, "the dolphin was found before three seconds of swimming");
        swim(1);
        require(std::fabs(context.travel.acceleration - baseline * 1.4f) < 0.000002f,
                "a nearby dolphin did not boost the swimmer");
        context.abilities.swimming = false;
        WaterTravelSystem::tick(context);
        require(std::fabs(context.travel.acceleration - baseline) < 0.000002f, "a player that walks in water was boosted");

        context.abilities.swimming = true;
        context.state.start.x += 20.0f;
        swim(59);
        require(std::fabs(context.travel.acceleration - baseline * 1.4f) < 0.000002f,
                "the boost ended with the dolphin instead of lasting three seconds");
        swim(1);
        require(std::fabs(context.travel.acceleration - baseline) < 0.000002f, "a distant dolphin boosted the swimmer");
    }

    void checkAnalogInputSlowdown() {
        ServerNetworkHandler owner("Analog input regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer player(id, 7299);
        PlayerAuthInputPacket packet;
        Vector3f feet;
        auto &registry = owner.getPlayerMovementRegistry();
        registry.prepare(player.getRuntimeId(), packet, feet, player.getMovementValidator(), false);
        PlayerMovementContext context{owner, id, player, owner.getLevelFor(player), registry, player.getRuntimeId()};
        packet.mMotionX = 1.0f;
        packet.mMotionY = 1.0f;
        MovementInputSystem::tick(context);
        require(std::fabs(std::hypot(context.input.sideways, context.input.forward) - 0.98f) < 0.000002f,
                "Diagonal input was not normalized before damping");
        packet.mMotionX = 0.2f;
        packet.mMotionY = 0.4f;
        context.pose.mSneaking = true;
        MovementInputSystem::tick(context);
        // the wire vector is already pose-scaled: crouching only bounds each axis to 0.3
        require(std::fabs(context.input.sideways - 0.196f) < 0.000002f
                        && std::fabs(context.input.forward - 0.294f) < 0.000002f,
                "Crouch slowdown scaled an already scaled move vector again");
        context.abilities.swimming = true;
        MovementInputSystem::tick(context);
        require(std::fabs(context.input.sideways - 0.196f) < 0.000002f
                        && std::fabs(context.input.forward - 0.392f) < 0.000002f,
                "Swimming inherited the crouched input slowdown");
        packet.mRotation.x = -30.0f;
        context.state.velocity.y = 0.1f;
        SwimControlSystem::tick(context);
        require(context.state.velocity.y == 0.1f, "Swim control ran without BDS's required water contact");
        context.waterTravel.active = true;
        SwimControlSystem::tick(context);
        require(context.state.velocity.y == 0.0f,
                "Swim control ignored the dry head block while the body was still in water");
        context.input.jumpHeld = true;
        context.state.velocity.y = 0.1f;
        SwimControlSystem::tick(context);
        require(context.state.velocity.y == 0.1f, "Swim control ran despite the jumping exclusion");

        ItemStack leggings = owner.createItemStack("minecraft:diamond_leggings", 1);
        ItemEnchantments::write(leggings, {{EnchantmentIds::SWIFT_SNEAK, 3}});
        player.getInventory().setArmor(PlayerInventory::ARMOR_LEGS, leggings);
        player.getFlags().set(ActorFlag::Sneaking, true);
        context.abilities.swimming = false;
        packet.mMotionX = 0.0f;
        packet.mMotionY = 1.0f;
        MovementInputSystem::tick(context);
        require(std::fabs(context.input.forward - 0.294f) < 0.000002f, "Swift sneak did not wait for the next input");
        MovementInputSystem::tick(context);
        require(std::fabs(context.input.forward - 0.735f) < 0.000002f, "Swift sneak did not raise the sneaking speed");

        player.setInputLocked(9, true);
        player.setInputLocked(11, true);
        packet.mMotionX = 0.2f;
        packet.mMotionY = 0.4f;
        MovementInputSystem::tick(context);
        require(context.input.sideways == 0.0f && context.input.forward == 0.0f,
                "A player walked forward or left with these inputs locked");
        packet.mMotionX = -0.2f;
        packet.mMotionY = -0.4f;
        MovementInputSystem::tick(context);
        require(context.input.sideways < 0.0f && context.input.forward < 0.0f,
                "Locking forward and left locked the other ways too");
    }

    void checkConfinedSwimmingPose() {
        ServerNetworkHandler owner("Confined pose regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer locator(id, 7360);
        Level &level = owner.getLevelFor(locator);
        loadChunksAround(level, 10, 0);
        level.getBlockActors().loadChunk(10, 0, {}, owner.getCodecContext());
        for (bool wet: {false, true}) {
            for (int x = 164; x <= 168; ++x)
                for (int z = 0; z <= 4; ++z) {
                    level.setBlockState(x, 249, z, BlockState("minecraft:stone"));
                    level.setBlockState(x, 250, z, wet ? WaterBlock::source() : BlockState("minecraft:air"));
                    level.setBlockState(x, 251, z, BlockState("minecraft:ice"));
                }
            ServerPlayer player(id, 7361);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.setPosition(Vector3f(166.5f, 250.1f, 2.5f));
            player.getFlags().set(ActorFlag::Swimming, true);
            player.getMovementValidator().onMovementEffect(100);
            PlayerAuthInputPacket packet;
            packet.mPosition = Vector3f(166.5f, 251.72f, 2.5f);
            packet.mInputData = {(int32_t) PlayerAuthInputData::StopSwimming};
            for (int tick = 100; tick <= 102; ++tick) {
                packet.mTick = tick;
                player.getMovementInputs().enqueue(packet);
                MovementInputProbe::step(owner, player, tick);
                require(player.getFlags().get(ActorFlag::Swimming) == wet
                                && player.getFlags().get(ActorFlag::Crawling) == !wet && !player.isSimulatedSneaking(),
                        "StopSwimming expanded a confined swimmer instead of preserving a valid horizontal pose");
                require(player.getPosition().y < 250.4f, "Changing pose moved the player through the ice ceiling");
            }
            if (!wet) {
                for (int x = 164; x <= 168; ++x)
                    for (int z = 0; z <= 4; ++z)
                        level.setBlockState(x, 251, z, BlockState("minecraft:air"));
                packet.mTick = 103;
                packet.mInputData.clear();
                player.getMovementInputs().enqueue(packet);
                MovementInputProbe::step(owner, player, 103);
                require(!player.getFlags().get(ActorFlag::Crawling),
                        "Crawling did not stop automatically when standing became possible");
            }
        }
    }

    // a trapdoor or a block closes on a standing player: the client starts to crawl, and says so once
    void checkCrawlingUnderACeiling() {
        ServerNetworkHandler owner("Crawling regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer locator(id, 7362);
        Level &level = owner.getLevelFor(locator);
        loadChunksAround(level, 10, 0);
        level.getBlockActors().loadChunk(10, 0, {}, owner.getCodecContext());
        for (int x = 164; x <= 168; ++x)
            for (int z = 0; z <= 4; ++z) {
                level.setBlockState(x, 249, z, BlockState("minecraft:stone"));
                level.setBlockState(x, 250, z, BlockState("minecraft:air"));
                level.setBlockState(x, 251, z, BlockState("minecraft:stone"));
            }
        ServerPlayer player(id, 7363);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setPosition(Vector3f(166.5f, 250.0f, 2.5f));
        player.getMovementValidator().onMovementEffect(100);
        PlayerAuthInputPacket packet;
        packet.mPosition = Vector3f(166.5f, 251.62f, 2.5f);
        for (int tick = 100; tick <= 110; ++tick) {
            packet.mTick = tick;
            packet.mInputData.clear();
            if (tick == 100)
                packet.mInputData = {(int32_t) PlayerAuthInputData::StartCrawling};
            player.getMovementInputs().enqueue(packet);
            MovementInputProbe::step(owner, player, tick);
            require(player.getFlags().get(ActorFlag::Crawling), "the player does not crawl under the ceiling");
            require(!player.getFlags().get(ActorFlag::Sneaking) && player.getPoseHeight() < 0.7f,
                    "a crawling player keeps a taller box");
            require(std::fabs(player.getPosition().y - 250.0f) < 0.01f, "crawling moved the player up or down");
        }
        for (int x = 164; x <= 168; ++x)
            for (int z = 0; z <= 4; ++z)
                level.setBlockState(x, 251, z, BlockState("minecraft:air"));
        packet.mTick = 111;
        packet.mInputData = {(int32_t) PlayerAuthInputData::StopCrawling};
        player.getMovementInputs().enqueue(packet);
        MovementInputProbe::step(owner, player, 111);
        require(!player.getFlags().get(ActorFlag::Crawling), "the player crawls on in the open");
    }

    void checkClientAcceptance() {
        ServerNetworkHandler owner("Client acceptance regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer player(id, 7370);
        Level &level = owner.getLevelFor(player);
        loadChunksAround(level, 11, 0);
        level.getBlockActors().loadChunk(11, 0, {}, owner.getCodecContext());
        for (int x = 179; x <= 183; ++x)
            for (int y = 249; y <= 253; ++y)
                for (int z = 1; z <= 4; ++z)
                    level.setBlockState(x, y, z, BlockState("minecraft:air"));
        PlayerAuthInputPacket packet;
        Vector3f reported;
        const auto contextFor = [&](const Vector3f &position) {
            auto &registry = owner.getPlayerMovementRegistry();
            registry.prepare(player.getRuntimeId(), packet, reported, player.getMovementValidator(), false);
            PlayerMovementContext context{owner, id, player, level, registry, player.getRuntimeId()};
            context.state.start = position;
            context.state.simulated = position;
            context.state.velocity = Vector3f(0.012f, -0.08f, 0.03f);
            context.pose.mHeight = 1.8f;
            context.travel.box = MovementPhysics::boxAt(position, 1.8f);
            return context;
        };
        auto &budget = player.getMovementValidator().clientAcceptance();
        auto context = contextFor(Vector3f(180.5f, 250.0f, 2.5f));
        reported = Vector3f(180.575f, 250.0f, 2.5f);
        budget.mBudget = 0.5f;
        ClientAcceptanceSystem::tick(context);
        require(std::fabs(context.state.simulated.x - reported.x) < 0.00002f && context.state.velocity.x == 0.012f
                        && context.state.velocity.y == -0.08f && std::fabs(budget.mBudget - 0.46f) < 0.00002f,
                "BDS air acceptance did not spend/refill its budget independently of physical velocity");
        auto context2 = contextFor(Vector3f(180.5f, 250.0f, 2.5f));
        reported = Vector3f(182.5f, 249.5f, 2.5f);
        budget.mBudget = 0.5f;
        ClientAcceptanceSystem::tick(context2);
        require(context2.state.simulated.x == 180.5f && context2.state.simulated.y == 250.0f,
                "Acceptance adopted an oversized horizontal displacement or downward client error");
        auto context3 = contextFor(Vector3f(180.5f, 250.0f, 2.5f));
        reported = Vector3f(180.58f, 250.2f, 2.58f);
        budget.mBudget = 0.3f;
        ClientAcceptanceSystem::tick(context3);
        require(std::fabs(context3.state.simulated.y - reported.y) < 0.00002f
                        && std::fabs(context3.state.simulated.x - reported.x) < 0.00002f
                        && context3.state.simulated.z == 2.5f && budget.mBudget < 0.056f,
                "Acceptance did not share its Manhattan budget in Y/X/Z order");
        for (int y = 250; y <= 252; ++y)
            level.setBlockState(181, y, 2, BlockState("minecraft:stone"));
        auto context4 = contextFor(Vector3f(180.7f, 250.0f, 2.5f));
        context4.travel.moved.mRequested.x = 0.5f;
        reported = Vector3f(181.3f, 250.0f, 2.5f);
        budget.mBudget = 1.0f;
        ClientAcceptanceSystem::tick(context4);
        require(context4.state.simulated.x <= 180.70002f && budget.mBudget < 0.501f,
                "Solid-shape acceptance crossed a wall or refunded a blocked correction");
        auto context5 = contextFor(Vector3f(180.5f, 250.0f, 2.5f));
        reported = Vector3f(180.575f, 250.0f, 2.5f);
        budget.mBudget = 0.5f;
        player.getMovementValidator().onMovementEffect(1);
        ClientAcceptanceSystem::tick(context5);
        require(context5.state.simulated.x == 180.5f && budget.mCooldown == 19 && budget.mBudget == 0.5f,
                "Server-initiated motion did not suspend client acceptance for the BDS cooldown");
    }

    void checkMovementTrace() {
        PlayerMovementValidator validator;
        for (uint64_t tick = 1; tick <= 100; ++tick) {
            MovementTraceFrame frame;
            frame.tick = tick;
            validator.trace().record(frame);
        }
        require(validator.trace().size() == 32 && validator.trace().at(0).tick == 69
                        && validator.trace().at(31).tick == 100,
                "Movement diagnostics did not retain exactly the last 32 input ticks in order");
        validator.reset();
        require(validator.trace().size() == 0, "Movement reset retained a stale replay history");
    }

    void checkLoadingScreenMovement() {
        ServerNetworkHandler owner("Loading movement regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer player(id, 7360);
        player.setLoginState(ServerPlayer::LoginState::StartGameSent);
        player.setPosition(Vector3f(-63.5f, 63.0f, 64.5f));
        PlayerAuthInputPacket packet;
        packet.mTick = 10;
        packet.mPosition = Vector3f(-63.5f, 64.62f, 64.5f);
        packet.mMotionY = 1.0f;
        packet.mDelta.y = -0.1f;
        MovementHandler::handlePlayerAuthInput(owner, id, player, packet);
        require(!player.hasSimulatedPosition() && !player.hasSimulatedVelocity() && !player.hasPendingMove()
                        && player.getPosition().y == 63.0f,
                "Loading-screen input started falling or changed the authoritative spawn position");
    }

    // the state a player is sent says which of its inputs it follows
    void checkOwnStateTick() {
        ServerNetworkHandler owner("Own state regression", "", 1);
        const NetworkIdentifier id("own-state", 7400);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 7400).first->second;
        Level &level = owner.getLevelFor(player);
        loadChunksAround(level, 0, 0);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(0.5f, 250.0f, 0.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        std::vector<int64_t> ticks;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::SetActorData)
                return false;
            ReadOnlyBinaryStream body(bytes);
            SetActorDataPacket packet;
            packet.readHeader(body);
            packet.read(body, owner.getCodecContext());
            ticks.push_back(packet.mTick);
            return false;
        });

        MovementHandler::tickBreathing(owner, player, true);
        require(!ticks.empty() && ticks.back() == 0, "A state sent before any input followed one");
        require(player.getMovementInputs().enqueue(input(57)), "An input was refused");
        MovementInputProbe::step(owner, player, 1000);
        ticks.clear();
        MovementHandler::tickBreathing(owner, player, true);
        require(!ticks.empty() && ticks.back() == 57,
                "The state sent to a player does not follow its last input processed");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    void checkOwnAttributeAndEffectTicks() {
        ServerNetworkHandler owner("Own attributes regression", "", 1);
        const NetworkIdentifier id("own-attributes", 7401);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 7401, &owner).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(owner.getLevelFor(player));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setEffectsNetworkReady(true);

        std::vector<int64_t> attributes;
        std::vector<uint64_t> effects;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            const auto type = Packet::peekId(header, sender, recipient);
            ReadOnlyBinaryStream body(bytes);
            if (type == MinecraftPacketIds::UpdateAttributes) {
                UpdateAttributesPacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                attributes.push_back(packet.mTick);
            } else if (type == MinecraftPacketIds::MobEffect) {
                MobEffectPacket packet;
                packet.readHeader(body);
                packet.read(body, owner.getCodecContext());
                effects.push_back(packet.mTick);
            }
            return false;
        });

        auto &inputs = player.getMovementInputs();
        require(inputs.enqueue(input(57)), "The first input was refused");
        LoginHandler::sendAttributes(owner, player, false);
        require(!player.hasPendingMovementChange(), "A sprint update suspended movement validation");
        owner.addEffect(player, MobEffectId::Speed, 0, 100);
        require(player.hasPendingMovementChange(), "A speed change did not wait for acknowledgement");
        inputs.beginTick(1000, 1, 1);
        require(inputs.takeNext() != nullptr && inputs.enqueue(input(58)), "Could not leave a newer input queued");
        player.getFlags().set(ActorFlag::Sprinting, true);
        LoginHandler::sendAttributes(owner, player, false);
        owner.addEffect(player, MobEffectId::Speed, 1, 200);
        player.removeEffect(MobEffectId::Speed);
        owner.addEffect(player, MobEffectId::NightVision, 0, 100);
        require(attributes == std::vector<int64_t>{0, 57}, "Attributes did not follow the last processed input");
        require(effects == std::vector<uint64_t>{0, 57, 57, 0}, "Effects used the wrong prediction tick");
        for (const auto effect: {MobEffectId::Slowness, MobEffectId::JumpBoost, MobEffectId::Levitation,
                                 MobEffectId::SlowFalling, MobEffectId::Weaving}) {
            effects.clear();
            owner.addEffect(player, effect, 0, 100);
            require(effects == std::vector<uint64_t>{57}, "A predicted effect did not follow the processed input");
        }
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    void checkQueuedFlightRequests() {
        ServerNetworkHandler owner("Queued flight regression", "", 1);
        const auto path = ServerPaths::getRoot() / "queued-flight.properties";
        std::ofstream(path) << "simulation=true\nserver-authoritative-movement-strict=true\n";
        owner.setProperties(PropertiesSettings(path.string()));
        NetworkIdentifier id;
        ServerPlayer player(id, 7350);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setGameType((int32_t) GameType::Creative);
        player.setPosition(Vector3f(150.5f, 250.0f, 2.5f));
        player.getMovementValidator().onMovementEffect(100);
        Level &level = owner.getLevelFor(player);
        loadChunksAround(level, 9, 0);
        level.getBlockActors().loadChunk(9, 0, {}, owner.getCodecContext());
        PlayerAuthInputPacket packet;
        packet.mTick = 100;
        packet.mPosition = Vector3f(150.5f, 251.62f, 2.5f);
        player.getMovementInputs().enqueue(packet);
        require(MovementHandler::requestFlight(owner, id, player, true, true) && !player.isFlying(),
                "An ability request changed the state of an older queued movement input");
        packet.mTick = 101;
        packet.mInputData = {(int32_t) PlayerAuthInputData::WantUp};
        packet.mPosition.y = 251.6916f;
        player.getMovementInputs().enqueue(packet);
        MovementInputProbe::step(owner, player, 1);
        require(player.isFlying() && player.getPosition().y == 250.0f
                        && std::fabs(player.getSimulatedVelocity().y + 0.0784f) < 0.000002f,
                "Flight enabled retroactively for an older queued input");
        MovementInputProbe::step(owner, player, 2);
        require(std::fabs(player.getPosition().y - 250.0716f) < 0.00003f
                        && std::fabs(player.getSimulatedVelocity().y - 0.04296f) < 0.000002f,
                "Deferred flight did not apply to the next input boundary");
        packet.mTick = 102;
        packet.mPosition.y = 251.88456f;
        player.getMovementInputs().enqueue(packet);
        require(MovementHandler::requestFlight(owner, id, player, false, true) && player.isFlying(),
                "Stop flight changed an already queued flying input");
        MovementInputProbe::step(owner, player, 3);
        require(!player.isFlying() && std::fabs(player.getSimulatedVelocity().y - 0.115776f) < 0.000002f,
                "Queued flight input received fall gravity before its flight-stop boundary");

        ServerPlayerMovementComponent timeline;
        timeline.enqueue(input(100));
        timeline.deferFlightRequest(true);
        bool flying = false;
        require(!timeline.takeFlightRequest(100, false, flying) && timeline.takeFlightRequest(101, false, flying)
                        && flying,
                "Discarding an input boundary lost its deferred ability request");
        timeline.deferFlightRequest(true);
        timeline.deferFlightRequest(false);
        require(timeline.takeFlightRequest(100, true, flying) && !flying && !timeline.hasPendingFlightRequest(),
                "Repeated ability requests at one input boundary were not coalesced");
        timeline.deferFlightRequest(true);
        timeline.clearPending();
        require(!timeline.hasPendingFlightRequest(), "Resetting pending movement retained an obsolete flight request");
    }

    void checkFlightInputTransitions() {
        ServerNetworkHandler owner("Flight transition regression", "", 1);
        const auto path = ServerPaths::getRoot() / "flight-transitions.properties";
        std::ofstream(path) << "simulation=true\nserver-authoritative-movement-strict=true\n";
        owner.setProperties(PropertiesSettings(path.string()));
        const NetworkIdentifier id("flight-replay", 7300);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 7300).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setGameType((int32_t) GameType::Creative);
        player.setPosition(Vector3f(150.5f, 250.0f, 2.5f));
        // transition timing only; prediction feedback is tested separately
        player.getMovementValidator().onMovementEffect(100);
        Level &level = owner.getLevelFor(player);
        loadChunksAround(level, 9, 0);
        level.getBlockActors().loadChunk(9, 0, {}, owner.getCodecContext());
        PlayerAuthInputPacket packet;
        packet.mTick = 99;
        packet.mInputData = {(int32_t) PlayerAuthInputData::StartFlying, (int32_t) PlayerAuthInputData::WantUp,
                             (int32_t) PlayerAuthInputData::Jumping};
        packet.mPosition = Vector3f(150.5f, 251.62f, 2.5f);
        player.getMovementInputs().enqueue(packet);
        MovementInputProbe::step(owner, player, 1);
        // the client's FlyTriggerActionSystem only queues the ability change:
        // the input carrying the toggle still travels with the old abilities
        require(player.isFlying() && std::fabs(player.getSimulatedVelocity().y - 0.09f) > 0.000002f,
                "AuthInput StartFlying was not applied after the input that carries it");
        // that input already rises with the fly control, then falls and drags as a walking move
        require(std::fabs(player.getSimulatedVelocity().y - (0.15f - 0.08f) * 0.98f) < 0.000002f,
                "The input that starts flight did not apply its vertical fly control");
        player.setPosition(Vector3f(150.5f, 250.0f, 2.5f));
        player.setSimulatedPosition(Vector3f(150.5f, 250.0f, 2.5f));
        player.setSimulatedVelocity(Vector3f());
        packet.mTick = 100;
        packet.mInputData = {(int32_t) PlayerAuthInputData::WantUp, (int32_t) PlayerAuthInputData::Jumping};
        packet.mPosition = Vector3f(150.5f, 251.77f, 2.5f);
        player.getMovementInputs().enqueue(packet);
        MovementInputProbe::step(owner, player, 2);
        require(player.isFlying() && std::fabs(player.getPosition().y - 250.15f) < 0.00003f
                        && std::fabs(player.getSimulatedVelocity().y - 0.09f) < 0.000002f,
                "Flight controls did not apply on the input after StartFlying, or Jumping was confused with WantUpSlow");
        packet.mTick = 101;
        packet.mInputData = {(int32_t) PlayerAuthInputData::WantUp};
        packet.mPosition.y = 252.01f;
        player.getMovementInputs().enqueue(packet);
        MovementInputProbe::step(owner, player, 3);
        require(player.isFlying() && std::fabs(player.getPosition().y - 250.39f) < 0.00003f,
                "Flying state did not persist across subsequent input ticks");
        packet.mTick = 102;
        packet.mInputData = {(int32_t) PlayerAuthInputData::StopFlying};
        player.getMovementInputs().enqueue(packet);
        MovementInputProbe::step(owner, player, 4);
        // the StopFlying input still travels as flying, idle, per checkCreativeFlightTrajectory: previous input left
        // (0.09 + 0.15 WantUp) * 0.6 drag, then idle mouse damping 0.375 and drag 0.6 again
        const float idleFlyingVelocity = (0.09f + 0.15f) * 0.6f * 0.375f * 0.6f;
        require(!player.isFlying() && std::fabs(player.getSimulatedVelocity().y - idleFlyingVelocity) < 0.000002f,
                "AuthInput StopFlying did not keep flying travel on its own tick");
        packet.mTick = 103;
        packet.mInputData = {(int32_t) PlayerAuthInputData::StartFlying, (int32_t) PlayerAuthInputData::WantUp};
        player.getMovementInputs().enqueue(packet);
        packet.mTick = 104;
        packet.mInputData = {(int32_t) PlayerAuthInputData::StopFlying};
        player.getMovementInputs().enqueue(packet);
        MovementInputProbe::step(owner, player, 10);
        require(!player.isFlying() && player.getMovementInputs().lastProcessedTick() == 104,
                "Catch-up inputs did not apply both flight transitions in order");
        player.getFlags().set(ActorFlag::Swimming, true);
        player.setSimulatedSwimming(true);
        require(MovementHandler::requestFlight(owner, id, player, true) && player.isFlying()
                        && !player.getFlags().get(ActorFlag::Swimming) && !player.isSimulatedSwimming(),
                "Starting flight kept the swimming pose");
        require(MovementHandler::requestFlight(owner, id, player, false), "Could not stop creative flight");
        player.setGameType((int32_t) GameType::Survival);
        require(!MovementHandler::requestFlight(owner, id, player, true) && !player.isFlying(),
                "Survival AuthInput flight bypassed the existing may-fly permission check");
    }

    void checkShallowWaterExit() {
        ServerNetworkHandler owner("Water exit regression", "", 1);
        const auto path = ServerPaths::getRoot() / "water-exit.properties";
        std::ofstream(path) << "simulation=true\nserver-authoritative-movement-strict=true\n";
        owner.setProperties(PropertiesSettings(path.string()));
        NetworkIdentifier id;
        ServerPlayer locator(id, 7100);
        Level &level = owner.getLevelFor(locator);
        loadChunksAround(level, 7, 0);
        level.getBlockActors().loadChunk(7, 0, {}, owner.getCodecContext());
        for (bool ceiling: {false, true}) {
            for (int x = 116; x <= 120; ++x)
                for (int z = 0; z <= 12; ++z)
                    for (int y = 249; y <= 254; ++y)
                        level.setBlockState(x, y, z,
                                            BlockState(y == 249 || (z >= 5 && y == 250) || (ceiling && y == 253)
                                                               ? "minecraft:stone"
                                                               : "minecraft:air"));
            for (int x = 116; x <= 120; ++x)
                for (int z = 0; z < 5; ++z)
                    level.setBlockState(x, 250, z, WaterBlock::source());
            ServerPlayer player(id, 7101);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.setPosition(Vector3f(118.5f, 250.5f, 4.65f));
            player.setSimulatedVelocity(Vector3f(0.0f, 0.1f, 0.15f));
            PlayerAuthInputPacket packet;
            packet.mTick = 1;
            packet.mMotionY = 1.0f;
            packet.mInputData = {(int32_t) PlayerAuthInputData::Jumping};
            Vector3f feet(118.5f, 250.64f, 4.7f);
            PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
            player.setPosition(feet);
            require(player.hasHorizontalCollision() && std::fabs(feet.y - 250.64f) < 0.00003f,
                    "Water exit fixture missed the shore collision");
            require(std::fabs(player.getSimulatedVelocity().y - (ceiling ? 0.107f : 0.3f)) < 0.000002f,
                    "Liquid exit boost ignored clearance or did not run after drag");
            if (ceiling)
                continue;
            // after the boost the contracted sensing box is dry: air gravity resumes
            Vector3f expected = feet;
            Vector3f velocity = player.getSimulatedVelocity();
            for (int tick = 2; tick <= 5; ++tick) {
                velocity.z += 0.02f * 0.98f;
                expected.y += velocity.y;
                const bool blocked = expected.y < 251.0f && expected.z + velocity.z > 4.7f;
                expected.z = blocked ? 4.7f : expected.z + velocity.z;
                if (blocked)
                    velocity.z = 0.0f;
                velocity.y = (velocity.y - 0.08f) * 0.98f;
                velocity.z *= 0.91f;
                packet.mTick = tick;
                feet = expected;
                PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
                player.setPosition(feet);
                require(std::fabs(feet.y - expected.y) < 0.00003f && std::fabs(feet.z - expected.z) < 0.00003f,
                        "Jumping from one-block-deep water to dry land diverged from the BDS exit trajectory");
            }
            require(feet.y > 251.0f && feet.z > 4.7f, "Player failed to clear the water's shore");
        }
    }

    void checkShallowWaterWalking() {
        ServerNetworkHandler owner("Shallow walking regression", "", 1);
        enableMovementSimulation(owner);
        NetworkIdentifier id;
        ServerPlayer locator(id, 6000);
        Level &level = owner.getLevelFor(locator);
        for (int chunkZ = 0; chunkZ < 2; ++chunkZ) {
            loadChunksAround(level, 5, chunkZ);
            level.getBlockActors().loadChunk(5, chunkZ, {}, owner.getCodecContext());
        }
        for (bool slab: {false, true}) {
            for (int x = 83; x <= 88; ++x)
                for (int z = 0; z < 32; ++z) {
                    for (int y = 249; y <= 253; ++y)
                        level.setBlockState(x, y, z, BlockState(y == 249 ? "minecraft:stone" : "minecraft:air"));
                    if (slab) {
                        level.setBlockState(x, 250, z, BlockState("minecraft:oak_slab"));
                        level.setBlockStateAtLayer(x, 250, z, 1, WaterBlock::source());
                    } else {
                        level.setBlockState(x, 250, z, WaterBlock::source());
                    }
                }
            ServerPlayer player(id, slab ? 6002 : 6001);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            const float feetY = slab ? 250.5f : 250.0f;
            player.setPosition(Vector3f(86.5f, feetY, 3.5f));
            player.setOnGround(true);
            require(MovementHandler::checkGroundState(level, player.getPosition())
                            && !MovementHandler::checkGroundState(level, Vector3f(86.5f, feetY + 0.42f, 3.5f)),
                    "Ground probe ignored the actual stone/slab collision surface");
            require(LiquidBlocksFetch::at(level, player.getPosition()).water
                            && !LiquidBlocksFetch::at(level, player.getPosition()).eyeSubmerged,
                    "Shallow walking fixture did not have water below the head");
            float expectedZ = 3.5f;
            float velocityZ = 0.0f;
            for (int tick = 1; tick <= 30; ++tick) {
                velocityZ += 0.02f * 0.98f;
                expectedZ += velocityZ;
                velocityZ *= 0.8f;
                PlayerAuthInputPacket packet;
                packet.mTick = 200 + tick;
                packet.mMotionY = 1.0f;
                packet.mPosition = Vector3f(86.5f, feetY + 1.62f, expectedZ);
                player.getMovementInputs().enqueue(packet);
                MovementInputProbe::step(owner, player, tick);
                require(player.isOnGround() && std::fabs(player.getPosition().y - feetY) < 0.00002f
                                && std::fabs(player.getPosition().z - expectedZ) < 0.00005f
                                && std::fabs(player.getSimulatedVelocity().z - velocityZ) < 0.00001f,
                        "Walking on stone or waterlogged slabs in shallow water diverged from BDS water travel");
            }
        }
    }

    void checkTravelReplay() {
        ServerNetworkHandler owner("Travel replay regression", "", 2);
        const auto path = ServerPaths::getRoot() / "travel-replay.properties";
        std::ofstream(path) << "simulation=true\nserver-authoritative-movement-strict=true\n"
                               "player-position-acceptance-threshold=0\n";
        owner.setProperties(PropertiesSettings(path.string()));
        NetworkIdentifier id;
        ServerPlayer locator(id, 4000);
        Level &level = owner.getLevelFor(locator);
        loadChunksAround(level, 4, 0);
        level.getBlockActors().loadChunk(4, 0, {}, owner.getCodecContext());
        for (int scenario = 0; scenario < 5; ++scenario) {
            const BlockState liquid(scenario == 2   ? "minecraft:water"
                                    : scenario == 3 ? "minecraft:lava"
                                                    : "minecraft:air");
            for (int x = 64; x < 80; ++x)
                for (int z = 0; z < 16; ++z)
                    for (int y = 248; y <= 256; ++y)
                        level.setBlockState(x, y, z,
                                            y == 249   ? BlockState("minecraft:stone")
                                            : y >= 250 ? liquid
                                                       : BlockState("minecraft:air"));
            ServerPlayer immediate(id, 4001 + scenario * 2);
            const uint64_t delayedRuntimeId = 4002 + scenario * 2;
            const NetworkIdentifier delayedId("travel-replay", delayedRuntimeId);
            ServerPlayer &delayed =
                    owner.getPlayers().try_emplace(delayedId, delayedId, delayedRuntimeId).first->second;
            for (ServerPlayer *player: {&immediate, &delayed}) {
                player->setLoginState(ServerPlayer::LoginState::Spawned);
                // like a fresh login: keep lava damage out of the replay comparison
                player->grantSpawnInvulnerability();
                player->getAttributes() = ActorAttributes::createPlayerDefaults();
                player->setPosition(Vector3f(70.5f, 250.0f, 2.5f));
                player->setOnGround(scenario < 2);
                if (scenario == 4) {
                    player->setGameType((int32_t) GameType::Creative);
                    player->setFlying(true);
                }
            }
            const auto packetFor = [&](int64_t tick) {
                auto packet = input(tick, 70.5f);
                packet.mPosition.z = 2.5f;
                packet.mMotionY = 1.0f;
                packet.mRotation.x = tick < 12 ? -30.0f : 30.0f;
                if (scenario == 1) {
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::Sprinting);
                    if (tick == 1 || tick == 14)
                        packet.mInputData.push_back((int32_t) PlayerAuthInputData::StartJumping);
                }
                if (scenario == 2 && tick == 1)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::StartSwimming);
                if (scenario == 2 && tick >= 7 && tick <= 15)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::Jumping);
                if (scenario == 3 && tick % 2 == 0)
                    packet.mInputData.push_back((int32_t) PlayerAuthInputData::Jumping);
                if (scenario == 4) {
                    packet.mMotionY = tick <= 8 || tick > 16 ? 1.0f : 0.0f;
                    if (tick <= 12)
                        packet.mInputData.push_back((int32_t) PlayerAuthInputData::WantUp);
                    if (tick > 18)
                        packet.mInputData.push_back((int32_t) PlayerAuthInputData::WantDown);
                }
                return packet;
            };
            for (int64_t tick = 1; tick <= 24; ++tick) {
                immediate.getMovementInputs().enqueue(packetFor(tick));
                MovementInputProbe::step(owner, immediate, tick);
                if (tick < 24)
                    MovementInputProbe::step(owner, delayed, tick);
            }
            for (int64_t tick = 1; tick <= 24; ++tick)
                delayed.getMovementInputs().enqueue(packetFor(tick));
            MovementInputProbe::step(owner, delayed, 24, 1000);
            const Vector3f positionDelta(immediate.getSimulatedPosition().x - delayed.getSimulatedPosition().x,
                                         immediate.getSimulatedPosition().y - delayed.getSimulatedPosition().y,
                                         immediate.getSimulatedPosition().z - delayed.getSimulatedPosition().z);
            const Vector3f velocityDelta(immediate.getSimulatedVelocity().x - delayed.getSimulatedVelocity().x,
                                         immediate.getSimulatedVelocity().y - delayed.getSimulatedVelocity().y,
                                         immediate.getSimulatedVelocity().z - delayed.getSimulatedVelocity().z);
            require(immediate.hasSimulatedPosition() && delayed.hasSimulatedPosition()
                            && std::fabs(positionDelta.x) < 0.000001f && std::fabs(positionDelta.y) < 0.000001f
                            && std::fabs(positionDelta.z) < 0.000001f && std::fabs(velocityDelta.x) < 0.000001f
                            && std::fabs(velocityDelta.y) < 0.000001f && std::fabs(velocityDelta.z) < 0.000001f,
                    ("Ground/jump/water/lava/flight catch-up diverged in scenario " + std::to_string(scenario))
                            .c_str());
            require(immediate.isOnGround() == delayed.isOnGround() && immediate.getJumpDelay() == delayed.getJumpDelay()
                            && delayed.getMovementInputs().lastProcessedTick() == 24,
                    "Catch-up lost collision, jump cooldown or input timeline state");
            owner.getPlayers().erase(delayedId);
        }
    }

    class PlayerPushMob final : public CowActor {
    public:
        explicit PlayerPushMob(int64_t id) : CowActor(id, "test:player_push") {
            getAttributes() = ActorAttributes::createActorDefaults();
        }

        ActorSize getSize() const override {
            return nominalSizeOr({0.5f, 1.3f});
        }

        PhysicsComponent getPhysics() const override {
            PhysicsComponent physics;
            physics.mHasGravity = false;
            physics.mHasCollision = false;
            return physics;
        }

        void tick(ServerNetworkHandler &owner) override {
            ActorMovementSystem::tick(owner, *this);
            ++mMoves;
        }

        void onPushedBy(ServerNetworkHandler &, int64_t pusher) override {
            ++mPushes;
            mPusher = pusher;
            mMovesDuringPush = mMoves;
            mMotionDuringPush = getMotion();
        }

        int mMoves = 0;
        int mPushes = 0;
        int64_t mPusher = 0;
        int mMovesDuringPush = 0;
        Vector3f mMotionDuringPush;
    };

    void checkPostMovePlayerPush(const std::filesystem::path &directory) {
        const auto packRoot = directory / "player-push-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "player_push.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:player_push"},
                "components": {"minecraft:pushable_by_entity": {}}
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});

        ServerNetworkHandler owner("Player push regression", "", 1);
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1031).first->second;
        Level &level = owner.getLevelFor(player);
        loadChunksAround(level, 0, 0);
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setGameType((int32_t) GameType::Creative);
        player.setPosition(Vector3f(0.5f, 250.0f, 0.5f));

        auto receiver = std::make_unique<PlayerPushMob>(1032);
        auto &mob = *receiver;
        receiver->moveToLevel(level);
        owner.getActors().emplace(receiver->getUniqueId(), std::move(receiver));

        for (int tick = 1; tick <= 2; ++tick) {
            mob.setPosition(Vector3f(2.2f, 250.0f, 0.5f));
            mob.setMotion(Vector3f(-0.5f, 0.0f, 0.0f));
            MovementInputProbe::receive(owner, id, input(100 + tick, 1.5f));
            MovementInputProbe::step(owner, player, tick);
            require(player.getPosition().x == 1.5f && mob.mPushes == tick - 1,
                    "Player input did not commit or pushed a mob before its movement");
            const Vector3f playerMotion = player.getMotion();

            owner.tickActors();
            const float travel = -0.5f;
            const float kept = travel * MobMovementFrictionSystem::factor(1.0f, 1.0f, 1.0f);
            const float gap = mob.getPosition().x - player.getPosition().x;
            const float impulse = std::sqrt(gap) * 0.05f;
            require(mob.mPushes == tick && mob.mPusher == player.getUniqueId() && mob.mMovesDuringPush == tick,
                    "A committed player input missed the late push pass or was counted twice");
            require(std::fabs(mob.getPosition().x - (2.2f + travel)) < 0.00001f
                            && std::fabs(mob.getMotion().x - (kept + impulse)) < 0.00001f
                            && mob.getMotion() == mob.mMotionDuringPush,
                    "Player push did not use the committed mob box or update only its next motion");
            require(player.getMotion() == playerMotion, "The player received a reciprocal motion impulse");
        }

        const auto addReceiver = [&](uint64_t id, float x) -> PlayerPushMob & {
            auto receiver = std::make_unique<PlayerPushMob>(id);
            auto &mob = *receiver;
            mob.moveToLevel(level);
            mob.setPosition(Vector3f(x, 250.0f, 0.5f));
            owner.getActors().emplace(mob.getUniqueId(), std::move(receiver));
            return mob;
        };
        auto &second = addReceiver(1033, 3.75f);
        auto &third = addReceiver(1034, 5.75f);
        mob.setPosition(Vector3f(1.75f, 250.0f, 0.5f));
        mob.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        MovementInputProbe::receive(owner, id, input(103, 1.5f));
        MovementInputProbe::receive(owner, id, input(104, 3.5f));
        MovementInputProbe::receive(owner, id, input(105, 5.5f));

        MovementInputProbe::step(owner, player, 7, 50.0, false);
        require(player.getMovementInputs().lastProcessedTick() == 103 && mob.mPushes == 2,
                "The world step consumed a catch-up input before ticking mobs");
        owner.tickActors();
        require(mob.mPushes == 3 && second.mPushes == 0 && third.mPushes == 0,
                "The ordinary push used a catch-up input position");

        MovementInputProbe::catchup(owner);
        require(player.getMovementInputs().lastProcessedTick() == 105 && player.getPosition().x == 5.5f,
                "Catch-up did not consume the two remaining credited inputs");
        require(mob.mMoves == 3 && mob.mPushes == 3 && second.mPushes == 1 && third.mPushes == 1
                        && second.mMovesDuringPush == 1 && third.mMovesDuringPush == 1,
                "Catch-up skipped an intermediate contact or repeated ordinary mob movement");

        EntityDefinitions::loadPacks({});
    }

    void checkMinecartCatchup() {
        ServerNetworkHandler owner("Minecart movement regression", "", 1);
        NetworkIdentifier id;
        ServerPlayer &rider = owner.getPlayers().try_emplace(id, id, 1035).first->second;
        Level &level = owner.getLevelFor(rider);
        loadChunksAround(level, 0, 0);
        rider.moveToLevel(level);
        rider.setLoginState(ServerPlayer::LoginState::Spawned);
        rider.setGameType((int32_t) GameType::Creative);
        Tag rail = Tag::ofCompound();
        rail.putInt("rail_direction", BaseRailBlock::STRAIGHT_EAST_WEST);
        for (int x = 1; x < 12; ++x) {
            level.setBlockState(x, 249, 4, BlockState("minecraft:stone"));
            level.setBlockState(x, 250, 4, BlockState("minecraft:rail", rail));
        }

        auto *spawned = owner.spawnActor(level, "minecraft:minecart", Vector3f(2.5f, 250.0f, 4.5f));
        require(spawned != nullptr && spawned->isAlive(), "The minecart fixture did not spawn a living actor");
        auto &cart = static_cast<MinecartActor &>(*spawned);
        cart.setMotion(Vector3f(0.25f, 0.0f, 0.0f));
        cart._addPassenger(rider.getUniqueId());
        rider._setVehicleId(cart.getUniqueId());
        RideSystem::syncPassengerPositions(owner, cart);

        MovementInputProbe::step(owner, rider, 1, 0.0, false);
        for (int64_t tick = 201; tick <= 203; ++tick) {
            auto packet = input(tick, 3.0f + (float) (tick - 201));
            packet.mPosition.z = 4.5f;
            MovementInputProbe::receive(owner, id, packet);
        }
        MovementInputProbe::step(owner, rider, 6, 0.0, false);
        require(rider.getMovementInputs().lastProcessedTick() == 201 && cart.getPosition().x == 2.5f,
                "The world step consumed an extra rider input or advanced the cart early");

        owner.tickActors();
        const float ordinaryX = cart.getPosition().x;
        const int32_t lifetime = cart.getLifetimeTicks();
        require(ordinaryX > 2.5f && lifetime == 1, "The ordinary minecart tick did not move");

        std::vector<float> positionsDuringInput;
        auto &move = owner.getEventBus().before().mPlayerMove;
        const auto observer = move.subscribe([&](PlayerMoveBeforeEvent &) {
            positionsDuringInput.push_back(cart.getPosition().x);
        });
        MovementInputProbe::catchup(owner);
        require(rider.getMovementInputs().lastProcessedTick() == 202 && rider.getMovementInputs().pendingCount() == 1,
                "The world step's catch-up exhausted more inputs than its movement budget");
        MovementInputProbe::catchup(owner);
        move.unsubscribe(observer);
        require(owner.getCurrentTick() == 6 && rider.getMovementInputs().lastProcessedTick() == 203
                        && positionsDuringInput.size() == 2
                        && positionsDuringInput.front() == ordinaryX
                        && positionsDuringInput.back() > ordinaryX
                        && cart.getPosition().x > positionsDuringInput.back(),
                "The cart did not advance once per input before the next catch-up round");
        require(cart.getLifetimeTicks() == lifetime && rider.getPosition().x == cart.getPosition().x
                        && !cart.getLevelEntity().all_of<ActorMovementTickNeededComponent>(),
                "The catch-up rounds repeated a world tick, left the passenger behind or kept the movement marker");
    }

    void checkBoatCatchup() {
        for (const bool steering: {true, false}) {
            ServerNetworkHandler owner("Boat movement regression", "", 1);
            const NetworkIdentifier controllerId("boat-controller", 1037);
            const NetworkIdentifier passengerId("boat-passenger", 1038);
            auto &controller = owner.getPlayers().try_emplace(controllerId, controllerId, 1037).first->second;
            auto &passenger = owner.getPlayers().try_emplace(passengerId, passengerId, 1038).first->second;
            Level &level = owner.getLevelFor(controller);
            loadChunksAround(level, 0, 0);
            for (int x = 1; x < 12; ++x)
                for (int y = 247; y < 254; ++y)
                    for (int z = 2; z < 7; ++z)
                        level.setBlockState(x, y, z, BlockState("minecraft:air"));

            auto *spawned = owner.spawnActor(level, BoatActor::BOAT, Vector3f(2.5f, 250.0f, 4.5f));
            require(spawned != nullptr && spawned->isAlive(), "The boat fixture did not spawn a living actor");
            auto &boat = static_cast<BoatActor &>(*spawned);
            boat.setMotion(Vector3f(0.25f, 0.0f, 0.0f));
            for (auto *rider: {&controller, &passenger}) {
                rider->moveToLevel(level);
                rider->setLoginState(ServerPlayer::LoginState::Spawned);
                rider->setGameType((int32_t) GameType::Creative);
                boat._addPassenger(rider->getUniqueId());
                rider->_setVehicleId(boat.getUniqueId());
            }
            RideSystem::syncPassengerPositions(owner, boat);

            ServerPlayer &rider = steering ? controller : passenger;
            const auto &id = rider.getNetworkIdentifier();
            MovementInputProbe::step(owner, rider, 1, 0.0, false);
            for (int64_t tick = 301; tick <= 303; ++tick) {
                auto packet = input(tick, 7.0f + (float) (tick - 301));
                packet.mPosition.z = 4.5f;
                packet.mMotionY = 1.0f;
                MovementInputProbe::receive(owner, id, packet);
            }
            MovementInputProbe::step(owner, rider, 6, 50.0, false);
            require(rider.getMovementInputs().lastProcessedTick() == 301,
                    "The world step consumed an extra boat rider input");
            owner.tickActors();
            const float ordinaryX = boat.getPosition().x;

            std::vector<float> positionsDuringInput;
            auto &move = owner.getEventBus().before().mPlayerMove;
            const auto observer = move.subscribe([&](PlayerMoveBeforeEvent &) {
                positionsDuringInput.push_back(boat.getPosition().x);
            });
            MovementInputProbe::catchup(owner);
            move.unsubscribe(observer);
            require(rider.getMovementInputs().lastProcessedTick() == 303 && positionsDuringInput.size() == 2
                            && positionsDuringInput.front() == ordinaryX
                            && positionsDuringInput.back() > ordinaryX
                            && boat.getPosition().x > positionsDuringInput.back(),
                    "Boat motion was applied before input commit, skipped, or applied twice per round");
            require(boat.getLifetimeTicks() == 1
                            && std::fabs(rider.getPosition().x - boat.getPosition().x) < BoatActor::WIDTH
                            && !boat.getLevelEntity().any_of<ActorMovementTickNeededComponent,
                                                            VehicleInputIntentComponent>(),
                    "Boat catch-up repeated a world tick, left a passenger behind or kept a request");
        }
    }

    void checkServerPipeline() {
        ServerNetworkHandler owner("Input regression", "", 2);
        const auto path = ServerPaths::getRoot() / "timeline.properties";
        std::ofstream(path) << "simulation=false\n";
        owner.setProperties(PropertiesSettings(path.string()));
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1001).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setGameType((int32_t) GameType::Creative);
        player.setPosition(Vector3f(0.5f, 250.0f, 0.5f));
        MovementInputProbe::receive(owner, id, input(100, 1.5f));
        MovementInputProbe::receive(owner, id, input(101, 2.5f));
        MovementInputProbe::receive(owner, id, input(102, 3.5f));
        require(player.getPosition().x == 0.5f && player.getMovementInputs().pendingCount() == 3,
                "Receiving a packet still executed movement immediately");
        MovementInputProbe::step(owner, player, 1);
        require(player.getPosition().x == 2.5f && player.getMovementInputs().lastProcessedTick() == 101,
                "First tick did not apply the credited input");
        MovementInputProbe::step(owner, player, 2);
        require(player.getPosition().x == 3.5f && player.getMovementInputs().pendingCount() == 0,
                "Following tick did not consume the deferred tail");
        MovementInputProbe::step(owner, player, 12);
        for (int64_t tick = 103; tick <= 108; ++tick)
            MovementInputProbe::receive(owner, id, input(tick, (float) (tick - 98) + 0.5f));
        MovementInputProbe::step(owner, player, 13);
        require(player.getMovementInputs().lastProcessedTick() == 104 && player.getMovementInputs().pendingCount() == 4,
                "Normal frame did not bound catchup work");
        MovementInputProbe::step(owner, player, 14, 1000);
        require(player.getMovementInputs().lastProcessedTick() == 108 && player.getMovementInputs().pendingCount() == 0,
                "Catchup did not consume accumulated credits");
        MovementInputProbe::receive(owner, id, input(109));
        MovementInputProbe::receive(owner, id, input(110));
        player._setVehicleId(9001);
        MovementInputProbe::step(owner, player, 15, 1000);
        require(player.getMovementInputs().lastProcessedTick() == 109 && player.getMovementInputs().pendingCount() == 1,
                "Catchup consumed rider inputs before the vehicle could travel");
        player._setVehicleId(0);
        player.setSimulatedPosition(player.getPosition());
        player.markTeleported();
        require(player.getMovementInputs().pendingCount() == 0 && !player.hasSimulatedPosition(),
                "Teleport preserved stale queued coordinates or simulation state");
        MovementInputProbe::receive(owner, id, input(111));
        player.setAwaitingDimensionAck(true);
        MovementInputProbe::receive(owner, id, input(112));
        require(player.getMovementInputs().pendingCount() == 0,
                "Dimension transition accepted queued old-world movement");
        player.setAwaitingDimensionAck(false);
        MovementInputProbe::receive(owner, id, input(113));
        player.setDead(true);
        MovementInputProbe::step(owner, player, 16);
        require(player.getMovementInputs().pendingCount() == 0, "Death retained pending movement");
        checkStrictReplay(owner);
    }

    void checkSimulationSettings() {
        ServerNetworkHandler owner("Simulation settings regression", "", 1);
        enableMovementSimulation(owner);
        const auto path = ServerPaths::getRoot() / "switch.properties";
        std::ofstream(path) << "movement-simulation=invalid\n";
        const PropertiesSettings invalid(path.string());
        require(!invalid.getMovementSimulation() && invalid.getInvalidProperties().size() == 1,
                "Invalid movement simulation setting did not fall back to disabled");
        const auto simulationFor = [&](const char *contents) {
            std::ofstream(path) << contents;
            return PropertiesSettings(path.string()).getMovementSimulation();
        };
        require(!simulationFor(""), "An empty file enabled the movement simulation");
        require(simulationFor("server-authoritative-movement-strict=true\n"),
                "Strict mode lost the simulation it had in a file without a simulation setting");
        require(simulationFor("simulation=true\n") && !simulationFor("simulation=false\n"),
                "The former simulation name was not honoured");
        require(!simulationFor("movement-simulation=false\nsimulation=true\n"
                               "server-authoritative-movement-strict=true\n"),
                "movement-simulation did not take precedence over the settings it replaces");
        for (const std::string configuration:
             {"", "movement-simulation=true\n", "movement-simulation=true\nserver-authoritative-movement-strict=true\n",
              "movement-simulation=false\nserver-authoritative-movement-strict=true\n"}) {
            std::ofstream(path) << configuration;
            const PropertiesSettings settings(path.string());
            owner.setProperties(settings);
            NetworkIdentifier id;
            ServerPlayer player(id, 4001);
            Level &level = owner.getLevelFor(player);
            loadChunksAround(level, 4, 0);
            level.getBlockActors().loadChunk(4, 0, {}, owner.getCodecContext());
            for (int x = 65; x <= 68; ++x)
                for (int z = 1; z <= 4; ++z)
                    for (int y = 249; y <= 252; ++y)
                        level.setBlockState(x, y, z, BlockState(y == 249 ? "minecraft:stone" : "minecraft:air"));
            player.setPosition(Vector3f(66.5f, 250.0f, 2.5f));
            player.setOnGround(true);
            player.setSimulatedPosition(player.getPosition());
            player.setSimulatedVelocity(Vector3f(0, -0.0784f, 0));
            PlayerAuthInputPacket packet;
            packet.mTick = 100;
            packet.mDelta = Vector3f(100, 100, 100);
            Vector3f feet(66.6f, 250.0f, 2.5f);
            PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
            if (!settings.getMovementSimulation()) {
                require(!player.hasSimulatedPosition() && !player.hasSimulatedVelocity(),
                        "movement-simulation=false did not clear replay state");
                require(feet.x == 66.6f, "Disabled simulation changed the reported coordinates");
                feet = Vector3f(81.0f, 250.0f, 2.5f);
                PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
                require(feet.x == 81.0f, "Disabled simulation refused a place within reach");
                feet = Vector3f(166.5f, 250.0f, 2.5f);
                PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
                require(feet.x == 66.5f, "Disabled simulation let an input move the player out of reach");
                continue;
            }
            require(player.hasSimulatedPosition() && player.hasSimulatedVelocity(),
                    "Enabled simulation still depended on the strict setting");
            const float expectedFeedback = settings.getServerAuthoritativeMovementStrict() ? 0.0f : 0.005f;
            require(feet.x == 66.5f, "Position reconciliation moved the physical result before the next tick");
            require(std::fabs(player.getSimulatedVelocity().x - expectedFeedback) < 0.00001f
                            && player.getMotion().x == player.getSimulatedVelocity().x,
                    "Velocity feedback ignored strict mode or trusted the client's delta");
            player.setSimulatedPosition(player.getPosition());
            player.setSimulatedVelocity(Vector3f(0, -0.0784f, 0));
            feet = Vector3f(66.502f, 250.0f, 2.5f);
            packet.mTick = 200;
            PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
            require(feet.x == 66.5f && std::fabs(player.getSimulatedVelocity().x - (66.502f - 66.5f)) < 0.00001f
                            && player.getMotion().x == player.getSimulatedVelocity().x,
                    "Fine acceptance did not steer velocity independently of client delta");

            // a pending movement change skips the replay, not the bound: a place too far for one input is put back
            player.setPosition(Vector3f(66.5f, 250.0f, 2.5f));
            player.clearMovementSimulation();
            player.awaitMovementChange();
            feet = Vector3f(166.5f, 250.0f, 2.5f);
            packet.mTick = 300;
            PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
            require(feet.x == 66.5f && !player.hasSimulatedPosition(),
                    "An input the simulation skipped moved the player out of reach");
            feet = Vector3f(70.5f, 250.0f, 2.5f);
            packet.mTick = 400;
            PlayerMovementSimulator::apply(owner, id, player, packet, feet, false);
            require(feet.x == 70.5f, "An input the simulation skipped was refused within reach");
        }
    }

    // 1.26.10: ground, water,
    // levitation, flight, glide
    void checkTravelPhysics() {
        ServerNetworkHandler owner("Travel regression", "", 1);
        const auto path = ServerPaths::getRoot() / "travel.properties";
        std::ofstream(path) << "server-authoritative-movement-strict=true\n"
                               "player-position-acceptance-threshold=0\n";
        owner.setProperties(PropertiesSettings(path.string()));
        NetworkIdentifier id;
        ServerPlayer locator(id, 3000);
        Level &level = owner.getLevelFor(locator);
        loadChunksAround(level, 3, 0);
        level.getBlockActors().loadChunk(3, 0, {}, owner.getCodecContext());
        int64_t nextId = 3001;
        const auto terrain = [&](const BlockState &floor, const BlockState &body) {
            // cleared first: a write next to the previous liquid reacts with it, lava beside water turns to obsidian
            for (int x = 49; x <= 52; ++x)
                for (int z = 1; z <= 4; ++z)
                    for (int y = 247; y <= 254; ++y)
                        level.setBlockState(x, y, z, BlockState("minecraft:air"));
            for (int x = 49; x <= 52; ++x)
                for (int z = 1; z <= 4; ++z)
                    for (int y = 247; y <= 254; ++y)
                        level.setBlockState(x, y, z,
                                            y == 249               ? floor
                                            : y >= 250 && y <= 252 ? body
                                                                   : BlockState("minecraft:air"));
        };
        const auto makePlayer = [&](bool grounded = true) {
            auto player = std::make_unique<ServerPlayer>(id, nextId++);
            player->getAttributes() = ActorAttributes::createPlayerDefaults();
            player->setPosition(Vector3f(50.5f, 250.0f, 2.5f));
            player->setOnGround(grounded);
            player->setSimulatedPosition(player->getPosition());
            player->setSimulatedVelocity(Vector3f(0, 0, 0));
            return player;
        };
        const auto step = [&](ServerPlayer &player, std::vector<int32_t> flags = {}, bool sprinting = false,
                              float forward = 1.0f, float pitch = 0.0f) {
            PlayerAuthInputPacket packet;
            packet.mMotionY = forward;
            packet.mRotation.x = pitch;
            packet.mInputData = std::move(flags);
            packet.mTick = 1;
            packet.mPosition = player.getPosition();
            Vector3f feet = player.getPosition();
            PlayerMovementSimulator::apply(owner, id, player, packet, feet, sprinting);
            require(player.hasSimulatedVelocity(), "Travel unexpectedly bypassed server simulation");
            player.setPosition(feet);
        };
        const auto close = [&](float actual, float expected, const char *message) {
            if (std::fabs(actual - expected) >= 0.000002f)
                throw std::runtime_error(std::string(message) + ": got " + std::to_string(actual) + ", expected "
                                         + std::to_string(expected));
        };
        const BlockState air("minecraft:air");
        const BlockState stone("minecraft:stone");
        terrain(stone, air);
        auto walk = makePlayer();
        step(*walk);
        close(walk->getSimulatedVelocity().z, 0.053508f, "BDS ground acceleration or drag differs");
        auto sprint = makePlayer();
        step(*sprint, {}, true);
        close(sprint->getSimulatedVelocity().z, 0.0695604f, "BDS sprint acceleration differs");

        auto leavingSwim = makePlayer();
        leavingSwim->getSwimAmount().mCurrent = 0.5f;
        step(*leavingSwim, {(int32_t) PlayerAuthInputData::Jumping}, false, 0.0f);
        close(leavingSwim->getPosition().y, 250.0f, "Ground jump ignored the remaining swim pose transition");
        leavingSwim->getSwimAmount().mCurrent = 0.0f;
        step(*leavingSwim, {(int32_t) PlayerAuthInputData::Jumping, (int32_t) PlayerAuthInputData::StartJumping}, false,
             0.0f);
        close(leavingSwim->getPosition().y, 250.42f, "Ground jump remained blocked after the swim pose ended");

        auto stopped = makePlayer();
        MobEffectInstance slowness;
        slowness.mId = MobEffectId::Slowness;
        slowness.mAmplifier = 6;
        slowness.mDuration = 200;
        stopped->addEffect(slowness);
        step(*stopped);
        close(stopped->getSimulatedVelocity().z, 0.0f, "Zero movement speed regained default acceleration");
        auto fast = makePlayer();
        MobEffectInstance speed;
        speed.mId = MobEffectId::Speed;
        speed.mDuration = 200;
        fast->addEffect(speed);
        step(*fast);
        close(fast->getSimulatedVelocity().z, 0.0642096f, "Speed effect did not reach the simulator");

        terrain(BlockState("minecraft:ice"), air);
        Tag snowStates = Tag::ofCompound();
        snowStates.putInt("height", 0);
        level.setBlockState(50, 250, 2, BlockState("minecraft:snow_layer", snowStates));
        auto snow = makePlayer();
        snow->setPosition(Vector3f(50.5f, 250.125f, 2.5f));
        snow->setSimulatedPosition(snow->getPosition());
        step(*snow);
        close(snow->getSimulatedVelocity().z, 0.053508f, "Ground probe selected ice below the snow layer");

        for (const char *surface: {"minecraft:soul_sand", "minecraft:soul_soil"}) {
            terrain(BlockState(surface), air);
            for (int enchantmentLevel = 1; enchantmentLevel <= 3; ++enchantmentLevel) {
                auto soul = makePlayer();
                ItemStack boots = owner.createItemStack("minecraft:diamond_boots", 1);
                ItemEnchantments::write(boots, {{EnchantmentIds::SOUL_SPEED, enchantmentLevel}});
                soul->getInventory().setArmor(PlayerInventory::ARMOR_FEET, boots);
                step(*soul);
                const float expected = 0.13f + 0.0105f * (float) enchantmentLevel;
                close(soul->getAttributes().get("minecraft:movement"), expected, "Soul Speed modifier differs");
                close(soul->getSimulatedVelocity().z, expected * 0.98f * 0.54600006f,
                      "Soul Speed was omitted or applied twice");
                soul->setPosition(Vector3f(50.5f, 253.0f, 2.5f));
                soul->setSimulatedPosition(soul->getPosition());
                soul->setOnGround(false);
                step(*soul);
                close(soul->getAttributes().get("minecraft:movement"), expected, "Jumping removed Soul Speed over air");
                terrain(stone, air);
                soul->setPosition(Vector3f(50.5f, 250.0f, 2.5f));
                soul->setSimulatedPosition(soul->getPosition());
                step(*soul);
                close(soul->getAttributes().get("minecraft:movement"), 0.1f, "Soul Speed survived another surface");
                terrain(BlockState(surface), air);
            }
        }

        terrain(stone, WaterBlock::source());
        // LiquidPhysicsSystem contracts the sensing volume, independent of eye water
        const Vector3f shallowFeet(50.5f, 250.75f, 2.5f);
        for (int x = 49; x <= 52; ++x)
            for (int z = 1; z <= 4; ++z)
                for (int y = 251; y <= 252; ++y)
                    level.setBlockState(x, y, z, air);
        require(!LiquidBlocksFetch::at(level, shallowFeet).water
                        && LiquidBlocksFetch::at(level, Vector3f(50.5f, 250.59f, 2.5f)).water,
                "Shallow water still used the player's uncontracted collision box");
        auto shallow = makePlayer(false);
        shallow->setPosition(shallowFeet);
        shallow->setSimulatedPosition(shallowFeet);
        step(*shallow);
        close(shallow->getSimulatedVelocity().z, 0.017836f,
              "Player above shallow water received underwater acceleration and friction");
        close(shallow->getSimulatedVelocity().y, -0.0784f, "Player above shallow water received water gravity");
        terrain(stone, air);
        level.setBlockState(51, 250, 2, WaterBlock::source());
        require(!LiquidBlocksFetch::at(level, Vector3f(50.7f, 250.0f, 2.5f)).water
                        && LiquidBlocksFetch::at(level, Vector3f(50.71f, 250.0f, 2.5f)).water,
                "Touching a water block boundary was treated as water travel");
        terrain(stone, WaterBlock::source());
        auto water = makePlayer(false);
        step(*water);
        close(water->getSimulatedVelocity().z, 0.01568f, "Water acceleration or drag differs");
        close(water->getSimulatedVelocity().y, -0.005f, "Player water gravity differs");
        auto waterLevitation = makePlayer(false);
        MobEffectInstance waterEffect;
        waterEffect.mId = MobEffectId::Levitation;
        waterEffect.mAmplifier = 1;
        waterEffect.mDuration = 200;
        waterLevitation->addEffect(waterEffect);
        step(*waterLevitation);
        // levitation II lifts by 0.02 and replaces the -0.005 water gravity
        close(waterLevitation->getSimulatedVelocity().y, 0.02f, "Water drag, levitation and gravity order differs");
        auto swimming = makePlayer(false);
        step(*swimming, {(int32_t) PlayerAuthInputData::StartSwimming});
        close(swimming->getSimulatedVelocity().y, 0.0f, "Swimming incorrectly applied sinking gravity");
        swimming->getFlags().set(ActorFlag::Swimming, true);
        step(*swimming);
        close(swimming->getSimulatedVelocity().y, 0.0f, "Persistent swimming state was lost");
        step(*swimming, {(int32_t) PlayerAuthInputData::StopSwimming});
        close(swimming->getSimulatedVelocity().y, -0.005f, "StopSwimming failed to restore sinking gravity");
        // SwimControlSystem and MobJumpSystem
        terrain(air, WaterBlock::source());
        const std::vector<int32_t> swimFlags{(int32_t) PlayerAuthInputData::StartSwimming};
        for (bool sprinting: {false, true}) {
            auto dive = makePlayer(false);
            step(*dive, swimFlags, sprinting, 0.0f, 90.0f);
            close(dive->getPosition().y, 249.915f, "Swim steering did not precede collision movement");
            close(dive->getSimulatedVelocity().y, -0.068f, "BDS downward swim steering or drag differs");
            auto ascend = makePlayer(false);
            step(*ascend, swimFlags, sprinting, 0.0f, -90.0f);
            close(ascend->getSimulatedVelocity().y, 0.048f, "BDS upward swim steering or drag differs");
        }
        auto shallowDive = makePlayer(false);
        step(*shallowDive, swimFlags, false, 0.0f, 10.0f);
        require(shallowDive->getSimulatedVelocity().y < -0.008f && shallowDive->getSimulatedVelocity().y > -0.009f,
                "Shallow diving used the steep-dive steering coefficient");
        auto swimmingJump = makePlayer(false);
        step(*swimmingJump, {(int32_t) PlayerAuthInputData::StartSwimming, (int32_t) PlayerAuthInputData::Jumping},
             false, 0.0f, 90.0f);
        close(swimmingJump->getSimulatedVelocity().y, 0.032f, "Swim steering ran while MobIsJumping should exclude it");
        // recorded ticks 560..563 hold Y still until the ten-tick pose transition ends
        auto transition = makePlayer(false);
        step(*transition, {(int32_t) PlayerAuthInputData::StartSwimming}, false, 0.0f);
        transition->getFlags().set(ActorFlag::Swimming, true);
        for (int tick = 2; tick <= 10; ++tick) {
            step(*transition, {(int32_t) PlayerAuthInputData::Jumping}, false, 0.0f);
            close(transition->getSimulatedVelocity().y, 0.0f, "Water jump accelerated during the BDS swim transition");
            close(transition->getPosition().y, 250.0f, "Swim transition accumulated the recorded vertical drift");
        }
        close(transition->getSwimAmount().mCurrent, 1.0f, "Swim transition did not finish in ten inputs");
        step(*transition, {(int32_t) PlayerAuthInputData::Jumping}, false, 0.0f);
        close(transition->getSimulatedVelocity().y, 0.032f,
              "Completed swim transition kept suppressing the water jump");
        step(*transition, {(int32_t) PlayerAuthInputData::StopSwimming}, false, 0.0f);
        transition->getFlags().set(ActorFlag::Swimming, false);
        step(*transition, {(int32_t) PlayerAuthInputData::Jumping}, false, 0.0f);
        close(transition->getSimulatedVelocity().y, -0.005f,
              "Leaving the swim pose failed to clamp the water jump before sinking gravity");
        transition->clearMovementSimulation();
        close(transition->getSwimAmount().mCurrent, 0.8f,
              "Prediction reset restarted the independent swim pose transition");
        auto swimmingSink = makePlayer(false);
        step(*swimmingSink, {(int32_t) PlayerAuthInputData::StartSwimming, (int32_t) PlayerAuthInputData::WantDownSlow},
             false, 0.0f);
        close(swimmingSink->getSimulatedVelocity().y, -0.03008f, "Water sink input and swim steering order differs");
        auto waterJump = makePlayer(false);
        step(*waterJump, {(int32_t) PlayerAuthInputData::Jumping}, false, 0.0f);
        close(waterJump->getSimulatedVelocity().y, 0.027f, "Standing water jump or sinking gravity differs");
        auto waterSink = makePlayer(false);
        step(*waterSink, {(int32_t) PlayerAuthInputData::WantDownSlow}, false, 0.0f);
        close(waterSink->getSimulatedVelocity().y, -0.037f, "Standing water sink or drag differs");

        terrain(air, air);
        level.setBlockState(50, 251, 2, WaterBlock::source());
        const Vector3f waterBelowCeiling(50.5f, 250.0f, 2.5f);
        require(LiquidBlocksFetch::at(level, Vector3f(50.5f, 249.7f, 2.5f)).water
                        && !LiquidBlocksFetch::at(level, Vector3f(50.5f, 249.7f, 2.5f), false, 1.49f).water,
                "Liquid sensing ignored the crouching collision height");
        require(LiquidBlocksFetch::at(level, waterBelowCeiling).water
                        && !LiquidBlocksFetch::at(level, waterBelowCeiling, true).water,
                "Horizontal liquid sampling still included the standing body volume");
        terrain(stone, air);
        for (int x = 49; x <= 52; ++x)
            for (int z = 1; z <= 4; ++z)
                level.setBlockState(x, 250, z, WaterBlock::source());
        const LiquidContact horizontalWater = LiquidBlocksFetch::at(level, waterBelowCeiling, true);
        require(horizontalWater.eyeInWater && horizontalWater.swimProbeInWater
                        && !LiquidBlocksFetch::at(level, waterBelowCeiling).eyeInWater,
                "Swimming eyes or swim-control probe used standing offsets");
        const LiquidContact nearSurface = LiquidBlocksFetch::at(level, Vector3f(50.5f, 250.55f, 2.5f), true);
        require(nearSurface.eyeInWater && nearSurface.swimProbeInWater,
                "Swim steering used a body-height probe above the head block");
        const LiquidContact crouched = LiquidBlocksFetch::at(level, Vector3f(50.5f, 249.5f, 2.5f), false, 1.49f);
        require(crouched.eyeInWater, "Crouched water sensing kept the standing eye height");
        auto surface = makePlayer(false);
        surface->setPosition(Vector3f(50.5f, 250.65f, 2.5f));
        surface->setSimulatedPosition(surface->getPosition());
        surface->setSimulatedVelocity(Vector3f(0, 0.2f, 0));
        step(*surface, swimFlags, false, 0.0f, -90.0f);
        close(surface->getSimulatedVelocity().y, 0.0f, "Looking up accelerated a swimmer out of the water");
        auto surfaceJump = makePlayer(false);
        surfaceJump->setPosition(Vector3f(50.5f, 250.65f, 2.5f));
        surfaceJump->setSimulatedPosition(surfaceJump->getPosition());
        surfaceJump->setSimulatedVelocity(Vector3f(0, 0.2f, 0));
        step(*surfaceJump, {(int32_t) PlayerAuthInputData::StartSwimming, (int32_t) PlayerAuthInputData::Jumping},
             false, 0.0f);
        close(surfaceJump->getSimulatedVelocity().y, 0.0f, "Swimming jump escaped the head-out-water clamp");
        // a low tunnel must not hit the standing head while swimming
        terrain(stone, WaterBlock::source());
        level.setBlockState(50, 251, 2, stone);
        auto tunnel = makePlayer(false);
        step(*tunnel, swimFlags, false, 0.0f, -90.0f);
        close(tunnel->getPosition().y, 250.06f, "Swimming retained a standing collision box");

        for (bool lavaCurrent: {false, true}) {
            terrain(air, air);
            const BlockState falling = lavaCurrent ? LavaBlock(BlockState("minecraft:lava")).makeState(0, true)
                                                   : WaterBlock(WaterBlock::source()).makeState(0, true);
            for (int y = 250; y <= 252; ++y) {
                level.setBlockState(50, y, 2, falling);
                level.setBlockState(51, y, 2, stone);
            }
            const LiquidContact current = LiquidBlocksFetch::at(level, waterBelowCeiling);
            close(current.flow.y, -1.0f, "Liquid current was not normalized across multiple blocks");
            close(LiquidBlocksFetch::at(level, waterBelowCeiling, true).flow.y, -1.0f,
                  "Current strength depended on the player's pose");
            auto waterfall = makePlayer(false);
            step(*waterfall, {}, false, 0.0f);
            close(waterfall->getSimulatedVelocity().y, lavaCurrent ? -0.02175f : -0.0162f,
                  "BDS vertical liquid current strength or integration differs");
        }
        terrain(air, air);
        level.setBlockState(50, 250, 2, WaterBlock::source());
        level.setBlockState(50, 251, 2, LavaBlock(BlockState("minecraft:lava")).makeState(0));
        auto mixedLiquids = makePlayer(false);
        step(*mixedLiquids, {}, false, 0.0f);
        close(mixedLiquids->getSimulatedVelocity().y, -0.02f, "Water overrode BDS lava travel priority");

        terrain(stone, WaterBlock::source());
        auto depth = makePlayer();
        ItemStack boots = owner.createItemStack("minecraft:diamond_boots", 1);
        ItemEnchantments::write(boots, {{EnchantmentIds::DEPTH_STRIDER, 3}});
        depth->getInventory().setArmor(PlayerInventory::ARMOR_FEET, boots);
        step(*depth);
        close(depth->getSimulatedVelocity().z, 0.053508f, "Depth Strider ground interpolation differs");
        auto floatingDepth = makePlayer(false);
        floatingDepth->getInventory().setArmor(PlayerInventory::ARMOR_FEET, boots);
        step(*floatingDepth);
        close(floatingDepth->getSimulatedVelocity().z, 0.0395724f, "Airborne Depth Strider was not halved");

        terrain(stone, LavaBlock(BlockState("minecraft:lava")).makeState(0));
        auto lava = makePlayer(false);
        step(*lava);
        close(lava->getSimulatedVelocity().z, 0.0098f, "Lava acceleration or drag differs");
        close(lava->getSimulatedVelocity().y, -0.02f, "Lava gravity differs");

        terrain(air, air);
        auto levitating = makePlayer(false);
        MobEffectInstance levitation;
        levitation.mId = MobEffectId::Levitation;
        levitation.mAmplifier = 1;
        levitation.mDuration = 200;
        levitating->addEffect(levitation);
        step(*levitating);
        close(levitating->getSimulatedVelocity().y, 0.0196f, "BDS levitation integration differs");
        levitating->setMotion(levitating->getSimulatedVelocity());
        levitating->tickEffects();
        close(levitating->getMotion().y, 0.0196f, "Levitation was integrated twice in one server tick");

        auto flying = makePlayer(false);
        flying->setGameType((int32_t) GameType::Creative);
        flying->setFlying(true);
        step(*flying, {(int32_t) PlayerAuthInputData::WantUp}, true);
        close(flying->getSimulatedVelocity().z, 0.08918f, "Flying sprint did not double the advertised fly speed");
        close(flying->getSimulatedVelocity().y, 0.09f, "Vertical flight input or drag differs");
        flying->setSimulatedVelocity(Vector3f(0, 0.2f, 0));
        step(*flying, {}, false, 0.0f);
        close(flying->getSimulatedVelocity().y, 0.045f, "Mouse idle flight damping differs");
        terrain(stone, air);
        auto creative = makePlayer();
        creative->setGameType((int32_t) GameType::Creative);
        step(*creative);
        close(creative->getSimulatedVelocity().z, 0.053508f, "Grounded creative bypassed walking physics");

        terrain(air, air);
        auto gliding = makePlayer(false);
        gliding->getInventory().setArmor(PlayerInventory::ARMOR_TORSO,
                                         owner.createItemStack(ElytraItem::IDENTIFIER, 1));
        step(*gliding, {(int32_t) PlayerAuthInputData::StartGliding});
        close(gliding->getSimulatedVelocity().y, -0.01764f, "BDS glide lift differs");
        close(gliding->getSimulatedVelocity().z, 0.001782f, "Ground movement input leaked into gliding");
        gliding->getFlags().set(ActorFlag::Gliding, true);
        step(*gliding);
        require(gliding->getSimulatedVelocity().z < 0.01f, "Persistent gliding fell back to air walking");
        step(*gliding, {(int32_t) PlayerAuthInputData::StopGliding});
        require(gliding->getSimulatedVelocity().y < -0.1f, "StopGliding did not restore gravity");

        auto boosted = makePlayer(false);
        boosted->getInventory().setArmor(PlayerInventory::ARMOR_TORSO,
                                         owner.createItemStack(ElytraItem::IDENTIFIER, 1));
        // the steps all carry client tick 1
        boosted->startMovementEffect(owner, MovementEffectType::GlideBoost, 1, 0);
        step(*boosted, {(int32_t) PlayerAuthInputData::StartGliding});
        close(boosted->getSimulatedVelocity().z, 0.842391f, "A rocket did not carry the glider");
        close(boosted->getSimulatedVelocity().y, -0.00882f, "A rocket did not hold the glider's height");
        require(!boosted->hasMovementEffect(MovementEffectType::GlideBoost, 2), "A rocket carried on after its time");

        auto lifted = makePlayer(false);
        lifted->getInventory().setArmor(PlayerInventory::ARMOR_TORSO,
                                        owner.createItemStack(ElytraItem::IDENTIFIER, 1));
        lifted->setGameType((int32_t) GameType::Creative);
        lifted->getFallFlyTicks().mTicks = 10;
        const std::vector<int32_t> liftFlags = {(int32_t) PlayerAuthInputData::StartGliding,
                                                (int32_t) PlayerAuthInputData::Jumping};
        step(*lifted, liftFlags);
        close(lifted->getSimulatedVelocity().y, -0.01764f, "A creative glider was lifted too early");
        lifted->setSimulatedVelocity(Vector3f(0, 0, 0));
        step(*lifted, liftFlags);
        close(lifted->getSimulatedVelocity().y, 0.0784f, "The jump key did not lift a creative glider");

        auto initial = makePlayer(false);
        initial->clearSimulatedVelocity();
        PlayerAuthInputPacket untrusted;
        untrusted.mDelta = Vector3f(100, 100, 100);
        Vector3f feet = initial->getPosition();
        PlayerMovementSimulator::apply(owner, id, *initial, untrusted, feet, false);
        close(initial->getSimulatedVelocity().z, 0.0f, "Client delta seeded authoritative velocity after reset");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-input-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        checkTimeline();
        checkSprintAttributeSynchronization();
        checkPositionReconciliation();
        checkPredictionVelocityFeedback();
        checkCorrectionDiagnostics();
        checkServerPipeline();
        checkPostMovePlayerPush(directory);
        checkMinecartCatchup();
        checkBoatCatchup();
        checkSimulationSettings();
        checkTravelPhysics();
        checkTravelReplay();
        checkGroundJumpTrajectory();
        checkEdgeJumpAfterMovementChange();
        checkShallowWaterWalking();
        checkCreativeFlightTrajectory();
        checkDolphinSwimBoost();
        checkAnalogInputSlowdown();
        checkConfinedSwimmingPose();
        checkCrawlingUnderACeiling();
        checkClientAcceptance();
        checkMovementTrace();
        checkLoadingScreenMovement();
        checkOwnStateTick();
        checkOwnAttributeAndEffectTicks();
        checkQueuedFlightRequests();
        checkFlightInputTransitions();
        checkShallowWaterExit();
    } catch (const std::exception &error) {
        std::clog << "Movement input regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
