#include "Falcon/Plugin/PluginServerApi.h"

#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Network/Handler/LoginHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/CameraInstructionPacket.h"
#include "Protocol/Packets/CameraShakePacket.h"
#include "Protocol/Packets/PlayerSkinPacket.h"
#include "Server/CameraPresetRegistry.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/MobEquipment.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Level.h"

#include <cmath>
#include <string>

using namespace PluginApiHelpers;

namespace {
    constexpr FalconCameraEase LAST_EASE = FALCON_CAMERA_EASE_IN_OUT_BOUNCE;

    MobActor *mobOf(FalconEntity *target) {
        return dynamic_cast<MobActor *>(entity(target));
    }

    FalconItem *entityEquipment(FalconEntity *target, FalconEquipmentSlot slot) {
        const MobActor *mob = mobOf(target);
        if (mob == nullptr || slot >= (uint32_t) MobEquipment::SLOT_COUNT)
            return nullptr;
        return copyOf(mob->getEquipment().getSlot((int) slot));
    }

    int entitySetEquipment(FalconEntity *target, FalconEquipmentSlot slot, FalconItem *stack) {
        MobActor *mob = mobOf(target);
        if (mob == nullptr || slot >= (uint32_t) MobEquipment::SLOT_COUNT)
            return 0;
        mob->getEquipment().setSlot((int) slot, valueOf(stack));
        mob->getEquipment().broadcast(owner(), *mob);
        return 1;
    }

    FalconEntity *entityVehicle(FalconEntity *target) {
        const Actor *value = entity(target);
        return value->isRiding() ? toHandle(RideSystem::resolve(owner(), value->getVehicleId())) : nullptr;
    }

    uint32_t entityPassengerCount(FalconEntity *target) {
        return (uint32_t) entity(target)->getPassengers().size();
    }

    FalconEntity *entityPassenger(FalconEntity *target, uint32_t index) {
        const std::vector<int64_t> &passengers = entity(target)->getPassengers();
        return index < passengers.size() ? toHandle(RideSystem::resolve(owner(), passengers[index])) : nullptr;
    }

    int entityMount(FalconEntity *rider, FalconEntity *vehicle) {
        auto *ridden = vehicle == nullptr ? nullptr : dynamic_cast<ServerActor *>(entity(vehicle));
        if (ridden == nullptr || entity(rider) == ridden)
            return 0;
        return RideSystem::mount(owner(), *entity(rider), *ridden, false) ? 1 : 0;
    }

    void entityDismount(FalconEntity *rider) {
        Actor *value = entity(rider);
        if (value->isRiding())
            RideSystem::dismount(owner(), *value, false);
    }

    void entityEjectPassengers(FalconEntity *vehicle) {
        RideSystem::ejectAll(owner(), *entity(vehicle));
    }

    uint32_t entityTagCount(FalconEntity *target) {
        return (uint32_t) entity(target)->getTags().size();
    }

    const char *entityTag(FalconEntity *target, uint32_t index) {
        const std::vector<std::string> &tags = entity(target)->getTags();
        return index < tags.size() ? hold(tags[index]) : nullptr;
    }

    int entityHasTag(FalconEntity *target, const char *tag) {
        return tag != nullptr && entity(target)->hasTag(tag) ? 1 : 0;
    }

    int entityAddTag(FalconEntity *target, const char *tag) {
        return tag != nullptr && *tag != '\0' && entity(target)->addTag(tag) ? 1 : 0;
    }

    int entityRemoveTag(FalconEntity *target, const char *tag) {
        return tag != nullptr && entity(target)->removeTag(tag) ? 1 : 0;
    }

    FalconEntity *entityAttackTarget(FalconEntity *target) {
        const MobActor *mob = mobOf(target);
        return mob == nullptr ? nullptr : toHandle(mob->getTarget(owner()));
    }

    int entitySetAttackTarget(FalconEntity *target, FalconEntity *attacked) {
        MobActor *mob = mobOf(target);
        if (mob == nullptr)
            return 0;
        if (attacked == nullptr) {
            mob->clearTarget();
            return 1;
        }

        const Actor *victim = entity(attacked);
        if (victim == mob || !mob->canTarget(*victim))
            return 0;
        return mob->setTarget(owner(), victim->getRuntimeId()) ? 1 : 0;
    }

    int playerSpawnPoint(FalconPlayer *target, FalconBlockPos *position, FalconDimension *dimension) {
        const ServerPlayer *value = player(target);
        if (!value->hasSpawnPoint())
            return 0;
        const Vector3i &spawn = value->getSpawnPoint();
        if (position != nullptr)
            *position = FalconBlockPos{spawn.x, spawn.y, spawn.z};
        if (dimension != nullptr)
            *dimension = (FalconDimension) value->getSpawnDimension();
        return 1;
    }

