#include "World/Actor/Mob/Hostile/AbstractSlimeActor.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StartGameTypes.h"

#include <random>

namespace {
    constexpr int32_t ACTOR_DATA_VARIANT = 2;
    constexpr int32_t ACTOR_DATA_SQUISH = 24;
    constexpr const char *LANDING_SOUND = "slime_landing";
    constexpr const char *BIG_SQUISH_SOUND = "squish.big";
    constexpr const char *SMALL_SQUISH_SOUND = "squish.small";
    constexpr const char *TAG_VARIANT = "Variant";
    constexpr int32_t ATTACK_COOLDOWN_TICKS = 10;
    constexpr float ATTACK_RANGE = 0.15f;
    constexpr float PLAYER_HALF_WIDTH = 0.3f;
    constexpr float PLAYER_HEIGHT = 1.8f;
    constexpr int MIN_SPLIT_COUNT = 2;
    constexpr int MAX_SPLIT_COUNT = 4;

    struct SizeEvent {
        const char *mEvent;
        int mSize;
    };

    constexpr SizeEvent SIZE_EVENTS[] = {{"spawn_small", AbstractSlimeActor::SMALL_SIZE},
                                         {"spawn_medium", AbstractSlimeActor::MEDIUM_SIZE},
                                         {"spawn_large", AbstractSlimeActor::LARGE_SIZE}};

    std::mt19937 &slimeRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    bool isValidSize(int variant) {
        return variant == AbstractSlimeActor::SMALL_SIZE || variant == AbstractSlimeActor::MEDIUM_SIZE
               || variant == AbstractSlimeActor::LARGE_SIZE;
    }

    void pushEntry(EntityDataMap &metadata, int32_t id, int32_t value) {
        EntityDataEntry entry;
        entry.mId = id;
        entry.mFormat = EntityDataFormat::Int;
        entry.mIntValue = value;
        metadata.mEntries.push_back(entry);
    }
}

void AbstractSlimeActor::setSizeVariant(int variant) {
    mSizeVariant = isValidSize(variant) ? variant : LARGE_SIZE;
    setNominalSize(getSizeForVariant(mSizeVariant));
    sizeChanged();
}

void AbstractSlimeActor::setSpawnEvent(const std::string &event) {
    HostileActor::setSpawnEvent(event);
    for (const SizeEvent &size: SIZE_EVENTS) {
        if (event == size.mEvent)
            setSizeVariant(size.mSize);
    }
}

std::string AbstractSlimeActor::getFirstEvent() const {
    const json::Value *definition = getDefinition();
    const json::Value *events = definition == nullptr ? nullptr : definition->get("events");
    for (const SizeEvent &size: SIZE_EVENTS) {
        // a pack's own slime may not have them
        if (size.mSize == mSizeVariant && events != nullptr && events->get(size.mEvent) != nullptr)
            return size.mEvent;
    }
    return {};
}

ActorSize AbstractSlimeActor::getSizeForVariant(int variant) {
    const float extent = SIZE_SCALE * (float) (isValidSize(variant) ? variant : LARGE_SIZE);
    return ActorSize{extent, extent};
}

ActorSize AbstractSlimeActor::getSize() const {
    return nominalSizeOr(getSizeForVariant(mSizeVariant));
}

float AbstractSlimeActor::getDefaultMaxHealth() const {
    if (mSizeVariant == LARGE_SIZE)
        return 16.0f;
    if (mSizeVariant == MEDIUM_SIZE)
        return 4.0f;
    return 1.0f;
}

void AbstractSlimeActor::finalizeSpawn() {
    static const int sizes[] = {SMALL_SIZE, MEDIUM_SIZE, LARGE_SIZE};
    setSizeVariant(sizes[std::uniform_int_distribution<int>(0, 2)(slimeRandom())]);
}

void AbstractSlimeActor::kill(ServerNetworkHandler &owner, ServerPlayer *source, int32_t lootingLevel) {
    if (!isDead() && mSizeVariant > SMALL_SIZE)
        _split(owner, owner.getLevelFor(*this));

    HostileActor::kill(owner, source, lootingLevel);
}

