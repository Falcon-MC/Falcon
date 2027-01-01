#include "Falcon/Plugin/PluginServerApi.h"

#include "World/Actor/DamageCause.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginActor.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Scripting/Binding/ScriptActorActions.h"
#include "Scripting/Binding/ScriptApi.h"
#include "World/Actor/ActorPropertyStore.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "Core/Event/EventBus.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace PluginApiHelpers;

namespace {
    FalconVec3 toVec3(const Vector3f &value) {
        return FalconVec3{(double) value.x, (double) value.y, (double) value.z};
    }

    Vector3f toVector3f(const FalconVec3 &value) {
        return Vector3f((float) value.x, (float) value.y, (float) value.z);
    }

    bool isFinite(const Vector3f &value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }

    ServerPlayer *asPlayer(Actor *value) {
        return dynamic_cast<ServerPlayer *>(value);
    }

    ServerActor *asActor(Actor *value) {
        return dynamic_cast<ServerActor *>(value);
    }

    std::string deathMessageKeyFor(const char *cause, Actor *attacker) {
        if (cause != nullptr) {
            const char *key = DamageCause::findDeathMessageKey(cause);
            if (key != nullptr)
                return key;
            if (std::string(cause).rfind("death.", 0) == 0)
                return cause;
        }

        if (attacker == nullptr)
            return "death.attack.generic";

        return asPlayer(attacker) != nullptr ? "death.attack.player" : "death.attack.mob";
    }

    FalconEntity *playerEntity(FalconPlayer *target) {
        return toHandle(static_cast<Actor *>(player(target)));
    }

    FalconPlayer *entityPlayer(FalconEntity *target) {
        return toHandle(asPlayer(entity(target)));
    }

    const char *entityType(FalconEntity *target) {
        return intern(entity(target)->getIdentifier());
    }

    uint64_t entityRuntimeId(FalconEntity *target) {
        return entity(target)->getRuntimeId();
    }

    FalconLevel *entityLevel(FalconEntity *target) {
        return toHandle(&owner().getLevelFor(*entity(target)));
    }

    FalconVec3 entityPosition(FalconEntity *target) {
        return toVec3(entity(target)->getPosition());
    }

    double entityDistanceSquared(FalconEntity *target, FalconEntity *other) {
        if (other == nullptr || !entity(target)->sharesLevelWith(*entity(other)))
            return -1.0;

        const FalconVec3 from = entityPosition(target);
        const FalconVec3 to = entityPosition(other);
        const double x = from.x - to.x;
        const double y = from.y - to.y;
        const double z = from.z - to.z;
        return x * x + y * y + z * z;
    }

    ActorSize collisionSize(FalconEntity *target) {
        Actor *value = entity(target);
        if (const ServerPlayer *player = asPlayer(value))
            return {player->getBodyWidth(), player->getPoseHeight()};
        if (const ServerActor *actor = asActor(value)) {
            const ActorSize size = actor->getSize();
            const float scale = actor->getCollisionScale();
            const Vector3f stretch = actor->getBoxStretch();
            return {size.mWidth * scale + std::max(std::abs(stretch.x), std::abs(stretch.z)),
                    size.mHeight * scale + std::abs(stretch.y)};
        }
        return {0.0f, 0.0f};
    }

    float entityWidth(FalconEntity *target) {
        return collisionSize(target).mWidth;
    }

    float entityHeight(FalconEntity *target) {
        return collisionSize(target).mHeight;
    }

    FalconVec3 entityRotation(FalconEntity *target) {
        return toVec3(entity(target)->getRotation());
    }

    // a player first: players keep their own runtime id index
    FalconEntity *serverEntity(uint64_t runtimeId) {
        if (ServerPlayer *player = owner().getPlayerByRuntimeId(runtimeId))
            return toHandle(static_cast<Actor *>(player));
        if (ServerActor *actor = owner().getActorByRuntimeId(runtimeId))
            return toHandle(static_cast<Actor *>(actor));
        for (const auto &item : owner().getItemEntities()) {
            if (!item->isRemoved() && item->getRuntimeId() == runtimeId)
                return toHandle(static_cast<Actor *>(item.get()));
        }
        return nullptr;
    }

