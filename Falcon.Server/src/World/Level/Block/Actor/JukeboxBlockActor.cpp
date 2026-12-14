#include "World/Level/Block/Actor/JukeboxBlockActor.h"

#include "Core/Math/VectorMath.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/TextPacket.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Inventory/ItemStackNbt.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <cstdint>
#include <cstring>

namespace {
    const char *const TAG_RECORD_ITEM = "RecordItem";
    const char *const TAG_FINISHED_RECORDING = "FinishedRecording";
    const char *const TAG_TICKS_PLAYING = "TicksPlaying";
    const char *const TAG_PLAYLIST_POSITION = "PlaylistPosition";

    const char *const RECORD_PREFIX = "minecraft:music_disc_";

    // the record item's constructor in the game: comparator signal and length in seconds, per sound event
    const JukeboxBlockActor::Song SONGS[] = {
            {"13", 1, 178.0f},       {"cat", 2, 185.0f},     {"blocks", 3, 345.0f},  {"chirp", 4, 185.0f},
            {"far", 5, 174.0f},      {"mall", 6, 197.0f},    {"mellohi", 7, 96.0f},  {"stal", 8, 150.0f},
            {"strad", 9, 188.0f},    {"ward", 10, 251.0f},   {"11", 11, 71.0f},      {"wait", 12, 238.0f},
            {"pigstep", 13, 149.0f}, {"otherside", 14, 195.0f}, {"5", 15, 178.0f},   {"relic", 14, 218.0f},
            {"creator", 12, 176.0f}, {"creator_music_box", 11, 73.0f}, {"precipice", 13, 299.0f},
            {"tears", 10, 175.0f},   {"lava_chicken", 9, 134.0f}, {"bounce", 8, 234.0f}, {"flurry", 7, 154.0f}};

    constexpr int32_t TICKS_PER_SECOND = 20;
}

const JukeboxBlockActor::Song *JukeboxBlockActor::findSong(const ItemStack &record) {
    if (record.isAir())
        return nullptr;
    const std::string &identifier = record.mDefinition->getIdentifier();
    const size_t prefix = std::strlen(RECORD_PREFIX);
    if (identifier.compare(0, prefix, RECORD_PREFIX) != 0)
        return nullptr;
    for (const Song &song: SONGS) {
        if (identifier.compare(prefix, std::string::npos, song.mDisc) == 0)
            return &song;
    }
    return nullptr;
}

std::string JukeboxBlockActor::soundOf(const Song &song) {
    return std::string("record.") + song.mDisc;
}

TextPacket JukeboxBlockActor::nowPlaying(const Song &song) {
    TextPacket popup;
    popup.mType = TextPacket::Type::JukeboxPopup;
    popup.mNeedsTranslation = true;
    popup.mMessage = "record.nowPlaying";
    popup.mParameters = {std::string("%item.record_") + song.mDisc + ".desc"};
    return popup;
}

Tag JukeboxBlockActor::saveNbt() const {
    Tag data = Tag::ofCompound();
    _putFields(data);
    return data;
}

void JukeboxBlockActor::loadNbt(const Tag &data, const PacketCodecContext &context) {
    mFinishedRecording = true;
    mTicksPlaying = 0;
    mSecondTicks = 0;
    mPending = Pending::None;
    mRecord = ItemStack::air();
    if (const Tag *record = data.get(TAG_RECORD_ITEM))
        mRecord = ItemStackNbt::read(*record, context);
    mPlaylistPosition = -1;
    const Tag *position = data.get(TAG_PLAYLIST_POSITION);
    if (position != nullptr && position->getType() == Tag::Type::Int && position->asInt() >= 0)
        mPlaylistPosition = position->asInt();

    const Tag *ticks = data.get(TAG_TICKS_PLAYING);
    const Tag *finished = data.get(TAG_FINISHED_RECORDING);
    const Song *song = findSong(mRecord);
    if (ticks == nullptr || ticks->getType() != Tag::Type::Long || song == nullptr
        || (finished != nullptr && finished->getType() == Tag::Type::Byte && finished->asByte() != 0))
        return;
    const int64_t played = ticks->asLong();
    // the game resumes it unless its last once-a-second check was already past the song
    const int64_t secondTicks = played % TICKS_PER_SECOND;
    if (played < 0 || played >= INT32_MAX || (float) (played - secondTicks) > song->mSeconds * TICKS_PER_SECOND)
        return;
    mTicksPlaying = (int32_t) played;
    mSecondTicks = (int32_t) secondTicks;
    mFinishedRecording = false;
}

