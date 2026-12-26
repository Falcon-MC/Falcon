#pragma once

#include "Core/NBT/Tag.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

// a piece as the game ships it: palette entries keep the file's block names and properties, not the server's
class StructureTemplate {
public:
    struct PaletteEntry {
        std::string mName;
        std::map<std::string, std::string> mProperties;
    };

    struct BlockEntry {
        int32_t x = 0;
        int32_t y = 0;
        int32_t z = 0;
        int32_t mPaletteIndex = 0;
        // block actor data, a compound without entries when the block has none
        Tag mData = Tag::ofCompound();
    };

    // the template stored at a path of the embedded archive such as "igloo/igloo_bottom.nbt", or null
    static std::shared_ptr<const StructureTemplate> load(const std::string &path);

    // quarter turns clockwise seen from above, about the template origin
    static void rotate(int32_t quarterTurns, int32_t &x, int32_t &z);

    // the template settings' mirror, applied before the turn: 1 flips z, 2 flips x, 3 neither
    static void mirror(int32_t mirror, int32_t &x, int32_t &z);

    int32_t getSizeX() const;

    int32_t getSizeY() const;

    int32_t getSizeZ() const;

    const std::vector<PaletteEntry> &getPalette() const;

    const std::vector<BlockEntry> &getBlocks() const;

    const std::vector<std::size_t> &getJigsaws() const {
        return mJigsaws;
    }

    // turn the chunk back into template space, retaining file order for processors and loot
    template<typename Visit>
    void forEachInChunk(int32_t originX, int32_t originZ, int32_t turns, int32_t chunkX, int32_t chunkZ,
                        const Visit &visit) const {
        int32_t ax = chunkX * 16 - originX;
        int32_t az = chunkZ * 16 - originZ;
        int32_t bx = ax + 15;
        int32_t bz = az + 15;
        const int32_t inverse = turns > 0 ? (4 - turns) & 3 : 0;
        rotate(inverse, ax, az);
        rotate(inverse, bx, bz);
        const int32_t minX = std::min(ax, bx);
        const int32_t minZ = std::min(az, bz);
        for (std::size_t i = 0; i < mLocations.size(); ++i) {
            const auto &location = mLocations[i];
            if ((uint32_t) (location.x - minX) < 16 && (uint32_t) (location.z - minZ) < 16)
                visit(mBlocks[i]);
        }
    }

private:
    struct Location {
        int32_t x;
        int32_t z;
    };

    bool _read(const Tag &root);
    bool _readBedrockMobPiece(const Tag &root);

    int32_t mSizeX = 0;
    int32_t mSizeY = 0;
    int32_t mSizeZ = 0;
    std::vector<PaletteEntry> mPalette;
    std::vector<BlockEntry> mBlocks;
    std::vector<Location> mLocations;
    std::vector<std::size_t> mJigsaws;
};
