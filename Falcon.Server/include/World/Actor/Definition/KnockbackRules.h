#pragma once

class Actor;
class ServerNetworkHandler;

// a minecraft:apply_knockback_rules preset, with the game's own knockback for the fields it leaves out
struct KnockbackPreset {
    float mHorizontalPower = 0.4f;
    float mVerticalPower = 0.4f;
    float mVerticalVelocityCap = 0.4f;
    float mSlowdownScale = 0.5f;
    // both powers times the square root of the damage, above 1
    bool mScalesWithDamage = false;
    // aimed: a target struck on its side goes to the other one, struck low it goes up
    bool mAlongHit = false;
    // sprinting and the knockback enchantment strengthen the push by a tenth a level instead of giving a second one
    bool mExtraMultiplies = false;
};

// writing the default strengths still replaces the sprint and enchantment bonuses for this hit
struct HitKnockback {
    float mHorizontal = 0.4f;
    float mVertical = 0.4f;
    bool mOverridden = false;
};

namespace KnockbackRules {
    // the attacker's first preset whose filter takes the target; false: no preset applies, the usual knockback does
    bool select(ServerNetworkHandler &owner, const Actor &attacker, const Actor &target, KnockbackPreset &preset);

    // turns the push of an aimed preset by where the attacker looks; (awayX, awayZ) points away from it
    void aim(const Actor &attacker, const Actor &target, KnockbackPreset &preset, float &awayX, float &awayZ);

    // the top and the bottom of the bounding box both in water
    bool isImmersedInWater(ServerNetworkHandler &owner, const Actor &actor);
}
