#pragma once

#include <string>
#include <vector>

class ActorDamageSource;
enum class Difficulty : int;

class DamageCause {
public:
    static const char *findDeathMessageKey(const std::string &cause);

    static std::vector<std::string> getNames();

    static bool matches(const std::string &cause, const std::string &deathMessageKey);

    static bool matches(const std::string &cause, const ActorDamageSource &source);

    // each cause says what softens its damage
    static bool isReducedByArmor(const ActorDamageSource &source);

    static bool isReducedByEnchantments(const ActorDamageSource &source);

    static bool isReducedByResistance(const ActorDamageSource &source);

    static bool isFire(const ActorDamageSource &source);

    // a stalagmite included
    static bool isFall(const ActorDamageSource &source);

    // a helmet takes a quarter of it
    static bool fallsOnHead(const ActorDamageSource &source);

    // lands whatever hit the actor just before
    static bool ignoresHurtTime(const ActorDamageSource &source);

    // nothing on peaceful, half plus one above 2 on easy, half again on hard
    static float scaleForDifficulty(float damage, Difficulty difficulty);
};
