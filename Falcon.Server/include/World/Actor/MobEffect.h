#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

class Actor;
class EventBus;
class Level;
class ServerNetworkHandler;
class Tag;

enum class MobEffectId : int32_t {
    Speed = 1,
    Slowness = 2,
    Haste = 3,
    MiningFatigue = 4,
    Strength = 5,
    InstantHealth = 6,
    InstantDamage = 7,
    JumpBoost = 8,
    Nausea = 9,
    Regeneration = 10,
    Resistance = 11,
    FireResistance = 12,
    WaterBreathing = 13,
    Invisibility = 14,
    Blindness = 15,
    NightVision = 16,
    Hunger = 17,
    Weakness = 18,
    Poison = 19,
    Wither = 20,
    HealthBoost = 21,
    Absorption = 22,
    Saturation = 23,
    Levitation = 24,
    FatalPoison = 25,
    ConduitPower = 26,
    SlowFalling = 27,
    BadOmen = 28,
    VillageHero = 29,
    Darkness = 30,
    TrialOmen = 31,
    WindCharged = 32,
    Weaving = 33,
    Oozing = 34,
    Infested = 35,
    RaidOmen = 36,
    Freezing = 38
};

enum class MobEffectEvent : uint8_t { Add, Modify, Remove };

inline constexpr const char *ACTIVE_EFFECTS_TAG = "ActiveEffects";

struct MobEffectInstance {
    MobEffectId mId = MobEffectId::Speed;
    int32_t mDuration = 0;
    int32_t mAmplifier = 0;
    bool mParticles = true;
    bool mAmbient = false;
    bool mInfinite = false;

    int32_t level() const {
        return mAmplifier + 1;
    }
};

const char *getMobEffectName(MobEffectId id);
bool parseMobEffect(const std::string &value, MobEffectId &id);
bool isKnownMobEffect(int32_t raw);
constexpr int32_t MAX_MOB_EFFECT_ID = (int32_t) MobEffectId::Freezing;
bool parseDefinitionMobEffect(const std::string &value, MobEffectId &id);

class MobEffect {
public:
    virtual ~MobEffect() = default;

    virtual void onAdd(Actor &, const MobEffectInstance &) const {}
    virtual void onRemove(Actor &, const MobEffectInstance &) const {}

    // a stronger or longer instance replaces the running one
    virtual void onRefresh(Actor &actor, const MobEffectInstance &previous, const MobEffectInstance &instance) const {
        onRemove(actor, previous);
        onAdd(actor, instance);
    }

    virtual void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler * = nullptr) const {}
    virtual int32_t getApplyInterval(const MobEffectInstance &) const {
        return 1;
    }
    virtual bool isInstantaneous() const {
        return false;
    }
};

class AbsorptionMobEffect final : public MobEffect {
public:
    void onAdd(Actor &, const MobEffectInstance &) const override;
    void onRemove(Actor &, const MobEffectInstance &) const override;
};

class HealthBoostMobEffect final : public MobEffect {
public:
    void onAdd(Actor &, const MobEffectInstance &) const override;
    void onRemove(Actor &, const MobEffectInstance &) const override;
    void onRefresh(Actor &, const MobEffectInstance &, const MobEffectInstance &) const override;
};

class HungerMobEffect final : public MobEffect {
public:
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
};

class InstantaneousMobEffect : public MobEffect {
public:
    bool isInstantaneous() const override {
        return true;
    }
};

class InstantHealthMobEffect final : public InstantaneousMobEffect {
public:
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
};

class InstantDamageMobEffect final : public InstantaneousMobEffect {
public:
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
};

class InvisibilityMobEffect final : public MobEffect {
public:
    void onAdd(Actor &, const MobEffectInstance &) const override;
    void onRemove(Actor &, const MobEffectInstance &) const override;
};

class LevitationMobEffect final : public MobEffect {
public:
    void onAdd(Actor &, const MobEffectInstance &) const override;
    void onRemove(Actor &, const MobEffectInstance &) const override;
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
};

class PoisonMobEffect final : public MobEffect {
public:
    explicit PoisonMobEffect(bool fatal = false) : mFatal(fatal) {}
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
    int32_t getApplyInterval(const MobEffectInstance &) const override;

private:
    bool mFatal;
};

class RegenerationMobEffect final : public MobEffect {
public:
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
    int32_t getApplyInterval(const MobEffectInstance &) const override;
};

// feeds on every tick it lasts
class SaturationMobEffect final : public MobEffect {
public:
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
};

// first application's position kept on the player; removal asks for a raid at the village there
class RaidOmenMobEffect final : public MobEffect {
public:
    void onAdd(Actor &, const MobEffectInstance &) const override;
    void onRemove(Actor &, const MobEffectInstance &) const override;

