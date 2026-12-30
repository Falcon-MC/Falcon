#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a player at the middle of the chunk with a shield in the off hand, looking toward +z at a zombie
    struct Arena {
        ServerNetworkHandler mOwner{"Shield", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        ServerPlayer *mPlayer = nullptr;
        MobActor *mZombie = nullptr;

        Arena() {
            mLevel.dropChunk(0, 0);
            mLevel.insertChunk(LevelChunk(0, 0)).setPopulated(true);

            const NetworkIdentifier id("7001", 7001);
            mPlayer = &mOwner.getPlayers().try_emplace(id, id, 7001).first->second;
            mPlayer->getAttributes() = ActorAttributes::createPlayerDefaults();
            mPlayer->moveToLevel(mLevel);
            mPlayer->setPosition(Vector3f(8.5f, 100.0f, 8.5f));
            mPlayer->setRotation(Vector3f(0.0f, 0.0f, 0.0f));
            mPlayer->setLoginState(ServerPlayer::LoginState::Spawned);
            mPlayer->getInventoryManager().attach(mPlayer, &mOwner);
            mPlayer->getInventory().setOffhand(mOwner.createItemStack("minecraft:shield", 1));

            mZombie = dynamic_cast<MobActor *>(
                    mOwner.spawnActor(mLevel, "minecraft:zombie", Vector3f(8.5f, 100.0f, 10.0f)));
            require(mZombie != nullptr, "no zombie");
        }

        void tick(int32_t ticks) {
            for (int32_t tick = 0; tick < ticks; ++tick)
                mPlayer->tickShield(mOwner);
        }

        ActorDamageSource zombieHit() {
            return ActorDamageSource::attack("death.attack.mob", mPlayer->getName(), *mZombie, mZombie->getName(),
                                             mZombie->getPosition());
        }

        DamageResult hit(const ActorDamageSource &source) {
            mPlayer->setHealth(20.0f);
            mPlayer->setNoDamageTicks(0);
            return mOwner.hurt(*mPlayer, 1.0f, source);
        }

        bool isUp() const {
            return mPlayer->getFlags().get(ActorFlag::Blocking);
        }

        int32_t wear() const {
            return mPlayer->getInventory().getOffhand().mDamage;
        }
    };

    void raises() {
        Arena arena;
        arena.tick(10);
        require(!arena.isUp(), "the shield went up on its own");

        arena.mPlayer->getFlags().set(ActorFlag::Sneaking, true);
        arena.tick(1);
        require(arena.isUp() && arena.hit(arena.zombieHit()) == DamageResult::Dealt,
                "a shield just raised stopped a hit");
        arena.tick(5);
        require(arena.hit(arena.zombieHit()) == DamageResult::Dealt, "the shield stopped a hit too early");
        arena.tick(1);
        require(arena.hit(arena.zombieHit()) == DamageResult::Blocked, "the shield never stopped a hit");

        // a swing lowers it, and it has to be raised again
        arena.mPlayer->lowerShieldForSwing();
        arena.tick(1);
        require(!arena.isUp(), "the arm swung with the shield up");
        arena.tick(6);
        require(arena.isUp() && arena.hit(arena.zombieHit()) == DamageResult::Dealt,
                "the shield did not come back up after the swing");

        arena.mPlayer->setFlying(true);
        arena.tick(1);
        require(!arena.isUp(), "flying down raised the shield");
        arena.mPlayer->setFlying(false);
        arena.tick(1);
        require(arena.isUp(), "the shield stayed down after the flight");

        arena.mPlayer->getFlags().set(ActorFlag::UsingItem, true);
        arena.tick(1);
        require(!arena.isUp(), "the shield stayed up while eating");
    }

    void blocks() {
        Arena arena;
        arena.mPlayer->getFlags().set(ActorFlag::Sneaking, true);
        arena.tick(10);

        require(arena.hit(arena.zombieHit()) == DamageResult::Blocked && arena.wear() == 2,
                "a hit of 1 did not wear the shield by 2");
        // no invulnerability after a stopped hit
        require(arena.mPlayer->getNoDamageTicks() == 0
                        && arena.mOwner.hurt(*arena.mPlayer, 1.0f, arena.zombieHit()) == DamageResult::Blocked
                        && arena.wear() == 4,
                "the next hit did not reach the shield");
        require(arena.mPlayer->getFlags().get(ActorFlag::BlockedUsingShield), "the stopped hit was not shown");
        arena.tick(1);
        require(!arena.mPlayer->getFlags().get(ActorFlag::BlockedUsingShield), "the stopped hit stayed shown");

        ActorDamageSource boom = arena.zombieHit();
        require(arena.hit(boom.withCause("sonic_boom")) == DamageResult::Dealt, "the shield stopped a sonic boom");
        arena.mZombie->setPosition(Vector3f(8.5f, 100.0f, 7.0f));
        require(arena.hit(arena.zombieHit()) == DamageResult::Dealt, "the shield stopped a hit from behind");
    }

    // any mob's axe puts the shield away for its cooldown
    void axe() {
        Arena arena;
        arena.mPlayer->getFlags().set(ActorFlag::Sneaking, true);
        arena.tick(10);
        arena.mZombie->getEquipment().setSlot(MobEquipment::MAINHAND,
                                              arena.mOwner.createItemStack("minecraft:iron_axe", 1));
        require(arena.hit(arena.zombieHit()) == DamageResult::Blocked, "the axe went through the shield");
        require(arena.mPlayer->getCooldownRemaining("minecraft:shield", arena.mOwner.getCurrentTick()) == 100,
                "the axe did not put the shield away for 100 ticks");
        arena.tick(1);
        require(!arena.isUp(), "the shield stayed up after the axe");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        raises();
        blocks();
        axe();
        std::cout << "shield checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
