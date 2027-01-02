#pragma once

#include "Core/NBT/NbtIo.h"
#include "Core/Utility/BinaryDataException.h"
#include "Protocol/ItemCodec.h"
#include "Protocol/Packet.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <utility>

// what a FALCON_FIELD label may say; its names are only visible inside the label
namespace PacketRules {

    enum class Wire {
        Bool,
        Byte,
        SignedByte,
        LShort,
        LInt,
        LLong,
        LFloat,
        VarInt,
        UVarInt,
        VarLong,
        UVarLong,
        String,
        Vector2f,
        Vector3f,
        BlockPosition,
        Uuid,
        // network variant
        Nbt,
        Item,
        // a type with labels of its own, or with write(stream) and read(stream)
        Struct,
        // an array length, then each entry as a Struct
        List,
        // read and written by the two functions of a Codec
        Custom
    };

    enum class RuleKind {
        Condition,
        Prefix,
        Limit,
        Codec
    };

    // only when another field, read before, holds one of these values
    template<typename Member, typename Value, size_t Count>
    struct When {
        static constexpr RuleKind KIND = RuleKind::Condition;

        Member mMember;
        Value mValues[Count];

        template<typename... Values>
        constexpr When(Member member, Values... values) : mMember(member), mValues{values...} {}

        template<typename T>
        bool applies(const T &self, const ProtocolCapabilities &) const {
            for (const Value &value: mValues)
                if (self.*mMember == value)
                    return true;
            return false;
        }
    };

    template<typename Member, typename Value, typename... Values>
    When(Member, Value, Values...) -> When<Member, Value, 1 + sizeof...(Values)>;

    // only for the versions that have it
    struct Since {
        static constexpr RuleKind KIND = RuleKind::Condition;

        bool ProtocolCapabilities::*mCapability;

        template<typename T>
        bool applies(const T &, const ProtocolCapabilities &capabilities) const {
            return capabilities.*mCapability;
        }
    };

    // behind a flag telling whether it is there, kept in another field
    template<typename Flag>
    struct Optional {
        static constexpr RuleKind KIND = RuleKind::Prefix;

        Flag mFlag;

        template<typename T>
        bool write(const T &self, BinaryStream &stream, const PacketCodecContext &) const {
            stream.putOptionalPresent(self.*mFlag);
            return self.*mFlag;
        }

        template<typename T>
        bool read(T &self, ReadOnlyBinaryStream &stream, const PacketCodecContext &) const {
            return self.*mFlag = stream.getOptionalPresent();
        }
    };

    template<typename Flag>
    Optional(Flag) -> Optional<Flag>;

    // behind an extra "true" for the versions with mDoubledPresence
    struct DoubledPresence {
        static constexpr RuleKind KIND = RuleKind::Prefix;

        template<typename T>
        bool write(const T &, BinaryStream &stream, const PacketCodecContext &context) const {
            if (context.getCapabilities().mDoubledPresence)
                stream.putBool(true);
            return true;
        }

        template<typename T>
        bool read(T &, ReadOnlyBinaryStream &stream, const PacketCodecContext &context) const {
            if (context.getCapabilities().mDoubledPresence && !stream.getBool())
                throw BinaryDataException("A field that is always sent is missing");
            return true;
        }
    };

    // in characters of UTF-8, as the protocol documentation counts them
    struct MaxLength {
        static constexpr RuleKind KIND = RuleKind::Limit;

        size_t mMaximum;

        bool fits(size_t bytes) const {
            return bytes <= mMaximum * 4;
        }

        bool allows(const std::string &value) const {
            size_t characters = 0;
            for (const char byte: value)
                characters += ((unsigned char) byte & 0xC0) != 0x80;
            return characters <= mMaximum;
        }
    };

    struct MaxCount {
        static constexpr RuleKind KIND = RuleKind::Limit;

        size_t mMaximum;

        bool fits(size_t count) const {
            return count <= mMaximum;
        }

        template<typename Container>
        bool allows(const Container &value) const {
            return value.size() <= mMaximum;
        }
    };

    template<typename Value, size_t Count>
    struct OneOf {
        static constexpr RuleKind KIND = RuleKind::Limit;

        Value mValues[Count];

        template<typename... Values>
        constexpr OneOf(Values... values) : mValues{values...} {}

        bool allows(const Value &value) const {
            for (const Value &allowed: mValues)
                if (value == allowed)
                    return true;
            return false;
        }
    };

    template<typename Value, typename... Values>
    OneOf(Value, Values...) -> OneOf<Value, 1 + sizeof...(Values)>;

    // both ends included; a NaN is never in range
    template<typename Value>
    struct Range {
        static constexpr RuleKind KIND = RuleKind::Limit;

        Value mMinimum;
        Value mMaximum;

