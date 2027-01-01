#include "PluginApiTestSupport.h"

namespace PluginApiTests {
    namespace {
        using falcon::Item;

        Item make(const std::string &identifier, uint32_t count = 1) {
            const auto item = Item::create(identifier, count);
            require(item.has_value(), identifier + " was not made");
            return *item;
        }

        void basics(Server &) {
            require(!Item::create("no_such_item") && !Item::create("") && !Item::create("stone", 0),
                    "an item of nothing");
            Item stone = make("stone", 5);
            require(stone.valid() && stone.owned() && !stone.isEmpty(), "the stone is no item");
            same(stone.identifier(), std::string("minecraft:stone"), "the identifier");
            same(stone.count(), (uint32_t) 5, "the count");
            same(stone.maxStackSize(), (uint32_t) 64, "the stack size");
            same(stone.maxDurability(), (uint32_t) 0, "the durability of stone");
            require(stone.networkId() != 0
                            && stone.blockNetworkId() == (int32_t) falcon::Server::blockNetworkId("stone"),
                    "the network ids of stone");
            stone.setCount(12);
            same(stone.count(), (uint32_t) 12, "the new count");
            stone.setCount(100000);
            same(stone.count(), (uint32_t) 65535, "a count past what the wire carries");

            const Item copy = stone;
            stone.setCount(1);
            same(copy.count(), (uint32_t) 65535, "the copy changed too");
            stone.setCount(0);
            require(stone.isEmpty(), "a stack of none holds something");

            Item sword = make("diamond_sword");
            same(sword.maxStackSize(), (uint32_t) 1, "the stack size of a sword");
            same(sword.maxDurability(), (uint32_t) 1561, "the durability of a sword");
            same(sword.blockNetworkId(), 0, "the block of a sword");
            sword.setDamage(40);
            same(sword.damage(), 40, "the wear");
            sword.setDamage(-5);
            same(sword.damage(), 0, "a wear below zero");
        }

        void texts(Server &) {
            Item sword = make("diamond_sword");
            require(!sword.hasCustomName() && sword.customName().empty() && sword.lore().empty(),
                    "a fresh sword has texts");
            sword.setCustomName("§6Excalibur");
            require(sword.hasCustomName() && sword.customName() == "§6Excalibur", "the name did not stay");
            sword.setLore({"first", "", "third"});
            require(sword.lore() == std::vector<std::string>{"first", "", "third"}, "the lore did not stay");
            sword.setCustomName("");
            require(!sword.hasCustomName() && sword.lore().size() == 3, "the name was not cleared alone");
            sword.setLore({});
            require(sword.lore().empty() && sword.nbt().empty(), "cleared texts left a tag");
        }

        void enchantments(Server &) {
            Item sword = make("diamond_sword");
            const uint32_t sharpness = 9;
            const uint32_t smite = 10;
            require(sword.canEnchant(sharpness, 5) && !sword.canEnchant(sharpness, 6) && !sword.canEnchant(sharpness, 0)
                            && !sword.canEnchant(5000, 1) && !make("stone").canEnchant(sharpness, 1),
                    "what a sword takes");
            sword.setEnchantmentLevel(sharpness, 3);
            same(sword.enchantmentLevel(sharpness), 3, "the level");
            require(!sword.canEnchant(smite, 1), "smite beside sharpness");
            sword.setEnchantmentLevel(sharpness, 4);
            same(sword.enchantmentLevel(sharpness), 4, "the new level");
            sword.setEnchantmentLevel(smite, 1);
            sword.setEnchantmentLevel(sharpness, 0);
            require(sword.enchantmentLevel(sharpness) == 0 && sword.enchantmentLevel(smite) == 1, "the wrong one went");
            // the tag holds sixteen bits
            sword.setEnchantmentLevel(sharpness, 70000);
            same(sword.enchantmentLevel(sharpness), 32767, "a level past what the tag holds");
        }

        void data(Server &server) {
            Item paper = make("paper");
            require(!paper.data("key") && paper.dataKeys().empty(), "data out of nowhere");
            require(paper.setData("key", "value") && paper.setData("b", "2") && paper.data("key") == "value",
                    "the data did not stay");
            require(paper.dataKeys() == std::vector<std::string>{"b", "key"}, "the keys");
            LoadedPlugin other;
            other.mDescription.mName = "Other";
            require(PluginServerApi::get().itemData(PluginManager::toHandle(other), paper.handle(), "key") == nullptr,
                    "another plugin reads the data");

            server.player().inventory().setItem(3, paper);
            require(server.player().inventory().item(3)->data("key") == "value", "the slot lost the data");

            const std::vector<uint8_t> tag = paper.nbt();
            require(!tag.empty(), "no tag");
            Item other2 = make("paper");
            require(other2.setNbt(tag) && other2.data("key") == "value", "the tag did not carry the data");
            require(!other2.setNbt({0x0a, 0x00}) && other2.data("key") == "value", "a broken tag was taken");
            require(other2.setNbt({}) && other2.nbt().empty(), "the tag was not cleared");
            require(paper.removeData("key") && !paper.data("key") && !paper.setData("", "x"), "the key stayed");
        }

