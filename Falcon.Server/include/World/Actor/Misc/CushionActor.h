#pragma once

#include "World/Actor/ServerActor.h"

class CushionActor final : public ServerActor {
public:
    static constexpr const char *IDENTIFIER = "minecraft:cushion";

    static constexpr int32_t SUPPORT_CHECK_PERIOD = 100;

    CushionActor(uint64_t runtimeId, const std::string &identifier);

    // minecraft:cushion collision_box: 0.999 wide, 0.249 tall
    ActorSize getSize() const override {
        return nominalSizeOr({0.999f, 0.249f});
    }

    // minecraft:rideable seat position [0, 0.0625, 0]; the synced seat adds the rider's height offset on top
    Vector3f getSeatOffset() const override {
        return Vector3f(0.0f, 0.0625f, 0.0f);
    }

    // minecraft:rideable dismount_mode on_top_center: riders step off onto the top of the cushion
    Vector3f getDismountPosition(size_t index, size_t passengerCount) const override {
        (void) index;
        (void) passengerCount;
        const Vector3f position = getPosition();
        return Vector3f(position.x, position.y + getSize().mHeight, position.z);
    }

    void setColor(uint8_t color) {
        mColor = color;
    }

    uint8_t getColor() const {
        return mColor;
    }

    std::string getPickItem() const override;

    void tick(ServerNetworkHandler &owner) override;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) override;

    bool onHurt(ServerNetworkHandler &owner, float amount, ServerPlayer *source) override;

    bool isExpired() const override {
        return mExpired;
    }

    void fillSpawnMetadata(EntityDataMap &metadata) const override;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

private:
    bool hasSupportingBlock(ServerNetworkHandler &owner) const;

    void breakCushion(ServerNetworkHandler &owner, bool dropItem);

    uint8_t mColor = 0;
    bool mExpired = false;
};
