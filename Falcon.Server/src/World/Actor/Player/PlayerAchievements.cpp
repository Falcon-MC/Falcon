#include "World/Actor/Player/PlayerAchievements.h"

#include "Core/NBT/Tag.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AwardAchievementPacket.h"
#include "Protocol/Packets/LegacyTelemetryEventPacket.h"
#include "Protocol/Types/ItemStack.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/Mob/Neutral/PufferfishActor.h"
#include "World/Actor/Mob/Passive/CodActor.h"
#include "World/Actor/Mob/Passive/SalmonActor.h"
#include "World/Actor/Mob/Passive/TropicalFishActor.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>
#include <vector>

namespace {
    const char *const ACHIEVEMENTS_TAG = "Achievements";

    // slot by slot: head, torso, legs, feet
    const char *const NETHERITE_ARMOR[PlayerInventory::ARMOR_SIZE] = {
            "minecraft:netherite_helmet", "minecraft:netherite_chestplate", "minecraft:netherite_leggings",
            "minecraft:netherite_boots"};

    const char *const FROGLIGHTS[] = {"minecraft:ochre_froglight", "minecraft:verdant_froglight",
                                      "minecraft:pearlescent_froglight"};

    // the names of the saves
    const char *nameOf(AchievementId id) {
        switch (id) {
            case AchievementId::ReturnToSender:
                return "returnToSender";
            case AchievementId::SniperDuel:
                return "sniperDuel";
            case AchievementId::StayinFrosty:
                return "stayinFrosty";
            case AchievementId::TasteOfYourOwnMedicine:
                return "tasteOfYourOwnMedicine";
            case AchievementId::WhenPigsFly:
                return "whenPigsFly";
            case AchievementId::Inception:
                return "inception";
            case AchievementId::ArtificialSelection:
                return "artificialSelection";
            case AchievementId::SpawnTheWither:
                return "theBeginningQuestion";
            case AchievementId::Beaconator:
                return "theBeaconator";
            case AchievementId::TheEndAgain:
                return "theEndAgain";
            case AchievementId::AlternativeFuel:
                return "alternativeFuel";
            case AchievementId::ImAMarineBiologist:
                return "iAmAMarineBiologist";
            case AchievementId::Moskstraumen:
                return "moskstraumen";
            case AchievementId::Echolocation:
                return "echolocation";
            case AchievementId::WhereHaveYouBeen:
                return "whereHaveYouBeen";
            case AchievementId::TopOfTheWorld:
                return "topOfTheWorld";
            case AchievementId::SoundTheAlarm:
                return "soundTheAlarm";
            case AchievementId::BuyLowSellHigh:
                return "buyLowSellHigh";
            case AchievementId::BeeOurGuest:
                return "beeOurGuest";
            case AchievementId::CoverMeInDebris:
                return "coverMeInDebris";
            case AchievementId::StriderRiddenInLavaInOverworld:
                return "feelsLikeHome";
            case AchievementId::SneakCloseToSculkSensor:
                return "sneak100";
            case AchievementId::ItSpreads:
                return "itSpreads";
            case AchievementId::BirthdaySong:
                return "birthdaySong";
            case AchievementId::WithOurPowersCombined:
                return "withOurPowersCombined";
            case AchievementId::CraftersCraftingCrafters:
                return "craftersCraftingCrafters";
        }
        return "";
    }

    bool isItem(const ItemStack &item, const char *identifier) {
        return !item.isAir() && item.mDefinition != nullptr && item.mDefinition->getIdentifier() == identifier;
    }
}

bool PlayerAchievements::areDisabled(ServerNetworkHandler &owner, const Actor &player) {
    return owner.getProperties().getAllowCheats()
           || owner.getWorldFor(player).getOverworld().hasBeenLoadedInCreative();
}