        void rules(Server &) {
            Item sword = make("diamond_sword");
            require(!sword.unbreakable() && sword.setUnbreakable(true) && sword.unbreakable(), "unbreakable");
            require(!sword.keepOnDeath() && sword.setKeepOnDeath(true) && sword.keepOnDeath(), "kept on death");
            require(sword.setUnbreakable(false) && !sword.unbreakable() && sword.keepOnDeath(),
                    "one flag changed the other");
            require(sword.setKeepOnDeath(false) && !sword.keepOnDeath(), "the flag stayed");
            using falcon::ItemLock;
            for (const ItemLock lock: {ItemLock::Slot, ItemLock::Inventory, ItemLock::None})
                require(sword.setLockMode(lock) && sword.lockMode() == lock, "lock " + std::to_string((int) lock));
            require(!sword.setLockMode((ItemLock) 3), "a lock that does not exist");

            using falcon::ItemBlockList;
            for (const ItemBlockList list: {ItemBlockList::CanPlaceOn, ItemBlockList::CanDestroy}) {
                require(sword.setBlockList(list, {"stone", "minecraft:dirt"})
                                && sword.blockList(list)
                                           == std::vector<std::string>{"minecraft:stone", "minecraft:dirt"},
                        "the blocks did not stay");
                require(!sword.setBlockList(list, {"stone", "no_such_block"}) && sword.blockList(list).size() == 2,
                        "an unknown block changed the list");
                require(sword.setBlockList(list, {}) && sword.blockList(list).empty(), "the list was not cleared");
            }

            Item helmet = make("leather_helmet");
            require(!helmet.dyeColor() && helmet.setDyeColor(0x112233) && helmet.dyeColor() == 0x112233, "the colour");
            require(helmet.setDyeColor(0) && helmet.dyeColor() == 0, "black");
            require(helmet.setDyeColor(std::nullopt) && !helmet.dyeColor() && !sword.setDyeColor(1),
                    "the colour stayed");
        }

        void types(Server &) {
            const auto apple = falcon::Server::itemInfo("apple");
            require(apple && std::string(apple->name) == "Apple" && apple->maxStackSize == 64 && apple->nutrition == 4
                            && apple->saturation > 0,
                    "what the game knows of an apple");
            const auto pickaxe = falcon::Server::itemInfo("minecraft:iron_pickaxe");
            require(pickaxe && pickaxe->toolType == 3 && pickaxe->toolTier == 5 && pickaxe->maxDurability == 250,
                    "what the game knows of a pickaxe");
            const auto boots = falcon::Server::itemInfo("diamond_boots");
            require(boots && boots->armorSlot == FALCON_ARMOR_FEET + 1 && boots->armorPoints == 3, "and of boots");
            require(!falcon::Server::itemInfo("no_such_item"), "an unknown item is known");

            const auto stone = falcon::Server::blockInfo("stone");
            require(stone && std::string(stone->name) == "Stone" && stone->hardness == 1.5f && stone->toolType == 3
                            && stone->solid == 1 && stone->transparent == 0,
                    "what the game knows of stone");
            require(falcon::Server::blockInfo("bedrock")->hardness < 0
                            && falcon::Server::blockInfo("glowstone")->lightEmission == 15,
                    "and of bedrock and glowstone");
            require(!falcon::Server::blockInfo("no_such_block"), "an unknown block is known");
            require(falcon::Server::blockNetworkId("no_such_block") == 0 && falcon::Server::blockNetworkId("stone") != 0
                            && falcon::Server::blockNetworkId("oak_log", R"({"pillar_axis":"x"})")
                                       != falcon::Server::blockNetworkId("oak_log"),
                    "the network ids of the blocks");
        }

        void recipes(Server &) {
            using falcon::Recipes;
            require(Recipes::addShaped("surface:cross", 3, 3,
                                       {"", "minecraft:stick", "", "", "minecraft:diamond", "", "", "", ""},
                                       "minecraft:nether_star", 2),
                    "the shaped recipe was refused");
            require(!Recipes::addShaped("surface:cross", 1, 1, {"stick"}, "nether_star"), "a taken identifier");
            require(Recipes::addShapeless("surface:mix", {"minecraft:stick", "minecraft:dirt"}, "minecraft:diamond"),
                    "the shapeless recipe was refused");
            require(!Recipes::addShaped("surface:bad", 4, 1, {"stick", "stick", "stick", "stick"}, "diamond")
                            && !Recipes::addShaped("surface:bad", 2, 1, {"stick"}, "diamond")
                            && !Recipes::addShapeless("surface:bad", {"nothing"}, "diamond")
                            && !Recipes::addShapeless("surface:bad", {"stick"}, "nothing")
                            && !Recipes::addShapeless("surface:bad", {"stick"}, "diamond", 0),
                    "a recipe that cannot be");
            require(Recipes::remove("surface:cross") && !Recipes::remove("surface:cross")
                            && Recipes::remove("surface:mix"),
                    "the recipes were not removed once");
        }
    }

    std::vector<Case> itemCases() {
        return {{"basics", &basics},  {"texts", &texts}, {"enchantments", &enchantments},
                {"data", &data},      {"rules", &rules}, {"types", &types},
                {"recipes", &recipes}};
    }
}
