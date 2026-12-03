#pragma once

#include "World/Actor/Mob/Passive/PassiveActor.h"
#include "World/Level/Vibration/GameEventListener.h"

class AllayActor : public PassiveActor, private GameEventListener {
public:
    static constexpr const char *IDENTIFIER = "minecraft:allay";

    using PassiveActor::PassiveActor;
    using PassiveActor::getPosition;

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
    void handleGameEvent(Level &level, const GameEvent &event, const GameEventContext &context) override;
    bool getPosition(Level &level, Vector3f &position) const override;
    uint32_t getRange() const override;

    std::optional<Vector3i> mFavoriteNoteBlock;
    const Level *mFavoriteLevel = nullptr;
    int64_t mFavoriteUntil = 0;
};
