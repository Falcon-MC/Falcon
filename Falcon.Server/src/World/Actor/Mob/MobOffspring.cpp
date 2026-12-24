#include "World/Actor/Mob/MobOffspring.h"

#include "Core/Json/Json.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorPropertyStore.h"
#include "World/Actor/Component/GeneticsComponent.h"
#include "World/Actor/Component/StrengthComponent.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Level.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <utility>
#include <vector>

namespace {
    const char *const OFFSPRING_COMPONENT = "minecraft:offspring";
    const char *const BREEDABLE_COMPONENT = "minecraft:breedable";
    const char *const GENETICS_COMPONENT = "minecraft:genetics";
    const char *const TRUST_COMPONENT = "minecraft:trust";
    const char *const HEALTH = "minecraft:health";
    const char *const MOVEMENT = "minecraft:movement";
    const char *const JUMP_STRENGTH = "minecraft:horse.jump_strength";
    // the size a baby is sent with until its scale component is
    const float BABY_SCALE = 0.5f;
    // the share of the attribute's range a foal can stray past its parents, on each side
    const float BLEND_SPREAD = 0.15f;
    const float STRONGER_CHANCE = 0.03f;

    std::mt19937 &offspringRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    bool chance(float probability) {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(offspringRandom()) < probability;
    }

    bool coin() {
        return std::uniform_int_distribution<int32_t>(0, 1)(offspringRandom()) == 0;
    }

    // the upper bound is left out, as the game rolls its integer ranges
    int32_t rollBelow(int32_t minimum, int32_t maximum) {
        return maximum - 1 <= minimum
                       ? minimum
                       : std::uniform_int_distribution<int32_t>(minimum, maximum - 1)(offspringRandom());
    }

    float numberIn(const json::Value *value, const char *key, float fallback) {
        const json::Value *entry = value == nullptr ? nullptr : value->get(key);
        return entry == nullptr ? fallback : (float) entry->number(fallback);
    }

    // older definitions keep the rules in minecraft:breedable
    const json::Value *ruleOf(const MobActor &mother, const char *key) {
        for (const char *name: {OFFSPRING_COMPONENT, BREEDABLE_COMPONENT}) {
            const json::Value *component = mother.getComponent(name);
            const json::Value *rule = component == nullptr ? nullptr : component->get(key);
            if (rule != nullptr)
                return rule;
        }
        return nullptr;
    }

    // a number or {range_min, range_max}
    std::pair<int32_t, int32_t> rangeOf(const json::Value *value, int32_t fallback) {
        if (value == nullptr)
            return {fallback, fallback};
        if (value->isObject())
            return {(int32_t) numberIn(value, "range_min", (float) fallback),
                    (int32_t) numberIn(value, "range_max", (float) fallback)};
        if (value->isArray() && value->mArray.size() == 2)
            return {value->mArray[0]->integer(fallback), value->mArray[1]->integer(fallback)};
        return {value->integer(fallback), value->integer(fallback)};
    }

    // the group with that value in, the others out; only the groups that do nothing else than set it, so the baby of
    // a smith does not take up its trade. false when no such group has the value
    bool wearValue(MobActor &mob, const char *component, int32_t value) {
        const json::Value *definition = mob.getDefinition();
        const json::Value *groups = definition == nullptr ? nullptr : definition->get("component_groups");
        if (groups == nullptr || !groups->isObject())
            return false;

        const std::string *match = nullptr;
        for (const std::string &name: groups->mKeys) {
            const json::Value *group = groups->get(name);
            const json::Value *entry = group->get(component);
            if (entry == nullptr || group->mKeys.size() != 1)
                continue;
            if ((int32_t) numberIn(entry, "value", 0.0f) == value)
                match = &name;
            else
                mob.removeComponentGroup(name);
        }
        if (match != nullptr)
            mob.addComponentGroup(*match);
        return match != nullptr;
    }

    float roll() {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(offspringRandom());
    }

