#include "Core/NBT/NbtIo.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/CraftingDataPacket.h"
#include "Server/ServerPaths.h"
#include "World/Inventory/ChemistryRecipes.h"
#include "World/Inventory/ItemStackRequestHandler.h"
#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Misc/BalloonActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/ChemistryStickItem.h"
#include "World/Item/CraftingRecipeTable.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Item/MedicineItem.h"
#include "World/Level/Block/Inventory/SimpleContainerInventory.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

namespace {
    using Action = ItemStackRequestActionType;
    using Slot = ContainerSlotType;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStack item(ServerNetworkHandler &server, const std::string &name, int count = 1, int data = 0) {
        ItemStack result = ItemStack::air();
        result.mDefinition = server.getItemDefinitions().getDefinition(name);
        require(result.mDefinition != nullptr, "missing item definition " + name);
        result.mCount = count;
        result.mDamage = data;
        return result;
    }

    ItemStackRequestSlotData slot(Slot type, int index) {
        ItemStackRequestSlotData result;
        result.mContainer = type;
        result.mContainerName.mContainer = type;
        result.mSlot = index;
        return result;
    }

    ItemStackRequestAction action(Action type) {
        ItemStackRequestAction result;
        result.mType = type;
        return result;
    }

    ItemStackRequestAction results(const std::vector<ItemStack> &items) {
        ItemStackRequestAction result = action(Action::CraftResultsDeprecated);
        result.mResultItems = items;
        result.mTimesCrafted = 1;
        return result;
    }

    ItemStackRequestAction move(Slot from, int fromSlot, Slot to, int toSlot, int count, Action type = Action::Take) {
        ItemStackRequestAction result = action(type);
        result.mCount = count;
        result.mSource = slot(from, fromSlot);
        result.mDestination = slot(to, toSlot);
        return result;
    }

    ItemStackRequestAction consume(Slot from, int fromSlot, int count) {
        ItemStackRequestAction result = action(Action::Consume);
        result.mCount = count;
        result.mSource = slot(from, fromSlot);
        return result;
    }

    int execute(ServerNetworkHandler &server, PlayerInventory &inventory, const ItemStackRequest &request,
                ContainerType table, Container *container = nullptr, LabTableCombine *combine = nullptr) {
                ItemStackRequestContext requestContext;
                requestContext.mInventory = &inventory;
                const std::vector<CreativeItemData> emptyCreativeitems;
                requestContext.mCreativeItems = &emptyCreativeitems;
                const std::vector<ItemStack> emptyRecipeoutputs;
                requestContext.mRecipeOutputs = &emptyRecipeoutputs;
                const std::vector<uint32_t> emptyRecipesourceindices;
                requestContext.mRecipeSourceIndices = &emptyRecipesourceindices;
                requestContext.mCraftingTableOpen = false;
                requestContext.mFurnaceOpen = false;
                requestContext.mOpenContainer = container;
                requestContext.mOutDroppedItems = nullptr;
                requestContext.mCodecContext = &server.getCodecContext();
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
                requestContext.mClientProtocol = 2225;
                requestContext.mGrindstoneOpen = false;
                requestContext.mOutGrindstoneXpCost = nullptr;
                requestContext.mBeaconLevels = -1;
                requestContext.mOutBeacon = nullptr;
                requestContext.mLoomOpen = false;
                requestContext.mCraftingMaps = nullptr;
                requestContext.mOutCartographyExpansion = nullptr;
                requestContext.mEventPlayer = nullptr;
                requestContext.mEventBus = nullptr;
                requestContext.mChemistryTable = table;
                requestContext.mOutLabTableCombine = combine;
                return ItemStackRequestHandler::execute(requestContext, request)
                .mResult;
    }

