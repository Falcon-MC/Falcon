#include "World/Level/Storage/SaveJournal.h"

#include "Core/Debug/BedrockLog.h"
#include "Server/ServerPaths.h"
#include "World/Level/Storage/LevelStorage.h"
#include "World/Level/Storage/PlayerDataProvider.h"
#include "World/Level/Storage/WorldChangeRecords.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include <leveldb/db.h>
#include <leveldb/iterator.h>
#include <leveldb/write_batch.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {
    namespace fs = std::filesystem;

    // one host per process: chunk workers can read block actors during a save
    std::mutex writerMutex;
    std::shared_future<void> pending;
    std::shared_future<void> pendingWorlds;
    std::shared_ptr<const SaveTransaction::PlayerFiles> pendingPlayers;

    // indexed by the first read that needs it
    struct PendingWorld {
        const leveldb::DB *mDb = nullptr;
        std::shared_ptr<const leveldb::WriteBatch> mBatch;
        std::once_flag mIndexed;
        WorldChangeIndex mIndex;
    };
    std::vector<std::shared_ptr<PendingWorld>> pendingChanges;

    bool isRunning(const std::shared_future<void> &write) {
        return write.valid() && write.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
    }

    std::string playerKey(const std::string &path) {
        return fs::path(path).lexically_relative(ServerPaths::resolve("players")).generic_string();
    }

    void check(const leveldb::Status &status) {
        if (!status.ok())
            throw std::runtime_error("Save journal: " + status.ToString());
    }

    std::shared_ptr<leveldb::DB> openJournal(bool create) {
        leveldb::Options options;
        options.create_if_missing = create;
        options.paranoid_checks = true;
        options.compression = leveldb::kZlibRawCompression;
        leveldb::DB *db = nullptr;
        check(leveldb::DB::Open(options, ServerPaths::file("save-journal"), &db));
        return std::shared_ptr<leveldb::DB>(db);
    }

    void syncBatch(leveldb::DB &database, leveldb::WriteBatch &batch) {
        leveldb::WriteOptions options;
        options.sync = true;
        check(database.Write(options, &batch));
    }

    bool validPlayer(const std::string &key) {
        if (!key.ends_with(".dat"))
            return false;
        const std::string name = key.substr(0, key.size() - 4);
        if (!name.starts_with("accounts/"))
            return PlayerDataProvider::isSafeName(name);
        return PlayerDataProvider::validXuid(name.substr(9));
    }

    fs::path temporaryOf(fs::path path) {
        path += ".tmp";
        return path;
    }

    bool writeTemporary(const fs::path &path, const std::string &data) {
#ifdef _WIN32
        FILE *file = _wfopen(temporaryOf(path).c_str(), L"wb");
#else
        FILE *file = std::fopen(temporaryOf(path).c_str(), "wb");
#endif
        if (file == nullptr)
            return false;
        bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size() && std::fflush(file) == 0;
#ifdef _WIN32
        written = written && _commit(_fileno(file)) == 0;
#else
        written = written && fsync(fileno(file)) == 0;
#endif
        return std::fclose(file) == 0 && written;
    }

    bool installTemporary(const fs::path &path) {
#ifdef _WIN32
        return MoveFileExW(temporaryOf(path).c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)
               != 0;
#else
        fs::rename(temporaryOf(path), path);
        return true;
#endif
    }

    bool syncDirectory([[maybe_unused]] const fs::path &path) {
#ifdef _WIN32
        return true;
#else
        const int directory = open(path.c_str(), O_RDONLY | O_DIRECTORY);
        if (directory < 0)
            return false;
        const bool synced = fsync(directory) == 0;
        close(directory);
        return synced;
#endif
    }

    // files synced at the same time share a commit of the file system: one by one, a hard disk takes about 70 ms each
    const size_t PLAYER_WRITERS = 16;

    void installPlayers(const std::map<std::string, std::string> &players) {
        const fs::path root = ServerPaths::resolve("players");
        std::vector<std::pair<fs::path, const std::string *>> files;
        std::set<fs::path> directories;
        for (const auto &[key, data]: players) {
            files.emplace_back(root / key, &data);
            directories.insert(files.back().first.parent_path());
        }
        for (const fs::path &directory: directories)
            fs::create_directories(directory);

        std::vector<std::future<void>> writers;
        const size_t width = std::min(PLAYER_WRITERS, files.size());
        for (size_t first = 0; first < width; ++first) {
            writers.push_back(std::async(std::launch::async, [&files, first, width]() {
                for (size_t index = first; index < files.size(); index += width) {
                    const auto &[path, data] = files[index];
                    if (!writeTemporary(path, *data))
                        throw std::runtime_error("Could not write saved player " + path.filename().string());
                }
            }));
        }
        for (std::future<void> &writer: writers)
            writer.get();

        for (const auto &[path, data]: files) {
            if (!installTemporary(path))
                throw std::runtime_error("Could not install saved player " + path.filename().string());
        }
        for (const fs::path &directory: directories) {
            if (!syncDirectory(directory))
                throw std::runtime_error("Could not sync the saved players");
        }
    }

}