    // parentCentric: around the parents' mean, as far as they differ and a bit more; else the mean with the baby's own
    float blend(float mother, float father, float own, float minimum, float maximum, bool parentCentric) {
        if (!parentCentric)
            return (mother + father + own) / 3.0f;

        const float first = std::clamp(mother, minimum, maximum);
        const float second = std::clamp(father, minimum, maximum);
        const float spread = std::fabs(first - second) + BLEND_SPREAD * (maximum - minimum) * 2.0f;
        const float offset = (roll() + roll() + roll()) / 3.0f - 0.5f;
        float value = (first + second) * 0.5f + spread * offset;
        if (value > maximum)
            value = maximum - (value - maximum);
        if (value < minimum)
            value = minimum + (minimum - value);
        return value;
    }
}

std::string MobOffspring::babyTypeOf(const MobActor &mother, const MobActor &father) {
    const json::Value *pairs = ruleOf(mother, "offspring_pairs");
    const json::Value *baby = pairs == nullptr ? nullptr : pairs->get(father.getTypeId());
    if (baby != nullptr && baby->isString())
        return baby->mString;

    const auto *breedable = mother.getBreedable();
    const auto *mate = breedable == nullptr ? nullptr : breedable->findMate(father.getTypeId());
    return mate != nullptr && mate->mBabyType ? *mate->mBabyType : mother.getTypeId();
}

MobActor *MobOffspring::create(ServerNetworkHandler &owner, MobActor &mother, MobActor &father,
                               const std::string &babyType) {
    auto *baby = dynamic_cast<MobActor *>(
            owner.spawnBabyActor(owner.getLevelFor(mother), babyType, mother.getPosition(), BABY_SCALE));
    if (baby == nullptr)
        return nullptr;

    baby->setParent(mother.getRuntimeId());
    _inheritBeforeBirth(owner, *baby, mother, father);
    baby->startDefinition(owner);
    _inheritAfterBirth(owner, *baby, mother, father);
    return baby;
}

// the born event of a baby only rolls what its parents did not give: a blue axolotl is one without a variant
void MobOffspring::_inheritBeforeBirth(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                       const MobActor &father) {
    baby.inheritOwner(owner, mother, father);
    _inheritProperties(owner, baby, mother, father);
    if (const json::Value *genetics = baby.getComponent(GENETICS_COMPONENT))
        _rollGenes(baby, *genetics, &mother, &father);
    else
        _inheritVariants(baby, mother, father);
}

void MobOffspring::_inheritAfterBirth(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                      const MobActor &father) {
    baby.inheritColor(owner, mother, father);
    _inheritStrength(baby, mother, father);
    _blendAttributes(owner, baby, mother, father);
    if (baby.getComponent(TRUST_COMPONENT) != nullptr)
        baby.inheritTrust(mother, &father);
}

void MobOffspring::_inheritProperties(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                      const MobActor &father) {
    const json::Value *inherited = ruleOf(mother, "property_inheritance");
    if (inherited == nullptr || !inherited->isObject())
        return;

    for (const std::string &name: inherited->mKeys) {
        const ActorPropertyDescription *property = baby.findPropertyDescription(name);
        if (property == nullptr)
            continue;

        const json::Value *rule = inherited->get(name);
        const json::Value *mutations = rule->get("mutation_values");
        if (mutations != nullptr && mutations->isArray() && !mutations->mArray.empty()
            && chance(numberIn(rule, "mutation_chance", 0.0f))) {
            ActorPropertyStore::of(baby).assign(
                    *property, *mutations->mArray[(size_t) rollBelow(0, (int32_t) mutations->mArray.size())], baby);
            continue;
        }

        const MobActor &parent = coin() ? mother : father;
        if (parent.hasFloatProperty(name))
            baby.setFloatProperty(name, parent.getFloatProperty(name));
        else if (parent.hasIntProperty(name))
            baby.setIntProperty(name, parent.getIntProperty(name));
    }
    owner.syncActorProperties(baby);
}

