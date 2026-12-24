#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ContainerBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const Vector3i POT(4, 100, 4);
    const char *const SHERD = "minecraft:heart_pottery_sherd";
    const char *const BRICK = "minecraft:brick";

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Fixture {
        ServerNetworkHandler mServer{"Decorated pot", "", 1};
        Level &mLevel = mServer.getWorlds().getDefault().getOverworld();
        const Block *mBlock = VanillaBlocks::fromIdentifier("minecraft:decorated_pot");
        ServerPlayer *mPlayer = nullptr;

        Fixture() {
            require(mBlock != nullptr, "the pot block was not registered");
            mLevel.insertChunk(LevelChunk(0, 0));
            const NetworkIdentifier id;
            mPlayer = &mServer.getPlayers().try_emplace(id, id, 4107).first->second;
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->moveToLevel(mLevel);
            mPlayer->setPosition(Vector3f(4.5f, 101.0f, 6.5f));
        }

        ItemStack item(const char *name, int count = 1) {
            ItemStack result = mServer.createItemStack(name, count);
            require(!result.isAir(), std::string("missing item definition ") + name);
            return result;
        }

        BlockState state() {
            return mLevel.getBlockState(POT.x, POT.y, POT.z);
        }

        // a new pot with one sherd on its first face
        DecoratedPotBlockActor &place() {
            mLevel.getBlockActors().remove(POT);
            mLevel.setBlock(POT, BlockState("minecraft:decorated_pot"), false);
            DecoratedPotBlockActor &pot = mLevel.getBlockActors().getOrCreate<DecoratedPotBlockActor>(POT);
            pot.setSherds(Tag::ofList(Tag::Type::String, {Tag::ofString(SHERD), Tag::ofString(BRICK),
                                                          Tag::ofString(BRICK), Tag::ofString(BRICK)}));
            return pot;
        }

        void use(ItemStack held) {
            mPlayer->getInventory().setItemInHand(std::move(held));
            require(mBlock->onInteractAt(mServer, *mPlayer, POT, state(), 1, Vector3f(0.5f, 1.0f, 0.5f)),
                    "a click on the pot was not used up");
        }

        int held() {
            const ItemStack hand = mPlayer->getInventory().getItemInHand();
            return hand.isAir() ? 0 : hand.mCount;
        }

        // dropped items, by identifier, removed as they are counted
        int collect(const std::string &identifier) {
            int total = 0;
            for (auto &entity: mServer.getItemEntities()) {
                ItemActor *item = entity.get();
                if (item == nullptr || item->getItem().isAir()
                    || item->getItem().mDefinition->getIdentifier() != identifier)
                    continue;
                total += item->getItem().mCount;
                item->setItem(ItemStack::air());
            }
            return total;
        }
    };

    int count(const std::vector<ItemStack> &drops, const std::string &identifier) {
        int total = 0;
        for (const ItemStack &drop: drops)
            total += !drop.isAir() && drop.mDefinition->getIdentifier() == identifier ? drop.mCount : 0;
        return total;
    }

    void insert(Fixture &fixture) {
        DecoratedPotBlockActor &pot = fixture.place();
        require(fixture.mBlock->getComparatorSignal(fixture.mLevel, POT, fixture.state()) == 0,
                "an empty pot gave a signal");

        fixture.use(fixture.item("minecraft:apple", 3));
        require(fixture.held() == 2 && pot.getItem().mCount == 1, "one apple did not go in alone");
        fixture.use(fixture.item("minecraft:apple", 2));
        require(fixture.held() == 1 && pot.getItem().mCount == 2, "a second apple did not join the first");
        require(fixture.mBlock->getComparatorSignal(fixture.mLevel, POT, fixture.state()) > 0,
                "a pot with items gave no signal");

        fixture.use(fixture.item("minecraft:stick", 2));
        require(fixture.held() == 2 && pot.getItem().mDefinition->getIdentifier() == "minecraft:apple",
                "another item went into the pot");
        fixture.use(ItemStack::air());
        require(pot.getItem().mCount == 2, "an empty hand changed the pot");

        // instant building keeps the held item
        fixture.mPlayer->setGameType(1);
        fixture.use(fixture.item("minecraft:apple", 1));
        require(fixture.held() == 1 && pot.getItem().mCount == 3, "creative lost the item or did not fill the pot");
        fixture.mPlayer->setGameType(0);

        fixture.place().insertOne(fixture.item("minecraft:iron_sword"));
        fixture.use(fixture.item("minecraft:iron_sword"));
        require(fixture.held() == 1, "two swords stacked in the pot");
    }

    void save(Fixture &fixture) {
        DecoratedPotBlockActor &pot = fixture.place();
        pot.insertOne(fixture.item("minecraft:apple"));
        const Tag saved = pot.saveNbt();
        require(saved.get("item") != nullptr && saved.get("item")->getString("Name") == "minecraft:apple",
                "the item was not saved where the game reads it");
        DecoratedPotBlockActor restored;
        restored.loadNbt(saved, fixture.mServer.getCodecContext());
        require(restored.getItem().mCount == 1 && restored.getSherds() != nullptr, "the saved pot did not load back");

        // the list Falcon used to write
        SimpleContainerInventory list(1);
        list.setContainerItem(0, fixture.item("minecraft:stick", 5));
        DecoratedPotBlockActor old;
        old.loadNbt(list.saveNbt(), fixture.mServer.getCodecContext());
        require(old.getItem().mCount == 5, "a pot saved by an older Falcon lost its item");

        require(pot.getSpawnCompound().getByte("animation") == 0, "a resting pot moves for a player who joins");
    }

    void breaking(Fixture &fixture) {
        const auto drops = [&](const ItemStack &tool) {
            return BlockActionHandler::blockDrops(fixture.mServer, &fixture.mLevel, POT, fixture.state(), tool);
        };
        fixture.place();
        for (const ItemStack &tool: {ItemStack::air(), fixture.item("minecraft:stick")}) {
            const std::vector<ItemStack> whole = drops(tool);
            require(whole.size() == 1 && count(whole, "minecraft:decorated_pot") == 1
                            && whole.front().mTag.get("sherds") != nullptr,
                    "a pot broken without a tool did not drop whole with its sherds");
        }

        ItemStack pickaxe = fixture.item("minecraft:iron_pickaxe");
        const std::vector<ItemStack> shards = drops(pickaxe);
        require(count(shards, SHERD) == 1 && count(shards, BRICK) == 3 && count(shards, "minecraft:decorated_pot") == 0,
                "a tool did not break the pot into its sherds");
        ItemEnchantments::write(pickaxe, {{EnchantmentIds::SILK_TOUCH, 1}});
        require(count(drops(pickaxe), "minecraft:decorated_pot") == 1, "silk touch broke the pot into its sherds");
    }

    void projectiles(Fixture &fixture) {
        ServerActor *arrow =
                fixture.mServer.spawnActor(fixture.mLevel, "minecraft:arrow", Vector3f(4.5f, 102.0f, 4.5f));
        require(arrow != nullptr, "no arrow spawned");
        const auto hit = [&] {
            require(!fixture.mBlock->onProjectileHit(fixture.mServer, fixture.mLevel, POT, fixture.state(), *arrow),
                    "the pot took the arrow away");
        };

        fixture.place().insertOne(fixture.item("minecraft:apple"));
        fixture.mLevel.getGameRules().setFromString("projectilescanbreakblocks", "false");
        hit();
        require(fixture.state().mName == "minecraft:decorated_pot", "an arrow broke the pot against the game rule");
        fixture.mLevel.getGameRules().setFromString("projectilescanbreakblocks", "true");
        hit();
        require(fixture.state().mName == BlockNames::AIR, "an arrow did not break the pot");
        require(fixture.collect(SHERD) == 1 && fixture.collect(BRICK) == 3, "the pot did not fall into its sherds");
        require(fixture.collect("minecraft:apple") == 1, "the item of the pot was lost");
    }
}

int main() {
    try {
        Fixture fixture;
        insert(fixture);
        save(fixture);
        breaking(fixture);
        projectiles(fixture);
        std::cout << "decorated pot checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