        bool allows(const Value &value) const {
            return value >= mMinimum && value <= mMaximum;
        }
    };

    template<typename Value>
    Range(Value, Value) -> Range<Value>;

    // write(stream, context, value) and read(stream, context, outValue), or the same with the whole packet
    template<typename Write, typename Read>
    struct Codec {
        static constexpr RuleKind KIND = RuleKind::Codec;

        Write mWrite;
        Read mRead;
    };

    template<typename Write, typename Read>
    Codec(Write, Read) -> Codec<Write, Read>;

}

// reads and writes the FALCON_FIELD labels of a type, in the order of their lines; all of it is settled at compile time
class PacketFields {
public:
    static constexpr int MAX_LINE = 512;

    // a label answers for its line and the ones below: asking with a line gives the closest label above it
    template<int Number, typename = void>
    struct Line : Line<Number - 1> {};

    template<typename Unused>
    struct Line<0, Unused> {};

    template<typename T>
    static void write(const T &self, BinaryStream &stream, const PacketCodecContext &context) {
        _writeUpTo<T, MAX_LINE>(self, stream, context);
    }

    template<typename T>
    static void read(T &self, ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
        _readUpTo<T, MAX_LINE>(self, stream, context);
    }

    template<typename... Rules>
    static constexpr PacketRules::Wire wireOf(PacketRules::Wire wire, const Rules &...) {
        return wire;
    }

    template<PacketRules::Wire Type, typename T, typename Value, typename... Rules>
    static void writeField(const T &self, const Value &value, BinaryStream &stream, const PacketCodecContext &context,
                           PacketRules::Wire, const Rules &...rules) {
        if (!(_applies(rules, self, context) && ...) || !(_writePrefix(rules, self, stream, context) && ...))
            return;

        if constexpr (Type == PacketRules::Wire::Custom) {
            static_assert(((Rules::KIND == PacketRules::RuleKind::Codec) + ... + 0) == 1, "Wire::Custom takes a Codec");
            (_writeCodec(rules, self, value, stream, context), ...);
        } else {
            _put<Type>(value, stream, context);
        }
    }

    template<PacketRules::Wire Type, typename T, typename Value, typename... Rules>
    static void readField(T &self, Value &value, const char *name, ReadOnlyBinaryStream &stream,
                          const PacketCodecContext &context, PacketRules::Wire, const Rules &...rules) {
        if (!(_applies(rules, self, context) && ...) || !(_readPrefix(rules, self, stream, context) && ...))
            return;

        if constexpr (Type == PacketRules::Wire::String || Type == PacketRules::Wire::List) {
            // refused before anything is allocated
            const size_t start = stream.getOffset();
            const uint32_t length = stream.getUnsignedVarInt();
            stream.setOffset(start);
            if (!(_fits(rules, length) && ...))
                _refuse(name);
        }

        if constexpr (Type == PacketRules::Wire::Custom) {
            static_assert(((Rules::KIND == PacketRules::RuleKind::Codec) + ... + 0) == 1, "Wire::Custom takes a Codec");
            (_readCodec(rules, self, value, stream, context), ...);
        } else {
            _get<Type>(value, name, stream, context);
        }

        if (!(_allows(rules, value) && ...))
            _refuse(name);
    }

private:
    template<typename T, int Number, typename = void>
    struct LabelAbove {
        using Type = void;
    };

    template<typename T, int Number>
    struct LabelAbove<T, Number, std::void_t<decltype(T::_label(Line<Number>()))>> {
        using Type = decltype(T::_label(Line<Number>()));
    };

    template<typename T>
    static constexpr bool IS_LABELLED = !std::is_void_v<typename LabelAbove<T, MAX_LINE>::Type>;

    template<typename T, int Number>
    static void _writeUpTo(const T &self, BinaryStream &stream, const PacketCodecContext &context) {
        using Label = typename LabelAbove<T, Number>::Type;
        if constexpr (!std::is_void_v<Label>) {
            _writeUpTo<T, Label::LINE - 1>(self, stream, context);
            Label::write(self, stream, context);
        }
    }

    template<typename T, int Number>
    static void _readUpTo(T &self, ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
        using Label = typename LabelAbove<T, Number>::Type;
        if constexpr (!std::is_void_v<Label>) {
            _readUpTo<T, Label::LINE - 1>(self, stream, context);
            Label::read(self, stream, context);
        }
    }

    [[noreturn]] static void _refuse(const char *name) {
        throw BinaryDataException(std::string(name) + " holds a value that is not allowed");
    }

    template<typename Rule, typename T>
    static bool _applies(const Rule &rule, const T &self, const PacketCodecContext &context) {
        if constexpr (Rule::KIND == PacketRules::RuleKind::Condition)
            return rule.applies(self, context.getCapabilities());
        else
            return true;
    }

