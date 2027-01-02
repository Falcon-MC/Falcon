#include "Network/Handler/MovementHandler.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Movement/PlayerMovementSimulator.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Vehicle/BoatActor.h"
#include "World/Actor/Vehicle/MinecartActor.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/FrostedIceBlock.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/Systems/LavaResetFallDistanceSystem.h"
#include "World/Level/Block/Systems/FireBlocksFetch.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/Systems/LiquidSplashSystem.h"
#include "World/Level/Block/Systems/WaterMoveSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/MovementGameEvents.h"
#include "World/Item/ElytraItem.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "Network/Handler/BadPacketHandler.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Scripting/ScriptEngine.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockView.h"
#include "Core/Event/EventBus.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <tuple>
#include <utility>

namespace {
    // not a game limit: the client lists a few actions per input; each one may run a break check
    const size_t MAX_PLAYER_ACTIONS = 32;

    LiquidContact liquidContact(Level &level, const ServerPlayer &player, const Vector3f &feet) {
        const ActorFlags &flags = player.getFlags();
        const bool sneaking = player.hasSimulatedVelocity() ? player.isSimulatedSneaking()
                                                            : flags.get(ActorFlag::Sneaking);
        return LiquidBlocksFetch::at(
                level, feet,
                flags.get(ActorFlag::Swimming) || flags.get(ActorFlag::Gliding) || flags.get(ActorFlag::Crawling),
                sneaking ? MovementPhysics::PLAYER_SNEAKING_HEIGHT : MovementPhysics::PLAYER_HEIGHT, player.getScale());
    }

    template <typename T, typename... Args>
    bool allowPlayerState(EventSignal<T> &signal, Args &&...args) {
        if (!signal.hasSubscribers())
            return true;

        T event(std::forward<Args>(args)...);
        signal.emit(event);
        return !event.isCancelled();
    }

    // Respiration N skips the air loss on a tick with probability N / (N + 1)
    bool consumesAir(const ServerPlayer &player) {
        const int32_t respiration = ItemEnchantments::getLevel(
                player.getInventory().getArmor(PlayerInventory::ARMOR_HEAD), EnchantmentIds::RESPIRATION);
        return respiration <= 0 || std::rand() % (respiration + 1) == 0;
    }

    // minecraft:underwater_mount_breathing
    bool mountHoldsAir(ServerNetworkHandler &owner, const ServerPlayer &player) {
        const auto *mount = dynamic_cast<const MobActor *>(RideSystem::resolve(owner, player.getVehicleId()));
        return mount != nullptr && mount->getComponent("minecraft:underwater_mount_breathing") != nullptr;
    }

    // only the player's own hud shows it: the others need no more than the Breathing flag
    void sendAirSupply(ServerNetworkHandler &owner, const ServerPlayer &player) {
        SetActorDataPacket packet;
        packet.mRuntimeActorId = (int64_t) player.getRuntimeId();
        packet.mTick = std::max<int64_t>(0, player.getMovementInputs().lastProcessedTick());
        EntityDataEntry air;
        air.mId = ActorFlags::AIR_SUPPLY_DATA_ID;
        air.mFormat = EntityDataFormat::Short;
        air.mShortValue = (int16_t) player.getAirSupply();
        packet.mMetadata.mEntries.push_back(air);
        owner.sendPacketTo(player.getNetworkIdentifier(), packet);
    }

    void freezeWaterUnderfoot(ServerNetworkHandler &owner, Level &level, ServerPlayer &player,
                              const Vector3f &feetPosition) {
        if (player.isSpectator())
            return;

        const int32_t frostWalker = ItemEnchantments::getLevel(
                player.getInventory().getArmor(PlayerInventory::ARMOR_FEET), EnchantmentIds::FROST_WALKER);
        if (frostWalker <= 0)
            return;

        int32_t radius = 2 + frostWalker;
        const int32_t centerX = (int32_t) std::floor(feetPosition.x);
        const int32_t y = (int32_t) std::floor(feetPosition.y) - 1;
        const int32_t centerZ = (int32_t) std::floor(feetPosition.z);
        if (y < level.getMinY() || y >= level.getMaxY())
            return;

        Tag properties = Tag::ofCompound();
        properties.putInt("age", 0);
        BlockState target(FrostedIceBlock::IDENTIFIER, properties);
        BlockState liquid(BlockNames::WATER);
        bool customLiquid = false;
        EventSignal<PlayerFrostWalkerBeforeEvent> &freeze = owner.getEventBus().before().mPlayerFrostWalker;
        if (freeze.hasSubscribers()) {
            PlayerFrostWalkerBeforeEvent event(level, player, Vector3i(centerX, y, centerZ), radius, liquid, target);
            freeze.emit(event);
            if (event.isCancelled())
                return;
            radius = event.mRadius;
            customLiquid = event.mExactLiquid;
        }

        // a circle around the feet, the distance taken to the block centres
        const float reach = (float) radius * (float) radius;
        for (int32_t x = centerX - radius; x <= centerX + radius; ++x) {
            for (int32_t z = centerZ - radius; z <= centerZ + radius; ++z) {
                const float dx = (float) x + 0.5f - feetPosition.x;
                const float dy = (float) y + 0.5f - feetPosition.y;
                const float dz = (float) z + 0.5f - feetPosition.z;
                if (dx * dx + dy * dy + dz * dz >= reach)
                    continue;

                // a column not loaded is unknown, never read through: that would generate it here
                const BlockState *water = level.peekBlockPtr(x, y, z);
                if (water == nullptr || (customLiquid ? !(*water == liquid)
                                                       : water->mName != BlockNames::WATER
                                                               || water->mStates.getInt("liquid_depth", 0) != 0))
                    continue;

                const BlockState *above = level.peekBlockPtr(x, y + 1, z);
                if (above == nullptr || above->mName != BlockNames::AIR)
                    continue;

                const Vector3i position(x, y, z);
                if (level.isSpawnProtected(position))
                    continue;
                level.setBlock(position, target, false);
                if (target.mName == FrostedIceBlock::IDENTIFIER)
                    level.scheduleUpdate(position, FrostedIceBlock::nextMeltDelay());
            }
        }
    }