    int entityTeleportWithRotation(FalconEntity *target, FalconLevel *destination, FalconVec3 position,
                                   const FalconVec3 *rotation) {
        if (target == nullptr)
            return 0;
        Actor *value = entity(target);
        Vector3f to = toVector3f(position);
        const Vector3f facing = rotation == nullptr ? value->getRotation() : toVector3f(*rotation);
        if (!isFinite(to) || !isFinite(facing))
            return 0;

        Level *destinationLevel = destination == nullptr ? &owner().getLevelFor(*value) : level(destination);
        // the plugin drawing it keeps it where its own copy is: that is no teleport to tell anyone of
        const ServerActor *drawn = asActor(value);
        EventSignal<ActorTeleportBeforeEvent> &teleport = owner().getEventBus().before().mActorTeleport;
        if ((drawn == nullptr || !drawn->isDrawnByPlugin()) && teleport.hasSubscribers()) {
            ActorTeleportBeforeEvent event(*value, to, TeleportCause::Plugin, destinationLevel);
            teleport.emit(event);
            if (event.isCancelled())
                return 0;
            destinationLevel = event.mDestination;
        }
        if (!isFinite(to))
            return 0;

        if (ServerPlayer *playerValue = asPlayer(value)) {
            if (!playerValue->isIn(*destinationLevel)) {
                const bool moved = owner().changePlayerLevel(*playerValue, *destinationLevel, to,
                                                             DimensionChangeCause::Unknown,
                                                             rotation != nullptr ? &facing : nullptr);
                return moved && playerValue->isIn(*destinationLevel);
            }
            if (rotation != nullptr)
                playerValue->setRotation(facing);
            playerValue->teleport(owner(), to);
            return 1;
        }

        ServerActor *actorValue = asActor(value);
        if (actorValue == nullptr)
            return 0;

        if (!actorValue->isIn(*destinationLevel))
            return owner().changeActorLevel(*actorValue, *destinationLevel, to, DimensionChangeCause::Unknown,
                                            rotation != nullptr ? &facing : nullptr);

        if (rotation != nullptr)
            actorValue->setRotation(facing);
        actorValue->teleport(to);
        owner().broadcastActorMove(*actorValue);
        return 1;
    }

    void entityTeleport(FalconEntity *target, FalconLevel *destination, FalconVec3 position) {
        entityTeleportWithRotation(target, destination, position, nullptr);
    }

    FalconVec3 entityMotion(FalconEntity *target) {
        return toVec3(entity(target)->getMotion());
    }

    void entitySetMotion(FalconEntity *target, FalconVec3 motion) {
        if (!std::isfinite(motion.x) || !std::isfinite(motion.y) || !std::isfinite(motion.z))
            return;
        Actor *value = entity(target);
        value->setMotion(toVector3f(motion));
        owner().sendActorMotion(*value);
    }

    float entityHealth(FalconEntity *target) {
        return entity(target)->getHealth();
    }

    float entityMaxHealth(FalconEntity *target) {
        return entity(target)->getMaxHealth();
    }

    int32_t entityImmunityTicks(FalconEntity *target) {
        return entity(target)->getNoDamageTicks();
    }

    void entitySetImmunityTicks(FalconEntity *target, int32_t ticks) {
        entity(target)->setNoDamageTicks(ticks);
    }

    void entitySetHealth(FalconEntity *target, float health) {
        if (!std::isfinite(health))
            return;
        Actor *value = entity(target);
        value->setHealth(health);

        if (ServerPlayer *playerValue = asPlayer(value)) {
            owner()._sendHealth(*playerValue);
            return;
        }

        if (ServerActor *actorValue = asActor(value))
            owner().syncActorAttributes(*actorValue);
    }

    int entityIsAlive(FalconEntity *target) {
        return entity(target)->isAlive() ? 1 : 0;
    }

