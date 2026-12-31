#include "Network/ServerNetworkHandlerState.h"

#include "World/Level/Block/SignEditing.h"
#include "World/Level/Block/Actor/FlowerPotBlockActor.h"
#include "World/Level/Block/Actor/SignBlockActor.h"
#include "Core/Text/StringUtil.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/BlockPickItem.h"
#include "Network/Handler/ChunkStreamHandler.h"
#include "Server/Commands/PlayerCommandOrigin.h"
#include "Core/Debug/BedrockLog.h"
#include "Network/Handler/BadPacketHandler.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/BookHandler.h"
#include "Network/Handler/CrafterHandler.h"
#include "Network/Handler/LecternHandler.h"
#include "Network/Handler/NpcHandler.h"
#include "Network/Handler/LodestoneHandler.h"
#include "Network/Handler/ChatHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "World/Inventory/InventoryManager.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/Handler/MovementHandler.h"
#include "Network/Handler/SubChunkRequestHandler.h"
#include "Protocol/Packets/SubChunkRequestPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Packets/MapInfoRequestPacket.h"
#include "Protocol/Packets/MapCreateLockedCopyPacket.h"
#include "Protocol/Packets/ServerboundStonecutterSetRecipePacket.h"
#include "Network/Handler/MapHandler.h"
#include "Protocol/Packets/RequestChunkRadiusPacket.h"
#include "Protocol/Packets/RequestAbilityPacket.h"
#include "Protocol/Packets/ChunkRadiusUpdatedPacket.h"
#include "Protocol/Packets/NetworkStackLatencyPacket.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/CommandRequestPacket.h"
#include "Protocol/Packets/SetPlayerGameTypePacket.h"
#include "Protocol/Packets/PacketViolationWarningPacket.h"
#include "Protocol/Packets/TextPacket.h"
#include "Protocol/Packets/SetDifficultyPacket.h"
#include "Protocol/Packets/ScriptMessagePacket.h"
#include "Protocol/Packets/ServerboundPackSettingChangePacket.h"
#include "Protocol/Packets/PlayerActionPacket.h"
#include "Protocol/Packets/RespawnPacket.h"
#include "Protocol/Packets/BlockActorDataPacket.h"
#include "Protocol/Packets/BlockPickRequestPacket.h"
#include "Protocol/Packets/ActorPickRequestPacket.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/BookEditPacket.h"
#include "Protocol/Packets/LecternUpdatePacket.h"
#include "Protocol/Packets/PlayerToggleCrafterSlotRequestPacket.h"
#include "Protocol/Packets/PositionTrackingDBClientRequestPacket.h"
#include "Protocol/Packets/EmotePacket.h"
#include "Protocol/Packets/PlayerToggleArmorVisibilityRequestPacket.h"
#include "Protocol/Packets/RequestPermissionsPacket.h"
#include "Protocol/Packets/SetDefaultGameTypePacket.h"
#include "Protocol/Packets/UpdateClientOptionsPacket.h"
#include "Protocol/Packets/ContainerClosePacket.h"
#include "Protocol/Packets/VirtualContainerClosePacket.h"
#include "Protocol/Packets/CompletedUsingItemPacket.h"
#include "Protocol/Packets/CraftingEventPacket.h"
#include "Protocol/Packets/InteractPacket.h"
#include "Protocol/Packets/NpcRequestPacket.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Packets/MobEquipmentPacket.h"
#include "Protocol/Packets/PlayerHotbarPacket.h"
#include "World/Level/Block/Systems/CommandBlockSystem.h"
#include "Protocol/Packets/CommandBlockUpdatePacket.h"
#include "Protocol/Packets/StructureBlockUpdatePacket.h"
#include "Protocol/Packets/StructureTemplateDataRequestPacket.h"
#include "World/Item/ItemProperties.h"

#include <cmath>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <utility>

namespace {
    // the name scripts know a swing source by; the client may spell it in lower case
    const char *swingSourceName(const std::string &source) {
        static const char *const NAMES[] = {"Attack",   "Build", "DropItem",  "Event",  "Interact",
                                            "Mine",     "None",  "ThrowItem", "UseItem"};
        for (const char *name: NAMES) {
            if (std::equal(source.begin(), source.end(), name, name + std::strlen(name), [](char left, char right) {
                    return std::tolower((unsigned char) left) == std::tolower((unsigned char) right);
                }))
                return name;
        }
        return "None";
    }

    // a Falcon choice, not a game value: a little past the creative block reach
    const float SOUND_RELAY_RADIUS = 16.0f;

