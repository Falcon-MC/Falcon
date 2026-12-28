#include "World/Item/ItemClassRegistry.h"
#include "World/Item/ItemData.h"
#include "World/Level/Block/VanillaBlocks.h"

namespace {
    class SwordItem final : public Item {
    public:
        explicit SwordItem(const Item &base) : Item(base) {}

        static bool matches(const std::string &identifier) {
            const ItemData *data = ItemDataTable::find(identifier);
            return data != nullptr && data->mToolType == ToolType::Sword;
        }

        bool getDestroySpeed(const std::string &name, float &speed) const override {
            // These multipliers are shared by all sword tiers.
            if (name == "minecraft:web") {
                speed = 15.0f;
                return true;
            }
            if (name == "minecraft:bamboo" || name == "minecraft:bamboo_sapling") {
                speed = 30.0f;
                return true;
            }
            const Block *block = VanillaBlocks::fromIdentifier(name);
            if ((block != nullptr && block->isLeaves()) || name == "minecraft:pumpkin"
                || name == "minecraft:carved_pumpkin" || name == "minecraft:lit_pumpkin"
                || name == "minecraft:big_dripleaf" || name == "minecraft:chorus_flower"
                || name == "minecraft:chorus_plant" || name == "minecraft:cocoa" || name == "minecraft:glow_lichen"
                || name == "minecraft:melon_block" || name == "minecraft:moss_carpet" || name == "minecraft:vine") {
                speed = 1.5f;
                return true;
            }
            return false;
        }
    };
}

FALCON_REGISTER_ITEM(SwordItem, 130);