    int entityDamage(FalconEntity *target, float amount, const char *cause, FalconEntity *attacker) {
        Actor *value = entity(target);
        Actor *source = attacker == nullptr ? nullptr : entity(attacker);
        const std::string key = deathMessageKeyFor(cause, source);
        const ActorDamageSource damage =
                source == nullptr ? ActorDamageSource::environment(key, value->getName())
                                  : ActorDamageSource::attack(key, value->getName(), *source, source->getName(),
                                                              source->getPosition());

        if (ServerPlayer *playerValue = asPlayer(value)) {
            const DamageResult result = owner().hurt(*playerValue, amount, damage);
            return result == DamageResult::Dealt || result == DamageResult::Absorbed ? 1 : 0;
        }

        ServerActor *actorValue = asActor(value);
        if (actorValue == nullptr)
            return 0;

        return owner().damageActor(*actorValue, amount, damage) ? 1 : 0;
    }

    void entityKill(FalconEntity *target) {
        Actor *value = entity(target);

        if (ServerPlayer *playerValue = asPlayer(value)) {
            owner().killPlayer(*playerValue, "death.attack.generic", {playerValue->getName()});
            return;
        }

        ServerActor *actorValue = asActor(value);
        if (actorValue != nullptr && !actorValue->isDead())
            actorValue->kill(owner(), nullptr, 0);
    }

    void entityRemove(FalconEntity *target) {
        Actor *value = entity(target);
        if (auto *item = dynamic_cast<ItemActor *>(value)) {
            item->setRemoved(true);
            return;
        }
        ServerActor *actorValue = asActor(value);
        if (actorValue == nullptr) {
            // a player leaves through playerKick or playerRemoveSimulated
            PluginApiGuard::refuse("entityRemove", PluginApiGuard::Refusal::NotOwner);
            return;
        }

        // removed at the start of the next tick: erasing it now could break a loop over the actors
        const int64_t id = actorValue->getUniqueId();
        owner().postToMainThread([id] { owner().removeActor(id); });
    }

    const char *entityNameTag(FalconEntity *target) {
        Actor *value = entity(target);

        if (ServerActor *actorValue = asActor(value))
            return hold(actorValue->getNameTag());

        const ServerPlayer *playerValue = asPlayer(value);
        return hold(playerValue == nullptr ? value->getName()
                                           : playerValue->getPluginNameTag().value_or(playerValue->getName()));
    }

    void entitySetNameTag(FalconEntity *target, const char *nameTag) {
        const std::string name = nameTag == nullptr ? std::string() : std::string(nameTag);
        if (ServerPlayer *playerValue = asPlayer(entity(target))) {
            owner().updatePlayerNameTag(*playerValue, name);
            return;
        }

        ServerActor *actorValue = asActor(entity(target));
        if (actorValue == nullptr)
            return;

        actorValue->setNameTag(name);
        owner().sendActorNameTag(*actorValue);
    }

    int entityIsOnFire(FalconEntity *target) {
        return entity(target)->isOnFire() ? 1 : 0;
    }

    int entityIsInvisible(FalconEntity *target) {
        return entity(target)->getFlags().get(ActorFlag::Invisible) ? 1 : 0;
    }

    void entitySetInvisible(FalconEntity *target, int invisible) {
        Actor *value = entity(target);
        value->getFlags().set(ActorFlag::Invisible, invisible != 0);

        if (ServerPlayer *playerValue = asPlayer(value)) {
            owner()._sendEntityData(*playerValue);
            return;
        }

        if (ServerActor *actorValue = asActor(value))
            owner().syncActorFlags(*actorValue);
    }

    void entitySetOnFire(FalconEntity *target, uint32_t ticks) {
        Actor *value = entity(target);
        if (ticks == 0)
            value->extinguish();
        else
            value->setFireTicks(ticks > 32767u ? 32767 : (int) ticks);

        if (ServerPlayer *playerValue = asPlayer(value)) {
            owner()._sendEntityData(*playerValue);
            return;
        }

        if (ServerActor *actorValue = asActor(value))
            owner().syncActorFlags(*actorValue);
    }

