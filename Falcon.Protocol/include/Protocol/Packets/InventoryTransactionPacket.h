#pragma once

#include "Protocol/InventoryCodec.h"
#include "Protocol/Packet.h"
#include "Protocol/PacketFields.h"
#include "Protocol/Types/InventoryActionData.h"
#include "Protocol/Types/InventoryTransactionType.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/LegacySetItemSlotData.h"

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <memory>
#include <vector>

#include "Protocol/Types/HandSlot.h"

class InventoryTransactionPacket : public LabelledPacket<InventoryTransactionPacket> {
public:
    using Kind = InventoryTransactionType;

    static const MinecraftPacketIds ID = MinecraftPacketIds::InventoryTransaction;

    InventoryTransactionPacket();

    MinecraftPacketIds getId() const override {
        return ID;
    }

    const char *getName() const override {
        return "InventoryTransactionPacket";
    }

    void handle(const NetworkIdentifier &id, NetworkPacketHandler &handler) const override;

    FALCON_FIELD(mLegacyRequestId, Wire::VarInt)
    int32_t mLegacyRequestId = 0;

    FALCON_FIELD(mLegacySlots, Wire::Custom, Codec{&Self::_writeLegacySlots, &Self::_readLegacySlots})
    std::vector<LegacySetItemSlotData> mLegacySlots;

    FALCON_FIELD(mTransactionType, Wire::UVarInt, DoubledPresence{}, Range{Kind::Normal, Kind::ItemRelease})
    InventoryTransactionType mTransactionType = InventoryTransactionType::Normal;

    FALCON_FIELD(mActions, Wire::Custom, DoubledPresence{}, MaxCount{100},
                 Codec{&InventoryCodec::writeInventoryActions, &InventoryCodec::readInventoryActions})
    std::vector<InventoryActionData> mActions;

    FALCON_FIELD(mRuntimeActorId, Wire::UVarLong, When{&Self::mTransactionType, Kind::ItemUseOnEntity})
    int64_t mRuntimeActorId = 0;

    FALCON_FIELD(mActionType, Wire::VarInt,
                 When{&Self::mTransactionType, Kind::ItemUse, Kind::ItemUseOnEntity, Kind::ItemRelease})
    int32_t mActionType = 0;

    FALCON_FIELD(mTriggerType, Wire::Byte, When{&Self::mTransactionType, Kind::ItemUse})
    ItemUseTriggerType mTriggerType = ItemUseTriggerType::Unknown;

    FALCON_FIELD(mBlockPosition, Wire::BlockPosition, When{&Self::mTransactionType, Kind::ItemUse})
    Vector3i mBlockPosition;

    FALCON_FIELD(mBlockFace, Wire::Byte, When{&Self::mTransactionType, Kind::ItemUse})
    int32_t mBlockFace = 0;

    FALCON_FIELD(mHotbarSlot, Wire::VarInt,
                 When{&Self::mTransactionType, Kind::ItemUse, Kind::ItemUseOnEntity, Kind::ItemRelease})
    int32_t mHotbarSlot = 0;

    // the hand came to each transaction in its own version, and a release sends it last
    FALCON_FIELD(mHand, Wire::Byte, When{&Self::mTransactionType, Kind::ItemUse},
                 Since{&ProtocolCapabilities::mItemUseHand}, OneOf{HandSlot::MainHand, HandSlot::OffHand})
    FALCON_FIELD(mHand, Wire::Byte, When{&Self::mTransactionType, Kind::ItemUseOnEntity},
                 Since{&ProtocolCapabilities::mTransactionHandOnEveryUse}, OneOf{HandSlot::MainHand, HandSlot::OffHand})
    HandSlot mHand = HandSlot::MainHand;

    FALCON_FIELD(mItemInHand, Wire::Item,
                 When{&Self::mTransactionType, Kind::ItemUse, Kind::ItemUseOnEntity, Kind::ItemRelease})
    ItemStack mItemInHand;

    FALCON_FIELD(mPlayerPosition, Wire::Vector3f, When{&Self::mTransactionType, Kind::ItemUse, Kind::ItemUseOnEntity})
    Vector3f mPlayerPosition;

    FALCON_FIELD(mClickPosition, Wire::Vector3f, When{&Self::mTransactionType, Kind::ItemUse, Kind::ItemUseOnEntity})
    Vector3f mClickPosition;

    FALCON_FIELD(mBlockDefinition, Wire::Custom, When{&Self::mTransactionType, Kind::ItemUse},
                 Codec{&Self::_writeBlock, &Self::_readBlock})
    std::shared_ptr<BlockDefinition> mBlockDefinition;

    FALCON_FIELD(mClientInteractPrediction, Wire::Byte, When{&Self::mTransactionType, Kind::ItemUse})
    ItemUsePredictedResult mClientInteractPrediction = ItemUsePredictedResult::Failure;

    FALCON_FIELD(mClientCooldownState, Wire::SignedByte, When{&Self::mTransactionType, Kind::ItemUse})
    int32_t mClientCooldownState = 0;

    FALCON_FIELD(mHeadPosition, Wire::Vector3f, When{&Self::mTransactionType, Kind::ItemRelease})
    Vector3f mHeadPosition;

    FALCON_FIELD(mHand, Wire::Byte, When{&Self::mTransactionType, Kind::ItemRelease},
                 Since{&ProtocolCapabilities::mTransactionHandOnEveryUse}, OneOf{HandSlot::MainHand, HandSlot::OffHand})

private:
    static void _writeLegacySlots(BinaryStream &stream, const PacketCodecContext &context,
                                  const InventoryTransactionPacket &packet);

    static void _readLegacySlots(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                                 InventoryTransactionPacket &packet);

    static void _writeBlock(BinaryStream &stream, const PacketCodecContext &context,
                            const std::shared_ptr<BlockDefinition> &block);

    static void _readBlock(ReadOnlyBinaryStream &stream, const PacketCodecContext &context,
                           std::shared_ptr<BlockDefinition> &outBlock);
};
