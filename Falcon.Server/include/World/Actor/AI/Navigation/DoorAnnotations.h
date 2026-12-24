#pragma once

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

class BlockState;
class Level;
class MobActor;
class ServerNetworkHandler;
struct BreakDoorAnnotationComponent;
struct OpenDoorAnnotationComponent;
struct PathOptions;

// minecraft:annotation.open_door and break_door: what a mob does each tick to the doors of its path
class DoorAnnotations {
public:
    static void tick(ServerNetworkHandler &owner, MobActor &mob);

    static bool isDoor(const BlockState &state);

    // the panel of that door stands between that point of the path and the next
    static bool blocksWay(Level &level, const MobActor &mob, const Vector3i &door, const BlockState &state,
                          const Vector3f &point, const Vector3f &next);

    // the difficulty and mobgriefing let the mob break what it finds on its path; an iron door never gives in
    static bool canBreak(ServerNetworkHandler &owner, Level &level, const PathOptions &options,
                         const BlockState &state);

private:
    static void _tickOpen(ServerNetworkHandler &owner, MobActor &mob);

    static void _tickBreak(ServerNetworkHandler &owner, MobActor &mob);

    static void _swingBack(ServerNetworkHandler &owner, MobActor &mob, OpenDoorAnnotationComponent &state);

    static void _stopBreaking(ServerNetworkHandler &owner, MobActor &mob, BreakDoorAnnotationComponent &state);
};