    template<typename Rule, typename T>
    static bool _writePrefix(const Rule &rule, const T &self, BinaryStream &stream, const PacketCodecContext &context) {
        if constexpr (Rule::KIND == PacketRules::RuleKind::Prefix)
            return rule.write(self, stream, context);
        else
            return true;
    }

    template<typename Rule, typename T>
    static bool _readPrefix(const Rule &rule, T &self, ReadOnlyBinaryStream &stream,
                            const PacketCodecContext &context) {
        if constexpr (Rule::KIND == PacketRules::RuleKind::Prefix)
            return rule.read(self, stream, context);
        else
            return true;
    }

    template<typename Rule>
    static bool _fits(const Rule &rule, size_t length) {
        if constexpr (std::is_same_v<Rule, PacketRules::MaxLength> || std::is_same_v<Rule, PacketRules::MaxCount>)
            return rule.fits(length);
        else
            return true;
    }

    template<typename Rule, typename Value>
    static bool _allows(const Rule &rule, const Value &value) {
        if constexpr (Rule::KIND == PacketRules::RuleKind::Limit)
            return rule.allows(value);
        else
            return true;
    }

    template<typename Rule, typename T, typename Value>
    static void _writeCodec(const Rule &rule, const T &self, const Value &value, BinaryStream &stream,
                            const PacketCodecContext &context) {
        if constexpr (Rule::KIND == PacketRules::RuleKind::Codec) {
            if constexpr (std::is_invocable_v<decltype(rule.mWrite), BinaryStream &, const PacketCodecContext &,
                                              const Value &>)
                rule.mWrite(stream, context, value);
            else
                rule.mWrite(stream, context, self);
        }
    }

    template<typename Rule, typename T, typename Value>
    static void _readCodec(const Rule &rule, T &self, Value &value, ReadOnlyBinaryStream &stream,
                           const PacketCodecContext &context) {
        if constexpr (Rule::KIND == PacketRules::RuleKind::Codec) {
            if constexpr (std::is_invocable_v<decltype(rule.mRead), ReadOnlyBinaryStream &, const PacketCodecContext &,
                                              Value &>)
                rule.mRead(stream, context, value);
            else
                rule.mRead(stream, context, self);
        }
    }

    template<typename Value>
    static void _putStruct(const Value &value, BinaryStream &stream, const PacketCodecContext &context) {
        if constexpr (IS_LABELLED<Value>)
            write(value, stream, context);
        else
            value.write(stream);
    }

    template<typename Value>
    static void _getStruct(Value &value, ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
        if constexpr (IS_LABELLED<Value>)
            read(value, stream, context);
        else
            value.read(stream);
    }

    template<PacketRules::Wire Type, typename Value>
    static void _put(const Value &value, BinaryStream &stream, const PacketCodecContext &context) {
        using PacketRules::Wire;

        if constexpr (Type == Wire::Bool)
            stream.putBool(value);
        else if constexpr (Type == Wire::Byte || Type == Wire::SignedByte)
            stream.putByte((unsigned char) value);
        else if constexpr (Type == Wire::LShort)
            stream.putLShort((uint16_t) value);
        else if constexpr (Type == Wire::LInt)
            stream.putLInt((uint32_t) value);
        else if constexpr (Type == Wire::LLong)
            stream.putLLong((uint64_t) value);
        else if constexpr (Type == Wire::LFloat)
            stream.putLFloat(value);
        else if constexpr (Type == Wire::VarInt)
            stream.putVarInt((int32_t) value);
        else if constexpr (Type == Wire::UVarInt)
            stream.putUnsignedVarInt((uint32_t) value);
        else if constexpr (Type == Wire::VarLong)
            stream.putVarLong((int64_t) value);
        else if constexpr (Type == Wire::UVarLong)
            stream.putUnsignedVarLong((uint64_t) value);
        else if constexpr (Type == Wire::String)
            stream.putString(value);
        else if constexpr (Type == Wire::Vector2f)
            stream.putVector2f(value);
        else if constexpr (Type == Wire::Vector3f)
            stream.putVector3f(value);
        else if constexpr (Type == Wire::BlockPosition)
            stream.putBlockPosition(value);
        else if constexpr (Type == Wire::Uuid)
            stream.putUuid(value);
        else if constexpr (Type == Wire::Nbt)
            NbtIo::writeTag(stream, value, NbtVariant::Network);
        else if constexpr (Type == Wire::Item)
            ItemCodec::writeNetworkItemStackDescriptor(stream, context, value);
        else if constexpr (Type == Wire::Struct)
            _putStruct(value, stream, context);
        else if constexpr (Type == Wire::List) {
            stream.putArrayLength((uint32_t) value.size());
            for (const auto &entry: value)
                _putStruct(entry, stream, context);
        }
    }

