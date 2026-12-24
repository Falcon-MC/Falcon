#include "Core/Utility/BinaryStream.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/SubChunkPacket.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    std::string written(const PacketCodecContext &context, const std::string &heights) {
        SubChunkPacket packet;
        SubChunkData section;
        section.mResult = SubChunkRequestResult::SuccessAllAir;
        section.mHeightMapType = heights.empty() ? HeightMapDataType::TooLow : HeightMapDataType::HasData;
        section.mHeightMapData = heights;
        section.mRenderHeightMapType = HeightMapDataType::TooLow;
        packet.mSubChunks.push_back(section);
        BinaryStream stream;
        packet.write(stream, context);
        return stream.getBuffer();
    }
}

int main() {
    try {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);

        std::string heights;
        for (int i = 0; i < 256; ++i)
            heights.push_back((char) (i % 17));
        const std::string bytes = written(context, heights);
        // 16 rows of 16 heights, each behind its length: a game client drops the player without them
        require(bytes.size() == written(context, std::string()).size() + 16 * 17,
                "a height map is not 16 counted rows of 16 bytes");
        require(bytes.find(std::string(1, (char) 16) + heights.substr(0, 16) + (char) 16 + heights.substr(16, 16))
                        != std::string::npos,
                "the rows are not behind their length");

        ReadOnlyBinaryStream input(bytes);
        SubChunkPacket read;
        read.read(input, context);
        require(input.feof() && read.mSubChunks.size() == 1 && read.mSubChunks[0].mHeightMapData == heights
                        && read.mSubChunks[0].mRenderHeightMapData.empty(),
                "the height map was not read back");
        std::cout << "sub chunk packet checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
