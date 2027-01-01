#include "Network/Handler/ItemActorHandler.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Movement/PreMoveTravelVelocitySystem.h"
#include "World/Actor/Movement/Systems/BubbleColumnMovementSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockSolidity.h"
#include "World/Level/Block/ContainerBlock.h"
#include "World/Level/Block/FireBlock.h"
#include "World/Level/Block/LavaBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "Core/Math/MathConstants.h"
#include "Core/Event/EventBus.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/ItemData.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "World/Level/World.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AddItemActorPacket.h"
#include "Protocol/Packets/MoveActorAbsolutePacket.h"
#include "Protocol/Packets/RemoveActorPacket.h"
#include "Protocol/Packets/TakeItemActorPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <random>
#include <string>

namespace {
    const float ITEM_HALF_WIDTH = 0.125f;
    const float ITEM_HEIGHT = 0.25f;

    std::mt19937 &dropRandom() {
        static std::mt19937 generator(0x5F3759DFu);
        return generator;
    }

    float randomUnitFloat() {
        std::uniform_real_distribution<float> distribution(0.0f, 1.0f);
        return distribution(dropRandom());
    }
}

Vector3f ItemActorHandler::randomDropMotion() {
    return Vector3f(randomUnitFloat() * 0.2f - 0.1f, 0.2f, randomUnitFloat() * 0.2f - 0.1f);
}

// the middle of the item goes 0.15 to 0.85 inside the block on each axis: its box never leaves the block
Vector3f ItemActorHandler::randomPopPosition(const Vector3i &block) {
    const float x = randomUnitFloat() * 0.7f + 0.15f;
    const float y = randomUnitFloat() * 0.7f + 0.15f;
    const float z = randomUnitFloat() * 0.7f + 0.15f;
    return Vector3f((float) block.x + x, (float) block.y + y - ITEM_HEIGHT * 0.5f, (float) block.z + z);
}

Vector3f ItemActorHandler::randomDropAroundMotion() {
    const float radius = randomUnitFloat() * 0.5f;
    const float angle = randomUnitFloat() * MathConstants::TWO_PI_F;

    return Vector3f(-std::sin(angle) * radius, 0.2f, std::cos(angle) * radius);
}

namespace {
    const float ITEM_GRAVITY = 0.04f;
    const float ITEM_HORIZONTAL_DRAG = 0.02f;
    const float ITEM_VERTICAL_DRAG = 0.02f;
    const float ITEM_GROUND_PROBE_DEPTH = 0.01f;
    const int RESTING_MOVE_MASK = 3;
    // every 25 ticks an item looks for its like half a block around its box
    const int MERGE_INTERVAL = 25;
    const float MERGE_REACH = 0.5f;
    const uint8_t ACTOR_EVENT_UPDATE_STACK_SIZE = 69;
    const float ITEM_PICKUP_RANGE_SQUARED = 2.25f;

    bool isCampfire(const std::string &identifier) {
        const ContainerBlockDefinition *definition = ContainerBlock::findDefinition(identifier);
        return definition != nullptr && definition->mKind == ContainerBlockKind::Campfire;
    }

    bool isFireBlock(const std::string &identifier) {
        const Block *block = VanillaBlocks::fromIdentifier(identifier);
        return dynamic_cast<const FireBlock *>(block) != nullptr || dynamic_cast<const LavaBlock *>(block) != nullptr
               || isCampfire(identifier);
    }

    bool isFireResistant(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return false;

        if (const CustomItemDefinition *custom =
                    CustomContentRegistry::getInstance().findItem(item.mDefinition->getIdentifier()))
            return custom->mFireResistant;

        const FireResistantItemComponent *component =
                ItemDataTable::getComponents(item.mDefinition->getIdentifier()).get<FireResistantItemComponent>();
        return component != nullptr && component->isFireResistant();
    }

    // a pack item can opt out of the five minute lifetime
    bool despawns(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return true;

        const CustomItemDefinition *custom =
                CustomContentRegistry::getInstance().findItem(item.mDefinition->getIdentifier());
        return custom == nullptr || custom->mShouldDespawn;
    }

    bool isInFire(ServerNetworkHandler &owner, const ItemActor &actor) {
        const Vector3f &position = actor.getPosition();
        const int x = (int) std::floor(position.x);
        const int y = (int) std::floor(position.y);
        const int z = (int) std::floor(position.z);
        const BlockState *state = owner.getLevelFor(actor).peekBlockPtr(x, y, z);
        // most items lie in air: nothing to look up
        return state != nullptr && state->mName != BlockNames::AIR && isFireBlock(state->mName);
    }

    bool sameBlock(const Vector3f &first, const Vector3f &second) {
        return std::floor(first.x) == std::floor(second.x) && std::floor(first.y) == std::floor(second.y)
               && std::floor(first.z) == std::floor(second.z);
    }

    int freeSpaceFor(const PlayerInventory &inventory, const ItemStack &item) {
        const int maxStackSize = PlayerInventory::getMaxStackSize(item);
        int free = 0;

        for (int slot = 0; slot < PlayerInventory::CONTAINER_SIZE; slot++) {
            const ItemStack &existing = inventory.getItem(slot);

            if (existing.isAir()) {
                free += maxStackSize;
                continue;
            }

            if (PlayerInventory::canStack(existing, item))
                free += maxStackSize - existing.mCount;
        }

        return free;
    }

    struct IndexedItem {
        const ItemActor *mActor;
        int64_t mColumn;
        bool mChunkPopulated;
    };

    thread_local std::vector<IndexedItem> indexedItems;
    thread_local std::vector<IndexedItem> changedItems;
    thread_local std::unordered_map<int64_t, std::vector<const ItemActor *>> itemsByColumn;
    thread_local std::unordered_map<uint64_t, IndexedItem> itemsById;
    thread_local bool viewerIndexReady = false;

    // stationary viewers only consume changes: build the full lookup once on the first refresh
    void ensureViewerIndex() {
        if (viewerIndexReady)
            return;

        for (auto it = itemsByColumn.begin(); it != itemsByColumn.end();) {
            if (it->second.empty()) {
                it = itemsByColumn.erase(it);
                continue;
            }
            it->second.clear();
            ++it;
        }
        itemsById.clear();
        itemsById.reserve(indexedItems.size());
        for (const IndexedItem &item: indexedItems) {
            itemsByColumn[item.mColumn].push_back(item.mActor);
            itemsById.emplace(item.mActor->getRuntimeId(), item);
        }
        viewerIndexReady = true;
    }

    bool canSeeIndexedItem(ServerPlayer &player, const IndexedItem &item) {
        return item.mChunkPopulated && player.isSpawned() && player.sharesLevelWith(*item.mActor)
               && player.getSentChunks().contains(item.mColumn)
               && ChunkStreamHandler::isInActorRange(player.getPosition(), item.mActor->getPosition());
    }

