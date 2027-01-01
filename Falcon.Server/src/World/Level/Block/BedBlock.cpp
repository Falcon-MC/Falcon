#include "World/Level/Block/BedBlock.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockQuery.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/LavaBlock.h"
#include "World/Level/Block/MagmaBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Explosion.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/Block/BlockNames.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Core/Event/EventBus.h"
#include "Server/PlayerAccess.h"

namespace {
    const char *HEAD_PIECE_BIT = "head_piece_bit";
    const char *OCCUPIED_BIT = "occupied_bit";
    const char *DIRECTION = "direction";
    const char *CARDINAL_DIRECTION = "cardinal_direction";
    const double BED_EXPLOSION_SIZE = 5.0;

    struct StandUpOffset {
        int32_t mX;
        int32_t mY;
        int32_t mZ;
    };

    const StandUpOffset STAND_UP_OFFSETS[12] = {{1, 0, 0},  {1, 0, 1},   {1, 0, 2},  {0, 0, 2},  {-1, 0, 2}, {-1, 0, 1},
                                                {-1, 0, 0}, {-1, 0, -1}, {0, 0, -1}, {1, 0, -1}, {0, 1, 0},  {0, 1, 1}};

    // taken when the sleeper lay down from the other side
    const StandUpOffset MIRRORED_STAND_UP_OFFSETS[12] = {{-1, 0, 0}, {-1, 0, 1},  {-1, 0, 2}, {0, 0, 2},
                                                         {1, 0, 2},  {1, 0, 1},   {1, 0, 0},  {1, 0, -1},
                                                         {0, 0, -1}, {-1, 0, -1}, {0, 1, 0},  {0, 1, 1}};

    // indexed by the direction state
    const int STAND_UP_ROTATIONS[4] = {2, 3, 0, 1};

    // the direction state the face was read from
    int directionIndex(int face) {
        switch (face) {
            case RedstoneFace::WEST:
                return 1;
            case RedstoneFace::NORTH:
                return 2;
            case RedstoneFace::EAST:
                return 3;
            default:
                return 0;
        }
    }

    // the magma flag, the lava material (type 6) and the wither rose
    bool isUnsafeToStandOn(const BlockState &state) {
        return VanillaBlocks::getAs<MagmaBlock>(state.mName) != nullptr || LavaBlock::matches(state.mName)
               || state.mName == BlockNames::WITHER_ROSE;
    }

    bool isHeadPiece(const BlockState &state) {
        return state.mStates.getByte(HEAD_PIECE_BIT, 0) != 0;
    }

    bool isInsideAccessArea(const Vector3f &position, const Vector3i &head, const Vector3i &footOffset) {
        float minX = (float) head.x - 2.0f;
        float maxX = (float) head.x + 3.0f;
        float minZ = (float) head.z - 2.0f;
        float maxZ = (float) head.z + 3.0f;

        if (footOffset.x < 0)
            minX += (float) footOffset.x;
        else
            maxX += (float) footOffset.x;

        if (footOffset.z < 0)
            minZ += (float) footOffset.z;
        else
            maxZ += (float) footOffset.z;

        return position.x > minX && position.x < maxX && position.y > (float) head.y - 5.5f
               && position.y < (float) head.y + 2.5f && position.z > minZ && position.z < maxZ;
    }

    bool isMonsterNearby(ServerNetworkHandler &owner, Level &level, const Vector3i &head, const Vector3i &footOffset) {
        const AxisAlignedBB area = AxisAlignedBB((float) head.x - 8.0f, (float) head.y - 6.5f, (float) head.z - 8.0f,
                                                 (float) head.x + 9.0f, (float) head.y + 5.5f, (float) head.z + 9.0f)
                                           .addCoord((float) footOffset.x, 0.0f, (float) footOffset.z);

        for (const auto &entry: owner.getActorMap()) {
            const MobActor *actor = dynamic_cast<const MobActor *>(entry.second.get());
            if (actor == nullptr || !actor->isAlive() || !actor->preventsSleep() || !actor->isIn(level))
                continue;

            const Vector3f position = actor->getPosition();
            const ActorSize size = actor->getSize();
            const float halfWidth = size.mWidth * 0.5f;
            const AxisAlignedBB box(position.x - halfWidth, position.y, position.z - halfWidth, position.x + halfWidth,
                                    position.y + size.mHeight, position.z + halfWidth);
            if (box.intersectsWith(area))
                return true;
        }

        return false;
    }
}

