#include "World/Actor/AI/Navigation/NodeEvaluator.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Neutral/BeeActor.h"
#include "World/Actor/Mob/Neutral/IronGolemActor.h"
#include "World/Actor/Mob/Passive/AllayActor.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockPathTraits.h"
#include "World/Level/Block/BlockPlacementFilter.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>

using namespace BlockPathTraits;

namespace {
    // what the mob adds to the traits of a block
    const uint32_t AVOIDED = 1u << 30;
    const uint32_t BREAKABLE = 1u << 31;
    // the block or a liquid in its second layer
    const uint32_t WATERY = 1u << 29;

    const float HALF_BLOCK = 0.5f;
    // blocks a hair short of a full height count as full ones
    const float FULL_HEIGHT = 0.9999999f;
    const float MIN_STEP = 1.2f;
    const float FLOOR_ROUNDING = 1.0e-4f;

    const int32_t SIDE_COUNT = 4;
    const Vector3i SIDES[] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
    const int32_t FACE_COUNT = 6;
    const Vector3i FACES[] = {{0, 1, 0}, {0, -1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};

    int64_t packPosition(int32_t x, int32_t y, int32_t z) {
        return ((int64_t) (x & 0x3FFFFFF) << 38) | ((int64_t) (z & 0x3FFFFFF) << 12) | (int64_t) (y & 0xFFF);
    }

    uint32_t hashPosition(int64_t key) {
        uint64_t value = (uint64_t) key * 0x9E3779B97F4A7C15ull;
        return (uint32_t) (value >> 32);
    }

    int32_t floored(float value) {
        return (int32_t) std::floor(value);
    }

    Vector3i plus(const Vector3i &left, const Vector3i &right) {
        return Vector3i(left.x + right.x, left.y + right.y, left.z + right.z);
    }

    bool isPartial(const AxisAlignedBB &shape) {
        return !shape.isEmpty() && shape.mMaxY - shape.mMinY < FULL_HEIGHT;
    }

    float squaredDistance(const Vector3f &left, const Vector3f &right) {
        const float dx = left.x - right.x;
        const float dy = left.y - right.y;
        const float dz = left.z - right.z;
        return dx * dx + dy * dy + dz * dz;
    }
}

NodeEvaluator::NodeEvaluator() : mBlocks(CACHE_CAPACITY) {}

void NodeEvaluator::prepare(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                            const PathOptions &options) {
    mLevel = &level;
    mChunk = nullptr;
    mDryLayer = nullptr;
    mStateShapes.clear();
    mActor = &actor;
    mOptions = &options;
    mPosition = actor.getPosition();
    const float radius = size.mWidth * HALF_BLOCK;
    mBox = AxisAlignedBB(mPosition.x - radius, mPosition.y, mPosition.z - radius, mPosition.x + radius,
                         mPosition.y + size.mHeight, mPosition.z + radius);
    mHeight = size.mHeight;
    mAcross = floored(size.mWidth + 1.0f);
    mUp = floored(size.mHeight + 1.0f);
    mReach = (int32_t) std::ceil(size.mWidth);
    mMinY = level.getMinY();
    mInWater = LiquidBlocksFetch::at(level, mPosition).water;
    mAvoidsWater = options.mAvoidWater;
    mBreaksBlocks = !options.mBreakableBlocks.empty() && level.getGameRules().getBool("mobgriefing");

    const auto *mob = dynamic_cast<const MobActor *>(&actor);
    mFireImmune = actor.isFireImmune();
    // the undead and iron golems go through fire after a target
    mCrossesFire = mFireImmune
                   || (mob != nullptr && mob->hasTarget()
                       && (mob->isUndead() || dynamic_cast<const IronGolemActor *>(mob) != nullptr));
    mMaxStep = mob == nullptr ? MIN_STEP : std::max(MIN_STEP, mob->getPhysics().mStepHeight);
    mSqueezesOut = dynamic_cast<const BeeActor *>(&actor) != nullptr
                   || dynamic_cast<const AllayActor *>(&actor) != nullptr;

    // a mob kept to its home only searches past the radius for a target that brings it closer
    mHome.reset();
    if (mob != nullptr && options.mHomeRadius >= 0.0f && mob->hasHome()) {
        const Vector3f &home = mob->getHomePosition();
        const Vector3i block(floored(home.x), floored(home.y), floored(home.z));
        const Vector3f middle((float) block.x + HALF_BLOCK, (float) block.y, (float) block.z + HALF_BLOCK);
        if (squaredDistance(middle, target) > squaredDistance(middle, mPosition)) {
            mHome = block;
            mHomeRadiusSquared = options.mHomeRadius * options.mHomeRadius;
        }
    }

    ++mStamp;
    mCached = 0;
    if (mStamp == 0) {
        for (CachedBlock &block: mBlocks)
            block.mStamp = 0;
        mStamp = 1;
    }
    mStandsOnHot = (_traits(Vector3i(floored(mPosition.x), floored(mPosition.y - FLOOR_ROUNDING),
                                     floored(mPosition.z)))
                    & HOT) != 0;
}

NodeEvaluator::CachedBlock &NodeEvaluator::_block(int32_t x, int32_t y, int32_t z) {
    const int64_t key = packPosition(x, y, z);
    // a search wider than the cache starts it over: probes stay short
    if (mCached >= CACHE_LIMIT) {
        ++mStamp;
        mCached = 0;
    }

    uint32_t slot = hashPosition(key) & (CACHE_CAPACITY - 1);
    while (mBlocks[slot].mStamp == mStamp) {
        if (mBlocks[slot].mKey == key)
            return mBlocks[slot];
        slot = (slot + 1) & (CACHE_CAPACITY - 1);
    }

    CachedBlock &block = mBlocks[slot];
    block.mKey = key;
    block.mStamp = mStamp;
    // an unloaded block is air, as in the game
    block.mState = _stateAt(x, y, z, 0);
    block.mTraits = block.mState == nullptr ? AIR | PATHABLE : _classify(*block.mState, x, y, z);
    block.mShape = AxisAlignedBB();
    block.mHasShape = (block.mTraits & AIR) != 0;
    block.mHasSpan = false;
    block.mNearHarm[0] = block.mNearHarm[1] = -1;
    ++mCached;
    return block;
}

const BlockState *NodeEvaluator::_stateAt(int32_t x, int32_t y, int32_t z, int layer) {
    if (y < LevelChunk::MIN_Y || y > LevelChunk::MAX_Y)
        return nullptr;

    if (mChunk == nullptr || mChunkX != (x >> 4) || mChunkZ != (z >> 4)) {
        mChunkX = x >> 4;
        mChunkZ = z >> 4;
        mChunk = mLevel->peekChunkPtr(mChunkX, mChunkZ);
    }
    return mChunk == nullptr ? nullptr : &mChunk->getBlock(x & 15, y, z & 15, layer);
}

uint32_t NodeEvaluator::_classify(const BlockState &state, int32_t x, int32_t y, int32_t z) {
    uint32_t traits = BlockPathTraits::of(state);
    if ((traits & AIR) != 0)
        return traits;

    if ((traits & WATER) != 0) {
        traits |= WATERY;
    } else if (const BlockState *liquid = _stateAt(x, y, z, 1); liquid != nullptr && liquid != mDryLayer) {
        // nearly always the same interned air
        if (LiquidView(*liquid).isWater())
            traits |= WATERY;
        else
            mDryLayer = liquid;
    }

    for (const BlockPlacementFilter::Match &avoided: mOptions->mBlocksToAvoid) {
        if (BlockPlacementFilter::matches(avoided, state)) {
            traits |= AVOIDED;
            break;
        }
    }
    if (mBreaksBlocks && mOptions->mBreakableBlocks.count(state.mName) != 0)
        traits |= BREAKABLE;
    return traits;
}

const AxisAlignedBB &NodeEvaluator::_shapeOf(CachedBlock &block, int32_t x, int32_t y, int32_t z) {
    if (block.mHasShape)
        return block.mShape;

    block.mHasShape = true;
    if ((block.mTraits & DOOR) == 0) {
        // as BlockShape::getShapeAt
        const BlockState &state = *block.mState;
        const Block *kind = VanillaBlocks::fromState(state);
        AxisAlignedBB shape(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        if (kind != nullptr && kind->getCollisionShapeAt(state, Vector3i(x, y, z), nullptr, shape)) {
            block.mShape = shape.mMaxY <= shape.mMinY ? AxisAlignedBB()
                                                      : shape.offset((float) x, (float) y, (float) z);
            return block.mShape;
        }
        shape = _relativeShape(state);
        block.mShape = shape.isEmpty() ? shape : shape.offset((float) x, (float) y, (float) z);
        return block.mShape;
    }
    // where its panel stands takes both halves
    std::vector<AxisAlignedBB> panels;
    BlockShape::appendShapesAt(
            *block.mState, x, y, z, nullptr,
            [this](int32_t otherX, int32_t otherY, int32_t otherZ) {
                return mLevel->peekBlockPtr(otherX, otherY, otherZ);
            },
            panels);
    if (!panels.empty())
        block.mShape = panels.front();
    return block.mShape;
}

AxisAlignedBB NodeEvaluator::_relativeShape(const BlockState &state) {
    for (const auto &entry: mStateShapes) {
        if (entry.first == &state)
            return entry.second;
    }
    return mStateShapes.emplace_back(&state, BlockShape::getRelativeShape(state)).second;
}

AxisAlignedBB NodeEvaluator::_shapeWithoutDoor(int32_t x, int32_t y, int32_t z) {
    CachedBlock &block = _block(x, y, z);
    return (block.mTraits & DOOR) != 0 ? AxisAlignedBB() : _shapeOf(block, x, y, z);
}

AxisAlignedBB NodeEvaluator::_obstacle(int32_t x, int32_t y, int32_t z) {
    CachedBlock &block = _block(x, y, z);
    const uint32_t traits = block.mTraits;
    const bool openTrapdoor = (traits & TRAPDOOR) != 0 && (traits & OPEN) != 0;
    return openTrapdoor || (traits & (DOOR | SHELF)) != 0 ? AxisAlignedBB() : _shapeOf(block, x, y, z);
}

bool NodeEvaluator::_isHanging(int32_t x, int32_t y, int32_t z) {
    const AxisAlignedBB shape = _shape(x, y, z);
    return isPartial(shape) && std::fabs(shape.mMaxY - (float) y) > FULL_HEIGHT;
}

NodeEvaluator::Span NodeEvaluator::_span(const Vector3i &at) {
    const CachedBlock &known = _block(at.x, at.y, at.z);
    if (known.mHasSpan)
        return known.mSpan;

    const int32_t reach = (int32_t) std::ceil(mHeight);
    Span span{-FLT_MAX, FLT_MAX};
    const AxisAlignedBB own = (known.mTraits & AIR) != 0 ? AxisAlignedBB() : _obstacle(at.x, at.y, at.z);
    const bool hanging = !own.isEmpty() && _isHanging(at.x, at.y, at.z);

    if (hanging) {
        span.mCeiling = own.mMinY;
    } else {
        for (int32_t up = 1; up <= reach; ++up) {
            if (isAir(at.x, at.y + up, at.z))
                continue;
            const AxisAlignedBB above = _obstacle(at.x, at.y + up, at.z);
            if (above.isEmpty())
                continue;
            span.mCeiling = above.mMinY;
            break;
        }
    }

    if (!own.isEmpty() && !hanging) {
        span.mFloor = own.mMaxY;
    } else {
        for (int32_t down = 1; down <= reach; ++down) {
            if (isAir(at.x, at.y - down, at.z))
                continue;
            const AxisAlignedBB below = _obstacle(at.x, at.y - down, at.z);
            if (below.isEmpty())
                continue;
            span.mFloor = below.mMaxY;
            break;
        }
    }

    CachedBlock &block = _block(at.x, at.y, at.z);
    block.mSpan = span;
    block.mHasSpan = true;
    return span;
}

// the game asks this of every block without a full height, air included: is there room for the mob between the
// floors and the ceilings of the two columns. nullopt: nothing against it, the block itself decides
std::optional<PathNodeType> NodeEvaluator::_roomType(const Vector3i &from, const Vector3i &at, CachedBlock &block) {
    if (std::abs(at.x - from.x) > 1 || std::abs(at.z - from.z) > 1)
        return std::nullopt;

    const AxisAlignedBB shape = _shapeOf(block, at.x, at.y, at.z);
    if (shape.mMaxY - shape.mMinY >= 1.0f)
        return std::nullopt;

    float rise = 0.0f;
    if (at.x != from.x || at.z != from.z) {
        const Span there = block.mHasSpan ? block.mSpan : _span(at);
        const Span here = _span(from);
        if (mHeight > std::min(there.mCeiling, here.mCeiling) - std::max(there.mFloor, here.mFloor))
            return PathNodeType::Blocked;
        rise = there.mFloor - here.mFloor;
    } else if (at.y != from.y) {
        const Span here = _span(from);
        if (here.mFloor > (float) at.y || (float) at.y > here.mCeiling)
            return PathNodeType::Blocked;
    }

    if (!isPartial(shape))
        return std::nullopt;

    const bool hanging = _isHanging(at.x, at.y, at.z);
    if (at.y >= from.y && hanging)
        return PathNodeType::Ground;
    if ((at.y > from.y || hanging) && mMaxStep < rise)
        return PathNodeType::Blocked;
    return PathNodeType::Ground;
}

bool NodeEvaluator::_isPathable(const Vector3i &from, const Vector3i &at, uint32_t traits) {
    // through a doorway: the door must not lie across the move
    if ((traits & (DOOR | TRAPDOOR)) != 0) {
        if (from == at || ((traits & TRAPDOOR) != 0 && (traits & OPEN) == 0))
            return true;
        const AxisAlignedBB shape = _shape(at.x, at.y, at.z);
        const bool acrossX = shape.mMaxX - shape.mMinX < shape.mMaxZ - shape.mMinZ;
        const bool movesAlongX = std::abs(at.x - from.x) > std::abs(at.z - from.z);
        return acrossX != movesAlongX;
    }
    if ((traits & SCAFFOLDING) != 0)
        return from.y <= at.y;
    // soul fire holds nobody back in the game
    if ((traits & FIRE) != 0 && _block(at.x, at.y, at.z).mState->mName == BlockNames::FIRE)
        return mCrossesFire;
    return (traits & PATHABLE) != 0;
}

bool NodeEvaluator::_isNear(const Vector3i &at, uint32_t trait, int32_t radius, bool sparesBreakable) {
    if ((_traits(at) & trait) != 0)
        return true;

    for (int32_t dx = -radius; dx <= radius; ++dx) {
        for (int32_t dz = -radius; dz <= radius; ++dz) {
            if (dx == 0 && dz == 0)
                continue;
            const uint32_t traits = _traits(Vector3i(at.x + dx, at.y + 1, at.z + dz));
            if ((traits & trait) != 0 && !(sparesBreakable && (traits & BREAKABLE) != 0))
                return true;
        }
    }
    return false;
}

bool NodeEvaluator::isNearHarm(const Vector3i &at, bool sparesBreakable) {
    if (const int8_t known = _block(at.x, at.y, at.z).mNearHarm[sparesBreakable]; known >= 0)
        return known != 0;

    const bool harmful = _isNear(at, HARMFUL, mReach, sparesBreakable);
    _block(at.x, at.y, at.z).mNearHarm[sparesBreakable] = harmful ? 1 : 0;
    return harmful;
}

bool NodeEvaluator::_isClimbable(const Vector3i &at, uint32_t traits) {
    if ((traits & POWDER_SNOW) != 0)
        return mActor->canStandOnPowderSnow();
    if ((traits & SCAFFOLDING) == 0 || !mActor->isPlayer())
        return false;
    return (_traits(Vector3i(at.x, at.y - 1, at.z)) & (AIR | WATER)) == 0;
}

PathNodeType NodeEvaluator::blockType(const Vector3i &from, const Vector3i &at, bool climbs) {
    return _blockType(from, at, _block(at.x, at.y, at.z), climbs);
}

PathNodeType NodeEvaluator::_blockType(const Vector3i &from, const Vector3i &at, CachedBlock &block, bool climbs) {
    if (mHome.has_value()) {
        const float dx = (float) (at.x - mHome->x);
        const float dy = (float) (at.y - mHome->y);
        const float dz = (float) (at.z - mHome->z);
        if (dx * dx + dy * dy + dz * dz > mHomeRadiusSquared)
            return PathNodeType::Blocked;
    }

    const uint32_t traits = block.mTraits;
    if ((traits & AVOIDED) != 0)
        return PathNodeType::Danger;
    if ((traits & HOT) != 0)
        return PathNodeType::Hot;
    if (const std::optional<PathNodeType> room = _roomType(from, at, block))
        return *room;

    if ((traits & AIR) != 0) {
        if (!mOptions->mCanFly)
            return PathNodeType::Ground;
        // over a fence there is no air to fly in
        const AxisAlignedBB below = _shapeWithoutDoor(at.x, at.y - 1, at.z);
        if (!below.isEmpty() && below.mMaxY > (float) at.y + FLOOR_ROUNDING)
            return PathNodeType::Blocked;
        return mOptions->mAvoidDamageBlocks && isNearHarm(at, false) ? PathNodeType::Blocked : PathNodeType::Air;
    }

    if ((traits & WATERY) != 0 && (traits & BLOCKS_MOTION) == 0) {
        if (mOptions->mCanSwim) {
            const bool bed = (_traits(Vector3i(at.x, at.y - 1, at.z)) & BED) != 0;
            return bed ? PathNodeType::CoveredGround : PathNodeType::Water;
        }
        if (mOptions->mCanFloat)
            return mAvoidsWater && !mInWater ? PathNodeType::AvoidedWater : PathNodeType::Ground;
        if (!mOptions->mIsAmphibious && mAvoidsWater && !isWater(from.x, from.y, from.z))
            return PathNodeType::AvoidedWater;
    }

    if ((traits & BREAKABLE) != 0)
        return PathNodeType::Breakable;
    if (_isPathable(from, at, traits))
        return PathNodeType::Ground;
    if (_isNear(at, CACTUS, mReach - 1, true))
        return PathNodeType::Danger;
    if (mOptions->mAvoidDamageBlocks && isNearHarm(at, true))
        return PathNodeType::Blocked;
    if ((traits & HONEY) != 0)
        return PathNodeType::Honey;
    if ((traits & FIRE) != 0)
        return PathNodeType::Danger;

    if ((traits & DOOR) != 0) {
        if (!mOptions->mOpensDoors && !mOptions->mBreaksDoors)
            return mOptions->mCanOpenDoors ? PathNodeType::Ground : PathNodeType::Blocked;
        const bool opens = (traits & IRON_DOOR) != 0 ? mOptions->mCanOpenIronDoors
                                                      : mOptions->mCanOpenDoors || mOptions->mBreaksDoors;
        return mOptions->mCanPassDoors && opens ? PathNodeType::Door : PathNodeType::Blocked;
    }
    if ((traits & FENCE) != 0)
        return PathNodeType::Fence;
    if ((traits & STAIRS) != 0)
        return PathNodeType::Stairs;
    if ((traits & FENCE_GATE) != 0)
        return (traits & OPEN) != 0 ? PathNodeType::Ground : PathNodeType::Fence;
    if ((traits & LAVA) != 0)
        return isLavaBlock(from.x, from.y, from.z) ? PathNodeType::Ground : PathNodeType::Lava;

    if ((float) at.y < mPosition.y)
        return PathNodeType::Blocked;
    if (climbs && _isClimbable(at, traits))
        return PathNodeType::Climbable;
    return (traits & POWDER_SNOW) != 0 ? PathNodeType::CoveredGround : PathNodeType::Blocked;
}

PathNodeType NodeEvaluator::bodyType(const Vector3i &from, const Vector3i &node, bool climbs) {
    // any type is lower than this
    PathNodeType lowest = PathNodeType::Door;
    uint32_t covers = COVERING;
    if (mFireImmune || mStandsOnHot)
        covers |= MAGMA;
    if (!mOptions->mAvoidPortals)
        covers |= PORTAL;
    if (!mAvoidsWater && !mOptions->mCanSwim)
        covers |= WATER;

    bool covered = false;
    for (int32_t dx = 0; dx < mAcross; ++dx) {
        for (int32_t dz = 0; dz < mAcross; ++dz) {
            for (int32_t dy = 0; dy < mUp; ++dy) {
                const Vector3i offset(dx, dy, dz);
                const Vector3i at = plus(node, offset);
                CachedBlock &block = _block(at.x, at.y, at.z);
                covered |= (block.mTraits & covers) != 0;
                const PathNodeType type = _blockType(plus(from, offset), at, block, climbs);
                if (type <= PathNodeType::Blocked)
                    return type;
                lowest = std::min(lowest, type);
            }
        }
    }

    if (!covered)
        return lowest;
    const bool usesDoors = mOptions->mOpensDoors || mOptions->mBreaksDoors;
    return usesDoors && lowest == PathNodeType::Door ? PathNodeType::Door : PathNodeType::CoveredGround;
}

PathNodeType NodeEvaluator::stepUp(const Vector3i &from, Vector3i &node, float step, bool climbs) {
    const uint32_t traits = _traits(from);
    if ((traits & HONEY) != 0)
        return PathNodeType::Blocked;

    const AxisAlignedBB shape = _shapeWithoutDoor(from.x, from.y, from.z);
    if ((shape.isEmpty() || (traits & CARPET) != 0) && (_traits(Vector3i(from.x, from.y - 1, from.z)) & HONEY) != 0)
        return PathNodeType::Blocked;

    const float highest = step + (shape.isEmpty() ? (float) from.y : shape.mMaxY);
    const int32_t y = floored(highest);
    for (int32_t dx = 0; dx < mAcross; ++dx) {
        for (int32_t dz = 0; dz < mAcross; ++dz) {
            for (int32_t level = y - 1; level <= y; ++level) {
                const AxisAlignedBB block = _shapeWithoutDoor(node.x + dx, level, node.z + dz);
                if (!block.isEmpty() && block.mMaxY > highest)
                    return PathNodeType::Blocked;
            }
        }
    }

    node.y = y;
    const PathNodeType type = bodyType(from, node, climbs);
    switch (type) {
        case PathNodeType::Breakable:
        case PathNodeType::Ground:
        case PathNodeType::Climbable:
            return type;
        case PathNodeType::CoveredGround:
            return mOptions->mIsAmphibious ? type : PathNodeType::Blocked;
        case PathNodeType::Door:
            return mOptions->mCanOpenDoors || mOptions->mBreaksDoors ? type : PathNodeType::Blocked;
        default:
            return PathNodeType::Blocked;
    }
}

PathNodeType NodeEvaluator::settle(const Vector3i &from, Vector3i &node, PathNodeType type, bool climbs,
                                   float &extra) {
    // in a block lower than a full one: the mob stands in it
    if (type >= PathNodeType::Ground && isPartial(_shape(node.x, node.y, node.z)))
        return type;

    int32_t fallen = -1;
    while (node.y > mMinY) {
        const Vector3i below(node.x, node.y - 1, node.z);
        const PathNodeType ground = bodyType(from, below, climbs);
        if (ground == PathNodeType::Honey) {
            extra += 1.0f;
            return type;
        }

        const bool refused = ground == PathNodeType::Danger
                             || (ground == PathNodeType::AvoidedWater && mAvoidsWater)
                             || (ground == PathNodeType::Hot && !mFireImmune && !mStandsOnHot);
        if (refused || (mOptions->mAvoidDamageBlocks && isNearHarm(below, true))) {
            if (ground == PathNodeType::Lava)
                return ground;
            node = below;
            return PathNodeType::Blocked;
        }

        const bool bed = ground == PathNodeType::CoveredGround && isWater(below.x, below.y, below.z);
        if (mOptions->mCanSwim && (ground == PathNodeType::Water || bed)) {
            node = below;
            return ground;
        }
        if (ground < PathNodeType::Ground)
            return ground == PathNodeType::Lava ? ground : type;
        if (isPartial(_shape(below.x, below.y, below.z))) {
            node = below;
            return ground;
        }
        if (ground != PathNodeType::Ground)
            return type;

        if (++fallen >= mOptions->mMaxFallBlocks) {
            node = below;
            return PathNodeType::Blocked;
        }
        if (below.y <= mMinY)
            return type;
        node = below;
        type = PathNodeType::Ground;
    }
    return type;
}

std::optional<PathNodeType> NodeEvaluator::swimType(const Vector3i &from, const Vector3i &node) {
    if (mOptions->mCanBreach && isAir(node.x, node.y, node.z) && isWater(node.x, node.y - 1, node.z))
        return PathNodeType::Breach;

    for (int32_t dx = 0; dx < mAcross; ++dx) {
        for (int32_t dz = 0; dz < mAcross; ++dz) {
            for (int32_t dy = 0; dy < mUp; ++dy) {
                const Vector3i offset(dx, dy, dz);
                const Vector3i at = plus(node, offset);
                if (_roomType(plus(from, offset), at, _block(at.x, at.y, at.z)).has_value())
                    return std::nullopt;
                // a breacher's back may be out of the water
                const bool emerged = mOptions->mCanBreach && dy > 0 && isAir(at.x, at.y, at.z);
                if (!emerged && !isWater(at.x, at.y, at.z))
                    return std::nullopt;
            }
        }
    }
    return (_traits(Vector3i(node.x, node.y - 1, node.z)) & BED) != 0 ? PathNodeType::CoveredGround
                                                                       : PathNodeType::Water;
}

PathNodeType NodeEvaluator::_startType(const Vector3i &at) {
    if (mSqueezesOut) {
        const AxisAlignedBB shape = _obstacle(at.x, at.y, at.z);
        if (!shape.isEmpty()
            && mBox.intersectsWith(AxisAlignedBB((float) at.x, shape.mMinY, (float) at.z, (float) at.x + 1.0f,
                                                 shape.mMaxY, (float) at.z + 1.0f)))
            return PathNodeType::Blocked;
    }
    return bodyType(at, at, true);
}

// TODO: in a fence the game first tries the side of it the mob is on, from the fence's connections
bool NodeEvaluator::freeStart(Vector3i &start) {
    const PathNodeType type = _startType(start);
    if (type > PathNodeType::Blocked)
        return true;
    if (type == PathNodeType::Stairs) {
        const Vector3i above(start.x, start.y + 1, start.z);
        if (bodyType(above, above, true) >= PathNodeType::Ground) {
            start = above;
            return true;
        }
    }

    const int32_t y = floored(mBox.mMinY);
    const Vector3i corners[] = {{floored(mBox.mMinX), y, floored(mBox.mMinZ)},
                                {floored(mBox.mMinX), y, floored(mBox.mMaxZ)},
                                {floored(mBox.mMaxX), y, floored(mBox.mMaxZ)},
                                {floored(mBox.mMaxX), y, floored(mBox.mMinZ)}};
    for (const Vector3i &corner: corners) {
        if (_startType(corner) >= PathNodeType::Ground) {
            start = corner;
            return true;
        }
    }

    const bool everyFace = mSqueezesOut && mOptions->mCanFly;
    const Vector3i *around = everyFace ? FACES : SIDES;
    const Vector3i blocked = start;
    float nearest = FLT_MAX;
    for (int32_t index = 0; index < (everyFace ? FACE_COUNT : SIDE_COUNT); ++index) {
        const Vector3i next = plus(blocked, around[index]);
        const PathNodeType nextType = mSqueezesOut ? _startType(next) : bodyType(blocked, next, true);
        if (nextType < PathNodeType::Ground)
            continue;
        const float distance = squaredDistance(
                Vector3f((float) next.x + HALF_BLOCK, (float) next.y, (float) next.z + HALF_BLOCK), mPosition);
        if (distance >= nearest)
            continue;
        nearest = distance;
        start = next;
    }
    return nearest != FLT_MAX;
}

float NodeEvaluator::costOf(PathNodeType type, const Vector3i &node) {
    if (type == PathNodeType::Blocked)
        return -1.0f;
    if (type == PathNodeType::Lava) {
        if (!mOptions->mCanPathOverLava)
            return -1.0f;
        return mOptions->mCanWalkInLava ? 0.0f : 1.0f;
    }
    const bool ground = type == PathNodeType::Ground || type == PathNodeType::CoveredGround;
    if (mOptions->mCanFly && ground && !isAir(node.x, node.y, node.z))
        return 1.0f;

    if (!mOptions->mBlockCosts.empty()) {
        const BlockState *below = _block(node.x, node.y - 1, node.z).mState;
        const auto listed = below == nullptr ? mOptions->mBlockCosts.end() : mOptions->mBlockCosts.find(below->mName);
        if (listed != mOptions->mBlockCosts.end())
            return listed->second;
    }
    if (type == PathNodeType::Climbable || (_traits(node) & POWDER_SNOW) != 0)
        return 1.0f;
    return mOptions->mDefaultBlockCost;
}

float NodeEvaluator::jumpCost(const Vector3i &from, const Vector3i &node) {
    if (mOptions->mJumpCost <= 0.0f)
        return 0.0f;

    const uint32_t ground = _traits(Vector3i(node.x, node.y - 1, node.z));
    const bool jumps = node.y > from.y && (ground & STAIRS) == 0;
    const bool drops = node.y < from.y && (_traits(Vector3i(from.x, from.y - 1, from.z)) & STAIRS) == 0;
    const bool leaps = (ground & TRAPDOOR) != 0 && (ground & OPEN) != 0;
    return jumps || drops || leaps ? mOptions->mJumpCost : 0.0f;
}

bool NodeEvaluator::isAir(int32_t x, int32_t y, int32_t z) {
    return (_block(x, y, z).mTraits & AIR) != 0;
}

bool NodeEvaluator::isWater(int32_t x, int32_t y, int32_t z) {
    return (_block(x, y, z).mTraits & WATERY) != 0;
}

bool NodeEvaluator::isWaterBlock(int32_t x, int32_t y, int32_t z) {
    return (_block(x, y, z).mTraits & WATER) != 0;
}

bool NodeEvaluator::isLavaBlock(int32_t x, int32_t y, int32_t z) {
    return (_block(x, y, z).mTraits & LAVA) != 0;
}

bool NodeEvaluator::blocksMotion(int32_t x, int32_t y, int32_t z) {
    return (_block(x, y, z).mTraits & BLOCKS_MOTION) != 0;
}