    using MovementPhysics::PLAYER_BASE_OFFSET;
    const float PLAYER_HALF_WIDTH = 0.3f;
    const float PLAYER_HEIGHT = 1.8f;
    const float GROUND_PROBE_DEPTH = 0.5f;
    const float AABB_EPSILON = 0.001f;
    const char *TURTLE_HELMET = "minecraft:turtle_helmet";
    const int TURTLE_HELMET_TICKS = 200;
    const int DROWNING_AIR = -20;
    const float DROWNING_DAMAGE = 2.0f;
    const int AIR_REFILL_PER_TICK = 5;

    void ignitePlayer(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &block) {
        int fireProtectionLevel = 0;
        const PlayerInventory &inventory = player.getInventory();
        for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot)
            fireProtectionLevel = std::max(
                    fireProtectionLevel,
                    ItemEnchantments::getLevel(inventory.getArmor(slot), EnchantmentIds::FIRE_PROTECTION));

        const int reducedSeconds = (int) (8.0f * (float) fireProtectionLevel * 0.15f);
        const int fireTicks = std::max(1, 8 - std::min(8, reducedSeconds)) * 20;
        if (player.getFireTicks() < fireTicks) {
            const int32_t duration = owner.allowCombustion(player, fireTicks, nullptr, block);
            player.setFireTicks(std::max(player.getFireTicks(), duration));
        }
    }

    bool findSupportBlock(const BlockView &blocks, const Vector3f &feetPosition, float halfWidth,
                          BlockState &support) {
        const int32_t lowestY = (int32_t) std::floor(feetPosition.y - GROUND_PROBE_DEPTH);
        const int32_t highestY = (int32_t) std::floor(feetPosition.y);
        const float inset = std::min(halfWidth, AABB_EPSILON);
        const int32_t minX = (int32_t) std::floor(feetPosition.x - halfWidth + inset);
        const int32_t maxX = (int32_t) std::floor(feetPosition.x + halfWidth - inset);
        const int32_t minZ = (int32_t) std::floor(feetPosition.z - halfWidth + inset);
        const int32_t maxZ = (int32_t) std::floor(feetPosition.z + halfWidth - inset);

        for (int32_t y = highestY; y >= lowestY; --y) {
            BlockState firstSolid;
            bool foundSolid = false;

            for (int32_t x = minX; x <= maxX; ++x) {
                for (int32_t z = minZ; z <= maxZ; ++z) {
                    const BlockState *state = blocks.peekBlockPtr(x, y, z);
                    if (state == nullptr || !Level::isSolid(*state))
                        continue;

                    if (!foundSolid)
                        firstSolid = *state;
                    foundSolid = true;
                }
            }

            if (foundSolid) {
                support = firstSolid;
                return true;
            }
        }

        return false;
    }

    // every column the player's box touches is in memory
    bool columnsResident(const Level &level, const Vector3f &feetPosition, float halfWidth) {
        const int32_t minX = (int32_t) std::floor(feetPosition.x - halfWidth) >> 4;
        const int32_t maxX = (int32_t) std::floor(feetPosition.x + halfWidth) >> 4;
        const int32_t minZ = (int32_t) std::floor(feetPosition.z - halfWidth) >> 4;
        const int32_t maxZ = (int32_t) std::floor(feetPosition.z + halfWidth) >> 4;

        for (int32_t chunkX = minX; chunkX <= maxX; ++chunkX) {
            for (int32_t chunkZ = minZ; chunkZ <= maxZ; ++chunkZ) {
                if (!level.isChunkResident(chunkX, chunkZ))
                    return false;
            }
        }
        return true;
    }

    bool applyLandingBehavior(ServerNetworkHandler &owner, ServerPlayer &player, const Block &support,
                              float downwardVelocity) {
        if (!support.onEntityLand(player, downwardVelocity))
            return false;

        SetActorMotionPacket motion;
        motion.mRuntimeActorId = player.getRuntimeId();
        motion.mMotion = player.getMotion();
        const int64_t inputTick = player.getMovementInputs().lastProcessedTick();
        motion.mTick = inputTick < 0 ? 0 : (uint64_t) inputTick;
        owner.getNetworkHandler().send(player.getNetworkIdentifier(), motion, owner.getCodecContext());
        return true;
    }
}