    AddItemActorPacket itemSpawnPacket(const ItemActor &actor) {
        AddItemActorPacket add;
        add.mUniqueActorId = actor.getUniqueId();
        add.mRuntimeActorId = actor.getRuntimeId();
        add.mItemInHand = actor.getItem();
        add.mPosition = actor.getPosition();
        add.mMotion = actor.getMotion();
        add.mFromFishing = false;

        auto &entries = add.mMetadata.mEntries;
        entries.reserve(4);

        EntityDataEntry &flags = entries.emplace_back();
        flags.mId = ActorFlags::FLAGS_DATA_ID;
        flags.mFormat = EntityDataFormat::Long;
        flags.mLongValue = actor.getFlags().getLowBits();

        EntityDataEntry &flags2 = entries.emplace_back();
        flags2.mId = ActorFlags::FLAGS_2_DATA_ID;
        flags2.mFormat = EntityDataFormat::Long;
        flags2.mLongValue = actor.getFlags().getHighBits();

        EntityDataEntry &flags3 = entries.emplace_back();
        flags3.mId = ActorFlags::FLAGS_3_DATA_ID;
        flags3.mFormat = EntityDataFormat::Long;
        flags3.mLongValue = actor.getFlags().getExtendedBits();

        EntityDataEntry &nameplateDistance = entries.emplace_back();
        nameplateDistance.mId = ActorFlags::NAMEPLATE_RENDER_DISTANCE_DATA_ID;
        nameplateDistance.mFormat = EntityDataFormat::Float;
        nameplateDistance.mFloatValue = actor.getNameplateRenderDistance();

        return add;
    }

    void spawnItemActorTo(ServerNetworkHandler &owner, ServerPlayer &player, const ItemActor &actor) {
        owner.getNetworkHandler().send(player.getNetworkIdentifier(), itemSpawnPacket(actor), owner.getCodecContext());
    }

    // sent once, to a client holding the item's chunk, as other actors: moves and removals follow that set
    void showItemActorTo(ServerNetworkHandler &owner, ServerPlayer &player, const ItemActor &actor) {
        std::unordered_set<uint64_t> &visible = player.getVisibleActors();
        if (visible.count(actor.getRuntimeId()) != 0 || !owner.canPlayerSeeActor(player, actor))
            return;

        visible.insert(actor.getRuntimeId());
        spawnItemActorTo(owner, player, actor);
    }

    void removeItemActorFrom(ServerNetworkHandler &owner, ServerPlayer &player, const ItemActor &actor) {
        RemoveActorPacket remove;
        remove.mUniqueActorId = actor.getUniqueId();
        owner.getNetworkHandler().send(player.getNetworkIdentifier(), remove, owner.getCodecContext());
    }

    void broadcastItemActorSpawn(ServerNetworkHandler &owner, const ItemActor &actor) {
        NetworkHandler &network = owner.getNetworkHandler();
        if (network.hasSendHook() || network.hasOutboundFilter()) {
            for (auto &entry: owner.getPlayers())
                showItemActorTo(owner, entry.second, actor);
            return;
        }

        const Vector3f &position = actor.getPosition();
        const int32_t x = (int32_t) std::floor(position.x) >> 4;
        const int32_t z = (int32_t) std::floor(position.z) >> 4;
        if (!owner.getLevelFor(actor).isChunkPopulated(x, z))
            return;
        const IndexedItem item{&actor, ChunkStreamHandler::packChunk(x, z), true};
        thread_local std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
        viewers.clear();
        viewers.reserve(owner.getPlayers().size());
        for (auto &entry: owner.getPlayers()) {
            ServerPlayer &player = entry.second;
            if (canSeeIndexedItem(player, item) && player.getVisibleActors().insert(actor.getRuntimeId()).second)
                viewers.emplace_back(entry.first);
        }
        if (!viewers.empty())
            network.sendToMany(viewers, itemSpawnPacket(actor), owner.getCodecContext());
    }

    // new items of one column: a player sees all of them or none
    void showDropsOfColumn(ServerNetworkHandler &owner, int64_t column, const std::vector<const ItemActor *> &items) {
        const IndexedItem place{items.front(), column, true};
        std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
        for (auto &entry: owner.getPlayers()) {
            ServerPlayer &player = entry.second;
            if (!canSeeIndexedItem(player, place))
                continue;
            std::unordered_set<uint64_t> &visible = player.getVisibleActors();
            visible.reserve(visible.size() + items.size());
            for (const ItemActor *item: items)
                visible.insert(item->getRuntimeId());
            viewers.emplace_back(entry.first);
        }
        if (viewers.empty())
            return;

        std::vector<AddItemActorPacket> spawns;
        spawns.reserve(items.size());
        for (const ItemActor *item: items)
            spawns.push_back(itemSpawnPacket(*item));
        std::vector<NetworkHandler::BroadcastPacket> packets;
        packets.reserve(spawns.size());
        for (const AddItemActorPacket &spawn: spawns)
            packets.push_back({spawn});
        NetworkHandler &network = owner.getNetworkHandler();
        if (network.sendCorkedToMany(viewers, packets, owner.getCodecContext()))
            return;
        for (const AddItemActorPacket &spawn: spawns)
            network.sendToMany(viewers, spawn, owner.getCodecContext());
    }

    thread_local ItemActorHandler::DropBatch *dropBatch = nullptr;

    void sendToItemViewers(ServerNetworkHandler &owner, const ItemActor &actor, const Packet &packet) {
        NetworkHandler &network = owner.getNetworkHandler();
        if (network.hasSendHook() || network.hasOutboundFilter()) {
            for (auto &entry: owner.getPlayers()) {
                if (entry.second.getVisibleActors().count(actor.getRuntimeId()) != 0)
                    network.send(entry.second.getNetworkIdentifier(), packet, owner.getCodecContext());
            }
            return;
        }

        thread_local std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
        viewers.clear();
        viewers.reserve(owner.getPlayers().size());
        for (auto &entry: owner.getPlayers()) {
            if (entry.second.getVisibleActors().count(actor.getRuntimeId()) != 0)
                viewers.emplace_back(entry.first);
        }
        network.sendToMany(viewers, packet, owner.getCodecContext());
    }

    void broadcastItemActorMove(ServerNetworkHandler &owner, const ItemActor &actor, bool teleported = false) {
        MoveActorAbsolutePacket move;
        move.mRuntimeActorId = (int64_t) actor.getRuntimeId();
        move.mPosition = actor.getPosition();
        move.mRotation = actor.getRotation();
        move.mOnGround = actor.isOnGround();
        move.mTeleported = teleported;
        move.mForceMove = false;
        sendToItemViewers(owner, actor, move);
    }

    void broadcastItemActorRemove(ServerNetworkHandler &owner, const ItemActor &actor) {
        NetworkHandler &network = owner.getNetworkHandler();
        if (network.hasSendHook() || network.hasOutboundFilter()) {
            for (auto &entry: owner.getPlayers()) {
                if (entry.second.getVisibleActors().erase(actor.getRuntimeId()) != 0)
                    removeItemActorFrom(owner, entry.second, actor);
            }
            return;
        }

        thread_local std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
        viewers.clear();
        viewers.reserve(owner.getPlayers().size());
        for (auto &entry: owner.getPlayers()) {
            if (entry.second.getVisibleActors().erase(actor.getRuntimeId()) != 0)
                viewers.emplace_back(entry.first);
        }
        RemoveActorPacket remove;
        remove.mUniqueActorId = actor.getUniqueId();
        network.sendToMany(viewers, remove, owner.getCodecContext());
    }

