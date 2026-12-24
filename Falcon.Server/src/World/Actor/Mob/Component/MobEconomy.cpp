#include "World/Actor/Mob/Component/MobEconomy.h"

#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Trade/TradeTableRegistry.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/LevelGen/Random/GameRandom.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/UpdateTradePacket.h"
#include "Protocol/Types/ContainerType.h"
#include "Protocol/Types/EntityDataMap.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

namespace {
    const char *TAG_RICHES = "Riches";
    const char *TAG_OFFERS = "Offers";
    const char *TAG_CONVERTED_FROM_VILLAGER_V1 = "ConvertedFromVillagerV1";
    const char *TAG_TRADE_TABLE_PATH = "TradeTablePath";
    const char *TAG_LOW_TIER_CURED_DISCOUNT = "LowTierCuredDiscount";
    const char *TAG_HIGH_TIER_CURED_DISCOUNT = "HighTierCuredDiscount";
    const char *TAG_NEARBY_CURED_DISCOUNT = "NearbyCuredDiscount";
    const char *TAG_NEARBY_CURED_DISCOUNT_TIME_STAMP = "NearbyCuredDiscountTimeStamp";
    const char *TAG_TRADE_TIER = "TradeTier";
    const char *TAG_TRADE_EXPERIENCE = "TradeExperience";
    const char *TAG_PERSISTING_OFFERS = "persistingOffers";
    const char *TAG_PERSISTING_RICHES = "persistingRiches";
    const char *TAG_GOSSIP = "gossip";
    const char *TAG_HAS_TRADED = "HasTraded";

    // per gossip type, in Gossip order: the value decayed each in-game day and the multiplier on the
    // reputation sum
    constexpr int32_t GOSSIP_DECAY[MobEconomy::GossipCount] = {0, 1, 20, 10, 2};
    constexpr int32_t GOSSIP_MAX[MobEconomy::GossipCount] = {20, 200, 200, 100, 25};
    constexpr int32_t GOSSIP_MULTIPLIER[MobEconomy::GossipCount] = {5, 1, -1, -5, 1};
    // what a sharing villager loses per type when it passes a rumour on
    constexpr int32_t GOSSIP_PENALTY[MobEconomy::GossipCount] = {100, 5, 20, 10, 20};
    constexpr int32_t GOSSIP_SPREAD_TICKS = 20;
    constexpr float GOSSIP_SPREAD_REACH = 2.0f;
    const int32_t GOSSIP_TRADING_GAIN = 2;
    const int32_t DEFAULT_LOW_CURED_DISCOUNT = -25;
    const int32_t DEFAULT_HIGH_CURED_DISCOUNT = -20;
    const int32_t DEFAULT_NEARBY_CURED_DISCOUNT = -20;

    int32_t rangeValue(const json::Value *component, const char *key, size_t index, int32_t fallback) {
        const json::Value *range = component == nullptr ? nullptr : component->get(key);
        if (range == nullptr || !range->isArray() || range->mArray.size() <= index)
            return fallback;
        return range->mArray[index]->integer(fallback);
    }

    // a sum above zero is no discount; under the maximum it stops there
    int32_t addDiscount(int32_t sum, int32_t maximum) {
        return sum > 0 ? 0 : std::max(sum, maximum);
    }

    using Trades = std::vector<std::shared_ptr<const TradeEntry>>;

    const char *EMERALD = "minecraft:emerald";
    const char *SOUND_HAGGLE = "haggle";
    const char *SOUND_HAGGLE_YES = "haggle.yes";
    const char *SOUND_HAGGLE_IDLE = "haggle.idle";
    // a trade pays 3 to 6 experience points, 5 more when it raises the trader's tier
    const int32_t TRADE_EXPERIENCE_BASE = 3;
    const int32_t TRADE_EXPERIENCE_SPREAD = 4;
    const int32_t TIER_UP_EXPERIENCE = 5;
    // ticks out of the trade screen before the new tier rewards the player and heals the trader
    const int32_t TIER_UP_DELAY = 10;
    const int32_t TIER_UP_STANDING = 1;
    const int32_t TIER_UP_REGENERATION_TICKS = 200;
    const int32_t DEFAULT_MAX_LOW_CURED_DISCOUNT = -25;
    const int32_t DEFAULT_MAX_HIGH_CURED_DISCOUNT = -20;