    // a number the field is too small for is refused, not cut: 256 in a byte would pass for 0
    template<typename Value, typename Number>
    static void _assign(Value &value, Number number, const char *name) {
        value = (Value) number;
        if ((Number) value != number)
            _refuse(name);
    }

    template<PacketRules::Wire Type, typename Value>
    static void _get(Value &value, const char *name, ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {
        using PacketRules::Wire;

        if constexpr (Type == Wire::Bool)
            value = stream.getBool();
        else if constexpr (Type == Wire::Byte)
            _assign(value, stream.getByte(), name);
        else if constexpr (Type == Wire::SignedByte)
            _assign(value, stream.getSignedByte(), name);
        else if constexpr (Type == Wire::LShort)
            _assign(value, stream.getLShort(), name);
        else if constexpr (Type == Wire::LInt)
            _assign(value, stream.getLInt(), name);
        else if constexpr (Type == Wire::LLong)
            _assign(value, stream.getLLong(), name);
        else if constexpr (Type == Wire::LFloat)
            value = stream.getLFloat();
        else if constexpr (Type == Wire::VarInt)
            _assign(value, stream.getVarInt(), name);
        else if constexpr (Type == Wire::UVarInt)
            _assign(value, stream.getUnsignedVarInt(), name);
        else if constexpr (Type == Wire::VarLong)
            _assign(value, stream.getVarLong(), name);
        else if constexpr (Type == Wire::UVarLong)
            _assign(value, stream.getUnsignedVarLong(), name);
        else if constexpr (Type == Wire::String)
            value = stream.getString();
        else if constexpr (Type == Wire::Vector2f)
            value = stream.getVector2f();
        else if constexpr (Type == Wire::Vector3f)
            value = stream.getVector3f();
        else if constexpr (Type == Wire::BlockPosition)
            value = stream.getBlockPosition();
        else if constexpr (Type == Wire::Uuid)
            value = stream.getUuid();
        else if constexpr (Type == Wire::Nbt)
            value = NbtIo::readTag(stream, NbtVariant::Network);
        else if constexpr (Type == Wire::Item)
            value = ItemCodec::readNetworkItemStackDescriptor(stream, context);
        else if constexpr (Type == Wire::Struct)
            _getStruct(value, stream, context);
        else if constexpr (Type == Wire::List) {
            const uint32_t count = stream.getArrayLength();
            value.clear();
            value.reserve(count);
            for (uint32_t i = 0; i < count; i++) {
                typename Value::value_type entry;
                _getStruct(entry, stream, context);
                value.push_back(std::move(entry));
            }
        }
    }
};

// a type whose fields carry labels, for Wire::Struct and Wire::List: struct Entry : Labelled<Entry>
template<typename T>
struct Labelled {
    using Self = T;
};

// a packet whose fields carry labels: class TextPacket : public LabelledPacket<TextPacket>
template<typename T>
class LabelledPacket : public Packet {
public:
    using Self = T;

    void write(BinaryStream &stream, const PacketCodecContext &context) const override {
        PacketFields::write(static_cast<const T &>(*this), stream, context);
    }

    void read(ReadOnlyBinaryStream &stream, const PacketCodecContext &context) override {
        PacketFields::read(static_cast<T &>(*this), stream, context);
    }
};

#define FALCON_FIELD_JOIN_(left, right) left##right
#define FALCON_FIELD_JOIN(left, right) FALCON_FIELD_JOIN_(left, right)

// above a field: how it goes on the wire, then its rules. Limits are checked on what is read, not on what is written.
// A field sent at another place for some values of a packet takes a second label there
#define FALCON_FIELD(member, ...) FALCON_FIELD_AT(FALCON_FIELD_JOIN(Label_, __LINE__), member, __VA_ARGS__)

#define FALCON_FIELD_AT(label, member, ...)                                                                            \
    struct label {                                                                                                     \
        static constexpr int LINE = __LINE__;                                                                          \
        static_assert(LINE <= PacketFields::MAX_LINE, "FALCON_FIELD is below PacketFields::MAX_LINE");                 \
                                                                                                                       \
        static void write(const Self &self, BinaryStream &stream, const PacketCodecContext &context) {                 \
            using namespace PacketRules;                                                                               \
            PacketFields::writeField<PacketFields::wireOf(__VA_ARGS__)>(self, self.member, stream, context,            \
                                                                        __VA_ARGS__);                                  \
        }                                                                                                              \
                                                                                                                       \
        static void read(Self &self, ReadOnlyBinaryStream &stream, const PacketCodecContext &context) {                \
            using namespace PacketRules;                                                                               \
            PacketFields::readField<PacketFields::wireOf(__VA_ARGS__)>(self, self.member, #member, stream, context,    \
                                                                       __VA_ARGS__);                                   \
        }                                                                                                              \
    };                                                                                                                 \
    static label _label(PacketFields::Line<label::LINE>);
