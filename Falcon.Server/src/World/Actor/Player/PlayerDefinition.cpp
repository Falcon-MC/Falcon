#include "World/Actor/Player/PlayerDefinition.h"

#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/SpellEffects.h"

#include <algorithm>
#include <cmath>
#include <random>

namespace {
    using ComponentId = EntityDefinitions::ComponentId;

    const std::string PLAYER_IDENTIFIER = "minecraft:player";
    const std::string SPELL_EFFECTS = "minecraft:spell_effects";
    const float DEFAULT_UNARMED_DAMAGE = 1.0f;
    const float DEFAULT_DAYS_UNTIL_INSOMNIA = 3.0f;

    struct AttributeComponent {
        std::string mName;
        // set again, it only clamps the value the player has, unless that one is full
        bool mKeepsCurrent;
    };

    const std::string HEALTH = "minecraft:health";
    // the components that set an attribute; ExperienceManager keeps the level and its progress
    const AttributeComponent ATTRIBUTE_COMPONENTS[] = {{HEALTH, true},
                                                       {"minecraft:player.hunger", true},
                                                       {"minecraft:player.saturation", true},
                                                       {"minecraft:player.exhaustion", true},
                                                       {"minecraft:movement", false},
                                                       {"minecraft:underwater_movement", false},
                                                       {"minecraft:lava_movement", false},
                                                       {"minecraft:knockback_resistance", false},
                                                       {"minecraft:absorption", false}};

    float numberIn(const json::Value &component, const char *key, float fallback) {
        const json::Value *value = component.get(key);
        return value == nullptr ? fallback : (float) value->number(fallback);
    }

    float rolledValue(const json::Value &component, float fallback) {
        const json::Value *value = component.get("value");
        if (value == nullptr || !value->isObject())
            return numberIn(component, "value", fallback);

        static std::mt19937 generator(std::random_device{}());
        const float minimum = numberIn(*value, "range_min", fallback);
        const float maximum = numberIn(*value, "range_max", minimum);
        return maximum > minimum ? std::uniform_real_distribution<float>(minimum, maximum)(generator) : minimum;
    }

    void applyAttribute(ActorAttributes &attributes, const AttributeComponent &attribute, const json::Value &component) {
        const auto &all = attributes.getAll();
        const auto current = std::find_if(all.begin(), all.end(), [&attribute](const AttributeData &entry) {
            return entry.mName == attribute.mName;
        });
        if (current == all.end())
            return;

        // a bound left out stays: a health without a max never goes over the 20 a player starts with
        const float first = numberIn(component, "min", current->mDefaultMinimum);
        const float second = numberIn(component, "max", current->mDefaultMaximum);
        const float minimum = std::min(first, second);
        float maximum = std::max(first, second);
        float value = std::clamp(rolledValue(component, current->mDefaultValue), minimum, maximum);
        // the value of a health is its maximum too, whatever max says
        if (attribute.mName == HEALTH) {
            value = std::round(value);
            maximum = value;
        }
        attributes.define(attribute.mName, minimum, maximum, value, attribute.mKeepsCurrent);
    }
}

const DefinitionState &PlayerDefinition::_activeState() const {
    if (mState.mComponentsDirty)
        mState.rebuild(PLAYER_IDENTIFIER, [](const EntityDefinitions::Component &) {});
    return mState;
}

const json::Value *PlayerDefinition::getJson() const {
    return mState.resolve(PLAYER_IDENTIFIER);
}

const EntityDefinitions::Component *PlayerDefinition::findComponent(EntityDefinitions::ComponentId id) const {
    return _activeState().find((uint32_t) id);
}

const json::Value *PlayerDefinition::getComponent(const std::string &name) const {
    const EntityDefinitions::Component *component = _activeState().find(EntityDefinitions::findComponentId(name));
    return component == nullptr ? nullptr : component->mJson;
}

const std::vector<std::string> &PlayerDefinition::getTypeFamilies() const {
    static const std::vector<std::string> PLAYER_FAMILY = {"player"};
    static const std::vector<std::string> NO_FAMILY;
    if (getJson() == nullptr)
        return PLAYER_FAMILY;
    const auto *families = getFields<std::vector<std::string>>(ComponentId::TypeFamily);
    return families == nullptr ? NO_FAMILY : *families;
}

float PlayerDefinition::getUnarmedDamage() const {
    const json::Value *attack = getComponent("minecraft:attack");
    return attack == nullptr ? DEFAULT_UNARMED_DAMAGE : numberIn(*attack, "damage", DEFAULT_UNARMED_DAMAGE);
}

