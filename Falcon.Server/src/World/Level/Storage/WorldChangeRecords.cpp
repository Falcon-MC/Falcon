#include "World/Level/Storage/WorldChangeRecords.h"

#include <leveldb/slice.h>
#include <leveldb/status.h>
#include <leveldb/write_batch.h>

namespace {
    class RecordWriter : public leveldb::WriteBatch::Handler {
    public:
        RecordWriter(const std::string &world, leveldb::WriteBatch &records, leveldb::WriteBatch &cleanup)
                : mPrefix("w" + world + '\0'), mRecords(records), mCleanup(cleanup) {}

        void Put(const leveldb::Slice &key, const leveldb::Slice &value) override {
            _record(key, "+" + value.ToString());
        }

        void Delete(const leveldb::Slice &key) override {
            _record(key, "-");
        }

    private:
        void _record(const leveldb::Slice &key, const std::string &change) {
            const std::string record = mPrefix + key.ToString();
            mRecords.Put(record, change);
            mCleanup.Delete(record);
        }

        std::string mPrefix;
        leveldb::WriteBatch &mRecords;
        leveldb::WriteBatch &mCleanup;
    };
}

leveldb::Status recordWorldChanges(const std::string &world, const leveldb::WriteBatch &changes,
                                   leveldb::WriteBatch &records, leveldb::WriteBatch &cleanup) {
    RecordWriter writer(world, records, cleanup);
    return changes.Iterate(&writer);
}