    uint32_t levelEntityCount(FalconLevel *handle) {
        const Level &target = *level(handle);
        uint32_t count = 0;

        for (auto &entry: owner().getActorMap()) {
            if (entry.second->isIn(target))
                count++;
        }

        for (auto &entry: owner().getPlayers()) {
            if (entry.second.isSpawned() && entry.second.isIn(target))
                count++;
        }

        for (const auto &item : owner().getItemEntities()) {
            if (!item->isRemoved() && item->isIn(target))
                count++;
        }

        return count;
    }

    FalconEntity *levelEntity(FalconLevel *handle, uint32_t index) {
        const Level &target = *level(handle);
        uint32_t current = 0;

        for (auto &entry: owner().getActorMap()) {
            if (!entry.second->isIn(target))
                continue;
            if (current == index)
                return toHandle(static_cast<Actor *>(entry.second.get()));
            current++;
        }

        for (auto &entry: owner().getPlayers()) {
            if (!entry.second.isSpawned() || !entry.second.isIn(target))
                continue;
            if (current == index)
                return toHandle(static_cast<Actor *>(&entry.second));
            current++;
        }

        for (const auto &item : owner().getItemEntities()) {
            if (item->isRemoved() || !item->isIn(target))
                continue;
            if (current == index)
                return toHandle(static_cast<Actor *>(item.get()));
            current++;
        }

        return nullptr;
    }

    FalconItem *itemEntityItem(FalconEntity *target) {
        auto *item = dynamic_cast<ItemActor *>(entity(target));
        return item == nullptr ? nullptr : copyOf(item->getItem());
    }

    int32_t itemEntityPickupDelay(FalconEntity *target) {
        auto *item = dynamic_cast<ItemActor *>(entity(target));
        return item == nullptr ? 0 : item->getPickupDelay();
    }

    void itemEntitySetPickupDelay(FalconEntity *target, int32_t pickupDelay) {
        if (auto *item = dynamic_cast<ItemActor *>(entity(target)))
            item->setPickupDelay(pickupDelay);
    }
}

namespace {
    PluginActor *asPluginActor(FalconEntity *target) {
        return target == nullptr ? nullptr : dynamic_cast<PluginActor *>(entity(target));
    }

    int entitySetPluginDrawn(FalconEntity *target, int pluginDrawn) {
        PluginActor *actor = asPluginActor(target);
        if (actor == nullptr)
            return 0;
        if (actor->isDrawnByPlugin() == (pluginDrawn != 0))
            return 1;
        // whoever saw it drawn by Falcon forgets it; the next visibility pass shows it again when Falcon draws it
        if (pluginDrawn != 0)
            owner().broadcastActorRemove(*actor);
        else
            owner().invalidateActorVisibility();
        actor->setDrawnByPlugin(pluginDrawn != 0);
        return 1;
    }

    int entityIsPluginDrawn(FalconEntity *target) {
        const PluginActor *actor = asPluginActor(target);
        return actor != nullptr && actor->isDrawnByPlugin() ? 1 : 0;
    }

    int entitySetSize(FalconEntity *target, float width, float height) {
        PluginActor *actor = asPluginActor(target);
        if (actor == nullptr || !(width >= 0.0f) || !(height >= 0.0f) || !std::isfinite(width) || !std::isfinite(height))
            return 0;
        actor->setSize(width, height);
        return 1;
    }
}

namespace {
    bool hasText(const char *value) {
        return value != nullptr && *value != '\0';
    }

    std::string withNamespace(const char *identifier) {
        const std::string value(identifier);
        return value.find(':') == std::string::npos ? "minecraft:" + value : value;
    }

    bool queryMatches(const FalconEntityQuery &query, Actor &candidate) {
        if (hasText(query.type) && candidate.getIdentifier() != withNamespace(query.type))
            return false;
        if (hasText(query.tag) && !candidate.hasTag(query.tag))
            return false;
        if (hasText(query.name) && candidate.getName() != query.name)
            return false;
        if (!hasText(query.family))
            return true;
        const std::vector<std::string> families = ScriptApi::entityFamilies(candidate);
        return std::find(families.begin(), families.end(), query.family) != families.end();
    }

