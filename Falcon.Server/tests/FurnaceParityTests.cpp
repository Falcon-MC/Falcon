#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/FurnaceBlockActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
    const Vector3i AT(8, 100, 8);

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Fixture {
        ServerNetworkHandler mOwner{"Furnace parity", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();
        FurnaceBlockActor *mFurnace = nullptr;

        explicit Fixture(FurnaceKind kind = FurnaceKind::Furnace) {
            mLevel.insertChunk(LevelChunk(0, 0));
            const char *identifier = kind == FurnaceKind::BlastFurnace ? "minecraft:blast_furnace"
                                      : kind == FurnaceKind::Smoker ? "minecraft:smoker"
                                                                    : "minecraft:furnace";
            mLevel.setBlock(AT, VanillaBlocks::fromIdentifier(identifier)->toBlockState(), false);
            mFurnace = &mLevel.getBlockActors().getOrCreate<FurnaceBlockActor>(AT);
            mFurnace->mKind = kind;
        }

        void load(const char *input, const char *fuel = "minecraft:coal", int count = 1) {
            mFurnace->getInventory().setContainerItem(0, mOwner.createItemStack(input, count));
            mFurnace->getInventory().setContainerItem(1, mOwner.createItemStack(fuel, 1));
        }

        void tick(int count = 1) {
            for (int tick = 0; tick < count; ++tick)
                mFurnace->tick(mOwner);
        }

        int outputCount() const {
            const ItemStack &item = mFurnace->getInventory().getContainerItem(2);
            return item.isAir() ? 0 : item.mCount;
        }
    };

    void fuels() {
        Fixture fixture;
        for (const char *family: {"crimson", "warped"}) {
            for (const char *part: {"planks", "stem", "hyphae", "slab", "stairs", "door", "trapdoor",
                                    "button", "pressure_plate", "fence", "fence_gate", "sign", "hanging_sign"}) {
                const std::string identifier = std::string("minecraft:") + family + "_" + part;
                ItemStack item = fixture.mOwner.createItemStack(identifier, 1);
                require(!item.isAir(), "missing test item " + identifier);
                require(InventoryManager::getFuelTime(item) == 0,
                        identifier + " was accepted as fuel");
                require(!fixture.mFurnace->getInventory().canHoldInSlot(1, item),
                        "the fuel slot accepted " + identifier);
            }
        }
        fixture.load("minecraft:beef", "minecraft:warped_planks");
        fixture.tick(200);
        require(fixture.outputCount() == 0 && fixture.mFurnace->mBurnTime == 0
                        && !fixture.mFurnace->getInventory().getContainerItem(1).isAir(),
                "a furnace consumed nether wood or cooked with it");
        require(InventoryManager::getFuelTime(fixture.mOwner.createItemStack("minecraft:oak_planks", 1)) == 300,
                "ordinary planks stopped burning");
        require(InventoryManager::getFuelTime(fixture.mOwner.createItemStack("minecraft:oak_sign", 1)) == 200
                        && InventoryManager::getFuelTime(fixture.mOwner.createItemStack("minecraft:oak_hanging_sign", 1)) == 800,
                "ordinary and hanging oak signs did not burn for one and four items respectively");
        require(InventoryManager::getFuelTime(fixture.mOwner.createItemStack("minecraft:coal", 1)) == 1600,
                "coal's normal duration changed");
        for (const char *id: {"minecraft:oak_boat", "minecraft:bamboo_raft", "minecraft:bamboo_chest_raft"}) {
            const ItemStack boat = fixture.mOwner.createItemStack(id, 1);
            require(InventoryManager::getFuelTime(boat) == 1200 && fixture.mFurnace->getInventory().canHoldInSlot(1, boat),
                    std::string(id) + " did not count as six items of fuel");
        }
        fixture.load("minecraft:raw_iron", "minecraft:fishing_rod", 2);
        fixture.tick(201);
        require(fixture.outputCount() == 1 && fixture.mFurnace->mBurnTime == 0,
                "a fishing rod did not smelt exactly one item");
    }

    void drySponge() {
        for (const char *fuel: {"minecraft:lava_bucket", "minecraft:coal"}) {
            Fixture fixture;
            fixture.load("minecraft:wet_sponge", fuel);
            fixture.tick(199);
            auto &inventory = fixture.mFurnace->getInventory();
            const ItemStack &bucket = inventory.getContainerItem(FurnaceInventory::SLOT_FUEL);
            if (bucket.isAir())
                inventory.setContainerItem(FurnaceInventory::SLOT_FUEL, fixture.mOwner.createItemStack("minecraft:bucket", 1));
            require(bucket.mDefinition != nullptr && bucket.mDefinition->getIdentifier() == "minecraft:bucket",
                    "the bucket filled before the sponge dried");
            fixture.tick();
            require(fixture.outputCount() == 1 && bucket.mDefinition != nullptr
                            && bucket.mDefinition->getIdentifier() == "minecraft:water_bucket",
                    "drying a sponge did not fill the bucket");
        }
    }

    void storedExperience() {
        Fixture fixture;
        fixture.load("minecraft:raw_iron");
        fixture.tick(200);
        require(fixture.outputCount() == 1, "The iron finished smelting");

        FurnaceBlockActor restored;
        Tag saved = fixture.mFurnace->saveNbt();
        restored.loadNbt(saved, fixture.mOwner.getCodecContext());
        require(restored.mStoredExperience == 0.7f, "The smelting XP fraction survives a reload");

        saved.remove("FalconStoredXp");
        saved.putInt("StoredXPInt", 40000);
        restored.loadNbt(saved, fixture.mOwner.getCodecContext());
        require(restored.mStoredExperience == 40000.0f && restored.saveNbt().getInt("StoredXPInt") == 40000,
                "a vanilla furnace lost its stored XP");

        saved.remove("StoredXPInt");
        saved.putShort("StoredXP", 7);
        restored.loadNbt(saved, fixture.mOwner.getCodecContext());
        require(restored.mStoredExperience == 7.0f, "a legacy vanilla furnace lost its stored XP");

        saved.putShort("StoredXP", static_cast<int16_t>(40000 - 65536));
        restored.loadNbt(saved, fixture.mOwner.getCodecContext());
        require(restored.mStoredExperience == 40000.0f && restored.saveNbt().getInt("StoredXPInt") == 40000,
                "the upper half of the legacy XP range was loaded as a negative number");

        saved.remove("StoredXP");
        saved.putShort("StoredXpInt", 3);
        restored.loadNbt(saved, fixture.mOwner.getCodecContext());
        require(restored.mStoredExperience == 3.0f, "An older furnace retains its stored XP");
    }

    void recipeExperience() {
        for (const char *input: {"minecraft:sand", "minecraft:red_sand", "minecraft:oak_log", "minecraft:cherry_log",
                                 "minecraft:stripped_pale_oak_wood", "minecraft:wet_sponge"}) {
            Fixture fixture;
            fixture.load(input);
            fixture.tick(200);
            const float expected = std::string(input).ends_with("sand") ? 0.1f : 0.15f;
            require(fixture.outputCount() == 1 && fixture.mFurnace->mStoredExperience == expected,
                    std::string(input) + " stored the wrong smelting XP");
        }
    }

    void recipeFamilyExperience() {
        struct Recipe {
            const char *mInput;
            const char *mOutput;
            float mExperience = 0.1f;
        };
        const Recipe gear[] = {{"copper_axe", "copper_nugget"}, {"copper_spear", "copper_nugget"},
                               {"copper_horse_armor", "copper_nugget"}, {"copper_nautilus_armor", "copper_nugget"},
                               {"iron_spear", "iron_nugget"}, {"iron_nautilus_armor", "iron_nugget"},
                               {"golden_spear", "gold_nugget"}, {"golden_nautilus_armor", "gold_nugget"},
                               {"chainmail_chestplate", "iron_nugget"}, {"golden_axe", "gold_nugget"}};
        const Recipe blocks[] = {{"oak_leaves", "leaf_litter"}, {"azalea_leaves_flowered", "leaf_litter"},
                                 {"pale_oak_leaves", "leaf_litter"}, {"orange_poplar_leaves", "leaf_litter"},
                                 {"resin_clump", "resin_brick"}, {"stone_bricks", "cracked_stone_bricks"},
                                 {"deepslate_tiles", "cracked_deepslate_tiles"},
                                 {"white_terracotta", "white_glazed_terracotta"},
                                 {"light_gray_terracotta", "silver_glazed_terracotta"},
                                 {"cyan_terracotta", "cyan_glazed_terracotta"}};
        const Recipe food[] = {{"beef", "cooked_beef", 0.35f}, {"chicken", "cooked_chicken", 0.35f},
                               {"cod", "cooked_cod", 0.35f}, {"kelp", "dried_kelp"},
                               {"mutton", "cooked_mutton", 0.35f}, {"porkchop", "cooked_porkchop", 0.35f},
                               {"potato", "baked_potato", 0.35f}, {"rabbit", "cooked_rabbit", 0.35f},
                               {"salmon", "cooked_salmon", 0.35f}};

        for (FurnaceKind kind: {FurnaceKind::Furnace, FurnaceKind::BlastFurnace, FurnaceKind::Smoker}) {
            Fixture fixture(kind);
            const auto check = [&](const Recipe &recipe, int damage) {
                const std::string input = std::string("minecraft:") + recipe.mInput;
                auto &furnace = *fixture.mFurnace;
                furnace.getInventory().clear();
                furnace.mBurnTime = 500;
                furnace.mCookTime = FurnaceInventory::cookDuration(kind) - 1;
                furnace.mStoredExperience = 0.0f;
                ItemStack stack = fixture.mOwner.createItemStack(input, 1);
                require(!stack.isAir(), "missing test input " + input);
                stack.mDamage = damage;
                furnace.getInventory().setContainerItem(FurnaceInventory::SLOT_INPUT, std::move(stack));
                fixture.tick();
                const ItemStack &result = furnace.getInventory().getContainerItem(FurnaceInventory::SLOT_OUTPUT);
                require(fixture.outputCount() == 1
                                && result.mDefinition->getIdentifier() == std::string("minecraft:") + recipe.mOutput,
                        input + " cooked into the wrong result");
                require(furnace.mStoredExperience == recipe.mExperience, input + " stored the wrong smelting XP");
            };
            if (kind != FurnaceKind::Smoker) {
                for (const Recipe &recipe: gear)
                    check(recipe, 3);
            }
            if (kind != FurnaceKind::BlastFurnace) {
                for (const Recipe &recipe: food)
                    check(recipe, 0);
            }
            if (kind == FurnaceKind::Furnace) {
                for (const Recipe &recipe: blocks)
                    check(recipe, 0);
            }
        }
    }

    void plantFuels() {
        Fixture fixture;
        struct Fuel { const char *mIdentifier; int mTicks; };
        const Fuel fuels[] = {{"minecraft:scaffolding", 50}, {"minecraft:ladder", 300},
                              {"minecraft:mangrove_propagule", 100}, {"minecraft:azalea", 100},
                              {"minecraft:flowering_azalea", 100}, {"minecraft:deadbush", 100},
                              {"minecraft:leaf_litter", 100}, {"minecraft:short_dry_grass", 100},
                              {"minecraft:tall_dry_grass", 100}};
        for (const Fuel &fuel: fuels) {
            ItemStack item = fixture.mOwner.createItemStack(fuel.mIdentifier, 1);
            require(!item.isAir(), std::string("missing test fuel ") + fuel.mIdentifier);
            require(InventoryManager::getFuelTime(item) == fuel.mTicks,
                    std::string(fuel.mIdentifier) + " has the wrong burn duration");
            require(fixture.mFurnace->getInventory().canHoldInSlot(1, item), "the fuel slot rejected a valid fuel");
        }
        fixture.load("minecraft:beef", "minecraft:scaffolding");
        fixture.tick();
        require(fixture.mFurnace->mMaxBurnTime == 50 && fixture.mFurnace->mCookTime == 1,
                "scaffolding did not start a 50-tick burn");
    }

    void blockAndCrossbowFuels() {
        Fixture fixture;
        const auto check = [&](const std::string &id, int duration) {
            ItemStack item = fixture.mOwner.createItemStack(id, 1);
            require(!item.isAir(), "missing test fuel " + id);
            require(InventoryManager::getFuelTime(item) == duration, id + " had the wrong burn duration");
            require(fixture.mFurnace->getInventory().canHoldInSlot(FurnaceInventory::SLOT_FUEL, item) == (duration > 0),
                    id + " had the wrong fuel slot behavior");
        };
        for (const char *id: {"minecraft:bamboo_block", "minecraft:stripped_bamboo_block", "minecraft:mangrove_roots",
                             "minecraft:chiseled_bookshelf", "minecraft:composter", "minecraft:lectern", "minecraft:loom",
                             "minecraft:bamboo_mosaic_slab", "minecraft:bookshelf"})
            check(id, 300);
        for (const char *family: {"acacia", "bamboo", "birch", "cherry", "dark_oak", "jungle", "mangrove", "oak",
                                 "pale_oak", "poplar", "spruce"})
            check(std::string("minecraft:") + family + "_shelf", 300);
        for (const char *id: {"minecraft:crimson_shelf", "minecraft:warped_shelf", "minecraft:muddy_mangrove_roots"})
            check(id, 0);
        check("minecraft:crossbow", 200);

        fixture.load("minecraft:raw_iron", "minecraft:crossbow");
        fixture.tick(200);
        require(fixture.outputCount() == 1 && fixture.mFurnace->mBurnTime == 0,
                "a crossbow did not smelt exactly one item");
    }

    // lighting swaps the block to its lit form and going out swaps it back: the block actor and its items stay
    void litFurnacesKeepTheirActor() {
        const std::pair<FurnaceKind, const char *> kinds[] = {{FurnaceKind::BlastFurnace, "minecraft:raw_iron"},
                                                              {FurnaceKind::Smoker, "minecraft:beef"},
                                                              {FurnaceKind::Furnace, "minecraft:raw_iron"}};
        for (const auto &[kind, input]: kinds) {
            Fixture fixture(kind);
            fixture.load(input, "minecraft:coal", 16);
            fixture.tick();
            const std::string lit = fixture.mLevel.getBlockState(AT.x, AT.y, AT.z).mName;
            require(lit.rfind("minecraft:lit_", 0) == 0, "the furnace did not light: " + lit);
            require(fixture.mLevel.getBlockActors().find(AT) == fixture.mFurnace,
                    "lighting " + lit + " dropped its block actor");
            require(fixture.mFurnace->getInventory().getContainerItem(0).mCount == 16,
                    "lighting " + lit + " lost its input");

            const int burnTicks = kind == FurnaceKind::Furnace ? 1600 : 800;
            fixture.tick(burnTicks - 2);
            require(fixture.outputCount() == 7 && fixture.mFurnace->mBurnTime == 1,
                    lit + " used coal at the wrong rate");
            fixture.tick(2);
            require(fixture.mLevel.getBlockActors().find(AT) == fixture.mFurnace,
                    "going out dropped the block actor of " + lit);
            require(fixture.outputCount() == 8 && fixture.mFurnace->mBurnTime == 0,
                    lit + " did not cook exactly eight items on one coal");
        }
    }
}

int main(int argc, char **argv) {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-furnace-parity-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        require(argc == 2, "expected fuels or plants");
        const std::string scenario = argv[1];
        if (scenario == "fuels") {
            fuels();
            drySponge();
            storedExperience();
            recipeExperience();
            recipeFamilyExperience();
            litFurnacesKeepTheirActor();
        } else if (scenario == "plants") {
            plantFuels();
            blockAndCrossbowFuels();
        } else
            throw std::runtime_error("unknown test case");
    } catch (const std::exception &error) {
        std::clog << "Furnace parity regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