    // a positive discount is none; a negative one stops at the component's maximum
    int32_t clampCureDiscount(int32_t discount, int32_t maximum) {
        return discount > 0 ? 0 : std::max(discount, maximum);
    }

    int32_t maxCuredDiscount(const json::Value *component, size_t index, int32_t fallback) {
        const json::Value *range = component == nullptr ? nullptr : component->get("max_cured_discount");
        if (range == nullptr || !range->isArray() || range->mArray.size() <= index)
            return fallback;
        return range->mArray[index]->integer(fallback);
    }

    std::vector<const TradeItemChoice *> passingChoices(ServerNetworkHandler &owner, const MobActor &mob,
                                                       const TradeItemEntry &entry) {
        std::vector<const TradeItemChoice *> choices;
        for (const TradeItemChoice &choice: entry.mChoices) {
            if (choice.mFilters == nullptr || EntityFilter::test(*choice.mFilters, owner, mob))
                choices.push_back(&choice);
        }
        return choices;
    }

    // the game keeps counts within a stack: the range is clamped first, its maximum stays out of the roll
    bool rollCount(ServerNetworkHandler &owner, const TradeItemChoice &choice, LootDrop &drop) {
        drop.mIdentifier = choice.mIdentifier;
        drop.mData = choice.mData;
        drop.mCount = 1;
        const ItemStack probe = LootItems::toItemStack(owner, drop);
        if (probe.isAir())
            return false;

        const int32_t maxStack = PlayerInventory::getMaxStackSize(probe);
        const int32_t minimum = std::min(choice.mMinCount, maxStack);
        const int32_t maximum = std::min(choice.mMaxCount, maxStack);
        drop.mCount = maximum > minimum ? minimum + GameRandom::nextInt(MobEconomy::random(), maximum - minimum)
                                       : minimum;
        return true;
    }

    int32_t applyFunctions(const TradeItemChoice &choice, LootDrop &drop) {
        const LootContext context(MobEconomy::random());
        int32_t price = 0;
        for (const std::unique_ptr<TradeItemFunction> &function: choice.mFunctions) {
            const int32_t result = function->apply(drop, context);
            if (result > 0)
                price = result;
        }
        return price;
    }

    const TradeItemChoice *pick(const std::vector<const TradeItemChoice *> &choices) {
        return choices[(size_t) GameRandom::nextInt(MobEconomy::random(), (int32_t) choices.size())];
    }

    bool rollOffer(ServerNetworkHandler &owner, const MobActor &mob, const TradeEntry &trade, int32_t tier,
                   MerchantOffer &offer) {
        const std::vector<const TradeItemChoice *> wantsA = passingChoices(owner, mob, trade.mWants[0]);
        const std::vector<const TradeItemChoice *> gives = passingChoices(owner, mob, trade.mGives[0]);
        if (wantsA.empty() || gives.empty())
            return false;
        const std::vector<const TradeItemChoice *> wantsB =
                trade.mWants.size() >= 2 ? passingChoices(owner, mob, trade.mWants[1])
                                         : std::vector<const TradeItemChoice *>();

        const TradeItemChoice &choiceA = *pick(wantsA);
        LootDrop buyA;
        if (!rollCount(owner, choiceA, buyA))
            return false;

        const TradeItemChoice *choiceB = wantsB.empty() ? nullptr : pick(wantsB);
        LootDrop buyB;
        if (choiceB != nullptr && !rollCount(owner, *choiceB, buyB))
            choiceB = nullptr;

        const TradeItemChoice &choiceSell = *pick(gives);
        LootDrop sell;
        if (!rollCount(owner, choiceSell, sell))
            return false;

        applyFunctions(choiceA, buyA);
        if (choiceB != nullptr)
            applyFunctions(*choiceB, buyB);
        const int32_t price = applyFunctions(choiceSell, sell);

        offer.mBuyA = LootItems::toItemStack(owner, buyA);
        offer.mBuyB = choiceB == nullptr ? ItemStack::air() : LootItems::toItemStack(owner, buyB);
        offer.mSell = LootItems::toItemStack(owner, sell);
        if (offer.mBuyA.isAir() || offer.mSell.isAir())
            return false;

        // an enchanted book sets its own price
        if (price > 0)
            offer.mBuyA.mCount = std::min(price, PlayerInventory::getMaxStackSize(offer.mBuyA));

        offer.mTier = tier;
        offer.mMaxUses = trade.mMaxUses;
        offer.mTraderExp = trade.mTraderExp;
        offer.mRewardExp = trade.mRewardExp;
        offer.mPriceMultiplierA = choiceA.mPriceMultiplier;
        offer.mPriceMultiplierB = choiceB == nullptr ? 0.0f : choiceB->mPriceMultiplier;
        offer.mBuyCountA = offer.mBuyA.mCount;
        offer.mBuyCountB = offer.mBuyB.isAir() ? 0 : offer.mBuyB.mCount;
        offer.mNetId = MerchantOffers::nextNetId();
        return true;
    }