bool BedBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:bed" || BlockIdentifier::endsWith(identifier, "_bed");
}

int BedBlock::headFace(const BlockState &state) {
    if (state.mStates.contains(CARDINAL_DIRECTION))
        return PlacementOrientation::faceFromName(state.mStates.getString(CARDINAL_DIRECTION, "south"));

    switch (state.mStates.getInt(DIRECTION, 0)) {
        case 1:
            return RedstoneFace::WEST;
        case 2:
            return RedstoneFace::NORTH;
        case 3:
            return RedstoneFace::EAST;
        default:
            return RedstoneFace::SOUTH;
    }
}

bool BedBlock::findHead(Level &level, const Vector3i &position, const BlockState &state, Vector3i &head) {
    if (isHeadPiece(state)) {
        head = position;
        return true;
    }

    head = RedstoneFace::relative(position, headFace(state));
    const BlockState headState = level.getBlockState(head.x, head.y, head.z);
    return headState.mName == state.mName && isHeadPiece(headState) && headFace(headState) == headFace(state);
}

bool BedBlock::isValidAt(Level &level, const Vector3i &head) {
    const BlockState headState = level.getBlockState(head.x, head.y, head.z);
    if (!matches(headState.mName) || !isHeadPiece(headState))
        return false;

    const Vector3i foot = RedstoneFace::relative(head, RedstoneFace::opposite(headFace(headState)));
    const BlockState footState = level.getBlockState(foot.x, foot.y, foot.z);
    return footState.mName == headState.mName && !isHeadPiece(footState) && headFace(footState) == headFace(headState);
}

void BedBlock::setOccupied(ServerNetworkHandler &owner, Level &level, const Vector3i &head, bool occupied) {
    const BlockState headState = level.getBlockState(head.x, head.y, head.z);
    if (!matches(headState.mName))
        return;

    const Vector3i foot = RedstoneFace::relative(head, RedstoneFace::opposite(headFace(headState)));
    const Vector3i parts[2] = {head, foot};

    for (const Vector3i &part: parts) {
        const BlockState partState = level.getBlockState(part.x, part.y, part.z);
        if (partState.mName != headState.mName || !partState.mStates.contains(OCCUPIED_BIT))
            continue;

        Tag states = partState.mStates;
        states.putByte(OCCUPIED_BIT, occupied ? 1 : 0);
        const BlockState updated(partState.mName, states);
        level.setBlockState(part.x, part.y, part.z, updated);
        BlockActionHandler::broadcastBlockUpdate(owner, level, part, updated);
    }
}

void BedBlock::breakStrawBed(ServerNetworkHandler &owner, Level &level, const Vector3i &head, ServerPlayer &sleeper) {
    const BlockState state = level.getBlockState(head.x, head.y, head.z);
    if (state.mName != BlockNames::STRAW_BED || level.isSpawnProtected(head, state))
        return;

    const Vector3f corner((float) head.x, (float) head.y, (float) head.z);
    owner.broadcastLevelEvent(level, LevelEventPacket::Event::ParticleDestroyNoSound, corner,
                              BlockStateHasher::hash(state.mName, state.mStates));
    const std::vector<Vector3i> others = otherPiece(level, head, state);
    level.setBlock(head, BlockState(BlockNames::AIR), true);
    for (const Vector3i &other: others)
        level.setBlock(other, BlockState(BlockNames::AIR), true);
    level.postGameEvent(GameEvents::BLOCK_DESTROY, corner, &sleeper, &state);
    owner.playLevelSound(level, "straw_bed.break_leave", corner);
}

