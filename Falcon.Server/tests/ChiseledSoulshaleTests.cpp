#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockLightProperties.h"
#include "World/Level/Block/BlockMaterial.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Circuit/RedstoneConductivity.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/Map/MapColors.h"
#include "World/Level/Storage/Loot/LootContext.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

namespace {
    const Vector3i AT(8, 64, 8);

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::string name(const ItemStack &item) {
        return item.mDefinition == nullptr ? std::string() : item.mDefinition->getIdentifier();
    }

    // the 26.70 block definition: 2 to mine, 30 against explosions, faster with a pickaxe
    void blockValues() {
        const Block *block = VanillaBlocks::fromIdentifier(BlockNames::CHISELED_SOULSHALE);
        require(block != nullptr, "chiseled soulshale is not registered");

        const BlockData *data = BlockDataTable::find(BlockNames::CHISELED_SOULSHALE);
        require(data != nullptr, "chiseled soulshale has no block data");
        require(data->mHardness == 2.0f, "chiseled soulshale does not take 2 to mine");
        require(data->mResistance == 30.0f, "chiseled soulshale does not resist explosions with 30");
        require(data->mToolType == BlockToolType::Pickaxe, "a pickaxe does not mine chiseled soulshale faster");
        require(data->mSolid && !data->mTransparent, "chiseled soulshale is not a full opaque block");

        const BlockState state = block->toBlockState();
        const int32_t light = BlockLightProperties::packed(state);
        require(BlockLightProperties::lightLevel(light) == 0, "chiseled soulshale gives light");
        require(BlockLightProperties::lightFilter(light) == 15, "chiseled soulshale lets light through");

        BlockMaterialType material = BlockMaterialType::Air;
        require(BlockMaterial::find(state, material) && material == BlockMaterialType::Solid,
                "chiseled soulshale is not of the solid material");
        require(RedstoneConductivity::of(state).mConductor, "chiseled soulshale does not conduct redstone");

        NoteBlockInstrument instrument = NoteBlockInstrument::Harp;
        require(block->getInstrumentSound(false, instrument) && instrument == NoteBlockInstrument::BassDrum,
                "a note block on chiseled soulshale does not play the bass drum");

        const MapColors::Entry *color = MapColors::find(BlockNames::CHISELED_SOULSHALE);
        require(color != nullptr && color->mColor[0] == 0x3a && color->mColor[1] == 0x8e && color->mColor[2] == 0x8c,
                "chiseled soulshale does not show #3a8e8c on maps");
    }

    // 26.70 dropped the pickaxe requirement: the bare hand gets the block back
    void dropsWithoutPickaxe() {
        ServerNetworkHandler owner("Chiseled soulshale", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.getChunk(0, 0);

        const BlockState state = VanillaBlocks::fromIdentifier(BlockNames::CHISELED_SOULSHALE)->toBlockState();
        const BlockData *data = BlockDataTable::find(BlockNames::CHISELED_SOULSHALE);
        require(data != nullptr && BlockActionHandler::canHarvest(*data, ItemStack::air(), state),
                "chiseled soulshale still needs a pickaxe");

        level.setBlockState(AT.x, AT.y, AT.z, state);
        const std::vector<ItemStack> drops = BlockActionHandler::blockDrops(owner, &level, AT, state,
                                                                            ItemStack::air());
        require(drops.size() == 1 && name(drops[0]) == BlockNames::CHISELED_SOULSHALE && drops[0].mCount == 1,
                "broken chiseled soulshale does not drop itself");

        require(!owner.createItemStack(BlockNames::CHISELED_SOULSHALE, 1).isAir(),
                "commands cannot give chiseled soulshale");
    }

    // the 26.70 ancient city chests: one entry of weight 3 among their 28
    void ancientCityChests() {
        ServerNetworkHandler owner("Chiseled soulshale loot", "", 1);
        const LootTable *table = LootTableRegistry::getInstance().get("loot_tables/chests/ancient_city.json");
        require(table != nullptr, "no ancient city chest table");

        std::mt19937 random(7);
        int found = 0;
        for (int chest = 0; chest < 200; ++chest) {
            LootContext context(random);
            for (const LootDrop &drop: table->roll(context)) {
                if (drop.mIdentifier != BlockNames::CHISELED_SOULSHALE)
                    continue;
                require(name(LootItems::toItemStack(owner, drop)) == BlockNames::CHISELED_SOULSHALE,
                        "chiseled soulshale from an ancient city chest became nothing");
                ++found;
            }
        }
        require(found > 0, "ancient city chests never hold chiseled soulshale");
    }
}

int main() {
    try {
        blockValues();
        dropsWithoutPickaxe();
        ancientCityChests();
        std::cout << "chiseled soulshale checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
