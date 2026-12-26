#pragma once

#include <exception>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>

class LevelStorage;
namespace leveldb {
    class Cache;
    class DB;
    class FilterPolicy;
    class WriteBatch;
}

class SaveTransaction {
public:
    bool addPlayer(const std::string &path, std::string data);
    bool addWorld(const LevelStorage &storage, std::shared_ptr<leveldb::WriteBatch> batch);

    // namespaced by the calling plugin before reaching storage
    std::map<std::string, std::optional<std::string>> mPluginChanges;

private:
    friend class SaveJournal;
    struct WorldWrite {
        std::shared_ptr<const leveldb::FilterPolicy> mFilter;
        std::shared_ptr<leveldb::Cache> mCache;
        std::shared_ptr<leveldb::DB> mDb;
        std::shared_ptr<leveldb::WriteBatch> mBatch;
    };

    std::map<std::string, WorldWrite> mWorlds;
    std::map<std::string, std::string> mPlayers;

    void apply(leveldb::DB &journal, leveldb::WriteBatch &cleanup);
    void write(leveldb::DB &journal);
};

class SaveJournal {
public:
    SaveJournal() = default;
    SaveJournal(const SaveJournal &) = delete;
    SaveJournal &operator=(const SaveJournal &) = delete;
    ~SaveJournal();
    static void recover();
    static void waitForWrites();

    void finish(bool wait = true);
    void commit(SaveTransaction transaction, bool wait);
    std::optional<std::string> read(const std::string &key);

private:
    leveldb::DB &_database();

    std::shared_ptr<leveldb::DB> mDatabase;
    std::shared_future<void> mWriter;
    std::exception_ptr mFailure;
};
