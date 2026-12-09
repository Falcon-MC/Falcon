#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/Content/CustomContentRegistry.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/VoxelShapeRegistry.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void writeFile(const std::filesystem::path &path, const std::string &contents) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << contents;
    }

    void writePack(const std::filesystem::path &root) {
        writeFile(root / "voxel" / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"voxel\","
                  " \"uuid\": \"00000000-0000-4000-8000-700000000001\", \"version\": [1, 0, 0],"
                  " \"min_engine_version\": [1, 21, 0]},"
                  " \"modules\": [{\"type\": \"data\", \"uuid\": \"00000000-0000-4000-9000-700000000001\","
                  " \"version\": [1, 0, 0]}]}\n");
    }

    std::string block(const std::string &format, const std::string &identifier, const std::string &collision) {
        return "{\"format_version\": \"" + format + "\", \"minecraft:block\": {\"description\": {\"identifier\": \""
               + identifier + "\"}, \"components\": {\"minecraft:collision_box\": " + collision + "}}}";
    }

    // the collision_box the client is sent for a block
    const Tag *clientCollision(const CustomContentRegistry &registry, const std::string &identifier) {
        for (const BlockPropertyData &property: registry.getBlockProperties()) {
            if (property.mName != identifier)
                continue;
            const Tag *components = property.mProperties.get("components");
            return components == nullptr ? nullptr : components->get("minecraft:collision_box");
        }
        return nullptr;
    }

    void checkRegistry() {
        const std::vector<AxisAlignedBB> *slab = VoxelShapeRegistry::findBoxes("minecraft:box_16x8x16");
        require(slab != nullptr && slab->size() == 1 && slab->front().mMaxY == 0.5f && slab->front().mMaxX == 1.0f,
                "the half block voxel shape was not read in block units");
        const std::vector<AxisAlignedBB> *empty = VoxelShapeRegistry::findBoxes("minecraft:empty");
        require(empty != nullptr && empty->empty(), "the empty voxel shape is missing or has boxes");
        require(VoxelShapeRegistry::findBoxes("test:unknown") == nullptr, "an unknown voxel shape was found");
    }

    void run(const std::filesystem::path &directory) {
        checkRegistry();

        const std::filesystem::path packs = directory / "packs";
        writePack(packs);
        writeFile(packs / "voxel" / "blocks" / "slab.json",
                  block("1.26.70", "test:voxel_slab", "\"minecraft:box_16x8x16\""));
        writeFile(packs / "voxel" / "blocks" / "ghost.json",
                  block("1.26.70", "test:voxel_ghost", "\"minecraft:empty\""));
        writeFile(packs / "voxel" / "blocks" / "old.json",
                  block("1.26.60", "test:voxel_old", "\"minecraft:box_16x8x16\""));
        writeFile(packs / "voxel" / "blocks" / "unknown.json",
                  block("1.26.70", "test:voxel_unknown", "\"test:not_a_shape\""));

        ServerNetworkHandler owner("Voxel shape collision", "", 1);
        BehaviorPackManager manager;
        manager.discover(packs.string());
        CustomContentRegistry &registry = CustomContentRegistry::getInstance();

        // without the experiment a shape name is refused: the block keeps its full box
        registry.reset();
        registry.setVoxelShapes(false);
        registry.load(manager, owner.getItemDefinitions(), owner.getBlockDefinitions());
        const CustomBlockDefinition *gated = registry.findBlock("test:voxel_slab");
        require(gated != nullptr && gated->mCollision.mVoxelShape.empty() && gated->mCollision.mEnabled,
                "a voxel shape name was used without the experiment");

        registry.reset();
        registry.setVoxelShapes(true);
        registry.load(manager, owner.getItemDefinitions(), owner.getBlockDefinitions());

        const CustomBlockDefinition *slab = registry.findBlock("test:voxel_slab");
        require(slab != nullptr && slab->mCollision.mVoxelShape == "minecraft:box_16x8x16",
                "the voxel shape name was not read from minecraft:collision_box");
        const AxisAlignedBB shape = BlockShape::getRelativeShape(BlockState("test:voxel_slab"));
        require(shape.mMinY == 0.0f && shape.mMaxY == 0.5f && shape.mMaxX == 1.0f,
                "the server does not collide with the voxel shape");

        const Tag *sent = clientCollision(registry, "test:voxel_slab");
        const Tag *boxes = sent == nullptr ? nullptr : sent->get("boxes");
        require(sent != nullptr && sent->getByte("enabled") == 1 && boxes != nullptr && boxes->getList().size() == 1
                        && boxes->getList().front().getFloat("maxY") == 8.0f
                        && boxes->getList().front().getFloat("maxX") == 16.0f,
                "the client was not sent the voxel shape's boxes in pixels");

        const CustomBlockDefinition *ghost = registry.findBlock("test:voxel_ghost");
        require(ghost != nullptr && !ghost->mCollision.mEnabled
                        && BlockShape::getRelativeShape(BlockState("test:voxel_ghost")).isEmpty(),
                "the empty voxel shape still collides");

        const CustomBlockDefinition *old = registry.findBlock("test:voxel_old");
        require(old != nullptr && old->mCollision.mVoxelShape.empty(),
                "a voxel shape name was read from a format older than 1.26.70");

        const CustomBlockDefinition *unknown = registry.findBlock("test:voxel_unknown");
        require(unknown != nullptr && unknown->mCollision.mVoxelShape.empty() && unknown->mCollision.mEnabled,
                "an unknown voxel shape name replaced the box");
        registry.reset();
    }
}

int main() {
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-voxel-collision-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        run(directory);
        std::cout << "voxel shape collision checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