    // weighted draws without replacement into the front, then those are shuffled
    void selectTrades(Trades &trades, int32_t count) {
        std::mt19937 &random = MobEconomy::random();
        int32_t totalWeight = 0;
        for (const std::shared_ptr<const TradeEntry> &trade: trades)
            totalWeight += trade->mWeight;

        for (int32_t slot = 0; slot < count; ++slot) {
            int32_t roll = GameRandom::nextInt(random, totalWeight);
            for (size_t index = (size_t) slot; index < trades.size(); ++index) {
                roll -= trades[index]->mWeight;
                if (roll >= 0)
                    continue;
                totalWeight -= trades[index]->mWeight;
                std::swap(trades[(size_t) slot], trades[index]);
                break;
            }
        }

        for (int32_t index = 1; index < count; ++index) {
            const int32_t other = GameRandom::nextInt(random, index + 1);
            if (other != index)
                std::swap(trades[(size_t) index], trades[(size_t) other]);
        }
    }
}

bool MobEconomy::isTrader(const MobActor &mob) {
    return mob.getComponent(COMPONENT) != nullptr;
}

std::mt19937 &MobEconomy::random() {
    static std::mt19937 generator(std::random_device{}());
    return generator;
}

MerchantOffers *MobEconomy::getOffers(ServerNetworkHandler &owner, MobActor &mob) {
    if (mHasSavedOffers) {
        mOffers = std::make_unique<MerchantOffers>(MerchantOffers::load(mSavedOffers, owner.getCodecContext()));
        mSavedOffers = Tag();
        mHasSavedOffers = false;
        if (mResupplyPending)
            resupply();
    }

    const json::Value *component = mob.getComponent(COMPONENT);
    const json::Value *table = component == nullptr ? nullptr : component->get("table");
    const std::string path = table == nullptr ? std::string() : table->string();
    if (path.empty())
        return mOffers.get();

    if (mOffers != nullptr && (mTablePath == path || mTablePath.empty())) {
        mTablePath = path;
        // the cap is not saved: a loaded trader reads it back from its table
        const TradeTable *loaded = TradeTableRegistry::getInstance().get(path);
        if (loaded != nullptr && !loaded->getTiers().empty())
            mMaxTier = (int32_t) loaded->getTiers().size() - 1;
        return mOffers.get();
    }

    _generate(owner, mob, path);
    return mOffers.get();
}

void MobEconomy::_generate(ServerNetworkHandler &owner, MobActor &mob, const std::string &path) {
    const TradeTable *table = TradeTableRegistry::getInstance().get(path);
    if (table == nullptr)
        return;

    auto offers = std::make_unique<MerchantOffers>();
    const std::vector<TradeTier> &tiers = table->getTiers();
    mMaxTier = tiers.empty() ? 0 : (int32_t) tiers.size() - 1;
    mTier = std::min(mTier, mMaxTier);

    // every tier at once: the screen shows the locked ones
    for (size_t tierIndex = 0; tierIndex < tiers.size(); ++tierIndex) {
        const TradeTier &tier = tiers[tierIndex];
        offers->mTierExpRequirements.push_back(tier.mTotalExpRequired);

        for (const TradeGroup &group: tier.mGroups) {
            Trades trades = group.mTrades;
            int32_t count = group.mNumToSelect;
            if (count <= 0)
                count = (int32_t) trades.size();
            else if ((int32_t) trades.size() > count)
                selectTrades(trades, count);

            // a trade whose items all fail their filters gives its place to the next one
            int32_t produced = 0;
            for (const std::shared_ptr<const TradeEntry> &trade: trades) {
                if (produced >= count)
                    break;
                MerchantOffer offer;
                if (!rollOffer(owner, mob, *trade, (int32_t) tierIndex, offer))
                    continue;
                offers->mOffers.push_back(std::move(offer));
                ++produced;
            }
        }
    }

    mOffers = std::move(offers);
    mTablePath = path;
}

