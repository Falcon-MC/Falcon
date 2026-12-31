#pragma once

#include <exception>
#include <functional>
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
    // the content of each player file, by its path under players/
    using PlayerFiles = std::map<std::string, std::string>;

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
    PlayerFiles mPlayers;

    void applyWorlds();
    void write(leveldb::DB &journal, const PlayerFiles &players, std::promise<void> &worldsWritten);
    void writeDirectly(const PlayerFiles &players, std::promise<void> &worldsWritten);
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

    // what the save being written puts in this world at a key, read from memory instead of waiting for the disk:
    // false when it holds nothing for it, an empty value when it deletes it
    static bool readPendingWorld(const leveldb::DB &world, const std::string &key, std::optional<std::string> &value);
    static std::optional<std::string> readPendingPlayer(const std::string &path);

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
    friend class SaveJournalProbe;

    leveldb::DB &_database();

    // run by the writer before it touches the disk: tests hold a save there, as a slow disk does
    static std::function<void()> sBeforeWrite;

    std::shared_ptr<leveldb::DB> mDatabase;
    std::shared_future<void> mWriter;
    std::exception_ptr mFailure;
};
