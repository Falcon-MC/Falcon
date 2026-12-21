#include "Network/NetherNet/NetherNetConnection.h"

#include <cstddef>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
    const int CLIENT_PACKET_LIMIT = 1024;

    class TestConnection : public nethernet::Connection {
    public:
        TestConnection() : Connection(NetworkIdentifier(std::string("1"), 1ULL), nullptr) {
            setClosedWhenFull(true);
        }

        void deliver() {
            const std::byte message[] = {std::byte{0}, std::byte{42}};
            _onBinary(nethernet::ChannelReliability::Reliable, message, sizeof(message));
        }
    };

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void aFullQueueClosesTheConnection() {
        const auto connection = std::make_shared<TestConnection>();
        for (int index = 0; index < CLIENT_PACKET_LIMIT; ++index)
            connection->deliver();
        require(!connection->isClosed(), "a queue at its limit closed the connection");
        connection->deliver();
        require(connection->isClosed(), "a full queue did not close the connection");
    }

    void aReadQueueStaysOpen() {
        const auto connection = std::make_shared<TestConnection>();
        std::string packet;
        for (int index = 0; index < CLIENT_PACKET_LIMIT * 4; ++index) {
            connection->deliver();
            require(connection->receivePacket(packet) == NetworkPeer::DataStatus::HasData && packet == "*",
                    "a delivered packet was not read back");
        }
        require(!connection->isClosed(), "a connection that is read was closed");
    }
}

int main() {
    try {
        aFullQueueClosesTheConnection();
        aReadQueueStaysOpen();
    } catch (const std::exception &error) {
        std::cout << "FAIL: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "PASS: receive queue" << std::endl;
    return 0;
}