    bool hasSupportBelow(ServerNetworkHandler &owner, const ItemActor &actor) {
        const Vector3f &position = actor.getPosition();

        return owner.getLevelFor(actor).isSolidAt((int32_t) std::floor(position.x),
                                                  (int32_t) std::floor(position.y - ITEM_GROUND_PROBE_DEPTH),
                                                  (int32_t) std::floor(position.z));
    }

    // top an item rests on in a solid cell: a snow layer's look, the cell top for other blocks
    float itemFloor(Level &level, const ItemActor &actor, int32_t x, int32_t y, int32_t z) {
        const BlockState *state = level.peekBlockPtr(x, y, z);
        const Block *block = state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
        if (block == nullptr || !block->shapesCollisionPerActor())
            return (float) (y + 1);

        return (float) y + BlockShape::getRelativeShape(*state, &actor).mMaxY;
    }

    bool blocksItem(Level &level, const ItemActor &actor, int32_t x, int32_t y, int32_t z, float feetY) {
        return level.isSolidAt(x, y, z) && feetY < itemFloor(level, actor, x, y, z);
    }

    // a snow layer grown under a resting item lifts it to its new look
    void liftOutOfLayer(ServerNetworkHandler &owner, ItemActor &actor) {
        Level &level = owner.getLevelFor(actor);
        Vector3f position = actor.getPosition();
        const int32_t x = (int32_t) std::floor(position.x);
        const int32_t y = (int32_t) std::floor(position.y);
        const int32_t z = (int32_t) std::floor(position.z);
        const BlockState *state = level.peekBlockPtr(x, y, z);
        const Block *block = state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
        if (block == nullptr || !block->shapesCollisionPerActor())
            return;

        const float top = itemFloor(level, actor, x, y, z);
        if (position.y >= top)
            return;

        position.y = top;
        actor.setPosition(position);
        broadcastItemActorMove(owner, actor);
    }

    // an unloaded block pushes nothing
    bool pushesItemsOut(Level &level, int32_t x, int32_t y, int32_t z) {
        const BlockState *state = level.peekBlockPtr(x, y, z);
        if (state == nullptr)
            return false;

        const Block *block = VanillaBlocks::fromIdentifier(state->mName);
        return block != nullptr ? block->pushesItemsOut(*state) : BlockSolidity::isSolid(state->mName);
    }

    // an item stuck in a block heads for the nearest open side at 0.1 to 0.3 a tick, up when no side is open;
    // the bottom side is never chosen
    bool pushOutOfBlock(Level &level, const ItemActor &actor, Vector3f &motion) {
        const Vector3f &position = actor.getPosition();
        const float centerY = position.y + ITEM_HEIGHT * 0.5f;
        const int32_t x = (int32_t) std::floor(position.x);
        const int32_t y = (int32_t) std::floor(centerY);
        const int32_t z = (int32_t) std::floor(position.z);
        if (!pushesItemsOut(level, x, y, z))
            return false;

        const float inX = position.x - (float) x;
        const float inY = centerY - (float) y;
        const float inZ = position.z - (float) z;
        enum class Side { West, East, Up, North, South };
        Side side = Side::Up;
        float nearest = std::numeric_limits<float>::max();
        const auto consider = [&](Side candidate, int32_t nextX, int32_t nextY, int32_t nextZ, float distance) {
            if (distance < nearest && !pushesItemsOut(level, nextX, nextY, nextZ)) {
                nearest = distance;
                side = candidate;
            }
        };
        consider(Side::West, x - 1, y, z, inX);
        consider(Side::East, x + 1, y, z, 1.0f - inX);
        consider(Side::Up, x, y + 1, z, 1.0f - inY);
        consider(Side::North, x, y, z - 1, inZ);
        consider(Side::South, x, y, z + 1, 1.0f - inZ);

        const float speed = randomUnitFloat() * 0.2f + 0.1f;
        switch (side) {
            case Side::West:
                motion.x = -speed;
                break;
            case Side::East:
                motion.x = speed;
                break;
            case Side::Up:
                motion.y = speed;
                break;
            case Side::North:
                motion.z = -speed;
                break;
            case Side::South:
                motion.z = speed;
                break;
        }
        return true;
    }

