#pragma once

#include "World/Actor/ActorFlags.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <cstddef>
#include <cstdint>
#include <optional>

class Level;
class MobActor;
class Path;
class ServerNetworkHandler;
struct PathOptions;

// how one minecraft:navigation.* component follows a path: one object per kind shared by every mob, what changes is
// in PathNavigation
class PathFollower {
public:
    // one tick of one mob
    struct Step {
        ServerNetworkHandler &mOwner;
        Level &mLevel;
        MobActor &mMob;
        const PathOptions &mOptions;
        Path &mPath;
        // where a climber keeps going once its path is over
        std::optional<Vector3i> &mDestination;
        // read when first asked: most ticks do not need them
        std::optional<LiquidContact> mLiquids;
        // what its goal asked for the last point of a walk
        float mEndRadius = 0.0f;

        bool isInWater();

        bool isInLiquid();
    };

    virtual ~PathFollower() = default;

    static const PathFollower &of(const MobActor &mob);

    // where the mob counts as being along its path
    virtual Vector3f position(Step &step) const = 0;

    // false in a state the path is neither searched nor moved on in, a fall for a walker
    virtual bool canUpdate(Step &step) const = 0;

    // moves the path on from there; true while a door holds the mob back
    virtual bool update(Step &step, const Vector3f &position) const = 0;

    // instead of update while the mob cannot update its path
    virtual void drift(Step &step) const {
        (void) step;
    }

    // what the move control gets, at each tick; empty when the path ends there
    virtual std::optional<Vector3f> aim(Step &step) const = 0;

    // the same without a path
    virtual std::optional<Vector3f> aimWithoutPath(Step &step) const {
        (void) step;
        return std::nullopt;
    }

    // before anything else, with or without a path
    virtual void prepare(Step &step) const {
        (void) step;
    }

    // the target of a search stays the mob's destination, path or not
    virtual bool keepsDestination() const {
        return false;
    }

    // landing lets the mob search a path
    virtual bool searchesOnGround() const {
        return true;
    }

    // while a path is followed
    virtual bool suspendsGravity() const {
        return false;
    }

    // every that many ticks and one more, a mob closer than checkDistance to where it was drops its path
    virtual int32_t checkTicks() const {
        return 100;
    }

    virtual float checkDistance() const {
        return 1.5f;
    }

protected:
    // the first point from the current one on at another height
    static size_t _endOfHeight(const Path &path, float y);

    static void _setFlag(Step &step, ActorFlag flag, bool value);
};