    void checkFormulas() {
        using ChemistryRecipes::compoundFor;
        require(ChemistryRecipes::elementNumber("minecraft:element_1") == 1
                        && ChemistryRecipes::elementNumber("minecraft:element_118") == 118
                        && ChemistryRecipes::elementNumber("minecraft:element_0") == 0
                        && ChemistryRecipes::elementNumber("minecraft:element_119") == -1
                        && ChemistryRecipes::elementNumber("minecraft:stone") == -1,
                "element numbers are misread");
        require(compoundFor({{8, 1}, {1, 2}}) == 26, "two hydrogen and one oxygen make no water");
        require(compoundFor({{11, 1}, {17, 1}}) == 0, "sodium and chlorine make no salt");
        require(compoundFor({{6, 5}, {1, 8}}) == 30, "the latex of the balloon recipe is not made");
        require(compoundFor({{1, 3}, {8, 1}}) == -1, "a wrong formula made a compound");
        require(ChemistryRecipes::compoundFormula(17).empty() && ChemistryRecipes::compoundFormula(18).empty(),
                "the compound creator makes the lab table's garbage or magnesium salts");
    }

    void checkReactions(ServerNetworkHandler &server) {
        std::mt19937 random(1);
        const auto react = [&](const std::vector<ItemStack> &inputs) {
            return ChemistryRecipes::react(inputs, random);
        };
        const ChemistryRecipes::Reaction bleach = react({item(server, "minecraft:compound", 3, 26),
                                                         item(server, "minecraft:compound", 3, 37)});
        require(bleach.mType == LabTableReactionType::Bleach && bleach.mItem == "minecraft:bleach",
                "water and sodium hypochlorite give no bleach");
        // the kinds count across slots
        const ChemistryRecipes::Reaction bomb = react({item(server, "minecraft:compound", 2, 9),
                                                       item(server, "minecraft:compound", 2, 9)});
        require(bomb.mType == LabTableReactionType::IceBomb && bomb.mItem == "minecraft:ice_bomb",
                "four sodium acetate split over two slots give no ice bomb");
        const ChemistryRecipes::Reaction failed = react({item(server, "minecraft:compound", 1, 26)});
        require(failed.mType >= LabTableReactionType::MiscFire && failed.mItem == ChemistryRecipes::COMPOUND
                        && failed.mAux == ChemistryRecipes::GARBAGE,
                "a failed reaction leaves no garbage");
        require(react({}).mType == LabTableReactionType::None, "an empty lab table reacted");
    }

    void checkElementConstructor(ServerNetworkHandler &server) {
        PlayerInventory inventory;
        ItemStackRequest request;
        request.mActions = {action(Action::CraftNonImplemented), results({item(server, "minecraft:element_6")}),
                            move(Slot::CreatedOutput, 50, Slot::Inventory, 0, 1)};
        require(execute(server, inventory, request, ContainerType::None) == ItemStackRequestHandler::RESULT_ERROR,
                "an element came out with no element constructor open");
        require(execute(server, inventory, request, ContainerType::ElementConstructor)
                                == ItemStackRequestHandler::RESULT_OK
                        && inventory.getItem(0).mDefinition->getIdentifier() == "minecraft:element_6",
                "the element constructor made no carbon");

        // a descriptor names a kind and a count: nothing else of it reaches the inventory
        ItemStack forgedCarbon = item(server, "minecraft:element_6");
        forgedCarbon.mBlockDefinition = server.getBlockDefinitions().getDefinition("minecraft:bedrock");
        require(forgedCarbon.mBlockDefinition != nullptr, "missing block definition minecraft:bedrock");
        forgedCarbon.mCanPlace = {"minecraft:stone"};
        forgedCarbon.mCanBreak = {"minecraft:stone"};
        forgedCarbon.mTag = Tag::ofCompound();
        forgedCarbon.mTag.putByte("Unbreakable", 1);
        PlayerInventory forged;
        request.mActions[1] = results({forgedCarbon});
        require(execute(server, forged, request, ContainerType::ElementConstructor) == ItemStackRequestHandler::RESULT_OK
                        && forged.getItem(0).mBlockDefinition != forgedCarbon.mBlockDefinition
                        && forged.getItem(0).mCanPlace.empty() && forged.getItem(0).mCanBreak.empty()
                        && !forged.getItem(0).mTag.isCompound(),
                "an element kept the block, the tag or the adventure lists its descriptor carried");

        PlayerInventory withData;
        request.mActions[1] = results({item(server, "minecraft:element_6", 1, 7)});
        require(execute(server, withData, request, ContainerType::ElementConstructor)
                        == ItemStackRequestHandler::RESULT_ERROR,
                "the element constructor made an element with a data value");

        PlayerInventory other;
        request.mActions[1] = results({item(server, "minecraft:element_0")});
        require(execute(server, other, request, ContainerType::ElementConstructor)
                        == ItemStackRequestHandler::RESULT_ERROR,
                "the element constructor made the unknown element");
    }

