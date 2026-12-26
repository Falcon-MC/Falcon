#pragma once

#include <string>

namespace leveldb {
    class Status;
    class WriteBatch;
}

// adds each change of a world's batch to the records of the save journal, and its removal to the cleanup
leveldb::Status recordWorldChanges(const std::string &world, const leveldb::WriteBatch &changes,
                                   leveldb::WriteBatch &records, leveldb::WriteBatch &cleanup);
