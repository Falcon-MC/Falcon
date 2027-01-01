#include "Network/BatchedNetworkPeer.h"
#include "Network/CompressedNetworkPeer.h"

#include <zlib.h>

#include <cstdint>
#include <deque>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class WirePeer : public NetworkPeer {
    public:
        void sendPacket(const std::string &data, Reliability, Compressibility) override {
            mIncoming.push_back(data);
        }

        DataStatus receivePacket(std::string &outData) override {
            if (mIncoming.empty())
                return DataStatus::NoData;
            outData = mIncoming.front();
            mIncoming.pop_front();
            return DataStatus::HasData;
        }

        NetworkStatus getNetworkStatus() const override {
            return NetworkStatus();
        }

        bool usesGamePacketId() const override {
            return false;
        }

        std::deque<std::string> mIncoming;
    };

    // text with noise in it: levels differ on it, on a run of one byte they would not
    std::string batchOf(size_t size) {
        std::string batch(size, '\0');
        static const char WORD[] = "minecraft:stone_bricks";
        uint32_t state = 7;
        for (size_t index = 0; index < size; index++) {
            state = state * 1664525u + 1013904223u;
            batch[index] = index % 97 < 60 ? WORD[index % 22] : (char) (state >> 24);
        }
        return batch;
    }

    std::string deflated(const std::string &input, int level) {
        z_stream stream{};
        require(deflateInit2(&stream, level, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK, "deflate did not start");
        std::string out(deflateBound(&stream, (uLong) input.size()), '\0');
        stream.next_in = (Bytef *) input.data();
        stream.avail_in = (uInt) input.size();
        stream.next_out = (Bytef *) &out[0];
        stream.avail_out = (uInt) out.size();
        require(deflate(&stream, Z_FINISH) == Z_STREAM_END, "deflate did not finish");
        out.resize(out.size() - stream.avail_out);
        deflateEnd(&stream);
        return out;
    }

    std::string receive(CompressedNetworkPeer &peer) {
        std::string batch;
        require(peer.receivePacket(batch) == NetworkPeer::DataStatus::HasData, "a batch was lost");
        return batch;
    }
}

int main() {
    try {
        const std::shared_ptr<WirePeer> wire = std::make_shared<WirePeer>();
        CompressedNetworkPeer peer(wire);
        peer.enableCompression(CompressedNetworkPeer::CompressionAlgorithm::ZLib, 256);

        const std::string large = batchOf(6000);
        const std::string small = batchOf(100);
        // a neighbouring level often writes the same bytes: a far one does not
        require(deflated(large, 7) != deflated(large, 1), "the two levels write the same bytes");

        // zlib-ng, the zlib of some distributions, writes other bytes than the game: nothing is compared with it
        const uint32_t comparable = std::string(zlibVersion()).find("zlib-ng") == std::string::npos ? 1 : 0;

        // as the game writes it
        wire->mIncoming.push_back(std::string(1, '\0') + deflated(large, 7));
        require(receive(peer) == large, "the batch changed");
        require(peer.getBatchTraits().mBatches == 1 && peer.getBatchTraits().mCompared == comparable,
                "the batch was not compared as this zlib allows");
        require(peer.getBatchTraits().mNotReproduced == 0, "the game's own bytes were not reproduced");
        require(peer.getBatchTraits().mCompressedBelowThreshold == 0, "a long batch counted as short");

        // another level
        wire->mIncoming.push_back(std::string(1, '\0') + deflated(large, 1));
        require(receive(peer) == large, "the batch changed");
        require(peer.getBatchTraits().mNotReproduced == comparable, "another level was taken for the game's");

        // a short batch the game would send as it is
        wire->mIncoming.push_back(std::string(1, '\0') + deflated(small, 7));
        require(receive(peer) == small, "the batch changed");
        require(peer.getBatchTraits().mCompressedBelowThreshold == 1, "a short compressed batch went unseen");

        // sent as it is: nothing to count
        wire->mIncoming.push_back(std::string(1, '\xff') + small);
        require(receive(peer) == small, "the batch changed");
        require(peer.getBatchTraits().mBatches == 3, "a batch sent as it is was counted");

        // the other algorithm
        std::string snappy;
        require(CompressedNetworkPeer::compress(CompressedNetworkPeer::CompressionAlgorithm::Snappy, large, snappy),
                "snappy did not compress");
        wire->mIncoming.push_back(std::string(1, '\x01') + snappy);
        require(receive(peer) == large, "the batch changed");
        require(peer.getBatchTraits().mOtherAlgorithm == 1, "the other algorithm went unseen");

        const std::string regular = batchOf(4095);
        const std::string boundary = batchOf(4096);
        for (const std::string *batch: {&regular, &boundary, &large, &regular, &boundary}) {
            std::string compressed;
            require(CompressedNetworkPeer::compress(CompressedNetworkPeer::CompressionAlgorithm::ZLib, *batch,
                                                    compressed),
                    "zlib did not compress a batch");
            wire->mIncoming.push_back(std::string(1, '\0') + compressed);
            require(receive(peer) == *batch, "switching between deflate levels changed a batch");
        }

        // one batch that does not decompress, or inflates past the limit, and nothing more is read
        const std::string bomb = deflated(std::string(9 * 1024 * 1024, 'a'), 9);
        for (const std::string &bad: {std::string("\0garbage", 8), std::string("\x05garbage"),
                                      std::string(1, '\0') + bomb}) {
            CompressedNetworkPeer strict(wire);
            strict.enableCompression(CompressedNetworkPeer::CompressionAlgorithm::ZLib, 256);
            wire->mIncoming = {bad, std::string(1, '\xff') + small};
            std::string batch;
            require(strict.receivePacket(batch) == NetworkPeer::DataStatus::NoData && strict.hasFailed(),
                    "a batch that does not decompress was skipped");
            require(strict.receivePacket(batch) == NetworkPeer::DataStatus::NoData && wire->mIncoming.size() == 1,
                    "a failed peer went on reading");
        }

        for (const size_t packets: {4, 5}) {
            BatchedNetworkPeer batched(wire, 4);
            std::string batch;
            for (size_t index = 0; index < packets; ++index)
                batch += "\x01x";
            wire->mIncoming = {batch};
            std::string packet;
            const bool read = batched.receivePacket(packet) == NetworkPeer::DataStatus::HasData;
            require(read == (packets == 4) && batched.hasFailed() == (packets == 5),
                    "the packets of a batch were not held to the limit");
        }
    } catch (const std::exception &error) {
        std::cout << "FAIL: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "PASS: batch traits" << std::endl;
    return 0;
}