bool MovementHandler::checkGroundState(Level &level, const Vector3f &feetPosition, const Actor *actor) {
    const auto *player = dynamic_cast<const ServerPlayer *>(actor);
    const float halfWidth = player == nullptr ? PLAYER_HALF_WIDTH : player->getBodyWidth() * 0.5f;
    const float shrink = std::min(0.01f, halfWidth);
    const float minX = feetPosition.x - halfWidth + shrink;
    const float maxX = feetPosition.x + halfWidth - shrink;
    const float minZ = feetPosition.z - halfWidth + shrink;
    const float maxZ = feetPosition.z + halfWidth - shrink;

    const AxisAlignedBB support(minX, feetPosition.y - AABB_EPSILON, minZ, maxX, feetPosition.y, maxZ);
    // a player stands on what its client shows
    const BlockView blocks = player == nullptr ? BlockView(level) : BlockView(level, *player);
    for (const AxisAlignedBB &shape: blocks.getCollisionBoxes(support, actor)) {
        if (shape.intersectsWith(support))
            return true;
    }
    return false;
}

bool MovementHandler::checkGroundState(Level &level, const Vector3f &previousFeet, const Vector3f &feetPosition,
                                       const Actor *actor) {
    if (checkGroundState(level, feetPosition, actor))
        return true;
    // Y resolves before X/Z: a move sliding off an edge lands on the column it left
    return feetPosition.y <= previousFeet.y
           && (previousFeet.x != feetPosition.x || previousFeet.z != feetPosition.z)
           && checkGroundState(level, Vector3f(previousFeet.x, feetPosition.y, previousFeet.z), actor);
}

bool MovementHandler::checkLoadedGroundState(Level &level, const Vector3f &feetPosition, const Actor *actor) {
    const auto *player = dynamic_cast<const ServerPlayer *>(actor);
    const float halfWidth = player == nullptr ? PLAYER_HALF_WIDTH : player->getBodyWidth() * 0.5f;
    return columnsResident(level, feetPosition, halfWidth) && checkGroundState(level, feetPosition, actor);
}

void MovementHandler::trackFall(ServerPlayer &player, bool wasOnGround, float climbed) {
    if (player.isOnGround() || player.isFlying() || player.isRiding() || player.hasEffect(MobEffectId::SlowFalling)) {
        player.resetFallDistance();
        return;
    }

    // no simulated velocity: the motion is the client's own delta; it can't clear a fall
    if (wasOnGround || climbed > 0.0f || (player.hasSimulatedVelocity() && player.getMotion().y > 0.0f))
        player.resetFallDistance();

    const float y = player.getPosition().y;
    if (y > player.getHighestPosition())
        player.setHighestPosition(y);

    player.updateFallDistance();
}

void MovementHandler::handleMovement(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3f &feetPosition,
                                     const Vector3f &rotation) {
    if (player.isRiding()) {
        player.setRotation(rotation);
        Actor *vehicle = RideSystem::resolve(owner, player.getVehicleId());
        if (vehicle != nullptr)
            RideSystem::syncPassengerPositions(owner, *vehicle);
        return;
    }

    const Vector3f previous = player.getPosition();
    player.setRotation(rotation);
    const float requestedX = feetPosition.x - previous.x;
    const float requestedY = feetPosition.y - previous.y;
    const float requestedZ = feetPosition.z - previous.z;

    player.setPosition(feetPosition);

    Level &level = owner.getLevelFor(player);
    // an unloaded column is unknown, not air: the probes below would generate it on the tick thread
    if (!columnsResident(level, feetPosition, player.getBodyWidth() * 0.5f))
        return;

    const bool wasOnGround = player.isOnGround();
    // keep the collision result: a proximity probe can report ground mid-jump or above shallow water
    const bool onGround = player.hasSimulatedGround() ? player.isSimulatedOnGround()
                                                      : checkGroundState(level, previous, feetPosition, &player);
    player.setOnGround(onGround);

    const LiquidContact water = liquidContact(level, player, feetPosition);
    if (!player.wasRecentlyTeleported()) {
        const ExhaustionComponent &costs = player.getExhaustionCosts();
        const float distance = std::sqrt(requestedX * requestedX + requestedY * requestedY + requestedZ * requestedZ);
        const float horizontalDistance = std::sqrt(requestedX * requestedX + requestedZ * requestedZ);
        if (water.eyeInWater)
            player.exhaust(distance * costs.mSwim);
        else if (water.feetInWater)
            player.exhaust(horizontalDistance * costs.mSwim);
        else if (onGround)
            player.exhaust(horizontalDistance
                           * (player.getFlags().get(ActorFlag::Sprinting) ? costs.mSprint : costs.mWalk));
    }

    if (onGround)
        freezeWaterUnderfoot(owner, level, player, feetPosition);

    // one move can go from the air to the bottom of shallow water: the water breaks the fall before the landing
    if (water.water || water.bubble)
        player.resetFallDistance();

    if (onGround) {
        BlockState support;
        const bool hasSupport = findSupportBlock(BlockView(level, player), feetPosition, player.getBodyWidth() * 0.5f,
                                                 support);
        const Block supportBlock = hasSupport ? Block(support) : Block();

        if (!wasOnGround) {
            const bool landedOnSpecialBlock = hasSupport
                                              && applyLandingBehavior(owner, player, supportBlock,
                                                                      std::min(0.0f, requestedY));
            if (!landedOnSpecialBlock)
                owner._handleFallDamage(player, hasSupport ? &supportBlock : nullptr);

            BlockContactSystem::land(owner, player, player.getFallDistance());
        }

        player.resetFallDistance();
    } else {
        trackFall(player, wasOnGround, requestedY);
    }

    // a teleport is no step: the tracking starts again from where it lands
    if (player.wasRecentlyTeleported())
        player.getMovementTracking().mLast = feetPosition;
    else
        MovementGameEvents::track(owner, player);
}

