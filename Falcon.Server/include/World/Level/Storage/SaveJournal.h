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

    void applyWorlds();
    void write(leveldb::DB &journal, std::promise<void> &worldsWritten);
    void writeDirectly(std::promise<void> &worldsWritten);
};

class SaveJournal {
public:
    SaveJournal() = default;
    SaveJournal(const SaveJournal &) = delete;
    SaveJournal &operator=(const SaveJournal &) = delete;
    ~SaveJournal();
    static void recover();
    static void waitForWrites();
    // the worlds are written first: their readers and writers do not wait for the player files
    static void waitForWorlds();
    // only when the save being written holds this file
    static void waitForPlayer(const std::string &path);

    void finish(bool wait = true);
    // the worlds, and the journal when the save uses it, are on the disk; throws when they are not
    void finishWorlds();
    bool isWriting() const {
        return mWriter.valid();
    }
    static bool isWritingWorlds();
    // plugin changes are only stored in the journal: a save holding some always uses it
    void commit(SaveTransaction transaction, bool wait, bool journaled = true);
    std::optional<std::string> read(const std::string &key);

private:
    leveldb::DB &_database();

    std::shared_ptr<leveldb::DB> mDatabase;
    std::shared_future<void> mWriter;
    std::exception_ptr mFailure;
};
