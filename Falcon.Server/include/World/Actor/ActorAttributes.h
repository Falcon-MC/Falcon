#pragma once

#include "Protocol/Types/AttributeData.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

class ActorAttributes {
public:
    ActorAttributes();

    static ActorAttributes createPlayerDefaults();

    static ActorAttributes createActorDefaults();

    // what every living mob starts with, before its definition gives its own values
    static ActorAttributes createMobDefaults();

    // adds the attribute when missing; false when it was already there
    bool ensure(const std::string &name, float minimum, float maximum, float value);

    void set(const std::string &name, float value);

    // new bounds, and a new value that is also the one it resets to; with keepsCurrent an attribute that is not full
    // keeps the value it has, within the bounds
    void define(const std::string &name, float minimum, float maximum, float value, bool keepsCurrent);

    void resetToDefault(const std::string &name);

    void addMaximum(const std::string &name, float amount);

    // what a health boost adds stays over the new maximum
    void setBaseMaximum(const std::string &name, float maximum);

    float get(const std::string &name) const;

    // no search by name: asked of every actor, several times a tick
    float getHealth() const {
        return mHealthIndex < mAttributes.size() ? mAttributes[mHealthIndex].mValue : 0.0f;
    }

    float getDefault(const std::string &name) const;

    float getMinimum(const std::string &name) const;

    float getMaximum(const std::string &name) const;

    // the maximum without what the effects add
    float getBaseMaximum(const std::string &name) const;

    void setClamped(const std::string &name, float value);

    const std::vector<AttributeData> &getAll() const {
        return mAttributes;
    }

    std::vector<AttributeData> getPlayerUpdate(bool sprinting) const;

    // whether a value or a bound changed since the last call
    bool takeChanged() {
        return std::exchange(mChanged, false);
    }

private:
    void _add(const std::string &name, float minimum, float maximum, float value);
    void _assign(float &field, float value);

    std::vector<AttributeData> mAttributes;
    size_t mHealthIndex = SIZE_MAX;
    bool mChanged = false;
};