    bool applyWaterMotion(Level &level, const Vector3f &position, Vector3f &motion) {
        const Vector3i at((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                          (int32_t) std::floor(position.z));
        const LiquidInfo liquid = level.getLiquidInfo(at.x, at.y, at.z);
        if (liquid.bubble) {
            const AxisAlignedBB box(position.x - ITEM_HALF_WIDTH, position.y, position.z - ITEM_HALF_WIDTH,
                                    position.x + ITEM_HALF_WIDTH, position.y + ITEM_HEIGHT, position.z + ITEM_HALF_WIDTH);
            BubbleColumnMovementSystem::push(level, box, motion);
            return true;
        }

        if (!liquid.water || position.y >= (float) at.y + 1.0f - (liquid.height - 0.1111111f))
            return false;

        const Vector3f flow = level.getLiquidFlowVector(at);
        motion.x += flow.x * PreMoveTravelVelocitySystem::CURRENT_STRENGTH;
        motion.y += flow.y * PreMoveTravelVelocitySystem::CURRENT_STRENGTH;
        motion.z += flow.z * PreMoveTravelVelocitySystem::CURRENT_STRENGTH;

        // water replaces gravity with a gradual lift, even for an item that has settled on the bottom
        motion.y += 0.0005f;
        motion.y += (0.06f - motion.y) * 0.01f;
        motion.x *= 0.99f;
        motion.z *= 0.99f;
        return true;
    }

    void moveItemActor(ServerNetworkHandler &owner, ItemActor &actor) {
        // the game moves an item at rest on the ground on one tick in four
        if (actor.isOnGround() && (actor.getAge() & RESTING_MOVE_MASK) != 0)
            return;

        Level &level = owner.getLevelFor(actor);
        const Vector3f position = actor.getPosition();
        // an item waits at the edge of the loaded chunks: neither its rest nor its fall makes the terrain beyond
        const int32_t fromChunkX = (int32_t) std::floor(position.x) >> 4;
        const int32_t fromChunkZ = (int32_t) std::floor(position.z) >> 4;
        if (!level.isChunkResident(fromChunkX, fromChunkZ))
            return;

        Vector3f motion = actor.getMotion();
        const bool inWater = applyWaterMotion(level, position, motion);
        if (!inWater)
            motion.y -= ITEM_GRAVITY;

        // pushed out, the item passes through blocks for the tick
        Vector3f pushed = motion;
        if (pushOutOfBlock(level, actor, pushed)) {
            actor.setOnGround(false);
            actor.setPosition(Vector3f(position.x + pushed.x, position.y + pushed.y, position.z + pushed.z));
            pushed.x *= 1.0f - ITEM_HORIZONTAL_DRAG;
            pushed.y *= 1.0f - ITEM_VERTICAL_DRAG;
            pushed.z *= 1.0f - ITEM_HORIZONTAL_DRAG;
            actor.setMotion(pushed);
            broadcastItemActorMove(owner, actor);
            return;
        }

        if (actor.isOnGround()) {
            if (!inWater && hasSupportBelow(owner, actor)) {
                liftOutOfLayer(owner, actor);
                return;
            }

            actor.setOnGround(false);
        }

        // the side of the box that moves ahead
        const float aheadX = motion.x > 0.0f ? ITEM_HALF_WIDTH : motion.x < 0.0f ? -ITEM_HALF_WIDTH : 0.0f;
        const float aheadZ = motion.z > 0.0f ? ITEM_HALF_WIDTH : motion.z < 0.0f ? -ITEM_HALF_WIDTH : 0.0f;
        const int32_t toChunkX = (int32_t) std::floor(position.x + motion.x + aheadX) >> 4;
        const int32_t toChunkZ = (int32_t) std::floor(position.z + motion.z + aheadZ) >> 4;
        if ((toChunkX != fromChunkX || toChunkZ != fromChunkZ)
            && (!level.isChunkResident(toChunkX, fromChunkZ) || !level.isChunkResident(fromChunkX, toChunkZ)
                || !level.isChunkResident(toChunkX, toChunkZ)))
            return;

        // the block an item runs into may send it off itself, as a bell does
        const auto hits = [&](int32_t x, int32_t y, int32_t z) {
            const BlockState *state = level.peekBlockPtr(x, y, z);
            const Block *block = state == nullptr ? nullptr : VanillaBlocks::fromIdentifier(state->mName);
            if (block == nullptr)
                return false;
            const BlockState copy = *state;
            actor.setMotion(motion);
            if (!block->onItemHit(owner, level, Vector3i(x, y, z), copy, actor))
                return false;
            broadcastItemActorMove(owner, actor);
            return true;
        };

        Vector3f next = position;

        const int32_t currentY = (int32_t) std::floor(position.y);
        const int32_t currentZ = (int32_t) std::floor(position.z);
        // in the air the box can stand in two blocks at once: a wall next to either one stops it
        const int32_t topY = (int32_t) std::floor(position.y + ITEM_HEIGHT - ITEM_GROUND_PROBE_DEPTH);
        const auto wallAt = [&](int32_t x, int32_t z) -> std::optional<int32_t> {
            for (int32_t y = currentY; y <= topY; ++y) {
                if (blocksItem(level, actor, x, y, z, position.y))
                    return y;
            }
            return std::nullopt;
        };

        if (motion.x != 0.0f) {
            const float candidateX = position.x + motion.x;
            const int32_t wallX = (int32_t) std::floor(candidateX + aheadX);
            if (const std::optional<int32_t> wallY = wallAt(wallX, currentZ)) {
                if (hits(wallX, *wallY, currentZ))
                    return;
                motion.x = 0.0f;
            }
            else
                next.x = candidateX;
        }

        if (motion.z != 0.0f) {
            const float candidateZ = position.z + motion.z;
            const int32_t wallX = (int32_t) std::floor(next.x);
            const int32_t wallZ = (int32_t) std::floor(candidateZ + aheadZ);
            if (const std::optional<int32_t> wallY = wallAt(wallX, wallZ)) {
                if (hits(wallX, *wallY, wallZ))
                    return;
                motion.z = 0.0f;
            }
            else
                next.z = candidateZ;
        }

        next.y = position.y + motion.y;

        const int32_t blockX = (int32_t) std::floor(next.x);
        const int32_t blockZ = (int32_t) std::floor(next.z);
        const int32_t blockY = (int32_t) std::floor(next.y);

        bool solid = level.isSolidAt(blockX, blockY, blockZ);
        float landing = solid ? itemFloor(level, actor, blockX, blockY, blockZ) : 0.0f;
        int32_t landingY = blockY;
        // a fall can cross a low floor such as a snow layer's look in one tick: land on the first one crossed
        if (motion.y < 0.0f) {
            for (int32_t y = (int32_t) std::floor(position.y); y > blockY; --y) {
                if (!level.isSolidAt(blockX, y, blockZ))
                    continue;
                const float floor = itemFloor(level, actor, blockX, y, blockZ);
                if (position.y >= floor && next.y < floor) {
                    solid = true;
                    landing = floor;
                    landingY = y;
                    break;
                }
            }
        }
        const bool lands = motion.y < 0.0f && solid && next.y < landing;
        // the top of the box stops it under a ceiling: its middle inside the ceiling would push it out through the top
        const int32_t headY = (int32_t) std::floor(next.y + ITEM_HEIGHT);
        const bool underCeiling = motion.y > 0.0f && headY > topY && level.isSolidAt(blockX, headY, blockZ);
        if (lands) {
            if (hits(blockX, landingY, blockZ))
                return;
            next.y = landing;
            motion = Vector3f(0.0f, 0.0f, 0.0f);
            actor.setOnGround(true);
        } else if (underCeiling) {
            if (hits(blockX, headY, blockZ))
                return;
            next.y = std::max(position.y, (float) headY - ITEM_HEIGHT);
            motion.y = 0.0f;
        } else if (motion.y > 0.0f && solid) {
            if (hits(blockX, blockY, blockZ))
                return;
            next.y = position.y;
            motion.y = 0.0f;
        } else {
            motion.x *= 1.0f - ITEM_HORIZONTAL_DRAG;
            motion.y *= 1.0f - ITEM_VERTICAL_DRAG;
            motion.z *= 1.0f - ITEM_HORIZONTAL_DRAG;
        }

        actor.setPosition(next);
        actor.setMotion(motion);
        if (lands)
            level.postGameEvent(GameEvents::HIT_GROUND, next, &actor);

        broadcastItemActorMove(owner, actor);
    }

    bool canReachItem(const ServerPlayer &player, const ItemActor &actor, const Vector3f &position) {
        if (!player.isSpawned() || player.isDead() || player.isSpectator() || !player.sharesLevelWith(actor))
            return false;

        const Vector3f playerPosition = player.getPosition();
        const float deltaX = playerPosition.x - position.x;
        const float deltaY = playerPosition.y + 1.0f - position.y;
        const float deltaZ = playerPosition.z - position.z;
        return deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ <= ITEM_PICKUP_RANGE_SQUARED;
    }

    bool tryCollectItem(ServerNetworkHandler &owner, ItemActor &actor, ServerPlayer &player) {
        PlayerInventory &inventory = player.getInventory();
        EventSignal<PlayerPickupItemBeforeEvent> &pickup = owner.getEventBus().before().mPlayerPickupItem;
        const bool checkPickupHooks = pickup.hasSubscribers()
                                      || owner.getScriptEngine().hasSubscribers("before.entityItemPickup");
        const ItemStack &stack = actor.getItem();
        const int pickupCount = checkPickupHooks && !player.isCreative()
                                        ? std::min(freeSpaceFor(inventory, stack), stack.mCount)
                                        : stack.mCount;
        if (pickupCount <= 0)
            return false;

        ItemStack pickedItem = stack;
        pickedItem.mCount = pickupCount;
        if (checkPickupHooks) {
            const uint64_t runtimeId = actor.getRuntimeId();
            const auto stillAvailable = [&] { return owner.getItemEntityByRuntimeId(runtimeId) == &actor; };
            bool cancelled = false;
            if (pickup.hasSubscribers()) {
                PlayerPickupItemBeforeEvent pickupEvent(player, actor, pickedItem);
                pickup.emit(pickupEvent);
                cancelled = pickupEvent.isCancelled();
            }
            if (!stillAvailable())
                return true;
            if (cancelled)
                return false;

            cancelled = owner.getScriptEngine().beforeEntityItemPickup(player, actor, pickedItem);
            if (!stillAvailable())
                return true;
            if (cancelled || !canReachItem(player, actor, actor.getPosition()) || !actor.canPickup())
                return false;

            const ItemStack &current = actor.getItem();
            if (current.isAir() || !PlayerInventory::canStack(pickedItem, current))
                return false;
            pickedItem.mCount = std::min(pickedItem.mCount, current.mCount);
            if (pickedItem.mCount <= 0)
                return false;
        }

        std::vector<int> touchedSlots;
        const int remaining = inventory.addItemPartial(pickedItem, touchedSlots);
        // creative keeps what fits and consumes the rest of the pickup
        const int collectedCount = player.isCreative() ? pickedItem.mCount : pickedItem.mCount - remaining;
        if (collectedCount <= 0)
            return false;
        pickedItem.mCount = collectedCount;
        actor.getItem().mCount -= collectedCount;
        const Vector3f &pickupPosition = actor.getPosition();
        player.getInventoryManager().touchColumn(
                Vector3i((int32_t) std::floor(pickupPosition.x), 0, (int32_t) std::floor(pickupPosition.z)));

        if (actor.getItem().mCount <= 0)
            ItemActorHandler::collect(owner, actor, player);
        else
            ItemActorHandler::refresh(owner, actor);

        for (int slot: touchedSlots)
            player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);

        if (pickedItem.mDefinition != nullptr) {
            EntityItemPickupAfterEvent pickupEvent(player, pickedItem.mDefinition->getIdentifier(), collectedCount);
            owner.getEventBus().after().mEntityItemPickup.emit(pickupEvent);
            owner.getScriptEngine().onEntityItemPickup(player, pickedItem);
        }
        return true;
    }

