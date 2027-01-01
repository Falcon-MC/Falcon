#include "Network/Handler/BlockActionHandler.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include "World/Item/FarmSeedItem.h"
#include "World/Level/Block/CropBlock.h"
#include "World/Item/ItemProperties.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/Components/BlockPlacementComponent.h"
#include "World/Level/Block/Components/PlacementOrientation.h"
#include "World/Level/Block/BlockPrecipitation.h"
#include "World/Level/Block/LiquidView.h"
#include "World/Level/Block/SnowLayerBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/DataDrivenBlockActor.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockPickItem.h"
#include "Core/Math/MathConstants.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Containers/Managers/Models/BlockContainerManagerModel.h"
#include "World/Actor/Definition/BlockSensor.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Player/ExperienceValues.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Item/ItemData.h"
#include "World/Item/VanillaItems.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "Server/PlayerAccess.h"
#include "Server/PropertiesSettings.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Item/BucketItem.h"
#include "World/Item/SpawnEggItem.h"
#include "World/Item/StringToItemParser.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Network/Handler/InteractionSight.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginBlock.h"
#include "Falcon/Plugin/PluginPackets.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Packets/ActorEventPacket.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/UpdateBlockPacket.h"
#include "Protocol/Packets/UpdateSubChunkBlocksPacket.h"
#include "Protocol/Packets/BlockActorDataPacket.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/PlacedBlockAliases.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "Core/Math/VectorMath.h"
#include "Core/Event/EventBus.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/CoralBlock.h"

#include <algorithm>
#include <map>
#include <typeinfo>
#include <unordered_map>
#include <vector>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>

namespace {
    const float MOVEMENT_BLOCK_RANGE = 3.0f;

    // the container of a pack block's minecraft:block_entity opens as a chest does
    bool openDataDrivenContainer(ServerNetworkHandler &owner, ServerPlayer &player, Level &level,
                                 const Vector3i &position, const BlockState &state) {
        DataDrivenBlockActor *actor = DataDrivenBlockActor::attach(level, position, state);
        if (actor == nullptr || actor->getContainer() == nullptr)
            return false;
        actor->unpackLoot(owner);
        BlockContainerManagerModel model(ContainerType::Container);
        return model.open(owner, player, position);
    }

    // the sound and particle packets plugins may filter; null for any other packet
    EventSignal<WorldEffectBeforeEvent> *worldEffectSignal(ServerNetworkHandler &owner, const Packet &packet) {
        BeforeEvents &before = owner.getEventBus().before();
        switch (packet.getId()) {
            case MinecraftPacketIds::PlaySound:
            case MinecraftPacketIds::LevelSoundEvent:
                return &before.mWorldSound;
            case MinecraftPacketIds::SpawnParticleEffect:
            case MinecraftPacketIds::LevelEventGeneric:
                return &before.mWorldParticle;
            case MinecraftPacketIds::LevelEvent: {
                const int32_t id = static_cast<const LevelEventPacket &>(packet).mEventId;
                if ((1000 <= id && id <= 1066) || (3512 <= id && id <= 3515))
                    return &before.mWorldSound;
                if ((id & 0x4000) != 0 || (2000 <= id && id <= 2040) || id == 3510 || id == 3511
                    || (3603 <= id && id <= 3614) || id == LevelEventPacket::ParticleSmashAttackGroundDust)
                    return &before.mWorldParticle;
                return nullptr;
            }
            default:
                return nullptr;
        }
    }

    // the client is sent the real block; plugins filtering the packets may hold this one back: they follow it then
    void forgetShownBlock(const NetworkHandler &network, ServerPlayer &player, const UpdateBlockPacket &update) {
        if (!network.hasOutboundFilter())
            player.getShownBlocks().forget(update.mBlockPosition, update.mDataLayer);
    }

    int64_t blockViewerColumn(const Vector3f &position) {
        const int32_t chunkX = (int32_t) std::floor(position.x) >> 4;
        const int32_t chunkZ = (int32_t) std::floor(position.z) >> 4;
        return (int64_t) (((uint64_t) chunkX << 32) | (uint32_t) chunkZ);
    }

    bool watchesBlockColumn(ServerPlayer &player, const Level &level, int64_t column) {
        return player.getWorldId() == level.getWorldId() && player.getDimension() == level.getDimensionType()
               && player.getSentChunks().count(column) != 0;
    }

    struct ColumnViewers {
        std::vector<std::reference_wrapper<const NetworkIdentifier>> mIds;
        std::vector<ServerPlayer *> mPlayers;
        std::vector<UpdateBlockPacket> mHeldUpdates;
    };

    thread_local ServerNetworkHandler *viewerBatchOwner = nullptr;
    thread_local bool viewerBatchHoldsUpdates = false;
    thread_local std::unordered_map<const Level *, std::unordered_map<int64_t, ColumnViewers>> viewerBatchColumns;

    // the client takes many blocks in one packet, a sub-chunk each
    std::map<int32_t, UpdateSubChunkBlocksPacket> bySubChunk(const std::vector<UpdateBlockPacket> &updates) {
        std::map<int32_t, UpdateSubChunkBlocksPacket> packets;
        for (const UpdateBlockPacket &update: updates) {
            const Vector3i &position = update.mBlockPosition;
            const auto [found, added] = packets.try_emplace(position.y >> 4);
            UpdateSubChunkBlocksPacket &packet = found->second;
            if (added)
                packet.mPosition = Vector3i(position.x & ~15, position.y & ~15, position.z & ~15);

            BlockChangeEntry entry;
            entry.mPosition = position;
            entry.mRuntimeId = update.mRuntimeId;
            entry.mUpdateFlags = update.mFlags;
            (update.mDataLayer == 0 ? packet.mStandardBlocks : packet.mExtraBlocks).push_back(entry);
        }
        return packets;
    }

    void sendHeldUpdates(ServerNetworkHandler &owner, ColumnViewers &viewers) {
        if (viewers.mHeldUpdates.empty())
            return;

        const std::vector<UpdateBlockPacket> updates = std::exchange(viewers.mHeldUpdates, {});
        NetworkHandler &network = owner.getNetworkHandler();
        for (ServerPlayer *viewer: viewers.mPlayers) {
            if (!viewer->getShownBlocks().isEmpty()) {
                for (const UpdateBlockPacket &update: updates)
                    forgetShownBlock(network, *viewer, update);
            }
            if (std::any_of(updates.begin(), updates.end(), [&](const UpdateBlockPacket &update) {
                    const Vector3i &position = update.mBlockPosition;
                    return BlockActionHandler::isNearPlayer(*viewer, Vector3f((float) position.x + 0.5f,
                                                                              (float) position.y + 0.5f,
                                                                              (float) position.z + 0.5f));
                }))
                viewer->awaitMovementChange();
        }

        for (const auto &[y, packet]: bySubChunk(updates))
            network.sendToMany(viewers.mIds, packet, owner.getCodecContext());
    }

    ColumnViewers *findBlockViewers(ServerNetworkHandler &owner, Level &level, int64_t column) {
        if (viewerBatchOwner != &owner)
            return nullptr;

        auto [it, inserted] = viewerBatchColumns[&level].try_emplace(column);
        ColumnViewers &viewers = it->second;
        if (inserted) {
            for (auto &entry: owner.getPlayers()) {
                if (!watchesBlockColumn(entry.second, level, column))
                    continue;
                viewers.mIds.emplace_back(entry.first);
                viewers.mPlayers.push_back(&entry.second);
            }
        }
        return &viewers;
    }

    const double BREAK_SPEED_CHANGE_EPSILON = 0.0001;
    const double BREAK_PROGRESS_EPSILON = 0.000001;
    // progress counts server ticks from the tick after the start, not input ticks:
    // a client-predicted destroy can arrive up to this many ticks early
    const int64_t BREAK_TICK_TOLERANCE = 2;
    constexpr int32_t JAVA_MINING_EFFECTS_PROTOCOL = 2259;
    const float REACH_MAX_DIFF = 6.0f;
    const uint64_t RIGHT_CLICK_DEDUP_MICROSECONDS = 100000;

    bool isPlacementIgnoredActor(const std::string &identifier) {
        return identifier == "minecraft:xp_orb" || identifier == "minecraft:item"
               || identifier == "minecraft:area_effect_cloud" || identifier == "minecraft:fireworks_rocket"
               || identifier == "minecraft:painting";
    }

    AxisAlignedBB actorBox(const Vector3f &position, const ActorSize &size) {
        const float half = size.mWidth * 0.5f;
        return AxisAlignedBB(position.x - half, position.y, position.z - half, position.x + half,
                             position.y + size.mHeight, position.z + half);
    }


    float toolSpeedMultiplier(BlockToolTier tier) {
        switch (tier) {
            case BlockToolTier::Wooden:
                return 2.0f;
            case BlockToolTier::Stone:
                return 4.0f;
            case BlockToolTier::Iron:
                return 6.0f;
            case BlockToolTier::Diamond:
                return 8.0f;
            case BlockToolTier::Netherite:
                return 9.0f;
            case BlockToolTier::Gold:
                return 12.0f;
            default:
                return 1.0f;
        }
    }

    bool hasEyesInWater(Level &level, const ServerPlayer &player) {
        const ActorFlags &flags = player.getFlags();
        return LiquidBlocksFetch::at(level, player.getPosition(),
                                     flags.get(ActorFlag::Swimming) || flags.get(ActorFlag::Gliding)
                                             || flags.get(ActorFlag::Crawling),
                                     flags.get(ActorFlag::Sneaking) ? MovementPhysics::PLAYER_SNEAKING_HEIGHT
                                                                    : MovementPhysics::PLAYER_HEIGHT,
                                     player.getScale())
                .eyeSubmerged;
    }

    bool matchesToolTier(const BlockData &block, const ItemData *item) {
        return item != nullptr && block.mToolType != BlockToolType::None
               && (int32_t) item->mToolType == (int32_t) block.mToolType
               && item->mToolTier >= (int32_t) block.mToolTier;
    }

    bool canHarvestWith(const BlockData &block, bool matchesTool, const Item *type) {
        return block.mToolType == BlockToolType::None || block.mHandHarvest || matchesTool
               || (type != nullptr && type->canDestroySpecial(block.mIdentifier));
    }