    // the query of scripts' getEntities, with plugin filters in place of the script ones
    uint32_t levelQueryEntities(FalconLevel *handle, const FalconEntityQuery *query, FalconEntity **entities,
                                uint32_t capacity) {
        if (handle == nullptr || query == nullptr || query->size < sizeof(FalconEntityQuery)
            || query->sort > FALCON_ENTITY_SORT_FARTHEST || !std::isfinite(query->radius))
            return 0;
        const Vector3f center = toVector3f(query->location);
        if ((query->radius >= 0.0 || query->sort != FALCON_ENTITY_SORT_NONE) && !isFinite(center))
            return 0;

        ScriptActorActions::Area area;
        area.mCenter = center;
        area.mMaxDistance = query->radius;
        const size_t every = (size_t) -1;
        const size_t limit = query->limit == 0 ? every : (size_t) query->limit;
        if (query->sort == FALCON_ENTITY_SORT_NEAREST)
            area.mClosest = limit;
        else if (query->sort == FALCON_ENTITY_SORT_FARTHEST)
            area.mFarthest = limit;
        const ScriptActorActions::Scope scope = query->includeItems != 0
                                                        ? ScriptActorActions::Scope::EntitiesAndItems
                                                        : ScriptActorActions::Scope::Entities;
        std::vector<Actor *> found = ScriptActorActions::select(owner(), level(handle), scope, area,
                                                                [query](Actor &candidate) {
                                                                    return queryMatches(*query, candidate);
                                                                });
        if (query->sort == FALCON_ENTITY_SORT_NONE && found.size() > limit)
            found.resize(limit);
        for (uint32_t index = 0; entities != nullptr && index < capacity && index < found.size(); ++index)
            entities[index] = toHandle(found[index]);
        return (uint32_t) found.size();
    }

    int entityState(FalconEntity *target, FalconEntityState state) {
        if (target == nullptr || state > FALCON_ENTITY_STATE_EMOTING)
            return -1;
        static const ScriptActorActions::State STATES[] = {
                ScriptActorActions::State::Sneaking, ScriptActorActions::State::Sprinting,
                ScriptActorActions::State::Swimming, ScriptActorActions::State::Gliding,
                ScriptActorActions::State::OnGround, ScriptActorActions::State::InWater,
                ScriptActorActions::State::Sleeping, ScriptActorActions::State::Climbing,
                ScriptActorActions::State::Falling,  ScriptActorActions::State::Jumping,
                ScriptActorActions::State::Emoting};
        return ScriptActorActions::state(owner(), *entity(target), STATES[state]) ? 1 : 0;
    }

    int entityTriggerEvent(FalconEntity *target, const char *event) {
        MobActor *mob = target == nullptr ? nullptr : dynamic_cast<MobActor *>(entity(target));
        if (mob == nullptr || !hasText(event) || !EntityEvents::has(*mob, event))
            return 0;
        mob->fireEvent(owner(), event);
        return 1;
    }

    int entitySetComponent(FalconEntity *target, const char *name, const char *json) {
        if (!hasText(name))
            return 0;
        const std::string text = json == nullptr ? "null" : json;
        if (auto *mob = dynamic_cast<MobActor *>(entity(target)))
            return mob->giveComponent(name, text) ? 1 : 0;
        ServerPlayer *playerValue = asPlayer(entity(target));
        return playerValue != nullptr && playerValue->giveComponent(name, text) ? 1 : 0;
    }

    int entityRemoveComponent(FalconEntity *target, const char *name) {
        if (!hasText(name))
            return 0;
        if (auto *mob = dynamic_cast<MobActor *>(entity(target)))
            return mob->takeComponentBack(name) ? 1 : 0;
        ServerPlayer *playerValue = asPlayer(entity(target));
        return playerValue != nullptr && playerValue->takeComponentBack(name) ? 1 : 0;
    }

    int entityHasComponent(FalconEntity *target, const char *name) {
        if (!hasText(name))
            return 0;
        if (const auto *mob = dynamic_cast<const MobActor *>(entity(target)))
            return mob->getComponent(name) != nullptr ? 1 : 0;
        const ServerPlayer *playerValue = asPlayer(entity(target));
        return playerValue != nullptr && playerValue->getDefinition().getComponent(name) != nullptr ? 1 : 0;
    }

