#pragma once

#include "Core/Math/Vector3f.h"
#include "Network/ServerNetworkHandler.h"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>

// what the game only shows scripts from the next tick on: a push does not change the velocity read in the same tick,
// and a fire put out stays listed until then
class ScriptTickState {
public:
    // called before a push: the first velocity of the tick is the one scripts keep reading
    static void rememberVelocity(const ServerNetworkHandler &host, int64_t uniqueId, const Vector3f &velocity) {
        _of(host).mVelocities.try_emplace(uniqueId, velocity);
    }

    static void forgetVelocity(const ServerNetworkHandler &host, int64_t uniqueId) {
        _of(host).mVelocities.erase(uniqueId);
    }

    static const Vector3f *velocity(const ServerNetworkHandler &host, int64_t uniqueId) {
        const auto &velocities = _of(host).mVelocities;
        const auto found = velocities.find(uniqueId);
        return found == velocities.end() ? nullptr : &found->second;
    }

    static void rememberExtinguished(const ServerNetworkHandler &host, int64_t uniqueId) {
        _of(host).mExtinguished.insert(uniqueId);
    }

    static bool wasExtinguished(const ServerNetworkHandler &host, int64_t uniqueId) {
        return _of(host).mExtinguished.contains(uniqueId);
    }

    // mobs and items stand on the ground until their first tick tells
    static void rememberSpawned(const ServerNetworkHandler &host, int64_t uniqueId) {
        _of(host).mSpawned.insert(uniqueId);
    }

    static bool hasJustSpawned(const ServerNetworkHandler &host, int64_t uniqueId) {
        return _of(host).mSpawned.contains(uniqueId);
    }

private:
    struct State {
        const ServerNetworkHandler *mHost = nullptr;
        int64_t mTick = -1;
        std::unordered_map<int64_t, Vector3f> mVelocities;
        std::unordered_set<int64_t> mExtinguished;
        std::unordered_set<int64_t> mSpawned;
    };

    static State &_of(const ServerNetworkHandler &host) {
        static State state;
        if (state.mHost != &host || state.mTick != host.getCurrentTick()) {
            state.mHost = &host;
            state.mTick = host.getCurrentTick();
            state.mVelocities.clear();
            state.mExtinguished.clear();
            state.mSpawned.clear();
        }
        return state;
    }
};
