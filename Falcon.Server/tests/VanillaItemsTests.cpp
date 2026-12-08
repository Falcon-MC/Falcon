#include "World/Item/ItemData.h"
#include "World/Item/VanillaItems.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void expect(const Item &item, const char *identifier) {
        require(item.getIdentifier() == identifier,
                std::string("the ") + identifier + " constant gives " + item.getIdentifier());
    }
}

// rows added at the head of the item table once shifted every constant by two
int main() {
    try {
        expect(VanillaItems::ACACIA_BOAT(), "minecraft:acacia_boat");
        expect(VanillaItems::DIAMOND_SWORD(), "minecraft:diamond_sword");
        expect(VanillaItems::PAINTING(), "minecraft:painting");
        expect(VanillaItems::ZOMBIE_SPAWN_EGG(), "minecraft:zombie_spawn_egg");
        expect(VanillaItems::ZOMBIE_VILLAGER_SPAWN_EGG(), "minecraft:zombie_villager_spawn_egg");
        require(ItemDataTable::find("minecraft:ice_ball") != nullptr, "the ice ball row is missing");
        std::cout << "vanilla item constant checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