    // with a level, this tick's airborne and in-water slowdowns; without one the fastest the break can take
    double calculateBreakSeconds(ServerPlayer &player, const BlockState &state, Level *level = nullptr) {
        const BlockData *blockData = BlockDataTable::find(state.mName.c_str());
        const CustomBlockDefinition *customBlock = blockData == nullptr
                                                           ? CustomContentRegistry::getInstance().findBlock(state.mName)
                                                           : nullptr;
        if (blockData == nullptr && customBlock == nullptr) {
            return 0.05;
        }

        if (player.isCreative())
            return 0.0;

        const ItemStack &heldItem = player.getInventory().getItemInHand();
        const std::string heldIdentifier = heldItem.isAir() || heldItem.mDefinition == nullptr
                                                   ? std::string()
                                                   : heldItem.mDefinition->getIdentifier();
        const double blockHardness = customBlock != nullptr
                                             ? customBlock->traitsOf(state.getHash()).hardnessFor(heldIdentifier)
                                             : blockData->mHardness;
        if (blockHardness < 0.0)
            return -1.0;

        const ItemData *itemData = heldIdentifier.empty() ? nullptr : ItemDataTable::find(heldIdentifier);

        bool customUseEfficiency = false;
        int32_t customSpeed = 0;
        if (itemData == nullptr && !heldIdentifier.empty())
            customSpeed = CustomContentRegistry::getInstance().getDiggerSpeed(heldIdentifier, state,
                                                                              customUseEfficiency);
        const bool customTool = customSpeed > 0;
        const Item *heldType = itemData == nullptr ? nullptr : VanillaItems::fromIdentifier(heldIdentifier);
        float itemSpeed = 1.0f;
        const bool itemDefinesSpeed = heldType != nullptr && blockData != nullptr
                                      && heldType->getDestroySpeed(blockData->mIdentifier, itemSpeed);

        const bool matchesTool = customTool || (blockData != nullptr && matchesToolTier(*blockData, itemData));
        const bool canHarvest = blockData == nullptr || canHarvestWith(*blockData, matchesTool, heldType);

        double seconds = canHarvest ? blockHardness * 1.5 : blockHardness * 5.0;

        float speedMultiplier = 1.0f;
        const bool correctTool = matchesTool || itemDefinesSpeed;

        if (itemDefinesSpeed)
            speedMultiplier = itemSpeed;
        else if (correctTool)
            speedMultiplier = customTool ? (float) customSpeed
                                         : toolSpeedMultiplier(
                                                   (BlockToolTier) (itemData == nullptr ? 0 : itemData->mToolTier));

        const int32_t efficiencyLevel = ItemEnchantments::getLevel(heldItem, EnchantmentIds::EFFICIENCY);
        if (correctTool && canHarvest && efficiencyLevel > 0 && (!customTool || customUseEfficiency))
            speedMultiplier += (float) (efficiencyLevel * efficiencyLevel + 1);

        const MobEffectInstance *haste = player.getEffect(MobEffectId::Haste);
        const MobEffectInstance *fatigue = player.getEffect(MobEffectId::MiningFatigue);
        const MobEffectInstance *conduit = player.getEffect(MobEffectId::ConduitPower);
        const bool legacyEffects = player.getCodec() != nullptr
                                   && player.getCodec()->getProtocolVersion() < JAVA_MINING_EFFECTS_PROTOCOL;

        int32_t hasteLevel = haste == nullptr ? 0 : haste->level();
        if (conduit != nullptr)
            hasteLevel = std::max(hasteLevel, conduit->level());

        // older clients apply both the dig-speed attribute and the separate effect bonus
        if (hasteLevel > 0) {
            speedMultiplier *= 1.0 + 0.2 * (double) hasteLevel;
            if (legacyEffects)
                speedMultiplier *= std::pow(1.2, (double) hasteLevel);
        }
        if (fatigue)
            speedMultiplier *= std::pow(legacyEffects ? 0.21 : 0.3, (double) fatigue->level());

        seconds /= (double) speedMultiplier;
        if (level == nullptr)
            return seconds;

        // the client's rate this tick: no grace after landing
        if (player.isRiding() || (!player.isOnGround() && !player.isFlying()))
            seconds *= 5.0;

        const bool hasAquaAffinity = ItemEnchantments::getLevel(
                                             player.getInventory().getArmor(PlayerInventory::ARMOR_HEAD),
                                             EnchantmentIds::AQUA_AFFINITY)
                                     > 0;
        if (!hasAquaAffinity && hasEyesInWater(*level, player))
            seconds *= 5.0;

        return seconds;
    }

    double calculateBreakProgressPerTick(Level &level, ServerPlayer &player, const BlockState &state) {
        const double seconds = calculateBreakSeconds(player, state, &level);
        if (seconds < 0.0)
            return 0.0;
        if (seconds <= 0.0)
            return 1.0;

        return 1.0 / (seconds * 20.0);
    }

    // the fastest the break can take: the state at the finish would hold a jump or a step into water on the last tick
    // to a 5x time; those slowdowns already count through the progress, added each tick at that tick's rate
    int64_t expectedBreakTicks(ServerPlayer &player, const BlockState &state) {
        const double seconds = calculateBreakSeconds(player, state);
        if (seconds < 0.0)
            return std::numeric_limits<int64_t>::max();

        const double ticks = std::ceil(seconds * 20.0) - 1.0;
        return std::max<int64_t>(0, (int64_t) ticks);
    }

    bool finiteClickPosition(const Vector3f &clickPosition) {
        return std::isfinite(clickPosition.x) && std::isfinite(clickPosition.y) && std::isfinite(clickPosition.z);
    }

    uint64_t steadyTimeMicros() {
        using namespace std::chrono;
        return (uint64_t) duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
    }

    using VectorMath::distanceSquared;

    bool isDuplicateRightClick(ServerPlayer &player, const ItemUseTransaction &transaction) {
        const uint64_t now = steadyTimeMicros();
        const bool duplicate = player.hasLastRightClick()
                               && now - player.getLastRightClickTimeMicros() < RIGHT_CLICK_DEDUP_MICROSECONDS
                               && player.getLastRightClickFace() == transaction.mBlockFace
                               && player.getLastRightClickBlockPosition() == transaction.mBlockPosition
                               && distanceSquared(player.getLastRightClickPlayerPosition(), transaction.mPlayerPosition)
                                          < 0.00001f
                               && distanceSquared(player.getLastRightClickPosition(), transaction.mClickPosition)
                                          < 0.00001f;

        // A held placement can reuse the same face after a failed attempt or after replacing its support.
        const bool retry = player.canRetryHeldPlacement()
                           && transaction.mTriggerType == ItemUseTriggerType::SimulationTick
                           && transaction.mClientInteractPrediction == ItemUsePredictedResult::Success;
        const bool ignored = duplicate && !retry;
        player.recordRightClick(transaction.mBlockPosition, transaction.mBlockFace, transaction.mPlayerPosition,
                                transaction.mClickPosition, now, ignored);
        return ignored;
    }

    std::string furnaceDropIdentifier(const std::string &identifier) {
        if (identifier == "minecraft:lit_furnace")
            return "minecraft:furnace";
        if (identifier == "minecraft:lit_blast_furnace")
            return "minecraft:blast_furnace";
        if (identifier == "minecraft:lit_smoker")
            return "minecraft:smoker";

        const std::string &aliased = PlacedBlockAliases::resolveItem(identifier);
        if (!aliased.empty())
            return aliased;

        return identifier;
    }

    // the undyed shulker box is its own item: the placement alias read backwards gives "minecraft:shulker_box",
    // the white one; wall signs and wall banners drop the item their standing form places
    std::string selfDropIdentifier(const std::string &identifier) {
        if (identifier == BlockNames::UNDYED_SHULKER_BOX)
            return identifier;
        if (identifier == BlockNames::WALL_BANNER || identifier == "minecraft:wall_sign"
            || BlockIdentifier::endsWith(identifier, "_wall_sign"))
            return BlockPickItem::identifierFor(identifier);

        return furnaceDropIdentifier(identifier);
    }

    struct DropEnchantments {
        bool mSilkTouch = false;
        int32_t mFortuneLevel = 0;
    };

    DropEnchantments readDropEnchantments(const ItemStack &tool) {
        DropEnchantments result;
        if (!tool.mTag.isCompound())
            return result;
        const Tag *list = tool.mTag.get(ItemEnchantments::TAG_ENCHANTMENTS);
        if (list == nullptr || !list->isList())
            return result;

        // the first positive short level wins, as in ItemEnchantments::getLevel
        for (const Tag &entry: list->getList()) {
            if (!entry.isCompound())
                continue;
            const int32_t id = entry.getShort(ItemEnchantments::TAG_ENCHANTMENT_ID, -1);
            if (id == EnchantmentIds::SILK_TOUCH && !result.mSilkTouch)
                result.mSilkTouch = entry.getShort(ItemEnchantments::TAG_ENCHANTMENT_LEVEL, 0) > 0;
            else if (id == EnchantmentIds::FORTUNE && result.mFortuneLevel == 0) {
                const int32_t level = entry.getShort(ItemEnchantments::TAG_ENCHANTMENT_LEVEL, 0);
                if (level > 0)
                    result.mFortuneLevel = level;
            }
            if (result.mSilkTouch && result.mFortuneLevel > 0)
                break;
        }
        return result;
    }

    bool canHeldItemBreakBlocks(const ServerPlayer &player) {
        const ItemStack &held = player.getInventory().getItemInHand();
        if (held.isAir() || held.mDefinition == nullptr)
            return true;

        const std::string &identifier = held.mDefinition->getIdentifier();
        if (CustomContentRegistry::getInstance().findItem(identifier) != nullptr)
            return true;

        const Item *type = VanillaItems::fromIdentifier(identifier);
        return type == nullptr || type->canBreakBlocks(held);
    }

    bool isBreakableInCreative(const ServerPlayer &player, const std::string &identifier) {
        const ItemStack &held = player.getInventory().getItemInHand();
        if (!held.isAir() && held.mDefinition != nullptr) {
            const std::string &heldIdentifier = held.mDefinition->getIdentifier();
            // a pack item's own setting decides for it, even over a vanilla identifier
            if (const CustomItemDefinition *custom = CustomContentRegistry::getInstance().findItem(heldIdentifier)) {
                if (!custom->mCanDestroyInCreative)
                    return false;
            } else if (const Item *type = VanillaItems::fromIdentifier(heldIdentifier);
                       type != nullptr && !type->canDestroyInCreative()) {
                return false;
            }
        }

        if (BlockIdentifier::equalsAny(identifier,
                                       {"minecraft:end_gateway", "minecraft:fire", "minecraft:soul_fire",
                                        "minecraft:invisible_bedrock", "minecraft:jigsaw", "minecraft:moving_block",
                                        "minecraft:bubble_column", "minecraft:water", "minecraft:flowing_water",
                                        "minecraft:lava", "minecraft:flowing_lava"}))
            return false;

        if (BlockIdentifier::equalsAny(identifier, {"minecraft:allow", "minecraft:deny", "minecraft:border_block"}))
            return player.isOp();

        return true;
    }

