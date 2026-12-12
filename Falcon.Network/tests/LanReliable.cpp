#include "Network/NetherNet/NetherNetLanPackets.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    using nethernet::ReliableSignals;
    namespace lan = nethernet::lan;
    typedef ReliableSignals::Clock Clock;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    uint64_t longAt(const std::string &data, size_t offset) {
        uint64_t value = 0;
        for (size_t index = 0; index < 8; ++index)
            value |= (uint64_t) (unsigned char) data[offset + index] << (8 * index);
        return value;
    }

    uint16_t shortAt(const std::string &data, size_t offset) {
        return (uint16_t) ((unsigned char) data[offset] | ((unsigned char) data[offset + 1] << 8));
    }

    std::string longs(uint64_t a, uint64_t b, uint64_t c) {
        std::string out;
        for (uint64_t value: {a, b, c}) {
            for (int index = 0; index < 8; ++index)
                out.push_back((char) ((value >> (8 * index)) & 0xff));
        }
        return out;
    }

    // a reliable packet as a 26.70 client builds it
    std::string reliable(uint64_t sender, uint64_t recipient, uint64_t nonce, uint64_t sequence,
                         const std::string &data, uint64_t version = 1, uint64_t innerSender = 0) {
        const std::string inner = lan::messageFrame(innerSender != 0 ? innerSender : sender, 1, recipient, data);
        return lan::frame(lan::PACKET_RELIABLE, sender, version, longs(recipient, nonce, sequence) + inner);
    }

    const std::string FROM = "client";
    const std::string HOST = "host";

    void layout() {
        const std::string request = lan::frame(lan::PACKET_REQUEST, 99, lan::VERSION, std::string());
        lan::Header header;
        require(request.size() == 20 && lan::readHeader(request, header), "a request is not 20 bytes");
        require(header.mLength == 20 && header.mPacketId == 0 && header.mSenderId == 99 && header.mVersion == 1,
                "a request header changed");

        const std::string longSignal(1500, 'x');
        const std::string message = lan::messageFrame(5, 1, 6, longSignal);
        require(shortAt(message, 0) == 32 + 1140 && message.size() == 32 + 1500,
                "a long message lost its signal or its capped length");
        require(longAt(message, 20) == 6 && message.substr(32) == longSignal, "a message's recipient or signal moved");

        ReliableSignals client;
        std::string frame;
        require(client.send(11, 22, "offer", HOST, Clock::now(), frame), "the client could not send");
        require(frame.size() == 44 + 32 + 5 && shortAt(frame, 0) == frame.size() && shortAt(frame, 2) == 3
                        && longAt(frame, 4) == 11 && longAt(frame, 12) == 1,
                "the reliable header is not the game's");
        require(longAt(frame, 20) == 22 && longAt(frame, 28) != 0 && longAt(frame, 36) == 1,
                "the recipient, nonce or first sequence is wrong");
        require(shortAt(frame, 46) == 2 && longAt(frame, 48) == 11 && longAt(frame, 56) == 1 && longAt(frame, 64) == 22
                        && frame.substr(76) == "offer",
                "the wrapped message is not whole");
    }

    void delivery() {
        ReliableSignals client;
        ReliableSignals host;
        const Clock::time_point now = Clock::now();
        std::string frame;
        require(client.send(11, 22, "offer", HOST, now, frame), "the client could not send");

        std::string acknowledgement;
        uint64_t recipient = 0;
        std::string data;
        require(host.receive(frame, FROM, now, acknowledgement, recipient, data) && recipient == 22 && data == "offer",
                "the host did not take the signal");
        require(acknowledgement.size() == 44 && shortAt(acknowledgement, 2) == 4 && longAt(acknowledgement, 4) == 22
                        && longAt(acknowledgement, 20) == 11 && longAt(acknowledgement, 28) == longAt(frame, 28)
                        && longAt(acknowledgement, 36) == 1,
                "the acknowledgement is not the game's");

        std::string again;
        require(!host.receive(frame, FROM, now, again, recipient, data) && again == acknowledgement,
                "a repeated signal was taken twice or not acknowledged");

        // an acknowledgement from elsewhere, or with another nonce, leaves the signal waiting
        require(!client.receive(acknowledgement, "elsewhere", now, again, recipient, data) && client.waiting() == 1,
                "an acknowledgement from another address was taken");
        std::string forged = acknowledgement;
        forged[28] ^= 1;
        require(!client.receive(forged, HOST, now, again, recipient, data) && client.waiting() == 1,
                "an acknowledgement with another nonce was taken");
        require(!client.receive(acknowledgement, HOST, now, again, recipient, data) && again.empty()
                        && client.waiting() == 0,
                "the acknowledgement did not end the repeats");
    }

    void repeats() {
        ReliableSignals client;
        const Clock::time_point start = Clock::now();
        std::string frame;
        require(client.send(11, 22, "offer", HOST, start, frame), "the client could not send");

        // 100 ms, then doubling up to 500 ms, 3 s in all: 7 repeats after the first send
        const int expected[] = {100, 300, 700, 1200, 1700, 2200, 2700};
        int sent = 0;
        for (int ms = 0; ms <= 3100; ++ms) {
            const std::vector<ReliableSignals::Repeat> due = client.due(start + std::chrono::milliseconds(ms));
            if (due.empty())
                continue;
            require(sent < 7 && ms == expected[sent], "a repeat came at " + std::to_string(ms) + " ms");
            require(due.size() == 1 && due[0].mFrame == frame && due[0].mAddress == HOST, "a repeat changed");
            ++sent;
        }
        require(sent == 7 && client.waiting() == 0, "the signal was not dropped after 3 seconds");

        for (int index = 0; index < 64; ++index)
            require(client.send(11, 22, "offer", HOST, start, frame), "the client refused one of 64 signals");
        require(!client.send(11, 22, "offer", HOST, start, frame), "a 65th waiting signal was taken");
    }

    void windows() {
        ReliableSignals host;
        const Clock::time_point now = Clock::now();
        std::string acknowledgement;
        uint64_t recipient = 0;
        std::string data;

        require(host.receive(reliable(11, 22, 5, 300, "late"), FROM, now, acknowledgement, recipient, data),
                "sequence 300 was refused");
        require(!host.receive(reliable(11, 22, 5, 40, "old"), FROM, now, acknowledgement, recipient, data)
                        && acknowledgement.empty(),
                "a sequence 260 behind was acknowledged");
        require(host.receive(reliable(11, 22, 5, 100, "inside"), FROM, now, acknowledgement, recipient, data)
                        && data == "inside",
                "a sequence inside the window was refused");
        require(host.receive(reliable(11, 22, 6, 40, "other nonce"), FROM, now, acknowledgement, recipient, data),
                "another nonce did not start its own window");

        for (const auto &invalid: {reliable(11, 22, 5, 301, "x", 0), reliable(11, 22, 0, 301, "x"),
                                   reliable(11, 22, 5, 0, "x"), reliable(11, 22, 5, 301, "x", 1, 12)}) {
            require(!host.receive(invalid, FROM, now, acknowledgement, recipient, data) && acknowledgement.empty(),
                    "an invalid reliable packet was acknowledged");
        }

        ReliableSignals busy;
        for (uint64_t sender = 1; sender <= 256; ++sender) {
            require(busy.receive(reliable(sender, 22, 9, 1, "x"), FROM, now, acknowledgement, recipient, data),
                    "one of 256 senders was refused");
        }
        require(!busy.receive(reliable(1000, 22, 9, 1, "x"), FROM, now, acknowledgement, recipient, data)
                        && acknowledgement.empty(),
                "a 257th sender got a window");
        require(busy.receive(reliable(1000, 22, 9, 1, "x"), FROM, now + std::chrono::seconds(60), acknowledgement,
                             recipient, data),
                "windows a minute old were kept");
    }
}

int main() {
    try {
        layout();
        delivery();
        repeats();
        windows();
    } catch (const std::exception &error) {
        std::cerr << "LAN reliable test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "LAN reliable checks passed\n";
    return 0;
}