void MobEconomy::resupply() {
    if (mHasSavedOffers) {
        mResupplyPending = true;
        return;
    }
    mResupplyPending = false;
    if (mOffers == nullptr)
        return;
    for (MerchantOffer &offer: mOffers->mOffers)
        offer.resupply();
}

void MobEconomy::syncTier() {
    const int32_t capped = std::min(mTier, mMaxTier);
    const std::vector<int32_t> *requirements = mOffers == nullptr ? nullptr : &mOffers->mTierExpRequirements;
    const int32_t required = requirements != nullptr && capped >= 0 && (size_t) capped < requirements->size()
                                     ? (*requirements)[(size_t) capped]
                                     : 0;
    if (mExperience < required) {
        mTier = capped;
        mExperience = required;
        return;
    }
    mTier = mOffers == nullptr ? 0 : mOffers->tierForExperience(mExperience);
}

bool MobEconomy::canTradeWith(ServerNetworkHandler &owner, const MobActor &mob, const ServerPlayer &player) const {
    return mTradingPlayer == NO_PLAYER || mTradingPlayer == player.getUniqueId() || !_isTrading(owner, mob);
}

// the player must still be here with this trader's screen open
bool MobEconomy::_isTrading(ServerNetworkHandler &owner, const MobActor &mob) const {
    if (mTradingPlayer == NO_PLAYER)
        return false;
    for (auto &entry: owner.getPlayers()) {
        const ServerPlayer &player = entry.second;
        if (player.getUniqueId() == mTradingPlayer)
            return player.isSpawned() && player.getInventoryManager().getTradeActorId() == mob.getUniqueId();
    }
    return false;
}

bool MobEconomy::startTrading(ServerNetworkHandler &owner, MobActor &mob, ServerPlayer &player,
                              UpdateTradePacket &packet) {
    MerchantOffers *offers = getOffers(owner, mob);
    if (offers == nullptr)
        return false;

    const json::Value *component = mob.getComponent(COMPONENT);
    const int32_t lowCure = clampCureDiscount(
            mLowTierCuredDiscount, maxCuredDiscount(component, 0, DEFAULT_MAX_LOW_CURED_DISCOUNT));
    const int32_t highCure = clampCureDiscount(
            mHighTierCuredDiscount, maxCuredDiscount(component, 1, DEFAULT_MAX_HIGH_CURED_DISCOUNT));
    const MobEffectInstance *hero = player.getEffect(MobEffectId::VillageHero);
    const int32_t playerReputation = reputation(player.getUniqueId());
    for (MerchantOffer &offer: offers->mOffers)
        offer.updatePrice(lowCure, highCure, hero != nullptr, hero == nullptr ? 0 : hero->mAmplifier,
                          -(int32_t) (offer.mPriceMultiplierA * (float) playerReputation));
    syncTier();

    mTradingPlayer = player.getUniqueId();
    _syncMetadata(owner, mob);

    const json::Value *name = component == nullptr ? nullptr : component->get("display_name");
    const json::Value *newScreen = component == nullptr ? nullptr : component->get("new_screen");
    packet.mContainerType = (int8_t) containerTypeToId(ContainerType::Trade);
    packet.mSize = 0;
    packet.mTradeTier = mTier;
    packet.mTraderUniqueActorId = mob.getUniqueId();
    packet.mPlayerUniqueActorId = player.getUniqueId();
    packet.mDisplayName = name == nullptr ? std::string() : name->string();
    packet.mNewTradingUi = newScreen != nullptr && newScreen->boolean(false);
    packet.mUsingEconomyTrade = true;
    packet.mOffers = offers->save(true);

    owner.playLevelSound(owner.getLevelFor(mob), SOUND_HAGGLE, mob.getPosition(), mob.getIdentifier());
    return true;
}