    void sendCurrentBlockState(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position) {
        Level &level = owner.getLevelFor(player);
        if (position.y < level.getMinY() || position.y > level.getMaxY())
            return;

        // peek only: no synchronous chunk load or generation on the tick thread; unloaded: nothing to correct
        const BlockState *statePtr = level.peekBlockPtr(position.x, position.y, position.z);
        if (statePtr == nullptr)
            return;
        const BlockState state = *statePtr;

        UpdateBlockPacket update;
        update.mBlockPosition = position;
        update.mRuntimeId = (uint32_t) BlockStateHasher::hash(state.mName, state.mStates);
        update.mFlags = UpdateBlockPacket::Flag::All;
        update.mDataLayer = 0;
        // a correction for the requester only: a broadcast would let one client flood every viewer
        forgetShownBlock(owner.getNetworkHandler(), player, update);
        owner.getNetworkHandler().send(player.getNetworkIdentifier(), update, owner.getCodecContext());
        if (BlockActionHandler::isNearPlayer(player, Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f,
                                                              (float) position.z + 0.5f)))
            player.awaitMovementChange();
    }

    void syncBlocksNearby(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &clicked, int face) {
        static const int sides[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};
        constexpr float maxDistanceSquared = 10000.0f;

        const Vector3f &feet = player.getPosition();
        const float dx = (float) clicked.x - feet.x;
        const float dy = (float) clicked.y - feet.y;
        const float dz = (float) clicked.z - feet.z;
        if (dx * dx + dy * dy + dz * dz >= maxDistanceSquared)
            return;

        std::vector<Vector3i> positions;
        positions.reserve(14);

        auto addUnique = [&positions](const Vector3i &position) {
            if (std::find(positions.begin(), positions.end(), position) == positions.end())
                positions.push_back(position);
        };

        auto addWithSides = [&](const Vector3i &center) {
            addUnique(center);
            for (const auto &side: sides)
                addUnique(Vector3i(center.x + side[0], center.y + side[1], center.z + side[2]));
        };

        addWithSides(clicked);
        if (face >= 0 && face < 6)
            addWithSides(Vector3i(clicked.x + sides[face][0], clicked.y + sides[face][1], clicked.z + sides[face][2]));

        Level &level = owner.getLevelFor(player);
        for (const Vector3i &position: positions) {
            if (position.y < level.getMinY() || position.y > level.getMaxY())
                continue;

            for (int32_t layer = 0; layer < 2; ++layer) {
                // peek only: no chunk generation from client coordinates when syncing around a click
                const BlockState *statePtr = level.peekBlockPtr(position.x, position.y, position.z, layer);
                if (statePtr == nullptr)
                    continue;
                const BlockState &state = *statePtr;

                UpdateBlockPacket update;
                update.mBlockPosition = position;
                update.mRuntimeId = (uint32_t) BlockStateHasher::hash(state.mName, state.mStates);
                update.mFlags = UpdateBlockPacket::Flag::All;
                update.mDataLayer = layer;
                forgetShownBlock(owner.getNetworkHandler(), player, update);
                owner.getNetworkHandler().send(player.getNetworkIdentifier(), update, owner.getCodecContext());
            }
        }
        player.awaitMovementChange();
    }

    enum class BuildGround { Plain, Allow, Deny };

    // the nearest allow or deny block of the column decides, from the changed block down
    BuildGround buildGroundAt(Level &level, const Vector3i &position) {
        for (int32_t y = position.y; y >= level.getMinY(); --y) {
            const BlockState *state = level.peekBlockPtr(position.x, y, position.z);
            if (state == nullptr)
                continue;

            if (state->mName == "minecraft:allow")
                return BuildGround::Allow;

            if (state->mName == "minecraft:deny")
                return BuildGround::Deny;
        }
        return BuildGround::Plain;
    }

    bool isInSpawnProtection(ServerNetworkHandler &owner, ServerPlayer &player, Level &level,
                             const Vector3i &position) {
        return !PlayerAccess::ignoresSpawnProtection(owner, player)
               && level.isWithinSpawnRadius(position, owner.getProperties().getSpawnProtection());
    }

    bool isChunkReady(Level &level, const Vector3i &position) {
        const int32_t chunkX = position.x >> 4;
        const int32_t chunkZ = position.z >> 4;
        return level.isChunkResident(chunkX, chunkZ) && level.isChunkPopulated(chunkX, chunkZ);
    }

    // in adventure mode the item names the clicked block, or an allow block lies under the block it goes to
    bool adventureAllows(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                         const BlockState &clickedState, const Vector3i &target) {
        return !player.isAdventure() || ItemProperties::canPlaceOn(item, clickedState.mName)
               || buildGroundAt(owner.getLevelFor(player), target) == BuildGround::Allow;
    }

    bool mayUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Item &type, const ItemStack &item,
                       const Vector3i &clicked, const BlockState &clickedState, int32_t face,
                       const Vector3i &target, bool targetInBounds) {
        if (type.needsCanPlaceOn() && !adventureAllows(owner, player, item, clickedState, target))
            return false;

        Vector3i changed;
        return type.getChangedBlock(clicked, face, changed)
                       ? BlockActionHandler::mayChangeBlock(owner, player, changed)
                       : targetInBounds;
    }

    void broadcastArmSwing(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3f &position) {
        ActorEventPacket swing;
        swing.mRuntimeActorId = player.getRuntimeId();
        swing.mEventId = (uint8_t) EntityEventType::ArmSwing;
        swing.mEventData = 0;
        swing.mHasFirePosition = false;
        BlockActionHandler::broadcastToViewers(owner, owner.getLevelFor(player), position, swing, &player);
    }
}

BlockActionHandler::ViewerBatch::ViewerBatch(ServerNetworkHandler &owner, bool holdsUpdates) {
    invalidateViewerBatch();
    viewerBatchOwner = &owner;
    viewerBatchHoldsUpdates = holdsUpdates;
}

BlockActionHandler::ViewerBatch::~ViewerBatch() {
    invalidateViewerBatch();
    viewerBatchOwner = nullptr;
    viewerBatchHoldsUpdates = false;
}

void BlockActionHandler::invalidateViewerBatch() {
    auto held = std::exchange(viewerBatchColumns, {});
    for (auto &[level, columns]: held) {
        for (auto &[column, viewers]: columns)
            sendHeldUpdates(*viewerBatchOwner, viewers);
    }
}

void BlockActionHandler::broadcastToViewers(ServerNetworkHandler &owner, Level &level, const Vector3f &position,
                                            const Packet &packet, const ServerPlayer *except) {
    const int64_t key = blockViewerColumn(position);

    EventSignal<WorldEffectBeforeEvent> *worldEffect = worldEffectSignal(owner, packet);
    if (worldEffect != nullptr && worldEffect->hasSubscribers()) {
        std::vector<NetworkIdentifier> viewers;
        for (auto &entry: owner.getPlayers()) {
            if (&entry.second != except && watchesBlockColumn(entry.second, level, key))
                viewers.push_back(entry.first);
        }
        WorldEffectBeforeEvent event(level, position, packet, viewers);
        worldEffect->emit(event);
        if (!event.isCancelled())
            owner.getNetworkHandler().sendToMany(viewers, packet, owner.getCodecContext());
        return;
    }

    NetworkHandler &network = owner.getNetworkHandler();
    const UpdateBlockPacket *update = packet.getId() == MinecraftPacketIds::UpdateBlock
                                              ? static_cast<const UpdateBlockPacket *>(&packet)
                                              : nullptr;
    const bool individualHooks = network.hasSendHook();
    if (except == nullptr && !individualHooks && !network.hasOutboundFilter()) {
        if (ColumnViewers *viewers = findBlockViewers(owner, level, key)) {
            if (update != nullptr && viewerBatchHoldsUpdates) {
                viewers->mHeldUpdates.push_back(*update);
                return;
            }
            // an effect or a block actor follows the blocks sent before it
            sendHeldUpdates(owner, *viewers);
            if (update != nullptr) {
                for (ServerPlayer *viewer: viewers->mPlayers) {
                    forgetShownBlock(network, *viewer, *update);
                    if (isNearPlayer(*viewer, position))
                        viewer->awaitMovementChange();
                }
            }
            network.sendToMany(viewers->mIds, packet, owner.getCodecContext());
            return;
        }
    }

    std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
    if (!individualHooks)
        viewers.reserve(owner.getPlayers().size());
    for (auto &entry: owner.getPlayers()) {
        if (&entry.second == except)
            continue;

        if (!watchesBlockColumn(entry.second, level, key))
            continue;

        if (update != nullptr)
            forgetShownBlock(network, entry.second, *update);
        if (individualHooks)
            owner.getNetworkHandler().send(entry.first, packet, owner.getCodecContext());
        else
            viewers.emplace_back(entry.first);
        if (update != nullptr && isNearPlayer(entry.second, position))
            entry.second.awaitMovementChange();
    }
    if (!individualHooks)
        owner.getNetworkHandler().sendToMany(viewers, packet, owner.getCodecContext());
}

void BlockActionHandler::keepReplacedWater(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                           const BlockState &replaced) {
    const LiquidView water(replaced);
    if (!water.isWater() || !water.isSource())
        return;
    const BlockState placed = level.getBlockState(position.x, position.y, position.z);
    if (LiquidView(placed).isWater() || LiquidPhysicsSystem::getWaterloggingLevel(placed) == 0)
        return;

    level.setBlockStateAtLayer(position.x, position.y, position.z, 1, replaced);
    broadcastBlockUpdate(owner, level, position, replaced, 1);
}

void BlockActionHandler::fillWaterPlant(ServerNetworkHandler &owner, Level &level, const Vector3i &position) {
    const BlockState placed = level.getBlockState(position.x, position.y, position.z);
    const bool fan = CoralBlock::isLiveCoral(placed.mName)
                     && BlockIdentifier::endsWithAny(placed.mName, {"_coral_fan", "_coral_wall_fan"});
    const bool pickle = placed.mName == BlockNames::SEA_PICKLE && !placed.mStates.getBool("dead_bit", false);
    if (!fan && !pickle && placed.mName != BlockNames::KELP && placed.mName != BlockNames::SEAGRASS)
        return;
    const BlockState *held = level.peekBlockPtr(position.x, position.y, position.z, 1);
    if (held == nullptr || LiquidView(*held).isWater())
        return;

    Tag source = Tag::ofCompound();
    source.putInt("liquid_depth", 0);
    level.setBlockStateAtLayer(position.x, position.y, position.z, 1, BlockState("minecraft:flowing_water", source));
    if (const BlockState *filled = level.peekBlockPtr(position.x, position.y, position.z, 1))
        broadcastBlockUpdate(owner, level, position, *filled, 1);
}

void BlockActionHandler::broadcastBlockUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                              const BlockState &state, uint32_t layer) {
    UpdateBlockPacket update;
    update.mBlockPosition = position;
    update.mRuntimeId = (uint32_t) BlockStateHasher::hash(state.mName, state.mStates);
    update.mFlags = UpdateBlockPacket::Flag::All;
    update.mDataLayer = layer;
    broadcastToViewers(owner, level,
                       Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f),
                       update);
}