    // Actor::addEffect updates a running effect in place, only refreshing its
    // modifiers: a refreshed omen stores no position and asks for no raid
    void onRefresh(Actor &, const MobEffectInstance &, const MobEffectInstance &) const override {}
};

class SlownessMobEffect final : public MobEffect {};
class SpeedMobEffect final : public MobEffect {};
class FreezingMobEffect final : public MobEffect {
public:
    static bool isImmune(const Actor &actor);
    static bool isProtected(const Actor &actor);
    static bool isVulnerable(const Actor &actor);
};
class WitherMobEffect final : public MobEffect {
public:
    void tick(Actor &, const MobEffectInstance &, ServerNetworkHandler *owner = nullptr) const override;
    int32_t getApplyInterval(const MobEffectInstance &) const override;
};

class WeavingMobEffect final : public MobEffect {
public:
    static void onDeath(Level &level, const Actor &actor);
};

class AttackDamageMobEffect final : public MobEffect {};

class InfestedMobEffect final : public MobEffect {
public:
    static void onHurt(ServerNetworkHandler &owner, const Actor &actor);
};

class OozingMobEffect final : public MobEffect {
public:
    static void onDeath(ServerNetworkHandler &owner, Level &level, const Actor &actor);
};

class WindChargedMobEffect final : public MobEffect {
public:
    static void onDeath(ServerNetworkHandler &owner, Level &level, const Actor &actor);
};

// player death clears the active effects before the reactions can spawn entities or change blocks
class MobEffectDeathEffects {
public:
    explicit MobEffectDeathEffects(const Actor &actor);
    void apply(ServerNetworkHandler &owner, const Actor &actor) const;

private:
    bool mWindCharged;
    bool mWeaving;
    bool mOozing;
};

class MobEffectManager {
public:
    using EventCallback = std::function<void(const MobEffectInstance &, MobEffectEvent)>;
    // may rewrite the duration; false refuses the effect
    using AddFilter = std::function<bool(Actor &, MobEffectInstance &)>;
    using AddListener = std::function<void(Actor &, const MobEffectInstance &)>;

    explicit MobEffectManager(Actor &actor) : mActor(actor) {}

    static void setAddFilter(AddFilter filter) {
        sAddFilter = std::move(filter);
    }

    static void setAddListener(AddListener listener) {
        sAddListener = std::move(listener);
    }

    bool add(const MobEffectInstance &instance);
    // a null outcome bus skips the outcome signal when restoring saved effects
    bool add(const MobEffectInstance &instance, EventBus *outcomes);
    bool remove(MobEffectId id);
    void clear();

    // the ActiveEffects list of players and mobs
    Tag saveNbt() const;
    static std::vector<MobEffectInstance> readNbt(const Tag &data);
    // effects a saved mob already had: its attributes were saved with what they gave
    void restore(const std::vector<MobEffectInstance> &effects);
    bool tick(int32_t tickDiff = 1, ServerNetworkHandler *owner = nullptr);

    bool has(MobEffectId id) const;
    const MobEffectInstance *get(MobEffectId id) const;
    // in the actor's MobEffectsComponent: good until its next world change
    const std::unordered_map<int32_t, MobEffectInstance> &getAll() const;

    void setEventCallback(EventCallback callback) {
        mEventCallback = std::move(callback);
    }

    float movementSpeedMultiplier() const;
    void setMovementSpeedBonus(float bonus);
    // what the effects change on the actor, from the default attributes
    void refreshDerivedAttributes();
    float advanceFreezing(bool rising);
    void resetFreezing();
    int32_t getFreezingTicks() const {
        return mFreezingTicks;
    }
    bool hasResistance() const {
        return has(MobEffectId::Resistance);
    }

    bool consumeAttributesDirty() {
        const bool dirty = mAttributesDirty;
        mAttributesDirty = false;
        return dirty;
    }

private:
    static std::unique_ptr<MobEffect> create(MobEffectId id);
    const MobEffect &effect(MobEffectId id) const;
    // looked up at each use: a hook or an event can move the actor to another world, which moves its effects
    std::unordered_map<int32_t, MobEffectInstance> &_effects() const;
    void emit(const MobEffectInstance &instance, MobEffectEvent event) const;

    static inline AddFilter sAddFilter;
    static inline AddListener sAddListener;

    Actor &mActor;
    EventCallback mEventCallback;
    bool mAttributesDirty = false;
    float mMovementSpeedBonus = 0.0f;
    int32_t mFreezingTicks = 0;
    int32_t mFreezingDamageTicks = 0;
    // the keys one tick walks; kept for its capacity: no allocation per tick
    std::vector<int32_t> mTickKeys;
};

using MobEffectSystem = MobEffectManager;
