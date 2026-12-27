#include "Server/Commands/StructureCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/StructureSettings.h"
#include "Scripting/ScriptStructureRegistry.h"
#include "World/Level/Block/Actor/StructureBlockActor.h"
#include "World/Level/Block/Systems/StructureBlockSystem.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>

namespace {
    const std::vector<std::string> ROTATIONS{"0_degrees", "90_degrees", "180_degrees", "270_degrees"};
    const std::vector<std::string> MIRRORS{"none", "x", "z", "xz"};
    const std::vector<std::string> ANIMATIONS{"layer_by_layer", "block_by_block"};

    bool readChoice(const std::string &text, const std::vector<std::string> &choices, uint8_t &out) {
        const auto found = std::find(choices.begin(), choices.end(), text);
        if (found == choices.end())
            return false;
        out = (uint8_t) (found - choices.begin());
        return true;
    }

    bool readNumber(const std::string &text, float &out) {
        char *end = nullptr;
        out = std::strtof(text.c_str(), &end);
        return !text.empty() && end == text.c_str() + text.size() && std::isfinite(out);
    }

    bool readBool(const std::vector<std::string> &args, size_t &next, bool &out) {
        if (next == args.size())
            return true;
        const auto &text = args[next++];
        out = text == "true";
        return out || text == "false";
    }
}

StructureCommand::StructureCommand(ServerNetworkHandler &handler)
        : Command("structure", "commands.structure.description", "/structure <save|load|delete> <name> ..."),
          mHandler(handler) {}

std::vector<CommandOverloadData> StructureCommand::getOverloads() const {
    const auto name = makeTypedParameter("name", CommandParamType::String);
    const auto from = makeTypedParameter("from", CommandParamType::BlockPosition);
    const auto to = makeTypedParameter("to", CommandParamType::BlockPosition);
    const auto mode = makeEnumParameter("saveMode", "StructureSaveMode", {"disk", "memory"}, true);
    const auto entities = makeEnumParameter("includeEntities", "Boolean", {"true", "false"}, true);
    const auto blocks = makeEnumParameter("includeBlocks", "Boolean", {"true", "false"}, true);
    const auto water = makeEnumParameter("waterlogged", "Boolean", {"true", "false"}, true);
    const auto rotation = makeEnumParameter("rotation", "StructureRotation", ROTATIONS, true);
    const auto mirror = makeEnumParameter("mirror", "StructureMirror", MIRRORS, true);
    const auto animation = makeEnumParameter("animationMode", "StructureAnimationMode", ANIMATIONS, true);
    const auto seconds = makeTypedParameter("animationSeconds", CommandParamType::Float, true);
    const auto integrity = makeTypedParameter("integrity", CommandParamType::Float, true);
    const auto seed = makeTypedParameter("seed", CommandParamType::String, true);
    const auto save = makeEnumParameter("action", "StructureSave", {"save"});
    const auto load = makeEnumParameter("action", "StructureLoad", {"load"});
    CommandOverloadData simple, full, instant, animated, remove;
    simple.mParameters = {save, name, from, to, mode};
    full.mParameters = {save, name, from, to, entities, mode, blocks};
    instant.mParameters = {load, name, to, rotation, mirror, entities, blocks, water, integrity, seed};
    animated.mParameters = {load,    name,     to,     rotation, mirror,    animation,
                            seconds, entities, blocks, water,    integrity, seed};
    remove.mParameters = {makeEnumParameter("action", "StructureDelete", {"delete"}), name};
    return {simple, full, instant, animated, remove};
}

