#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace nethernet {

    // the LAN discovery's packets before encryption: a length, an id, the sender, a version, then the payload
    namespace lan {

        const uint16_t PACKET_REQUEST = 0;
        const uint16_t PACKET_RESPONSE = 1;
        const uint16_t PACKET_MESSAGE = 2;
        const uint16_t PACKET_RELIABLE = 3;
        const uint16_t PACKET_ACKNOWLEDGEMENT = 4;

        // 26.70 writes 1 where earlier versions left 8 zero bytes; the game refuses any higher version
        const uint64_t VERSION = 1;
        const uint64_t MAX_VERSION = 1;
        const size_t HEADER_LENGTH = 20;
        // a message caps the signal length it writes at 1140 and still carries the whole signal
        const uint32_t MAX_MESSAGE_LENGTH = 1140;

        struct Header {
            uint16_t mLength = 0;
            uint16_t mPacketId = 0;
            uint64_t mSenderId = 0;
            uint64_t mVersion = 0;
        };

        std::string frame(uint16_t packetId, uint64_t senderId, uint64_t version, const std::string &payload);

        // false for a frame shorter than its header or than the length it gives
        bool readHeader(const std::string &frame, Header &header);

        // the recipient, the signal's length capped at 1140, then the whole signal
        std::string messageFrame(uint64_t senderId, uint64_t version, uint64_t recipientId, const std::string &data);

    }

    // the 26.70 LAN signals: each message goes wrapped with the sender's nonce and a sequence, and is repeated until
    // the recipient acknowledges it; the recipient acknowledges every copy and takes the message once. Thread safe.
    class ReliableSignals {
    public:
        typedef std::chrono::steady_clock Clock;

        struct Repeat {
            std::string mFrame;
            std::string mAddress;
        };

        // the frame carrying `data` to `recipientId` at `address`, kept to repeat; false when 64 already wait
        bool send(uint64_t senderId, uint64_t recipientId, const std::string &data, const std::string &address,
                  Clock::time_point now, std::string &frame);

        // a reliable or acknowledgement frame received from `address`: `acknowledgement` is the frame to send back,
        // empty when none; true with the message's recipient and signal the first time it arrives
        bool receive(const std::string &frame, const std::string &address, Clock::time_point now,
                     std::string &acknowledgement, uint64_t &recipientId, std::string &data);

        // the frames to send again now; the ones past their deadline are dropped
        std::vector<Repeat> due(Clock::time_point now);

        // the time of the next repeat, or none
        bool nextRepeat(Clock::time_point &when) const;

        size_t waiting() const;

    private:
        struct Pending {
            uint64_t mSenderId = 0;
            uint64_t mRecipientId = 0;
            std::string mFrame;
            std::string mAddress;
            Clock::time_point mDeadline;
            Clock::time_point mNextSend;
            int mIntervalMs = 0;
        };

        // the highest sequence received and the 256 before it, bit 0 for the highest
        struct Window {
            uint64_t mHighest = 0;
            std::array<uint64_t, 4> mSeen{};
            Clock::time_point mLastSeen;
        };

        bool _acknowledge(const lan::Header &header, uint64_t recipientId, uint64_t nonce, uint64_t sequence,
                          const std::string &address);

        mutable std::mutex mMutex;
        uint64_t mNonce = 0;
        uint64_t mSequence = 0;
        std::map<uint64_t, Pending> mPending;
        std::map<std::pair<uint64_t, uint64_t>, Window> mWindows;
    };

}
