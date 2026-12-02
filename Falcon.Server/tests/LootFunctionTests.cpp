#include "World/Level/Storage/Loot/LootContext.h"
#include "World/Level/Storage/Loot/LootFunction.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"

#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <random>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // every drop of `item` from `rolls` rolls of `table`; returns how many there were
    int eachDrop(const char *table, const char *item, int rolls, const std::function<void(const LootDrop &)> &check) {
        const LootTable *loot = LootTableRegistry::getInstance().get(table);
        require(loot != nullptr, std::string("no table ") + table);
        std::mt19937 random(5);
        int found = 0;
        for (int roll = 0; roll < rolls; ++roll) {
            LootContext context(random);
            context.mKilledByPlayer = true;
            for (const LootDrop &drop: loot->roll(context)) {
                if (drop.mIdentifier != item)
                    continue;
                ++found;
                check(drop);
            }
        }
        return found;
    }

    // the values one loot function gives over 200 applications, built from `text`
    std::set<int32_t> applied(const std::string &text, const std::function<int32_t(const LootDrop &)> &value) {
        const std::unique_ptr<json::Value> definition = json::parse(text);
        require(definition != nullptr, "bad test JSON: " + text);
        const std::unique_ptr<LootFunction> function = LootFunction::create(*definition);
        require(function != nullptr, "not understood: " + text);
        std::mt19937 random(9);
        std::set<int32_t> seen;
        for (int roll = 0; roll < 200; ++roll) {
            LootContext context(random);
            LootDrop drop;
            function->run(drop, context);
            seen.insert(value(drop));
        }
        return seen;
    }

    int32_t enchantLevel(const LootDrop &drop) {
        return drop.mEnchantments.empty() ? 0 : drop.mEnchantments[0].mLevel;
    }

    // numbers from loot-table JSON are checked before they are used: reversed ranges are put in order, huge or
    // negative ones are clamped, and values that aren't finite numbers are dropped
    void badNumbersAreHandled() {
        const std::string book = R"({"function": "enchant_book_for_trading", "enchantments": [)";
        require(applied(book + R"({"name": "sharpness", "min": 3, "max": 1}]})", enchantLevel) == std::set<int32_t>{1, 2, 3},
                "a reversed enchantment range didn't give levels 1-3");
        const std::set<int32_t> huge = applied(book + R"({"name": "sharpness", "min": 1e300, "max": -1e300}]})", enchantLevel);
        require(*huge.begin() >= 1 && *huge.rbegin() <= 255, "an out-of-range enchantment level wasn't kept to 1-255");
        require(applied(book + R"({"name": "sharpness", "min": "x"}]})", enchantLevel) == std::set<int32_t>{0},
                "an enchantment with a non-number bound was kept");

        const auto data = [](const LootDrop &drop) { return drop.mData; };
        const std::string bottle = R"({"function": "set_ominous_bottle_amplifier", "amplifier": )";
        require(applied(bottle + R"({"min": 3, "max": 1}})", data) == std::set<int32_t>{1, 2, 3},
                "a reversed amplifier range didn't give levels 1-3");
        const std::set<int32_t> levels = applied(bottle + R"({"min": 1e300, "max": -1e300}})", data);
        require(*levels.begin() >= 0 && *levels.rbegin() <= 4, "an out-of-range amplifier wasn't kept to 0-4");
        require(applied(bottle + R"("x"})", data) == std::set<int32_t>{0}, "a non-number amplifier wasn't level I");

        const std::string stew = R"({"function": "set_stew_effect", "effects": [{"id": 1e300}, {"id": -1}, {"id": 2.5},
                                     {"id": "x"}, {"id": 13}, {"id": 3}]})";
        require(applied(stew, data) == std::set<int32_t>{3}, "a stew kept an effect id that isn't one");
    }

    // vault books carry one of the listed enchantments (enchant_book_for_trading)
    void vaultBooksAreEnchanted() {
        for (const char *table: {"loot_tables/chests/trial_chambers/reward_rare.json",
                                 "loot_tables/chests/trial_chambers/reward_ominous_rare.json"}) {
            const int books = eachDrop(table, "minecraft:book", 2000, [&](const LootDrop &drop) {
                require(drop.mEnchantments.size() == 1, std::string(table) + ": a vault book without an enchantment");
                require(drop.mEnchantments[0].mLevel >= 1, std::string(table) + ": an enchantment below level 1");
            });
            require(books > 0, std::string(table) + ": no book in 2000 rolls");
        }
    }

    // set_ominous_bottle_amplifier: the level is the bottle's data value
    void ominousBottlesGetTheirLevel() {
        bool above = false;
        const int bottles =
                eachDrop("loot_tables/chests/trial_chambers/reward_ominous_common.json", "minecraft:ominous_bottle",
                         2000, [&](const LootDrop &drop) {
                             require(drop.mData >= 2 && drop.mData <= 4, "an ominous vault bottle outside levels 3-5");
                             above = above || drop.mData > 2;
                         });
        require(bottles > 0 && above, "no ominous vault bottle above level 3 in 2000 rolls");
    }

    // set_armor_trim: as the smithing table writes it
    void trialChamberArmorIsTrimmed() {
        const int helmets = eachDrop("loot_tables/equipment/trial_chamber_iron.json", "minecraft:iron_helmet", 200,
                                     [](const LootDrop &drop) {
                                         const Tag *trim = drop.mExtraData.get("Trim");
                                         require(trim != nullptr && trim->isCompound(), "a trial chamber helmet without a trim");
                                         require(trim->getString("Material") == "copper", "the trim isn't copper");
                                         require(!trim->getString("Pattern").empty(), "the trim has no pattern");
                                     });
        require(helmets > 0, "no iron helmet in 200 rolls");
    }

    // set_stew_effect: the effect id is the stew's data value (0 night vision, 3 blindness)
    void iceBoxStewHasItsEffect() {
        bool blindness = false;
        const int stews = eachDrop("loot_tables/chests/ancient_city_ice_box.json", "minecraft:suspicious_stew", 500,
                                   [&](const LootDrop &drop) {
                                       require(drop.mData == 0 || drop.mData == 3, "an ice box stew with another effect");
                                       blindness = blindness || drop.mData == 3;
                                   });
        require(stews > 0 && blindness, "no blindness stew in 500 rolls");
    }
}

int main() {
    try {
        vaultBooksAreEnchanted();
        ominousBottlesGetTheirLevel();
        trialChamberArmorIsTrimmed();
        iceBoxStewHasItsEffect();
        badNumbersAreHandled();
    } catch (const std::exception &error) {
        std::cerr << "FAIL: " << error.what() << std::endl;
        return 1;
    }
    std::cout << "loot function tests passed" << std::endl;
    return 0;
}
