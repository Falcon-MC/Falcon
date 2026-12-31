#pragma once

#include "Core/NBT/Tag.h"
#include "Core/Utility/BinaryStream.h"

#include <string>

enum class NbtVariant : int {
    BigEndian = 0,
    LittleEndian = 1,
    Network = 2
};

class NbtTagLimitException : public BinaryDataException {
public:
    NbtTagLimitException() : BinaryDataException("NBT holds too many tags") {
    }
};

class NbtIo {
public:
    // the game reads and writes this deep: a bundle in a bundle in a shulker box is already past 16
    static const int MAX_DEPTH = 512;

    static Tag readTag(ReadOnlyBinaryStream &stream, NbtVariant variant, std::string *outRootName = nullptr);

    static void writeTag(BinaryStream &stream, const Tag &tag, NbtVariant variant,
                         const std::string &rootName = std::string());

    static Tag readValue(ReadOnlyBinaryStream &stream, Tag::Type type, NbtVariant variant, int maxDepth = MAX_DEPTH);

    static void writeValue(BinaryStream &stream, const Tag &tag, NbtVariant variant, int maxDepth = MAX_DEPTH);
};
