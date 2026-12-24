#pragma once

#include <cstdint>

namespace json {
    struct Value;
}

class MobActor;
class ServerNetworkHandler;

// Spell: the game's spell goals share one more flag; a mob casts one spell at a time
enum class GoalControlFlag : uint8_t { Move = 1 << 0, Look = 1 << 1, Jump = 1 << 2, Target = 1 << 3, Spell = 1 << 4 };

class Goal {
public:
    enum class Category { Behavior, Target };

    explicit Goal(Category category = Category::Behavior) : mCategory(category) {}

    virtual ~Goal() = default;

    virtual bool canUse(ServerNetworkHandler &owner, MobActor &mob) = 0;

    virtual bool canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
        return canUse(owner, mob);
    }

    virtual bool canBeInterrupted() const {
        return true;
    }

    Category category() const {
        return mCategory;
    }

    virtual void start(ServerNetworkHandler &owner, MobActor &mob) {
        (void) owner;
        (void) mob;
    }

    virtual void stop(ServerNetworkHandler &owner, MobActor &mob) {
        (void) owner;
        (void) mob;
    }

    virtual void tick(ServerNetworkHandler &owner, MobActor &mob) {
        (void) owner;
        (void) mob;
    }

    // in place of tick while a rider steers the mob: its goals neither start nor stop then
    virtual void tickSteered(ServerNetworkHandler &owner, MobActor &mob) {
        (void) owner;
        (void) mob;
    }

    // mobs have no buoyancy: the game's float goal keeps them at the surface;
    // without one (zombie, drowned) a mob sinks and walks on the bottom
    virtual bool keepsAfloat() const {
        return false;
    }

    virtual const json::Value *getRebuildKey() const {
        return nullptr;
    }

    uint8_t getRequiredControlFlags() const {
        return mRequiredControlFlags;
    }

protected:
    void setRequiredControlFlags(uint8_t flags) {
        mRequiredControlFlags = flags;
    }

private:
    Category mCategory;
    uint8_t mRequiredControlFlags = 0;
};