void BlockActionHandler::broadcastBlockActorData(ServerNetworkHandler &owner, Level &level,
                                                 const BlockActor &blockActor) {
    const Vector3i &position = blockActor.getPosition();
    BlockActorDataPacket data;
    data.mBlockPosition = position;
    data.mData = blockActor.getSpawnCompound();
    broadcastToViewers(owner, level,
                       Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f), data);
}

bool BlockActionHandler::sendBlockTo(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                     const BlockState &state, uint32_t layer) {
    const Level &level = owner.getLevelFor(player);
    if (layer >= ShownBlocks::LAYER_COUNT || position.y < level.getMinY() || position.y > level.getMaxY()
        || !player.getSentChunks().contains(ChunkStreamHandler::packChunk(position.x >> 4, position.z >> 4)))
        return false;

    UpdateBlockPacket update;
    update.mBlockPosition = position;
    update.mRuntimeId = (uint32_t) state.getHash();
    update.mFlags = UpdateBlockPacket::Flag::All;
    update.mDataLayer = layer;
    BinaryStream stream;
    update.writeWithHeader(stream, owner.getCodecContext(player.getNetworkIdentifier()));
    return PluginPackets::send(owner, player.getNetworkIdentifier(), stream.getBuffer());
}

bool BlockActionHandler::resetBlockFor(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position) {
    Level &level = owner.getLevelFor(player);
    for (uint32_t layer = 0; layer < ShownBlocks::LAYER_COUNT; ++layer) {
        const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z, (int) layer);
        if (state == nullptr || !sendBlockTo(owner, player, position, *state, layer))
            return false;
    }
    return true;
}

bool BlockActionHandler::isNearPlayer(const ServerPlayer &player, const Vector3f &position) {
    const Vector3f &feet = player.getPosition();
    const float dx = position.x - feet.x;
    const float dy = position.y - feet.y;
    const float dz = position.z - feet.z;
    return dx * dx + dy * dy + dz * dz <= MOVEMENT_BLOCK_RANGE * MOVEMENT_BLOCK_RANGE;
}

// per-tick progress as a fraction of 65535: the client animates the crack at the server's pace
int32_t BlockActionHandler::breakSpeedEventData(double speed) {
    return (int32_t) std::clamp(65535.0 * speed, 0.0, 65535.0);
}

bool BlockActionHandler::canInteractWithBlock(ServerPlayer &player, const Vector3i &position) {
    return _canInteractWithBlock(player, position, 1.0f);
}

bool BlockActionHandler::_canInteractWithBlock(ServerPlayer &player, const Vector3i &position, float rangeScalar) {
    const float maxDistance = player.isCreative() ? 13.0f : 7.0f;

    const Vector3f feet = player.getPosition();
    const Vector3f eyePosition(feet.x, feet.y + player.getBaseOffset(), feet.z);
    const Vector3f target((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);

    const float dx = target.x - eyePosition.x;
    const float dy = target.y - eyePosition.y;
    const float dz = target.z - eyePosition.z;

    const double distanceSquared = (double) dx * dx + (double) dy * dy + (double) dz * dz;
    const double maximumSquared = (double) maxDistance * maxDistance * (double) rangeScalar * rangeScalar;
    if (!std::isfinite(distanceSquared) || !std::isfinite(rangeScalar) || rangeScalar < 1.0f
        || distanceSquared > maximumSquared)
        return false;

    const float yawRad = player.getRotation().y * MathConstants::PI_F / 180.0f;
    const float halfPi = 1.57079633f;
    float directionX = -std::cos(yawRad - halfPi);
    float directionZ = -std::sin(yawRad - halfPi);

    const float length = std::sqrt(directionX * directionX + directionZ * directionZ);
    if (length > 0.0f) {
        directionX /= length;
        directionZ /= length;
    }

    // beyond reach, also reject blocks more than REACH_MAX_DIFF behind the eye plane facing the yaw
    const float dot = directionX * eyePosition.x + directionZ * eyePosition.z;
    const float dot1 = directionX * target.x + directionZ * target.z;
    return (dot1 - dot) >= -REACH_MAX_DIFF;
}

bool BlockActionHandler::canBreakBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position) {
    if (player.isDead() || player.isSpectator() || PlayerAccess::isVisitor(owner, player))
        return false;

    // reach first: nothing is read at a position the client only named
    const PropertiesSettings &properties = owner.getProperties();
    const float scalar = properties.getServerAuthoritativeBlockBreaking()
                                 ? properties.getServerAuthoritativeBlockBreakingRangeScalar()
                                 : 1.0f;
    if (!_canInteractWithBlock(player, position, scalar))
        return false;

    Level &level = owner.getLevelFor(player);
    // a column not in memory is unknown: the callers read it next, and a read would generate it
    if (!level.isChunkResident(position.x >> 4, position.z >> 4))
        return false;

    if (player.isAdventure()) {
        const BlockState *block = level.peekBlockPtr(position.x, position.y, position.z);
        if (block == nullptr
            || (!ItemProperties::canDestroy(player.getInventory().getItemInHand(), block->mName)
                && buildGroundAt(level, position) != BuildGround::Allow))
            return false;
    }

    // a deny block forbids breaking as much as placing: else breaking bypasses it
    return mayChangeBlock(owner, player, position);
}