    void checkCompoundCreator(ServerNetworkHandler &server) {
        PlayerInventory inventory;
        inventory.setCompoundCreatorItem(0, item(server, "minecraft:element_1", 2));
        inventory.setCompoundCreatorItem(4, item(server, "minecraft:element_8", 1));
        ItemStackRequest request;
        request.mActions = {action(Action::CraftNonImplemented), results({item(server, "minecraft:compound", 1, 26)}),
                            consume(Slot::CompoundCreatorInput, PlayerInventory::COMPOUND_CREATOR_FIRST_SLOT, 2),
                            consume(Slot::CompoundCreatorInput, PlayerInventory::COMPOUND_CREATOR_FIRST_SLOT + 4, 1),
                            move(Slot::CreatedOutput, 50, Slot::Inventory, 0, 1)};

        PlayerInventory unpaid = inventory;
        ItemStackRequest free = request;
        free.mActions.erase(free.mActions.begin() + 3);
        require(execute(server, unpaid, free, ContainerType::CompoundCreator) == ItemStackRequestHandler::RESULT_ERROR,
                "water came out with its oxygen kept");

        PlayerInventory wrong = inventory;
        ItemStackRequest salt = request;
        salt.mActions[1] = results({item(server, "minecraft:compound", 1, 0)});
        require(execute(server, wrong, salt, ContainerType::CompoundCreator) == ItemStackRequestHandler::RESULT_ERROR,
                "hydrogen and oxygen made salt");

        require(execute(server, inventory, request, ContainerType::CompoundCreator)
                        == ItemStackRequestHandler::RESULT_OK,
                "the compound creator made no water");
        require(inventory.getItem(0).mDamage == 26 && inventory.getCompoundCreatorItem(0).isAir()
                        && inventory.getCompoundCreatorItem(4).isAir(),
                "the water craft did not take its elements");
    }

    void checkLabTable(ServerNetworkHandler &server) {
        PlayerInventory inventory;
        SimpleContainerInventory table(9);
        table.setContainerItem(0, item(server, "minecraft:compound", 1, 36));
        table.setContainerItem(5, item(server, "minecraft:element_15", 1));
        ItemStackRequest request;
        request.mActions = {action(Action::LabTableCombine)};
        LabTableCombine combine;
        require(execute(server, inventory, request, ContainerType::None, &table, &combine)
                        == ItemStackRequestHandler::RESULT_ERROR,
                "a lab table combined with no lab table open");
        require(execute(server, inventory, request, ContainerType::LabTable, &table, &combine)
                        == ItemStackRequestHandler::RESULT_OK,
                "the lab table did not combine");
        require(combine.mCombined && combine.mReaction.mType == LabTableReactionType::Fertilizer
                        && combine.mReaction.mItem == "minecraft:rapid_fertilizer",
                "ammonia and phosphorus gave no super fertilizer");
        require(table.getContainerItem(0).isAir() && table.getContainerItem(5).isAir(),
                "the lab table kept what reacted");
    }

