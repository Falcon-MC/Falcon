#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/Handler/InventoryHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/AnvilRepair.h"
#include "World/Level/Block/AnvilBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemData.h"
#include "World/Item/ItemEnchantments.h"

#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStack stack(const char *identifier, int count = 1, int damage = 0) {
        ItemStack item;
        item.mDefinition = std::make_shared<ItemDefinition>(identifier, 1, false, Tag());
        item.mCount = count;
        item.mDamage = damage;
        return item;
    }

    ItemStack enchanted(const char *identifier, const std::vector<EnchantmentInstance> &enchantments) {
        ItemStack item = stack(identifier);
        ItemEnchantments::write(item, enchantments);
        return item;
    }

    int32_t maxDamage(const char *identifier) {
        const ItemData *data = ItemDataTable::find(identifier);
        require(data != nullptr && data->mMaxDurability > 0, "missing durable item");
        return data->mMaxDurability;
    }

    AnvilResult combine(const ItemStack &input, const ItemStack &material, const std::string *name = nullptr,
                        bool creative = false) {
        return AnvilRepair::createResult(input, material, name, creative, nullptr);
    }

    void materialRepair() {
        const int32_t max = maxDamage("minecraft:diamond_sword");
        const AnvilResult result = combine(stack("minecraft:diamond_sword", 1, 1000), stack("minecraft:diamond", 2));
        require(!result.mResult.isAir(), "diamonds repair a diamond sword");
        require(result.mMaterialCost == 2 && result.mCost == 2, "a quarter of the durability per diamond");
        require(result.mResult.mDamage == 1000 - 2 * (max / 4), "each diamond restores a quarter");
        require(AnvilRepair::getRepairCost(result.mResult) == 1, "first use sets the penalty to 1");

        require(combine(stack("minecraft:diamond_sword"), stack("minecraft:diamond")).mResult.isAir(),
                "an undamaged item takes no material");
        require(combine(stack("minecraft:diamond_sword", 1, 100), stack("minecraft:iron_ingot")).mResult.isAir(),
                "the wrong material does nothing");
        require(!combine(stack("minecraft:wooden_pickaxe", 1, 30), stack("minecraft:cherry_planks")).mResult.isAir(),
                "every plank repairs the wooden tier");
        require(!combine(stack("minecraft:stone_axe", 1, 30), stack("minecraft:cobbled_deepslate")).mResult.isAir(),
                "cobbled deepslate repairs the stone tier");
        require(!combine(stack("minecraft:chainmail_helmet", 1, 30), stack("minecraft:iron_ingot")).mResult.isAir(),
                "chainmail takes iron");
        require(!combine(stack("minecraft:elytra", 1, 30), stack("minecraft:phantom_membrane")).mResult.isAir(),
                "elytra takes phantom membrane");
        require(!combine(stack("minecraft:mace", 1, 30), stack("minecraft:breeze_rod")).mResult.isAir(),
                "mace takes breeze rods");
        require(combine(stack("minecraft:bow", 1, 30), stack("minecraft:stick")).mResult.isAir(),
                "a bow has no repair material");

        const int32_t spearMax = maxDamage("minecraft:iron_spear");
        const AnvilResult spear = combine(stack("minecraft:iron_spear", 1, spearMax - 1),
                                          stack("minecraft:iron_ingot", 2));
        require(spear.mMaterialCost == 2
                        && spear.mResult.mDamage == spearMax - 1 - 2 * (int32_t) ((float) spearMax * 0.25f),
                "spears follow their repairable component");
    }

    void itemCombine() {
        const int32_t max = maxDamage("minecraft:iron_sword");
        const AnvilResult result = combine(stack("minecraft:iron_sword", 1, 200),
                                           stack("minecraft:iron_sword", 1, 100));
        const int32_t expected = max - ((max - 200) + (max - 100)) - 12 * max / 100;
        require(result.mResult.mDamage == expected, "two items add their durability plus 12%");
        require(result.mCost == 2 && result.mMaterialCost == 1, "combining durability costs two levels");

        require(combine(stack("minecraft:iron_sword", 1, 10), stack("minecraft:diamond_sword", 1, 10)).mResult.isAir(),
                "different items never combine");
        require(combine(stack("minecraft:iron_sword"), stack("minecraft:iron_sword")).mResult.isAir(),
                "two undamaged items without enchantments do nothing");
    }

    void enchantmentMerge() {
        const ItemStack sharpnessBook = enchanted("minecraft:enchanted_book", {{EnchantmentIds::SHARPNESS, 1}});
        const AnvilResult book = combine(stack("minecraft:diamond_sword"), sharpnessBook);
        require(ItemEnchantments::getLevel(book.mResult, EnchantmentIds::SHARPNESS) == 1, "the book adds sharpness");
        require(book.mCost == 1 && book.mMaterialCost == 1, "a common enchantment from a book costs one per level");

        const ItemStack sharp4 = enchanted("minecraft:diamond_sword", {{EnchantmentIds::SHARPNESS, 4}});
        const AnvilResult upgraded = combine(sharp4, sharp4);
        require(ItemEnchantments::getLevel(upgraded.mResult, EnchantmentIds::SHARPNESS) == 5, "equal levels go up one");
        require(upgraded.mCost == 1, "the cost is the value the result gained");

        const ItemStack sharp5 = enchanted("minecraft:diamond_sword", {{EnchantmentIds::SHARPNESS, 5}});
        require(combine(sharp5, enchanted("minecraft:enchanted_book", {{EnchantmentIds::SHARPNESS, 5}}))
                        .mResult.isAir(),
                "an enchantment at its maximum level is not raised");

        require(combine(sharp4, enchanted("minecraft:enchanted_book", {{EnchantmentIds::SMITE, 1}})).mResult.isAir(),
                "sharpness and smite conflict");
        require(combine(stack("minecraft:diamond_sword"),
                        enchanted("minecraft:enchanted_book", {{EnchantmentIds::EFFICIENCY, 1}}))
                        .mResult.isAir(),
                "a sword cannot hold efficiency");

        const ItemStack silkPickaxe = enchanted("minecraft:diamond_pickaxe", {{EnchantmentIds::SILK_TOUCH, 1}});
        require(combine(stack("minecraft:diamond_pickaxe"), silkPickaxe).mCost == 8,
                "a very rare enchantment is worth 8");
        require(combine(stack("minecraft:diamond_pickaxe"),
                        enchanted("minecraft:enchanted_book", {{EnchantmentIds::SILK_TOUCH, 1}}))
                                .mCost
                        == 4,
                "the book halves a very rare enchantment");

        const AnvilResult books = combine(enchanted("minecraft:enchanted_book", {{EnchantmentIds::PROTECTION, 1}}),
                                          enchanted("minecraft:enchanted_book", {{EnchantmentIds::PROTECTION, 1}}));
        require(ItemEnchantments::getLevel(books.mResult, EnchantmentIds::PROTECTION) == 2 && books.mCost == 1,
                "two books merge");

        const ItemStack loyal = enchanted("minecraft:trident", {{EnchantmentIds::LOYALTY, 1}});
        require(!combine(loyal, enchanted("minecraft:enchanted_book", {{EnchantmentIds::CHANNELING, 1}}))
                         .mResult.isAir(),
                "loyalty and channeling go together");
        const ItemStack riptide = enchanted("minecraft:trident", {{EnchantmentIds::RIPTIDE, 1}});
        require(combine(riptide, enchanted("minecraft:enchanted_book", {{EnchantmentIds::CHANNELING, 1}}))
                        .mResult.isAir(),
                "riptide refuses channeling");
        require(combine(riptide, enchanted("minecraft:enchanted_book", {{EnchantmentIds::LOYALTY, 1}})).mResult.isAir(),
                "riptide refuses loyalty");

        const ItemStack smiteMace = enchanted("minecraft:mace", {{EnchantmentIds::SMITE, 1}});
        require(combine(smiteMace, enchanted("minecraft:enchanted_book", {{EnchantmentIds::DENSITY, 1}}))
                        .mResult.isAir(),
                "density conflicts with smite");

        ItemStack pair = stack("minecraft:enchanted_book", 2);
        ItemEnchantments::write(pair, {{EnchantmentIds::UNBREAKING, 1}});
        require(combine(pair, enchanted("minecraft:enchanted_book", {{EnchantmentIds::MENDING, 1}})).mResult.isAir(),
                "enchanting a stack is too expensive");
    }

    void renaming() {
        const std::string name = "Foo";
        const AnvilResult renamed = combine(stack("minecraft:diamond_sword"), ItemStack::air(), &name);
        require(AnvilRepair::hasCustomName(renamed.mResult) && renamed.mCost == 1, "renaming costs one level");
        require(AnvilRepair::getRepairCost(renamed.mResult) == 0, "renaming alone keeps the penalty");

        std::string accented;
        for (int index = 0; index < 30; ++index)
            accented += "\xc3\xa9";
        require(AnvilRepair::isTypedName(name) && AnvilRepair::isTypedName(std::string(30, 'a'))
                        && AnvilRepair::isTypedName(accented) && AnvilRepair::isTypedName(std::string()),
                "a name the text box holds was refused");
        require(!AnvilRepair::isTypedName(std::string(31, 'a')) && !AnvilRepair::isTypedName("Foo\nBar"),
                "a name the text box cannot hold passed");

        const std::string same = "Diamond Sword";
        require(combine(stack("minecraft:diamond_sword"), ItemStack::air(), &same).mResult.isAir(),
                "keeping the name changes nothing");

        const std::string cleared;
        const AnvilResult unnamed = combine(renamed.mResult, ItemStack::air(), &cleared);
        require(!AnvilRepair::hasCustomName(unnamed.mResult) && unnamed.mCost == 1, "clearing the name costs one");

        require(combine(stack("minecraft:diamond_sword"), ItemStack::air()).mResult.isAir(),
                "an empty material with no name makes nothing");

        ItemStack worn = stack("minecraft:diamond_sword");
        worn.mTag = Tag::ofCompound();
        worn.mTag.putInt(AnvilRepair::TAG_REPAIR_COST, 45);
        const AnvilResult capped = combine(worn, ItemStack::air(), &name);
        require(!capped.mResult.isAir() && capped.mCost == 39, "renaming alone is capped below too expensive");
    }

    void penalties() {
        ItemStack worn = stack("minecraft:diamond_sword", 1, 500);
        worn.mTag = Tag::ofCompound();
        worn.mTag.putInt(AnvilRepair::TAG_REPAIR_COST, 3);
        const AnvilResult repaired = combine(worn, stack("minecraft:diamond"));
        require(repaired.mCost == 4, "the penalty adds to the cost");
        require(AnvilRepair::getRepairCost(repaired.mResult) == 7, "the penalty doubles plus one");

        worn.mTag.putInt(AnvilRepair::TAG_REPAIR_COST, 39);
        require(combine(worn, stack("minecraft:diamond")).mResult.isAir(), "40 levels is too expensive");
        const AnvilResult creative = combine(worn, stack("minecraft:diamond"), nullptr, true);
        require(!creative.mResult.isAir() && creative.mCost == 40, "creative ignores too expensive");
    }

    // a behavior pack item repaired through its minecraft:repairable entries
    void customRepair() {
        CustomItemDefinition blade;
        blade.mIdentifier = "test:ruby_blade";
        blade.mMaxStackSize = 1;
        blade.mMaxDurability = 400;
        blade.mRepairItems.push_back({{"test:ruby"}, "q.max_durability * 0.25"});
        blade.mRepairItems.push_back(
                {{"test:ruby_blade"},
                 "context.other->query.remaining_durability + 0.05 * context.other->query.max_durability"});
        ItemDefinitionRegistry items;
        require(CustomContentRegistry::getInstance().registerItem(blade, items) != nullptr, "custom item registers");

        const AnvilResult rubies = combine(stack("test:ruby_blade", 1, 300), stack("test:ruby", 3));
        require(!rubies.mResult.isAir(), "rubies repair the custom blade");
        require(rubies.mMaterialCost == 3 && rubies.mCost == 3, "each ruby restores a quarter");
        require(rubies.mResult.mDamage == 0, "three rubies restore 300 damage");

        const AnvilResult two = combine(stack("test:ruby_blade", 1, 300), stack("test:ruby_blade", 1, 300));
        require(!two.mResult.isAir() && two.mResult.mDamage < 300, "a second blade repairs the first");

        require(combine(stack("test:ruby_blade", 1, 300), stack("minecraft:diamond")).mResult.isAir(),
                "an unlisted material does nothing");
    }

    void paymentEvent() {
        using Action = ItemStackRequestActionType;
        using Slot = ContainerSlotType;
        ServerNetworkHandler owner("Anvil events", "", 1);
        Level &level = owner.getLevel();
        level.insertChunk(LevelChunk(0, 0));
        const Vector3i position(2, 100, 2);
        const auto *anvil = VanillaBlocks::getAs<AnvilBlock>("minecraft:anvil");
        require(anvil != nullptr, "the anvil block was not registered");
        const BlockState state = anvil->toBlockState();
        level.setBlock(position, state, false);

        const NetworkIdentifier id("anvil-event", 4001);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4001).first->second;
        player.moveToLevel(level);
        player.setPosition(Vector3f(2.5f, 100.0f, 3.5f));
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        auto &manager = player.getInventoryManager();
        manager.attach(&player, &owner);
        require(anvil->onInteract(owner, player, position, state) && manager.isAnvilOpen(),
                "the anvil did not open");

        const auto slot = [](Slot type, int index) {
            ItemStackRequestSlotData result;
            result.mContainer = type;
            result.mContainerName.mContainer = type;
            result.mSlot = index;
            return result;
        };
        ItemStackRequestAction craft;
        craft.mType = Action::CraftRecipeOptional;
        craft.mFilteredStringIndex = -1;
        ItemStackRequestAction input;
        input.mType = Action::Consume;
        input.mSource = slot(Slot::AnvilInput, 1);
        input.mCount = 1;
        ItemStackRequestAction material = input;
        material.mSource = slot(Slot::AnvilMaterial, 2);
        material.mCount = 2;
        ItemStackRequestAction take;
        take.mType = Action::Take;
        take.mSource = slot(Slot::CreatedOutput, 50);
        take.mDestination = slot(Slot::Inventory, 0);
        take.mCount = 1;
        ItemStackRequestPacket packet;
        packet.mRequests.emplace_back();
        packet.mRequests.front().mRequestId = -1;
        packet.mRequests.front().mActions = {craft, input, material, take};

        auto &inventory = player.getInventory();
        ItemStack sword = owner.createItemStack("minecraft:diamond_sword", 1);
        sword.mDamage = 1000;
        const ItemStack diamonds = owner.createItemStack("minecraft:diamond", 2);
        const auto reset = [&](int32_t xp) {
            level.setBlock(position, state, false);
            if (!manager.isAnvilOpen())
                require(anvil->onInteract(owner, player, position, state) && manager.isAnvilOpen(),
                        "the anvil did not reopen");
            inventory.setAnvilItem(0, sword);
            inventory.setAnvilItem(1, diamonds);
            inventory.setItem(0, ItemStack::air());
            player.getExperience().setXpLevel(xp);
        };

        struct Payment {
            ServerPlayer &mPlayer;
            double mCost = 0;
            double mOriginalCost = -1;
            int mCalls = 0;
            int mXpAtCallback = -1;
            bool mInputsPresent = false;
        } payment{player};
        LoadedPlugin listener;
        listener.mDescription.mName = "Anvil fixture";
        listener.mEnabled = true;
        const FalconServerApi &api = PluginServerApi::get();
        const auto subscription = api.subscribe(
                PluginManager::toHandle(listener), FALCON_EVENT_ANVIL_USE, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    auto &payment = *static_cast<Payment *>(data);
                    const FalconServerApi &api = PluginServerApi::get();
                    ++payment.mCalls;
                    payment.mOriginalCost = api.eventAmount(event);
                    payment.mXpAtCallback = payment.mPlayer.getExperience().getXpLevel();
                    const auto &inventory = payment.mPlayer.getInventory();
                    payment.mInputsPresent = inventory.getAnvilItem(0).mCount == 1
                                             && inventory.getAnvilItem(1).mCount == 2 && inventory.getItem(0).isAir();
                    api.eventSetAmount(event, payment.mCost);
                }, &payment);
        require(subscription != 0, "could not subscribe to the anvil event");

        reset(8);
        ItemStackRequestPacket incomplete;
        incomplete.mRequests = packet.mRequests;
        incomplete.mRequests.front().mActions.pop_back();
        InventoryHandler::handleItemStackRequest(owner, id, player, incomplete);
        require(payment.mCalls == 0, "an incomplete repair fired the anvil event");

        for (double invalidCost: {-1.0, 1.5, 9.0, 2147483648.0, std::numeric_limits<double>::infinity()}) {
            payment.mCost = invalidCost;
            InventoryHandler::handleItemStackRequest(owner, id, player, packet);
            require(player.getExperience().getXpLevel() == 8 && inventory.getAnvilItem(0).mDamage == 1000
                            && inventory.getAnvilItem(1).mCount == 2 && inventory.getItem(0).isAir()
                            && level.getBlockState(position.x, position.y, position.z).mName == state.mName,
                    "an invalid plugin cost committed a repair or changed the anvil");
        }
        require(payment.mCalls == 5 && payment.mOriginalCost == 2 && payment.mInputsPresent && payment.mXpAtCallback == 8,
                "the anvil event was not emitted with the original cost before the transaction");

        payment.mCost = 5;
        InventoryHandler::handleItemStackRequest(owner, id, player, packet);
        require(payment.mCalls == 6 && player.getExperience().getXpLevel() == 3 && inventory.getItem(0).mCount == 1
                        && inventory.getAnvilItem(0).isAir() && inventory.getAnvilItem(1).isAir(),
                "the anvil did not charge the raised cost and commit its result together");

        reset(0);
        payment.mCost = 0;
        InventoryHandler::handleItemStackRequest(owner, id, player, packet);
        require(payment.mCalls == 7 && payment.mOriginalCost == 2 && payment.mXpAtCallback == 0
                        && player.getExperience().getXpLevel() == 0 && inventory.getItem(0).mCount == 1
                        && inventory.getAnvilItem(0).isAir() && inventory.getAnvilItem(1).isAir(),
                "a waiver did not let the player take the repaired item without paying levels");
        api.unsubscribe(subscription);
    }

    void enchantValues() {
        const std::vector<EnchantmentInstance> list = {{EnchantmentIds::SHARPNESS, 5},
                                                       {EnchantmentIds::UNBREAKING, 3},
                                                       {EnchantmentIds::FORTUNE, 2},
                                                       {EnchantmentIds::THORNS, 1}};
        require(AnvilRepair::getEnchantValue(list, false) == 5 * 1 + 3 * 2 + 2 * 4 + 1 * 8, "item weights");
        require(AnvilRepair::getEnchantValue(list, true) == 5 * 1 + 3 * 1 + 2 * 2 + 1 * 4, "book weights");
    }
}

int main() {
    try {
        materialRepair();
        itemCombine();
        enchantmentMerge();
        renaming();
        penalties();
        enchantValues();
        customRepair();
        paymentEvent();
        std::cout << "anvil repair, merge and rename checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
