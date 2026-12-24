#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class Actor;
struct ActorPropertyDescription;
class ActorPropertyValues;
class Level;
class ServerNetworkHandler;
class ServerPlayer;

// what an Entity or Player of scripts does to an actor, without the script values: plugins take the same paths
namespace ScriptActorActions {
    enum class State { Sneaking, Sprinting, Climbing, Falling, InWater, OnGround, Sleeping, Swimming, Gliding, Jumping,
                       Emoting };

    bool state(ServerNetworkHandler &host, Actor &actor, State state);

    // the eyes of a player as its pose sets them
    float eyeHeight(const ServerPlayer &player);

    // degrees, taken as they are; nothing is sent
    void turn(Actor &actor, float pitch, float yaw);

    // degrees, wrapped; viewers see the actor turn
    void setRotation(ServerNetworkHandler &host, Actor &actor, float pitch, float yaw);

    // from the eyes of a player, the feet of anything else; a zero direction gives 0
    void lookAt(ServerNetworkHandler &host, Actor &actor, const Vector3f &target);

    void setMotion(ServerNetworkHandler &host, Actor &actor, const Vector3f &motion);

    // the property schema and values of a player or a server actor; null values for anything else
    struct PropertyStore {
        const std::vector<ActorPropertyDescription> *mSchema = nullptr;
        ActorPropertyValues *mValues = nullptr;

        const ActorPropertyDescription *find(const std::string &name) const;
    };

    PropertyStore properties(Actor &actor);

    void syncProperties(ServerNetworkHandler &host, Actor &actor);

    // the location, distance and count parts of EntityQueryOptions
    struct Area {
        Vector3f mCenter;
        double mMinDistance = -1.0;
        double mMaxDistance = -1.0;
        bool mHasVolume = false;
        Vector3f mVolume;
        // nearest first when closest, farthest first otherwise; 0 keeps every match unsorted
        size_t mClosest = 0;
        size_t mFarthest = 0;
    };

    // Entity.runCommand and Dimension.runCommand: error set for a syntax, permission or unknown command, with its
    // message; otherwise how many targets the command worked on
    struct CommandRun {
        bool mError = false;
        std::string mMessage;
        int32_t mSuccessCount = 0;
    };

    CommandRun runCommand(ServerNetworkHandler &host, Level &level, Actor *entity, const std::string &commandLine);

    enum class Scope { PlayersOnly, Entities, EntitiesAndItems };

    // live entities, dropped items when asked, then spawned players, of the level (every level for null) inside
    // the area that accept takes
    std::vector<Actor *> select(ServerNetworkHandler &host, const Level *level, Scope scope, const Area &area,
                                const std::function<bool(Actor &)> &accept);
}