    // a position the client named, pulled back onto the sphere around the origin; a non-finite one is the origin
    Vector3f clampToRadius(const Vector3f &position, const Vector3f &origin, float radius) {
        const float dx = position.x - origin.x;
        const float dy = position.y - origin.y;
        const float dz = position.z - origin.z;
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(distance))
            return origin;
        if (distance <= radius)
            return position;
        const float scale = radius / distance;
        return Vector3f(origin.x + dx * scale, origin.y + dy * scale, origin.z + dz * scale);
    }

    bool isSignBlock(const std::string &identifier) {
        return identifier.find("sign") != std::string::npos;
    }

    void copySignString(const Tag &from, Tag &to, const char *key, size_t maximum) {
        if (from.contains(key, Tag::Type::String))
            to.putString(key, from.getString(key).substr(0, maximum));
    }

    void copySignByte(const Tag &from, Tag &to, const char *key) {
        if (from.contains(key, Tag::Type::Byte))
            to.putByte(key, from.getByte(key));
    }

    Tag sanitizedSignData(const Tag &source, const Vector3i &position, bool hanging) {
        static const size_t MAX_SIGN_TEXT = 512;
        static const size_t MAX_SIGN_OWNER = 64;

        Tag data = Tag::ofCompound();
        data.putString("id", hanging ? "HangingSign" : "Sign");
        data.putInt("x", position.x);
        data.putInt("y", position.y);
        data.putInt("z", position.z);
        copySignByte(source, data, "IsWaxed");

        // older clients send the lines flat
        const char *const legacyKeys[] = {"Text", "Text1", "Text2", "Text3", "Text4", "TextOwner"};
        for (const char *key: legacyKeys)
            copySignString(source, data, key, MAX_SIGN_TEXT);

        const char *const sideKeys[] = {"FrontText", "BackText"};
        for (const char *sideKey: sideKeys) {
            const Tag *side = source.get(sideKey);
            if (side == nullptr || !side->isCompound())
                continue;

            Tag clean = Tag::ofCompound();
            copySignString(*side, clean, "Text", MAX_SIGN_TEXT);
            copySignString(*side, clean, "FilteredText", MAX_SIGN_TEXT);
            copySignString(*side, clean, "TextOwner", MAX_SIGN_OWNER);
            copySignByte(*side, clean, "HideGlowOutline");
            copySignByte(*side, clean, "IgnoreLighting");
            copySignByte(*side, clean, "PersistFormatting");
            if (side->contains("SignTextColor", Tag::Type::Int))
                clean.putInt("SignTextColor", side->getInt("SignTextColor"));
            data.put(sideKey, clean);
        }
        return data;
    }

    // the held slot when it is empty, else the first empty one of the hotbar slots the client shows, else the held one
    int pickSlotOf(const PlayerInventory &inventory, int shownSlots) {
        const int held = inventory.getSelectedSlot();
        if (inventory.getItem(held).isAir())
            return held;

        const int slots = shownSlots > 0 && shownSlots < PlayerInventory::HOTBAR_SIZE ? shownSlots
                                                                                      : PlayerInventory::HOTBAR_SIZE;
        for (int slot = 0; slot < slots; ++slot) {
            if (inventory.getItem(slot).isAir())
                return slot;
        }
        return held;
    }

    void putPickedItem(ServerPlayer &player, ItemStack item, int shownSlots) {
        if (item.isAir() || item.mCount <= 0)
            return;

        PlayerInventory &inventory = player.getInventory();
        int existingSlot = -1;
        for (int index = 0; index < PlayerInventory::CONTAINER_SIZE; index++) {
            // a slot-locked item cannot leave its slot, not even by the swap below
            if (ItemProperties::getLockMode(inventory.getItem(index)) == ItemLockMode::LockInSlot)
                continue;
            if (PlayerInventory::canStack(inventory.getItem(index), item)) {
                existingSlot = index;
                break;
            }
        }

        if (existingSlot >= 0) {
            if (existingSlot < PlayerInventory::HOTBAR_SIZE) {
                inventory.setSelectedSlot(existingSlot);
                player.getInventoryManager().syncSelectedHotbarSlot();
            } else {
                const int slot = pickSlotOf(inventory, shownSlots);
                if (ItemProperties::getLockMode(inventory.getItem(slot)) == ItemLockMode::LockInSlot)
                    return;
                ItemStack replaced = inventory.getItem(slot);
                inventory.setItem(slot, inventory.getItem(existingSlot));
                inventory.setItem(existingSlot, std::move(replaced));
                inventory.setSelectedSlot(slot);
                player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
                player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, existingSlot);
                player.getInventoryManager().syncSelectedHotbarSlot();
            }
            return;
        }

        if (!player.isCreative())
            return;

        const int slot = pickSlotOf(inventory, shownSlots);

        // no locked item is clobbered, whatever its lock mode
        if (ItemProperties::getLockMode(inventory.getItem(slot)) != ItemLockMode::None)
            return;

        item.mCount = 1;
        inventory.setItem(slot, std::move(item));
        inventory.setSelectedSlot(slot);
        player.getInventoryManager().syncSlot(InventoryManager::InventoryId::Inventory, slot);
        player.getInventoryManager().syncSelectedHotbarSlot();
    }
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PlayerActionPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    switch (packet.mAction) {
        case PlayerActionType::StartUsingItem:
            if (!player->isDead() && !player->isAwaitingDimensionAck())
                InventoryHandler::startRiptideUse(*this, *player);
            return;
        case PlayerActionType::StartSpinAttack:
            InventoryHandler::releaseRiptide(*this, *player);
            return;
        case PlayerActionType::StartBreak:
        case PlayerActionType::BlockContinueDestroy:
            // a repeat on the block being broken keeps its progress; a ContinueBreak only marked a new block
            if (player->hasLastBlockAttacked() && player->getLastBlockAttacked() == packet.mBlockPosition
                && player->isBreakingBlock() && player->getBreakingBlockPosition() == packet.mBlockPosition)
                return;
            BlockActionHandler::startBreakingBlock(*this, *player, packet.mBlockPosition, packet.mFace);
            player->setLastBlockAttacked(packet.mBlockPosition);
            return;
        case PlayerActionType::ContinueBreak:
            if (player->isBreakingBlock() && player->getBreakingBlockPosition() == packet.mBlockPosition)
                player->setBreakingFace(packet.mFace);
            player->setLastBlockAttacked(packet.mBlockPosition);
            return;
        case PlayerActionType::AbortBreak:
            BlockActionHandler::stopBreakingBlock(*this, *player);
            player->clearLastBlockAttacked();
            return;
        case PlayerActionType::StopBreak:
            // sent right before the finishing destroy: only AbortBreak cancels, the break stays until validated
            player->clearLastBlockAttacked();
            return;
        case PlayerActionType::BlockPredictDestroy:
            BlockActionHandler::completeBreakingBlock(*this, *player, packet.mBlockPosition);
            player->clearLastBlockAttacked();
            return;
        case PlayerActionType::DimensionChangeRequestOrCreativeDestroyBlock:
            if (player->isAwaitingDimensionAck()) {
                onPlayerDimensionChangeAck(*player);
                return;
            }
            if (player->isCreative())
                BlockActionHandler::completeBreakingBlock(*this, *player, packet.mBlockPosition);
            return;
        case PlayerActionType::DimensionChangeSuccess:
            onPlayerDimensionChangeAck(*player);
            return;
        case PlayerActionType::StopSleep:
            stopSleep(*player);
            return;
        case PlayerActionType::StartItemUseOn: {
            // scripts read the block: one in reach and loaded, peeked so a far position loads nothing
            const Vector3i &position = packet.mBlockPosition;
            if (!BlockActionHandler::canInteractWithBlock(*player, position)
                || getLevelFor(*player).peekBlockPtr(position.x, position.y, position.z) == nullptr)
                return;
            mScriptEngine.onItemStartUseOn(*player, position, packet.mFace);
            return;
        }
        case PlayerActionType::StopItemUseOn: {
            const Vector3i &position = packet.mBlockPosition;
            if (BlockActionHandler::canInteractWithBlock(*player, position)
                && getLevelFor(*player).peekBlockPtr(position.x, position.y, position.z) != nullptr)
                mScriptEngine.onItemStopUseOn(*player, position);
            return;
        }
        default:
            break;
    }

    if (packet.mAction == PlayerActionType::Respawn)
        _respawnPlayer(*player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const RespawnPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    if (packet.mState != RespawnPacket::State::ClientReady)
        return;

    _respawnPlayer(*player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const SetPlayerGameTypePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    const int32_t currentGameType = player->getGameType();
    if (packet.mGamemode == currentGameType)
        return;

    SetPlayerGameTypePacket correction;
    correction.mGamemode = currentGameType;
    mNetworkHandler->send(id, correction, mCodecContext);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const EmotePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || packet.mRuntimeActorId != player->getRuntimeId()
        || packet.mEmoteId.empty() || packet.mEmoteId.size() > 256 || !_allowPacket(id, RateLimitedPacket::Emote))
        return;

    std::string emoteId = packet.mEmoteId;
    EventSignal<PlayerEmoteBeforeEvent> &playerEmote = mEventBus.before().mPlayerEmote;
    if (playerEmote.hasSubscribers()) {
        PlayerEmoteBeforeEvent emoteEvent(*player, emoteId);
        playerEmote.emit(emoteEvent);
        if (emoteEvent.isCancelled() || emoteId.empty() || emoteId.size() > 256)
            return;
    }

    mScriptEngine.onPlayerEmote(*player, emoteId);

    EmotePacket emote = packet;
    emote.mEmoteId = std::move(emoteId);
    emote.mRuntimeActorId = player->getRuntimeId();
    emote.mXuid = player->getXuid();
    // relayed to everyone: a Falcon bound, far above the length of a platform account id
    static const size_t MAX_PLATFORM_ID = 64;
    if (emote.mPlatformId.size() > MAX_PLATFORM_ID)
        emote.mPlatformId.clear();

    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned() && entry.second.getNetworkIdentifier() != id)
            mNetworkHandler->send(entry.second.getNetworkIdentifier(), emote, mCodecContext);
    }
}