    const std::vector<const EntityDefinitions::OwnComponent *> &ownComponentsOf(FalconEntity *target) {
        static const std::vector<const EntityDefinitions::OwnComponent *> none;
        if (const auto *mob = dynamic_cast<const MobActor *>(entity(target)))
            return mob->getOwnComponents();
        const ServerPlayer *playerValue = asPlayer(entity(target));
        return playerValue == nullptr ? none : playerValue->getDefinition().getOwnComponents();
    }

    const char *entityOwnComponent(FalconEntity *target, const char *name) {
        if (!hasText(name))
            return nullptr;
        for (const auto *component: ownComponentsOf(target)) {
            if (component->mName == name)
                return hold(component->mText);
        }
        return nullptr;
    }

    uint32_t entityOwnComponentCount(FalconEntity *target) {
        return (uint32_t) ownComponentsOf(target).size();
    }

    const char *entityOwnComponentName(FalconEntity *target, uint32_t index) {
        const auto &components = ownComponentsOf(target);
        return index < components.size() ? hold(components[index]->mName) : nullptr;
    }

    // a float keeps the digits it needs, as a script number prints
    std::string numberText(double value) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.9g", value);
        return text;
    }

    const char *entityProperty(FalconEntity *target, const char *name) {
        if (target == nullptr || name == nullptr)
            return nullptr;
        const ActorPropertyStore store = ActorPropertyStore::of(*entity(target));
        const ActorPropertyDescription *descriptor = store.mValues == nullptr ? nullptr : store.find(name);
        if (descriptor == nullptr)
            return nullptr;
        const ActorPropertyValues &values = *store.mValues;
        switch (descriptor->mType) {
            case ActorPropertyDescription::Type::Float:
                return hold(numberText(values.getFloat(descriptor->mName, descriptor->mDefaultFloat)));
            case ActorPropertyDescription::Type::Bool:
                return values.getInt(descriptor->mName, descriptor->mDefaultInt) != 0 ? "true" : "false";
            case ActorPropertyDescription::Type::Enum: {
                const int32_t index = values.getInt(descriptor->mName, descriptor->mDefaultInt);
                if (index < 0 || index >= (int32_t) descriptor->mEnumValues.size())
                    return nullptr;
                return hold(descriptor->mEnumValues[index]);
            }
            case ActorPropertyDescription::Type::Int:
                break;
        }
        return hold(std::to_string(values.getInt(descriptor->mName, descriptor->mDefaultInt)));
    }

    bool parseNumber(const char *text, double &out) {
        char *end = nullptr;
        out = std::strtod(text, &end);
        return end != text && *end == '\0' && std::isfinite(out);
    }

    // the bounds and kinds Entity.setProperty checks
    int entitySetProperty(FalconEntity *target, const char *name, const char *value) {
        if (target == nullptr || name == nullptr || value == nullptr)
            return 0;
        Actor &actor = *entity(target);
        const ActorPropertyStore store = ActorPropertyStore::of(actor);
        const ActorPropertyDescription *descriptor = store.mValues == nullptr ? nullptr : store.find(name);
        if (descriptor == nullptr)
            return 0;
        ActorPropertyValues &values = *store.mValues;
        const std::string text(value);
        double number = 0.0;
        switch (descriptor->mType) {
            case ActorPropertyDescription::Type::Int: {
                if (!parseNumber(value, number))
                    return 0;
                const int32_t whole = (int32_t) (float) number;
                if (whole < descriptor->mMinInt || whole > descriptor->mMaxInt)
                    return 0;
                values.setInt(descriptor->mName, whole);
                break;
            }
            case ActorPropertyDescription::Type::Float: {
                if (!parseNumber(value, number))
                    return 0;
                const float read = (float) number;
                if (read < descriptor->mMinFloat || descriptor->mMaxFloat < read)
                    return 0;
                values.setFloat(descriptor->mName, read);
                break;
            }
            case ActorPropertyDescription::Type::Bool:
                if (text != "true" && text != "false")
                    return 0;
                values.setInt(descriptor->mName, text == "true" ? 1 : 0);
                break;
            case ActorPropertyDescription::Type::Enum: {
                const int32_t index = descriptor->findEnumIndex(text);
                if (index < 0)
                    return 0;
                values.setInt(descriptor->mName, index);
                break;
            }
        }
        ScriptActorActions::syncProperties(owner(), actor);
        return 1;
    }

    int entityResetProperty(FalconEntity *target, const char *name) {
        if (target == nullptr || name == nullptr)
            return 0;
        Actor &actor = *entity(target);
        const ActorPropertyStore store = ActorPropertyStore::of(actor);
        const ActorPropertyDescription *descriptor = store.mValues == nullptr ? nullptr : store.find(name);
        if (descriptor == nullptr)
            return 0;
        store.mValues->reset(*descriptor);
        ScriptActorActions::syncProperties(owner(), actor);
        return 1;
    }

    int entityApplyImpulse(FalconEntity *target, FalconVec3 impulse) {
        const Vector3f push = toVector3f(impulse);
        if (target == nullptr || !isFinite(push))
            return 0;
        Actor &actor = *entity(target);
        const Vector3f &motion = actor.getMotion();
        ScriptActorActions::setMotion(owner(), actor,
                                      Vector3f(motion.x + push.x, motion.y + push.y, motion.z + push.z));
        return 1;
    }

    // as the 2.0 Entity.applyKnockback: 0.4 of the horizontal force adds, the vertical strength replaces
    int entityApplyKnockback(FalconEntity *target, double x, double z, double vertical) {
        const Vector3f push((float) x, (float) vertical, (float) z);
        if (target == nullptr || !isFinite(push))
            return 0;
        Actor &actor = *entity(target);
        const Vector3f &motion = actor.getMotion();
        ScriptActorActions::setMotion(owner(), actor, Vector3f(motion.x + push.x * 0.4f, push.y, motion.z + push.z * 0.4f));
        return 1;
    }

    int entityLookAt(FalconEntity *target, FalconVec3 point) {
        const Vector3f at = toVector3f(point);
        if (target == nullptr || !isFinite(at))
            return 0;
        ScriptActorActions::lookAt(owner(), *entity(target), at);
        return 1;
    }

    int entitySetRotation(FalconEntity *target, float pitch, float yaw) {
        if (target == nullptr || !std::isfinite(pitch) || !std::isfinite(yaw))
            return 0;
        ScriptActorActions::setRotation(owner(), *entity(target), pitch, yaw);
        return 1;
    }

    int entityPlayAnimation(FalconEntity *target, const char *animation) {
        if (target == nullptr || !hasText(animation))
            return 0;
        Actor *value = entity(target);
        if (ServerPlayer *playerValue = asPlayer(value)) {
            owner().playPlayerAnimation(*playerValue, animation);
            return 1;
        }
        ServerActor *actorValue = asActor(value);
        if (actorValue == nullptr)
            return 0;
        owner().playActorAnimation(*actorValue, animation);
        return 1;
    }

    int32_t entityExecuteCommand(FalconEntity *target, const char *commandLine) {
        if (target == nullptr || !hasText(commandLine))
            return -1;
        Actor &actor = *entity(target);
        const ScriptActorActions::CommandRun run =
                ScriptActorActions::runCommand(owner(), owner().getLevelFor(actor), &actor, commandLine);
        return run.mError ? -1 : run.mSuccessCount;
    }
}