void AbstractSlimeActor::_split(ServerNetworkHandler &owner, Level &level) {
    const int childSize = mSizeVariant / 2;
    const int count = std::uniform_int_distribution<int>(MIN_SPLIT_COUNT, MAX_SPLIT_COUNT)(slimeRandom());
    const float offset = (float) mSizeVariant / 4.0f;
    const Vector3f position = getPosition();

    for (int index = 0; index < count; ++index) {
        const float dx = ((float) (index % 2) - 0.5f) * offset;
        const float dz = ((float) (index / 2) - 0.5f) * offset;
        owner.spawnActor(level, getTypeId(), Vector3f(position.x + dx, position.y + 0.5f, position.z + dz),
                         [childSize](ServerActor &actor) {
                             static_cast<AbstractSlimeActor &>(actor).setSizeVariant(childSize);
                         });
    }
}

void AbstractSlimeActor::_setSquish(Squish squish) {
    if (mSquish == squish)
        return;
    mSquish = squish;
    markDataDirty(ACTOR_DATA_SQUISH);
}

void AbstractSlimeActor::_landed(ServerNetworkHandler &owner) {
    _setSquish(Squish::Landed);
    owner.playLevelSound(owner.getLevelFor(*this), LANDING_SOUND, getPosition(), getTypeId());
}

void AbstractSlimeActor::_tookOff(ServerNetworkHandler &owner) {
    _setSquish(Squish::TookOff);
    owner.playLevelSound(owner.getLevelFor(*this), mSizeVariant >= MEDIUM_SIZE ? BIG_SQUISH_SOUND : SMALL_SQUISH_SOUND,
                         getPosition(), getTypeId());
}

void AbstractSlimeActor::tick(ServerNetworkHandler &owner) {
    const bool wasOnGround = isOnGround();
    HostileActor::tick(owner);
    if (isAlive() && isOnGround() != wasOnGround) {
        if (wasOnGround)
            _tookOff(owner);
        else
            _landed(owner);
    }

    if (mAttackCooldown > 0)
        --mAttackCooldown;

    if (isAlive() && mAttackCooldown <= 0 && getContactDamage() > 0.0f)
        _attackTouchingPlayers(owner);
}

void AbstractSlimeActor::_attackTouchingPlayers(ServerNetworkHandler &owner) {
    const Vector3f position = getPosition();
    const float halfWidth = getSize().mWidth / 2.0f + ATTACK_RANGE;
    const float height = getSize().mHeight + ATTACK_RANGE;

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        if (!player.isSpawned() || player.isDead() || !player.sharesLevelWith(*this))
            continue;

        const int32_t gameType = player.getGameType();
        if (gameType == (int32_t) GameType::Creative || gameType == (int32_t) GameType::Spectator)
            continue;

        const Vector3f target = player.getPosition();
        if (target.x + PLAYER_HALF_WIDTH < position.x - halfWidth
            || target.x - PLAYER_HALF_WIDTH > position.x + halfWidth
            || target.z + PLAYER_HALF_WIDTH < position.z - halfWidth
            || target.z - PLAYER_HALF_WIDTH > position.z + halfWidth
            || target.y + PLAYER_HEIGHT < position.y - ATTACK_RANGE || target.y > position.y + height)
            continue;

        owner.hurt(player, getContactDamage(),
                   ActorDamageSource::attack("death.attack.mob", player.getName(), *this, getName(), getPosition()));
        mAttackCooldown = ATTACK_COOLDOWN_TICKS;
    }
}

void AbstractSlimeActor::fillSpawnMetadata(EntityDataMap &metadata) const {
    HostileActor::fillSpawnMetadata(metadata);

    pushEntry(metadata, ACTOR_DATA_VARIANT, (int32_t) mSizeVariant);
}

void AbstractSlimeActor::_appendDirtyData(EntityDataMap &metadata) const {
    HostileActor::_appendDirtyData(metadata);
    if (!_isDataDirty(ACTOR_DATA_SQUISH))
        return;

    EntityDataEntry entry;
    entry.mId = ACTOR_DATA_SQUISH;
    entry.mFormat = EntityDataFormat::Byte;
    entry.mByteValue = (int8_t) mSquish;
    metadata.mEntries.push_back(entry);
}

Tag AbstractSlimeActor::saveNbt() const {
    Tag data = HostileActor::saveNbt();
    data.putInt(TAG_VARIANT, mSizeVariant);
    return data;
}

void AbstractSlimeActor::loadNbt(const Tag &data) {
    HostileActor::loadNbt(data);
    setSizeVariant(data.getInt(TAG_VARIANT, LARGE_SIZE));
}