    void tryPickupItemActor(ServerNetworkHandler &owner, ItemActor &actor, bool usePlayerIndex) {
        if (actor.isRemoved() || !actor.canPickup())
            return;

        const Vector3f position = actor.getPosition();
        if (usePlayerIndex) {
            ServerPlayer *candidate = nullptr;
            bool contested = false;
            owner.forEachPlayerNear(position, std::sqrt(ITEM_PICKUP_RANGE_SQUARED), [&](ServerPlayer &player) {
                if (!contested && canReachItem(player, actor, position)) {
                    contested = candidate != nullptr;
                    candidate = &player;
                }
            });
            // A contested pickup uses the original player order.
            if (!contested) {
                if (candidate != nullptr)
                    tryCollectItem(owner, actor, *candidate);
                return;
            }
        }

        for (auto &entry: owner.getPlayers()) {
            if (canReachItem(entry.second, actor, position) && tryCollectItem(owner, actor, entry.second))
                return;
        }
    }
}

namespace {
    int64_t mergeCell(const Level *level, int32_t x, int32_t y, int32_t z) {
        return ((int64_t) (x & 0x3FFFFF) << 42) ^ ((int64_t) (z & 0x3FFFFF) << 20) ^ ((int64_t) (y & 0xFFF) << 8)
               ^ (int64_t) (reinterpret_cast<uintptr_t>(level) >> 4 & 0xFF);
    }

    // the smaller stack joins the larger one when both fit in one stack; the stack kept takes the longer
    // pickup delay and the younger age
    void mergeItemActors(ServerNetworkHandler &owner) {
        std::vector<std::unique_ptr<ItemActor>> &actors = owner.getItemEntities();
        std::vector<ItemActor *> due;
        for (const std::unique_ptr<ItemActor> &actor: actors) {
            if (!actor->isRemoved() && actor->getAge() > 0 && actor->getAge() % MERGE_INTERVAL == 0)
                due.push_back(actor.get());
        }
        if (due.empty())
            return;

        // the items by cell, chained in the order of the list through tables kept from one tick to the
        // next: nothing is allocated per cell
        struct Slot {
            int64_t mCell;
            int32_t mFirst;
            int32_t mLast;
        };
        thread_local std::vector<Slot> slots;
        thread_local std::vector<int32_t> nextInCell;
        size_t capacity = 64;
        while (capacity < actors.size() * 2)
            capacity <<= 1;
        slots.assign(capacity, Slot{0, -1, -1});
        nextInCell.assign(actors.size(), -1);
        const auto slotOf = [&](int64_t cell) -> Slot & {
            size_t at = (size_t) ((uint64_t) cell * 0x9E3779B97F4A7C15ull >> 32) & (capacity - 1);
            while (slots[at].mFirst >= 0 && slots[at].mCell != cell)
                at = (at + 1) & (capacity - 1);
            return slots[at];
        };
        for (size_t index = 0; index < actors.size(); ++index) {
            const ItemActor &actor = *actors[index];
            if (actor.isRemoved())
                continue;
            const Vector3f &position = actor.getPosition();
            const int64_t cell = mergeCell(&owner.getLevelFor(actor), (int32_t) std::floor(position.x),
                                           (int32_t) std::floor(position.y), (int32_t) std::floor(position.z));
            Slot &slot = slotOf(cell);
            if (slot.mFirst < 0) {
                slot.mCell = cell;
                slot.mFirst = (int32_t) index;
            } else {
                nextInCell[(size_t) slot.mLast] = (int32_t) index;
            }
            slot.mLast = (int32_t) index;
        }

        const float reach = MERGE_REACH + ITEM_HALF_WIDTH * 2.0f;
        for (ItemActor *self: due) {
            if (self->isRemoved())
                continue;

            const Level *level = &owner.getLevelFor(*self);
            const Vector3f origin = self->getPosition();
            const int32_t minX = (int32_t) std::floor(origin.x - reach), maxX = (int32_t) std::floor(origin.x + reach);
            const int32_t minY = (int32_t) std::floor(origin.y - MERGE_REACH - ITEM_HEIGHT);
            const int32_t maxY = (int32_t) std::floor(origin.y + MERGE_REACH + ITEM_HEIGHT);
            const int32_t minZ = (int32_t) std::floor(origin.z - reach), maxZ = (int32_t) std::floor(origin.z + reach);
            bool merged = false;
            for (int32_t x = minX; x <= maxX && !merged; ++x) {
                for (int32_t y = minY; y <= maxY && !merged; ++y) {
                    for (int32_t z = minZ; z <= maxZ && !merged; ++z) {
                        const Slot &cell = slotOf(mergeCell(level, x, y, z));
                        for (int32_t link = cell.mFirst; link >= 0; link = nextInCell[(size_t) link]) {
                            ItemActor *other = actors[(size_t) link].get();
                            if (other == self || other->isRemoved() || &owner.getLevelFor(*other) != level)
                                continue;

                            const Vector3f &at = other->getPosition();
                            if (std::fabs(at.x - origin.x) > reach || std::fabs(at.z - origin.z) > reach
                                || at.y > origin.y + ITEM_HEIGHT + MERGE_REACH
                                || at.y + ITEM_HEIGHT < origin.y - MERGE_REACH)
                                continue;

                            const ItemStack &mine = self->getItem();
                            const ItemStack &theirs = other->getItem();
                            if (mine.isAir() || theirs.isAir() || !PlayerInventory::canStack(mine, theirs)
                                || mine.mCount + theirs.mCount > PlayerInventory::getMaxStackSize(mine))
                                continue;

                            ItemActor *kept = theirs.mCount >= mine.mCount ? other : self;
                            ItemActor *gone = kept == other ? self : other;
                            EventSignal<ItemMergeBeforeEvent> &merge = owner.getEventBus().before().mItemMerge;
                            if (merge.hasSubscribers()) {
                                ItemMergeBeforeEvent event(*gone, *kept);
                                merge.emit(event);
                                if (event.isCancelled() || gone->isRemoved() || kept->isRemoved())
                                    continue;
                            }
                            ItemStack stack = kept->getItem();
                            stack.mCount += gone->getItem().mCount;
                            kept->setItem(stack);
                            kept->setPickupDelay(std::max(kept->getPickupDelay(), gone->getPickupDelay()));
                            kept->setAge(std::min(kept->getAge(), gone->getAge()));
                            gone->setRemoved(true);
                            owner._broadcastEntityEvent(*kept, ACTOR_EVENT_UPDATE_STACK_SIZE, stack.mCount);
                            // one merge a look, as the game: the stack kept looks again 25 ticks on
                            merged = true;
                            break;
                        }
                    }
                }
            }
        }
    }
}

