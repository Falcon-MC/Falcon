#include "World/Level/Storage/WorldChangeRecords.h"

#include <cstring>

#include <leveldb/slice.h>
#include <leveldb/status.h>
#include <leveldb/write_batch.h>

namespace {
    class RecordWriter : public leveldb::WriteBatch::Handler {
    public:
        RecordWriter(const std::string &world, leveldb::WriteBatch &records, leveldb::WriteBatch &cleanup)
                : mKey("w" + world + '\0'), mPrefixSize(mKey.size()), mRecords(records), mCleanup(cleanup) {}

        void Put(const leveldb::Slice &key, const leveldb::Slice &value) override {
            const size_t size = 1 + value.size();
            if (mChange.size() < size)
                mChange.resize(size);
            std::memcpy(mChange.data() + 1, value.data(), value.size());
            _record(key, leveldb::Slice(mChange.data(), size));
        }

        void Delete(const leveldb::Slice &key) override {
            _record(key, "-");
        }

    private:
        void _record(const leveldb::Slice &key, const leveldb::Slice &change) {
            const size_t size = mPrefixSize + key.size();
            if (mKey.size() < size)
                mKey.resize(size);
            std::memcpy(mKey.data() + mPrefixSize, key.data(), key.size());
            const leveldb::Slice record(mKey.data(), size);
            mRecords.Put(record, change);
            mCleanup.Delete(record);
        }

        std::string mKey;
        const size_t mPrefixSize;
        std::string mChange = "+";
        leveldb::WriteBatch &mRecords;
        leveldb::WriteBatch &mCleanup;
    };

    class ChangeIndexer : public leveldb::WriteBatch::Handler {
    public:
        explicit ChangeIndexer(WorldChangeIndex &index) : mIndex(index) {}

        void Put(const leveldb::Slice &key, const leveldb::Slice &value) override {
            mIndex[std::string_view(key.data(), key.size())] = std::string_view(value.data(), value.size());
        }

        void Delete(const leveldb::Slice &key) override {
            mIndex[std::string_view(key.data(), key.size())] = std::nullopt;
        }

    private:
        WorldChangeIndex &mIndex;
    };
}

leveldb::Status recordWorldChanges(const std::string &world, const leveldb::WriteBatch &changes,
                                   leveldb::WriteBatch &records, leveldb::WriteBatch &cleanup) {
    RecordWriter writer(world, records, cleanup);
    return changes.Iterate(&writer);
}

leveldb::Status indexWorldChanges(const leveldb::WriteBatch &changes, WorldChangeIndex &index) {
    ChangeIndexer indexer(index);
    return changes.Iterate(&indexer);
}