float PlayerDefinition::getScale() const {
    const auto *scale = getFields<EntityDefinitions::NumericValue>(ComponentId::Scale);
    const float value = scale == nullptr ? 1.0f : scale->mValue.value_or(1.0f);
    return value > 0.0f && std::isfinite(value) ? value : 1.0f;
}

ExhaustionComponent PlayerDefinition::getExhaustionCosts() const {
    ExhaustionComponent costs;
    const json::Value *values = getComponent("minecraft:exhaustion_values");
    if (values == nullptr)
        return costs;

    costs.mHeal = numberIn(*values, "heal", costs.mHeal);
    costs.mJump = numberIn(*values, "jump", costs.mJump);
    costs.mSprintJump = numberIn(*values, "sprint_jump", costs.mSprintJump);
    costs.mMine = numberIn(*values, "mine", costs.mMine);
    costs.mAttack = numberIn(*values, "attack", costs.mAttack);
    costs.mWalk = numberIn(*values, "walk", costs.mWalk);
    costs.mSprint = numberIn(*values, "sprint", costs.mSprint);
    costs.mSwim = numberIn(*values, "swim", costs.mSwim);
    costs.mLunge = numberIn(*values, "lunge", costs.mLunge);
    return costs;
}

std::optional<float> PlayerDefinition::getDaysUntilInsomnia() const {
    const json::Value *insomnia = getComponent("minecraft:insomnia");
    if (insomnia != nullptr)
        return numberIn(*insomnia, "days_until_insomnia", DEFAULT_DAYS_UNTIL_INSOMNIA);
    if (getJson() == nullptr)
        return DEFAULT_DAYS_UNTIL_INSOMNIA;
    return std::nullopt;
}

const json::Value *PlayerDefinition::addComponentGroup(const std::string &group) {
    if (getJson() == nullptr || !mState.addGroup(group))
        return nullptr;

    const json::Value *added = mState.findGroup(group);
    if (added != nullptr)
        mAddedGroups.push_back(added);
    mGroupsChanged = true;
    return added;
}

const json::Value *PlayerDefinition::removeComponentGroup(const std::string &group) {
    if (getJson() == nullptr || !mState.removeGroup(group))
        return nullptr;

    mGroupsChanged = true;
    return mState.findGroup(group);
}

bool PlayerDefinition::giveComponent(const std::string &name, const std::string &text) {
    const auto *component = EntityDefinitions::internOwn(name, text);
    if (component == nullptr)
        return false;
    if (!mState.give(*component))
        return true;

    mAddedGroups.push_back(component->mGroup.get());
    mGroupsChanged = true;
    return true;
}

const json::Value *PlayerDefinition::takeComponentBack(const std::string &name) {
    const auto *component = mState.takeBack(name);
    if (component == nullptr)
        return nullptr;

    mGroupsChanged = true;
    return component->mGroup.get();
}

void PlayerDefinition::applyAttributes(ActorAttributes &attributes) const {
    for (const AttributeComponent &attribute: ATTRIBUTE_COMPONENTS) {
        if (const json::Value *component = getComponent(attribute.mName))
            applyAttribute(attributes, attribute, *component);
    }
}

void PlayerDefinition::applyAddedAttributes(ActorAttributes &attributes) {
    for (const AttributeComponent &attribute: ATTRIBUTE_COMPONENTS) {
        const json::Value *component = nullptr;
        for (const json::Value *group: mAddedGroups) {
            if (const json::Value *added = group->get(attribute.mName))
                component = added;
        }
        if (component != nullptr)
            applyAttribute(attributes, attribute, *component);
    }
    mAddedGroups.clear();
}

void PlayerDefinition::tickSpellEffects(ServerNetworkHandler &owner, Actor &player) {
    SpellEffects::tick(owner, player, mState, getComponent(SPELL_EFFECTS));
}

void PlayerDefinition::saveNbt(Tag &data) const {
    mState.saveGroups(data, PLAYER_IDENTIFIER);
    mState.saveOwn(data);
}

void PlayerDefinition::loadNbt(const Tag &data) {
    mAddedGroups.clear();
    mState.loadGroups(data, PLAYER_IDENTIFIER);
    mState.loadOwn(data);
    // a loaded player got its spell effects before it was saved
    mState.mSpellEffects = getComponent(SPELL_EFFECTS);
}