bool SaveTransaction::addPlayer(const std::string &path, std::string data) {
    const std::string key = playerKey(path);
    return validPlayer(key) && mPlayers.emplace(key, std::move(data)).second;
}

bool SaveTransaction::addWorld(const LevelStorage &storage, std::shared_ptr<leveldb::WriteBatch> batch) {
    const fs::path root = fs::path(storage.mPath).parent_path();
    const std::string name = root.filename().string();
    if (!WorldManager::isValidName(name) || root.parent_path() != ServerPaths::resolve("worlds"))
        return false;
    auto &world = mWorlds[name];
    if (!world.mDb)
        world = {storage.mFilterPolicy, storage.mBlockCache, storage.mDb, std::move(batch)};
    else if (world.mDb == storage.mDb)
        world.mBatch->Append(*batch);
    else
        return false;
    return true;
}

std::function<void()> SaveJournal::sBeforeWrite;

void SaveTransaction::write(leveldb::DB &journal, const PlayerFiles &players, std::promise<void> &worldsWritten) {
    leveldb::WriteBatch worldCleanup;
    leveldb::WriteBatch cleanup;
    {
        leveldb::WriteBatch records;
        records.Put("version", "1");
        cleanup.Delete("version");
        for (const auto &[name, world]: mWorlds)
            check(recordWorldChanges(name, *world.mBatch, records, worldCleanup));
        for (const auto &[key, data]: players) {
            records.Put("p" + key, data);
            cleanup.Delete("p" + key);
        }
        for (const auto &[key, value]: mPluginChanges) {
            if (value)
                records.Put("d" + key, *value);
            else
                records.Delete("d" + key);
        }
        syncBatch(journal, records);
    }
    applyWorlds();
    // the worlds are written to again from here: a recovery must not put these older values back
    if (!mWorlds.empty())
        syncBatch(journal, worldCleanup);
    worldsWritten.set_value();
    installPlayers(players);
    syncBatch(journal, cleanup);
}

void SaveTransaction::writeDirectly(const PlayerFiles &players, std::promise<void> &worldsWritten) {
    applyWorlds();
    worldsWritten.set_value();
    installPlayers(players);
}

void SaveTransaction::applyWorlds() {
    // only final values and deletions: replaying a partially applied save is idempotent
    for (const auto &[name, world]: mWorlds)
        syncBatch(*world.mDb, *world.mBatch);
}

void SaveJournal::recover() {
    if (!fs::exists(ServerPaths::resolve("save-journal")))
        return;

    const auto journal = openJournal(false);
    leveldb::ReadOptions options;
    options.verify_checksums = true;
    std::unique_ptr<leveldb::Iterator> it(journal->NewIterator(options));
    // plugin data sorts before the transient player, version and world records
    it->Seek("p");
    if (!it->Valid()) {
        check(it->status());
        return;
    }

    SaveTransaction transaction;
    leveldb::WriteBatch cleanup;
    bool version = false;
    for (; it->Valid(); it->Next()) {
        const std::string key = it->key().ToString();
        const std::string value = it->value().ToString();
        cleanup.Delete(key);
        if (key == "version" && value == "1") {
            version = true;
        } else if (key.starts_with("p") && validPlayer(key.substr(1)) && !value.empty()) {
            transaction.mPlayers.emplace(key.substr(1), value);
        } else if (key.starts_with("w") && key.find('\0') != std::string::npos) {
            const size_t split = key.find('\0');
            const std::string name = key.substr(1, split - 1);
            const std::string target = key.substr(split + 1);
            auto &world = transaction.mWorlds[name];
            if (!world.mDb) {
                LevelStorage storage;
                if (!WorldManager::exists(name) || !fs::exists(ServerPaths::resolve("worlds") / name / "db" / "CURRENT")
                    || !storage.open(WorldManager::getWorldsDirectory(), name))
                    throw std::runtime_error("Could not recover saved world " + name);
                world = {storage.mFilterPolicy, storage.mBlockCache, storage.mDb,
                         std::make_shared<leveldb::WriteBatch>()};
            }
            if (value == "-")
                world.mBatch->Delete(target);
            else if (value.starts_with("+"))
                world.mBatch->Put(target, value.substr(1));
            else
                throw std::runtime_error("Invalid world save operation");
        } else {
            throw std::runtime_error("Invalid save journal record");
        }
    }
    check(it->status());
    if (!version)
        throw std::runtime_error("Missing save journal version");
    it.reset();
    transaction.applyWorlds();
    installPlayers(transaction.mPlayers);
    syncBatch(*journal, cleanup);
    LOG_INFO(LogAreaID::Server, "Recovered an interrupted save");
}

leveldb::DB &SaveJournal::_database() {
    if (!mDatabase) {
        mDatabase = openJournal(true);
        std::string version;
        const auto status = mDatabase->Get(leveldb::ReadOptions(), "version", &version);
        if (!status.IsNotFound()) {
            mDatabase.reset();
            check(status);
            throw std::runtime_error("An interrupted save requires recovery before writing");
        }
    }
    return *mDatabase;
}