Tag JukeboxBlockActor::getSpawnCompound() const {
    Tag data = BlockActor::getSpawnCompound();
    _putFields(data);
    return data;
}

// the same fields go to the world and to clients; TicksPlaying is a long, the only type the game reads
void JukeboxBlockActor::_putFields(Tag &data) const {
    if (!mRecord.isAir())
        data.put(TAG_RECORD_ITEM, ItemStackNbt::write(mRecord));
    data.putByte(TAG_FINISHED_RECORDING, mFinishedRecording ? 1 : 0);
    if (!mFinishedRecording && findSong(mRecord) != nullptr)
        data.putLong(TAG_TICKS_PLAYING, mTicksPlaying);
    if (mPlaylistPosition >= 0)
        data.putInt(TAG_PLAYLIST_POSITION, mPlaylistPosition);
}

const ItemStack &JukeboxBlockActor::getContainerItem(int slot) const {
    static const ItemStack AIR = ItemStack::air();
    return slot == 0 ? mRecord : AIR;
}

void JukeboxBlockActor::setContainerItem(int slot, ItemStack item) {
    if (slot == 0)
        setRecord(std::move(item), true);
}

bool JukeboxBlockActor::canHoldInSlot(int slot, const ItemStack &item) const {
    return slot == 0 && mRecord.isAir() && findSong(item) != nullptr;
}

bool JukeboxBlockActor::canTakeFromSlot(int slot) const {
    return slot == 0 && mFinishedRecording;
}

void JukeboxBlockActor::setRecord(ItemStack record, bool play) {
    const bool wasPlaying = isPlaying() || mPending == Pending::Stop;
    if (!record.isAir())
        record.mCount = 1;
    mRecord = std::move(record);
    mTicksPlaying = 0;
    mSecondTicks = 0;
    // the game marks it playing at once: a hopper below cannot take it before it has played
    const bool plays = play && findSong(mRecord) != nullptr;
    mFinishedRecording = !plays;
    if (plays)
        mPending = Pending::Play;
    else
        mPending = wasPlaying ? Pending::Stop : Pending::None;
}

void JukeboxBlockActor::play(ServerNetworkHandler &owner) {
    mPending = Pending::None;
    const Song *song = findSong(mRecord);
    if (song == nullptr || mLevel == nullptr) {
        stop(owner);
        return;
    }

    mFinishedRecording = false;
    mTicksPlaying = 0;
    mSecondTicks = 0;
    const BlockState state = mLevel->getBlockState(mPosition.x, mPosition.y, mPosition.z);
    owner.playBlockSound(*mLevel, soundOf(*song), VectorMath::centerOf(mPosition), state.getHash());
    _changed(owner);
}

void JukeboxBlockActor::stop(ServerNetworkHandler &owner) {
    _stopSound(owner);
    _changed(owner);
}

void JukeboxBlockActor::eject(ServerNetworkHandler &owner) {
    _drop(owner);
    stop(owner);
}

int32_t JukeboxBlockActor::getComparatorSignal() const {
    const Song *song = findSong(mRecord);
    return song == nullptr ? 0 : song->mComparatorSignal;
}

bool JukeboxBlockActor::tick(ServerNetworkHandler &owner) {
    if (mLevel == nullptr)
        return true;
    const BlockState *state = mLevel->peekBlockPtr(mPosition.x, mPosition.y, mPosition.z);
    if (state == nullptr)
        return true;
    if (state->mName != BlockNames::JUKEBOX)
        return false;

    // the song counts from the tick after it starts
    if (mPending == Pending::Play) {
        play(owner);
        return true;
    }
    if (mPending == Pending::Stop)
        stop(owner);

    if (!mFinishedRecording) {
        const Song *song = findSong(mRecord);
        if (song != nullptr) {
            ++mTicksPlaying;
            if (++mSecondTicks < TICKS_PER_SECOND)
                return true;
            // the game ends the song at the first once-a-second check past its length
            mSecondTicks = 0;
            if ((float) mTicksPlaying <= song->mSeconds * TICKS_PER_SECOND)
                return true;
        }
        stop(owner);
    }
    _advancePlaylist(owner);
    return true;
}

void JukeboxBlockActor::onBlockAboveChanged() {
    if (mPlaylistPosition >= 0 && _findPlaylistSource() == nullptr)
        mPlaylistPosition = -1;
}