void MobEconomy::stopTrading(ServerNetworkHandler &owner, MobActor &mob) {
    if (mTradingPlayer == NO_PLAYER)
        return;
    mTradingPlayer = NO_PLAYER;
    _syncMetadata(owner, mob);
}

ServerPlayer *MobEconomy::findTradingPlayer(ServerNetworkHandler &owner) const {
    if (mTradingPlayer == NO_PLAYER)
        return nullptr;
    for (auto &entry: owner.getPlayers()) {
        if (entry.second.getUniqueId() == mTradingPlayer)
            return entry.second.isSpawned() ? &entry.second : nullptr;
    }
    return nullptr;
}

void MobEconomy::onTrade(ServerNetworkHandler &owner, MobActor &mob, int32_t offerIndex, int32_t crafts) {
    if (mOffers == nullptr || offerIndex < 0 || (size_t) offerIndex >= mOffers->mOffers.size() || crafts <= 0)
        return;

    MerchantOffer &offer = mOffers->mOffers[(size_t) offerIndex];
    offer.mUses += crafts;
    mHasTraded = true;
    if (mTradingPlayer != NO_PLAYER)
        addGossip(mTradingPlayer, Trading, GOSSIP_TRADING_GAIN);

    Level &level = owner.getLevelFor(mob);
    const bool withPlayer = _isTrading(owner, mob);
    owner.playLevelSound(level, withPlayer ? SOUND_HAGGLE_YES : SOUND_HAGGLE_IDLE, mob.getPosition(),
                         mob.getIdentifier());

    int32_t experience = 0;
    for (int32_t trade = 0; trade < crafts; ++trade)
        experience += GameRandom::nextInt(random(), TRADE_EXPERIENCE_SPREAD) + TRADE_EXPERIENCE_BASE;

    // the trader learns only below its top tier
    if (mTier < mMaxTier) {
        mExperience += crafts * offer.mTraderExp;
        const int32_t tier = mOffers->tierForExperience(mExperience);
        if (mTier < tier) {
            experience += TIER_UP_EXPERIENCE;
            mTierUpCountdown = TIER_UP_DELAY;
            mTierUpPlayer = mTradingPlayer;
        }
        mTier = tier;
        _syncMetadata(owner, mob);
    }

    // only emeralds count as riches: the first wanted item, as many as were paid
    if (!offer.mBuyA.isAir() && offer.mBuyA.mDefinition->getIdentifier() == EMERALD)
        mRiches += offer.mBuyA.mCount * crafts;

    if (offer.mRewardExp)
        owner.spawnExperienceOrbs(level, mob.getPosition(), experience);
}

void MobEconomy::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (--mGossipSpreadCountdown <= 0) {
        mGossipSpreadCountdown = GOSSIP_SPREAD_TICKS;
        if (!mGossip.empty()) {
            // the game shares with whoever stands within two blocks on the horizontal axes
            owner.forEachActorNear(mob.getPosition(), GOSSIP_SPREAD_REACH * std::sqrt(2.0f), [&](ServerActor &actor) {
                MobActor *villager = dynamic_cast<MobActor *>(&actor);
                if (villager == nullptr || villager == &mob || !MobEconomy::isTrader(*villager)
                    || !villager->sharesLevelWith(mob))
                    return;
                const Vector3f &position = villager->getPosition();
                const Vector3f &centre = mob.getPosition();
                if (std::fabs(position.x - centre.x) > GOSSIP_SPREAD_REACH
                    || std::fabs(position.z - centre.z) > GOSSIP_SPREAD_REACH)
                    return;
                villager->getEconomy().spreadGossipTo(*this);
            });
        }
    }
    if (--mGossipDecayCountdown <= 0) {
        mGossipDecayCountdown = GOSSIP_DECAY_TICKS;
        decayGossip();
    }
    if (mTierUpCountdown <= 0 || _isTrading(owner, mob) || --mTierUpCountdown != 0)
        return;

    const std::shared_ptr<Village> village = mob.getDweller().getVillage();
    if (village != nullptr && mTierUpPlayer != NO_PLAYER)
        village->changeStanding(mTierUpPlayer, TIER_UP_STANDING);
    mTierUpPlayer = NO_PLAYER;
    owner.addEffect(mob, MobEffectId::Regeneration, 0, TIER_UP_REGENERATION_TICKS);
}

