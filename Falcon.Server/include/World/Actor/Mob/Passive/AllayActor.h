#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"
#include "World/Level/Vibration/GameEventListener.h"

#include <utility>

class AllayActor : public PassiveActor, private GameEventListener {
public:
    static constexpr const char *IDENTIFIER = "minecraft:allay";

    using PassiveActor::PassiveActor;
    using PassiveActor::getPosition;

    void tick(ServerNetworkHandler &owner) override;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player) override;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

    GameEventListener *getGameEventListener() override;

    std::optional<Vector3i> getFavoriteNoteBlock(ServerNetworkHandler &owner);

    ActorSize getSize() const override {
        return nominalSizeOr({0.6f, 0.6f});
    }

    float getDefaultMaxHealth() const override {
        return 20.0f;
    }

    int getExperienceDrop() const override {
        return 0;
    }

    bool hasGravity() const override {
        return false;
    }

private:
    bool _hearsJukebox(Level &level) const;
    bool _isInFavoriteLevel() const;

    void handleGameEvent(Level &level, const GameEvent &event, const GameEventContext &context) override;
    bool getPosition(Level &level, Vector3f &position) const override;
    uint32_t getRange() const override;

    std::optional<Vector3i> mFavoriteNoteBlock;
    std::optional<std::pair<uint32_t, DimensionType>> mFavoriteLevel;
    int64_t mFavoriteTicks = 0;
    int32_t mDuplicationCooldown = 0;
};