void BlockActionHandler::breakBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position) {
    Level &level = owner.getLevelFor(player);

    const BlockState brokenState =
            level.getChunk(position.x >> 4, position.z >> 4).getBlock(position.x & 15, position.y, position.z & 15);

    if (brokenState.mName == BlockNames::AIR) {
        return;
    }

    if (!PlayerAccess::ignoresSpawnProtection(owner, player) && level.isSpawnProtected(position, brokenState)) {
        sendCurrentBlockState(owner, player, position);
        return;
    }

    PlayerBreakBlockBeforeEvent breakEvent(player, position);
    owner.getEventBus().before().mPlayerBreakBlock.emit(breakEvent);
    if (breakEvent.isCancelled()) {
        sendCurrentBlockState(owner, player, position);
        return;
    }

    const std::string brokenIdentifier = brokenState.mName;
    const BlockData *brokenData = BlockDataTable::find(brokenState.mName.c_str());
    const bool creative = player.isCreative();
    const ItemStack heldItem = player.getInventory().getItemInHand();
    // a block the held item cannot harvest drops nothing for a player; explosions and pistons still drop it
    const bool harvested = brokenData == nullptr || canHarvest(*brokenData, heldItem, brokenState);
    const bool silkTouch = ItemEnchantments::getLevel(heldItem, EnchantmentIds::SILK_TOUCH) > 0;

    // plugins listening see the drops and the experience, worked out once, and may change them
    EventSignal<PlayerDestroyBlockBeforeEvent> &destroy = owner.getEventBus().before().mPlayerDestroyBlock;
    const bool listening = destroy.hasSubscribers();
    std::vector<ItemStack> drops;
    int32_t experience = 0;
    if (listening) {
        if (!creative && harvested && level.getGameRules().getBool("dotiledrops"))
            drops = blockDrops(owner, &level, position, brokenState, heldItem);
        if (!creative && !silkTouch && harvested)
            experience = ExperienceValues::getOreDropExperience(brokenState.mName);

        PlayerDestroyBlockBeforeEvent destroyEvent(player, position, brokenState, drops, experience);
        destroy.emit(destroyEvent);
        if (destroyEvent.isCancelled()) {
            sendCurrentBlockState(owner, player, position);
            return;
        }
    }

    BlockState remains;
    if (const Block *broken = VanillaBlocks::fromState(brokenState)) {
        broken->onPlayerWillDestroy(owner, player, level, position, brokenState);
        remains = broken->getStateLeftByPlayer(level, player, position, heldItem);
    }
    // the game posts it as the player is about to destroy the block, with the block still there
    level.postGameEvent(GameEvents::BLOCK_DESTROY,
                        Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f),
                        &player, &brokenState);
    destroyBlockByServer(owner, level, position, brokenState, !listening && !creative && harvested, heldItem,
                         &player, nullptr, &remains);
    if (listening) {
        for (const ItemStack &drop: drops)
            owner.dropItem(level, ItemActorHandler::randomPopPosition(position), drop,
                           ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);
    }
    BlockSensor::onBlockBroken(owner, level, position, brokenState, player);
    PluginBlock::brokenBy(player, position, brokenIdentifier);

    if (brokenData != nullptr && brokenData->mHardness > 0.0f)
        owner.damagePlayerHeldItem(player, 1);

    // the destroyed-by-player event goes out once the tool took its wear
    PlayerBreakBlockAfterEvent brokenEvent(player, position, brokenState);
    brokenEvent.mItemBeforeBreak = heldItem;
    brokenEvent.mItemAfterBreak = player.getInventory().getItemInHand();
    owner.getEventBus().after().mPlayerBreakBlock.emit(brokenEvent);

    if (!listening && !creative && !silkTouch && harvested)
        experience = ExperienceValues::getOreDropExperience(brokenState.mName);
    if (experience > 0) {
        const Vector3f orbPosition((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
        owner.spawnExperienceOrbs(level, orbPosition, experience);
    }

    player.exhaust(player.getExhaustionCosts().mMine);
}

void BlockActionHandler::spawnBlockDrops(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                         const BlockState &brokenState, const ItemStack &tool) {
    for (const ItemStack &drop: blockDrops(owner, &level, position, brokenState, tool))
        owner.dropItem(level, ItemActorHandler::randomPopPosition(position), drop, ItemActorHandler::randomDropMotion(),
                       ItemActorHandler::DROP_PICKUP_DELAY);
}

std::vector<ItemStack> BlockActionHandler::blockDrops(ServerNetworkHandler &owner, Level *level,
                                                      const Vector3i &position, const BlockState &brokenState,
                                                      const ItemStack &tool) {
    std::vector<ItemStack> drops;

    // a block of the plain class broken with no tool drops itself, the same each time: an explosion asks
    // for thousands a tick
    if (level != nullptr && tool.isAir()) {
        struct PlainDrop {
            bool mPlain = false;
            std::string mName;
            int32_t mCount = 0;
        };
        thread_local std::unordered_map<int32_t, PlainDrop> plainDrops;
        const int32_t hash = brokenState.getHash();
        auto known = plainDrops.find(hash);
        if (known == plainDrops.end()) {
            PlainDrop plain;
            const BlockData *data = BlockDataTable::find(brokenState.mName.c_str());
            const Block *block = VanillaBlocks::fromIdentifier(brokenState.mName);
            if (block != nullptr && block->isPlainClass() && data != nullptr
                && data->mDropKind == BlockDropKind::Self) {
                plain.mPlain = true;
                Item parsedItem;
                const int32_t count = block->getResourceCount(brokenState);
                if (count > 0
                    && StringToItemParser::getInstance().parse(selfDropIdentifier(block->getResourceItem(brokenState)),
                                                               parsedItem)) {
                    plain.mName = parsedItem.getIdentifier();
                    plain.mCount = count;
                }
            }
            known = plainDrops.emplace(hash, std::move(plain)).first;
        }
        // what a block actor holds goes with the item: the long way
        if (known->second.mPlain && level->getBlockActors().find(position) == nullptr) {
            if (known->second.mName.empty())
                return drops;
            ItemStack drop;
            drop.mDefinition = owner.getItemDefinitions().getDefinition(known->second.mName);
            drop.mBlockDefinition = owner.getBlockDefinitions().getDefinition(known->second.mName);
            drop.mCount = known->second.mCount;
            drops.push_back(std::move(drop));
            return drops;
        }
    }

    const BlockData *brokenData = BlockDataTable::find(brokenState.mName.c_str());
    const Block *brokenBlock = VanillaBlocks::fromIdentifier(brokenState.mName);
    if (brokenData == nullptr && brokenBlock == nullptr)
        return drops;
    const auto [silkTouch, fortuneLevel] = readDropEnchantments(tool);

    bool ownItem = false;
    auto addDrop = [&](const std::string &identifier, int32_t count) {
        if (identifier.empty() || count <= 0)
            return;

        // the name an identifier parses to never changes once it parsed: an explosion asks the same few
        // thousands of times a tick
        thread_local std::unordered_map<std::string, std::string> parsedNames;
        auto parsed = parsedNames.find(identifier);
        if (parsed == parsedNames.end()) {
            Item parsedItem;
            if (!StringToItemParser::getInstance().parse(identifier, parsedItem))
                return;
            parsed = parsedNames.emplace(identifier, parsedItem.getIdentifier()).first;
        }

        ItemStack drop;
        drop.mDefinition = owner.getItemDefinitions().getDefinition(parsed->second);
        // Several crops share a name with the harvest item, which carries no block runtime ID.
        if (parsed->second != brokenState.mName || dynamic_cast<const CropBlock *>(brokenBlock) == nullptr)
            drop.mBlockDefinition = owner.getBlockDefinitions().getDefinition(parsed->second);
        drop.mCount = count;

        if (brokenBlock != nullptr && level != nullptr)
            brokenBlock->writeDropContents(*level, position, drop);
        // the block's own item carries what its block actor holds (bed color, banner patterns)
        if (level != nullptr && ownItem) {
            if (const BlockActor *actor = level->getBlockActors().find(position))
                BlockPickItem::applyActorItemData(drop, *actor);
        }
        drops.push_back(std::move(drop));
    };

    std::vector<BlockDrop> classDrops;
    if (brokenBlock != nullptr
        && ((level != nullptr && brokenBlock->getDropsAt(*level, position, tool, classDrops))
            || brokenBlock->getDrops(brokenState, tool, fortuneLevel, classDrops))) {
        for (const BlockDrop &drop: classDrops)
            addDrop(furnaceDropIdentifier(drop.mIdentifier), drop.mCount);
        return drops;
    }

    if (brokenData == nullptr)
        return drops;

    const std::string normalizedDropIdentifier = selfDropIdentifier(
            brokenBlock != nullptr ? brokenBlock->getResourceItem(brokenState) : brokenState.mName);
    const int32_t resourceCount = brokenBlock != nullptr ? brokenBlock->getResourceCount(brokenState) : 1;

    if ((silkTouch && brokenData->mSilkTouch) || brokenData->mDropKind == BlockDropKind::Self) {
        ownItem = true;
        addDrop(normalizedDropIdentifier, resourceCount);
    } else if (brokenData->mDropKind == BlockDropKind::Other && brokenData->mDropIdentifier != nullptr) {
        const std::string dropIdentifier = brokenData->mDropIdentifier;
        const int32_t range = (int32_t) brokenData->mDropMax - (int32_t) brokenData->mDropMin + 1;
        int32_t dropCount = (int32_t) brokenData->mDropMin + (range > 0 ? rand() % range : 0);

        if (fortuneLevel > 0)
            dropCount += rand() % (fortuneLevel + 1);
        ownItem = dropIdentifier == normalizedDropIdentifier;
        addDrop(dropIdentifier, dropCount);
    }
    return drops;
}

bool BlockActionHandler::canHarvest(const BlockData &block, const ItemStack &tool, const BlockState &state) {
    if (block.mToolType == BlockToolType::None || block.mHandHarvest)
        return true;
    if (tool.isAir() || tool.mDefinition == nullptr)
        return false;

    const std::string &identifier = tool.mDefinition->getIdentifier();
    const ItemData *itemData = ItemDataTable::find(identifier);
    if (itemData == nullptr) {
        bool useEfficiency = false;
        return CustomContentRegistry::getInstance().getDiggerSpeed(identifier, state, useEfficiency) > 0;
    }
    return canHarvestWith(block, matchesToolTier(block, itemData), VanillaItems::fromIdentifier(identifier));
}

void BlockActionHandler::destroyBlock(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                      const BlockState &brokenState, bool dropItems, const ItemStack &tool,
                                      const Actor *entitySource, const Vector3i *blockSource,
                                      const BlockState *remains, bool withEffects) {
    if (level.isSpawnProtected(position, brokenState))
        return;
    destroyBlockByServer(owner, level, position, brokenState, dropItems, tool, entitySource, blockSource, remains,
                         withEffects);
}

void BlockActionHandler::destroyBlockByServer(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                              const BlockState &brokenState, bool dropItems, const ItemStack &tool,
                                              const Actor *entitySource, const Vector3i *blockSource,
                                              const BlockState *remains, bool withEffects) {
    // the hash a state keeps once asked, its class the one kept on the state: an explosion breaks
    // thousands of blocks a tick
    const int32_t brokenHash = brokenState.getHash();
    const Block *brokenBlock = VanillaBlocks::fromState(brokenState);
    static const BlockState air(BlockNames::AIR);

    // the drops and onBroken still read the actor: it leaves with the block once they ran
    std::unique_ptr<BlockActor> heldActor = level.getBlockActors().take(position);
    level.setBlockState(position.x, position.y, position.z, remains == nullptr ? air : *remains);
    if (heldActor != nullptr)
        level.getBlockActors().insert(std::move(heldActor));

    if (brokenBlock != nullptr) {
        for (const Vector3i &affected: brokenBlock->getAffectedBlocks(level, position, brokenState)) {
            const BlockState affectedState = level.getBlockState(affected.x, affected.y, affected.z);
            if (affectedState.mName == BlockNames::AIR)
                continue;

            destroyBlockByServer(owner, level, affected, affectedState, false, ItemStack::air(), nullptr, nullptr,
                                 nullptr, withEffects);
        }
    }

    const BlockState *replacement = level.peekBlockPtr(position.x, position.y, position.z);
    const int32_t replacementHash = replacement == nullptr ? air.getHash() : replacement->getHash();

    if (dropItems && level.getGameRules().getBool("dotiledrops"))
        spawnBlockDrops(owner, level, position, brokenState, tool);

    UpdateBlockPacket update;
    update.mBlockPosition = position;
    update.mRuntimeId = (uint32_t) replacementHash;
    update.mFlags = UpdateBlockPacket::Flag::All;
    update.mDataLayer = 0;

    const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);
    broadcastToViewers(owner, level, center, update);
    if (withEffects)
        owner.broadcastLevelEvent(level, LevelEventPacket::Event::ParticleDestroy, center, brokenHash);

    if (brokenBlock != nullptr)
        brokenBlock->onBroken(owner, level, position, brokenState);
    else if (DataDrivenBlockActor *actor = level.getBlockActors().find<DataDrivenBlockActor>(position))
        actor->dropContents(owner, level);

    level.onBlockBroken(position, brokenState);
    if (brokenBlock == nullptr)
        owner.getScriptEngine().onCustomBlockBreak(level, position, brokenState, entitySource, blockSource);
    const BlockState *left = level.peekBlockPtr(position.x, position.y, position.z);
    level.removeForeignBlockActor(position, left == nullptr ? air : *left);
}

void BlockActionHandler::startBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                            int32_t face) {
    Level &level = owner.getLevelFor(player);
    if (position.y < level.getMinY() || position.y > level.getMaxY())
        return;

    if (!canBreakBlock(owner, player, position)) {
        if (player.isBreakingBlock())
            stopBreakingBlock(owner, player);
        sendCurrentBlockState(owner, player, position);
        return;
    }

    if (player.isBreakingBlock() && player.getBreakingBlockPosition() == position)
        return;

    if (player.isBreakingBlock())
        stopBreakingBlock(owner, player);

    const BlockState state =
            level.getChunk(position.x >> 4, position.z >> 4).getBlock(position.x & 15, position.y, position.z & 15);

    if (state.mName == BlockNames::AIR) {
        return;
    }

    owner.getScriptEngine().onEntityHitBlock(player, position, face);
    if (owner.getEventBus().after().mPlayerHitBlock.hasSubscribers()) {
        PlayerHitBlockAfterEvent event(player, position, face, state);
        owner.getEventBus().after().mPlayerHitBlock.emit(event);
    }

    const Block *punchedBlock = VanillaBlocks::fromIdentifier(state.mName);
    if (punchedBlock != nullptr && punchedBlock->onPunch(owner, player, position, state))
        return;

    const bool creative = player.isCreative();
    if (!canHeldItemBreakBlocks(player) || (creative && !isBreakableInCreative(player, state.mName)))
        return;

    const double breakSpeed = creative ? 1.0 : calculateBreakProgressPerTick(level, player, state);

    if (breakSpeed <= 0.0) {
        return;
    }

    player.startBreakingBlock(position, face, breakSpeed, owner.getCurrentTick());
    owner.getScriptEngine().onPlayerStartBreakingBlock(player, position, face);
    if (owner.getEventBus().after().mPlayerStartBreakingBlock.hasSubscribers()) {
        PlayerBreakingBlockAfterEvent event(player, position, face, 0.0);
        owner.getEventBus().after().mPlayerStartBreakingBlock.emit(event);
    }

    const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);

    // creative breaks in one hit: the game sends no start/stop break events, only the swing and the break
    if (creative) {
        player.stopBreakingBlock();
        broadcastArmSwing(owner, player, center);
        breakBlock(owner, player, position);
        return;
    }

    owner.broadcastLevelEvent(level, LevelEventPacket::Event::BlockStartBreak, center,
                              breakSpeedEventData(breakSpeed));
}

