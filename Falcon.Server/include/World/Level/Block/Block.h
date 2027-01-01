#pragma once

#include <functional>

#include "Core/NBT/Tag.h"
#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/NoteBlockInstrument.h"

#include <cstdint>
#include <optional>
#include <string>
#include <typeinfo>
#include <vector>

struct BlockData;
struct DispenseSource;
class Actor;
class BlockBehavior;
class Container;
class ItemStack;
class Level;
class LiquidPhysicsSystem;
class MobActor;
class ServerActor;
class ItemActor;
class ServerNetworkHandler;
class ServerPlayer;

struct BlockPlacementContext {
    Level *mLevel;
    float mYaw;
    float mPitch;
    int mFace;
    Vector3f mClickPosition;
    Vector3f mPlayerPosition;
    Vector3i mBlockPosition;
    int mPlayerFacing;
    int mOppositeFacing;
    int mOrdinal;
    int mPistonFacing;
    int mDispenserFacing;
};

struct BlockPlacementEntry {
    Vector3i mPosition;
    BlockState mState;
};

struct BlockDrop {
    std::string mIdentifier;
    int32_t mCount;
};

enum class PlacementMergeResult { None, Merged, Rejected };

enum class BlockTraversal { None, Scaffolding, PowderSnow };

class Block {
public:
    virtual ~Block() = default;