void MobOffspring::_inheritVariants(MobActor &baby, const MobActor &mother, const MobActor &father) {
    const json::Value *factors = ruleOf(mother, "mutation_factor");
    const json::Value *strategy = ruleOf(mother, "mutation_strategy");
    // without the random strategy a mutated baby keeps what its own born event rolls
    const bool random = strategy != nullptr && strategy->string() == "random";
    const auto give = [&baby](int32_t variant) {
        if (!wearValue(baby, "minecraft:variant", variant) && variant != 0)
            baby.mInheritedVariant = variant;
    };

    if (!chance(numberIn(factors, "variant", 0.0f))) {
        give((coin() ? mother : father).getVariant());
    } else if (random) {
        const auto [minimum, maximum] = rangeOf(ruleOf(mother, "random_variant_mutation_interval"), 0);
        give(rollBelow(minimum, maximum));
    }

    using ComponentId = EntityDefinitions::ComponentId;
    if (!chance(numberIn(factors, "extra_variant", 0.0f))) {
        const auto *mark = (coin() ? mother : father).getDefinitionVariant(ComponentId::MarkVariant);
        wearValue(baby, "minecraft:mark_variant", mark == nullptr ? 0 : mark->mDataValue);
    } else if (random) {
        const auto [minimum, maximum] = rangeOf(ruleOf(mother, "random_extra_variant_mutation_interval"), 0);
        wearValue(baby, "minecraft:mark_variant", rollBelow(minimum, maximum));
    }

    // two parents of one variant may have a baby of any other: the brown mooshroom
    const json::Value *deny = ruleOf(mother, "deny_parents_variant");
    if (deny == nullptr || mother.getVariant() != father.getVariant() || !chance(numberIn(deny, "chance", 0.0f)))
        return;

    std::vector<int32_t> candidates;
    const int32_t maximum = (int32_t) numberIn(deny, "max_variant", 0.0f);
    for (int32_t variant = (int32_t) numberIn(deny, "min_variant", 0.0f); variant <= maximum; ++variant) {
        if (variant != mother.getVariant())
            candidates.push_back(variant);
    }
    if (!candidates.empty())
        give(candidates[(size_t) rollBelow(0, (int32_t) candidates.size())]);
}

void MobOffspring::_inheritStrength(MobActor &baby, const MobActor &mother, const MobActor &father) {
    const int strength = (coin() ? mother : father).getInventoryStrength();
    if (strength > 0)
        baby._entity().emplace_or_replace<StrengthComponent>(strength + (chance(STRONGER_CHANCE) ? 1 : 0));
}

void MobOffspring::_blendAttributes(ServerNetworkHandler &owner, MobActor &baby, const MobActor &mother,
                                    const MobActor &father) {
    const json::Value *blends = ruleOf(mother, "blend_attributes");
    if (blends != nullptr && !blends->boolean(true))
        return;

    const json::Value *centric = ruleOf(mother, "parent_centric_attribute_blending");
    const auto isParentCentric = [centric](const char *attribute) {
        return centric != nullptr && centric->isArray()
               && std::any_of(centric->mArray.begin(), centric->mArray.end(),
                              [attribute](const auto &name) { return name->string() == attribute; });
    };

    // only what a definition rolls differs from one mob of a kind to another
    using ComponentId = EntityDefinitions::ComponentId;
    const auto blendRolled = [&](ComponentId id, const char *attribute, float ofMother, float ofFather, float own,
                                 float &rolled) {
        const auto *range = baby._fields<EntityDefinitions::NumericValue>(id);
        if (range != nullptr && range->mRange && range->mMinimum && range->mMaximum)
            rolled = blend(ofMother, ofFather, own, *range->mMinimum, *range->mMaximum, isParentCentric(attribute));
    };
    blendRolled(ComponentId::Movement, MOVEMENT, mother.getMovementSpeed(), father.getMovementSpeed(),
                baby.getMovementSpeed(), baby.mRolledMovementSpeed);
    blendRolled(ComponentId::JumpStrength, JUMP_STRENGTH, mother.getJumpStrength(), father.getJumpStrength(),
                baby.getJumpStrength(), baby.mRolledJumpStrength);

    const json::Value *health = baby.getComponent(HEALTH);
    const json::Value *range = health == nullptr ? nullptr : health->get("value");
    if (range != nullptr && range->isObject()) {
        const float maximum = blend(mother.getMaxHealth(), father.getMaxHealth(), baby.getMaxHealth(),
                                    numberIn(range, "range_min", 0.0f), numberIn(range, "range_max", 0.0f),
                                    isParentCentric(HEALTH));
        baby.setMaxHealth(maximum);
        baby.setHealth(maximum);
    }
    owner.syncActorAttributes(baby);
}

