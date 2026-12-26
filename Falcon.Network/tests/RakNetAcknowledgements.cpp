#include "RakNet/GetTime.h"
#include "RakNet/RakNetSocket2.h"
#include "RakNet/ReliabilityLayer.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void answer(RakNet::ReliabilityLayer &layer, bool received, uint32_t first, uint32_t last) {
        using namespace RakNet;
        DatagramHeaderFormat header;
        header.isACK = received;
        header.isNAK = !received;
        RangeList ranges;
        for (uint32_t number = first; number <= last; ++number)
            ranges.Insert(uint24_t(number));

        BitStream out;
        header.Serialize(&out);
        ranges.Serialize(&out);
        require(layer.HandleSocketReceiveFromConnectedPlayer((const char *) out.GetData(), out.GetNumberOfBytesUsed(),
                                                             GetTimeMS()),
                "the answer was not understood");
    }

    // an answer names spans of datagrams: only the ones that were sent count in it
    void spansOverDatagramsSent() {
        using namespace RakNet;
        ReliabilityLayer layer;
        RakNetSocket2 closed;
        const auto update = [&] { layer.Update(&closed, SystemAddress(), MAXIMUM_MTU_SIZE, GetTimeMS()); };

        require(layer.Send("hello", BYTES_TO_BITS(5), HIGH_PRIORITY, RELIABLE_ORDERED, 0, GetTimeMS()),
                "the message was refused");
        update();
        require(!layer.IsOutgoingDataWaiting(), "the message did not leave");

        answer(layer, false, 1, 40);
        require(!layer.IsOutgoingDataWaiting(), "a datagram never sent was sent again");
        answer(layer, false, 0, 40);
        require(layer.IsOutgoingDataWaiting(), "a lost datagram inside a span was not sent again");

        // it leaves again under the next number
        update();
        require(!layer.IsOutgoingDataWaiting(), "the lost message did not leave again");
        answer(layer, true, 0, 40);
        answer(layer, false, 0, 40);
        require(!layer.IsOutgoingDataWaiting(), "a datagram already received was sent again");
    }
}

int main() {
    try {
        spansOverDatagramsSent();
        std::cout << "acknowledgement checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