SaveJournal::~SaveJournal() {
    try {
        finish();
    } catch (const std::exception &error) {
        LOG_ERROR(LogAreaID::Server, "Save journal failure: %s", error.what());
    }
}

void SaveJournal::waitForWrites() {
    std::shared_future<void> writer;
    {
        std::lock_guard lock(writerMutex);
        writer = pending;
    }
    if (writer.valid())
        writer.wait();
}

void SaveJournal::waitForWorlds() {
    std::shared_future<void> worlds;
    {
        std::lock_guard lock(writerMutex);
        worlds = pendingWorlds;
    }
    if (worlds.valid())
        worlds.wait();
}

bool SaveJournal::isWritingWorlds() {
    std::lock_guard lock(writerMutex);
    return isRunning(pendingWorlds);
}

void SaveJournal::waitForPlayer(const std::string &path) {
    {
        std::lock_guard lock(writerMutex);
        if (!pendingPlayers || !pendingPlayers->contains(playerKey(path)))
            return;
    }
    waitForWrites();
}

bool SaveJournal::readPendingWorld(const leveldb::DB &world, const std::string &key,
                                   std::optional<std::string> &value) {
    std::shared_ptr<PendingWorld> changes;
    {
        std::lock_guard lock(writerMutex);
        if (!isRunning(pendingWorlds))
            return false;
        for (const std::shared_ptr<PendingWorld> &candidate: pendingChanges) {
            if (candidate->mDb == &world)
                changes = candidate;
        }
    }
    if (!changes)
        return false;

    std::call_once(changes->mIndexed, [&] { check(indexWorldChanges(*changes->mBatch, changes->mIndex)); });
    const auto found = changes->mIndex.find(key);
    if (found == changes->mIndex.end())
        return false;
    value.reset();
    if (found->second)
        value.emplace(*found->second);
    return true;
}

std::optional<std::string> SaveJournal::readPendingPlayer(const std::string &path) {
    std::shared_ptr<const SaveTransaction::PlayerFiles> players;
    {
        std::lock_guard lock(writerMutex);
        if (!isRunning(pending))
            return std::nullopt;
        players = pendingPlayers;
    }
    if (!players)
        return std::nullopt;
    const auto found = players->find(playerKey(path));
    return found == players->end() ? std::nullopt : std::optional<std::string>(found->second);
}

void SaveJournal::finish(bool wait) {
    if (mFailure)
        std::rethrow_exception(mFailure);
    if (!mWriter.valid() || (!wait && mWriter.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
        return;
    try {
        mWriter.get();
    } catch (...) {
        mFailure = std::current_exception();
    }
    {
        std::lock_guard lock(writerMutex);
        pending = {};
        pendingWorlds = {};
        pendingPlayers.reset();
        pendingChanges.clear();
        mWriter = {};
    }
    if (mFailure)
        std::rethrow_exception(mFailure);
}

void SaveJournal::finishWorlds() {
    std::shared_future<void> worlds;
    {
        std::lock_guard lock(writerMutex);
        worlds = pendingWorlds;
    }
    if (!worlds.valid())
        return;
    worlds.wait();
    // the writer holds the reason of a broken promise
    try {
        worlds.get();
    } catch (const std::future_error &) {
        finish();
        throw;
    }
}

void SaveJournal::commit(SaveTransaction transaction, bool wait, bool journaled) {
    finish();
    journaled = journaled || !transaction.mPluginChanges.empty();
    _database();
    {
        std::lock_guard lock(writerMutex);
        const auto players = std::make_shared<const SaveTransaction::PlayerFiles>(std::move(transaction.mPlayers));
        pendingPlayers = players;
        pendingChanges.clear();
        for (const auto &[name, world]: transaction.mWorlds) {
            auto changes = std::make_shared<PendingWorld>();
            changes->mDb = world.mDb.get();
            changes->mBatch = world.mBatch;
            pendingChanges.push_back(std::move(changes));
        }
        std::promise<void> worldsWritten;
        pendingWorlds = worldsWritten.get_future().share();
        // a write that fails early breaks the promise: the ones waiting for the worlds go on
        mWriter = std::async(std::launch::async, [db = mDatabase, journaled, players, save = std::move(transaction),
                                                  worlds = std::move(worldsWritten)]() mutable {
                      std::promise<void> written = std::move(worlds);
                      SaveTransaction snapshot = std::move(save);
                      if (sBeforeWrite)
                          sBeforeWrite();
                      if (journaled)
                          snapshot.write(*db, *players, written);
                      else
                          snapshot.writeDirectly(*players, written);
                  }).share();
        pending = mWriter;
    }
    if (wait)
        finish();
}

std::optional<std::string> SaveJournal::read(const std::string &key) {
    finish();
    std::string value;
    leveldb::ReadOptions options;
    options.verify_checksums = true;
    const auto status = _database().Get(options, "d" + key, &value);
    if (status.IsNotFound())
        return std::nullopt;
    check(status);
    return value;
}
