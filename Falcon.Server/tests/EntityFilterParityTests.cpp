#include "JsonEntityFilter.h"

#include "EntityDefinitionsJson.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "Scripting/BehaviorPackManager.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/Component/MobDefinitionComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const char *const GROUP_KEYS[] = {"test", "all_of", "AND", "any_of", "OR", "none_of", "NOT"};

    const char *const IDENTIFIERS[] = {
            "minecraft:zombie",   "minecraft:cow",          "minecraft:villager_v2", "minecraft:wolf",
            "minecraft:cat",      "minecraft:creeper",      "minecraft:skeleton",    "minecraft:fox",
            "minecraft:bee",      "minecraft:piglin",       "minecraft:horse",       "minecraft:sheep",
            "minecraft:warden",   "minecraft:axolotl",      "minecraft:goat",        "minecraft:iron_golem",
            "minecraft:panda",    "minecraft:llama",        "minecraft:hoglin",      "minecraft:allay",
            "minecraft:frog",     "minecraft:enderman",     "minecraft:drowned",     "minecraft:pillager",
            "minecraft:zombie_pigman", "minecraft:armor_stand", "minecraft:boat",    "minecraft:painting"};

    bool looksLikeFilter(const json::Value &value) {
        if (value.isArray()) {
            for (const std::unique_ptr<json::Value> &entry: value.mArray) {
                if (looksLikeFilter(*entry))
                    return true;
            }
            return false;
        }

        for (const char *key: GROUP_KEYS) {
            if (value.get(key) != nullptr)
                return true;
        }
        return false;
    }

    // random_chance draws from a generator of its own in each implementation: left out
    bool drawsRandom(const json::Value &value) {
        if (value.isString() && value.mString == "random_chance")
            return true;
        for (const std::unique_ptr<json::Value> &entry: value.mArray) {
            if (drawsRandom(*entry))
                return true;
        }
        for (const auto &entry: value.mObject) {
            if (drawsRandom(*entry.second))
                return true;
        }
        return false;
    }

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void compiledComponentsMatch(const json::Value &root) {
        using Definitions = EntityDefinitions;
        using Id = Definitions::ComponentId;
        const auto checkGroup = [](const json::Value *data, const Definitions::ComponentGroup &compiled) {
            const auto matches = [](const std::optional<float> &number, const json::Value *field) {
                return field != nullptr && field->isNumber() ? number == (float) field->number()
                                                              : !number.has_value();
            };
            const size_t declared = data == nullptr ? 0 : data->mKeys.size();
            // minecraft:pushable also gives the two components that took its place, unless told otherwise
            std::vector<std::string> given;
            if (const auto *pushable = data == nullptr ? nullptr : data->get("minecraft:pushable")) {
                const auto gives = [&](const char *setting, const char *component) {
                    const auto *value = pushable->get(setting);
                    if ((value == nullptr || value->boolean(true)) && data->get(component) == nullptr)
                        given.push_back(component);
                };
                gives("is_pushable", "minecraft:pushable_by_entity");
                gives("is_pushable_by_piston", "minecraft:pushable_by_block");
            }
            require(compiled.size() == declared + given.size(), "component group size changed");
            for (size_t i = 0; i < given.size(); ++i) {
                const auto &entry = compiled[declared + i];
                require(entry.mId == Definitions::findComponentId(given[i]) && entry.mJson != nullptr
                                && entry.mJson->isObject() && entry.mJson->mKeys.empty(),
                        "minecraft:pushable did not give a plain " + given[i]);
            }
            for (size_t i = 0; i < declared; ++i) {
                const auto &entry = compiled[i];
                const std::string &name = data->mKeys[i];
                const auto *raw = data->get(name);
                require(entry.mId == Definitions::findComponentId(name) && entry.mJson == raw,
                        "component lookup changed for " + name);
                if (entry.mId == (uint32_t) Id::TypeFamily) {
                    std::vector<std::string> families;
                    if (const auto *list = raw->get("family")) {
                        for (const auto &family: list->mArray)
                            families.push_back(family->string());
                    }
                    require(std::get<std::vector<std::string>>(entry.mFields) == families, "compiled families differ");
                } else if (entry.mId == (uint32_t) Id::Inventory) {
                    const auto &fields = std::get<Definitions::Inventory>(entry.mFields);
                    const auto *size = raw->get("inventory_size");
                    const auto *slots = raw->get("additional_slots_per_strength");
                    const auto *type = raw->get("container_type");
                    require(fields.mSize == (size == nullptr ? 5.0f : (float) size->number(5))
                            && fields.mSlotsPerStrength == (slots == nullptr ? 0.0f : (float) slots->number())
                            && fields.mMount == (type != nullptr && type->string() == "horse"),
                            "compiled inventory differs");
                } else if (entry.mId == (uint32_t) Id::Equippable) {
                    const auto &fields = std::get<Definitions::Equippable>(entry.mFields);
                    const auto *slots = raw->get("slots");
                    const size_t count = slots == nullptr || !slots->isArray() ? 0 : slots->mArray.size();
                    require(fields.mSlots.size() == count, "compiled equippable slots differ");
                    for (size_t i = 0; i < count; ++i) {
                        const auto &slot = fields.mSlots[i];
                        const auto &rawSlot = *slots->mArray[i];
                        const auto *number = rawSlot.get("slot");
                        require(slot.mBody == (number != nullptr && number->integer(-1) == 1)
                                        && slot.mAccepted.has_value() == (rawSlot.get("accepted_items") != nullptr)
                                        && slot.mOnEquip == rawSlot.get("on_equip")
                                        && slot.mOnUnequip == rawSlot.get("on_unequip"),
                                "compiled equippable fields differ");
                    }
                } else if (entry.mId == (uint32_t) Id::Strength) {
                    const auto &fields = std::get<Definitions::Strength>(entry.mFields);
                    const auto *value = raw->get("value");
                    const auto *maximum = raw->get("max");
                    require(fields.mValue == (value == nullptr ? 0.0f : (float) value->number())
                            && fields.mMaximum == (maximum == nullptr ? 5.0f : (float) maximum->number(5)),
                            "compiled strength differs");
                } else if (entry.mId == (uint32_t) Id::CollisionBox) {
                    const auto &box = std::get<Definitions::CollisionBox>(entry.mFields);
                    require(matches(box.mWidth, raw->get("width")) && matches(box.mHeight, raw->get("height")),
                            "compiled collision box differs");
                } else if (entry.mId == (uint32_t) Id::Movement || entry.mId == (uint32_t) Id::JumpStrength
                           || entry.mId == (uint32_t) Id::FollowRange) {
                    const auto &fields = std::get<Definitions::NumericValue>(entry.mFields);
                    const auto *value = raw->get("value");
                    const bool range = value != nullptr && value->isObject();
                    require(fields.mRange == range, "compiled numeric form differs");
                    if (range)
                        require(matches(fields.mMinimum, value->get("range_min"))
                                && matches(fields.mMaximum, value->get("range_max")), "compiled range differs");
                    else
                        require(matches(fields.mValue, value), "compiled number differs");
                }
            }
        };
        for (const auto &name: root.mKeys) {
            const auto *raw = Definitions::find(name);
            const auto *compiled = Definitions::findCompiled(raw);
            require(raw != nullptr && compiled != nullptr, "definition did not compile: " + name);
            checkGroup(raw->get("components"), compiled->mBase);
            const auto *groups = raw->get("component_groups");
            require(compiled->mGroups.size() == (groups == nullptr ? 0 : groups->mKeys.size()),
                    "compiled group count differs for " + name);
            if (groups != nullptr) {
                for (const auto &group: groups->mKeys)
                    checkGroup(groups->get(group), compiled->mGroups.at(group));
            }
        }
    }

    // every filter of a definition: goals, sensors, events and the rest, nested ones included
    void collect(const json::Value &value, std::vector<const json::Value *> &filters) {
        if (!value.isArray() && !value.isObject())
            return;
        if (looksLikeFilter(value) && !drawsRandom(value))
            filters.push_back(&value);
        for (const std::unique_ptr<json::Value> &entry: value.mArray)
            collect(*entry, filters);
        for (const auto &entry: value.mObject)
            collect(*entry.second, filters);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Entity filter parity", "", 1};
        Level *mLevel = nullptr;
        std::vector<ServerActor *> mActors;

        explicit Arena(const std::filesystem::path &directory) {
            const std::filesystem::path path = directory / "parity.properties";
            std::ofstream(path) << "difficulty=normal\n";
            mOwner.setProperties(PropertiesSettings(path.string()));
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            for (int32_t x = -1; x <= 4; x++) {
                for (int32_t z = -1; z <= 1; z++) {
                    // the opened world has generated the chunk its random seed spawns in, and an existing chunk wins
                    // the insert
                    mLevel->dropChunk(x, z);
                    mLevel->insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }

            float x = 0.5f;
            for (const char *identifier: IDENTIFIERS) {
                mLevel->setBlockState((int32_t) x, 69, 0, BlockState("minecraft:stone"));
                if (ServerActor *actor = mOwner.spawnActor(*mLevel, identifier, Vector3f(x, 70.0f, 0.5f)))
                    mActors.push_back(actor);
                x += 2.0f;
            }
            if (mActors.size() < 20)
                throw std::runtime_error("the arena actors did not spawn");
        }

        MobActor *mob(size_t index) const {
            return dynamic_cast<MobActor *>(mActors[index % mActors.size()]);
        }
    };

    void packComponentPrecedence(Arena &arena, const std::filesystem::path &directory) {
        const auto packRoot = directory / "typed-pack";
        std::filesystem::create_directories(packRoot / "entities");
        std::ofstream(packRoot / "entities" / "test.json") << R"({
            "minecraft:entity": {
                "description": {"identifier": "test:typed"},
                "components": {
                    "minecraft:type_family": {"family": ["base"]},
                    "minecraft:variant": {"value": 16777217},
                    "minecraft:mark_variant": {"value": 2.75},
                    "minecraft:skin_id": {"value": 4},
                    "minecraft:inventory": {"inventory_size": 9},
                    "minecraft:movement": {"value": 0.25},
                    "minecraft:movement.generic": {"max_turn": 17.5},
                    "minecraft:jump.static": {"jump_power": 0.5},
                    "minecraft:navigation.walk": {"can_walk": true, "can_swim": true},
                    "minecraft:pushable_by_entity": {},
                    "minecraft:breathable": {"total_supply": 3.25, "breathes_water": true}
                },
                "component_groups": {
                    "first": {
                        "minecraft:type_family": {"family": ["first"]},
                        "minecraft:variant": {"value": 3},
                        "minecraft:mark_variant": {},
                        "minecraft:skin_id": {"value": "invalid"},
                        "minecraft:movement": {"value": 0.5},
                        "minecraft:movement.basic": {"max_turn": 12.5},
                        "minecraft:navigation.generic": {"can_walk": false, "can_swim": false},
                        "minecraft:pushable_by_entity": {"presets": [{"push_mode": "ball", "max_distance": 2.5,
                            "require_collision_overlap": false, "filters": {"test": "is_family", "subject": "other",
                            "value": "base"}}]},
                        "minecraft:breathable": {"total_supply": 2.5, "breathes_air": false}
                    },
                    "second": {
                        "minecraft:type_family": {"family": ["second"]},
                        "minecraft:inventory": {"inventory_size": 12},
                        "minecraft:movement.basic": {"max_turn": "invalid"},
                        "minecraft:jump.static": {"jump_power": false},
                        "minecraft:navigation.walk": {"can_walk": true, "can_swim": false},
                        "minecraft:breathable": {"total_supply": "invalid", "breathes_lava": "invalid"}
                    }
                },
                "events": {"test:family": {"filters": {"test": "is_family", "value": "first"}}}
            }
        })";
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});
        {
            CowActor actor(54321, "test:typed");
            CowActor other(54322, "test:typed");
            const auto *definition = actor.getDefinition();
            require(definition != nullptr, "test pack entity did not load");
            const auto &filter = *definition->get("events")->get("test:family")->get("filters");
            const auto variant = json::parse(R"({"test":"is_variant","value":16777216})");
            const auto mark = json::parse(R"({"test":"is_mark_variant","value":2})");
            const auto skin = json::parse(R"({"test":"is_skin_id","value":4})");
            const auto missingSkin = json::parse(R"({"test":"is_skin_id","value":-1})");
            require(actor.getMovementSpeed() == 0.25f && actor.getInventoryCapacity() == 9,
                    "base pack components were not selected");
            require(actor.getMaxTurn() == 17.5f && actor.getJumpPower() == 0.5f && actor.canWalk() && actor.canSwim(),
                    "base movement settings were not selected");
            require(actor.getPushPresets().mUsesOrdinaryFallback && &actor.getPushPresets() == &other.getPushPresets(),
                    "mobs with the same definition did not share the compiled push settings");
            require(EntityFilter::test(*variant, arena.mOwner, actor) && EntityFilter::test(*mark, arena.mOwner, actor)
                            && EntityFilter::test(*skin, arena.mOwner, actor)
                            && actor.getVariant() == 16777216 && actor.saveNbt().getInt("Variant", -1) == 16777216,
                    "the filter and save did not use the actor's current variant");
            require(!EntityFilter::test(filter, arena.mOwner, actor), "the group filter matched the base family");
            require(actor.getAirSupply() == 65 && !actor.saveNbt().contains("Air"),
                    "the default air supply was rounded or saved incorrectly");
            actor.addComponentGroup("first");
            require(actor.getMovementSpeed() == 0.5f && EntityFilter::test(filter, arena.mOwner, actor),
                    "compiled fields were not applied with the group");
            require(actor.getMaxTurn() == 12.5f && !actor.canWalk() && actor.canSwim(),
                    "movement or navigation component precedence changed");
            require(actor.getVariant() == 3 && !EntityFilter::test(*variant, arena.mOwner, actor)
                            && !EntityFilter::test(*mark, arena.mOwner, actor)
                            && EntityFilter::test(*missingSkin, arena.mOwner, actor),
                    "active variant filters or malformed skin defaults did not follow replacement");
            const auto &presets = actor.getPushPresets();
            require(presets.mReach == 2.5f && !presets.mUsesOrdinaryFallback
                            && PushableByEntity::findPreset(arena.mOwner, actor, presets, other) != nullptr
                            && PushableByEntity::findPreset(arena.mOwner, actor, presets, actor) == nullptr,
                    "compiled push mode, reach or filter did not follow the active group");
            require(actor.getAirSupply() == 50, "the first group did not replace the default air supply");
            actor.addComponentGroup("second");
            require(actor.getInventoryCapacity() == 12 && !EntityFilter::test(filter, arena.mOwner, actor),
                    "the last active group did not replace the family and inventory");
            require(actor.getMaxTurn() == 30.0f && actor.getJumpPower() == 0.42f && !actor.canSwim(),
                    "movement settings did not use defaults or refresh after replacement");
            require(actor.getAirSupply() == 300, "a malformed air supply did not use the default");
            actor.removeComponentGroup("second");
            require(actor.getInventoryCapacity() == 9 && EntityFilter::test(filter, arena.mOwner, actor),
                    "removing the last group did not restore the previous components");
            actor.removeComponentGroup("first");
            require(actor.getMovementSpeed() == 0.25f && actor.getTypeFamilies() == std::vector<std::string>{"base"},
                    "removing the groups did not restore the base");
            require(actor.getMaxTurn() == 17.5f && actor.getJumpPower() == 0.5f && actor.canWalk() && actor.canSwim(),
                    "removing the groups did not restore movement settings");
            require(actor.getPushPresets().mUsesOrdinaryFallback && actor.getPushPresets().mPresets.empty(),
                    "removing the push group did not restore the ordinary default");
            require(actor.getAirSupply() == 65, "removing the groups did not restore the base air supply");

            const auto &componentView = actor.getComponents();
            actor.addComponentGroup("first");
            actor.addComponentGroup("second");
            actor.setAirSupply(17);
            actor.moveToLevel(*arena.mLevel);
            auto first = actor.getLevelEntity();
            const auto &state = first.get<MobDefinitionComponent>().mState;
            const std::weak_ptr<MobDefinitionState> lifetime = state;
            require(state.use_count() == 1 && state->mComponentsDirty && &state->mComponents == &componentView,
                    "attach replaced the JSON facade or rebuilt the detached dirty component state");
            require(&actor.getComponents() == &componentView
                            && componentView.at("minecraft:type_family")
                               == definition->get("component_groups")->get("second")->get("minecraft:type_family")
                            && actor.getInventoryCapacity() == 12,
                    "attached lookups did not follow base and group precedence");
            require(first.get<BreathableComponent>().mAirSupply == 17, "attach lost the detached air supply");
            first.get<BreathableComponent>().mAirSupply = -4;
            auto &nether = arena.mOwner.getWorlds().getDefault().getLevel(DimensionType::Nether);
            actor.moveToLevel(nether);
            require(first && actor.getLevelEntity() == first && actor.getAirSupply() == -4,
                    "a dimension change in the world replaced the entity or lost the air supply");
            require(lifetime.use_count() == 1
                            && actor.getLevelEntity().get<MobDefinitionComponent>().mState == lifetime.lock()
                            && &actor.getComponents() == &componentView && actor.getDefinition() == definition,
                    "transfer changed the definition state or JSON facade");
            actor.setDimension(DimensionType::Overworld);
            require(!actor.getLevelEntity() && actor.getAirSupply() == -4, "detach lost the registry air supply");
            require(lifetime.use_count() == 1 && &actor.getComponents() == &componentView
                            && actor.getTypeFamilies() == std::vector<std::string>{"second"},
                    "detach lost groups or replaced the JSON facade");

            const Tag saved = actor.saveNbt();
            require(saved.getShort("Air", 0) == -4, "the air supply did not use its existing save field");
            const auto *groups = saved.get("definitions");
            require(groups != nullptr && groups->isList() && groups->getList().size() == 3
                            && groups->getList()[0].asString() == "+test:typed"
                            && groups->getList()[1].asString() == "+first"
                            && groups->getList()[2].asString() == "+second",
                    "saving detached groups changed their order or format");
            CowActor reloaded(54323, "test:typed");
            reloaded.loadNbt(saved);
            const auto &restoredView = reloaded.getComponents();
            require(!reloaded.getLevelEntity() && reloaded.getInventoryCapacity() == 12,
                    "loading before attachment lost active component precedence");
            reloaded.moveToLevel(*arena.mLevel);
            require(reloaded.getAirSupply() == -4, "loading a saved air supply before attachment lost it");
            require(&reloaded.getComponents() == &restoredView
                            && reloaded.getTypeFamilies() == std::vector<std::string>{"second"},
                    "attaching a reloaded mob changed its definition facade or precedence");
            reloaded.removeComponentGroup("second");
            require(reloaded.getTypeFamilies() == std::vector<std::string>{"first"}
                            && actor.getTypeFamilies() == std::vector<std::string>{"second"},
                    "removing a reloaded group changed the original actor's active state");

            Tag legacy = Tag::ofCompound();
            legacy.put("ComponentGroups", Tag::ofList(Tag::Type::String,
                                                     {Tag::ofString("second"), Tag::ofString("first")}));
            CowActor legacyMob(54324, "test:typed");
            legacyMob.loadNbt(legacy);
            require(legacyMob.getTypeFamilies() == std::vector<std::string>{"first"},
                    "the legacy group list lost its saved precedence");
        }
        EntityDefinitions::loadPacks({});
    }

    struct Totals {
        size_t mChecks = 0;
        size_t mPassed = 0;
        size_t mMismatches = 0;
    };

    // json and compiled filter on every self and other of the arena, the compiled one by definition and on its own
    void compare(Arena &arena, const std::vector<const json::Value *> &filters, const char *situation,
                 Totals &totals) {
        std::vector<const Actor *> others = {nullptr};
        for (size_t index = 0; index < arena.mActors.size(); index += 3)
            others.push_back(arena.mActors[index]);

        for (const json::Value *filter: filters) {
            const std::shared_ptr<const EntityFilter::Group> compiled = EntityFilter::compile(filter);
            for (ServerActor *self: arena.mActors) {
                for (const Actor *other: others) {
                    const bool expected = JsonEntityFilter::test(*filter, arena.mOwner, *self, other);
                    const bool byDefinition = EntityFilter::test(*filter, arena.mOwner, *self, other);
                    const bool alone = EntityFilter::test(*compiled, arena.mOwner, *self, other);
                    ++totals.mChecks;
                    totals.mPassed += expected ? 1 : 0;
                    if (byDefinition == expected && alone == expected)
                        continue;

                    if (++totals.mMismatches <= 10)
                        std::cout << situation << ": " << self->getIdentifier() << " against "
                                  << (other == nullptr ? "nobody" : other->getIdentifier()) << " expected "
                                  << expected << '\n';
                }
            }
        }
    }

    void situations(Arena &arena, const std::vector<const json::Value *> &filters, Totals &totals) {
        Level &level = *arena.mLevel;
        level.setTime(1000);
        compare(arena, filters, "day", totals);

        level.setTime(18000);
        level.setRainingState(true);
        level.setThunderingState(true);
        compare(arena, filters, "stormy night", totals);
        level.setRainingState(false);
        level.setThunderingState(false);

        for (size_t index = 0; index < arena.mActors.size(); index += 2) {
            ServerActor &actor = *arena.mActors[index];
            actor.setOnFire();
            actor.setNameTag("Named");
            actor.getFlags().set(ActorFlag::Sneaking, true);
            actor.getFlags().set(ActorFlag::Sprinting, true);
            MobEffectInstance invisibility;
            invisibility.mId = MobEffectId::Invisibility;
            invisibility.mDuration = 200;
            actor.addEffect(invisibility);
        }
        compare(arena, filters, "burning, named and sneaking", totals);

        for (size_t index = 0; index < arena.mActors.size(); ++index) {
            if (MobActor *mob = arena.mob(index)) {
                mob->fireEvent(arena.mOwner, "minecraft:entity_born");
                if (MobActor *target = arena.mob(index + 1))
                    mob->setTarget(arena.mOwner, target->getRuntimeId());
            }
        }
        compare(arena, filters, "babies with targets", totals);

        for (size_t index = 1; index < arena.mActors.size(); index += 3) {
            const Vector3f position = arena.mActors[index]->getPosition();
            level.setBlockState((int32_t) std::floor(position.x), 70, 0, BlockState("minecraft:water"));
        }
        ServerActor &attacker = *arena.mActors.front();
        const ActorDamageSource attack = ActorDamageSource::attack("death.attack.mob", "victim", attacker, "attacker",
                                                                   attacker.getPosition());
        const EntityFilter::DamageScope compiledDamage(attack, 4.0f);
        const JsonEntityFilter::DamageScope jsonDamage(attack, 4.0f);
        compare(arena, filters, "in water and hurt by a mob", totals);
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-filter-parity-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();

        // the definitions themselves, not a copy: the compiled filters are found by their json
        const std::unique_ptr<json::Value> listing = json::parse(FalconEntityData::kEntityDefinitionsJson);
        if (listing == nullptr)
            throw std::runtime_error("the embedded definitions did not parse");
        compiledComponentsMatch(*listing);
        std::vector<const json::Value *> filters;
        for (const std::string &identifier: listing->mKeys) {
            if (const json::Value *definition = EntityDefinitions::find(identifier))
                collect(*definition, filters);
        }
        if (filters.size() < 1000)
            throw std::runtime_error("too few filters found in the definitions");

        Arena arena(directory);
        Totals totals;
        situations(arena, filters, totals);
        packComponentPrecedence(arena, directory);
        std::cout << filters.size() << " filters, " << totals.mChecks << " checks, " << totals.mPassed
                  << " passed, " << totals.mMismatches << " mismatches\n";
        if (totals.mMismatches != 0)
            throw std::runtime_error("a compiled filter disagreed with the json filter");
        if (totals.mPassed == 0 || totals.mPassed == totals.mChecks)
            throw std::runtime_error("the filters all gave the same answer");
        std::cout << "entity filter parity checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