    void checkMedicine() {
        MobEffectId effect = MobEffectId::Speed;
        require(MedicineItem::curedEffect(0, effect) && effect == MobEffectId::Blindness,
                "eye drops cure no blindness");
        require(MedicineItem::curedEffect(1, effect) && effect == MobEffectId::Weakness,
                "the elixir cures no weakness");
        require(MedicineItem::curedEffect(2, effect) && effect == MobEffectId::Poison, "the antidote cures no poison");
        require(MedicineItem::curedEffect(3, effect) && effect == MobEffectId::Nausea, "the tonic cures no nausea");
        require(!MedicineItem::curedEffect(4, effect), "an unknown medicine cures something");

        const char *reagents[] = {"minecraft:element_20", "minecraft:element_27", "minecraft:element_47",
                                  "minecraft:element_83"};
        for (int32_t variant = 0; variant < 4; ++variant) {
            const char *reagent = reagents[variant];
            const BrewingMixData *mix = CraftingRecipeTable::findBrewingMix("minecraft:potion", 4, reagent, 0, true);
            require(mix != nullptr && std::string(mix->mOutputId) == "minecraft:medicine"
                            && mix->mOutputMeta == variant,
                    "an awkward potion cannot brew the corresponding medicine");
            require(CraftingRecipeTable::findBrewingMix("minecraft:potion", 4, reagent, 0, false) == nullptr,
                    "medicine brewed with Education features disabled");
            require(CraftingRecipeTable::findBrewingMix("minecraft:potion", 0, reagent, 0, true) == nullptr,
                    "medicine brewed from a water bottle");
        }
    }

    void writeLevelDat(const std::filesystem::path &root) {
        Tag data = Tag::ofCompound();
        data.putString("LevelName", "Chemistry");
        data.putByte("educationFeaturesEnabled", 1);
        BinaryStream body;
        NbtIo::writeTag(body, data, NbtVariant::LittleEndian);
        BinaryStream file;
        file.putLInt(10);
        file.putLInt((uint32_t) body.getBuffer().size());
        file.put(body.getBuffer());
        std::filesystem::create_directories(root);
        std::ofstream(root / "level.dat", std::ios::binary) << file.getBuffer();
    }

    // a glow stick lights once, keeps its color in its data value and burns in its tag's Damage; a lit sparkler dies
    // in water
    void checkSticks(const std::filesystem::path &worlds) {
        ServerNetworkHandler server("Chemistry sticks", "", 1);
        Level &level = server.getWorlds().getDefault().getOverworld();
        writeLevelDat(worlds / level.getName());
        require(level.openStorage(worlds.string()) && level.isEducationFeaturesEnabled(), "the world did not open");
        level.insertChunk(LevelChunk(0, 0));
        NetworkIdentifier id;
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4303).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.moveToLevel(level);
        player.setPosition(Vector3f(2.5f, 100.0f, 2.5f));

        const Item *stick = VanillaItems::fromIdentifier("minecraft:glow_stick");
        require(stick != nullptr && stick->keepsDurabilityInTag()
                        && server.getItemDefinitions().getDefinition("minecraft:glow_stick")->keepsDurabilityInTag(),
                "the glow stick mixes its color into its durability");
        const int slot = player.getInventory().getSelectedSlot();
        player.getInventory().setItem(slot, item(server, "minecraft:glow_stick", 1, 4));
        require(stick->onUse(server, player, player.getInventory().getItemInHand())
                        && player.getInventory().getItemInHand().mDamage == 4 + ChemistryStickItem::LIT,
                "the blue glow stick did not light");
        require(!stick->onUse(server, player, player.getInventory().getItemInHand()), "a lit glow stick lit again");
        require(server.getCurrentTick() % ChemistryStickItem::BURN_INTERVAL_TICKS == 0,
                "the fixture is not on a durability tick");
        ChemistryStickItem::tickPlayer(server, player, false);
        const ItemStack &burning = player.getInventory().getItemInHand();
        require(burning.mDamage == 4 + ChemistryStickItem::LIT && burning.mTag.getInt("Damage", 0) == 1,
                "the lit glow stick did not burn in its tag");

