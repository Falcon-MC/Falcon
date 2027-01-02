#include "Protocol/Codec/ProtocolCodecRegistry.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/PacketFields.h"
#include "Protocol/Packets/InventoryTransactionPacket.h"
#include "Protocol/Packets/ServerboundPackSettingChangePacket.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

    BlockDefinitionRegistry gBlocks;
    ItemDefinitionRegistry gItems;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    PacketCodecContext contextFor(int version) {
        return PacketCodecContext(gBlocks, gItems, ProtocolCodecRegistry::instance().find(version));
    }

    enum class Mode : int {
        Off = 0,
        On = 1,
        Auto = 5
    };

    struct Entry : Labelled<Entry> {
        FALCON_FIELD(mName, Wire::String)
        std::string mName;
    };

    struct Sample : Labelled<Sample> {
        FALCON_FIELD(mMode, Wire::VarInt, OneOf{Mode::Off, Mode::On, Mode::Auto})
        Mode mMode = Mode::Off;
        FALCON_FIELD(mName, Wire::String, MaxLength{4})
        std::string mName;
        FALCON_FIELD(mRatio, Wire::LFloat, Range{0.0f, 1.0f})
        float mRatio = 0.0f;
        FALCON_FIELD(mSmall, Wire::VarInt)
        uint8_t mSmall = 0;
        bool mHasExtra = false;
        FALCON_FIELD(mExtra, Wire::LInt, Optional{&Self::mHasExtra})
        int32_t mExtra = 0;
        FALCON_FIELD(mOnly, Wire::Byte, When{&Self::mMode, Mode::On, Mode::Auto})
        int mOnly = 0;
        FALCON_FIELD(mEntries, Wire::List, MaxCount{2})
        std::vector<Entry> mEntries;
    };

    template<typename T>
    std::string encode(const T &value, const PacketCodecContext &context) {
        BinaryStream stream;
        PacketFields::write(value, stream, context);
        return stream.getBuffer();
    }

    template<typename T>
    bool refused(const std::string &bytes, const PacketCodecContext &context) {
        ReadOnlyBinaryStream stream(bytes);
        T value;
        try {
            PacketFields::read(value, stream, context);
        } catch (const BinaryDataException &) {
            return true;
        }
        return false;
    }

    void testLayout(const PacketCodecContext &context) {
        Sample sample;
        sample.mMode = Mode::Auto;
        sample.mName = "abcd";
        sample.mRatio = 1.0f;
        sample.mSmall = 200;
        sample.mHasExtra = true;
        sample.mExtra = -2;
        sample.mOnly = 7;
        sample.mEntries.resize(2);
        sample.mEntries[1].mName = "x";

        BinaryStream expected;
        expected.putVarInt(5);
        expected.putString("abcd");
        expected.putLFloat(1.0f);
        expected.putVarInt(200);
        expected.putBool(true);
        expected.putLInt((uint32_t) -2);
        expected.putByte(7);
        expected.putUnsignedVarInt(2);
        expected.putString("");
        expected.putString("x");
        require(encode(sample, context) == expected.getBuffer(), "the labels are not written in their order");

        ReadOnlyBinaryStream stream(expected.getBuffer());
        Sample decoded;
        PacketFields::read(decoded, stream, context);
        require(stream.getRemainingLength() == 0 && decoded.mMode == Mode::Auto && decoded.mName == "abcd"
                && decoded.mSmall == 200 && decoded.mExtra == -2 && decoded.mOnly == 7
                && decoded.mEntries.size() == 2 && decoded.mEntries[1].mName == "x", "a label was read wrong");

        Sample off;
        off.mOnly = 7;
        BinaryStream shorter;
        shorter.putVarInt(0);
        shorter.putString("");
        shorter.putLFloat(0.0f);
        shorter.putVarInt(0);
        shorter.putBool(false);
        shorter.putUnsignedVarInt(0);
        require(encode(off, context) == shorter.getBuffer(), "an absent field was written");
    }

    void testLimits(const PacketCodecContext &context) {
        const auto refusedWith = [&context](auto change) {
            Sample sample;
            change(sample);
            return refused<Sample>(encode(sample, context), context);
        };

        require(!refusedWith([](Sample &) {}), "a plain sample was refused");
        require(refusedWith([](Sample &sample) { sample.mMode = (Mode) 2; }), "OneOf let another value in");
        require(refusedWith([](Sample &sample) { sample.mName = "abcde"; }), "MaxLength let a long string in");
        require(!refusedWith([](Sample &sample) { sample.mName = "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9"; }),
                "MaxLength counted bytes");
        require(refusedWith([](Sample &sample) { sample.mRatio = 1.5f; }), "Range let a big value in");
        require(refusedWith([](Sample &sample) { sample.mRatio = -0.5f; }), "Range let a small value in");
        require(refusedWith([](Sample &sample) { sample.mRatio = std::nanf(""); }), "Range let a NaN in");
        require(refusedWith([](Sample &sample) { sample.mEntries.resize(3); }), "MaxCount let a long list in");

        BinaryStream wide;
        wide.putVarInt(0);
        wide.putString("");
        wide.putLFloat(0.0f);
        wide.putVarInt(256);
        wide.putBool(false);
        wide.putUnsignedVarInt(0);
        require(refused<Sample>(wide.getBuffer(), context), "256 was cut to a byte");
    }

    void testPackets() {
        for (const int version: ProtocolCodecRegistry::instance().getProtocolVersions()) {
            const PacketCodecContext context = contextFor(version);

            InventoryTransactionPacket transaction;
            transaction.mActions.resize(100);
            require(!refused<InventoryTransactionPacket>(encode(transaction, context), context),
                    "100 inventory actions were refused");
            transaction.mActions.resize(101);
            require(refused<InventoryTransactionPacket>(encode(transaction, context), context),
                    "101 inventory actions were read");

            InventoryTransactionPacket unknown;
            unknown.mTransactionType = (InventoryTransactionType) 5;
            require(refused<InventoryTransactionPacket>(encode(unknown, context), context),
                    "an unknown transaction was read");

            ServerboundPackSettingChangePacket setting;
            setting.mPackSettingName = std::string(128, 'a');
            require(!refused<ServerboundPackSettingChangePacket>(encode(setting, context), context),
                    "a setting name of 128 characters was refused");
            setting.mPackSettingName += 'a';
            require(refused<ServerboundPackSettingChangePacket>(encode(setting, context), context),
                    "a setting name of 129 characters was read");
        }
    }

}

int main() {
    try {
        const PacketCodecContext context(gBlocks, gItems);
        testLayout(context);
        testLimits(context);
        testPackets();
    } catch (const std::exception &exception) {
        std::cerr << exception.what() << std::endl;
        return 1;
    }

    std::cout << "Packet labels passed" << std::endl;
    return 0;
}