void BlockActionHandler::continueBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (!player.isBreakingBlock())
        return;

    if (owner.getCurrentTick() <= player.getBreakStartTick())
        return;

    const Vector3i position = player.getBreakingBlockPosition();
    if (!canBreakBlock(owner, player, position) || !canHeldItemBreakBlocks(player)) {
        stopBreakingBlock(owner, player);
        return;
    }
    Level &level = owner.getLevelFor(player);
    if (position.y < level.getMinY() || position.y > level.getMaxY()) {
        stopBreakingBlock(owner, player);
        return;
    }

    const BlockState &state =
            level.getChunk(position.x >> 4, position.z >> 4).getBlock(position.x & 15, position.y, position.z & 15);

    if (state.mName == BlockNames::AIR) {
        stopBreakingBlock(owner, player);
        return;
    }

    const double newBreakSpeed = calculateBreakProgressPerTick(level, player, state);

    if (newBreakSpeed <= 0.0) {
        stopBreakingBlock(owner, player);
        return;
    }

    if (std::fabs(newBreakSpeed - player.getBreakSpeed()) > BREAK_SPEED_CHANGE_EPSILON) {
        player.setBreakSpeed(newBreakSpeed);

        owner.broadcastLevelEvent(
                level, LevelEventPacket::Event::BlockUpdateBreak,
                Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f),
                breakSpeedEventData(newBreakSpeed));
    }

    player.addBreakProgress(player.getBreakSpeed());

    if (owner.getProperties().getServerAuthoritativeBlockBreaking() && player.hasCompletedBreakProgress()) {
        completeBreakingBlock(owner, player, position);
    }
}

void BlockActionHandler::resyncDroppedInput(ServerNetworkHandler &owner, ServerPlayer &player,
                                            const PlayerAuthInputPacket &packet) {
    for (const PlayerBlockActionData &action: packet.mPlayerActions) {
        if (action.mAction == PlayerActionType::BlockPredictDestroy
            || action.mAction == PlayerActionType::DimensionChangeRequestOrCreativeDestroyBlock)
            syncBlocksNearby(owner, player, action.mBlockPosition, action.mFace);
    }
    if (packet.mHasItemUseTransaction
        && (packet.mItemUseTransaction.mActionType == 0 || packet.mItemUseTransaction.mActionType == 2))
        syncBlocksNearby(owner, player, packet.mItemUseTransaction.mBlockPosition,
                         packet.mItemUseTransaction.mBlockFace);
}

namespace {
    BlockActionHandler::BreakRejectionHook breakRejectionHook = nullptr;

    void reportBreakRejection(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                              const char *reason, const BlockState *state) {
        if (breakRejectionHook == nullptr)
            return;
        BlockActionHandler::BreakRejection rejection;
        rejection.mReason = reason;
        rejection.mBlock = state != nullptr ? state->mName : std::string();
        rejection.mBreaking = player.isBreakingBlock();
        rejection.mBreakingPosition = player.getBreakingBlockPosition();
        rejection.mElapsedTicks = player.isBreakingBlock() ? owner.getCurrentTick() - player.getBreakStartTick() : 0;
        rejection.mExpectedTicks = state != nullptr ? expectedBreakTicks(player, *state) : 0;
        rejection.mProgress = player.getBreakProgress();
        rejection.mSpeed = player.getBreakSpeed();
        breakRejectionHook(player, position, rejection);
    }
}

void BlockActionHandler::setBreakRejectionHook(BreakRejectionHook hook) {
    breakRejectionHook = hook;
}

void BlockActionHandler::completeBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player,
                                               const Vector3i &position) {
    Level &playerLevel = owner.getLevelFor(player);
    if (position.y < playerLevel.getMinY() || position.y > playerLevel.getMaxY())
        return;

    if (!canBreakBlock(owner, player, position) || !canHeldItemBreakBlocks(player)) {
        reportBreakRejection(owner, player, position, "not allowed", nullptr);
        sendCurrentBlockState(owner, player, position);
        return;
    }

    const bool creative = player.isCreative();
    if (creative && !player.isBreakingBlock()) {
        startBreakingBlock(owner, player, position, 0);
        return;
    }

    if (!creative) {
        Level &level = owner.getLevelFor(player);
        const BlockState &state =
                level.getChunk(position.x >> 4, position.z >> 4).getBlock(position.x & 15, position.y, position.z & 15);
        if (state.mName == BlockNames::AIR) {
            stopBreakingBlock(owner, player);
            return;
        }

        if (!player.isBreakingBlock() || player.getBreakingBlockPosition() != position) {
            reportBreakRejection(owner, player, position,
                                 player.isBreakingBlock() ? "breaking another block" : "no break started", &state);
            sendCurrentBlockState(owner, player, position);
            return;
        }

        // the progress alone tells: the item can change on the way, each tick counts at the speed of the one held then
        if (player.getBreakProgress() + player.getBreakSpeed() * (double) BREAK_TICK_TOLERANCE + BREAK_PROGRESS_EPSILON
            < 1.0) {
            reportBreakRejection(owner, player, position, "progress short", &state);
            sendCurrentBlockState(owner, player, position);
            return;
        }
    }

    if (player.isBreakingBlock())
        stopBreakingBlock(owner, player, false);

    breakBlock(owner, player, position);
}

void BlockActionHandler::sendBreakingFx(ServerNetworkHandler &owner, ServerPlayer &player) {
    const Vector3i position = player.getBreakingBlockPosition();
    Level &level = owner.getLevelFor(player);
    const BlockState &state =
            level.getChunk(position.x >> 4, position.z >> 4).getBlock(position.x & 15, position.y, position.z & 15);

    if (state.mName == BlockNames::AIR)
        return;

    const int32_t blockHash = BlockStateHasher::hash(state.mName, state.mStates);
    const Vector3f center((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f);

    LevelEventPacket punch;
    punch.mEventId = LevelEventPacket::Event::ParticlePunchBlock;
    punch.mPosition = center;
    punch.mData = blockHash;
    punch.mBlockFace = player.getBreakingFace();

    ActorEventPacket swing;
    swing.mRuntimeActorId = player.getRuntimeId();
    swing.mEventId = (uint8_t) EntityEventType::ArmSwing;
    swing.mEventData = 0;
    swing.mHasFirePosition = false;

    NetworkHandler &network = owner.getNetworkHandler();
    const BeforeEvents &before = owner.getEventBus().before();
    if (!network.hasSendHook() && !network.hasOutboundFilter()
        && !before.mWorldParticle.hasSubscribers() && !before.mWorldSound.hasSubscribers()) {
        LevelSoundEventPacket hit;
        hit.mSound = LevelSoundEvent::HIT;
        hit.mPosition = center;
        hit.mExtraData = blockHash;
        hit.mExtraDataIsBlock = true;

        const int64_t column = blockViewerColumn(center);
        const NetworkHandler::BroadcastPacket effects[] = {{punch}, {hit}, {swing, &player.getNetworkIdentifier()}};
        if (const ColumnViewers *cached = findBlockViewers(owner, level, column)) {
            if (network.sendCorkedToMany(cached->mIds, effects, owner.getCodecContext()))
                return;
        }

        thread_local std::vector<std::reference_wrapper<const NetworkIdentifier>> viewers;
        viewers.clear();
        viewers.reserve(owner.getPlayers().size());
        for (auto &entry: owner.getPlayers()) {
            if (watchesBlockColumn(entry.second, level, column))
                viewers.emplace_back(entry.first);
        }

        if (network.sendCorkedToMany(viewers, effects, owner.getCodecContext()))
            return;
    }

    broadcastToViewers(owner, level, center, punch);
    owner.playBlockSound(level, LevelSoundEvent::HIT, center, blockHash);
    broadcastToViewers(owner, level, center, swing, &player);
}

void BlockActionHandler::stopBreakingBlock(ServerNetworkHandler &owner, ServerPlayer &player, bool cancelled) {
    if (!player.isBreakingBlock())
        return;

    const Vector3i position = player.getBreakingBlockPosition();
    if (cancelled) {
        owner.getScriptEngine().onPlayerCancelBreakingBlock(player, position, player.getBreakingFace(),
                                                            player.getBreakProgress());
        if (owner.getEventBus().after().mPlayerCancelBreakingBlock.hasSubscribers()) {
            PlayerBreakingBlockAfterEvent event(player, position, player.getBreakingFace(),
                                                std::clamp(player.getBreakProgress(), 0.0, 1.0));
            owner.getEventBus().after().mPlayerCancelBreakingBlock.emit(event);
        }
    }
    player.stopBreakingBlock();

    owner.broadcastLevelEvent(owner.getLevelFor(player), LevelEventPacket::Event::BlockStopBreak,
                              Vector3f((float) position.x + 0.5f, (float) position.y + 0.5f, (float) position.z + 0.5f),
                              0);
}

bool BlockActionHandler::matchesTransactionItem(const PacketCodecContext &context, const ItemStack &held,
                                                const ItemStack &sent) {
    if (held.isAir() || sent.isAir())
        return held.isAir() && sent.isAir();

    return context.toNetworkItemId(held.mDefinition->getRuntimeId())
                   == context.toNetworkItemId(sent.mDefinition->getRuntimeId())
           && held.mDamage == sent.mDamage;
}

// a deny block stops everyone but an operator in creative
bool BlockActionHandler::isBlockChangeAllowed(Level &level, const Vector3i &position, const ServerPlayer &player) {
    if (position.y < level.getMinY() || position.y > level.getMaxY()
        || !level.isChunkResident(position.x >> 4, position.z >> 4))
        return false;

    return (player.isCreative() && player.isOp()) || buildGroundAt(level, position) != BuildGround::Deny;
}

bool BlockActionHandler::mayChangeBlock(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position) {
    Level &level = owner.getLevelFor(player);
    return !isInSpawnProtection(owner, player, level, position) && isBlockChangeAllowed(level, position, player);
}

bool BlockActionHandler::isBlockedByActor(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                          const BlockState &state, const Actor &placer) {
    const BlockData *data = BlockDataTable::find(state.mName.c_str());
    if (data == nullptr || !data->mSolid)
        return false;

    const AxisAlignedBB shape = BlockShape::getShapeAt(state, position.x, position.y, position.z);

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &other = entry.second;

        if (&other == &placer || !other.isSpawned() || other.isDead())
            continue;

        if (other.isSpectator())
            continue;

        if (&owner.getLevelFor(other) != &level)
            continue;

        const ActorSize size = ActorClassRegistry::getSize("minecraft:player");
        if (shape.intersectsWith(actorBox(other.getPosition(), size)))
            return true;
    }

    for (auto &entry: owner.getActorMap()) {
        ServerActor &actor = *entry.second;

        if (&actor == &placer || actor.isProjectile() || actor.isDead()
            || isPlacementIgnoredActor(actor.getIdentifier()))
            continue;

        if (&owner.getLevelFor(actor) != &level)
            continue;

        if (shape.intersectsWith(actorBox(actor.getPosition(), actor.getSize())))
            return true;
    }

    return false;
}

