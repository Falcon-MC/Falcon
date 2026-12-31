#include "World/Actor/ActorAttributes.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
    const int PEACEFUL = 0;
    const int EASY = 1;
    const int NORMAL = 2;
    const int HARD = 3;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::unique_ptr<ServerPlayer> player(float food, float health) {
        const NetworkIdentifier id("hunger", 1);
        auto player = std::make_unique<ServerPlayer>(id, 1);
        player->getAttributes() = ActorAttributes::createPlayerDefaults();
        player->setFood(food);
        player->setSaturation(0.0f);
        player->setHealth(health);
        return player;
    }

    void tick(ServerPlayer &player, int ticks, int difficulty, bool naturalRegeneration = true) {
        for (int index = 0; index < ticks; ++index)
            player.tickHunger(1, difficulty, naturalRegeneration);
    }

    void regeneration() {
        auto fed = player(20.0f, 10.0f);
        tick(*fed, 79, NORMAL);
        require(fed->getHealth() == 10.0f, "healed before 80 ticks");
        tick(*fed, 1, NORMAL);
        require(fed->getHealth() == 11.0f, "no heal at 80 ticks");

        auto offRule = player(20.0f, 10.0f);
        tick(*offRule, 400, NORMAL, false);
        require(offRule->getHealth() == 10.0f, "healed without naturalRegeneration");

        // whole hearts: 19.5 rounds up to the maximum
        auto almost = player(20.0f, 19.5f);
        tick(*almost, 400, NORMAL);
        require(almost->getHealth() == 19.5f, "healed a fraction short of full");
    }

    void timerRestarts() {
        auto fed = player(20.0f, 10.0f);
        tick(*fed, 60, NORMAL);
        fed->setFood(10.0f);
        tick(*fed, 1, NORMAL);
        require(fed->getFoodTickTimer() == 0, "timer kept running below 18 food");

        fed->setFood(20.0f);
        tick(*fed, 79, NORMAL);
        require(fed->getHealth() == 10.0f, "healed sooner than 80 ticks after reaching 18 food");
        tick(*fed, 1, NORMAL);
        require(fed->getHealth() == 11.0f, "no heal 80 ticks after reaching 18 food");
    }

    void starvation() {
        const struct {
            int mDifficulty;
            float mHealth;
            bool mStarves;
        } CASES[] = {{EASY, 11.0f, true},  {EASY, 10.5f, true},  {EASY, 10.0f, false}, {NORMAL, 2.0f, true},
                     {NORMAL, 1.5f, true}, {NORMAL, 1.0f, false}, {HARD, 1.0f, true}};

        for (const auto &entry: CASES) {
            auto starving = player(0.0f, entry.mHealth);
            tick(*starving, 79, entry.mDifficulty);
            require(!starving->consumeStarveDamage(), "starved before 80 ticks");
            tick(*starving, 1, entry.mDifficulty);
            require(starving->consumeStarveDamage() == entry.mStarves,
                    "difficulty " + std::to_string(entry.mDifficulty) + " at " + std::to_string(entry.mHealth)
                            + " health starved wrong");
        }
    }

    void peaceful() {
        auto hungry = player(10.0f, 10.0f);
        tick(*hungry, 10, PEACEFUL);
        require(hungry->getFood() == 11.0f, "peaceful gave no food in 10 ticks");
        tick(*hungry, 10, PEACEFUL);
        require(hungry->getFood() == 12.0f && hungry->getHealth() == 11.0f, "peaceful cadence is not 10 and 20 ticks");

        auto offRule = player(10.0f, 10.0f);
        tick(*offRule, 40, PEACEFUL, false);
        require(offRule->getHealth() == 10.0f && offRule->getFood() == 14.0f,
                "peaceful healed without naturalRegeneration or skipped food");

        auto empty = player(0.0f, 1.0f);
        tick(*empty, 400, PEACEFUL, false);
        require(!empty->consumeStarveDamage(), "starved on peaceful");

        // an effort on peaceful still spends the saturation, never the food
        auto running = player(20.0f, 20.0f);
        running->setSaturation(1.0f);
        running->exhaust(8.0f);
        tick(*running, 2, PEACEFUL);
        require(running->getSaturation() == 0.0f && running->getFood() == 20.0f,
                "peaceful kept the saturation or took food");
    }

    void exhaustion() {
        auto tired = player(20.0f, 20.0f);
        tired->setSaturation(1.0f);
        tired->exhaust(13.0f);
        require(tired->getFood() == 20.0f && tired->getSaturation() == 1.0f, "food was spent before the tick");
        tick(*tired, 1, NORMAL);
        require(tired->getSaturation() == 0.0f && tired->getFood() == 20.0f && tired->getExhaustion() == 9.0f,
                "the first unit was not taken from the saturation");
        tick(*tired, 1, NORMAL);
        require(tired->getFood() == 19.0f && tired->getExhaustion() == 5.0f, "more or less than a unit a tick was spent");
        tick(*tired, 10, NORMAL);
        require(tired->getFood() == 18.0f && tired->getExhaustion() == 1.0f, "a unit was spent under four of exhaustion");
    }

    // 0.005 of exhaustion a tick for each level: the 30 seconds of a husk's hit cost less than a unit
    void hungerEffect() {
        for (const int amplifier: {0, 2}) {
            auto starving = player(20.0f, 20.0f);
            MobEffectInstance effect;
            effect.mId = MobEffectId::Hunger;
            effect.mDuration = 600;
            effect.mAmplifier = amplifier;
            require(starving->addEffect(effect), "the hunger effect was refused");
            for (int ticks = 0; ticks < 100; ++ticks)
                starving->getEffects().tick(1);
            require(std::abs(starving->getExhaustion() - 0.5f * (float) (amplifier + 1)) < 0.001f,
                    "100 ticks of hunger " + std::to_string(amplifier + 1) + " cost "
                            + std::to_string(starving->getExhaustion()) + " of exhaustion");
        }
    }

    // an effort of a unit a tick takes nothing while the effect lasts, and it lasts its whole duration
    void saturationEffect() {
        auto fed = player(5.0f, 20.0f);
        MobEffectInstance effect;
        effect.mId = MobEffectId::Saturation;
        effect.mDuration = 40;
        effect.mAmplifier = 200;
        require(fed->addEffect(effect), "the saturation effect was refused");
        for (int ticks = 0; ticks < 39; ++ticks) {
            fed->exhaust(4.0f);
            tick(*fed, 1, NORMAL);
            fed->getEffects().tick(1);
            require(fed->getFood() == 20.0f && fed->getSaturation() == 20.0f, "the saturation effect let hunger in");
        }
        require(fed->hasEffect(MobEffectId::Saturation), "the saturation effect ended early");
        fed->getEffects().tick(1);
        require(!fed->hasEffect(MobEffectId::Saturation), "the saturation effect outlived its duration");
    }

    void respawn() {
        auto fallen = player(3.0f, 20.0f);
        fallen->exhaust(2.0f);
        fallen->resetHunger();
        require(fallen->getFood() == 20.0f && fallen->getSaturation() == 5.0f && fallen->getExhaustion() == 0.0f,
                "a respawn does not start with 20 food, 5 saturation and no exhaustion");
    }
}

int main() {
    try {
        regeneration();
        timerRestarts();
        starvation();
        peaceful();
        exhaustion();
        hungerEffect();
        saturationEffect();
        respawn();
        std::cout << "hunger checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
    return 0;
}