// the client animates its own swing and paddles: the others only see them through this packet
void ServerNetworkHandler::handle(const NetworkIdentifier &id, const AnimatePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || packet.mRuntimeActorId != player->getRuntimeId())
        return;
    if (packet.mAction != AnimatePacket::Action::SwingArm && packet.mAction != AnimatePacket::Action::RowRight
        && packet.mAction != AnimatePacket::Action::RowLeft)
        return;
    if (packet.mAction != AnimatePacket::Action::SwingArm && !player->isRiding())
        return;
    if (!_allowPacket(id, RateLimitedPacket::Animate))
        return;

    const Vector3f &position = player->getPosition();
    BlockActionHandler::broadcastToViewers(*this, getLevelFor(*player), position, packet, player);

    if (packet.mAction != AnimatePacket::Action::SwingArm)
        return;
    player->lowerShieldForSwing();
    const std::string source = swingSourceName(packet.mSwingSource);
    // an attack waits for the input of its tick: a miss or a hit entity reports the same swing
    if (source == "Attack")
        player->getInputState().mAttackSwing = true;
    else
        getScriptEngine().onPlayerSwingStart(*player, source.c_str());
}

// sounds the client plays itself (attacks, swimming, eating...) reach the players around it
void ServerNetworkHandler::handle(const NetworkIdentifier &id, const LevelSoundEventPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || packet.mSound.empty() || packet.mSound.size() > 256
        || packet.mActorType.size() > 256 || !_allowPacket(id, RateLimitedPacket::Sound))
        return;

    // a client only makes sounds near itself, as itself; others hear them at their usual falloff
    const Vector3f &origin = player->getPosition();
    LevelSoundEventPacket sound = packet;
    sound.mPosition = clampToRadius(packet.mPosition, origin, SOUND_RELAY_RADIUS);
    if (sound.mHasFirePosition)
        sound.mFirePosition = clampToRadius(packet.mFirePosition, origin, SOUND_RELAY_RADIUS);
    if (sound.mActorUniqueId != -1)
        sound.mActorUniqueId = player->getUniqueId();
    sound.mDisableRelativeVolume = false;
    // sent to whoever views the sender, not the position it names: a client cannot reach far players with it
    BlockActionHandler::broadcastToViewers(*this, getLevelFor(*player), origin, sound, player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const SetDefaultGameTypePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !player->isOp())
        return;
    const int32_t mode = packet.mGamemode;
    if ((mode < 0 || mode > 2) && mode != (int32_t) GameType::Spectator)
        return;
    setDefaultGameType((GameType) mode);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const SetDifficultyPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !player->isOp() || packet.mDifficulty > 3)
        return;
    changeDifficulty((Difficulty) packet.mDifficulty);
}

