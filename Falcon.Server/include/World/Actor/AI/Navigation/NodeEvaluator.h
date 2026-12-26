#pragma once

#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathOptions.h"
#include "World/Actor/ActorSize.h"
#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

class Actor;
class BlockState;
class Level;
class LevelChunk;

// what a mob finds at a node: a node is the low corner of the blocks its body fills;
// lookups cached per search: A* revisits the same blocks
class NodeEvaluator {
public:
    NodeEvaluator();

    void prepare(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                 const PathOptions &options);

    const PathOptions &getOptions() const {
        return *mOptions;
    }

    // how high a mob goes from one node to the next, 0 for one that cannot jump
    float getStep() const {
        return mOptions->mCanJump ? mMaxStep : 0.0f;
    }

    bool isInWater() const {
        return mInWater;
    }

    int32_t getMinY() const {
        return mMinY;
    }

    // a mob that floats leaves its water by it: avoid_water does not count for that search
    void acceptWater() {
        mAvoidsWater = false;
    }

    // the whole body at `node`, its low corner coming from `from`; climbs: up a climbable block too
    PathNodeType bodyType(const Vector3i &from, const Vector3i &node, bool climbs);

    // one block of the body
    PathNodeType blockType(const Vector3i &from, const Vector3i &at, bool climbs);

    // raises `node` onto what stands there, `step` over the floor under `from` at most; Blocked when nothing holds
    PathNodeType stepUp(const Vector3i &from, Vector3i &node, float step, bool climbs);

    // lowers `node` to the ground under it: Blocked for a fall too deep or a ground to keep off;
    // extra: what the ground adds to the node's cost
    PathNodeType settle(const Vector3i &from, Vector3i &node, PathNodeType type, bool climbs, float &extra);

    // a swimmer at `node`; nullopt without room or water
    std::optional<PathNodeType> swimType(const Vector3i &from, const Vector3i &node);

    // moves a start in the way of a block next to it; false when the mob is walled in
    bool freeStart(Vector3i &start);

    // the node's own cost, in blocks of walk; negative: never entered
    float costOf(PathNodeType type, const Vector3i &node);

    // minecraft:preferred_path's price of a jump or a drop from `from`
    float jumpCost(const Vector3i &from, const Vector3i &node);

    bool isAir(int32_t x, int32_t y, int32_t z);

    // the block or the water in it
    bool isWater(int32_t x, int32_t y, int32_t z);

    // the block itself, not one standing in water
    bool isWaterBlock(int32_t x, int32_t y, int32_t z);

    bool isLavaBlock(int32_t x, int32_t y, int32_t z);

    bool blocksMotion(int32_t x, int32_t y, int32_t z);

    // avoid_damage_blocks: a harmful block there, or around it one block higher
    bool isNearHarm(const Vector3i &at, bool sparesBreakable);

private:
    // the free height of a column around a block: from the floor under it to the ceiling over it
    struct Span {
        float mFloor;
        float mCeiling;
    };

    struct CachedBlock {
        int64_t mKey;
        uint32_t mStamp = 0;
        uint32_t mTraits;
        const BlockState *mState;
        AxisAlignedBB mShape;
        Span mSpan;
        bool mHasShape;
        bool mHasSpan;
        // isNearHarm by sparesBreakable: -1 until asked
        int8_t mNearHarm[2];
    };

    static constexpr uint32_t CACHE_CAPACITY = 16384;
    static constexpr uint32_t CACHE_LIMIT = CACHE_CAPACITY / 4 * 3;

    // good until the next lookup of another block
    CachedBlock &_block(int32_t x, int32_t y, int32_t z);

    uint32_t _traits(const Vector3i &at) {
        return _block(at.x, at.y, at.z).mTraits;
    }

    uint32_t _classify(const BlockState &state, int32_t x, int32_t y, int32_t z);

    // as Level::peekBlockPtr, the chunk kept from one block to the next
    const BlockState *_stateAt(int32_t x, int32_t y, int32_t z, int layer);

    const AxisAlignedBB &_shapeOf(CachedBlock &block, int32_t x, int32_t y, int32_t z);

    AxisAlignedBB _shape(int32_t x, int32_t y, int32_t z) {
        return _shapeOf(_block(x, y, z), x, y, z);
    }

    // the shape a state has wherever it stands
    AxisAlignedBB _relativeShape(const BlockState &state);

    // the shape, empty for a door
    AxisAlignedBB _shapeWithoutDoor(int32_t x, int32_t y, int32_t z);

    // the shape as the room over a block is measured: no doors, open trapdoors or shelves
    AxisAlignedBB _obstacle(int32_t x, int32_t y, int32_t z);

    // hangs from the top of its block: a top slab, a closed trapdoor of a ceiling
    bool _isHanging(int32_t x, int32_t y, int32_t z);

    Span _span(const Vector3i &at);

    // block: the one at `at`, not to be read after another lookup
    std::optional<PathNodeType> _roomType(const Vector3i &from, const Vector3i &at, CachedBlock &block);

    PathNodeType _blockType(const Vector3i &from, const Vector3i &at, CachedBlock &block, bool climbs);

    bool _isPathable(const Vector3i &from, const Vector3i &at, uint32_t traits);

    // the block itself, then the ring of blocks one higher around it
    bool _isNear(const Vector3i &at, uint32_t trait, int32_t radius, bool sparesBreakable);

    bool _isClimbable(const Vector3i &at, uint32_t traits);

    PathNodeType _startType(const Vector3i &at);

    Level *mLevel = nullptr;
    // for one search: the last chunk read, and a state of the second layer known to hold no water
    const LevelChunk *mChunk = nullptr;
    int32_t mChunkX = 0;
    int32_t mChunkZ = 0;
    const BlockState *mDryLayer = nullptr;
    std::vector<std::pair<const BlockState *, AxisAlignedBB>> mStateShapes;
    const Actor *mActor = nullptr;
    const PathOptions *mOptions = nullptr;
    Vector3f mPosition;
    AxisAlignedBB mBox;
    float mHeight = 1.8f;
    float mMaxStep = 0.0f;
    // blocks across, up and across the body fills
    int32_t mAcross = 1;
    int32_t mUp = 1;
    // how far around the body harm counts
    int32_t mReach = 1;
    int32_t mMinY = 0;
    bool mInWater = false;
    bool mAvoidsWater = false;
    bool mFireImmune = false;
    bool mCrossesFire = false;
    // on magma or a lit campfire already: more of them does not hold the mob back
    bool mStandsOnHot = false;
    bool mBreaksBlocks = false;
    // bees and allays squeeze out of the blocks they rest on
    bool mSqueezesOut = false;
    std::optional<Vector3i> mHome;
    float mHomeRadiusSquared = 0.0f;

    uint32_t mStamp = 0;
    uint32_t mCached = 0;
    std::vector<CachedBlock> mBlocks;
};
