#include "World/Inventory/ChemistryRecipes.h"

#include "Protocol/Types/ItemDefinition.h"

#include <algorithm>
#include <array>
#include <map>

namespace {
    const char *const ELEMENT_PREFIX = "minecraft:element_";

    enum Element : int32_t {
        H = 1, LI = 3, B = 5, C = 6, N = 7, O = 8, F = 9, NA = 11, MG = 12, AL = 13, P = 15, S = 16, CL = 17,
        K = 19, CA = 20, FE = 26, BR = 35, I = 53, BA = 56, CE = 58, W = 74, HG = 80
    };

    // by compound data value; 11, 12 and 34 (charcoal, sugar, ink) and 17, 18 (garbage, magnesium salts) are not
    // made here
    const std::map<int32_t, std::vector<ChemistryRecipes::Count>> &formulas() {
        static const std::map<int32_t, std::vector<ChemistryRecipes::Count>> FORMULAS = {
                {0, {{NA, 1}, {CL, 1}}},
                {1, {{NA, 2}, {O, 1}}},
                {2, {{NA, 1}, {O, 1}, {H, 1}}},
                {3, {{MG, 1}, {N, 2}, {O, 6}}},
                {4, {{FE, 1}, {S, 1}}},
                {5, {{LI, 1}, {H, 1}}},
                {6, {{NA, 1}, {H, 1}}},
                {7, {{CA, 1}, {BR, 2}}},
                {8, {{MG, 1}, {O, 1}}},
                {9, {{C, 2}, {H, 3}, {NA, 1}, {O, 2}}},
                {10, {{C, 8}, {H, 7}, {N, 3}, {O, 2}}},
                {13, {{AL, 2}, {O, 3}}},
                {14, {{B, 2}, {O, 3}}},
                {15, {{C, 18}, {H, 35}, {NA, 1}, {O, 2}}},
                {16, {{C, 10}, {H, 20}}},
                {19, {{S, 1}, {O, 4}}},
                {20, {{BA, 1}, {S, 1}, {O, 4}}},
                {21, {{K, 1}, {CL, 1}}},
                {22, {{HG, 1}, {CL, 2}}},
                {23, {{CE, 1}, {CL, 3}}},
                {24, {{W, 1}, {CL, 6}}},
                {25, {{CA, 1}, {CL, 2}}},
                {26, {{H, 2}, {O, 1}}},
                {27, {{C, 5}, {H, 5}, {N, 1}, {O, 2}}},
                {28, {{CL, 1}, {O, 1}}},
                {29, {{C, 9}, {H, 20}}},
                {30, {{C, 5}, {H, 8}}},
                {31, {{K, 1}, {I, 1}}},
                {32, {{NA, 1}, {F, 1}}},
                {33, {{C, 6}, {H, 6}}},
                {35, {{H, 2}, {O, 2}}},
                {36, {{N, 1}, {H, 3}}},
                {37, {{NA, 1}, {CL, 1}, {O, 1}}},
        };
        return FORMULAS;
    }

    std::vector<ChemistryRecipes::Count> sorted(std::vector<ChemistryRecipes::Count> counts) {
        std::sort(counts.begin(), counts.end());
        return counts;
    }

    // an item kind of the lab table: an element, a compound or another item, with its count
    struct Kind {
        std::string mItem;
        int32_t mAux = 0;

        bool operator<(const Kind &other) const {
            return mItem != other.mItem ? mItem < other.mItem : mAux < other.mAux;
        }

        bool operator==(const Kind &other) const {
            return mItem == other.mItem && mAux == other.mAux;
        }
    };

    Kind element(int32_t number) {
        return {ChemistryRecipes::elementIdentifier(number), 0};
    }

    Kind compound(int32_t aux) {
        return {ChemistryRecipes::COMPOUND, aux};
    }

    struct LabRecipe {
        std::map<Kind, int32_t> mInputs;
        ChemistryRecipes::Reaction mResult;
    };

    const std::vector<LabRecipe> &labRecipes() {
        using Type = LabTableReactionType;
        static const std::vector<LabRecipe> RECIPES = {
                {{{compound(26), 3}, {compound(37), 3}}, {Type::Bleach, "minecraft:bleach", 0, 1}},
                {{{element(FE), 1}, {compound(26), 1}, {{"minecraft:charcoal", 0}, 1}, {compound(0), 1}},
                 {Type::HeatBlock, "minecraft:chemical_heat", 0, 1}},
                {{{compound(9), 4}}, {Type::IceBomb, "minecraft:ice_bomb", 0, 1}},
                {{{compound(36), 1}, {element(P), 1}}, {Type::Fertilizer, "minecraft:rapid_fertilizer", 0, 1}},
                {{{element(MG), 1}, {compound(0), 1}}, {Type::MagnesiumSalts, ChemistryRecipes::COMPOUND, 18, 1}},
                {{{compound(15), 1}, {compound(31), 1}, {compound(35), 1}},
                 {Type::ElephantToothpaste, ChemistryRecipes::COMPOUND, ChemistryRecipes::GARBAGE, 1}},
        };
        return RECIPES;
    }
}

int32_t ChemistryRecipes::elementNumber(const std::string &identifier) {
    const std::string prefix = ELEMENT_PREFIX;
    if (identifier.compare(0, prefix.size(), prefix) != 0 || identifier.size() == prefix.size()
        || identifier.size() > prefix.size() + 3)
        return -1;
    int32_t number = 0;
    for (size_t index = prefix.size(); index < identifier.size(); ++index) {
        if (identifier[index] < '0' || identifier[index] > '9')
            return -1;
        number = number * 10 + (identifier[index] - '0');
    }
    return number <= ELEMENT_COUNT ? number : -1;
}

std::string ChemistryRecipes::elementIdentifier(int32_t number) {
    return ELEMENT_PREFIX + std::to_string(number);
}

const std::vector<ChemistryRecipes::Count> &ChemistryRecipes::compoundFormula(int32_t compound) {
    static const std::vector<Count> NONE;
    const auto found = formulas().find(compound);
    return found == formulas().end() ? NONE : found->second;
}

int32_t ChemistryRecipes::compoundFor(const std::vector<Count> &elements) {
    const std::vector<Count> wanted = sorted(elements);
    for (const auto &entry: formulas()) {
        if (sorted(entry.second) == wanted)
            return entry.first;
    }
    return -1;
}

ChemistryRecipes::Reaction ChemistryRecipes::react(const std::vector<ItemStack> &inputs, std::mt19937 &random) {
    std::map<Kind, int32_t> held;
    for (const ItemStack &item: inputs) {
        if (item.isAir() || item.mDefinition == nullptr || item.mCount <= 0)
            continue;
        const std::string identifier = item.mDefinition->getIdentifier();
        // only compounds tell their kind by data value
        held[{identifier, identifier == COMPOUND ? (int32_t) item.mDamage : 0}] += item.mCount;
    }
    if (held.empty())
        return {};

    for (const LabRecipe &recipe: labRecipes()) {
        if (recipe.mInputs == held)
            return recipe.mResult;
    }

    // the game plays one of its failure effects at random
    static const std::array<LabTableReactionType, 6> FAILURES = {
            LabTableReactionType::MiscFire,  LabTableReactionType::MiscExplosion, LabTableReactionType::MiscLava,
            LabTableReactionType::MiscMystical, LabTableReactionType::MiscSmoke,
            LabTableReactionType::MiscLargeSmoke};
    const LabTableReactionType failure =
            FAILURES[std::uniform_int_distribution<size_t>(0, FAILURES.size() - 1)(random)];
    return {failure, COMPOUND, GARBAGE, 1};
}
