#pragma once

#include "World/Actor/Mob/Hostile/HostileActor.h"

class AbstractSlimeActor : public HostileActor {
public:
    static constexpr int LARGE_SIZE = 4;

    static constexpr int MEDIUM_SIZE = 2;

    static constexpr int SMALL_SIZE = 1;

    static constexpr float SIZE_SCALE = 0.52f;

    using HostileActor::HostileActor;

    // the slime attack hurts on contact with the slime as attacker
    bool hasOwnAreaAttack() const override {
        return true;
    }

    bool preventsSleep() const override {
        return false;
    }

    int getSizeVariant() const {
        return mSizeVariant;
    }

    int32_t getVariant() const override {
        return mSizeVariant;
    }

    void setSizeVariant(int variant);

    // spawn_small, spawn_medium and spawn_large say its size
    void setSpawnEvent(const std::string &event) override;

    // the components of the size it drew
    std::string getFirstEvent() const override;

    static ActorSize getSizeForVariant(int variant);
    ActorSize getSize() const override;

    float getDefaultMaxHealth() const override;

    int getExperienceDrop() const override {
        return mSizeVariant;
    }

    virtual float getContactDamage() const = 0;

    void finalizeSpawn() override;

    void kill(ServerNetworkHandler &owner, ServerPlayer *source = nullptr, int32_t lootingLevel = 0) override;

    void tick(ServerNetworkHandler &owner) override;

    void fillSpawnMetadata(EntityDataMap &metadata) const override;

    Tag saveNbt() const override;

    void loadNbt(const Tag &data) override;

protected:
    void _appendDirtyData(EntityDataMap &metadata) const override;

    // the ground left, in a hop or off an edge
    virtual void _tookOff(ServerNetworkHandler &owner);

private:
    // sent to the viewers, who squash it, stretch it and draw the splash from it
    enum class Squish : int8_t { None = 0, Landed = 1, TookOff = 2 };

    void _setSquish(Squish squish);

    void _landed(ServerNetworkHandler &owner);

    void _split(ServerNetworkHandler &owner, Level &level);

    void _attackTouchingPlayers(ServerNetworkHandler &owner);

    int mSizeVariant = LARGE_SIZE;
    int32_t mAttackCooldown = 0;
    Squish mSquish = Squish::None;
};
