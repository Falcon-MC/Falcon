#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>
#include <set>
#include <string>

class Actor;
class Level;
class MobActor;
class ServerNetworkHandler;
class ServerPlayer;
class Tag;

// the game's names and numbers of the achievements its server awards; the client counts the others by itself
// (pickups, crafts, its own moves): nothing is sent for those
enum class AchievementId : int32_t {
    ReturnToSender = 37,
    SniperDuel = 38,
    StayinFrosty = 39,
    TasteOfYourOwnMedicine = 54,
    WhenPigsFly = 56,
    Inception = 58,
    ArtificialSelection = 60,
    SpawnTheWither = 62,
    Beaconator = 63,
    TheEndAgain = 66,
    AlternativeFuel = 72,
    ImAMarineBiologist = 75,
    Moskstraumen = 82,
    Echolocation = 83,
    WhereHaveYouBeen = 84,
    TopOfTheWorld = 85,
    SoundTheAlarm = 87,
    BuyLowSellHigh = 88,
    BeeOurGuest = 91,
    CoverMeInDebris = 94,
    StriderRiddenInLavaInOverworld = 98,
    SneakCloseToSculkSensor = 103,
    ItSpreads = 104,
    BirthdaySong = 105,
    WithOurPowersCombined = 106,
    CraftersCraftingCrafters = 110
};

// what a player earned, saved with it
class PlayerAchievements {
public:
    // commands, or a world once opened in creative
    static bool areDisabled(ServerNetworkHandler &owner, const Actor &player);

    // the only way to award: once per player, never in a world that gave its achievements up
    static void award(ServerNetworkHandler &owner, ServerPlayer &player, AchievementId id);

    // every player whose eyes are within that reach of the center, axis by axis
    static void awardAround(ServerNetworkHandler &owner, const Level &level, const Vector3f &center,
                            const Vector3f &reach, AchievementId id);

    // after a change of what the player wears or carries
    static void onArmorChanged(ServerNetworkHandler &owner, ServerPlayer &player);

    static void onInventoryChanged(ServerNetworkHandler &owner, ServerPlayer &player);

    static void onMobBucketed(ServerNetworkHandler &owner, ServerPlayer &player, const MobActor &mob);

    bool has(AchievementId id) const;

    void save(Tag &player) const;

    void load(const Tag &player);

private:
    // by name, as saved: an older save can hold some the server no longer awards
    std::set<std::string> mEarned;
};