void MobOffspring::_rollGenes(MobActor &mob, const json::Value &genetics, const MobActor *mother,
                              const MobActor *father) {
    auto &component = mob._entity().get_or_emplace<GeneticsComponent>();
    component.mGenes.clear();
    const json::Value *genes = genetics.get("genes");
    if (genes == nullptr || !genes->isArray())
        return;

    const float defaultRate = numberIn(&genetics, "mutation_rate", 0.0f);
    for (size_t index = 0; index < genes->mArray.size(); ++index) {
        const json::Value &gene = *genes->mArray[index];
        const auto [minimum, maximum] = rangeOf(gene.get("allele_range"), 0);
        const auto genesOf = [&, minimum = minimum, maximum = maximum](const MobActor *parent) {
            const auto *carried = parent == nullptr ? nullptr : parent->_entity().try_get<GeneticsComponent>();
            if (carried != nullptr && index < carried->mGenes.size()) {
                const GeneticsComponent::Gene &alleles = carried->mGenes[index];
                if (alleles.mMainAllele >= minimum && alleles.mMainAllele <= maximum
                    && alleles.mHiddenAllele >= minimum && alleles.mHiddenAllele <= maximum)
                    return alleles;
            }
            return GeneticsComponent::Gene{rollBelow(minimum, maximum), rollBelow(minimum, maximum)};
        };
        const GeneticsComponent::Gene ofMother = genesOf(mother);
        const GeneticsComponent::Gene ofFather = genesOf(father);
        const bool motherFirst = coin();
        const GeneticsComponent::Gene &first = motherFirst ? ofMother : ofFather;
        const GeneticsComponent::Gene &second = motherFirst ? ofFather : ofMother;

        // the simplified way hands each allele down in its own place
        const json::Value *simplified = gene.get("use_simplified_breeding");
        const bool keepsPlaces = simplified != nullptr && simplified->boolean(false);
        GeneticsComponent::Gene born;
        born.mMainAllele = keepsPlaces || coin() ? first.mMainAllele : first.mHiddenAllele;
        born.mHiddenAllele = keepsPlaces || coin() ? second.mHiddenAllele : second.mMainAllele;

        const float rate = numberIn(&gene, "mutation_rate", -1.0f);
        if (chance(rate >= 0.0f ? rate : defaultRate))
            born.mMainAllele = rollBelow(minimum, maximum);
        if (chance(rate >= 0.0f ? rate : defaultRate))
            born.mHiddenAllele = rollBelow(minimum, maximum);
        component.mGenes.push_back(born);
    }
}

void MobOffspring::expressGenes(ServerNetworkHandler &owner, MobActor &mob) {
    const json::Value *genetics = mob.getComponent(GENETICS_COMPONENT);
    const json::Value *genes = genetics == nullptr ? nullptr : genetics->get("genes");
    if (genes == nullptr || !genes->isArray())
        return;

    if (!mob._entity().all_of<GeneticsComponent>())
        _rollGenes(mob, *genetics, nullptr, nullptr);

    // a copy: a birth event can move the mob to another world's registry
    const std::vector<GeneticsComponent::Gene> carried = mob._entity().get<GeneticsComponent>().mGenes;
    for (size_t index = 0; index < genes->mArray.size() && index < carried.size(); ++index) {
        const json::Value *variants = genes->mArray[index]->get("genetic_variants");
        if (variants == nullptr || !variants->isArray())
            continue;

        const GeneticsComponent::Gene &gene = carried[index];
        const auto within = [](const json::Value *alleles, int32_t allele) {
            const auto [minimum, maximum] = rangeOf(alleles, -1);
            return allele >= minimum && allele <= maximum;
        };
        for (const std::unique_ptr<json::Value> &variant: variants->mArray) {
            const json::Value *main = variant->get("main_allele");
            const json::Value *hidden = variant->get("hidden_allele");
            const json::Value *either = variant->get("either_allele");
            const json::Value *both = variant->get("both_allele");
            if ((main == nullptr && hidden == nullptr && either == nullptr && both == nullptr)
                || (main != nullptr && !within(main, gene.mMainAllele))
                || (hidden != nullptr && !within(hidden, gene.mHiddenAllele))
                || (either != nullptr && !within(either, gene.mMainAllele) && !within(either, gene.mHiddenAllele))
                || (both != nullptr && (!within(both, gene.mMainAllele) || !within(both, gene.mHiddenAllele))))
                continue;
            EntityEvents::fireTrigger(owner, mob, variant->get("birth_event"));
        }
    }
}