bool BlockActionHandler::placeBlock(ServerNetworkHandler &owner, ServerPlayer &player,
                                    const ItemUseTransaction &transaction, bool blockOnly) {
    if (transaction.mBlockFace < 0 || transaction.mBlockFace >= 6)
        return false;

    // a simulated player's clicks come from the server: no resent packet to drop
    if (!player.isSimulated() && isDuplicateRightClick(player, transaction))
        return false;

    if (!player.isSpawned() || player.isDead() || player.isSpectator())
        return false;

    if (transaction.mHotbarSlot < 0 || transaction.mHotbarSlot >= PlayerInventory::HOTBAR_SIZE)
        return false;

    PlayerInventory &inventory = player.getInventory();
    bool selectedSlotChanged = false;
    if (inventory.getSelectedSlot() != transaction.mHotbarSlot) {
        player.getInventoryManager().onClientSelectHotbarSlot(transaction.mHotbarSlot);
        inventory.setSelectedSlot(transaction.mHotbarSlot);
        selectedSlotChanged = true;
    }

    bool handled = false;

    // the game checks no reach for a simulated player
    if (player.isSimulated()
        || (canInteractWithBlock(player, transaction.mBlockPosition) && !PlayerAccess::isVisitor(owner, player))) {
        if (player.isCreative())
            handled = interactBlock(owner, player, transaction, selectedSlotChanged, blockOnly);
        else if (matchesTransactionItem(owner.getCodecContext(player.getNetworkIdentifier()), inventory.getItemInHand(),
                                        transaction.mItemInHand))
            handled = interactBlock(owner, player, transaction, selectedSlotChanged, blockOnly);
    }

    if (handled)
        return true;

    player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());

    if (selectedSlotChanged)
        InventoryHandler::sendHeldItem(owner, player);

    const Vector3f playerPosition = player.getPosition();
    const float deltaX = (float) transaction.mBlockPosition.x - playerPosition.x;
    const float deltaY = (float) transaction.mBlockPosition.y - playerPosition.y;
    const float deltaZ = (float) transaction.mBlockPosition.z - playerPosition.z;

    if (deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ > MAX_SYNC_DISTANCE_SQUARED)
        return false;

    syncBlocksNearby(owner, player, transaction.mBlockPosition, transaction.mBlockFace);
    return false;
}

