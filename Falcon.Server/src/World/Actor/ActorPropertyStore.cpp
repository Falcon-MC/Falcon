#include "World/Actor/ActorPropertyStore.h"

#include "World/Actor/Definition/Molang.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

ActorPropertyStore ActorPropertyStore::of(const Actor &actor) {
    Actor &holder = const_cast<Actor &>(actor);
    ActorPropertyStore store;
    if (actor.hasKind<PlayerComponent>()) {
        store.mSchema = ServerPlayer::getPropertySchema();
        store.mValues = &static_cast<ServerPlayer &>(holder).getPropertyValues();
    } else if (!actor.hasKind<ItemActorFlagComponent>()) {
        // players and item actors are the only actors that are not server actors
        ServerActor &serverActor = static_cast<ServerActor &>(holder);
        store.mSchema = serverActor.getPropertySchema();
        store.mValues = &serverActor.getPropertyValues();
    }
    return store;
}

const ActorPropertyDescription *ActorPropertyStore::find(const std::string &name) const {
    return mSchema == nullptr ? nullptr : ActorPropertySchema::find(*mSchema, name);
}

bool ActorPropertyStore::assign(const ActorPropertyDescription &descriptor, const json::Value &value,
                                const Actor &actor) const {
    const std::string &name = descriptor.mName;
    const bool expression = value.isString();

    if (descriptor.mType == ActorPropertyDescription::Type::Float) {
        float result = expression ? (float) Molang::evaluate(value.mString, actor).mNumber : (float) value.number();
        if (descriptor.mMaxFloat > descriptor.mMinFloat)
            result = std::min(std::max(result, descriptor.mMinFloat), descriptor.mMaxFloat);

        const bool changed = !mValues->hasFloat(name) || mValues->getFloat(name) != result;
        mValues->setFloat(name, result);
        return changed;
    }

    int32_t result = 0;
    if (descriptor.mType == ActorPropertyDescription::Type::Enum) {
        result = descriptor.findEnumIndex(value.string());
        if (result < 0 && expression) {
            const MolangValue evaluated = Molang::evaluate(value.mString, actor);
            result = evaluated.mIsString ? descriptor.findEnumIndex(evaluated.mString)
                                         : (int32_t) std::lround(evaluated.mNumber);
        }
        if (result < 0 || result >= (int32_t) descriptor.mEnumValues.size())
            return false;
    } else if (descriptor.mType == ActorPropertyDescription::Type::Bool) {
        if (value.mType == json::Value::Type::Boolean)
            result = value.mBoolean ? 1 : 0;
        else
            result = (expression ? Molang::evaluate(value.mString, actor).isTrue() : value.number() != 0.0) ? 1 : 0;
    } else {
        const double number = expression ? Molang::evaluate(value.mString, actor).mNumber : value.number();
        result = (int32_t) std::lround(number);
        if (descriptor.mMaxInt > descriptor.mMinInt)
            result = std::min(std::max(result, descriptor.mMinInt), descriptor.mMaxInt);
    }

    const bool changed = !mValues->hasInt(name) || mValues->getInt(name) != result;
    mValues->setInt(name, result);
    return changed;
}