ItemActor *ItemActorHandler::dropItem(ServerNetworkHandler &owner, Level &level, Vector3f position,
                                      const ItemStack &item, Vector3f motion, int pickupDelay) {
    if (item.isAir() || item.mCount <= 0)
        return nullptr;

    std::optional<ItemStack> replacement;
    EventSignal<ItemSpawnBeforeEvent> &spawn = owner.getEventBus().before().mItemSpawn;
    if (spawn.hasSubscribers()) {
        ItemStack &spawned = replacement.emplace(item);
        ItemSpawnBeforeEvent event(level, position, spawned);
        spawn.emit(event);
        if (event.isCancelled() || spawned.isAir() || spawned.mCount <= 0)
            return nullptr;
    }

    std::unique_ptr<ItemActor> actor(new ItemActor(owner.allocateRuntimeId(), replacement ? *replacement : item));
    actor->setUniqueId(owner.allocateActorUniqueId());
    actor->moveToLevel(level);
    actor->getItem().mUsingNetId = false;
    actor->getItem().mNetId = 0;
    actor->setPosition(position);
    actor->setMotion(motion);
    actor->setPickupDelay(pickupDelay);
    actor->resetFallDistance();

    ItemActor *result = actor.get();
    owner.getItemEntities().push_back(std::move(actor));

    const uint64_t runtimeId = result->getRuntimeId();
    const NetworkHandler &network = owner.getNetworkHandler();
    const bool sendsCanRunCallbacks = network.hasSendHook() || network.hasOutboundFilter();
    if (dropBatch != nullptr && &dropBatch->mOwner == &owner && !sendsCanRunCallbacks)
        dropBatch->mHeld.insert(runtimeId);
    else
        broadcastItemActorSpawn(owner, *result);

    if (sendsCanRunCallbacks)
        result = owner.getItemEntityByRuntimeId(runtimeId);
    ScriptEngine &script = owner.getScriptEngine();
    if (result != nullptr && script.hasSubscribers("after.entitySpawn")) {
        script.onEntitySpawn(*result);
        return owner.getItemEntityByRuntimeId(runtimeId);
    }
    return result;
}

ItemActorHandler::DropBatch::DropBatch(ServerNetworkHandler &owner) : mOwner(owner), mOuter(dropBatch) {
    dropBatch = this;
}

ItemActorHandler::DropBatch::~DropBatch() {
    dropBatch = mOuter;
    if (mHeld.empty())
        return;

    // by id: a listener can erase an item dropped since; the ones the next explosions destroyed are never shown
    std::unordered_map<const Level *, std::unordered_map<int64_t, std::vector<const ItemActor *>>> places;
    for (const std::unique_ptr<ItemActor> &item: mOwner.getItemEntities()) {
        if (item->isRemoved() || !mHeld.contains(item->getRuntimeId()))
            continue;
        const Vector3f &position = item->getPosition();
        const int32_t x = (int32_t) std::floor(position.x) >> 4;
        const int32_t z = (int32_t) std::floor(position.z) >> 4;
        const Level &level = mOwner.getLevelFor(*item);
        if (level.isChunkPopulated(x, z))
            places[&level][ChunkStreamHandler::packChunk(x, z)].push_back(item.get());
    }
    for (const auto &[level, columns]: places) {
        for (const auto &[column, items]: columns)
            showDropsOfColumn(mOwner, column, items);
    }
}

void ItemActorHandler::collect(ServerNetworkHandler &owner, ItemActor &item, const Actor &collector) {
    TakeItemActorPacket take;
    take.mItemRuntimeActorId = item.getRuntimeId();
    take.mRuntimeActorId = collector.getRuntimeId();

    item.setRemoved(true);
    sendToItemViewers(owner, item, take);
}

void ItemActorHandler::refresh(ServerNetworkHandler &owner, const ItemActor &item) {
    broadcastItemActorRemove(owner, item);
    broadcastItemActorSpawn(owner, item);
}

void ItemActorHandler::teleport(ServerNetworkHandler &owner, Level &level, ItemActor &item, const Vector3f &position) {
    if (item.mRemoving || item.isRemoved())
        return;
    item.teleport(position);

    const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
    const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
    const int64_t column = ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
    if (owner.getWorldOf(level).getActorLoadedChunks(level.getDimensionType()).count(column) != 0) {
        broadcastItemActorMove(owner, item, true);
        return;
    }

    // kept in the saved entities of its column until the column loads, as other actors are
    if (level.isStorageOpen()) {
        std::vector<Tag> entities = level.loadEntities(chunkX, chunkZ);
        entities.push_back(item.saveNbt());
        level.saveEntities(chunkX, chunkZ, entities);
    }

    removeItems(owner, {&item}, false);
    level.releaseChunkIfUnused(chunkX, chunkZ);
}

