#include "World/Level/Block/PortalHelpers.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void searchSavedChunks(const std::filesystem::path &root) {
        const BlockState portal = PortalHelpers::makePortalState("x");
        {
            Level level("Nether portal search", 4, 9);
            require(level.openStorage(root.string()), "could not open test world");
            level.insertChunk(LevelChunk(-2, 1)).setPopulated(true);
            level.insertChunk(LevelChunk(1, 0)).setPopulated(true);
            level.setBlockState(-17, 47, 16, portal);
            level.setBlockState(-17, 48, 16, portal);
            level.setBlockState(20, 40, 4, BlockState("minecraft:stone"));
            level.closeStorage();
        }

        Level level("Nether portal search", 4, 9);
        require(level.openStorage(root.string()), "could not reopen test world");
        level.startWorkers(1);
        auto search = level.requestSavedPortals(Vector3i(0, 60, 0), {{-2, 1}, {1, 0}, {2, 0}});
        require(search.valid() && search.wait_for(std::chrono::seconds(10)) == std::future_status::ready,
                "saved portal search did not complete");
        const auto portals = search.get();
        require(portals.size() == 1 && portals.front() == Vector3i(-17, 47, 16),
                "search missed the saved portal base or reported an empty column");
        require(!level.isChunkResident(-2, 1) && !level.isChunkResident(1, 0) && !level.isChunkResident(2, 0),
                "the search inserted or generated chunks");
        level.closeStorage();
    }
}

int main() {
    const auto root = std::filesystem::temp_directory_path()
                      / ("falcon-nether-portal-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(root);
        searchSavedChunks(root);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(root, ignored);
    return result;
}