bool BlockActionHandler::interactBlock(ServerNetworkHandler &owner, ServerPlayer &player,
                                       const ItemUseTransaction &transaction, bool selectedSlotChanged, bool blockOnly) {
    if (!finiteClickPosition(transaction.mClickPosition))
        return false;

    PlayerInventory &inventory = player.getInventory();
    Level &level = owner.getLevelFor(player);

    if (transaction.mBlockPosition.y < level.getMinY() || transaction.mBlockPosition.y > level.getMaxY())
        return false;

    // the clicked column is read below: one not in memory would be generated on the tick thread
    if (!player.isSimulated()
        && !level.isChunkResident(transaction.mBlockPosition.x >> 4, transaction.mBlockPosition.z >> 4))
        return false;

    const BlockState clickedState = level.getBlockState(transaction.mBlockPosition.x, transaction.mBlockPosition.y,
                                                        transaction.mBlockPosition.z);

    const ItemStack &handItem = inventory.getItemInHand();
    const Block *heldBlock = !blockOnly && handItem.mBlockDefinition != nullptr
                                     ? VanillaBlocks::fromIdentifier(handItem.mBlockDefinition->getIdentifier())
                                     : nullptr;
    const bool snowLayerPlacement = heldBlock != nullptr && SnowLayerBlock::matches(heldBlock->getIdentifier());
    const bool snowloggingClicked = snowLayerPlacement && BlockPrecipitation::isSnowloggable(clickedState);

    static const int offsets[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};

    const int face = transaction.mBlockFace;
    const bool replacesClicked = BlockSupport::isReplaceableBy(clickedState, heldBlock);
    const int placementFace = replacesClicked ? PlacementOrientation::FACE_UP : face;

    Vector3i target = transaction.mBlockPosition;
    if (!blockOnly && !replacesClicked && !snowloggingClicked) {
        target = Vector3i(transaction.mBlockPosition.x + offsets[face][0],
                          transaction.mBlockPosition.y + offsets[face][1],
                          transaction.mBlockPosition.z + offsets[face][2]);
    }

    if (heldBlock != nullptr)
        target = heldBlock->resolvePlacementPosition(level, target, face);
    if (snowloggingClicked)
        target = transaction.mBlockPosition;

    const bool targetInBounds = target.y >= level.getMinY() && target.y <= level.getMaxY();

    if (clickedState.mName == BlockNames::AIR)
        return false;

    if (isInSpawnProtection(owner, player, level, transaction.mBlockPosition))
        return false;

    if (!player.isSimulated() && InteractionSight::isContainer(clickedState)
        && (!player.mayLookForContainer(owner.getCurrentTick())
            || !InteractionSight::seesBlock(level, player, transaction.mBlockPosition, clickedState,
                                            transaction.mPlayerPosition, transaction.mClickPosition)))
        return false;

    ScriptEngine &scripts = owner.getScriptEngine();
    if (scripts.beforePlayerInteractWithBlock(player, transaction))
        return false;

    EventSignal<PlayerInteractBlockBeforeEvent> &interact = owner.getEventBus().before().mPlayerInteractBlock;
    if (interact.hasSubscribers()) {
        PlayerInteractBlockBeforeEvent interactEvent(player, transaction.mBlockPosition, face);
        interact.emit(interactEvent);
        if (interactEvent.isCancelled())
            return false;
    }

    const ItemStack before = inventory.getItemInHand();
    if (!blockOnly && scripts.beforeItemUseOnBlock(player, level, transaction, before))
        return false;

    if (!blockOnly && player.hasItemCooldown(before, owner.getCurrentTick()))
        return false;

    const auto finishInteraction = [&] {
        const ItemStack after = inventory.getItemInHand();
        if (!blockOnly)
            scripts.onItemUseOnBlock(player, level, transaction, before);
        scripts.onPlayerInteractWithBlock(player, level, transaction, before, after);
        return true;
    };

    const bool customBlock = scripts.onCustomBlockUse(player, clickedState.mName, transaction.mBlockPosition, face,
                                                      transaction.mClickPosition);
    const bool customItem =
            !blockOnly && scripts.onCustomItemUseOnBlock(player, level, transaction, before, clickedState);
    const Block *clickedBlock = VanillaBlocks::fromIdentifier(clickedState.mName);
    if (clickedBlock != nullptr)
        clickedBlock->onTouch(owner, player, transaction.mBlockPosition, clickedState);

    const ItemStack &interactItem = inventory.getItemInHand();
    const bool useBlock = blockOnly || !player.getFlags().get(ActorFlag::Sneaking) || interactItem.isAir();

    const Item *itemType = !blockOnly && !interactItem.isAir() && interactItem.mDefinition != nullptr
                                   ? VanillaItems::fromIdentifier(interactItem.mDefinition->getIdentifier())
                                   : nullptr;
    const bool useItem = itemType != nullptr
                         && mayUseOnBlock(owner, player, *itemType, interactItem, transaction.mBlockPosition,
                                          clickedState, face, target, targetInBounds);
    const bool itemFirst = useItem && itemType->takesPriorityOverBlockInteraction();

    if (itemFirst
        && itemType->onUseOnBlock(owner, player, interactItem, transaction.mBlockPosition, transaction.mBlockFace,
                                  transaction.mClickPosition))
        return finishInteraction();

    if (useBlock && PluginBlock::interactAt(player, transaction.mBlockPosition, (uint32_t) transaction.mBlockFace,
                                            clickedState.mName))
        return finishInteraction();

    if (useBlock && clickedBlock != nullptr
        && clickedBlock->onInteractAt(owner, player, transaction.mBlockPosition, clickedState, transaction.mBlockFace,
                                      transaction.mClickPosition))
        return finishInteraction();

    if (useBlock && clickedBlock == nullptr
        && openDataDrivenContainer(owner, player, level, transaction.mBlockPosition, clickedState))
        return finishInteraction();

    if (blockOnly)
        return customBlock && finishInteraction();

    if (!itemFirst && useItem
        && itemType->onUseOnBlock(owner, player, interactItem, transaction.mBlockPosition, transaction.mBlockFace,
                                  transaction.mClickPosition))
        return finishInteraction();

    // a pack item with minecraft:entity_placer puts its entity against the clicked face, like a spawn egg
    if (!interactItem.isAir() && interactItem.mDefinition != nullptr
        && interactItem.mDefinition->isComponentBased()) {
        const CustomItemDefinition *placer =
                CustomContentRegistry::getInstance().findItem(interactItem.mDefinition->getIdentifier());
        if (placer != nullptr && placer->mHasEntityPlacer) {
            const int32_t spawnY = transaction.mBlockPosition.y + offsets[face][1];
            const Vector3f spawnPosition((float) (transaction.mBlockPosition.x + offsets[face][0]) + 0.5f,
                                         (float) spawnY,
                                         (float) (transaction.mBlockPosition.z + offsets[face][2]) + 0.5f);
            if (SpawnEggItem::useEntityPlacer(owner, player, interactItem, *placer, transaction.mBlockPosition,
                                             clickedState, spawnPosition))
                return finishInteraction();
        }
    }

    const ItemStack &heldItem = inventory.getItemInHand();
    const bool bucket = BucketItem::isBucket(heldItem);
    const Tag *seed = FarmSeedItem::getSeedComponent(heldItem);
    const bool cocoaBeans = heldItem.mDefinition != nullptr
                            && heldItem.mDefinition->getIdentifier() == "minecraft:cocoa_beans";
    // Planting is an item use. The client may omit a successful block-placement prediction.
    const bool evaporatingWater = level.getDimensionType() == DimensionType::Nether
                                  && BucketItem::getContent(heldItem) == BucketItem::Content::Water;
    if (transaction.mClientInteractPrediction != ItemUsePredictedResult::Success && seed == nullptr && !cocoaBeans
        && !evaporatingWater) {
        // Only a no-op can be retried. A handled interaction or a cancelled use must stay deduplicated.
        if (customBlock || customItem)
            return finishInteraction();
        if (!targetInBounds)
            return false;
        if (!player.isSimulated() && heldItem.mBlockDefinition != nullptr
            && transaction.mTriggerType == ItemUseTriggerType::SimulationTick
            && transaction.mClientInteractPrediction == ItemUsePredictedResult::Failure)
            player.allowHeldPlacementRetry();
        return true;
    }

    // a pack item with minecraft:block_placer places that block, on the blocks it lists when it lists any
    std::shared_ptr<BlockDefinition> placerDefinition;
    if (!heldItem.isAir() && heldItem.mDefinition != nullptr && heldItem.mBlockDefinition == nullptr) {
        const CustomItemDefinition *placer =
                CustomContentRegistry::getInstance().findItem(heldItem.mDefinition->getIdentifier());
        if (placer != nullptr && placer->mHasBlockPlacer
            && (placer->mPlacerUseOn.empty()
                || std::find(placer->mPlacerUseOn.begin(), placer->mPlacerUseOn.end(), clickedState.mName)
                           != placer->mPlacerUseOn.end()))
            placerDefinition = owner.getBlockDefinitions().getDefinition(placer->mPlacerBlock);
    }

    if (seed != nullptr) {
        if (PlacementOrientation::faceFromName(seed->getString("plant_at_face")) != face
            || !(FarmSeedItem::plantsOn(*seed, clickedState.mName)
                 || (seed->getBool("plant_at_any_solid_surface") && BlockSupport::isSolid(clickedState))))
            return false;
        placerDefinition = owner.getBlockDefinitions().getDefinition(seed->getString("crop_result"));
        if (!placerDefinition)
            return false;
    } else if (dynamic_cast<const CropBlock *>(heldBlock) != nullptr && heldItem.mDefinition != nullptr
               && BlockPickItem::identifierFor(heldBlock->getIdentifier()) != heldItem.mDefinition->getIdentifier()) {
        // Wheat and beetroot share their identifiers with crops, but only their seeds can plant them.
        return false;
    } else if (cocoaBeans) {
        placerDefinition = owner.getBlockDefinitions().getDefinition("minecraft:cocoa");
    }

    if (heldItem.isAir() || heldItem.mCount <= 0 || heldItem.mDefinition == nullptr
        || (!bucket && heldItem.mBlockDefinition == nullptr && placerDefinition == nullptr))
        return (customBlock || customItem) && finishInteraction();

    if (bucket)
        return adventureAllows(owner, player, heldItem, clickedState, target)
               && BucketItem::use(owner, player, transaction) && finishInteraction();

    // some merge rules inspect the provisional destination before picking the block to change
    if (!isChunkReady(level, target))
        return false;

    const BlockDefinition &definition = placerDefinition != nullptr ? *placerDefinition : *heldItem.mBlockDefinition;

    BlockState mergedState(definition.getIdentifier(), definition.getState());
    PlacementMergeResult mergeResult = PlacementMergeResult::None;
    if (heldBlock != nullptr) {
        mergeResult = heldBlock->mergePlacement(level, transaction.mBlockPosition, face, transaction.mClickPosition,
                                                target, mergedState);
    }

    if (mergeResult == PlacementMergeResult::Rejected)
        return false;

    const bool merged = mergeResult == PlacementMergeResult::Merged;

    // a slab or stackable block may merge into the clicked cell at the height limit
    if (target.y < level.getMinY() || target.y > level.getMaxY())
        return (customBlock || customItem) && finishInteraction();

    if (!adventureAllows(owner, player, heldItem, clickedState, target) || !isChunkReady(level, target)
        || !mayChangeBlock(owner, player, target) || PistonSystem::isMovingInto(level, target))
        return false;

    broadcastArmSwing(owner, player,
                      Vector3f((float) transaction.mBlockPosition.x + 0.5f, (float) transaction.mBlockPosition.y + 0.5f,
                               (float) transaction.mBlockPosition.z + 0.5f));

    const BlockState targetState = level.getBlockState(target.x, target.y, target.z);
    const bool snowloggingTarget = snowLayerPlacement && BlockPrecipitation::isSnowloggable(targetState);
    if (!merged && !snowloggingTarget && !BlockSupport::isReplaceableBy(targetState, heldBlock))
        return false;

    const BlockData *placedData = BlockDataTable::find(definition.getIdentifier().c_str());

    const BlockState targetOverlay = level.getBlockStateAtLayer(target.x, target.y, target.z, 1);
    const bool targetHasLiquid = LiquidView(targetState).isLiquid() || LiquidView(targetOverlay).isLiquid();
    if (snowloggingTarget && targetOverlay.mName != BlockNames::AIR)
        return false;
    if (!merged && targetHasLiquid && placedData != nullptr && !placedData->mSolid
        && LiquidPhysicsSystem::getWaterloggingLevel(BlockState(definition.getIdentifier(), definition.getState()))
                   == 0)
        return false;

    BlockState placedState = merged ? mergedState
                                    : BlockPlacementComponent::apply(
                                              BlockState(definition.getIdentifier(), definition.getState()), &level,
                                              player.getRotation().y, player.getRotation().x, placementFace,
                                              transaction.mClickPosition, player.getPosition(), target,
                                              player.getBodyHeight());

    if (!merged && scripts.beforeCustomBlockPlace(player, level, target, face, placedState))
        return false;

    const Block *placedBlock = VanillaBlocks::fromIdentifier(placedState.mName);
    if (!merged && placedBlock != nullptr && !placedBlock->canPlaceAt(level, target, placementFace))
        return false;

    // no update runs on the placed block itself: it takes the shape its neighbours give it here
    if (!merged && placedBlock != nullptr && placedBlock->hasDynamicShape())
        placedState = placedBlock->updateShape(level, target, placedState);

    const CustomBlockDefinition *custom = merged ? nullptr
                                                 : CustomContentRegistry::getInstance().findBlock(placedState.mName);
    if (custom != nullptr && !custom->mPlacementFilter.allowsPlacement(level, target, placementFace))
        return false;

    if (isBlockedByActor(owner, level, target, placedState, player)) {
        // The space above the new support can still be occupied until the jump clears it.
        if (!player.isSimulated() && !customBlock && !customItem
            && transaction.mTriggerType == ItemUseTriggerType::SimulationTick)
            player.allowHeldPlacementRetry();
        return false;
    }

    if (scripts.beforePlayerPlaceBlock(player, level, target, face, transaction.mClickPosition, placedState))
        return false;

    EventSignal<PlayerPlaceBlockBeforeEvent> &place = owner.getEventBus().before().mPlayerPlaceBlock;
    if (place.hasSubscribers()) {
        PlayerPlaceBlockBeforeEvent placeEvent(player, target, placedState);
        place.emit(placeEvent);
        if (placeEvent.isCancelled())
            return false;
    }

    std::vector<BlockPlacementEntry> placementBlocks;

    if (!merged && placedBlock != nullptr) {
        placedBlock->onPlacing(owner, level, target, placedState);

        placementBlocks = placedBlock->getPlacementBlocks(
                level, target, placedState, BlockPlacementComponent::getHorizontalFacing(player.getRotation().y));

        for (const BlockPlacementEntry &entry: placementBlocks) {
            if (!isChunkReady(level, entry.mPosition) || !mayChangeBlock(owner, player, entry.mPosition))
                return false;

            const BlockState existing = level.getBlockState(entry.mPosition.x, entry.mPosition.y, entry.mPosition.z);
            if (!BlockSupport::isReplaceableBy(existing, heldBlock))
                return false;

            if (isBlockedByActor(owner, level, entry.mPosition, entry.mState, player))
                return false;
        }
    }

    const bool waterlogsTarget = LiquidView(targetState).isWater()
                                 && LiquidPhysicsSystem::getWaterloggingLevel(placedState) > 0;

    const int32_t blockHash = BlockStateHasher::hash(placedState.mName, placedState.mStates);
    level.setBlockState(target.x, target.y, target.z, placedState);

    for (const BlockPlacementEntry &entry: placementBlocks) {
        const BlockState covered = level.getBlockState(entry.mPosition.x, entry.mPosition.y, entry.mPosition.z);
        level.setBlockState(entry.mPosition.x, entry.mPosition.y, entry.mPosition.z, entry.mState);
        broadcastBlockUpdate(owner, level, entry.mPosition, entry.mState);
        if (LiquidView(covered).isWater() && LiquidPhysicsSystem::getWaterloggingLevel(entry.mState) > 0) {
            level.setBlockStateAtLayer(entry.mPosition.x, entry.mPosition.y, entry.mPosition.z, 1, covered);
            broadcastBlockUpdate(owner, level, entry.mPosition, covered, 1);
        }
    }

    if (waterlogsTarget || snowloggingTarget)
        level.setBlockStateAtLayer(target.x, target.y, target.z, 1, targetState);

    PlayerPlaceBlockAfterEvent placeEvent(player, target, placedState.mName);
    owner.getEventBus().after().mPlayerPlaceBlock.emit(placeEvent);

    const ItemStack placedWithItem = heldItem;

    if (!player.isCreative()) {
        ItemStack remaining = heldItem;
        remaining.mCount--;
        if (remaining.mCount <= 0)
            remaining = ItemStack::air();
        inventory.setItemInHand(std::move(remaining));
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, inventory.getSelectedSlot());
    }

    if (selectedSlotChanged || !player.isCreative())
        InventoryHandler::sendHeldItem(owner, player);

    UpdateBlockPacket update;
    update.mBlockPosition = target;
    update.mRuntimeId = (uint32_t) blockHash;
    update.mFlags = UpdateBlockPacket::Flag::All;
    update.mDataLayer = 0;

    const Vector3f targetCenter((float) target.x + 0.5f, (float) target.y + 0.5f, (float) target.z + 0.5f);
    broadcastToViewers(owner, level, targetCenter, update);

    if (waterlogsTarget || snowloggingTarget) {
        const BlockState overlay = level.getBlockStateAtLayer(target.x, target.y, target.z, 1);

        UpdateBlockPacket overlayUpdate;
        overlayUpdate.mBlockPosition = target;
        overlayUpdate.mRuntimeId = (uint32_t) BlockStateHasher::hash(overlay.mName, overlay.mStates);
        overlayUpdate.mFlags = UpdateBlockPacket::Flag::All;
        overlayUpdate.mDataLayer = 1;
        broadcastToViewers(owner, level, targetCenter, overlayUpdate);
    }

    owner.playBlockSound(level, LevelSoundEvent::PLACE, targetCenter, (int32_t) blockHash);
    // after the place sound, with the placed block: wool and carpets dampen it
    level.postGameEvent(GameEvents::BLOCK_PLACE, targetCenter, &player, &placedState);

    if (placedBlock != nullptr)
        placedBlock->onPlaced(owner, player, target, placedState, placedWithItem, placementFace);
    else
        DataDrivenBlockActor::attach(level, target, placedState);

    BlockActor *blockActor = level.getBlockActors().find(target);
    if (blockActor != nullptr) {
        if (!snowloggingTarget)
            BlockPickItem::restoreBlockData(*blockActor, placedWithItem, owner.getCodecContext());
        // the entities the item carries stay stored in the placed block, when it has entity storage
        BlockEntityStorage *storage = blockActor->getEntityStorage();
        if (!snowloggingTarget && storage != nullptr && placedWithItem.mTag.isCompound()
            && placedWithItem.mTag.contains("BlockEntityStorage"))
            storage->load(placedWithItem.mTag);

        BlockActorDataPacket data;
        data.mBlockPosition = target;
        data.mData = blockActor->getSpawnCompound();
        broadcastToViewers(owner, level, targetCenter, data);
    }

    // Replacing grass changes the next target from this cell to its neighbour even if the ray is unchanged.
    if (!player.isSimulated() && replacesClicked && target == transaction.mBlockPosition
        && !BlockSupport::isReplaceable(placedState))
        player.allowHeldPlacementRetry();

    level.onBlockPlaced(target, placedState);
    if (!merged)
        scripts.onCustomBlockPlaced(level, target, placedState, targetState);
    return finishInteraction();
}
