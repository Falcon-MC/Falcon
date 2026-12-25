#include "RakNet/GetTime.h"
#include "RakNet/ReliabilityLayer.h"

#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
    constexpr size_t HeldLimit = 16 * 1024 * 1024;

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a peer that numbers its datagrams and messages as it should, and its ordered messages as told
    class Peer {
    public:
        explicit Peer(RakNet::ReliabilityLayer &receiver) : mReceiver(receiver) {}

        void send(uint32_t orderingIndex, unsigned char channel, size_t bytes) {
            using namespace RakNet;
            BitStream out;
            DatagramHeaderFormat header;
            header.datagramNumber = uint24_t(mNumber);
            header.Serialize(&out);

            const std::vector<unsigned char> data(bytes, 0x42);
            out.AlignWriteToByteBoundary();
            out.Write((unsigned char) (RELIABLE_ORDERED << 5));
            out.Write((uint16_t) BYTES_TO_BITS(bytes));
            out.Write(uint24_t(mNumber));
            out.Write(uint24_t(orderingIndex));
            out.Write(channel);
            out.WriteAlignedBytes(data.data(), (unsigned int) data.size());
            ++mNumber;

            require(mReceiver.HandleSocketReceiveFromConnectedPlayer((const char *) out.GetData(),
                                                                     out.GetNumberOfBytesUsed(), GetTimeMS()),
                    "the datagram was not understood");
        }

    private:
        RakNet::ReliabilityLayer &mReceiver;
        uint32_t mNumber = 0;
    };

    // more in total than may be held at once: what is delivered must stop counting
    void filledGapsDeliverEverything() {
        RakNet::ReliabilityLayer layer;
        Peer peer(layer);
        uint32_t next = 0;
        for (int round = 0; round < 10; ++round) {
            const uint32_t first = next;
            const uint32_t end = first + 2001;
            for (uint32_t index = first + 1; index < end; ++index)
                peer.send(index, 0, 1000);
            require(!layer.IsDeadConnection(), "a burst behind one lost datagram dropped the peer");
            require(layer.Receive() == nullptr, "a message was delivered before the one it follows");

            peer.send(first, 0, 1000);
            for (; next < end; ++next) {
                const std::unique_ptr<RakNet::InternalPacket> packet = layer.Receive();
                require(packet != nullptr && packet->orderingIndex.val == next, "a message was lost or out of order");
            }
        }
        require(!layer.IsDeadConnection(), "messages already delivered still counted");
    }

    void openGapDropsThePeer(size_t bytes) {
        RakNet::ReliabilityLayer layer;
        Peer peer(layer);
        const size_t held = sizeof(RakNet::InternalPacket) + bytes;
        size_t sent = 0;
        while (!layer.IsDeadConnection() && sent * held <= HeldLimit) {
            peer.send((uint32_t) (sent / NUMBER_OF_ORDERED_STREAMS) + 1,
                      (unsigned char) (sent % NUMBER_OF_ORDERED_STREAMS), bytes);
            ++sent;
        }
        require(layer.IsDeadConnection(), "a peer that never fills its gaps was still served");
        require(sent * held > HeldLimit, "the peer was dropped before the limit");
    }
}

int main() {
    try {
        filledGapsDeliverEverything();
        openGapDropsThePeer(1000);
        openGapDropsThePeer(1);
        std::cout << "ordered gap checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