    virtual bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                            const BlockState &state) const {
        (void) owner;
        (void) player;
        (void) position;
        (void) state;
        return false;
    }

    // with the face clicked and the spot on it, from 0 to 1 on each axis, for a block that reads where it was hit
    virtual bool onInteractAt(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                              const BlockState &state, int face, const Vector3f &clickPosition) const {
        (void) face;
        (void) clickPosition;
        return onInteract(owner, player, position, state);
    }

    // a use that reaches the block whatever the hand holds, sneaking or not, and does not stop the item's own use;
    // true when the block answered it: the client is then not sent the blocks around again
    virtual bool onTouch(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                         const BlockState &state) const {
        (void) owner;
        (void) player;
        (void) position;
        (void) state;
        return false;
    }

    virtual void onStepOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                          const BlockState &state) const {
        (void) owner;
        (void) actor;
        (void) position;
        (void) state;
    }

    virtual void onFallOn(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position, const BlockState &state,
                          float fallDistance) const {
        (void) owner;
        (void) actor;
        (void) position;
        (void) state;
        (void) fallDistance;
    }

    // a falling block of this block landed in `position`: true when the block places itself its own way, asking
    // `allows` (which may change the block) before each block it sets, `placed` false when nothing of it can stay
    // and the falling block drops its item; false for the usual placement
    virtual bool placeLanded(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                             const BlockState &state,
                             const std::function<bool(const Vector3i &, BlockState &)> &allows,
                             bool &placed) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
        (void) allows;
        placed = false;
        return false;
    }

    virtual bool onPunch(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                         const BlockState &state) const {
        (void) owner;
        (void) player;
        (void) position;
        (void) state;
        return false;
    }

    // faces liquid cannot cross, a bit per LiquidFace (stops_liquid_flowing_from_direction)
    virtual uint8_t getLiquidBlockedFaces(const BlockState &state) const {
        (void) state;
        return 0;
    }

    // Material type 18: liquid falling onto it turns it to stone
    virtual bool isIceMaterial() const {
        return false;
    }

    // true for blocks reacting to the hooks below: other blocks never reach them
    virtual bool usesBlockTicks() const {
        return false;
    }

    // BlockPlaceEvent, neighborChanged (slot 75) and BlockQueuedTickEvent as the tick queues run them;
    // `ticks` reads and writes the world and queues ticks
    virtual void onTickPlace(LiquidPhysicsSystem &ticks, const Vector3i &position, const BlockState &state) const {
        (void) ticks;
        (void) position;
        (void) state;
    }

    virtual void onTickNeighbourChanged(LiquidPhysicsSystem &ticks, const Vector3i &position, const BlockState &state,
                                        const Vector3i &changed) const {
        (void) ticks;
        (void) position;
        (void) state;
        (void) changed;
    }

    virtual void onQueuedTick(LiquidPhysicsSystem &ticks, const Vector3i &position, const BlockState &state) const {
        (void) ticks;
        (void) position;
        (void) state;
    }

    virtual bool canBeReplaced(const BlockState &state) const {
        (void) state;
        return false;
    }

    // false: a replaceable block that another of its kind does not take the place of, as short grass
    virtual bool isReplacedByItsOwnKind() const {
        return true;
    }

    // replaceable, yet stays when an actor item (armor stand) is placed into it
    virtual bool staysUnderPlacedActor() const {
        return false;
    }

    // head slot when given to an armor stand
    virtual bool isWornOnHead() const {
        return false;
    }

    virtual bool isClimbable() const {
        return false;
    }

    // the game's jukebox_playlist_source: a jukebox right below plays the music discs of its single container
    virtual bool isJukeboxPlaylistSource() const {
        return false;
    }

    virtual bool isLeaves() const {
        return false;
    }

    // left standing when the wither breaks the blocks around it, hurt or charging
    virtual bool resistsWither(bool charging) const {
        (void) charging;
        return false;
    }

    virtual bool suppressesFreezing() const {
        return false;
    }

    virtual bool freezesActorsInside() const {
        return false;
    }

    virtual float getSpeedFactor() const {
        return 1.0f;
    }

    virtual float getJumpFactor() const {
        return 1.0f;
    }

    virtual float getAccelerationFrictionMultiplier() const {
        return 1.0f;
    }

    virtual BlockTraversal getTraversal() const {
        return BlockTraversal::None;
    }

    virtual bool getStuckMultiplier(const Actor &actor, Vector3f &multiplier) const {
        (void) actor;
        (void) multiplier;
        return false;
    }

    virtual bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const {
        (void) level;
        (void) position;
        (void) blockFace;
        return true;
    }

    virtual Vector3i resolvePlacementPosition(Level &level, const Vector3i &position, int blockFace) const {
        (void) level;
        (void) blockFace;
        return position;
    }

    virtual PlacementMergeResult mergePlacement(Level &level, const Vector3i &clickedPosition, int blockFace,
                                                const Vector3f &clickPosition, Vector3i &position,
                                                BlockState &state) const {
        (void) level;
        (void) clickedPosition;
        (void) blockFace;
        (void) clickPosition;
        (void) position;
        (void) state;
        return PlacementMergeResult::None;
    }

    virtual void onPlacing(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
    }

    virtual void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                          const BlockState &state, const ItemStack &usedItem, int blockFace) const {
        (void) owner;
        (void) player;
        (void) position;
        (void) state;
        (void) usedItem;
        (void) blockFace;
    }

    // set by anything reporting through Level::onBlockPlaced: a player, /setblock, fire
    virtual void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
    }

    // a player is about to break the block, before its drops and its removal
    virtual void onPlayerWillDestroy(ServerNetworkHandler &owner, ServerPlayer &player, Level &level,
                                     const Vector3i &position, const BlockState &state) const {
        (void) owner;
        (void) player;
        (void) level;
        (void) position;
        (void) state;
    }

    // what a player who breaks the block leaves in its place, air for nearly all; asked with the block still there
    virtual BlockState getStateLeftByPlayer(Level &level, const ServerPlayer &player, const Vector3i &position,
                                            const ItemStack &tool) const {
        (void) level;
        (void) player;
        (void) position;
        (void) tool;
        return BlockState();
    }

    virtual void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                          const BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
    }

    // of this very class, none derived from it: nothing overrides what a block does. Asked for every
    // neighbour of every block an explosion breaks, so the answer is kept
    bool isPlainClass() const {
        if (mPlainClass == 0)
            mPlainClass = typeid(*this) == typeid(Block) ? 1 : 2;
        return mPlainClass == 1;
    }

    // true for a block that does something in onActorInside: the others are not even told, and a crowd
    // standing in water or grass costs nothing. A block overriding one overrides the other
    virtual bool hearsActorsInside() const {
        return false;
    }

    virtual void onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                               const BlockState &state) const {
        (void) owner;
        (void) actor;
        (void) position;
        (void) state;
    }

    virtual bool onActorEvent(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state, const std::string &event, MobActor &source) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
        (void) event;
        (void) source;
        return false;
    }

    virtual bool bindsHomeActors() const {
        return false;
    }

    // a tamed cat or ocelot goes and sits on top of it
    virtual bool seatsPet(Level &level, const Vector3i &position, const BlockState &state) const {
        (void) level;
        (void) position;
        (void) state;
        return false;
    }

    // true in every class overriding onRandomTick: random ticks skip inert blocks
    virtual bool hasRandomTick() const {
        return false;
    }

    virtual void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
    }

    virtual void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
    }

    // bone meal on this block; false: it takes none and the bone meal is kept
    virtual bool onFertilized(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                              const BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
        return false;
    }

    // the same for a block that reads who gave it: null `player` for a dispenser, `rapid` for the super fertilizer of
    // Education Edition, which grows a plant to its end at once
    virtual bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                const BlockState &state, ServerPlayer *player, bool rapid) const {
        (void) player;
        (void) rapid;
        return onFertilized(owner, level, position, state);
    }

    // the block's own dispense for its item; false drops it as a dropper does
    virtual bool dispense(const DispenseSource &source) const {
        (void) source;
        return false;
    }

    virtual std::vector<BlockPlacementEntry> getPlacementBlocks(Level &level, const Vector3i &position,
                                                                const BlockState &state, int playerFacing) const;

    virtual std::vector<Vector3i> getAffectedBlocks(Level &level, const Vector3i &position,
                                                    const BlockState &state) const;

    virtual bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const;

    virtual bool hasDynamicShape() const {
        return false;
    }

    virtual BlockState updateShape(Level &level, const Vector3i &position, const BlockState &state) const {
        (void) level;
        (void) position;
        return state;
    }

    virtual void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                    const BlockState &state) const;

    // whether a normal update from `changed` reaches onNeighbourChanged; null `changed` is the block itself
    virtual bool watchesNeighbour(const Vector3i &position, const BlockState &state, const Vector3i *changed) const {
        (void) position;
        (void) state;
        (void) changed;
        return true;
    }

    // a wind burst reached the block; true when it reacted
    virtual bool onWindBurst(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                             const BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
        return false;
    }

    // a dropped item inside the block is pushed out to the nearest open side: the blocks of the game's solid flag
    virtual bool pushesItemsOut(const BlockState &state) const;

    // a dropped item ran into the block; true when the block took over its motion
    virtual bool onItemHit(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                           ItemActor &item) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
        (void) item;
        return false;
    }

    virtual bool onProjectileHit(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state, ServerActor &projectile) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
        (void) projectile;
        return false;
    }

    virtual void writeDropContents(Level &level, const Vector3i &position, ItemStack &drop) const {
        (void) level;
        (void) position;
        (void) drop;
    }

    // the item a hopper below pulls out of a block with no container; empty: none
    virtual std::string getHopperOutput(const BlockState &state) const {
        (void) state;
        return std::string();
    }

    // the hopper below took the item getHopperOutput named
    virtual void onHopperOutputTaken(ServerNetworkHandler &owner, Level &level, const Vector3i &position) const {
        (void) owner;
        (void) level;
        (void) position;
    }

    // item and projectile physics read the shape only of these; other blocks stop them at the cell
    virtual bool shapesCollisionPerActor() const {
        return false;
    }

    // several boxes resolved with the neighbours; false leaves the single shape and the vanilla table
    virtual bool getCollisionShapesAt(const BlockState &state, const Vector3i &position, const Actor *actor,
                                      const std::function<const BlockState *(int32_t, int32_t, int32_t)> &neighbours,
                                      std::vector<AxisAlignedBB> &shapes) const {
        (void) state;
        (void) position;
        (void) actor;
        (void) neighbours;
        (void) shapes;
        return false;
    }

    // boxes, in world coordinates, for a mover whose box is known before it moves: a block that only carries what
    // already stands above it. false leaves the usual shapes
    virtual bool getMoverCollisionShapes(const BlockState &state, const Vector3i &position, const AxisAlignedBB &mover,
                                         bool descending, std::vector<AxisAlignedBB> &shapes) const {
        (void) state;
        (void) position;
        (void) mover;
        (void) descending;
        (void) shapes;
        return false;
    }

    // actor null outside a move: placement, explosions, block rays
    // shapes that depend on where the actor stands against the block
    virtual bool getCollisionShapeAt(const BlockState &state, const Vector3i &position, const Actor *actor,
                                     AxisAlignedBB &shape) const {
        (void) position;
        return getCollisionShape(state, actor, shape);
    }

    virtual bool getCollisionShape(const BlockState &state, const Actor *actor, AxisAlignedBB &shape) const {
        (void) state;
        (void) actor;
        (void) shape;
        return false;
    }

    virtual std::string getResourceItem(const BlockState &state) const {
        return state.mName;
    }

    virtual int32_t getResourceCount(const BlockState &state) const {
        (void) state;
        return 1;
    }

    virtual bool getDrops(const BlockState &state, const ItemStack &tool, int32_t fortuneLevel,
                          std::vector<BlockDrop> &drops) const {
        (void) state;
        (void) tool;
        (void) fortuneLevel;
        (void) drops;
        return false;
    }

    // the drops that depend on what stands there, like the faces of a pot; asked before getDrops, true when it
    // decided them
    virtual bool getDropsAt(Level &level, const Vector3i &position, const ItemStack &tool,
                            std::vector<BlockDrop> &drops) const {
        (void) level;
        (void) position;
        (void) tool;
        (void) drops;
        return false;
    }

    static bool isShears(const ItemStack &tool);

    static bool hasSilkTouch(const ItemStack &tool);

    static int32_t multifaceCount(const BlockState &state);

    static std::vector<BlockDrop> grassDrops(const std::string &shearedItem, int32_t shearedCount,
                                             const ItemStack &tool);

    // `direction`: the RedstoneFace the comparator reads along. An item frame or a shelf is read from behind only
    virtual bool isReadByComparatorFrom(const BlockState &state, int direction) const {
        (void) state;
        (void) direction;
        return true;
    }

    // what a comparator reads from this block, -1 when it gives none and the comparator reads redstone
    virtual int getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const {
        (void) level;
        (void) position;
        (void) state;
        return -1;
    }

    // what a comparator reads from the container of the block actor here, 0 without one
    static int containerSignal(Level &level, const Vector3i &position);

    static int containerSignal(const Container &container);

    virtual bool isSignalSource() const {
        return false;
    }

    // power this source gives the neighbour on `face` (RedstoneSystem convention), strong through solid blocks;
    // -1 leaves it to RedstoneSystem
    virtual int getEmittedSignal(Level &level, const Vector3i &position, const BlockState &state, int face,
                                 bool strong) const {
        (void) level;
        (void) position;
        (void) state;
        (void) face;
        (void) strong;
        return -1;
    }

    // a normal or redstone update reached this block; the power around it may have changed
    virtual void onRedstonePower(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state) const {
        (void) owner;
        (void) level;
        (void) position;
        (void) state;
    }

    // block light of a state; `dataEmission` is the value the block data gives every state
    virtual int getLightEmission(const BlockState &state, int dataEmission) const {
        (void) state;
        return dataEmission;
    }

    // VibrationProperties flags: the BlockVibrationPropertiesComponent the game gives wool and carpets
    virtual uint8_t getVibrationProperties() const {
        return 0;
    }

    // minecraft:instrument_sound: what a note block plays with this block on top of it (above) or under it;
    // false when that face has none and the note block stays silent
    virtual bool getInstrumentSound(bool above, NoteBlockInstrument &instrument) const {
        const uint8_t face = above ? mInstrumentAbove : mInstrumentBelow;
        if (face == NO_INSTRUMENT)
            return false;
        instrument = (NoteBlockInstrument) face;
        return true;
    }

    // `above` null: a note block under this block stays silent
    void setInstrumentSounds(NoteBlockInstrument below, const NoteBlockInstrument *above) {
        mInstrumentBelow = (uint8_t) below;
        mInstrumentAbove = above == nullptr ? NO_INSTRUMENT : (uint8_t) *above;
    }

    // the block actor type this block carries, null for none: an actor of another type goes when the block is set
    virtual const char *getBlockActorId() const {
        return nullptr;
    }

    virtual BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const;

    Block() : mTypeId(0), mIdentifier("minecraft:air"), mName("Air"), mStates(Tag::ofCompound()) {}

    Block(int32_t typeId, const std::string &identifier, const std::string &name)
            : mTypeId(typeId), mIdentifier(identifier), mName(name), mStates(Tag::ofCompound()) {}

    Block(int32_t typeId, const std::string &identifier, const std::string &name, const Tag &states)
            : mTypeId(typeId), mIdentifier(identifier), mName(name), mStates(states) {}

    explicit Block(const BlockState &state)
            : mTypeId(0), mIdentifier(state.mName), mName(state.mName), mStates(state.mStates) {}

    int32_t getTypeId() const {
        return mTypeId;
    }

    const std::string &getIdentifier() const {
        return mIdentifier;
    }

    const std::string &getName() const {
        return mName;
    }

    const Tag &getStates() const {
        return mStates;
    }

    const BlockData *getData() const;

    const BlockBehavior &getBehavior() const;

    float getFrictionFactor() const;

    bool onEntityLand(Actor &actor, float downwardVelocity) const;

    std::optional<float> getFallDamage(const Actor &actor, float vanillaFallDamage) const;

    float getFallDistanceMultiplier() const;

    BlockState toBlockState() const {
        return BlockState(mIdentifier, mStates);
    }

    // the block of its item, which is also what is placed
    virtual BlockState getItemState() const {
        return toBlockState();
    }

    int32_t getNetworkHash() const {
        return BlockStateHasher::hash(mIdentifier, mStates);
    }

    virtual bool queuedTickRequiresNeighbours() const {
        return true;
    }

private:
    int32_t mTypeId;
    std::string mIdentifier;
    std::string mName;
    Tag mStates;
    mutable uint8_t mPlainClass = 0;
    static constexpr uint8_t NO_INSTRUMENT = 0xFF;
    // a block without the component: the harp below, silence above
    uint8_t mInstrumentBelow = (uint8_t) NoteBlockInstrument::Harp;
    uint8_t mInstrumentAbove = NO_INSTRUMENT;
};