void ItemActorHandler::sendItemActorsTo(ServerNetworkHandler &owner, ServerPlayer &player) {
    for (const std::unique_ptr<ItemActor> &actor: owner.getItemEntities()) {
        if (!actor->isRemoved())
            showItemActorTo(owner, player, *actor);
    }
}

void ItemActorHandler::indexForViewers(ServerNetworkHandler &owner) {
    viewerIndexReady = false;
    indexedItems.clear();
    indexedItems.reserve(owner.getItemEntities().size());
    changedItems.clear();
    for (const std::unique_ptr<ItemActor> &actor: owner.getItemEntities()) {
        if (actor->isRemoved())
            continue;

        const Vector3f &position = actor->getPosition();
        const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
        const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
        const int64_t column = ChunkStreamHandler::packChunk(chunkX, chunkZ);
        const bool populated = owner.getLevelFor(*actor).isChunkPopulated(chunkX, chunkZ);
        const IndexedItem indexed{actor.get(), column, populated};
        indexedItems.push_back(indexed);
        const uint32_t world = actor->getWorldId();
        const DimensionType dimension = actor->getDimension();
        if (!actor->mVisibilityIndexed || actor->mLastVisibilityColumn != column || actor->mLastVisibilityWorld != world
            || actor->mLastVisibilityDimension != dimension || actor->mLastVisibilityPopulated != populated) {
            changedItems.push_back(indexed);
            actor->mVisibilityIndexed = true;
            actor->mLastVisibilityColumn = column;
            actor->mLastVisibilityWorld = world;
            actor->mLastVisibilityDimension = dimension;
            actor->mLastVisibilityPopulated = populated;
        }
    }

    // a send callback can change the item list before the first viewer lookup
    const auto &network = owner.getNetworkHandler();
    if (network.hasSendHook() || network.hasOutboundFilter() || (indexedItems.empty() && !itemsById.empty()))
        ensureViewerIndex();
}

bool ItemActorHandler::viewerNeedsRefresh(ServerNetworkHandler &owner, ServerPlayer &player) {
    const NetworkHandler &network = owner.getNetworkHandler();
    if (!player.isSpawned() || network.hasSendHook() || network.hasOutboundFilter()) {
        player.mItemView.mValid = false;
        return true;
    }

    ServerPlayer::ItemView view;
    view.mWorld = player.getWorldId();
    view.mDimension = player.getDimension();
    const Vector3f &position = player.getPosition();
    view.mChunkX = (int32_t) std::floor(position.x) >> 4;
    view.mChunkZ = (int32_t) std::floor(position.z) >> 4;
    view.mValid = true;
    const ServerPlayer::ItemView &old = player.mItemView;
    if (!player.mItemViewChunksDirty && old.mValid && view.mWorld == old.mWorld && view.mDimension == old.mDimension
        && view.mChunkX == old.mChunkX && view.mChunkZ == old.mChunkZ)
        return false;

    const int32_t radius = ServerPlayer::ItemView::RADIUS;
    const int32_t width = ServerPlayer::ItemView::WIDTH;
    for (const int64_t column: player.getSentChunks()) {
        const int64_t x = (int64_t) ChunkStreamHandler::unpackChunkX(column) - view.mChunkX + radius;
        const int64_t z = (int64_t) ChunkStreamHandler::unpackChunkZ(column) - view.mChunkZ + radius;
        if (x >= 0 && x < width && z >= 0 && z < width)
            view.mSentColumns.set((size_t) (x * width + z));
    }
    player.mItemViewChunksDirty = false;
    if (view == old)
        return false;
    player.mItemView = view;
    return true;
}

void ItemActorHandler::updateChangedItemsForViewer(ServerNetworkHandler &owner, ServerPlayer &player) {
    auto &visible = player.getVisibleActors();
    for (const IndexedItem &item: changedItems) {
        const uint64_t id = item.mActor->getRuntimeId();
        if (canSeeIndexedItem(player, item)) {
            if (visible.insert(id).second)
                spawnItemActorTo(owner, player, *item.mActor);
        } else if (visible.erase(id) != 0) {
            removeItemActorFrom(owner, player, *item.mActor);
        }
    }
}

void ItemActorHandler::hideIfOutOfView(ServerNetworkHandler &owner, ServerPlayer &player, uint64_t runtimeId) {
    ensureViewerIndex();
    const auto found = itemsById.find(runtimeId);
    if (found == itemsById.end())
        return;

    const IndexedItem &item = found->second;
    const NetworkHandler &network = owner.getNetworkHandler();
    const bool visible = network.hasSendHook() || network.hasOutboundFilter()
                         ? owner.canPlayerSeeActor(player, *item.mActor)
                         : canSeeIndexedItem(player, item);
    if (visible)
        return;

    player.getVisibleActors().erase(runtimeId);
    removeItemActorFrom(owner, player, *item.mActor);
}

void ItemActorHandler::showColumnTo(ServerNetworkHandler &owner, ServerPlayer &player, int32_t chunkX,
                                    int32_t chunkZ) {
    const int64_t column = ChunkStreamHandler::packChunk(chunkX, chunkZ);
    ensureViewerIndex();
    const auto bucket = itemsByColumn.find(column);
    if (bucket == itemsByColumn.end())
        return;

    const NetworkHandler &network = owner.getNetworkHandler();
    if (network.hasSendHook() || network.hasOutboundFilter()) {
        for (const ItemActor *actor: bucket->second)
            showItemActorTo(owner, player, *actor);
        return;
    }

    // Items in this column share the same range and chunk tests for the viewer's level.
    const Vector3f chunkOrigin((float) chunkX * 16.0f, 0.0f, (float) chunkZ * 16.0f);
    if (!player.isSpawned() || !player.getSentChunks().contains(column)
        || !ChunkStreamHandler::isInActorRange(player.getPosition(), chunkOrigin)
        || !owner.getLevelFor(player).isChunkPopulated(chunkX, chunkZ))
        return;

    for (const ItemActor *actor: bucket->second) {
        if (player.sharesLevelWith(*actor) && player.getVisibleActors().insert(actor->getRuntimeId()).second)
            spawnItemActorTo(owner, player, *actor);
    }
}