void PluginServerApi::fillEntities(FalconServerApi &api) {
    api.levelQueryEntities = FALCON_API_GUARD(levelQueryEntities);
    api.entityState = FALCON_API_GUARD_OR(entityState, -1);
    api.entityTriggerEvent = FALCON_API_GUARD(entityTriggerEvent);
    api.entitySetComponent = FALCON_API_GUARD(entitySetComponent);
    api.entityRemoveComponent = FALCON_API_GUARD(entityRemoveComponent);
    api.entityHasComponent = FALCON_API_GUARD(entityHasComponent);
    api.entityOwnComponent = FALCON_API_GUARD(entityOwnComponent);
    api.entityOwnComponentCount = FALCON_API_GUARD(entityOwnComponentCount);
    api.entityOwnComponentName = FALCON_API_GUARD(entityOwnComponentName);
    api.entityProperty = FALCON_API_GUARD(entityProperty);
    api.entitySetProperty = FALCON_API_GUARD(entitySetProperty);
    api.entityResetProperty = FALCON_API_GUARD(entityResetProperty);
    api.entityApplyImpulse = FALCON_API_GUARD(entityApplyImpulse);
    api.entityApplyKnockback = FALCON_API_GUARD(entityApplyKnockback);
    api.entityLookAt = FALCON_API_GUARD(entityLookAt);
    api.entitySetRotation = FALCON_API_GUARD(entitySetRotation);
    api.entityPlayAnimation = FALCON_API_GUARD(entityPlayAnimation);
    api.entityExecuteCommand = FALCON_API_GUARD_OR(entityExecuteCommand, -1);
    api.entitySetPluginDrawn = FALCON_API_GUARD(entitySetPluginDrawn);
    api.entityIsPluginDrawn = FALCON_API_GUARD(entityIsPluginDrawn);
    api.entitySetSize = FALCON_API_GUARD(entitySetSize);
    api.playerEntity = FALCON_API_GUARD(playerEntity);
    api.entityPlayer = FALCON_API_GUARD(entityPlayer);
    api.entityType = FALCON_API_GUARD(entityType);
    api.entityRuntimeId = FALCON_API_GUARD(entityRuntimeId);
    api.serverEntity = FALCON_API_GUARD(serverEntity);
    api.entityLevel = FALCON_API_GUARD(entityLevel);
    api.entityPosition = FALCON_API_GUARD(entityPosition);
    api.entityDistanceSquared = FALCON_API_GUARD_OR(entityDistanceSquared, -1.0);
    api.entityWidth = FALCON_API_GUARD(entityWidth);
    api.entityHeight = FALCON_API_GUARD(entityHeight);
    api.entityRotation = FALCON_API_GUARD(entityRotation);
    api.entityTeleport = FALCON_API_GUARD(entityTeleport);
    api.entityTeleportWithRotation = FALCON_API_GUARD(entityTeleportWithRotation);
    api.entityMotion = FALCON_API_GUARD(entityMotion);
    api.entitySetMotion = FALCON_API_GUARD(entitySetMotion);
    api.entityHealth = FALCON_API_GUARD(entityHealth);
    api.entityMaxHealth = FALCON_API_GUARD(entityMaxHealth);
    api.entitySetHealth = FALCON_API_GUARD(entitySetHealth);
    api.entityImmunityTicks = FALCON_API_GUARD(entityImmunityTicks);
    api.entitySetImmunityTicks = FALCON_API_GUARD(entitySetImmunityTicks);
    api.entityIsAlive = FALCON_API_GUARD(entityIsAlive);
    api.entityDamage = FALCON_API_GUARD(entityDamage);
    api.entityKill = FALCON_API_GUARD(entityKill);
    api.entityRemove = FALCON_API_GUARD(entityRemove);
    api.entityNameTag = FALCON_API_GUARD(entityNameTag);
    api.entitySetNameTag = FALCON_API_GUARD(entitySetNameTag);
    api.entityIsOnFire = FALCON_API_GUARD(entityIsOnFire);
    api.entitySetOnFire = FALCON_API_GUARD(entitySetOnFire);
    api.entityIsInvisible = FALCON_API_GUARD(entityIsInvisible);
    api.entitySetInvisible = FALCON_API_GUARD(entitySetInvisible);
    api.levelEntityCount = FALCON_API_GUARD(levelEntityCount);
    api.levelEntity = FALCON_API_GUARD(levelEntity);
    api.itemEntityItem = FALCON_API_GUARD(itemEntityItem);
    api.itemEntityPickupDelay = FALCON_API_GUARD(itemEntityPickupDelay);
    api.itemEntitySetPickupDelay = FALCON_API_GUARD(itemEntitySetPickupDelay);
}