    // like /spawnpoint: the position and dimension, no bed or anchor holding it
    int playerSetSpawnPoint(FalconPlayer *target, FalconLevel *handle, FalconBlockPos position) {
        if (handle == nullptr)
            return 0;
        const Level &destination = *level(handle);
        if (position.y < destination.getMinY() || position.y > destination.getMaxY())
            return 0;
        player(target)->setSpawnPosition(Vector3i(position.x, position.y, position.z),
                                         destination.getDimensionType(), destination.getName());
        return 1;
    }

    void playerClearSpawnPoint(FalconPlayer *target) {
        player(target)->clearSpawnPoint();
    }

    const char *playerLanguage(FalconPlayer *target) {
        return hold(player(target)->getLocale());
    }

    int32_t playerDeviceOs(FalconPlayer *target) {
        return player(target)->getBuildPlatform();
    }

    const char *playerSkinId(FalconPlayer *target) {
        return hold(player(target)->getSkin().mSkinId);
    }

    const uint8_t *playerSkinImage(FalconPlayer *target, uint32_t *width, uint32_t *height, uint32_t *length) {
        const SkinImageData &image = player(target)->getSkin().mSkinData;
        if (width != nullptr)
            *width = (uint32_t) image.mWidth;
        if (height != nullptr)
            *height = (uint32_t) image.mHeight;
        if (length != nullptr)
            *length = (uint32_t) image.mData.size();
        return image.mData.empty() ? nullptr : reinterpret_cast<const uint8_t *>(hold(image.mData));
    }

    const uint32_t MAX_SKIN_SIDE = 128;
    const char *const CLASSIC_SKIN_PATCH = "{\"geometry\":{\"default\":\"geometry.humanoid.custom\"}}";

    // a classic skin on the default model, told to everyone the way a client's own skin change is
    int playerSetSkin(FalconPlayer *target, const char *skinId, const uint8_t *rgba, uint32_t length, uint32_t width,
                      uint32_t height) {
        if (skinId == nullptr || skinId[0] == '\0' || rgba == nullptr || width == 0 || height == 0
            || width > MAX_SKIN_SIDE || height > MAX_SKIN_SIDE || length != width * height * 4)
            return 0;

        ServerPlayer *value = player(target);
        SerializedSkin skin = value->getSkin();
        skin.mSkinId = skinId;
        skin.mFullSkinId = skinId;
        skin.mSkinResourcePatch = CLASSIC_SKIN_PATCH;
        skin.mGeometryData = "{}";
        skin.mPersona = false;
        skin.mPersonaPieces.clear();
        skin.mSkinData.mWidth = (int32_t) width;
        skin.mSkinData.mHeight = (int32_t) height;
        skin.mSkinData.mData.assign(reinterpret_cast<const char *>(rgba), length);
        value->setSkin(skin);

        PlayerSkinPacket packet;
        packet.mUuid = LoginHandler::playerListUuid(*value);
        packet.mSkin = value->getSkin();
        packet.mNewSkinName = packet.mSkin.mSkinId;
        packet.mTrustedSkin = packet.mSkin.mTrusted;
        ServerNetworkHandler &host = owner();
        for (auto &entry: host.getPlayers()) {
            if (entry.second.isSpawned() && !entry.second.isSimulated())
                host.getNetworkHandler().send(entry.second.getNetworkIdentifier(), packet,
                                              host.getCodecContext(entry.second.getNetworkIdentifier()));
        }
        return 1;
    }

    void sendCamera(ServerPlayer &target, const CameraInstructionPacket &packet) {
        owner().getNetworkHandler().send(target.getNetworkIdentifier(), packet, owner().getCodecContext());
        target.recordCamera(packet);
    }

    bool finiteVec3(const FalconVec3 *value) {
        return value == nullptr || (std::isfinite(value->x) && std::isfinite(value->y) && std::isfinite(value->z));
    }

    int playerSetCamera(FalconPlayer *target, const char *preset, const FalconVec3 *position,
                        const FalconVec3 *rotation, float easeTime, FalconCameraEase ease) {
        if (preset == nullptr || ease > LAST_EASE || !std::isfinite(easeTime) || !finiteVec3(position)
            || !finiteVec3(rotation))
            return 0;
        const int presetId = CameraPresetRegistry::runtimeId(preset);
        if (presetId < 0)
            return 0;

        CameraSetInstruction set;
        set.mPresetRuntimeId = presetId;
        if (easeTime > 0.0f) {
            set.mEase.mHasValue = true;
            set.mEase.mTime = easeTime;
            set.mEase.mEaseType = (CameraEase) ease;
        }
        if (position != nullptr) {
            set.mHasPos = true;
            set.mPos = Vector3f((float) position->x, (float) position->y, (float) position->z);
        }
        if (rotation != nullptr) {
            set.mHasRot = true;
            set.mRot = Vector2f((float) rotation->x, (float) rotation->y);
        }

        CameraInstructionPacket packet;
        packet.mHasSetInstruction = true;
        packet.mSetInstruction = set;
        sendCamera(*player(target), packet);
        return 1;
    }

