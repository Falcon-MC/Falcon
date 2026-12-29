#include "Network/ServerNetworkHandler.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Goal/DrinkPotionGoal.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Hostile/SilverfishActor.h"
#include "World/Actor/Mob/Hostile/SlimeActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/PotionEffects.h"
#include "World/Item/PotionItem.h"
#include "World/Item/VanillaItems.h"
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

// a test server does not listen, so its tick returns at once: the clock is moved by hand
class ServerTickProbe {
public:
    static void advance(ServerNetworkHandler &owner, int64_t ticks) {
        owner.mCurrentTick += ticks;
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void checkPotionCatalog() {
        for (int32_t id = 0; id < getPotionCount(); ++id) {
            const std::string name = getPotionName(id);
            require(findPotionId("minecraft:" + name) == id, "potion name does not round-trip: " + name);
            const bool base = name == "water" || name == "mundane" || name == "long_mundane" || name == "thick"
                              || name == "awkward";
            const auto effects = getPotionEffects(id);
            require(effects.empty() == base, "unexpected effect list for " + name);
            for (const PotionEffect &effect: effects) {
                MobEffectId parsed{};
                require(parseMobEffect(getMobEffectName(effect.mId), parsed) && parsed == effect.mId,
                        "unregistered effect for " + name);
                require(effect.mInstant || effect.mDuration > 0, "missing duration for " + name);
            }
        }
    }

    void playerPotions(ServerNetworkHandler &owner, Level &level) {
        const NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 42).first->second;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.moveToLevel(level);
        player.setPosition(Vector3f(4.5f, 100.0f, 4.5f));

        struct ExpectedPotion {
            int32_t mAux;
            MobEffectId mEffect;
            int32_t mTicks;
            int32_t mAmplifier;
        };
        const ExpectedPotion cases[] = {
                {17, MobEffectId::Slowness, 1800, 0},
                {42, MobEffectId::Slowness, 400, 3},
                {43, MobEffectId::WindCharged, 3600, 0},
                {44, MobEffectId::Weaving, 3600, 0},
                {45, MobEffectId::Oozing, 3600, 0},
                {46, MobEffectId::Infested, 3600, 0},
                {26, MobEffectId::Poison, 2400, 0},
                {27, MobEffectId::Poison, 450, 1},
                {29, MobEffectId::Regeneration, 2400, 0},
                {38, MobEffectId::Slowness, 800, 3},
        };
        ItemStack item = owner.createItemStack("minecraft:potion", 1);
        require(!item.isAir(), "could not create the potion to drink");
        const auto *potion =
                dynamic_cast<const PotionItem *>(VanillaItems::fromIdentifier(item.mDefinition->getIdentifier()));
        require(potion != nullptr, "the potion was not registered as drinkable");
        for (const ExpectedPotion &expected: cases) {
            item.mDamage = expected.mAux;
            potion->onConsumed(owner, player, item);
            const MobEffectInstance *effect = player.getEffect(expected.mEffect);
            require(effect && effect->mDuration == expected.mTicks && effect->mAmplifier == expected.mAmplifier,
                    "incorrect effect after drinking potion " + std::to_string(expected.mAux));
            player.removeEffect(expected.mEffect);
        }

        MobEffectId parsed;
        require(parseMobEffect("minecraft:wind_charged", parsed) && parsed == MobEffectId::WindCharged
                        && parseMobEffect("34", parsed) && parsed == MobEffectId::Oozing
                        && parseMobEffect("infested", parsed) && parsed == MobEffectId::Infested,
                "the new effects could not be resolved by name or number");
        require((uint32_t) getPotionColor(43) == 0xFFBDC9FF && (uint32_t) getPotionColor(45) == 0xFF99FFA3
                        && (uint32_t) getPotionColor(46) == 0xFF8C9B8C && (uint32_t) getPotionColor(47) == 0xFF9FFFFF,
                "a potion used the wrong splash or cloud color");
    }