        const Item *sparkler = VanillaItems::fromIdentifier("minecraft:sparkler");
        require(sparkler != nullptr && sparkler->allowsOffHand() && !stick->allowsOffHand(),
                "only the sparkler goes in the off hand");
        player.getInventory().setOffhand(item(server, "minecraft:sparkler", 1, ChemistryStickItem::LIT));
        ChemistryStickItem::tickPlayer(server, player, true);
        require(player.getInventory().getOffhand().isAir(), "the lit sparkler stayed in water");
    }

    // a balloon ties to a mob that takes one, never twice, and pops when hit
    void checkBalloon(ServerNetworkHandler &server) {
        Level &level = server.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(1, 1));
        ServerActor *spawned = server.spawnActor(level, "minecraft:pig", Vector3f(20.5f, 100.0f, 20.5f));
        auto *pig = dynamic_cast<MobActor *>(spawned);
        require(pig != nullptr, "no pig");
        const ItemStack balloon = item(server, "minecraft:balloon", 1, 14);
        require(BalloonActor::tieTo(server, *pig, balloon), "the pig took no balloon");
        BalloonActor *tied = BalloonActor::tiedTo(server, pig->getUniqueId());
        require(tied != nullptr && tied->getAnchorId() == pig->getUniqueId(), "the balloon is not tied to the pig");
        require(!BalloonActor::tieTo(server, *pig, balloon), "the pig took a second balloon");
        tied->pop(server);
        require(tied->isExpired() && BalloonActor::tiedTo(server, pig->getUniqueId()) == nullptr,
                "the popped balloon stayed");
    }

    // the chemistry recipes reach the client and the crafting grid only in a world with Education Edition features
    void checkRecipesGated(const std::filesystem::path &worlds) {
        size_t chemistry = 0;
        for (size_t index = 0; index < CraftingRecipeTable::getRecipeCount(); ++index)
            chemistry += CraftingRecipeTable::getRecipes()[index].mChemistry ? 1 : 0;
        require(chemistry > 0, "no chemistry recipe was loaded");

        ServerNetworkHandler plain("Chemistry off", "", 1);
        plain.getRecipeOutputs();
        require(plain.getCachedCraftingData().mShapedChemistryRecipes.empty()
                        && plain.getCachedCraftingData().mShapelessChemistryRecipes.empty(),
                "a world without Education Edition features got the chemistry recipes");

        ServerNetworkHandler education("Chemistry on", "", 1);
        Level &level = education.getWorlds().getDefault().getOverworld();
        writeLevelDat(worlds / level.getName());
        require(level.openStorage(worlds.string()) && level.isEducationFeaturesEnabled(), "the world did not open");
        education.getRecipeOutputs();
        require(!education.getCachedCraftingData().mShapedChemistryRecipes.empty()
                        && !education.getCachedCraftingData().mShapelessChemistryRecipes.empty(),
                "a world with Education Edition features got no chemistry recipes");
        require(education.getRecipeOutputs().size() > plain.getRecipeOutputs().size(),
                "the chemistry recipes cannot be crafted in a world with Education Edition features");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-chemistry-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        ServerNetworkHandler server("Chemistry", "", 1);
        checkFormulas();
        checkReactions(server);
        checkElementConstructor(server);
        checkCompoundCreator(server);
        checkLabTable(server);
        checkMedicine();
        checkSticks(directory / "sticks");
        checkBalloon(server);
        checkRecipesGated(directory / "worlds");
    } catch (const std::exception &error) {
        std::clog << "Education chemistry regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    if (result == 0)
        std::cout << "Education chemistry checks passed\n";
    return result;
}