void MobEconomy::addGossip(int64_t player, Gossip type, int32_t value) {
    PlayerGossip &gossip = mGossip[player];
    gossip.values[type] = std::min(gossip.values[type] + value, GOSSIP_MAX[type]);
}

void MobEconomy::inheritGossip(const MobEconomy &from) {
    mGossip = from.mGossip;
    mGossipDecayCountdown = from.mGossipDecayCountdown;
}

void MobEconomy::spreadGossipTo(MobEconomy &other) const {
    for (const auto &[player, values]: mGossip) {
        PlayerGossip &target = other.mGossip[player];
        for (int32_t type = 0; type < GossipCount; ++type)
            target.values[type] = std::max(target.values[type], values.values[type] - GOSSIP_PENALTY[type]);
    }
}

int32_t MobEconomy::reputation(int64_t player) const {
    const auto existing = mGossip.find(player);
    if (existing == mGossip.end())
        return 0;
    int32_t total = 0;
    for (int32_t type = 0; type < GossipCount; ++type)
        total += existing->second.values[type] * GOSSIP_MULTIPLIER[type];
    return total;
}

// the game ties a profession to its job site block; the trade table's file name carries the same name
// ("economy_trades/farmer_trades.json"), with a few spellings that differ
std::string MobEconomy::professionFromTable() const {
    if (mTablePath.empty())
        return std::string();

    size_t slash = mTablePath.find_last_of('/');
    std::string file = slash == std::string::npos ? mTablePath : mTablePath.substr(slash + 1);
    const std::string suffix = "_trades.json";
    if (file.size() <= suffix.size() || file.compare(file.size() - suffix.size(), suffix.size(), suffix) != 0)
        return std::string();
    file.resize(file.size() - suffix.size());

    static const std::unordered_map<std::string, std::string> renames = {
            {"leather_worker", "leatherworker"}, {"stone_mason", "mason"},
            {"tool_smith", "toolsmith"},         {"weapon_smith", "weaponsmith"},
            // the game misspells the shepherd's job site
            {"shepherd", "sheperd"},
    };
    const auto renamed = renames.find(file);
    return renamed != renames.end() ? renamed->second : file;
}

void MobEconomy::decayGossip() {    for (auto it = mGossip.begin(); it != mGossip.end();) {
        PlayerGossip &gossip = it->second;
        for (int32_t type = 0; type < GossipCount; ++type)
            gossip.values[type] = std::max(0, gossip.values[type] - GOSSIP_DECAY[type]);
        bool empty = true;
        for (const int32_t value: gossip.values)
            empty = empty && value == 0;
        it = empty ? mGossip.erase(it) : std::next(it);
    }
}

void MobEconomy::_syncMetadata(ServerNetworkHandler &owner, MobActor &mob) const {
    EntityDataMap metadata;
    appendMetadata(metadata);
    owner.sendActorMetadata(mob, metadata);
}

void MobEconomy::inheritLevel(const MobEconomy &from) {
    mTier = from.mTier;
    mMaxTier = from.mMaxTier;
    mExperience = from.mExperience;
    mLowTierCuredDiscount = from.mLowTierCuredDiscount;
    mHighTierCuredDiscount = from.mHighTierCuredDiscount;
    mNearbyCuredDiscount = from.mNearbyCuredDiscount;
    mNearbyCuredDiscountTimeStamp = from.mNearbyCuredDiscountTimeStamp;
}

void MobEconomy::_setSavedOffers(const Tag &offers) {
    mOffers.reset();
    mSavedOffers = offers;
    mHasSavedOffers = true;
}