bool BedBlock::use(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                   const BlockState &state) {
    Level &level = owner.getLevelFor(player);
    if (!PlayerAccess::ignoresSpawnProtection(owner, player) && level.isSpawnProtected(position, state))
        return true;
    const bool shouldExplode = player.getDimension() != DimensionType::Overworld;
    const bool willExplode = shouldExplode && level.getGameRules().getBool("respawnblocksexplode");

    Vector3i head;
    const bool valid = findHead(level, position, state, head);
    if (!valid) {
        if (!willExplode)
            player.sendTranslation("§7%tile.bed.notValid", {});

        if (!shouldExplode)
            return true;
    }

    if (shouldExplode) {
        if (!willExplode)
            return true;

        BlockExplodeBeforeEvent event(level, position, &player, BED_EXPLOSION_SIZE, true, 1.0 / 3.0);
        owner.getEventBus().before().mBlockExplode.emit(event);
        if (event.isCancelled())
            return true;

        level.setBlockState(position.x, position.y, position.z, BlockState(BlockNames::AIR));
        BlockActionHandler::broadcastBlockUpdate(owner, level, position,
                                                 level.getBlockState(position.x, position.y, position.z));
        breakOtherHalf(owner, level, position, state);

        Explosion explosion(owner, level, Vector3f((float) position.x, (float) position.y, (float) position.z),
                            event.mRadius, nullptr, false);
        explosion.setFireChance(event.mFireChance);
        if (event.mBreaksBlocks)
            explosion.explode();
        else
            explosion.explodeWithoutBlocks();
        return true;
    }

    const BlockState overlay = level.getBlockStateAtLayer(position.x, position.y, position.z, 1);
    if (LiquidView(overlay).isWater())
        return true;

    const Vector3i footOffset = RedstoneFace::offset(RedstoneFace::opposite(headFace(state)));
    if (!isInsideAccessArea(player.getPosition(), head, footOffset)) {
        player.sendTranslation("§7%tile.bed.tooFar", {});
        return true;
    }

    const bool sameSpawn = player.hasSpawnPoint() && player.hasSpawnBlock() && player.getSpawnPoint() == head
                           && player.getSpawnDimension() == player.getDimension()
                           && player.getSpawnWorld() == level.getName();
    player.setSpawnPoint(head, player.getSpawnStandPositionHere(), player.getDimension(), level.getName());
    if (!sameSpawn)
        player.sendTranslation("§7%tile.bed.respawnSet", {});

    // refused while the dimension has a day (vfunc 8) and its sky darkening stays under 4
    if (level.getSkyLightSubtracted() < MIN_SLEEP_SKY_DARKEN) {
        player.sendTranslation("§7%tile.bed.noSleep", {});
        return true;
    }

    if (!player.isCreative() && isMonsterNearby(owner, level, head, footOffset)) {
        player.sendTranslation("§7%tile.bed.notSafe", {});
        return true;
    }

    // every client writes a chat line when someone lies down: a bed used over and over would flood them all
    if (player.isSleeping() || owner.getCurrentTick() < player.getNextSleepTick())
        return true;

    EventSignal<PlayerBedEnterBeforeEvent> &bedEnter = owner.getEventBus().before().mPlayerBedEnter;
    if (bedEnter.hasSubscribers()) {
        PlayerBedEnterBeforeEvent event(player, head);
        bedEnter.emit(event);
        if (event.isCancelled())
            return true;
    }

    // kept as the actor's position, at the eyes, only once the player lies down
    const Vector3f previousEnterPosition = player.getBedEnterPosition();
    const Vector3f feet = player.getPosition();
    player.setBedEnterPosition(Vector3f(feet.x, feet.y + MovementPhysics::PLAYER_EYE_HEIGHT, feet.z));
    if (!owner.sleepOn(player, head)) {
        player.setBedEnterPosition(previousEnterPosition);
        player.sendTranslation("§7%tile.bed.occupied", {});
    }

    return true;
}

