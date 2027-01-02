#include "World/Actor/ActorAttributes.h"

#include <algorithm>
#include <limits>

namespace {
    // negative resistance scales knockback up: 1 - resistance, the same range as the client's attribute
    const float KNOCKBACK_RESISTANCE_MINIMUM = -2.0f;
}

ActorAttributes::ActorAttributes() = default;

void ActorAttributes::_add(const std::string &name, float minimum, float maximum, float value) {
    AttributeData attribute;
    attribute.mName = name;
    attribute.mMinimum = minimum;
    attribute.mMaximum = maximum;
    attribute.mValue = value;
    attribute.mDefaultMinimum = minimum;
    attribute.mDefaultMaximum = maximum;
    attribute.mDefaultValue = value;
    if (name == "minecraft:health")
        mHealthIndex = mAttributes.size();
    mAttributes.push_back(attribute);
}

void ActorAttributes::_assign(float &field, float value) {
    if (field == value)
        return;
    field = value;
    mChanged = true;
}

ActorAttributes ActorAttributes::createPlayerDefaults() {
    const float unbounded = std::numeric_limits<float>::max();

    ActorAttributes attributes;
    attributes._add("minecraft:health", 0.0f, 20.0f, 20.0f);
    attributes._add("minecraft:player.hunger", 0.0f, 20.0f, 20.0f);
    attributes._add("minecraft:player.saturation", 0.0f, 20.0f, 5.0f);
    attributes._add("minecraft:player.exhaustion", 0.0f, 20.0f, 0.0f);
    attributes._add("minecraft:player.level", 0.0f, 24791.0f, 0.0f);
    attributes._add("minecraft:player.experience", 0.0f, 1.0f, 0.0f);
    attributes._add("minecraft:movement", 0.0f, unbounded, 0.1f);
    attributes._add("minecraft:underwater_movement", 0.0f, unbounded, 0.02f);
    attributes._add("minecraft:lava_movement", 0.0f, unbounded, 0.02f);
    attributes._add("minecraft:knockback_resistance", KNOCKBACK_RESISTANCE_MINIMUM, 1.0f, 0.0f);
    attributes._add("minecraft:absorption", 0.0f, unbounded, 0.0f);
    return attributes;
}

ActorAttributes ActorAttributes::createActorDefaults() {
    const float unbounded = std::numeric_limits<float>::max();

    ActorAttributes attributes;
    attributes._add("minecraft:health", 0.0f, 20.0f, 20.0f);
    attributes._add("minecraft:movement", 0.0f, unbounded, 0.1f);
    attributes._add("minecraft:knockback_resistance", KNOCKBACK_RESISTANCE_MINIMUM, 1.0f, 0.0f);
    attributes._add("minecraft:absorption", 0.0f, unbounded, 0.0f);
    return attributes;
}

ActorAttributes ActorAttributes::createMobDefaults() {
    const float unbounded = std::numeric_limits<float>::max();

    ActorAttributes attributes;
    attributes._add("minecraft:health", 0.0f, 20.0f, 20.0f);
    attributes._add("minecraft:movement", 0.0f, unbounded, 0.7f);
    attributes._add("minecraft:underwater_movement", 0.0f, unbounded, 0.02f);
    attributes._add("minecraft:lava_movement", 0.0f, unbounded, 0.02f);
    attributes._add("minecraft:knockback_resistance", KNOCKBACK_RESISTANCE_MINIMUM, 1.0f, 0.0f);
    attributes._add("minecraft:absorption", 0.0f, unbounded, 0.0f);
    return attributes;
}

bool ActorAttributes::ensure(const std::string &name, float minimum, float maximum, float value) {
    for (const AttributeData &attribute: mAttributes) {
        if (attribute.mName == name)
            return false;
    }

    _add(name, minimum, maximum, value);
    mChanged = true;
    return true;
}

void ActorAttributes::set(const std::string &name, float value) {
    for (AttributeData &attribute: mAttributes) {
        if (attribute.mName == name) {
            _assign(attribute.mValue, value);
            return;
        }
    }
}