void MobEconomy::inheritOffers(ServerNetworkHandler &owner, MobActor &mob, MobEconomy &from, MobActor &fromMob) {
    Tag offers;
    int32_t riches = 0;
    if (from.mHasPersistingOffers) {
        offers = from.mPersistingOffers;
        riches = from.mPersistingRiches;
        from.mPersistingOffers = Tag();
        from.mHasPersistingOffers = false;
        from.mPersistingRiches = 0;
    } else {
        const json::Value *component = fromMob.getComponent(COMPONENT);
        const json::Value *persist = component == nullptr ? nullptr : component->get("persist_trades");
        if (persist == nullptr || !persist->boolean(false))
            return;
        const MerchantOffers *rolled = from.getOffers(owner, fromMob);
        if (rolled == nullptr)
            return;
        offers = rolled->save(false);
        riches = from.mRiches;
    }

    if (isTrader(mob)) {
        _setSavedOffers(offers);
        mRiches = riches;
        return;
    }
    mPersistingOffers = std::move(offers);
    mHasPersistingOffers = true;
    mPersistingRiches = riches;
}

void MobEconomy::applyCure(const MobActor &mob) {
    const json::Value *component = mob.getComponent(COMPONENT);
    mLowTierCuredDiscount = addDiscount(mLowTierCuredDiscount + rangeValue(component, "cured_discount", 0, DEFAULT_LOW_CURED_DISCOUNT),
                                        rangeValue(component, "max_cured_discount", 0, DEFAULT_LOW_CURED_DISCOUNT));
    mHighTierCuredDiscount =
            addDiscount(mHighTierCuredDiscount + rangeValue(component, "cured_discount", 1, DEFAULT_HIGH_CURED_DISCOUNT),
                        rangeValue(component, "max_cured_discount", 1, DEFAULT_HIGH_CURED_DISCOUNT));
}

void MobEconomy::applyNearbyCure(const MobActor &mob) {
    const json::Value *component = mob.getComponent(COMPONENT);
    const json::Value *nearby = component == nullptr ? nullptr : component->get("nearby_cured_discount");
    const int32_t step = nearby == nullptr ? DEFAULT_NEARBY_CURED_DISCOUNT : nearby->integer(DEFAULT_NEARBY_CURED_DISCOUNT);
    // the game adds the step to the cure discount, not to what the villager had
    mLowTierCuredDiscount = addDiscount(step + rangeValue(component, "cured_discount", 0, DEFAULT_LOW_CURED_DISCOUNT),
                                        rangeValue(component, "max_cured_discount", 0, DEFAULT_LOW_CURED_DISCOUNT));
}

void MobEconomy::appendMetadata(EntityDataMap &metadata) const {
    const auto pushInt = [&metadata](int32_t id, int32_t value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Int;
        entry.mIntValue = value;
        metadata.mEntries.push_back(entry);
    };

    // the game's invalid actor id when nobody trades
    EntityDataEntry target;
    target.mId = TRADE_TARGET_DATA_ID;
    target.mFormat = EntityDataFormat::Long;
    target.mLongValue = mTradingPlayer;
    metadata.mEntries.push_back(target);

    pushInt(TRADE_TIER_DATA_ID, mTier);
    pushInt(MAX_TRADE_TIER_DATA_ID, mMaxTier);
    pushInt(TRADE_EXPERIENCE_DATA_ID, mExperience);
    pushInt(LOW_TIER_CURED_DISCOUNT_DATA_ID, mLowTierCuredDiscount);
    pushInt(HIGH_TIER_CURED_DISCOUNT_DATA_ID, mHighTierCuredDiscount);
    pushInt(NEARBY_CURED_DISCOUNT_DATA_ID, mNearbyCuredDiscount);
    pushInt(NEARBY_CURED_DISCOUNT_TIME_STAMP_DATA_ID, mNearbyCuredDiscountTimeStamp);
}

