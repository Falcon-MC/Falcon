#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/InventoryHandler.h"
#include "Protocol/Packets/ItemStackRequestPacket.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemUseTransaction.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Scripting/ScriptEngine.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/MobSpawnerBlockActor.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStackRequestSlotData slotOf(ContainerSlotType container, int32_t slot) {
        ItemStackRequestSlotData data;
        data.mContainer = container;
        data.mContainerName.mContainer = container;
        data.mSlot = slot;
        return data;
    }

    // moves the whole stack of inventory slot 0 into the off hand
    int32_t moveToOffhand(ServerNetworkHandler &owner, PlayerInventory &inventory, int32_t protocol,
                          bool offhandParity = false) {
        ItemStackRequest request;
        request.mRequestId = -1;

        ItemStackRequestAction place;
        place.mType = ItemStackRequestActionType::Place;
        place.mCount = 1;
        place.mSource = slotOf(ContainerSlotType::Inventory, 0);
        place.mDestination = slotOf(ContainerSlotType::Offhand, PlayerInventory::OFFHAND_NETWORK_SLOT);
        request.mActions.push_back(place);

        const std::vector<CreativeItemData> creative;
        ItemStackRequestContext requestContext;
        requestContext.mInventory = &inventory;
        requestContext.mCreativeItems = &creative;
        requestContext.mRecipeOutputs = &owner.getRecipeOutputs();
        requestContext.mRecipeSourceIndices = &owner.getRecipeSourceIndices();
        requestContext.mCraftingTableOpen = false;
        requestContext.mFurnaceOpen = false;
        requestContext.mOpenContainer = nullptr;
        requestContext.mOutDroppedItems = nullptr;
        requestContext.mCodecContext = &owner.getCodecContext();
        requestContext.mOutBundles = nullptr;
        requestContext.mPlayerXpLevel = 0;
        requestContext.mCreativeMode = false;
        requestContext.mOutEnchantLevelsConsumed = nullptr;
        requestContext.mAnvilOpen = false;
        requestContext.mOutAnvilLevelsConsumed = nullptr;
        requestContext.mOutAnvilUsed = nullptr;
        requestContext.mCartographyMaps = nullptr;
        requestContext.mOutCartographyLock = nullptr;
        requestContext.mStonecutterRecipes = nullptr;
        requestContext.mOutCraftedRecipeItem = nullptr;
        requestContext.mTradeOffers = nullptr;
        requestContext.mOutTrade = nullptr;
        requestContext.mSmithingRecipes = nullptr;
        requestContext.mClientProtocol = protocol;
        requestContext.mGrindstoneOpen = false;
        requestContext.mOutGrindstoneXpCost = nullptr;
        requestContext.mBeaconLevels = -1;
        requestContext.mOutBeacon = nullptr;
        requestContext.mLoomOpen = false;
        requestContext.mCraftingMaps = nullptr;
        requestContext.mOutCartographyExpansion = nullptr;
        requestContext.mEventPlayer = nullptr;
        requestContext.mEventBus = nullptr;
        requestContext.mChemistryTable = ContainerType::None;
        requestContext.mOutLabTableCombine = nullptr;
        requestContext.mOffhandParity = offhandParity;
        return ItemStackRequestHandler::execute(requestContext, request)
                .mResult;
    }

    size_t countOf(ServerNetworkHandler &owner, const std::string &identifier) {
        size_t count = 0;
        for (const auto &entry: owner.getActors()) {
            if (entry.second != nullptr && identifier == entry.second->getIdentifier())
                ++count;
        }
        return count;
    }

    void run(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Pack item rules", "", 1);
        const auto properties = directory / "test.properties";
        std::ofstream(properties) << "spawn-protection=0\n";
        owner.setProperties(PropertiesSettings(properties.string()));

        owner.getScriptEngine().bindHost(owner);
        owner.getScriptEngine().startup();
        EntityDefinitions::initialize();
        Level &level = owner.getWorlds().getDefault().getOverworld();
        // the opened world has generated the chunk its random seed spawns in, and an existing chunk wins the insert
        level.dropChunk(0, 0);
        level.insertChunk(LevelChunk(0, 0));

        CustomContentRegistry &registry = CustomContentRegistry::getInstance();
        CustomItemDefinition plain;
        plain.mIdentifier = "test:plain";
        plain.mDisplayName = "Plain";
        require(registry.registerItem(plain, owner.getItemDefinitions()) != nullptr, "the plain item was refused");

        CustomItemDefinition club;
        club.mIdentifier = "test:club";
        club.mDisplayName = "Club";
        club.mAllowOffHand = true;
        club.mCanDestroyInCreative = false;
        require(registry.registerItem(club, owner.getItemDefinitions()) != nullptr, "the club item was refused");

        CustomItemDefinition crate;
        crate.mIdentifier = "test:crate";
        crate.mDisplayName = "Crate";
        crate.mHasEntityPlacer = true;
        crate.mPlacerEntity = "minecraft:pig";
        crate.mPlacerSpawnEvent = "minecraft:entity_born";
        crate.mPlacerCanSetSpawner = true;
        crate.mEntityPlacerUseOn.mAnyBlock = false;
        crate.mEntityPlacerUseOn.mBlocks.push_back({"minecraft:stone"});
        crate.mEntityPlacerUseOn.mBlocks.push_back({"minecraft:mob_spawner"});
        require(registry.registerItem(crate, owner.getItemDefinitions()) != nullptr, "the crate item was refused");

        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 4001).first->second;
        player.setName("Tester");
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        player.getInventoryManager().attach(&player, &owner);

        // an unrestricted offhand requires the experiment, even on 26.70
        {
            PlayerInventory refused;
            refused.setItem(0, owner.createItemStack("test:plain", 1));
            require(moveToOffhand(owner, refused, 2225) != ItemStackRequestHandler::RESULT_OK && refused.getOffhand().isAir(),
                    "a pack item without allow_off_hand went into the off hand");

            PlayerInventory allowed;
            allowed.setItem(0, owner.createItemStack("test:club", 1));
            require(moveToOffhand(owner, allowed, 2225) == ItemStackRequestHandler::RESULT_OK
                            && !allowed.getOffhand().isAir()
                            && allowed.getOffhand().mDefinition->getIdentifier() == "test:club",
                    "a pack item with allow_off_hand was kept out of the off hand");

            require(moveToOffhand(owner, refused, 2259) != ItemStackRequestHandler::RESULT_OK
                            && refused.getOffhand().isAir(),
                    "26.70 accepted a plain pack item without the offhand parity experiment");

            require(moveToOffhand(owner, refused, 2259, true) == ItemStackRequestHandler::RESULT_OK
                            && !refused.getOffhand().isAir()
                            && refused.getOffhand().mDefinition->getIdentifier() == "test:plain",
                    "offhand parity kept a plain pack item out of the off hand");
        }

        // each request of a packet stands alone: one that fails or holds nothing does not stop the next
        {
            PlayerInventory &inventory = player.getInventory();
            inventory.setItem(10, owner.createItemStack("minecraft:dirt", 4));

            ItemStackRequestAction move;
            move.mType = ItemStackRequestActionType::Take;
            move.mCount = 1;
            move.mSource = slotOf(ContainerSlotType::Inventory, 10);
            move.mDestination = slotOf(ContainerSlotType::Inventory, 11);
            ItemStackRequest valid;
            valid.mRequestId = -5;
            valid.mActions.push_back(move);

            ItemStackRequestAction fromNothing = move;
            fromNothing.mSource = slotOf(ContainerSlotType::Inventory, 20);
            ItemStackRequest invalid;
            invalid.mRequestId = -3;
            invalid.mActions.push_back(fromNothing);

            ItemStackRequest empty;
            empty.mRequestId = -1;

            ItemStackRequestPacket mixed;
            mixed.mRequests = {invalid, empty, valid, empty, valid};
            InventoryHandler::handleItemStackRequest(owner, id, player, mixed);
            require(inventory.getItem(10).mCount == 2 && inventory.getItem(11).mCount == 2,
                    "a failed or empty request stopped the valid ones of its packet");
            inventory.setItem(10, ItemStack::air());
            inventory.setItem(11, ItemStack::air());
        }

        // a creative player breaks a block at once, except while holding an item that refuses to
        {
            const Vector3i block(0, 101, 2);
            const BlockState stone("minecraft:stone");
            player.setGameType((int32_t) GameType::Creative);
            PlayerInventory &inventory = player.getInventory();
            inventory.setSelectedSlot(0);

            level.setBlockState(block.x, block.y, block.z, stone);
            inventory.setItem(0, owner.createItemStack("test:club", 1));
            BlockActionHandler::startBreakingBlock(owner, player, block, 1);
            BlockActionHandler::completeBreakingBlock(owner, player, block);
            require(level.getBlockState(block.x, block.y, block.z).mName == "minecraft:stone",
                    "an item with can_destroy_in_creative false broke a block in creative");
            BlockActionHandler::stopBreakingBlock(owner, player);

            inventory.setItem(0, owner.createItemStack("test:plain", 1));
            BlockActionHandler::startBreakingBlock(owner, player, block, 1);
            BlockActionHandler::completeBreakingBlock(owner, player, block);
            require(level.getBlockState(block.x, block.y, block.z).mName == "minecraft:air",
                    "a creative player holding an ordinary pack item could not break a block");
            BlockActionHandler::stopBreakingBlock(owner, player);

            const auto breaksWith = [&](const std::string &identifier, bool loaded = false) {
                level.setBlockState(block.x, block.y, block.z, stone);
                ItemStack held = owner.createItemStack(identifier, 1);
                require(!held.isAir(), identifier + " was not created");
                if (loaded) {
                    held.mTag = Tag::ofCompound();
                    held.mTag.put("chargedItem", ItemStackNbt::write(owner.createItemStack("minecraft:arrow", 1)));
                }
                inventory.setItem(0, held);
                BlockActionHandler::startBreakingBlock(owner, player, block, 1);
                BlockActionHandler::completeBreakingBlock(owner, player, block);
                BlockActionHandler::stopBreakingBlock(owner, player);
                return level.getBlockState(block.x, block.y, block.z).mName == "minecraft:air";
            };
            for (const char *weapon: {"minecraft:wooden_sword", "minecraft:stone_sword", "minecraft:golden_sword",
                                      "minecraft:copper_sword", "minecraft:iron_sword", "minecraft:diamond_sword",
                                      "minecraft:netherite_sword", "minecraft:trident", "minecraft:mace",
                                      "minecraft:wooden_spear", "minecraft:stone_spear", "minecraft:golden_spear",
                                      "minecraft:copper_spear", "minecraft:iron_spear", "minecraft:diamond_spear",
                                      "minecraft:netherite_spear"})
                require(!breaksWith(weapon), std::string(weapon) + " broke a block in creative");
            for (const char *item: {"minecraft:iron_axe", "minecraft:iron_pickaxe", "minecraft:bow",
                                    "minecraft:crossbow", "minecraft:stick"})
                require(breaksWith(item), std::string(item) + " could not break a block in creative");
            require(!breaksWith("minecraft:crossbow", true), "a loaded crossbow broke a block in creative");
            inventory.setItem(0, ItemStack::air());
            player.setGameType((int32_t) GameType::Survival);
        }

        // in survival a spear and a loaded crossbow mine nothing: not from the start, nor by finishing another's break
        {
            const Vector3i block(0, 101, 2);
            PlayerInventory &inventory = player.getInventory();
            inventory.setSelectedSlot(0);
            player.setOnGround(true);
            ItemStack loaded = owner.createItemStack("minecraft:crossbow", 1);
            loaded.mTag = Tag::ofCompound();
            loaded.mTag.put("chargedItem", ItemStackNbt::write(owner.createItemStack("minecraft:arrow", 1)));

            const auto check = [&](const ItemStack &held, bool allowed, const std::string &who) {
                level.setBlockState(block.x, block.y, block.z, BlockState("minecraft:dirt"));
                inventory.setItem(0, held);
                BlockActionHandler::startBreakingBlock(owner, player, block, 1);
                require(player.isBreakingBlock() == allowed, who + ": wrong survival mining start");
                player.stopBreakingBlock();

                player.startBreakingBlock(block, 1, 0.01, owner.getCurrentTick() - 1);
                BlockActionHandler::continueBreakingBlock(owner, player);
                require(player.isBreakingBlock() == allowed, who + ": wrong survival mining after a swap");
                player.stopBreakingBlock();

                player.startBreakingBlock(block, 1, 1.0, owner.getCurrentTick() - 100);
                player.addBreakProgress(1.0);
                BlockActionHandler::completeBreakingBlock(owner, player, block);
                require((level.getBlockState(block.x, block.y, block.z).mName == "minecraft:air") == allowed,
                        who + ": wrong survival mining finish");
                player.stopBreakingBlock();
            };
            check(owner.createItemStack("minecraft:iron_spear", 1), false, "iron spear");
            check(loaded, false, "loaded crossbow");
            check(owner.createItemStack("minecraft:crossbow", 1), true, "empty crossbow");
            check(owner.createItemStack("minecraft:iron_sword", 1), true, "iron sword");
            check(ItemStack::air(), true, "empty hand");
            inventory.setItem(0, ItemStack::air());
        }

        // an entity placer spawns its entity against the clicked face, only on the blocks it lists
        {
            const Vector3i stone(2, 100, 2);
            const Vector3i dirt(4, 100, 2);
            level.setBlockState(stone.x, stone.y, stone.z, BlockState("minecraft:stone"));
            level.setBlockState(dirt.x, dirt.y, dirt.z, BlockState("minecraft:dirt"));
            PlayerInventory &inventory = player.getInventory();
            inventory.setSelectedSlot(0);
            inventory.setItem(0, owner.createItemStack("test:crate", 2));
            player.setPosition(Vector3f(2.5f, 101.0f, 0.5f));

            ItemUseTransaction use;
            use.mBlockFace = 1;
            use.mHotbarSlot = 0;
            use.mItemInHand = inventory.getItemInHand();
            use.mPlayerPosition = player.getPosition();
            use.mClickPosition = Vector3f(0.5f, 1.0f, 0.5f);
            use.mClientInteractPrediction = ItemUsePredictedResult::Success;

            const size_t before = countOf(owner, "minecraft:pig");
            use.mBlockPosition = dirt;
            BlockActionHandler::placeBlock(owner, player, use);
            require(countOf(owner, "minecraft:pig") == before && inventory.getItem(0).mCount == 2,
                    "an entity placer worked on a block outside its use_on list");

            use.mBlockPosition = stone;
            BlockActionHandler::placeBlock(owner, player, use);
            require(countOf(owner, "minecraft:pig") == before + 1, "the entity placer spawned nothing on its block");
            require(inventory.getItem(0).mCount == 1, "the entity placer did not consume one item");

            level.setBlockState(dirt.x, dirt.y, dirt.z, BlockState("minecraft:mob_spawner"));
            use.mBlockPosition = dirt;
            use.mItemInHand = inventory.getItemInHand();
            BlockActionHandler::placeBlock(owner, player, use);
            const auto *spawner = level.getBlockActors().find<MobSpawnerBlockActor>(dirt);
            require(spawner != nullptr && spawner->getEntityIdentifier() == "minecraft:pig<minecraft:entity_born>"
                            && countOf(owner, "minecraft:pig") == before + 1 && inventory.getItemInHand().isAir(),
                    "the entity placer did not set the monster spawner and consume one item");
        }
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-pack-item-rules-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
    } catch (const std::exception &error) {
        std::clog << "Pack item rules regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