    void spawningEffects(ServerNetworkHandler &owner, Level &level) {
        const Vector3f position(8.5f, 100.0f, 8.5f);
        ServerActor *cow = owner.spawnActor(level, "minecraft:cow", position);
        auto *slime = dynamic_cast<SlimeActor *>(owner.spawnActor(level, SlimeActor::IDENTIFIER, position));
        auto *silverfish = dynamic_cast<SilverfishActor *>(
                owner.spawnActor(level, SilverfishActor::IDENTIFIER, position));
        require(cow && slime && silverfish, "could not spawn the potion effect fixtures");
        owner.applyPotionEffects(*slime, 45, 1.0f);
        owner.applyPotionEffects(*silverfish, 46, 1.0f);
        require(!slime->hasEffect(MobEffectId::Oozing) && !silverfish->hasEffect(MobEffectId::Infested),
                "a slime or silverfish received the effect it is immune to");

        owner.applyPotionEffects(*cow, 45, 1.0f);
        cow->kill(owner);
        cow->kill(owner);
        int mediumSlimes = 0;
        for (const auto &entry: owner.getActorMap()) {
            const auto *child = dynamic_cast<const SlimeActor *>(entry.second.get());
            if (child == nullptr || child == slime)
                continue;
            require(child->getSizeVariant() == AbstractSlimeActor::MEDIUM_SIZE && child->getHealth() == 4.0f,
                    "an oozing slime spawned at the wrong size");
            ++mediumSlimes;
        }
        require(mediumSlimes == 2, "oozing did not spawn exactly two slimes on death");

        ServerActor *victim = owner.spawnActor(level, "minecraft:cow", position);
        require(victim != nullptr, "could not spawn the infested cow");
        owner.applyPotionEffects(*victim, 46, 1.0f);
        const ActorDamageSource hit = ActorDamageSource::environment("death.attack.generic", victim->getName());
        require(victim->hurt(owner, 1.0f, hit), "the first hit did not land");
        const float health = victim->getHealth();
        const size_t actorsAfterHit = owner.getActorMap().size();
        // each hit rolls during hurt immunity too: 512 failures in a row have probability below 4e-24
        for (int attempt = 0; attempt < 512 && owner.getActorMap().size() == actorsAfterHit; ++attempt)
            require(!victim->hurt(owner, 1.0f, hit), "the hit bypassed hurt immunity");
        const size_t spawned = owner.getActorMap().size() - actorsAfterHit;
        require(spawned >= 1 && spawned <= 2 && victim->getHealth() == health,
                "infested did not release one or two silverfish during hurt immunity");

        MobEffectInstance poison;
        poison.mId = MobEffectId::Poison;
        poison.mInfinite = true;
        require(victim->addEffect(poison), "the infested cow did not get poisoned");
        const size_t actorsBeforePoison = owner.getActorMap().size();
        for (int attempt = 0; attempt < 512 && owner.getActorMap().size() == actorsBeforePoison; ++attempt) {
            victim->setHealth(victim->getMaxHealth());
            victim->getEffects().tick(25, &owner);
        }
        require(owner.getActorMap().size() > actorsBeforePoison, "poison damage did not trigger infestation");
    }

    void run(const std::filesystem::path &directory) {
        ServerNetworkHandler owner("Drink potion", "", 1);
        const std::filesystem::path properties = directory / "drink.properties";
        std::ofstream(properties) << "difficulty=normal\n";
        owner.setProperties(PropertiesSettings(properties.string()));
        EntityDefinitions::initialize();
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        // the opened world has generated the chunk its random seed spawns in, and an existing chunk wins the insert
        level.dropChunk(0, 0);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        MobActor *witch =
                dynamic_cast<MobActor *>(owner.spawnActor(level, "minecraft:witch", Vector3f(4.5f, 100.0f, 4.5f)));
        require(witch != nullptr, "no witch");

        // swiftness (14), always picked: no filters, a chance of 1
        DrinkPotionGoal::Potion swiftness;
        swiftness.mId = 14;
        swiftness.mChance = 1.0f;
        // the witch's speed_modifier: -0.25 on a movement of 0.25 holds it still while it drinks
        DrinkPotionGoal goal({swiftness}, -0.25f);
        require(witch->getMovementModifierScale() == 1.0f, "the witch was slowed before drinking");
        for (int call = 0; call < 5; ++call)
            require(!goal.canUse(owner, *witch), "the goal tried before its sixth call");
        require(goal.canUse(owner, *witch), "a certain potion was not picked on the sixth call");
        const ItemStack &held = witch->getEquipment().getSlot(MobEquipment::MAINHAND);
        require(!held.isAir() && held.mDefinition->getIdentifier() == "minecraft:potion" && held.mDamage == 14,
                "the witch does not hold the swiftness potion");
        require(witch->getFlags().get(ActorFlag::UsingItem) && goal.canContinueToUse(owner, *witch),
                "the witch is not drinking");
        require(witch->getMovementModifierScale() == 0.0f, "the drinking witch kept moving");

        goal.tick(owner, *witch);
        require(!witch->hasEffect(MobEffectId::Speed), "the potion worked before it was drunk");
        for (int tick = 0; tick < 40 && witch->getFlags().get(ActorFlag::UsingItem); ++tick) {
            ServerTickProbe::advance(owner, 1);
            goal.tick(owner, *witch);
        }
        require(witch->hasEffect(MobEffectId::Speed) && !goal.canContinueToUse(owner, *witch),
                "the drink did not end with its effect");
        goal.stop(owner, *witch);
        require(witch->getEquipment().getSlot(MobEquipment::MAINHAND).isAir(), "the bottle stayed in the hand");
        require(witch->getMovementModifierScale() == 1.0f, "the witch stayed slowed after drinking");

        // a potion whose filters fail is not drunk
        DrinkPotionGoal::Potion never = swiftness;
        never.mFilters = std::shared_ptr<json::Value>(
                json::parse(R"({"test": "is_underwater", "subject": "self", "value": true})"));
        DrinkPotionGoal dry({never});
        bool drank = false;
        for (int call = 0; call < 12; ++call)
            drank = drank || dry.canUse(owner, *witch);
        require(!drank, "a potion was drunk though its filters failed");

        checkPotionCatalog();
        playerPotions(owner, level);
        spawningEffects(owner, level);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-drink-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
        std::cout << "drink potion checks passed\n";
    } catch (const std::exception &error) {
        std::clog << "Drink potion regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