void MobEconomy::saveNbt(Tag &data) const {
    data.putInt(TAG_RICHES, mRiches);
    if (mOffers != nullptr)
        data.put(TAG_OFFERS, mOffers->save(false));
    else if (mHasSavedOffers)
        data.put(TAG_OFFERS, mSavedOffers);
    if (mConvertedFromVillagerV1)
        data.putBool(TAG_CONVERTED_FROM_VILLAGER_V1, true);
    if (!mTablePath.empty())
        data.putString(TAG_TRADE_TABLE_PATH, mTablePath);
    data.putInt(TAG_LOW_TIER_CURED_DISCOUNT, mLowTierCuredDiscount);
    data.putInt(TAG_HIGH_TIER_CURED_DISCOUNT, mHighTierCuredDiscount);
    data.putInt(TAG_NEARBY_CURED_DISCOUNT, mNearbyCuredDiscount);
    data.putInt(TAG_NEARBY_CURED_DISCOUNT_TIME_STAMP, mNearbyCuredDiscountTimeStamp);
    data.putInt(TAG_TRADE_TIER, mTier);
    data.putInt(TAG_TRADE_EXPERIENCE, mExperience);
    data.putBool(TAG_HAS_TRADED, mHasTraded);
    if (!mGossip.empty()) {
        Tag gossip = Tag::ofCompound();
        for (const auto &entry: mGossip) {
            Tag values = Tag::ofList(Tag::Type::Int);
            for (const int32_t value: entry.second.values)
                values.addToList(Tag::ofInt(value));
            gossip.put(std::to_string(entry.first), std::move(values));
        }
        data.put(TAG_GOSSIP, std::move(gossip));
    }
}

void MobEconomy::savePersistingNbt(Tag &data, bool trader) const {
    // the tier survives a zombie villager's save; a trader already wrote it
    if (!trader && (mTier != 0 || mExperience != 0)) {
        data.putInt(TAG_TRADE_TIER, mTier);
        data.putInt(TAG_TRADE_EXPERIENCE, mExperience);
    }
    if (!mHasPersistingOffers)
        return;
    data.put(TAG_PERSISTING_OFFERS, mPersistingOffers);
    data.putInt(TAG_PERSISTING_RICHES, mPersistingRiches);
}

void MobEconomy::loadNbt(const Tag &data) {
    mRiches = data.getInt(TAG_RICHES, 0);
    const Tag *offers = data.get(TAG_OFFERS);
    mHasSavedOffers = offers != nullptr && offers->isCompound();
    mSavedOffers = mHasSavedOffers ? *offers : Tag();
    mOffers.reset();
    mConvertedFromVillagerV1 = data.getByte(TAG_CONVERTED_FROM_VILLAGER_V1, 0) != 0;
    mTablePath = data.getString(TAG_TRADE_TABLE_PATH, std::string());
    mLowTierCuredDiscount = data.getInt(TAG_LOW_TIER_CURED_DISCOUNT, 0);
    mHighTierCuredDiscount = data.getInt(TAG_HIGH_TIER_CURED_DISCOUNT, 0);
    mNearbyCuredDiscount = data.getInt(TAG_NEARBY_CURED_DISCOUNT, 0);
    mNearbyCuredDiscountTimeStamp = data.getInt(TAG_NEARBY_CURED_DISCOUNT_TIME_STAMP, 0);
    mTier = data.getInt(TAG_TRADE_TIER, 0);
    mExperience = data.getInt(TAG_TRADE_EXPERIENCE, 0);
    mHasTraded = data.getBool(TAG_HAS_TRADED, false);
    mGossip.clear();
    mGossipDecayCountdown = GOSSIP_DECAY_TICKS;
    const Tag *gossip = data.get(TAG_GOSSIP);
    if (gossip != nullptr && gossip->isCompound()) {
        const std::vector<std::string> &keys = gossip->getKeys();
        const std::vector<Tag> &values = gossip->getValues();
        for (size_t index = 0; index < keys.size() && index < values.size(); ++index) {
            if (!values[index].isList() || values[index].getListType() != Tag::Type::Int)
                continue;
            PlayerGossip &player = mGossip[std::strtoll(keys[index].c_str(), nullptr, 10)];
            const std::vector<Tag> &list = values[index].getList();
            for (int32_t type = 0; type < GossipCount && (size_t) type < list.size(); ++type)
                player.values[type] = list[(size_t) type].asInt();
        }
    }
    // both or neither, like the game reads them
    const Tag *persisting = data.get(TAG_PERSISTING_OFFERS);
    mHasPersistingOffers = persisting != nullptr && persisting->isCompound()
                           && data.contains(TAG_PERSISTING_RICHES, Tag::Type::Int);
    mPersistingOffers = mHasPersistingOffers ? *persisting : Tag();
    mPersistingRiches = mHasPersistingOffers ? data.getInt(TAG_PERSISTING_RICHES, 0) : 0;
}