// the pause menu's player permissions: an operator promotes or demotes another player
void ServerNetworkHandler::handle(const NetworkIdentifier &id, const RequestPermissionsPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !player->isOp())
        return;
    ServerPlayer *target = nullptr;
    for (auto &entry: mPlayers) {
        if (entry.second.getUniqueId() == packet.mUniqueActorId)
            target = &entry.second;
    }
    if (target == nullptr || target == player)
        return;

    const bool op = packet.mPermissions == PlayerPermission::Operator;
    if (op == target->isOp())
        return;
    recordPlayerOpLevel(*target, op ? CommandPermission::GameDirectors : CommandPermission::Any);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const BookEditPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    BookHandler::handleEdit(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const LecternUpdatePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !_allowPacket(id, RateLimitedPacket::Toggle))
        return;

    LecternHandler::handleUpdate(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PositionTrackingDBClientRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    LodestoneHandler::handleRequest(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PlayerToggleCrafterSlotRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !_allowPacket(id, RateLimitedPacket::Toggle))
        return;

    CrafterHandler::handleToggleSlot(*this, *player, packet);
}

// ServerNetworkHandler::handle(UpdateClientOptionsPacket): an absent field keeps its value
void ServerNetworkHandler::handle(const NetworkIdentifier &id, const UpdateClientOptionsPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;

    if (packet.mHasFilterProfanityChange)
        player->setProfanityFilterEnabled(packet.mFilterProfanityChange);
    if (packet.mHasGraphicsMode)
        player->getClientDevice().mGraphicsMode = (int32_t) packet.mGraphicsMode;
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PlayerToggleArmorVisibilityRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !_allowPacket(id, RateLimitedPacket::Toggle))
        return;

    InventoryHandler::setArmorHidden(*this, *player, packet.mHideArmor);
}

