#pragma once

#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/LabTableReactionType.h"

#include <cstdint>
#include <random>
#include <string>
#include <utility>
#include <vector>

// what the chemistry tables make: the compound creator's formulas, the element constructor's elements and the lab
// table's reactions, which the game keeps in its code rather than in the recipe data
namespace ChemistryRecipes {
    inline constexpr const char *COMPOUND = "minecraft:compound";
    inline constexpr int32_t ELEMENT_COUNT = 118;
    // minecraft:compound data value of what a failed lab table reaction leaves
    inline constexpr int32_t GARBAGE = 17;

    // an element and how many of it
    using Count = std::pair<int32_t, int32_t>;

    // 1 to 118 for minecraft:element_1 to minecraft:element_118, 0 for the unknown element, -1 for anything else
    int32_t elementNumber(const std::string &identifier);

    std::string elementIdentifier(int32_t number);

    // the elements the compound creator takes for a compound data value, by atomic number; empty for one it cannot
    // make (charcoal, sugar and ink are natural, garbage and magnesium salts come from the lab table)
    const std::vector<Count> &compoundFormula(int32_t compound);

    // the compound data value the counted elements make, -1 for none
    int32_t compoundFor(const std::vector<Count> &elements);

    struct Reaction {
        LabTableReactionType mType = LabTableReactionType::None;
        // its product; for a failed reaction, garbage
        std::string mItem;
        int32_t mAux = 0;
        int32_t mCount = 0;
    };

    // what the lab table makes of what it holds: the item kinds and counts must match a reaction exactly, anything
    // else fails with one of the game's failure effects and leaves garbage; nothing at all reacts to nothing
    Reaction react(const std::vector<ItemStack> &inputs, std::mt19937 &random);
}