Container *JukeboxBlockActor::_findPlaylistSource() {
    if (mLevel == nullptr)
        return nullptr;
    const Vector3i above(mPosition.x, mPosition.y + 1, mPosition.z);
    const BlockState *state = mLevel->peekBlockPtr(above.x, above.y, above.z);
    if (state == nullptr)
        return nullptr;
    const Block *block = VanillaBlocks::fromState(*state);
    const CustomContentRegistry &packs = CustomContentRegistry::getInstance();
    const CustomBlockDefinition *custom = block == nullptr ? packs.findBlock(state->mName) : nullptr;
    const bool source = block != nullptr ? block->isJukeboxPlaylistSource()
                                         : custom != nullptr && custom->mJukeboxPlaylistSource;
    if (!source)
        return nullptr;
    BlockActor *actor = mLevel->getBlockActors().find(above);
    if (actor == nullptr)
        return nullptr;
    // a double chest is no single container
    const auto *chest = dynamic_cast<const ChestBlockActor *>(actor);
    if (chest != nullptr && chest->isPaired())
        return nullptr;
    return actor->getContainer();
}

// the game's playlist: an empty or finished jukebox swaps its record for the next music disc after the last slot it
// took from, round to the first; with none left it plays its own record again
void JukeboxBlockActor::_advancePlaylist(ServerNetworkHandler &owner) {
    Container *source = _findPlaylistSource();
    if (source == nullptr)
        return;

    const int size = source->getContainerSize();
    // -1 before the first disc: the scan starts at slot 0
    const int last = size > 0 ? mPlaylistPosition % size : 0;
    for (int step = 1; step <= size; ++step) {
        const int slot = (last + step) % size;
        if (findSong(source->getContainerItem(slot)) == nullptr)
            continue;
        ItemStack next = source->getContainerItem(slot);
        source->setContainerItem(slot, mRecord);
        owner.refreshContainerViewers(Vector3i(mPosition.x, mPosition.y + 1, mPosition.z));
        mPlaylistPosition = slot;
        _playFromPlaylist(owner, std::move(next));
        return;
    }

    mPlaylistPosition = -1;
    if (findSong(mRecord) != nullptr)
        _playFromPlaylist(owner, mRecord);
}

void JukeboxBlockActor::_playFromPlaylist(ServerNetworkHandler &owner, ItemStack record) {
    setRecord(std::move(record), true);
    play(owner);
    const Song *song = findSong(mRecord);
    if (song == nullptr || mLevel == nullptr)
        return;
    // the banner goes to the players in the song's range
    const Vector3f center((float) mPosition.x + 0.5f, (float) mPosition.y + 0.5f, (float) mPosition.z + 0.5f);
    BlockActionHandler::broadcastToViewers(owner, *mLevel, center, nowPlaying(*song));
}

void JukeboxBlockActor::onRemoved() {
    ServerNetworkHandler *owner = mLevel == nullptr ? nullptr : mLevel->getOwner();
    if (owner == nullptr)
        return;
    _stopSound(*owner);
    _drop(*owner);
    RedstoneSystem::updateAroundRedstone(*owner, *mLevel, mPosition);
}

void JukeboxBlockActor::_stopSound(ServerNetworkHandler &owner) {
    const bool wasPlaying = isPlaying() || mPending == Pending::Stop;
    mPending = Pending::None;
    mFinishedRecording = true;
    if (mLevel != nullptr && wasPlaying)
        owner.playLevelSound(*mLevel, "record.null", VectorMath::centerOf(mPosition));
}

void JukeboxBlockActor::_changed(ServerNetworkHandler &owner) {
    if (mLevel == nullptr)
        return;
    BlockActionHandler::broadcastBlockActorData(owner, *mLevel, *this);
    RedstoneSystem::updateAroundRedstone(owner, *mLevel, mPosition);
}

void JukeboxBlockActor::_drop(ServerNetworkHandler &owner) {
    if (mRecord.isAir() || mLevel == nullptr)
        return;

    // up, north, south, east, west, down: the first free block takes the record
    static const int SIDES[6][3] = {{0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {-1, 0, 0}, {0, -1, 0}};
    Vector3i target(mPosition.x, mPosition.y + 1, mPosition.z);
    for (const int *side: SIDES) {
        const Vector3i candidate(mPosition.x + side[0], mPosition.y + side[1], mPosition.z + side[2]);
        const BlockState *state = mLevel->peekBlockPtr(candidate.x, candidate.y, candidate.z);
        if (state != nullptr && state->mName == BlockNames::AIR) {
            target = candidate;
            break;
        }
    }

    const ItemStack record = mRecord;
    mRecord = ItemStack::air();
    mTicksPlaying = 0;
    mSecondTicks = 0;
    ItemActorHandler::dropItem(owner, *mLevel, ItemActorHandler::randomPopPosition(target), record,
                               ItemActorHandler::randomDropMotion(), ItemActorHandler::DROP_PICKUP_DELAY);
}
