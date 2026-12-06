#pragma once

#include "Protocol/Types/EntityProperties.h"
#include "World/Actor/ActorPropertySchema.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class Tag;

// the entity property values of one actor or player: bools and enums (their value index) are stored as ints
class ActorPropertyValues {
public:
    void setInt(const std::string &name, int32_t value) {
        mInts[name] = value;
    }

    void setFloat(const std::string &name, float value) {
        mFloats[name] = value;
    }

    bool hasInt(const std::string &name) const {
        return mInts.count(name) != 0;
    }

    bool hasFloat(const std::string &name) const {
        return mFloats.count(name) != 0;
    }

    int32_t getInt(const std::string &name, int32_t fallback = 0) const;

    float getFloat(const std::string &name, float fallback = 0.0f) const;

    void reset(const ActorPropertyDescription &descriptor);

    // every property of the schema, a missing value as its default
    EntityProperties toNetwork(const std::vector<ActorPropertyDescription> &schema) const;

    Tag toNbt(const std::vector<ActorPropertyDescription> &schema) const;

    void loadNbt(const Tag &properties, const std::vector<ActorPropertyDescription> &schema);

    std::unordered_map<std::string, int32_t> &getInts() {
        return mInts;
    }

    std::unordered_map<std::string, float> &getFloats() {
        return mFloats;
    }

private:
    std::unordered_map<std::string, int32_t> mInts;
    std::unordered_map<std::string, float> mFloats;
};