void ItemActorHandler::tickItemActors(ServerNetworkHandler &owner) {
    std::vector<std::unique_ptr<ItemActor>> &actors = owner.getItemEntities();

    const auto &before = owner.getEventBus().before();
    const auto &after = owner.getEventBus().after();
    const ScriptEngine &script = owner.getScriptEngine();
    const NetworkHandler &network = owner.getNetworkHandler();
    // Callbacks can move a player while items are being processed.
    const bool usePlayerIndex = !before.mPlayerPickupItem.hasSubscribers() && !after.mEntityItemPickup.hasSubscribers()
                                && !before.mItemDespawn.hasSubscribers() && !before.mWorldSound.hasSubscribers()
                                && !network.hasSendHook() && !network.hasOutboundFilter()
                                && !script.hasSubscribers("before.entityItemPickup")
                                && !script.hasSubscribers("after.entityItemPickup");

    std::vector<ItemActor *> gone;
    // by index: a pickup handler can drop an item (the vector grows) or move one out of it
    for (size_t index = 0; index < actors.size();) {
        ItemActor &actor = *actors[index];
        if (actor.mRemoving) {
            ++index;
            continue;
        }

        actor.tick();
        if (isInFire(owner, actor) && !isFireResistant(actor.getItem()))
            actor.setRemoved(true);

        if (!actor.isRemoved()) {
            const Vector3f previous = actor.getPosition();
            moveItemActor(owner, actor);

            // same cell: the block under it was checked just above
            if (!sameBlock(previous, actor.getPosition()) && isInFire(owner, actor)
                && !isFireResistant(actor.getItem()))
                actor.setRemoved(true);
        }

        tryPickupItemActor(owner, actor, usePlayerIndex);

        // erased by a handler: the next one took its place
        if (index >= actors.size() || actors[index].get() != &actor)
            continue;

        bool expired = !actor.isRemoved() && actor.isExpired() && despawns(actor.getItem());
        if (expired) {
            EventSignal<ItemDespawnBeforeEvent> &despawn = owner.getEventBus().before().mItemDespawn;
            if (despawn.hasSubscribers()) {
                ItemDespawnBeforeEvent event(actor);
                despawn.emit(event);
                if (index >= actors.size() || actors[index].get() != &actor)
                    continue;
                if (event.isCancelled()) {
                    actor.setAge(0);
                    expired = false;
                }
            }
        }
        if (actor.isRemoved() || expired) {
            actor.setRemoved(true);
            gone.push_back(&actor);
        }

        ++index;
    }

    removeItems(owner, gone, true);
    mergeItemActors(owner);
}

ItemActor *ItemActorHandler::restoreItem(ServerNetworkHandler &owner, Level &level, const Tag &data,
                                         std::unordered_set<int64_t> *loadedIds) {
    std::unique_ptr<ItemActor> actor(new ItemActor(owner.allocateRuntimeId(), ItemStack::air()));
    actor->loadNbt(data, owner.getCodecContext());
    if (actor->getItem().isAir() || actor->getItem().mCount <= 0)
        return nullptr;

    if (loadedIds != nullptr) {
        if (loadedIds->contains(actor->getUniqueId()))
            return nullptr;
    } else {
        for (const auto &existing: owner.getItemEntities()) {
            if (existing->getUniqueId() == actor->getUniqueId())
                return nullptr;
        }
    }

    if (!actor->hasAssignedUniqueId() || owner.isPlayerUniqueId(actor->getUniqueId()))
        actor->setUniqueId(owner.allocateActorUniqueId());

    actor->moveToLevel(level);
    actor->getItem().mUsingNetId = false;
    actor->getItem().mNetId = 0;

    ItemActor *result = actor.get();
    owner.getItemEntities().push_back(std::move(actor));

    if (loadedIds != nullptr)
        loadedIds->insert(result->getUniqueId());
    const uint64_t runtimeId = result->getRuntimeId();
    const NetworkHandler &network = owner.getNetworkHandler();
    const bool sendsCanRunCallbacks = network.hasSendHook() || network.hasOutboundFilter();
    broadcastItemActorSpawn(owner, *result);

    if (sendsCanRunCallbacks)
        result = owner.getItemEntityByRuntimeId(runtimeId);
    ScriptEngine &script = owner.getScriptEngine();
    if (result != nullptr && (script.hasSubscribers("after.entitySpawn") || script.hasSubscribers("after.entityLoad"))) {
        script.onEntitySpawn(*result, "Loaded");
        result = owner.getItemEntityByRuntimeId(runtimeId);
        if (result == nullptr)
            return nullptr;
        script.onEntityLoad(*result);
        return owner.getItemEntityByRuntimeId(runtimeId);
    }
    return result;
}

namespace {
    bool isItemInChunk(const ItemActor &item, const Level &level, int32_t chunkX, int32_t chunkZ) {
        const Vector3f &position = item.getPosition();
        return !item.isRemoved() && item.isIn(level) && ((int32_t) std::floor(position.x) >> 4) == chunkX
               && ((int32_t) std::floor(position.z) >> 4) == chunkZ;
    }
}

void ItemActorHandler::saveItemsInChunk(ServerNetworkHandler &owner, Level &level, int32_t chunkX, int32_t chunkZ,
                                        std::vector<Tag> &out) {
    for (const std::unique_ptr<ItemActor> &actor: owner.getItemEntities()) {
        if (isItemInChunk(*actor, level, chunkX, chunkZ))
            out.push_back(actor->saveNbt());
    }
}

void ItemActorHandler::unloadItemsInChunk(ServerNetworkHandler &owner, Level &level, int32_t chunkX, int32_t chunkZ) {
    std::vector<ItemActor *> unloaded;
    for (const std::unique_ptr<ItemActor> &actor: owner.getItemEntities()) {
        if (!actor->mRemoving && isItemInChunk(*actor, level, chunkX, chunkZ))
            unloaded.push_back(actor.get());
    }
    removeItems(owner, unloaded, false);
}

void ItemActorHandler::removeItems(ServerNetworkHandler &owner, const std::vector<ItemActor *> &items,
                                   bool eraseStorage) {
    if (items.empty())
        return;

    std::vector<std::unique_ptr<ItemActor>> removed;
    removed.reserve(items.size());
    // keep the entire batch in the list until its before callbacks have run
    for (ItemActor *item: items)
        item->mRemoving = true;
    struct RemovalGuard {
        const std::vector<ItemActor *> &mItems;
        ~RemovalGuard() {
            for (ItemActor *item: mItems)
                item->mRemoving = false;
        }
    } guard{items};
    for (ItemActor *item: items) {
        const bool wasRemoved = item->isRemoved();
        item->setRemoved(false);
        try {
            owner.notifyEntityRemoving(*item);
        } catch (...) {
            item->setRemoved(wasRemoved);
            throw;
        }
        item->setRemoved(true);
        if (eraseStorage)
            owner.getLevelFor(*item).eraseEntity(item->getUniqueId());
    }

    // removals are in list order; handles stay alive across sends after the list is compacted
    std::vector<std::unique_ptr<ItemActor>> &actors = owner.getItemEntities();
    size_t kept = 0;
    for (size_t index = 0; index < actors.size(); ++index) {
        if (removed.size() < items.size() && actors[index].get() == items[removed.size()]) {
            removed.push_back(std::move(actors[index]));
            continue;
        }
        if (kept != index)
            actors[kept] = std::move(actors[index]);
        ++kept;
    }
    actors.resize(kept);
    for (const std::unique_ptr<ItemActor> &item: removed) {
        broadcastItemActorRemove(owner, *item);
        owner.getScriptEngine().onEntityRemove(*item);
    }
}
