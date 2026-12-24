#include "World/Actor/DamageCause.h"

#include "World/Actor/ActorDamageSource.h"
#include "Server/PropertiesSettings.h"

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace {
    const uint32_t ARMOR = 1;
    const uint32_t ENCHANTMENTS = 2;
    const uint32_t RESISTANCE = 4;
    const uint32_t FIRE = 8;
    // an anvil, a falling block, a stalactite
    const uint32_t FALLS_ON_HEAD = 16;
    const uint32_t FALL = 32;
    // the death message is shared: it does not tell this cause
    const uint32_t UNTOLD = 64;
    const uint32_t SOFTENED = ARMOR | ENCHANTMENTS | RESISTANCE;
    const uint32_t UNARMORED = ENCHANTMENTS | RESISTANCE;

    struct CauseEntry {
        const char *mName;
        const char *mDeathMessageKey;
        uint32_t mTraits;
    };

    const char *const ALL_CAUSES = "all";
    const char *const GENERIC_DEATH = "death.attack.generic";

    // a cause with several messages is given its first one; the last entry is the cause of a damage without one
    const CauseEntry CAUSES[] = {{"anvil", "death.attack.anvil", SOFTENED | FALLS_ON_HEAD},
                                 {"drowning", "death.attack.drown", UNARMORED},
                                 {"entity_attack", "death.attack.mob", SOFTENED},
                                 {"entity_attack", "death.attack.player", SOFTENED},
                                 {"entity_explosion", "death.attack.explosion", SOFTENED},
                                 {"block_explosion", "death.attack.explosion", SOFTENED},
                                 {"fall", "death.fell.accident.generic", UNARMORED | FALL},
                                 {"fire", "death.attack.inFire", SOFTENED | FIRE},
                                 {"fire_tick", "death.attack.onFire", UNARMORED | FIRE},
                                 {"freezing", "death.attack.freeze", UNARMORED},
                                 {"lava", "death.attack.lava", SOFTENED | FIRE},
                                 {"lightning", "death.attack.lightningBolt", SOFTENED},
                                 {"magic", "death.attack.magic", UNARMORED},
                                 {"magic", "death.attack.indirectMagic", UNARMORED},
                                 {"magma", "death.attack.hotFloor", SOFTENED | FIRE},
                                 {"projectile", "death.attack.arrow", SOFTENED},
                                 {"projectile", "death.attack.trident", SOFTENED},
                                 {"projectile", "death.attack.fireball", SOFTENED},
                                 {"projectile", "death.attack.bullet", SOFTENED},
                                 {"projectile", "death.attack.spit", SOFTENED},
                                 {"sonic_boom", "death.attack.sonicBoom", RESISTANCE},
                                 {"stalagmite", "death.attack.stalagmite", UNARMORED | FALL},
                                 {"stalactite", "death.attack.stalactite", SOFTENED | FALLS_ON_HEAD},
                                 {"starve", "death.attack.starve", 0},
                                 {"suffocation", "death.attack.inWall", UNARMORED},
                                 {"suffocation", "death.attack.dehydration", UNARMORED},
                                 {"thorns", "death.attack.thorns", SOFTENED},
                                 {"void", "death.attack.outOfWorld", 0},
                                 {"override", GENERIC_DEATH, ENCHANTMENTS},
                                 {"contact", "death.attack.cactus", SOFTENED},
                                 {"contact", "death.attack.sweetBerry", SOFTENED},
                                 {"falling_block", "death.attack.fallingBlock", SOFTENED | FALLS_ON_HEAD},
                                 {"fireworks", "death.attack.fireworks", SOFTENED},
                                 {"fly_into_wall", "death.attack.flyIntoWall", UNARMORED},
                                 {"wither", "death.attack.wither", UNARMORED},
                                 {"self_destruct", "death.attack.suicide", 0},
                                 {"mace_smash", "death.attack.maceSmash.player", SOFTENED},
                                 {"ram_attack", "death.attack.mob", SOFTENED | UNTOLD},
                                 {"campfire", GENERIC_DEATH, SOFTENED | UNTOLD},
                                 {"soul_campfire", GENERIC_DEATH, SOFTENED | UNTOLD},
                                 {"piston", GENERIC_DEATH, SOFTENED | UNTOLD},
                                 {"charging", GENERIC_DEATH, SOFTENED | UNTOLD},
                                 {"temperature", GENERIC_DEATH, SOFTENED | UNTOLD},
                                 {"none", GENERIC_DEATH, SOFTENED | UNTOLD}};

    uint32_t traitsOf(const ActorDamageSource &source) {
        const CauseEntry &none = *std::prev(std::end(CAUSES));
        for (const CauseEntry &entry: CAUSES) {
            if (!source.mCause.empty() ? source.mCause == entry.mName
                                       : source.mDeathMessageKey == entry.mDeathMessageKey
                                                 && source.mDeathMessageKey != GENERIC_DEATH)
                return entry.mTraits;
        }
        return none.mTraits;
    }
}

const char *DamageCause::findDeathMessageKey(const std::string &cause) {
    for (const CauseEntry &entry: CAUSES) {
        if (cause == entry.mName)
            return entry.mDeathMessageKey;
    }

    return nullptr;
}

std::vector<std::string> DamageCause::getNames() {
    std::vector<std::string> names;
    for (const CauseEntry &entry: CAUSES) {
        if (std::find(names.begin(), names.end(), entry.mName) == names.end())
            names.push_back(entry.mName);
    }
    return names;
}

bool DamageCause::matches(const std::string &cause, const std::string &deathMessageKey) {
    if (cause.empty() || cause == ALL_CAUSES)
        return true;

    for (const CauseEntry &entry: CAUSES) {
        if ((entry.mTraits & UNTOLD) == 0 && cause == entry.mName && deathMessageKey == entry.mDeathMessageKey)
            return true;
    }

    return false;
}

bool DamageCause::matches(const std::string &cause, const ActorDamageSource &source) {
    if (source.mCause.empty())
        return matches(cause, source.mDeathMessageKey);
    return cause.empty() || cause == ALL_CAUSES || cause == source.mCause;
}

bool DamageCause::isReducedByArmor(const ActorDamageSource &source) {
    return (traitsOf(source) & ARMOR) != 0;
}

bool DamageCause::isReducedByEnchantments(const ActorDamageSource &source) {
    return (traitsOf(source) & ENCHANTMENTS) != 0;
}

bool DamageCause::isReducedByResistance(const ActorDamageSource &source) {
    return (traitsOf(source) & RESISTANCE) != 0;
}

bool DamageCause::isFire(const ActorDamageSource &source) {
    return (traitsOf(source) & FIRE) != 0;
}

bool DamageCause::isFall(const ActorDamageSource &source) {
    return (traitsOf(source) & FALL) != 0;
}

bool DamageCause::fallsOnHead(const ActorDamageSource &source) {
    return (traitsOf(source) & FALLS_ON_HEAD) != 0;
}

bool DamageCause::ignoresHurtTime(const ActorDamageSource &source) {
    return source.mCause == "override" || matches("self_destruct", source);
}

float DamageCause::scaleForDifficulty(float damage, Difficulty difficulty) {
    switch (difficulty) {
        case Difficulty::Peaceful:
            return 0.0f;
        case Difficulty::Easy:
            return damage > 2.0f ? damage * 0.5f + 1.0f : damage;
        case Difficulty::Hard:
            return damage * 1.5f;
        default:
            return damage;
    }
}