bool MovementHandler::tickFluidEffects(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!player.isSpawned() || player.isDead())
        return false;

    const LiquidContact contact = liquidContact(owner.getLevelFor(player), player, player.getPosition());
    const FireContact fireContact = FireBlocksFetch::at(owner.getLevelFor(player), player.getPosition());
    LiquidSplashSystem::tick(owner, player, contact, player.getBodyHeight());
    WaterMoveSystem::tick(player, contact);
    LavaResetFallDistanceSystem::tick(player, contact);

    const bool creative = player.isCreative();
    const bool fireResistance = player.hasEffect(MobEffectId::FireResistance);
    if (contact.lava || fireContact.fire)
        ignitePlayer(owner, player, contact.lava ? contact.lavaBlock : fireContact.fireBlock);

    if (contact.lava && fireResistance)
        PlayerAchievements::award(owner, player, AchievementId::StayinFrosty);

    if (!creative && !fireResistance) {
        if (contact.lava)
            owner.hurtActor(player, 4.0f, "death.attack.lava", contact.lavaBlock);
        if (fireContact.fire)
            owner.hurtActor(player, fireContact.damage, "death.attack.onFire", fireContact.fireBlock);
    }

    tickBreathing(owner, player, contact.eyeInWater);
    return contact.water;
}

void MovementHandler::tickBreathing(ServerNetworkHandler &owner, ServerPlayer &player, bool eyeInWater) {
    const int32_t gameType = player.getGameType();
    const bool invulnerable = gameType == (int32_t) GameType::Creative || gameType == (int32_t) GameType::Spectator;

    bool breathing = !eyeInWater;
    const ItemStack &helmet = player.getInventory().getArmor(PlayerInventory::ARMOR_HEAD);
    const bool turtleHelmet = !helmet.isAir() && helmet.mDefinition != nullptr
                              && helmet.mDefinition->getIdentifier() == TURTLE_HELMET;

    // a turtle helmet out of water charges a 10 s timer: the player keeps breathing after diving in
    if (breathing && turtleHelmet) {
        player.setTurtleHelmetTicks(TURTLE_HELMET_TICKS);
    } else if (player.getTurtleHelmetTicks() > 0) {
        breathing = true;
        player.setTurtleHelmetTicks(player.getTurtleHelmetTicks() - 1);
    }

    if (invulnerable)
        breathing = true;

    const bool protectedFromWater = player.hasEffect(MobEffectId::WaterBreathing)
                                    || player.hasEffect(MobEffectId::ConduitPower);
    // on a nautilus the air of its rider stands still under water: neither spent nor refilled
    const bool holdsAir = !breathing && !protectedFromWater && mountHoldsAir(owner, player);
    if (holdsAir)
        breathing = true;

    const bool breathingChanged = player.getFlags().get(ActorFlag::Breathing) != breathing;
    player.getFlags().set(ActorFlag::Breathing, breathing);

    const int previousAir = player.getAirSupply();
    if (holdsAir) {
        if (breathingChanged)
            owner._sendEntityData(player);
        return;
    }

    if (!protectedFromWater && eyeInWater) {
        if (invulnerable) {
            player.resetAirSupply();
        } else if ((player.getTurtleHelmetTicks() == 0 || player.getTurtleHelmetTicks() == TURTLE_HELMET_TICKS)
                   && consumesAir(player)) {
            int air = player.getAirSupply() - 1;
            if (air <= DROWNING_AIR) {
                air = 0;
                owner.hurt(player, DROWNING_DAMAGE,
                           ActorDamageSource::environment("death.attack.drown", player.getName()));
            }
            player.setAirSupply(air);
        }
    } else if (player.getAirSupply() < ServerPlayer::MAX_AIR_SUPPLY) {
        player.setAirSupply(std::min(ServerPlayer::MAX_AIR_SUPPLY, player.getAirSupply() + AIR_REFILL_PER_TICK));
    }

    const bool airChanged = player.getAirSupply() != previousAir;
    if (breathingChanged || (airChanged && player.getClientFlags() != player.getFlags()))
        owner._sendEntityData(player, ServerNetworkHandler::OwnFlags::WhenChanged);
    else if (airChanged)
        sendAirSupply(owner, player);
}

bool MovementHandler::requestFlight(ServerNetworkHandler &owner, const NetworkIdentifier &id, ServerPlayer &player,
                                    bool flying, bool deferUntilInput) {
    if (flying != player.isFlying() && !player.canToggleFlight()) {
        if (flying && !player.hasFlightOverride())
            owner._disconnect(id, DisconnectReason::Kicked, player.localize("falcon.disconnect.flyingDisabled"));
        else
            owner._sendAbilities(player);
        return false;
    }

    // unticked AuthInput packets predate this un-timestamped ability request
    if (deferUntilInput
        && (player.getMovementInputs().pendingCount() != 0 || player.getMovementInputs().hasPendingFlightRequest())) {
        player.getMovementInputs().deferFlightRequest(flying);
        return true;
    }

    return setFlight(owner, player, flying, true);
}