void ActorAttributes::define(const std::string &name, float minimum, float maximum, float value, bool keepsCurrent) {
    for (AttributeData &attribute: mAttributes) {
        if (attribute.mName != name)
            continue;

        maximum = std::max(minimum, maximum);
        value = std::clamp(value, minimum, maximum);
        const bool full = attribute.mValue == attribute.mMaximum;
        const float current = (full || !keepsCurrent) && value != attribute.mDefaultValue ? value : attribute.mValue;
        // what a health boost adds stays over the new maximum
        const float boosted = maximum + (attribute.mMaximum - attribute.mDefaultMaximum);
        _assign(attribute.mMinimum, minimum);
        _assign(attribute.mMaximum, boosted);
        _assign(attribute.mValue, std::clamp(current, minimum, boosted));
        _assign(attribute.mDefaultMinimum, minimum);
        _assign(attribute.mDefaultMaximum, maximum);
        _assign(attribute.mDefaultValue, value);
        return;
    }
}

std::vector<AttributeData> ActorAttributes::getPlayerUpdate(bool sprinting) const {
    auto attributes = mAttributes;
    for (auto &attribute: attributes) {
        if (attribute.mName != "minecraft:movement")
            continue;
        // the same modifier the client uses
        if (sprinting) {
            AttributeModifierData modifier;
            modifier.mId = "d208fc00-42aa-4aad-9276-d5446530de43";
            modifier.mName = "Sprinting speed boost";
            modifier.mAmount = 0.3f;
            modifier.mOperation = AttributeOperation::MultiplyTotal;
            modifier.mOperand = 2;
            attribute.mModifiers.push_back(modifier);
            attribute.mValue *= 1.3f;
        }
        break;
    }
    return attributes;
}

void ActorAttributes::resetToDefault(const std::string &name) {
    for (AttributeData &attribute: mAttributes) {
        if (attribute.mName == name) {
            _assign(attribute.mValue, attribute.mDefaultValue);
            return;
        }
    }
}

void ActorAttributes::addMaximum(const std::string &name, float amount) {
    for (AttributeData &attribute: mAttributes) {
        if (attribute.mName != name)
            continue;

        _assign(attribute.mMaximum, std::max(attribute.mMinimum, attribute.mMaximum + amount));
        _assign(attribute.mValue, std::min(attribute.mValue, attribute.mMaximum));
        return;
    }
}

void ActorAttributes::setBaseMaximum(const std::string &name, float maximum) {
    for (AttributeData &attribute: mAttributes) {
        if (attribute.mName != name)
            continue;

        const float base = std::max(attribute.mMinimum, maximum);
        _assign(attribute.mMaximum, base + (attribute.mMaximum - attribute.mDefaultMaximum));
        _assign(attribute.mDefaultMaximum, base);
        _assign(attribute.mDefaultValue, base);
        _assign(attribute.mValue, std::min(attribute.mValue, attribute.mMaximum));
        return;
    }
}

float ActorAttributes::get(const std::string &name) const {
    for (const AttributeData &attribute: mAttributes) {
        if (attribute.mName == name)
            return attribute.mValue;
    }
    return 0.0f;
}

float ActorAttributes::getDefault(const std::string &name) const {
    for (const AttributeData &attribute: mAttributes) {
        if (attribute.mName == name)
            return attribute.mDefaultValue;
    }
    return 0.0f;
}

float ActorAttributes::getMinimum(const std::string &name) const {
    for (const AttributeData &attribute: mAttributes) {
        if (attribute.mName == name)
            return attribute.mMinimum;
    }
    return 0.0f;
}

float ActorAttributes::getMaximum(const std::string &name) const {
    for (const AttributeData &attribute: mAttributes) {
        if (attribute.mName == name)
            return attribute.mMaximum;
    }
    return 0.0f;
}

float ActorAttributes::getBaseMaximum(const std::string &name) const {
    for (const AttributeData &attribute: mAttributes) {
        if (attribute.mName == name)
            return attribute.mDefaultMaximum;
    }
    return 0.0f;
}

void ActorAttributes::setClamped(const std::string &name, float value) {
    for (AttributeData &attribute: mAttributes) {
        if (attribute.mName == name) {
            if (value < attribute.mMinimum)
                value = attribute.mMinimum;
            if (value > attribute.mMaximum)
                value = attribute.mMaximum;

            _assign(attribute.mValue, value);
            return;
        }
    }
}
