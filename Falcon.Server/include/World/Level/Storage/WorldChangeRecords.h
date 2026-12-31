#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace leveldb {
    class Status;
    class WriteBatch;
}

// adds each change of a world's batch to the records of the save journal, and its removal to the cleanup
leveldb::Status recordWorldChanges(const std::string &world, const leveldb::WriteBatch &changes,
                                   leveldb::WriteBatch &records, leveldb::WriteBatch &cleanup);

// what a batch leaves at each key, nothing for a deletion; the views point into the batch
using WorldChangeIndex = std::unordered_map<std::string_view, std::optional<std::string_view>>;

leveldb::Status indexWorldChanges(const leveldb::WriteBatch &changes, WorldChangeIndex &index);
