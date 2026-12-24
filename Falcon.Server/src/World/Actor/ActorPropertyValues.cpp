#include "World/Actor/ActorPropertyValues.h"

#include "Core/NBT/Tag.h"

int32_t ActorPropertyValues::getInt(const std::string &name, int32_t fallback) const {
    const auto it = mInts.find(name);
    return it == mInts.end() ? fallback : it->second;
}

float ActorPropertyValues::getFloat(const std::string &name, float fallback) const {
    const auto it = mFloats.find(name);
    return it == mFloats.end() ? fallback : it->second;
}

void ActorPropertyValues::reset(const ActorPropertyDescription &descriptor) {
    if (descriptor.mType == ActorPropertyDescription::Type::Float)
        setFloat(descriptor.mName, descriptor.mDefaultFloat);
    else if (descriptor.mType == ActorPropertyDescription::Type::Bool)
        setInt(descriptor.mName, descriptor.mDefaultBool ? 1 : 0);
    else
        setInt(descriptor.mName, descriptor.mDefaultInt);
}

EntityProperties ActorPropertyValues::toNetwork(const std::vector<ActorPropertyDescription> &schema) const {
    EntityProperties properties;
    for (const ActorPropertyDescription &descriptor: schema) {
        if (!descriptor.mClientSync)
            continue;
        if (descriptor.mType == ActorPropertyDescription::Type::Float) {
            FloatEntityProperty property;
            property.mIndex = descriptor.mIndex;
            property.mValue = getFloat(descriptor.mName, descriptor.mDefaultFloat);
            properties.mFloatProperties.push_back(property);
        } else {
            IntEntityProperty property;
            property.mIndex = descriptor.mIndex;
            property.mValue = getInt(descriptor.mName, descriptor.mDefaultInt);
            properties.mIntProperties.push_back(property);
        }
    }
    return properties;
}

Tag ActorPropertyValues::toNbt(const std::vector<ActorPropertyDescription> &schema) const {
    Tag properties = Tag::ofCompound();
    for (const ActorPropertyDescription &descriptor: schema) {
        switch (descriptor.mType) {
            case ActorPropertyDescription::Type::Int:
                properties.putInt(descriptor.mName, getInt(descriptor.mName, descriptor.mDefaultInt));
                break;
            case ActorPropertyDescription::Type::Float:
                properties.putFloat(descriptor.mName, getFloat(descriptor.mName, descriptor.mDefaultFloat));
                break;
            case ActorPropertyDescription::Type::Bool:
                properties.putByte(
                        descriptor.mName,
                        getInt(descriptor.mName, descriptor.mDefaultBool ? 1 : 0) != 0 ? 1 : 0);
                break;
            case ActorPropertyDescription::Type::Enum: {
                const int32_t index = getInt(descriptor.mName, descriptor.mDefaultInt);
                if (index >= 0 && index < (int32_t) descriptor.mEnumValues.size())
                    properties.putString(descriptor.mName, descriptor.mEnumValues[(size_t) index]);
                break;
            }
        }
    }
    return properties;
}

void ActorPropertyValues::loadNbt(const Tag &properties, const std::vector<ActorPropertyDescription> &schema) {
    for (const ActorPropertyDescription &descriptor: schema) {
        const Tag *value = properties.get(descriptor.mName);
        if (value == nullptr)
            continue;

        switch (descriptor.mType) {
            case ActorPropertyDescription::Type::Int:
                setInt(descriptor.mName, properties.getInt(descriptor.mName, descriptor.mDefaultInt));
                break;
            case ActorPropertyDescription::Type::Float:
                setFloat(descriptor.mName, properties.getFloat(descriptor.mName, descriptor.mDefaultFloat));
                break;
            case ActorPropertyDescription::Type::Bool:
                setInt(descriptor.mName, properties.getByte(descriptor.mName, 0) != 0 ? 1 : 0);
                break;
            case ActorPropertyDescription::Type::Enum: {
                const int32_t index = descriptor.findEnumIndex(
                        properties.getString(descriptor.mName, std::string()));
                if (index >= 0)
                    setInt(descriptor.mName, index);
                break;
            }
        }
    }
}