void ServerNetworkHandler::pickItem(ServerPlayer &player, ItemStack item, int shownSlots) {
    putPickedItem(player, std::move(item), shownSlots);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const BlockActorDataPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    // the editor only opens on a sign in reach
    if (!BlockActionHandler::canInteractWithBlock(*player, packet.mBlockPosition))
        return;

    // peek only: a far position must not force a chunk load
    const BlockState *statePtr = getLevelFor(*player).peekBlockPtr(packet.mBlockPosition.x, packet.mBlockPosition.y,
                                                                   packet.mBlockPosition.z);
    if (statePtr == nullptr || !isSignBlock(statePtr->mName))
        return;
    if (!packet.mData.isCompound())
        return;

    Level &level = getLevelFor(*player);
    SignBlockActor *sign = level.getBlockActors().find<SignBlockActor>(packet.mBlockPosition);
    if (sign == nullptr)
        return;

    // only the sign fields are read from the client's compound
    Tag incoming = sanitizedSignData(packet.mData, packet.mBlockPosition,
                                     statePtr->mName.find("hanging") != std::string::npos);
    bool cancelled = false;
    EventSignal<SignChangeBeforeEvent> &signChange = mEventBus.before().mSignChange;
    if (signChange.hasSubscribers()) {
        const char *const sides[] = {"FrontText", "BackText"};
        for (const char *side: sides) {
            Tag *sideData = incoming.get(side);
            if (sideData == nullptr || !sideData->isCompound())
                continue;

            std::string text = sideData->getString("Text");
            SignChangeBeforeEvent signEvent(*player, level, packet.mBlockPosition, side == sides[0], text);
            signChange.emit(signEvent);
            if (signEvent.isCancelled()) {
                cancelled = true;
                break;
            }
            sideData->putString("Text", text);
        }
    }

    // a refused write puts the sender's sign back as the server has it
    if (cancelled || !SignEditing::applyUpdate(*this, *player, *sign, incoming)) {
        if (cancelled && sign->getEditor() == player->getUniqueId())
            sign->setEditor(-1);
        BlockActorDataPacket current;
        current.mBlockPosition = packet.mBlockPosition;
        current.mData = sign->getSpawnCompound();
        mNetworkHandler->send(player->getNetworkIdentifier(), current, mCodecContext);
        return;
    }

    BlockActionHandler::broadcastBlockActorData(*this, level, *sign);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const CommandBlockUpdatePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    CommandBlockSystem::onCommandBlockUpdate(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const StructureBlockUpdatePacket &packet) {
    if (ServerPlayer *player = _getPlayer(id); player != nullptr && player->isSpawned())
        getWorldOf(getLevelFor(*player)).getStructureBlocks().update(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const StructureTemplateDataRequestPacket &packet) {
    if (ServerPlayer *player = _getPlayer(id); player != nullptr && player->isSpawned())
        getWorldOf(getLevelFor(*player)).getStructureBlocks().request(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const BlockPickRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || player->isDead())
        return;

    const Vector3f position = player->getPosition();
    const float dx = position.x - ((float) packet.mBlockPosition.x + 0.5f);
    const float dy = position.y - ((float) packet.mBlockPosition.y + 0.5f);
    const float dz = position.z - ((float) packet.mBlockPosition.z + 0.5f);
    if (dx * dx + dy * dy + dz * dz > 10000.0f)
        return;

    Level &level = getLevelFor(*player);
    // peek only: a far position must not force a chunk load
    const BlockState *statePtr = level.peekBlockPtr(packet.mBlockPosition.x, packet.mBlockPosition.y,
                                                    packet.mBlockPosition.z);
    if (statePtr == nullptr)
        return;
    const BlockState state = *statePtr;
    std::string pickIdentifier = BlockPickItem::identifierFor(state.mName);
    const BlockActor *blockActor = level.getBlockActors().find(packet.mBlockPosition);
    // the game's flower pot gives its plant, and a pot only when empty
    const auto *pot = dynamic_cast<const FlowerPotBlockActor *>(blockActor);
    const bool pickedPlant = pot != nullptr && pot->hasPlant();
    if (pickedPlant)
        pickIdentifier = BlockPickItem::identifierFor(pot->getPlant().mName);
    if (pickIdentifier.empty())
        return;

    std::shared_ptr<ItemDefinition> itemDefinition = mItemDefinitions.getDefinition(pickIdentifier);
    std::shared_ptr<BlockDefinition> blockDefinition = mBlockDefinitions.getDefinition(pickIdentifier);
    if (itemDefinition == nullptr)
        return;

    ItemStack picked;
    picked.mDefinition = std::move(itemDefinition);
    picked.mBlockDefinition = std::move(blockDefinition);
    picked.mCount = 1;

    if (blockActor != nullptr && !pickedPlant) {
        BlockPickItem::applyActorItemData(picked, *blockActor);
        if (packet.mAddUserData)
            BlockPickItem::attachBlockData(picked, *blockActor);
    }

    EventSignal<PlayerBlockPickBeforeEvent> &blockPick = mEventBus.before().mPlayerBlockPick;
    if (blockPick.hasSubscribers()) {
        PlayerBlockPickBeforeEvent event(*player, level, packet.mBlockPosition, picked);
        blockPick.emit(event);
        if (event.isCancelled())
            return;
    }
    putPickedItem(*player, std::move(picked), packet.mMaxSlots);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ActorPickRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || player->isDead())
        return;

    Actor *target = nullptr;
    ItemStack picked;
    for (const std::unique_ptr<ItemActor> &actor: mItemEntities) {
        if (actor->isRemoved() || actor->getUniqueId() != packet.mUniqueActorId)
            continue;
        target = actor.get();
        picked = actor->getItem();
        break;
    }
    if (target == nullptr) {
        ServerActor *actor = getActor(packet.mUniqueActorId);
        if (actor == nullptr || actor->isDead())
            return;
        target = actor;
        picked = createItemStack(actor->getPickItem(), 1);
    }
    if (picked.isAir() || !target->sharesLevelWith(*player))
        return;

    const Vector3f position = player->getPosition();
    const Vector3f entityPosition = target->getPosition();
    const float dx = position.x - entityPosition.x;
    const float dy = position.y - entityPosition.y;
    const float dz = position.z - entityPosition.z;
    if (dx * dx + dy * dy + dz * dz > 10000.0f)
        return;

    EventSignal<PlayerEntityPickBeforeEvent> &entityPick = mEventBus.before().mPlayerEntityPick;
    if (entityPick.hasSubscribers()) {
        PlayerEntityPickBeforeEvent event(*player, *target, picked);
        entityPick.emit(event);
        if (event.isCancelled())
            return;
    }
    putPickedItem(*player, std::move(picked), packet.mMaxSlots);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const NetworkStackLatencyPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player != nullptr)
        player->getAcknowledgements().acknowledge(packet.mTimestamp);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PlayerAuthInputPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || player->isDead())
        return;

    if (!_allowPacket(id, RateLimitedPacket::Movement))
        return;

    if (!std::isfinite(packet.mPosition.x) || !std::isfinite(packet.mPosition.y) || !std::isfinite(packet.mPosition.z)
        || !std::isfinite(packet.mRotation.x) || !std::isfinite(packet.mRotation.y)
        || !std::isfinite(packet.mRotation.z) || !std::isfinite(packet.mDelta.x) || !std::isfinite(packet.mDelta.y)
        || !std::isfinite(packet.mDelta.z)) {
        return;
    }

    std::string badPacketReason;
    if (BadPacketHandler::inspect(*player, packet, badPacketReason)) {
        _rejectBadPacket(id, badPacketReason);
        return;
    }

    if (!player->isAwaitingDimensionAck() && player->getLoginState() >= ServerPlayer::LoginState::StartGameSent)
        player->getMovementInputs().enqueue(packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const CompletedUsingItemPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    if (packet.mType != ItemUseType::Eat && packet.mType != ItemUseType::Consume)
        return;

    _completeItemUse(*player, (int32_t) packet.mItemId);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const TextPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    if (packet.mType != TextPacket::Type::Chat)
        return;

    player->markActive(mCurrentTick);

    std::string message = packet.mMessage;
    if (!acceptsPlayerMessage(*player, message))
        return;

    ChatHandler::broadcastChat(*this, *player, message);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ScriptMessagePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player != nullptr && player->isSpawned())
        mScriptEngine.onClientScriptMessage(*player, packet.mChannel, packet.mMessage);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ServerboundPackSettingChangePacket &packet) {
    const ServerPlayer *player = _getPlayer(id);
    if (player != nullptr && player->isSpawned() && player->getOpLevel() >= CommandPermission::Host)
        mScriptEngine.onPackSettingChange(packet.mPackId, packet.mPackSettingName, packet.mPackSettingValue);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const RequestChunkRadiusPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;

    std::string badPacketReason;
    if (BadPacketHandler::inspect(*player, packet, badPacketReason)) {
        _rejectBadPacket(id, badPacketReason);
        return;
    }
    if (!_allowPacket(id, RateLimitedPacket::ChunkRadius))
        return;

    int32_t granted = packet.mRadius;
    const int32_t maximum = _getServerViewDistance();

    if (granted > maximum)
        granted = maximum;
    if (granted < MIN_VIEW_DISTANCE)
        granted = MIN_VIEW_DISTANCE;

    ChunkRadiusUpdatedPacket radius;
    radius.mRadius = granted;
    mNetworkHandler->send(id, radius, mCodecContext);

    // the share of the view left to the server follows the client's hardware unless
    // server-build-radius-ratio fixes it. A client that cannot generate chunks gets everything built.
    float ratio = 1.0f;
    if (player->isClientSideGenerationCompatible()) {
        ratio = mProperties.getServerBuildRadiusRatio();
        if (ratio < 0.0f)
            ratio = ClientSideGeneration::computeServerBuildRatio(maximum, packet.mMaxRadius);
    }
    player->setServerBuildRatio(ratio);

    const int oldDistance = player->getChunkStreamState().mRadius;
    player->getChunkStreamState().mRadius = granted;
    if (oldDistance != granted) {
        EventSignal<PlayerViewDistanceChangeAfterEvent> &viewDistanceChange =
                mEventBus.after().mPlayerViewDistanceChange;
        if (viewDistanceChange.hasSubscribers()) {
            PlayerViewDistanceChangeAfterEvent event(*player, oldDistance, granted);
            viewDistanceChange.emit(event);
        }
    }
    ChunkStreamHandler::handleViewDistanceChange(*this, *player);
    _sendChunks(*player);
    _checkTerrainReady(*player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const MapInfoRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;

    MapHandler::handleInfoRequest(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const MapCreateLockedCopyPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;

    MapHandler::handleCreateLockedCopy(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ServerboundStonecutterSetRecipePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr)
        return;

    player->getInventoryManager().onClientSelectStonecutterRecipe(packet.mContainerId, packet.mRecipeIndex);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const SubChunkRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    const uint32_t asked = std::max<uint32_t>(1, (uint32_t) packet.mPositionOffsets.size());
    if (player == nullptr || !_allowPacket(id, RateLimitedPacket::SubChunk, asked))
        return;

    SubChunkRequestHandler::handleRequest(*this, *player, packet);
}

void ServerNetworkHandler::_checkTerrainReady(ServerPlayer &player) {
    LoginHandler::checkTerrainReady(*this, player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const RequestAbilityPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    if (packet.mAbility != Ability::Flying || packet.mType != AbilityValueType::Boolean)
        return;

    MovementHandler::requestFlight(*this, id, *player, packet.mBoolValue, true);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const MobEquipmentPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    std::string badPacketReason;
    if (BadPacketHandler::inspect(*player, packet, badPacketReason)) {
        _rejectBadPacket(id, badPacketReason);
        return;
    }

    InventoryHandler::handleMobEquipment(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PlayerHotbarPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    InventoryHandler::handlePlayerHotbar(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const InteractPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    if (packet.mAction == InteractPacket::Action::StopRiding) {
        if (player->isRiding())
            RideSystem::dismount(*this, *player, true);
        return;
    }

    if (packet.mAction != InteractPacket::Action::OpenInventory)
        return;

    // riding a tamed mount, the inventory key opens the mount's window
    // the mount or the player: both accepted, which one the client sends is not checked
    ServerActor *mount = player->isRiding()
                                 ? dynamic_cast<ServerActor *>(RideSystem::resolve(*this, player->getVehicleId()))
                                 : nullptr;
    if (mount != nullptr && mount->getEntityContainer() != nullptr
        && (packet.mRuntimeActorId == player->getRuntimeId() || packet.mRuntimeActorId == mount->getRuntimeId())
        && player->getInventoryManager().openEntityContainer(*mount, ContainerType::Horse))
        return;

    if (packet.mRuntimeActorId != player->getRuntimeId())
        return;

    InventoryHandler::handleOpenInventory(*this, *player);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const NpcRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || !_allowPacket(id, RateLimitedPacket::Npc))
        return;

    NpcHandler::handleRequest(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ItemStackRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    player->markActive(mCurrentTick);

    std::string badPacketReason;
    if (BadPacketHandler::inspect(*player, packet, badPacketReason)) {
        _rejectBadPacket(id, badPacketReason);
        return;
    }

    InventoryHandler::handleItemStackRequest(*this, id, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const CraftingEventPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    InventoryHandler::handleCraftingEvent(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const InventoryTransactionPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    player->markActive(mCurrentTick);

    std::string badPacketReason;
    if (BadPacketHandler::inspect(*player, packet, badPacketReason)) {
        _rejectBadPacket(id, badPacketReason);
        return;
    }

    InventoryHandler::handleTransaction(*this, *player, packet);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const ContainerClosePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned())
        return;

    player->markActive(mCurrentTick);

    InventoryHandler::handleContainerClose(*player, packet);
}

// the client tells it closed the screen, by itself or as asked; a request is the server's to send
void ServerNetworkHandler::handle(const NetworkIdentifier &id, const VirtualContainerClosePacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    if (player == nullptr || !player->isSpawned() || packet.mKind == VirtualContainerCloseKind::Request
        || !player->getInventoryManager().hasVirtualSession(packet.mSessionId))
        return;

    player->markActive(mCurrentTick);
    // the client opens no other container screen, stays busy, until this answer; before the close handlers: they may
    // open the next one
    if (packet.mKind == VirtualContainerCloseKind::Closed) {
        VirtualContainerClosePacket confirmed;
        confirmed.mSessionId = packet.mSessionId;
        confirmed.mKind = VirtualContainerCloseKind::Confirmed;
        confirmed.mCause = VirtualContainerCloseCause::Unknown;
        sendPacketTo(id, confirmed);
    }
    player->getInventoryManager().onClientCloseVirtualContainer(packet.mSessionId, packet.mCause);
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const PacketViolationWarningPacket &packet) {
    // accepted at every login step, a failed encryption handshake reports through it: one a second,
    // or before a login it is anyone's free line in the log
    if (!_allowPacket(id, RateLimitedPacket::ViolationWarning))
        return;

    // the answer a probe was waiting for is not a rejection to report
    ServerPlayer *probed = _getPlayer(id);
    if (probed != nullptr && !mProperties.getAllowUnofficialClients()
        && mClientProbes.onViolationWarning(*probed, packet))
        return;

    const char *causeName = toString((MinecraftPacketIds) packet.mPacketCauseId);
    LOG_ERROR(LogAreaID::Network, "CLIENT REJECTED PACKET id=%d (%s), type=%d, severity=%d, context: %s",
              packet.mPacketCauseId, causeName, (int) packet.mType, (int) packet.mSeverity,
              StringUtil::printable(packet.mContext).c_str());
}

void ServerNetworkHandler::handle(const NetworkIdentifier &id, const CommandRequestPacket &packet) {
    ServerPlayer *player = _getPlayer(id);
    // a modified client sends some from its loading screen, where a middleware may hold it
    if (player == nullptr || !player->isSpawned() || !_allowPacket(id, RateLimitedPacket::Command))
        return;

    player->markActive(mCurrentTick);
    LOG_INFO(LogAreaID::Server, "%s issued command: %s", player->getName().c_str(),
             StringUtil::printable(packet.mCommand, 512).c_str());

    std::string commandLine = packet.mCommand;
    EventSignal<PlayerCommandBeforeEvent> &playerCommand = mEventBus.before().mPlayerCommand;
    if (playerCommand.hasSubscribers()) {
        PlayerCommandBeforeEvent commandEvent(*player, commandLine);
        playerCommand.emit(commandEvent);
        if (commandEvent.isCancelled())
            return;
    }

    PlayerCommandOrigin sender(*this, *player, packet.mOrigin);
    sender.limitMessages();
    sender.collectOutput();
    sender.sendCollectedOutput(mCommands.dispatch(sender, commandLine));
}