bool StructureCommand::execute(CommandOrigin &sender, const std::vector<std::string> &args) {
    const auto usage = [&]() {
        sendUsageError(sender);
        return false;
    };
    const auto fail = [&](const char *key, const std::vector<std::string> &parameters = {}) {
        sender.sendTranslation(key, parameters);
        return false;
    };
    if (args.size() < 2)
        return usage();
    if (!StructureBlockSystem::validName(args[1]))
        return fail("commands.structure.invalid.name");
    Level *level = sender.getLevel();
    if (level == nullptr)
        return fail("commands.generic.targetNotPlayer");
    auto &system = mHandler.getWorldOf(*level).getStructureBlocks();
    const auto name = ScriptStructureRegistry::normalize(args[1]);
    if (args[0] == "delete") {
        if (args.size() != 2)
            return usage();
        if (!system.registry(mHandler, *level).remove(name))
            return fail("commands.structure.notFound", {name});
        sender.sendTranslation("commands.structure.delete.success", {name});
        return true;
    }

    const bool save = args[0] == "save";
    if ((!save && args[0] != "load") || args.size() < (save ? 8u : 5u))
        return usage();
    Vector3i at;
    const auto origin = sender.getPosition();
    const auto rotation = sender.getRotation();
    if (!parseBlockPosition(args, 2, origin, rotation, at))
        return usage();

    StructureBlockActor settings;
    settings.mStructureName = name;
    settings.mOffset = Vector3i(0, 0, 0);
    std::optional<uint32_t> integritySeed;
    bool disk = false, entities = true, blocks = true, water = false;
    Vector3i size;
    if (save) {
        Vector3i to;
        if (!parseBlockPosition(args, 5, origin, rotation, to))
            return usage();
        size_t next = 8;
        if (next < args.size() && (args[next] == "memory" || args[next] == "disk")) {
            disk = args[next++] == "disk";
        } else {
            if (!readBool(args, next, entities))
                return usage();
            if (next < args.size()) {
                if (args[next] != "memory" && args[next] != "disk")
                    return usage();
                disk = args[next++] == "disk";
            }
            if (!readBool(args, next, blocks))
                return usage();
        }
        if (next != args.size())
            return usage();
        const auto dx = std::llabs((int64_t) at.x - to.x) + 1;
        const auto dy = std::llabs((int64_t) at.y - to.y) + 1;
        const auto dz = std::llabs((int64_t) at.z - to.z) + 1;
        constexpr auto side = McStructure::MAX_HORIZONTAL_SIZE;
        constexpr auto height = StructureBlockSystem::MAX_HEIGHT;
        if (dx > side || dy > height || dz > side)
            return fail("commands.structure.size.tooBig",
                        {std::to_string(side), std::to_string(height), std::to_string(side), std::to_string(dx),
                         std::to_string(dy), std::to_string(dz)});
        at = Vector3i(std::min(at.x, to.x), std::min(at.y, to.y), std::min(at.z, to.z));
        size = Vector3i((int32_t) dx, (int32_t) dy, (int32_t) dz);
        settings.mSize = size;
    } else {
        settings.mMode = StructureBlockActor::Mode::Load;
        size_t next = 5;
        if (next < args.size() && !readChoice(args[next++], ROTATIONS, settings.mRotation))
            return usage();
        if (next < args.size() && !readChoice(args[next++], MIRRORS, settings.mMirror))
            return usage();
        uint8_t animation = 0;
        if (next < args.size() && readChoice(args[next], ANIMATIONS, animation)) {
            ++next;
            settings.mAnimationMode = (uint8_t) (animation == 0 ? StructureAnimationMode::Layer
                                                                : StructureAnimationMode::Blocks);
            if (next < args.size()
                && (!readNumber(args[next++], settings.mAnimationSeconds) || settings.mAnimationSeconds < 0
                    || settings.mAnimationSeconds > StructureBlockSystem::MAX_ANIMATION_SECONDS))
                return fail("commands.structure.invalid.animationTime");
        }
        if (!readBool(args, next, entities) || !readBool(args, next, blocks) || !readBool(args, next, water))
            return usage();
        if (next < args.size()
            && (!readNumber(args[next++], settings.mIntegrity) || settings.mIntegrity < 0 || settings.mIntegrity > 100))
            return fail("commands.structure.invalid.integrity");
        if (next < args.size()) {
            uint32_t seed;
            if (!McStructure::readIntegritySeed(args[next++], seed))
                return usage();
            integritySeed = seed;
        }
        if (next != args.size())
            return usage();
        const auto structure = system.find(mHandler, *level, name);
        if (structure == nullptr)
            return fail("commands.structure.notFound", {name});
        size = structure->rotatedSize(settings.mRotation);
    }
    if (!entities && !blocks)
        return fail(save ? "commands.structure.empty.save" : "commands.structure.empty.load");
    if (at.y < level->getMinY())
        return fail("commands.structure.y.tooLow", {std::to_string(level->getMinY())});
    if ((int64_t) at.y + size.y - 1 > level->getMaxY())
        return fail("commands.structure.y.tooHigh", {std::to_string(level->getMaxY())});
    if (at.x < -30000000 || at.z < -30000000 || (int64_t) at.x + size.x > 30000001
        || (int64_t) at.z + size.z > 30000001)
        return fail("commands.structure.error");
    for (int x = at.x >> 4; x <= ((at.x + size.x - 1) >> 4); ++x) {
        for (int z = at.z >> 4; z <= ((at.z + size.z - 1) >> 4); ++z) {
            if (!level->isChunkResident(x, z))
                return fail("commands.structure.unloadedChunks");
        }
    }
    settings.setPosition(at);
    settings.mIgnoreEntities = !entities;
    settings.mRemoveBlocks = !blocks;
    settings.mWaterlogged = water;
    if (!system.activate(mHandler, *level, settings, disk, integritySeed))
        return fail("commands.structure.error");
    sender.sendTranslation(save ? "commands.structure.save.success" : "commands.structure.load.success", {name});
    return true;
}