void PlayerAchievements::award(ServerNetworkHandler &owner, ServerPlayer &player, AchievementId id) {
    PlayerAchievements &achievements = player.getAchievements();
    if (!player.isSpawned() || achievements.has(id) || areDisabled(owner, player))
        return;
    achievements.mEarned.insert(nameOf(id));

    // the newest achievements have a packet of their own: the client takes only those from it
    if (id == AchievementId::CraftersCraftingCrafters) {
        AwardAchievementPacket packet;
        packet.mAchievementId = (int32_t) id;
        owner.sendPacketTo(player.getNetworkIdentifier(), packet);
        return;
    }

    LegacyTelemetryEventPacket packet;
    packet.mUniqueActorId = player.getUniqueId();
    packet.mUsePlayerId = true;
    packet.mEventData.mType = EventDataType::AchievementAwarded;
    packet.mEventData.mAchievementId = (int32_t) id;
    owner.sendPacketTo(player.getNetworkIdentifier(), packet);
}

void PlayerAchievements::awardAround(ServerNetworkHandler &owner, const Level &level, const Vector3f &center,
                                     const Vector3f &reach, AchievementId id) {
    owner.forEachPlayerNear(center, std::max(reach.x, reach.z), [&](ServerPlayer &player) {
        const Vector3f &feet = player.getPosition();
        const float eyes = feet.y + MovementPhysics::PLAYER_EYE_HEIGHT;
        if (player.isIn(level) && std::fabs(feet.x - center.x) <= reach.x && std::fabs(eyes - center.y) <= reach.y
            && std::fabs(feet.z - center.z) <= reach.z)
            award(owner, player, id);
    });
}

void PlayerAchievements::onArmorChanged(ServerNetworkHandler &owner, ServerPlayer &player) {
    const PlayerInventory &inventory = player.getInventory();
    for (int slot = 0; slot < PlayerInventory::ARMOR_SIZE; ++slot) {
        if (!isItem(inventory.getArmor(slot), NETHERITE_ARMOR[slot]))
            return;
    }
    award(owner, player, AchievementId::CoverMeInDebris);
}

void PlayerAchievements::onInventoryChanged(ServerNetworkHandler &owner, ServerPlayer &player) {
    const std::vector<ItemStack> &items = player.getInventory().getContents();
    const bool complete = std::all_of(std::begin(FROGLIGHTS), std::end(FROGLIGHTS), [&items](const char *froglight) {
        return std::any_of(items.begin(), items.end(),
                           [froglight](const ItemStack &item) { return isItem(item, froglight); });
    });
    if (complete)
        award(owner, player, AchievementId::WithOurPowersCombined);
}

void PlayerAchievements::onMobBucketed(ServerNetworkHandler &owner, ServerPlayer &player, const MobActor &mob) {
    // the fish alone: neither the axolotl nor the tadpole
    if (dynamic_cast<const CodActor *>(&mob) != nullptr || dynamic_cast<const SalmonActor *>(&mob) != nullptr
        || dynamic_cast<const PufferfishActor *>(&mob) != nullptr
        || dynamic_cast<const TropicalFishActor *>(&mob) != nullptr)
        award(owner, player, AchievementId::ImAMarineBiologist);
}

bool PlayerAchievements::has(AchievementId id) const {
    return mEarned.count(nameOf(id)) != 0;
}

void PlayerAchievements::save(Tag &player) const {
    if (mEarned.empty())
        return;

    Tag earned = Tag::ofCompound();
    for (const std::string &name: mEarned)
        earned.putByte(name, 1);
    player.put(ACHIEVEMENTS_TAG, std::move(earned));
}

void PlayerAchievements::load(const Tag &player) {
    mEarned.clear();
    const Tag *earned = player.get(ACHIEVEMENTS_TAG);
    if (earned == nullptr || !earned->isCompound())
        return;

    for (const std::string &name: earned->getKeys()) {
        if (earned->getByte(name, 0) != 0)
            mEarned.insert(name);
    }
}
