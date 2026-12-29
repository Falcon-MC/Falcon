#include "Server/Commands/CloneCommand.h"

#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "Server/Commands/CommandEnums.h"
#include "World/Level/Block/Actor/BlockActor.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/Systems/LiquidPhysicsSystem.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>

namespace {
    const std::vector<std::string> MASK_MODES = {"replace", "masked"};
    const std::vector<std::string> CLONE_MODES = {"normal", "force", "move"};
    const char *const FILTERED = "filtered";
    // the game allows as many blocks as the dimension is high, times 2048
    const int32_t BLOCKS_PER_HEIGHT = 2048;

    struct Copied {
        Vector3i mTarget;
        BlockState mBlock;
        BlockState mExtra;
    };

    bool chunksResident(Level &level, const Vector3i &low, const Vector3i &high) {
        if (low.y < level.getMinY() || high.y > level.getMaxY())
            return false;
        for (int32_t chunkX = low.x >> 4; chunkX <= high.x >> 4; ++chunkX) {
            for (int32_t chunkZ = low.z >> 4; chunkZ <= high.z >> 4; ++chunkZ) {
                if (!level.isChunkResident(chunkX, chunkZ))
                    return false;
            }
        }
        return true;
    }

    bool isAir(const BlockState &state) {
        return state.mName == BlockNames::AIR;
    }

    CommandParamData position(const char *name) {
        return Command::makeTypedParameter(name, CommandParamType::BlockPosition);
    }

    bool isBlockStatesToken(const std::string &token) {
        return token.size() >= 2 && token.front() == '[' && token.back() == ']';
    }

    std::string trimAndUnquote(std::string value) {
        const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
        value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
        value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        return value;
    }

    bool tagsEqual(const Tag &left, const Tag &right) {
        if (left.getType() != right.getType())
            return false;
        switch (left.getType()) {
            case Tag::Type::Byte:
                return left.asByte() == right.asByte();
            case Tag::Type::Int:
                return left.asInt() == right.asInt();
            case Tag::Type::String:
                return left.asString() == right.asString();
            default:
                return false;
        }
    }

    bool isValidStateValue(const std::string &blockName, const std::string &key, const Tag &value) {
        const std::vector<Tag> *permutations = BlockPaletteRegistry::getInstance().getPermutations(blockName);
        if (permutations != nullptr) {
            for (const Tag &candidate: *permutations) {
                const Tag *field = candidate.get(key);
                if (field != nullptr && tagsEqual(*field, value))
                    return true;
            }
            return false;
        }
        const CustomBlockDefinition *custom = CustomContentRegistry::getInstance().findBlock(blockName);
        if (custom != nullptr) {
            for (const Tag &candidate: CustomContentRegistry::permutationsOf(*custom)) {
                const Tag *field = candidate.get(key);
                if (field != nullptr && tagsEqual(*field, value))
                    return true;
            }
            return false;
        }
        return true;
    }

    bool parseBlockStates(const std::string &token, const BlockState &block, Tag &specified) {
        if (!isBlockStatesToken(token))
            return false;

        const std::string body = token.substr(1, token.size() - 2);
        if (body.find_first_not_of(" \t\r\n") == std::string::npos)
            return true;

        size_t pos = 0;
        while (pos < body.size()) {
            const size_t comma = body.find(',', pos);
            const std::string entry = comma == std::string::npos ? body.substr(pos) : body.substr(pos, comma - pos);
            const size_t eq = entry.find('=');
            if (eq == std::string::npos)
                return false;

            const std::string key = trimAndUnquote(entry.substr(0, eq));
            const std::string rawValue = trimAndUnquote(entry.substr(eq + 1));
            const Tag *existing = block.mStates.get(key);
            if (key.empty() || existing == nullptr)
                return false;

            Tag parsed;
            switch (existing->getType()) {
                case Tag::Type::Byte:
                    if (rawValue == "true" || rawValue == "1")
                        parsed = Tag::ofByte(1);
                    else if (rawValue == "false" || rawValue == "0")
                        parsed = Tag::ofByte(0);
                    else
                        return false;
                    break;
                case Tag::Type::Int: {
                    char *end = nullptr;
                    const long number = std::strtol(rawValue.c_str(), &end, 10);
                    if (end == rawValue.c_str() || *end != '\0')
                        return false;
                    parsed = Tag::ofInt((int32_t) number);
                    break;
                }
                case Tag::Type::String:
                    parsed = Tag::ofString(rawValue);
                    break;
                default:
                    return false;
            }

            if (!isValidStateValue(block.mName, key, parsed))
                return false;

            specified.put(key, parsed);

            if (comma == std::string::npos)
                break;
            pos = comma + 1;
        }
        return true;
    }