    int playerFadeCamera(FalconPlayer *target, float fadeIn, float hold, float fadeOut, uint32_t color) {
        if (!(fadeIn >= 0.0f && hold >= 0.0f && fadeOut >= 0.0f) || !std::isfinite(fadeIn + hold + fadeOut))
            return 0;

        CameraFadeInstruction fade;
        fade.mHasTimeData = true;
        fade.mTimeData.mFadeInTime = fadeIn;
        fade.mTimeData.mWaitTime = hold;
        fade.mTimeData.mFadeOutTime = fadeOut;
        fade.mHasColor = true;
        fade.mColor.mRed = (float) ((color >> 16) & 0xff) / 255.0f;
        fade.mColor.mGreen = (float) ((color >> 8) & 0xff) / 255.0f;
        fade.mColor.mBlue = (float) (color & 0xff) / 255.0f;

        CameraInstructionPacket packet;
        packet.mHasFadeInstruction = true;
        packet.mFadeInstruction = fade;
        sendCamera(*player(target), packet);
        return 1;
    }

    void playerClearCamera(FalconPlayer *target) {
        CameraInstructionPacket packet;
        packet.mHasClear = true;
        packet.mClear = true;
        sendCamera(*player(target), packet);
    }

    // Camera.setCamera with facingLocation or facingEntity: the entity's position as the camera sees it now
    int playerSetCameraFacing(FalconPlayer *target, const char *preset, const FalconVec3 *location,
                              const FalconVec3 *facingLocation, FalconEntity *facingEntity, float easeTime,
                              FalconCameraEase ease) {
        if (target == nullptr || preset == nullptr || ease > LAST_EASE || !std::isfinite(easeTime)
            || !finiteVec3(location) || !finiteVec3(facingLocation)
            || (facingLocation == nullptr) == (facingEntity == nullptr))
            return 0;
        const int presetId = CameraPresetRegistry::runtimeId(preset);
        if (presetId < 0)
            return 0;

        CameraSetInstruction set;
        set.mPresetRuntimeId = presetId;
        if (easeTime > 0.0f) {
            set.mEase.mHasValue = true;
            set.mEase.mTime = easeTime;
            set.mEase.mEaseType = (CameraEase) ease;
        }
        if (location != nullptr) {
            set.mHasPos = true;
            set.mPos = Vector3f((float) location->x, (float) location->y, (float) location->z);
        }
        set.mHasFacing = true;
        set.mFacing = facingEntity != nullptr ? entity(facingEntity)->getPosition()
                                              : Vector3f((float) facingLocation->x, (float) facingLocation->y,
                                                         (float) facingLocation->z);

        CameraInstructionPacket packet;
        packet.mHasSetInstruction = true;
        packet.mSetInstruction = set;
        sendCamera(*player(target), packet);
        return 1;
    }

    // Camera.setFov: 30 to 110 degrees; none gives the player's own back
    int playerSetCameraFov(FalconPlayer *target, float fov, float easeTime, FalconCameraEase ease) {
        if (target == nullptr || ease > LAST_EASE || !std::isfinite(easeTime) || easeTime < 0.0f
            || !(fov == 0.0f || (fov >= 30.0f && fov <= 110.0f)))
            return 0;
        CameraInstructionPacket packet;
        packet.mHasFovInstruction = true;
        CameraFovInstruction &instruction = packet.mFovInstruction;
        instruction.mClear = fov == 0.0f;
        instruction.mFov = fov;
        instruction.mEaseTime = easeTime;
        instruction.mEaseType = (CameraEase) ease;
        sendCamera(*player(target), packet);
        return 1;
    }

    // Camera.addShake: a positive duration, an intensity in (0, 4]
    int playerShakeCamera(FalconPlayer *target, float intensity, float seconds, FalconCameraShake type) {
        if (target == nullptr || type > FALCON_CAMERA_SHAKE_ROTATIONAL || !(seconds > 0.0f) || !(intensity > 0.0f)
            || intensity > 4.0f || !std::isfinite(seconds))
            return 0;
        CameraShakePacket packet;
        packet.mIntensity = intensity;
        packet.mDuration = seconds;
        packet.mShakeType = type == FALCON_CAMERA_SHAKE_ROTATIONAL ? CameraShakePacket::ShakeType::Rotational
                                                                   : CameraShakePacket::ShakeType::Positional;
        packet.mShakeAction = CameraShakePacket::ShakeAction::Add;
        owner().sendPacketTo(player(target)->getNetworkIdentifier(), packet);
        return 1;
    }