bool MovementHandler::setFlight(ServerNetworkHandler &owner, ServerPlayer &player, bool flying, bool fromClient) {
    const bool ready = fromClient || player.getLoginState() >= ServerPlayer::LoginState::StartGameSent;
    const bool willFly = flying || player.isSpectator();
    BeforeEvents &before = owner.getEventBus().before();
    // starting flight requires leaving the swimming pose in the same transition
    if (willFly != player.isFlying()
        && (!allowPlayerState(before.mPlayerToggleFlight, player, willFly)
            || (willFly && player.getFlags().get(ActorFlag::Swimming)
                && !allowPlayerState(before.mPlayerToggleSwim, player, false))
            || (fromClient && !player.canToggleFlight()))) {
        if (ready)
            owner._sendAbilities(player);
        return false;
    }

    player.setFlying(flying);
    if (player.isFlying()) {
        player.setSimulatedSwimming(false);
        if (player.getFlags().get(ActorFlag::Swimming)) {
            player.getFlags().set(ActorFlag::Swimming, false);
            if (ready)
                owner._sendEntityData(player, ServerNetworkHandler::OwnFlags::WhenChanged);
        }
    }

    if (ready) {
        if (!player.isFlying())
            player.setOnGround(checkGroundState(owner.getLevelFor(player), player.getPosition(), &player));
        owner._sendAbilities(player);
    }
    return true;
}

// reads what the player pressed, never the resulting position: water, pistons and mobs move an idle player, and
// the client sends this packet every tick whether or not anything was pressed
static const char *inputModeName(int32_t mode) {
    switch ((PlayerInputMode) mode) {
        case PlayerInputMode::Mouse:
            return "KeyboardAndMouse";
        case PlayerInputMode::Touch:
            return "Touch";
        case PlayerInputMode::Gamepad:
            return "Gamepad";
        case PlayerInputMode::MotionController:
            return "MotionController";
        case PlayerInputMode::GamepadAndMouse:
            return "GamepadAndMouse";
        default:
            return nullptr;
    }
}

static void recordInput(ServerNetworkHandler &owner, ServerPlayer &player, const PlayerAuthInputPacket &packet) {
    ServerPlayer::InputState &state = player.getInputState();
    ScriptEngine &scripts = owner.getScriptEngine();

    const int32_t mode = (int32_t) packet.mInputMode;
    // an undefined device keeps the last one used
    if (inputModeName(mode) != nullptr && mode != state.mInputMode) {
        const char *previousMode = inputModeName(state.mInputMode);
        state.mInputMode = mode;
        if (previousMode != nullptr)
            scripts.onPlayerInputModeChange(player, previousMode, inputModeName(mode));
    }

    state.mTouchOnlyHotbar = packet.hasInputFlag((int32_t) PlayerAuthInputData::HotbarOnlyTouch);
    // read by scripts and plugins as a stick position
    state.mMoveX = std::isfinite(packet.mRawMoveVectorX) ? std::clamp(packet.mRawMoveVectorX, -1.0f, 1.0f) : 0.0f;
    state.mMoveY = std::isfinite(packet.mRawMoveVectorY) ? std::clamp(packet.mRawMoveVectorY, -1.0f, 1.0f) : 0.0f;
    state.mJumping = packet.hasInputFlag((int32_t) PlayerAuthInputData::Jumping);

    const bool jump = packet.hasInputFlag((int32_t) PlayerAuthInputData::JumpDown);
    const bool sneak = packet.hasInputFlag((int32_t) PlayerAuthInputData::SneakDown);
    const bool jumpChanged = jump != state.mJumpHeld;
    const bool sneakChanged = sneak != state.mSneakHeld;
    state.mJumpHeld = jump;
    state.mSneakHeld = sneak;
    if (jumpChanged)
        scripts.onPlayerButtonInput(player, "Jump", jump);
    if (sneakChanged)
        scripts.onPlayerButtonInput(player, "Sneak", sneak);
    // a swing at the air has its flag and one at an entity its attack; one at a block the player can't mine, as in
    // adventure, only its animation, sent before the input of the same tick
    const bool swungAtBlock = state.mAttackSwing && !state.mAttackSwingReported;
    state.mAttackSwing = false;
    state.mAttackSwingReported = false;
    if (packet.hasInputFlag((int32_t) PlayerAuthInputData::MissedSwing)
                ? allowPlayerState(owner.getEventBus().before().mPlayerMissSwing, player)
                : swungAtBlock)
        scripts.onPlayerSwingStart(player, "Attack");
}

static bool isActiveInput(ServerPlayer &player, const PlayerAuthInputPacket &packet) {
    const bool rotated = player.updateInputRotation(packet.mRotation);

    return rotated || packet.mMotionX != 0.0f || packet.mMotionY != 0.0f || packet.mRawMoveVectorX != 0.0f
           || packet.mRawMoveVectorY != 0.0f || packet.mHasItemUseTransaction || packet.mHasItemStackRequest
           || !packet.mPlayerActions.empty() || packet.hasInputFlag((int32_t) PlayerAuthInputData::JumpDown)
           || packet.hasInputFlag((int32_t) PlayerAuthInputData::SneakDown)
           || packet.hasInputFlag((int32_t) PlayerAuthInputData::MissedSwing)
           || packet.hasInputFlag((int32_t) PlayerAuthInputData::StartUsingItem);
}

