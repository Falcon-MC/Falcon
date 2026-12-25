#include "World/Actor/Misc/CushionActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Component/CushionSurvivalComponent.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/BlockShape.h"
#include "Core/Color/DyeColor.h"
#include "Core/Event/Event.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/BlockStateHasher.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/StartGameTypes.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <cmath>
#include <random>

FALCON_REGISTER_ACTOR(CushionActor, CushionActor::IDENTIFIER);

namespace {
    constexpr int32_t ACTOR_DATA_VARIANT = 2;

    constexpr const char *TAG_COLOR = "Color";

    constexpr const char *ITEM_SUFFIX = "_cushion";

    constexpr const char *WOOL_SUFFIX = "_wool";

    constexpr float SUPPORT_PROBE_DEPTH = 0.015625f;
    constexpr int32_t MIN_CHECK_TICKS = 80;
    constexpr int32_t CHECK_TICKS_SPREAD = 40;

    std::mt19937 &checkRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }
}

CushionActor::CushionActor(uint64_t runtimeId, const std::string &identifier) : ServerActor(runtimeId, identifier) {
    getFlags().set(ActorFlag::HasGravity, false);
}

// the block 1/64 under the cushion must have a collision shape: a slab or a fence holds it
bool CushionActor::hasSupportingBlock(ServerNetworkHandler &owner) const {
    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();
    const int32_t x = (int32_t) std::floor(position.x);
    const int32_t y = (int32_t) std::floor(position.y - SUPPORT_PROBE_DEPTH);
    const int32_t z = (int32_t) std::floor(position.z);

    return BlockShape::hasCollision(level.getBlockState(x, y, z), this);
}

void CushionActor::tick(ServerNetworkHandler &owner) {
    if (mExpired)
        return;

    int32_t &ticksToCheck = _entity().get_or_emplace<CushionSurvivalComponent>().mTicksToCheck;
    if (ticksToCheck-- > 0)
        return;

    ticksToCheck = MIN_CHECK_TICKS + std::uniform_int_distribution<int32_t>(0, CHECK_TICKS_SPREAD)(checkRandom());
    if (!hasSupportingBlock(owner))
        breakCushion(owner, true);
}

void CushionActor::breakCushion(ServerNetworkHandler &owner, bool dropItem) {
    if (mExpired)
        return;

    mExpired = true;

    RideSystem::ejectAll(owner, *this);

    Level &level = owner.getLevelFor(*this);
    const Vector3f position = getPosition();

    owner.playLevelSound(level, LevelSoundEvent::DEATH, position, IDENTIFIER, -1);

    BlockState wool;
    wool.mName = DyeColor::identifier(mColor, WOOL_SUFFIX);

    owner.broadcastLevelEvent(level, LevelEventPacket::Event::ParticleDestroy,
                              Vector3f(position.x, position.y + 0.5f, position.z),
                              (int32_t) BlockStateHasher::hash(wool.mName, wool.mStates));

    if (dropItem)
        owner.spawnItemActor(level, DyeColor::identifier(mColor, ITEM_SUFFIX), 1, position);
}

std::string CushionActor::getPickItem() const {
    return DyeColor::identifier(mColor, ITEM_SUFFIX);
}

bool CushionActor::onInteract(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (mExpired || hasPassengers())
        return false;

    return RideSystem::mount(owner, player, *this, true);
}

bool CushionActor::onHurt(ServerNetworkHandler &owner, float amount, ServerPlayer *source) {
    (void) amount;

    if (mExpired)
        return true;

    const bool creative = source != nullptr && source->isCreative();
    breakCushion(owner, !creative);
    return true;
}

void CushionActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    EntityDataEntry flags;
    flags.mId = ActorFlags::FLAGS_DATA_ID;
    flags.mFormat = EntityDataFormat::Long;
    flags.mLongValue = getFlags().getLowBits();
    metadata.mEntries.push_back(flags);

    EntityDataEntry flags2;
    flags2.mId = ActorFlags::FLAGS_2_DATA_ID;
    flags2.mFormat = EntityDataFormat::Long;
    flags2.mLongValue = getFlags().getHighBits();
    metadata.mEntries.push_back(flags2);


    EntityDataEntry flags3;

    flags3.mId = ActorFlags::FLAGS_3_DATA_ID;

    flags3.mFormat = EntityDataFormat::Long;

    flags3.mLongValue = getFlags().getExtendedBits();
metadata.mEntries.push_back(flags3);


    EntityDataEntry nameplateDistance;

    nameplateDistance.mId = ActorFlags::NAMEPLATE_RENDER_DISTANCE_DATA_ID;

    nameplateDistance.mFormat = EntityDataFormat::Float;

    nameplateDistance.mFloatValue = getNameplateRenderDistance();

    metadata.mEntries.push_back(nameplateDistance);

    EntityDataEntry variant;
    variant.mId = ACTOR_DATA_VARIANT;
    variant.mFormat = EntityDataFormat::Int;
    variant.mIntValue = DyeColor::invert(mColor);
    metadata.mEntries.push_back(variant);
}

Tag CushionActor::saveNbt() const {
    Tag data = ServerActor::saveNbt();
    data.putByte(TAG_COLOR, (int8_t) mColor);
    return data;
}

void CushionActor::loadNbt(const Tag &data) {
    ServerActor::loadNbt(data);
    mColor = DyeColor::clamp((uint8_t) data.getByte(TAG_COLOR, 0));
}