    int playerStopCameraShake(FalconPlayer *target) {
        if (target == nullptr)
            return 0;
        CameraShakePacket packet;
        packet.mIntensity = 0.0f;
        packet.mDuration = 0.0f;
        packet.mShakeType = CameraShakePacket::ShakeType::Positional;
        packet.mShakeAction = CameraShakePacket::ShakeAction::Stop;
        owner().sendPacketTo(player(target)->getNetworkIdentifier(), packet);
        return 1;
    }

    int playerAttachCamera(FalconPlayer *target, FalconEntity *attached) {
        if (target == nullptr)
            return 0;
        CameraInstructionPacket packet;
        if (attached == nullptr) {
            packet.mHasDetachFromActor = true;
            packet.mDetachFromActor = true;
        } else {
            packet.mHasAttachInstruction = true;
            packet.mAttachInstruction.mUniqueActorId = entity(attached)->getUniqueId();
        }
        sendCamera(*player(target), packet);
        return 1;
    }

    int32_t playerItemCooldown(FalconPlayer *target, FalconItem *stack) {
        if (stack == nullptr)
            return 0;
        return player(target)->getItemCooldownRemaining(*item(stack), owner().getCurrentTick());
    }

    int playerStartItemCooldown(FalconPlayer *target, FalconItem *stack, int32_t ticks) {
        if (stack == nullptr || ticks <= 0 || item(stack)->isAir())
            return 0;
        player(target)->startItemCooldown(*item(stack), owner().getCurrentTick(), ticks);
        return 1;
    }
}

void PluginServerApi::fillActors(FalconServerApi &api) {
    api.entityEquipment = FALCON_API_GUARD(entityEquipment);
    api.entitySetEquipment = FALCON_API_GUARD(entitySetEquipment);
    api.entityVehicle = FALCON_API_GUARD(entityVehicle);
    api.entityPassengerCount = FALCON_API_GUARD(entityPassengerCount);
    api.entityPassenger = FALCON_API_GUARD(entityPassenger);
    api.entityMount = FALCON_API_GUARD(entityMount);
    api.entityDismount = FALCON_API_GUARD(entityDismount);
    api.entityEjectPassengers = FALCON_API_GUARD(entityEjectPassengers);
    api.entityTagCount = FALCON_API_GUARD(entityTagCount);
    api.entityTag = FALCON_API_GUARD(entityTag);
    api.entityHasTag = FALCON_API_GUARD(entityHasTag);
    api.entityAddTag = FALCON_API_GUARD(entityAddTag);
    api.entityRemoveTag = FALCON_API_GUARD(entityRemoveTag);
    api.entityAttackTarget = FALCON_API_GUARD(entityAttackTarget);
    api.entitySetAttackTarget = FALCON_API_GUARD(entitySetAttackTarget);
    api.playerSpawnPoint = FALCON_API_GUARD(playerSpawnPoint);
    api.playerSetSpawnPoint = FALCON_API_GUARD(playerSetSpawnPoint);
    api.playerClearSpawnPoint = FALCON_API_GUARD(playerClearSpawnPoint);
    api.playerLanguage = FALCON_API_GUARD(playerLanguage);
    api.playerDeviceOs = FALCON_API_GUARD(playerDeviceOs);
    api.playerSkinId = FALCON_API_GUARD(playerSkinId);
    api.playerSkinImage = FALCON_API_GUARD(playerSkinImage);
    api.playerSetSkin = FALCON_API_GUARD(playerSetSkin);
    api.playerSetCamera = FALCON_API_GUARD(playerSetCamera);
    api.playerSetCameraFacing = FALCON_API_GUARD(playerSetCameraFacing);
    api.playerSetCameraFov = FALCON_API_GUARD(playerSetCameraFov);
    api.playerShakeCamera = FALCON_API_GUARD(playerShakeCamera);
    api.playerStopCameraShake = FALCON_API_GUARD(playerStopCameraShake);
    api.playerAttachCamera = FALCON_API_GUARD(playerAttachCamera);
    api.playerFadeCamera = FALCON_API_GUARD(playerFadeCamera);
    api.playerClearCamera = FALCON_API_GUARD(playerClearCamera);
    api.playerItemCooldown = FALCON_API_GUARD(playerItemCooldown);
    api.playerStartItemCooldown = FALCON_API_GUARD(playerStartItemCooldown);
}