bool BedBlock::findStandUpPosition(Level &level, const Vector3i &bed, const Vector3f &previous, Vector3i &standUp) {
    const BlockState bedState = level.getBlockState(bed.x, bed.y, bed.z);
    if (!matches(bedState.mName))
        return false;

    Vector3i head = bed;
    if (!findHead(level, bed, bedState, head))
        head = bed;

    const int direction = directionIndex(headFace(level.getBlockState(head.x, head.y, head.z)));
    const int rotation = STAND_UP_ROTATIONS[direction];
    const float centerX = (float) head.x + 0.5f;
    const float centerZ = (float) head.z + 0.5f;
    bool mirrored = false;
    switch (direction) {
        case 0:
            mirrored = previous.x > centerX;
            break;
        case 1:
            mirrored = previous.z > centerZ;
            break;
        case 2:
            mirrored = previous.x < centerX;
            break;
        default:
            mirrored = previous.z < centerZ;
            break;
    }
    const StandUpOffset *offsets = mirrored ? MIRRORED_STAND_UP_OFFSETS : STAND_UP_OFFSETS;

    bool hasFallback = false;
    Vector3i fallback;
    for (int i = 0; i < 12; ++i) {
        const int32_t a = offsets[i].mX;
        const int32_t b = offsets[i].mZ;
        int32_t dx = a;
        int32_t dz = b;
        switch (rotation) {
            case 1:
                dx = -b;
                dz = a;
                break;
            case 2:
                dx = -a;
                dz = -b;
                break;
            case 3:
                dx = b;
                dz = -a;
                break;
            default:
                break;
        }
        const Vector3i candidate(head.x + dx, head.y + offsets[i].mY, head.z + dz);
        const Vector3i below(candidate.x, candidate.y - 1, candidate.z);

        const BlockState belowState = level.getBlockState(below.x, below.y, below.z);
        const AxisAlignedBB floor = BlockShape::getRelativeShape(belowState);
        if (!(floor.mMinX < floor.mMaxX && floor.mMinY < floor.mMaxY && floor.mMinZ < floor.mMaxZ))
            continue;

        const BlockState candidateState = level.getBlockState(candidate.x, candidate.y, candidate.z);
        const bool candidateIsBed = matches(candidateState.mName);
        // BlockSource vfunc 432
        if (!candidateIsBed
            && (BlockSupport::isSolid(candidateState) || candidateState.mName == BlockNames::END_PORTAL
                || candidateState.mName == BlockNames::END_PORTAL_FRAME))
            continue;

        if (!BlockQuery::isAirAt(level, Vector3i(candidate.x, candidate.y + 1, candidate.z)))
            continue;
        if (candidateIsBed && !BlockQuery::isAirAt(level, Vector3i(candidate.x, candidate.y + 2, candidate.z)))
            continue;

        if (!isUnsafeToStandOn(candidateState) && !isUnsafeToStandOn(belowState)) {
            standUp = candidate;
            return true;
        }
        if (!hasFallback) {
            hasFallback = true;
            fallback = candidate;
        }
    }

    if (hasFallback)
        standUp = fallback;
    return hasFallback;
}

std::vector<Vector3i> BedBlock::otherPiece(Level &level, const Vector3i &position, const BlockState &state) {
    const int face = headFace(state);
    const Vector3i other = isHeadPiece(state) ? RedstoneFace::relative(position, RedstoneFace::opposite(face))
                                              : RedstoneFace::relative(position, face);

    const BlockState otherState = level.getBlockState(other.x, other.y, other.z);
    if (otherState.mName != state.mName || isHeadPiece(otherState) == isHeadPiece(state)
        || headFace(otherState) != headFace(state))
        return {};

    return {other};
}

void BedBlock::breakOtherHalf(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state) {
    const int face = headFace(state);
    const Vector3i head = isHeadPiece(state) ? position : RedstoneFace::relative(position, face);
    owner.wakeSleepersAt(head);

    for (const Vector3i &other: otherPiece(level, position, state)) {
        const BlockState air("minecraft:air");
        level.setBlockState(other.x, other.y, other.z, air);
        BlockActionHandler::broadcastBlockUpdate(owner, level, other, level.getBlockState(other.x, other.y, other.z));
    }
}