    bool matchesStates(const BlockState &actual, const Tag &expected) {
        for (size_t index = 0; index < expected.getKeys().size(); ++index) {
            const Tag *field = actual.mStates.get(expected.getKeys()[index]);
            if (field == nullptr || !tagsEqual(*field, expected.getValues()[index]))
                return false;
        }
        return true;
    }
}

CloneCommand::CloneCommand(ServerNetworkHandler &handler)
        : Command("clone", "commands.clone.description",
                  "/clone <begin: x y z> <end: x y z> <destination: x y z> [maskMode: MaskMode] "
                  "[cloneMode: CloneMode]"),
          mHandler(handler) {}

std::vector<CommandOverloadData> CloneCommand::getOverloads() const {
    CommandOverloadData plain;
    plain.mParameters = {position("begin"), position("end"), position("destination"),
                         makeEnumParameter("maskMode", "MaskMode", MASK_MODES, true),
                         makeEnumParameter("cloneMode", "CloneMode", CLONE_MODES, true)};

    CommandOverloadData byData;
    byData.mParameters = {position("begin"),
                          position("end"),
                          position("destination"),
                          makeEnumParameter("maskMode", "MaskModeFiltered", {FILTERED}),
                          makeEnumParameter("cloneMode", "CloneMode", CLONE_MODES),
                          makeEnumParameter("tileName", "Block", CommandEnums::blockValues()),
                          makeTypedParameter("tileData", CommandParamType::Int)};
    CommandOverloadData byStates = byData;
    byStates.mParameters.back() = makeTypedParameter("blockStates", CommandParamType::BlockStates);
    return {plain, byData, byStates};
}