void MovementHandler::handlePlayerAuthInput(ServerNetworkHandler &owner, const NetworkIdentifier &id,
                                            ServerPlayer &player, const PlayerAuthInputPacket &packet) {
    // LoadingScreenPlayerProtectionsSystem: no movement until loading completes
    if (!player.isSpawned())
        return;

    if (isActiveInput(player, packet))
        player.markActive(owner.getCurrentTick());

    // sprint resolved before replay: physics and advertised state agree; the client sprints from StartSprinting
    // to StopSprinting; the Sprinting bit can miss the tick after a start, and stays set when one tick starts+stops
    const bool wasSprinting = player.getFlags().get(ActorFlag::Sprinting);
    bool sprinting = wasSprinting
                     || packet.hasInputFlag((int32_t) PlayerAuthInputData::StartSprinting);

    if (packet.hasInputFlag((int32_t) PlayerAuthInputData::StopSprinting) || !player.canSprint())
        sprinting = false;
    BeforeEvents &before = owner.getEventBus().before();
    if (sprinting != wasSprinting && !allowPlayerState(before.mPlayerToggleSprint, player, sprinting))
        sprinting = wasSprinting && player.canSprint();

    const bool wasSneaking = player.getFlags().get(ActorFlag::Sneaking);
    const bool sneakPressed = packet.hasInputFlag((int32_t) PlayerAuthInputData::SneakDown)
                              || packet.hasInputFlag((int32_t) PlayerAuthInputData::StartSneaking);
    bool sneaking = packet.hasInputFlag((int32_t) PlayerAuthInputData::Sneaking) || sneakPressed;
    if (packet.hasInputFlag((int32_t) PlayerAuthInputData::StopSneaking))
        sneaking = false;
    const bool clientSneaking = sneaking;
    std::optional<PlayerAuthInputPacket> adjustedPose;
    // movement (2) or sneaking (5) locked
    const bool sneakLocked = sneaking && (player.isInputLocked(2) || player.isInputLocked(5));
    if (sneaking != wasSneaking
        && (sneakLocked || !allowPlayerState(before.mPlayerToggleSneak, player, sneaking, sneakPressed))) {
        adjustedPose = packet;
        std::erase_if(adjustedPose->mInputData, [](int32_t flag) {
            return flag == (int32_t) PlayerAuthInputData::Sneaking || flag == (int32_t) PlayerAuthInputData::SneakDown
                    || flag == (int32_t) PlayerAuthInputData::StartSneaking
                    || flag == (int32_t) PlayerAuthInputData::StopSneaking;
        });
        if (wasSneaking)
            adjustedPose->mInputData.push_back((int32_t) PlayerAuthInputData::SneakDown);
        sneaking = wasSneaking;
    }

    // wire positions are at eye height; the server works in feet positions
    Vector3f feetPosition(packet.mPosition.x, packet.mPosition.y - PLAYER_BASE_OFFSET, packet.mPosition.z);
    if (player.isAwaitingTeleport())
        feetPosition = player.getPosition();
    // the client places and breaks before it moves on the same tick: it already collides with a block it just put
    // down, and walks into the gap of one it just broke, so the replay must see the world after them
    // in packet order: a block broken in one hit sends its StartBreak and its destroy on the same input
    // a one-hit block goes in the item use transaction, but the client lists its abort and the next block's start
    // among the actions of the same input: validate the destroy while its break is still the current one
    const bool hasItemUse = packet.mHasItemUseTransaction
                            && (packet.mItemUseTransaction.mHand != HandSlot::OffHand
                                || InventoryHandler::hasOffhandParity(owner, player));
    bool transactionBreakPending = hasItemUse && packet.mItemUseTransaction.mActionType == 2;
    const Vector3i transactionBreakPosition = packet.mItemUseTransaction.mBlockPosition;
    const auto completeTransactionBreak = [&]() {
        if (!transactionBreakPending || !player.isBreakingBlock()
            || player.getBreakingBlockPosition() != transactionBreakPosition)
            return;
        transactionBreakPending = false;
        BlockActionHandler::completeBreakingBlock(owner, player, transactionBreakPosition);
    };
    const size_t actionCount = std::min(packet.mPlayerActions.size(), MAX_PLAYER_ACTIONS);
    for (size_t index = 0; index < actionCount; ++index) {
        const PlayerBlockActionData &action = packet.mPlayerActions[index];
        if (action.mAction == PlayerActionType::AbortBreak
            || ((action.mAction == PlayerActionType::StartBreak
                 || action.mAction == PlayerActionType::BlockContinueDestroy)
                && action.mBlockPosition != transactionBreakPosition))
            completeTransactionBreak();
        if (action.mAction == PlayerActionType::StartBreak
            || action.mAction == PlayerActionType::BlockContinueDestroy) {
            // the client keeps reporting the hit block; restarting on each repeat resets the progress. only a break
            // in progress on it counts: a ContinueBreak onto a new block marks it without starting a break there
            if (player.hasLastBlockAttacked() && player.getLastBlockAttacked() == action.mBlockPosition
                && player.isBreakingBlock() && player.getBreakingBlockPosition() == action.mBlockPosition)
                continue;

            BlockActionHandler::startBreakingBlock(owner, player, action.mBlockPosition, action.mFace);
            player.setLastBlockAttacked(action.mBlockPosition);
        } else if (action.mAction == PlayerActionType::ContinueBreak) {
            if (player.isBreakingBlock() && player.getBreakingBlockPosition() == action.mBlockPosition)
                player.setBreakingFace(action.mFace);

            player.setLastBlockAttacked(action.mBlockPosition);
        } else if (action.mAction == PlayerActionType::AbortBreak) {
            BlockActionHandler::stopBreakingBlock(owner, player);
            player.clearLastBlockAttacked();
        } else if (action.mAction == PlayerActionType::StopBreak) {
            // StopBreak arrives with the finishing destroy; only AbortBreak cancels: the break stays tracked until validated
            player.clearLastBlockAttacked();
        } else if (action.mAction == PlayerActionType::BlockPredictDestroy
                   || action.mAction == PlayerActionType::DimensionChangeRequestOrCreativeDestroyBlock) {
            BlockActionHandler::completeBreakingBlock(owner, player, action.mBlockPosition);
            player.clearLastBlockAttacked();
        } else if (action.mAction == PlayerActionType::StartItemUseOn) {
            // scripts read the block: one in reach and loaded, peeked so a far position loads nothing
            const Vector3i &position = action.mBlockPosition;
            if (BlockActionHandler::canInteractWithBlock(player, position)
                && owner.getLevelFor(player).peekBlockPtr(position.x, position.y, position.z) != nullptr)
                owner.getScriptEngine().onItemStartUseOn(player, position, action.mFace);
        } else if (action.mAction == PlayerActionType::StopItemUseOn) {
            const Vector3i &position = action.mBlockPosition;
            if (BlockActionHandler::canInteractWithBlock(player, position)
                && owner.getLevelFor(player).peekBlockPtr(position.x, position.y, position.z) != nullptr)
                owner.getScriptEngine().onItemStopUseOn(player, position);
        }
    }
    if (hasItemUse) {
        const ActiveHandScope hand(owner, player, packet.mItemUseTransaction.mHand);
        if (packet.mItemUseTransaction.mActionType == 0)
            BlockActionHandler::placeBlock(owner, player, packet.mItemUseTransaction);
        else if (transactionBreakPending)
            BlockActionHandler::completeBreakingBlock(owner, player, transactionBreakPosition);
    }

    PlayerMovementSimulator::apply(owner, id, player, adjustedPose ? *adjustedPose : packet, feetPosition, sprinting);

    // the client keeps its old travel for the input carrying a flight toggle: the new state applies from the next
    const bool stopFlying = packet.hasInputFlag((int32_t) PlayerAuthInputData::StopFlying);
    const bool startFlying = packet.hasInputFlag((int32_t) PlayerAuthInputData::StartFlying);
    if ((startFlying || stopFlying) && !requestFlight(owner, id, player, startFlying && !stopFlying))
        return;
    player.queueMove(feetPosition, packet.mRotation);
    if (!player.hasSimulatedVelocity())
        player.setMotion(packet.mDelta);
    if (player.isRiding()) {
        RideControlSystem::receiveInput(owner, player, packet);
        BoatActor::followController(owner, player, feetPosition, packet);
        MinecartActor::readRider(owner, player, packet);
    }

    if (player.isSpawned()) {
        const int32_t chunkX = (int32_t) std::floor(feetPosition.x) >> 4;
        const int32_t chunkZ = (int32_t) std::floor(feetPosition.z) >> 4;

        if (!player.hasChunkPosition() || chunkX != player.getLastChunkX() || chunkZ != player.getLastChunkZ())
            owner._sendChunks(player);
    }

    ActorFlags &flags = player.getFlags();
    const ActorFlags previous = flags;

    flags.set(ActorFlag::Sprinting, sprinting);

    if (!adjustedPose && player.hasSimulatedVelocity())
        sneaking = player.isSimulatedSneaking();
    flags.set(ActorFlag::Sneaking, sneaking);

    const bool wasSwimming = previous.get(ActorFlag::Swimming);
    bool swimming = false;
    if (!player.isFlying()) {
        swimming = player.hasSimulatedVelocity()
                ? player.isSimulatedSwimming()
                : (wasSwimming || packet.hasInputFlag((int32_t) PlayerAuthInputData::StartSwimming))
                  && !packet.hasInputFlag((int32_t) PlayerAuthInputData::StopSwimming);
        if (swimming != wasSwimming && !allowPlayerState(before.mPlayerToggleSwim, player, swimming))
            swimming = wasSwimming;
    }
    swimming = swimming && !player.isFlying();
    player.setSimulatedSwimming(swimming);
    player.getFlags().set(ActorFlag::Swimming, swimming);

    // the client sets StartGliding itself; no elytra, no gliding; the flag also disables crits and lunges,
    // and changes the liquid probe
    if (packet.hasInputFlag((int32_t) PlayerAuthInputData::StartGliding) && ElytraItem::isWearingElytra(player))
        player.getFlags().set(ActorFlag::Gliding, true);
    if (packet.hasInputFlag((int32_t) PlayerAuthInputData::StopGliding))
        player.getFlags().set(ActorFlag::Gliding, false);

    const bool wasGliding = previous.get(ActorFlag::Gliding);
    const bool gliding = player.getFlags().get(ActorFlag::Gliding);
    if (gliding != wasGliding && !allowPlayerState(before.mPlayerToggleGlide, player, gliding))
        player.getFlags().set(ActorFlag::Gliding, wasGliding);

    // read again: a toggle handler can move the player to another world, which moves its flags
    ActorFlags &current = player.getFlags();
    const bool emoting = packet.hasInputFlag((int32_t) PlayerAuthInputData::Emoting);
    current.set(ActorFlag::Emoting, emoting);

    if (player.hasSimulatedVelocity()) {
        current.set(ActorFlag::Crawling, player.isSimulatedCrawling());
    } else {
        if (packet.hasInputFlag((int32_t) PlayerAuthInputData::StartCrawling))
            current.set(ActorFlag::Crawling, true);
        if (packet.hasInputFlag((int32_t) PlayerAuthInputData::StopCrawling))
            current.set(ActorFlag::Crawling, false);
    }

    const bool flagsChanged = current.getLowBits() != previous.getLowBits()
                              || current.getHighBits() != previous.getHighBits();
    // the client made these changes itself: only the ones refused here are sent back to it
    player.setClientFlag(ActorFlag::Sneaking, clientSneaking);
    player.setClientFlag(ActorFlag::Emoting, emoting);
    for (const auto &[flag, start, stop]:
         {std::tuple{ActorFlag::Sprinting, PlayerAuthInputData::StartSprinting, PlayerAuthInputData::StopSprinting},
          std::tuple{ActorFlag::Swimming, PlayerAuthInputData::StartSwimming, PlayerAuthInputData::StopSwimming},
          std::tuple{ActorFlag::Gliding, PlayerAuthInputData::StartGliding, PlayerAuthInputData::StopGliding},
          std::tuple{ActorFlag::Crawling, PlayerAuthInputData::StartCrawling, PlayerAuthInputData::StopCrawling}}) {
        if (packet.hasInputFlag((int32_t) start))
            player.setClientFlag(flag, true);
        if (packet.hasInputFlag((int32_t) stop))
            player.setClientFlag(flag, false);
    }

    if (sneaking != previous.get(ActorFlag::Sneaking))
        owner.getScriptEngine().onEntitySneak(player, sneaking);
    recordInput(owner, player, packet);
    if (sprinting != previous.get(ActorFlag::Sprinting)) {
        // sprint changes the movement attribute too; client-requested: no validation reset
        owner._sendAttributes(player, false);
    }
    EventSignal<PlayerJumpAfterEvent> &jump = owner.getEventBus().after().mPlayerJump;
    if (packet.hasInputFlag((int32_t) PlayerAuthInputData::StartJumping) && jump.hasSubscribers()) {
        PlayerJumpAfterEvent event(player);
        jump.emit(event);
    }

    bool startsSpin = packet.hasInputFlag((int32_t) PlayerAuthInputData::StartSpinAttack);
    bool startsUsingItem = packet.hasInputFlag((int32_t) PlayerAuthInputData::StartUsingItem);
    for (size_t index = 0; index < actionCount; ++index) {
        const PlayerBlockActionData &action = packet.mPlayerActions[index];
        if (action.mAction == PlayerActionType::Jump) {
            if (!liquidContact(owner.getLevelFor(player), player, player.getPosition()).eyeInWater)
                player.exhaust(player.getFlags().get(ActorFlag::Sprinting) ? player.getExhaustionCosts().mSprintJump
                                                                           : player.getExhaustionCosts().mJump);
        } else if (action.mAction == PlayerActionType::StartSpinAttack) {
            startsSpin = true;
        } else if (action.mAction == PlayerActionType::StartUsingItem) {
            startsUsingItem = true;
        }
    }

    if (startsUsingItem) {
        // the client starts again once its last use is over, even if the ticks counted here are still short
        owner._finishItemUse(player);
        player.clearAwaitingConsumableRelease();
    }
    // A held use can carry another start flag. The transaction still identifies it as a repeat.
    const bool repeat = packet.mHasItemUseTransaction
                        && packet.mItemUseTransaction.mTriggerType == ItemUseTriggerType::SimulationTick;
    if (packet.mHasItemUseTransaction && packet.mItemUseTransaction.mActionType == 1) {
        if (hasItemUse) {
            const ActiveHandScope hand(owner, player, packet.mItemUseTransaction.mHand);
            owner._useHeldItem(player, repeat);
        }
    } else if (startsUsingItem) {
        // the flag alone is no click: the click it belongs to came in its own packet, and a second one would reel the
        // line just cast or throw another snowball
        InventoryHandler::startRiptideUse(owner, player);
    }
    if (startsSpin)
        InventoryHandler::releaseRiptide(owner, player);
    if (hasItemUse && packet.mItemUseTransaction.mActionType == 3) {
        const ActiveHandScope hand(owner, player, packet.mItemUseTransaction.mHand);
        InventoryHandler::useItemAsAttack(owner, player);
    }
    // the input starting a use also stops the sprint: flags sent before the use clear UsingItem and the client
    // drops the use it just began
    if (flagsChanged || player.getClientFlags().get(ActorFlag::Swimming) != player.getFlags().get(ActorFlag::Swimming))
        owner._sendEntityData(player, ServerNetworkHandler::OwnFlags::WhenChanged);

    // the input flag and the player action carry the same key press: one swap per input
    bool swapOffhand = packet.hasInputFlag((int32_t) PlayerAuthInputData::SwapOffhand);
    for (const PlayerBlockActionData &action: packet.mPlayerActions)
        swapOffhand = swapOffhand || action.mAction == PlayerActionType::SwapOffhand;
    if (swapOffhand)
        InventoryHandler::swapOffhand(owner, player);

    (void) id;
}