bool CloneCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    Level *level = sender.getLevel();
    if (level == nullptr || arguments.size() < 9) {
        sendUsageError(sender);
        return false;
    }

    const Vector3f origin = sender.getPosition();
    const Vector3f rotation = sender.getRotation();
    Vector3i begin;
    Vector3i end;
    Vector3i destination;
    if (!parseBlockPosition(arguments, 0, origin, rotation, begin)
        || !parseBlockPosition(arguments, 3, origin, rotation, end)
        || !parseBlockPosition(arguments, 6, origin, rotation, destination)) {
        sendUsageError(sender);
        return false;
    }

    const std::string maskMode = arguments.size() > 9 ? arguments[9] : MASK_MODES[0];
    const std::string cloneMode = arguments.size() > 10 ? arguments[10] : CLONE_MODES[0];
    const bool filtered = maskMode == FILTERED;
    const bool masked = maskMode == "masked";
    if ((!filtered && std::find(MASK_MODES.begin(), MASK_MODES.end(), maskMode) == MASK_MODES.end())
        || std::find(CLONE_MODES.begin(), CLONE_MODES.end(), cloneMode) == CLONE_MODES.end()) {
        sendUsageError(sender);
        return false;
    }
    std::optional<BlockState> filter;
    Tag filterStates = Tag::ofCompound();
    if (filtered) {
        BlockState block;
        if (arguments.size() < 12 || arguments.size() > 13 || !CommandEnums::parseBlock(arguments[11], block)) {
            sender.sendTranslation("commands.clone.failed", {});
            return false;
        }
        if (arguments.size() == 13) {
            const std::string &extra = arguments[12];
            if (isBlockStatesToken(extra)) {
                if (!parseBlockStates(extra, block, filterStates)) {
                    sendUsageError(sender);
                    return false;
                }
            } else {
                char *end = nullptr;
                const long data = std::strtol(extra.c_str(), &end, 10);
                if (end == extra.c_str() || *end != '\0' || data < 0) {
                    sendUsageError(sender);
                    return false;
                }
            }
        }
        filter = block;
    }

    const Vector3i low(std::min(begin.x, end.x), std::min(begin.y, end.y), std::min(begin.z, end.z));
    const Vector3i high(std::max(begin.x, end.x), std::max(begin.y, end.y), std::max(begin.z, end.z));
    const Vector3i size(high.x - low.x, high.y - low.y, high.z - low.z);
    const Vector3i targetHigh(destination.x + size.x, destination.y + size.y, destination.z + size.z);

    // copying onto itself needs force, or a mask that leaves blocks behind
    const bool overlap = low.x <= targetHigh.x && destination.x <= high.x && low.y <= targetHigh.y
                         && destination.y <= high.y && low.z <= targetHigh.z && destination.z <= high.z;
    if (overlap && cloneMode != "force" && maskMode == MASK_MODES[0]) {
        sender.sendTranslation("commands.clone.noOverlap", {});
        return false;
    }
    if (!chunksResident(*level, low, high) || !chunksResident(*level, destination, targetHigh)) {
        sender.sendTranslation("commands.generic.outOfWorld", {});
        return false;
    }

    // blocks counted: spans between the corners make a flat area free
    const int64_t volume = ((int64_t) high.x - low.x + 1) * ((int64_t) high.y - low.y + 1)
                           * ((int64_t) high.z - low.z + 1);
    const int64_t limit = (int64_t) (level->getMaxY() - level->getMinY() + 1) * BLOCKS_PER_HEIGHT;
    if (volume > limit) {
        sender.sendTranslation("commands.clone.tooManyBlocks", {std::to_string(volume), std::to_string(limit)});
        return false;
    }

    // read everything before writing anything; whole blocks go first, then what leans on them
    std::vector<Copied> whole;
    std::vector<Copied> leaning;
    std::vector<std::pair<Vector3i, Tag>> actors;
    std::vector<Vector3i> sources;
    const auto included = [&](const BlockState &state) {
        return (!filter.has_value() || (state.mName == filter->mName && matchesStates(state, filterStates)))
               && (!masked || !isAir(state));
    };
    for (int32_t z = low.z; z <= high.z; ++z) {
        for (int32_t y = low.y; y <= high.y; ++y) {
            for (int32_t x = low.x; x <= high.x; ++x) {
                const BlockState state = level->getBlockState(x, y, z);
                if (!included(state))
                    continue;

                const Vector3i source(x, y, z);
                const Vector3i target(destination.x + x - low.x, destination.y + y - low.y,
                                      destination.z + z - low.z);
                if (BlockActor *actor = level->getBlockActors().find(source)) {
                    Tag data = actor->saveWithPosition();
                    if (const auto *chest = dynamic_cast<const ChestBlockActor *>(actor)) {
                        std::optional<Vector3i> partnerTarget;
                        if (const ChestBlockActor *partner = chest->getPair()) {
                            const Vector3i &pair = partner->getPosition();
                            // a half outside the box excludes its partner, even from the move source list
                            if (pair.x < low.x || pair.x > high.x || pair.z < low.z || pair.z > high.z)
                                continue;
                            if (included(level->getBlockState(pair.x, pair.y, pair.z)))
                                partnerTarget = Vector3i(destination.x + (pair.x - low.x), target.y,
                                                         destination.z + (pair.z - low.z));
                        }
                        ChestBlockActor::setSavedPair(data, partnerTarget);
                    }
                    actors.emplace_back(target, std::move(data));
                }
                sources.push_back(source);
                const BlockState *extra = level->peekBlockPtr(x, y, z, 1);
                Copied copied{target, state, extra != nullptr ? *extra : BlockState(BlockNames::AIR)};
                (BlockShape::isFullCube(state) ? whole : leaning).push_back(std::move(copied));
            }
        }
    }
    if (sources.empty()) {
        sender.sendTranslation("commands.clone.failed", {});
        return false;
    }

    const BlockState air(BlockNames::AIR);
    // the second layer (water around a waterlogged block) is written only where one is or was
    const auto setExtra = [this](Level &where, const Vector3i &at, const BlockState &extra) {
        const BlockState *current = where.peekBlockPtr(at.x, at.y, at.z, 1);
        if (isAir(extra) && (current == nullptr || isAir(*current)))
            return;
        where.setBlockStateAtLayer(at.x, at.y, at.z, 1, extra);
        BlockActionHandler::broadcastBlockUpdate(mHandler, where, at, extra, 1);
    };
    std::vector<Vector3i> changed;
    LiquidPhysicsSystem &liquids = level->getLiquidPhysics();
    {
        const LiquidPhysicsSystem::QuietWrites quiet(liquids);
        if (cloneMode == "move") {
            for (const Vector3i &source: sources) {
                level->getBlockActors().remove(source);
                setExtra(*level, source, air);
                level->setBlock(source, air, false);
                BlockActionHandler::broadcastBlockUpdate(mHandler, *level, source, air);
                changed.push_back(source);
            }
        }
        for (const std::vector<Copied> *list: {&whole, &leaning}) {
            for (const Copied &copied: *list) {
                level->getBlockActors().remove(copied.mTarget);
                level->setBlock(copied.mTarget, copied.mBlock, false);
                setExtra(*level, copied.mTarget, copied.mExtra);
                BlockActionHandler::broadcastBlockUpdate(mHandler, *level, copied.mTarget, copied.mBlock);
                changed.push_back(copied.mTarget);
            }
        }
        for (std::pair<Vector3i, Tag> &entry: actors) {
            entry.second.putInt("x", entry.first.x);
            entry.second.putInt("y", entry.first.y);
            entry.second.putInt("z", entry.first.z);
            level->getBlockActors().addLoaded({entry.second}, mHandler.getCodecContext());
            if (BlockActor *placed = level->getBlockActors().find(entry.first))
                BlockActionHandler::broadcastBlockActorData(mHandler, *level, *placed);
        }
    }
    for (const Vector3i &position: changed) {
        liquids.updateNeighbours(position);
        level->updateAround(position);
    }

    sender.sendTranslation("commands.clone.success", {std::to_string(whole.size() + leaning.size())});
    return true;
}
