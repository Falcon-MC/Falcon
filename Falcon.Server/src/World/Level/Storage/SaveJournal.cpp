#include "World/Level/Storage/SaveJournal.h"

#include "Core/Debug/BedrockLog.h"
#include "Server/ServerPaths.h"
#include "World/Level/Storage/LevelStorage.h"
#include "World/Level/Storage/PlayerDataProvider.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <utility>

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

    bool replacePlayer(const fs::path &path, const std::string &data) {
        fs::create_directories(path.parent_path());
        fs::path temporary = path;
        temporary += ".tmp";
#ifdef _WIN32
        FILE *file = _wfopen(temporary.c_str(), L"wb");
#else
        FILE *file = std::fopen(temporary.c_str(), "wb");
#endif
        if (file == nullptr)
            return false;
        bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size() && std::fflush(file) == 0;
#ifdef _WIN32
        written = written && _commit(_fileno(file)) == 0;
#else
        written = written && fsync(fileno(file)) == 0;
#endif
        if (std::fclose(file) != 0 || !written)
            return false;
#ifdef _WIN32
        return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
        fs::rename(temporary, path);
        const int directory = open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY);
        if (directory < 0)
            return false;
        const bool synced = fsync(directory) == 0;
        close(directory);
        return synced;
#endif
    }

    struct RedoWriter : leveldb::WriteBatch::Handler {
        RedoWriter(const std::string &world, leveldb::WriteBatch &records, leveldb::WriteBatch &cleanup)
                : mPrefix("w" + world + '\0'), mRecords(records), mCleanup(cleanup) {}

        void Put(const leveldb::Slice &key, const leveldb::Slice &value) override {
            const std::string record = mPrefix + key.ToString();
            mRecords.Put(record, "+" + value.ToString());
            mCleanup.Delete(record);
        }

        void Delete(const leveldb::Slice &key) override {
            const std::string record = mPrefix + key.ToString();
            mRecords.Put(record, "-");
            mCleanup.Delete(record);
        }

        std::string mPrefix;
        leveldb::WriteBatch &mRecords;
        leveldb::WriteBatch &mCleanup;
    };
}

bool SaveTransaction::addPlayer(const std::string &path, std::string data) {
    const std::string key = fs::path(path).lexically_relative(ServerPaths::resolve("players")).generic_string();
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

void SaveTransaction::write(leveldb::DB &journal) {
    leveldb::WriteBatch cleanup;
    {
        leveldb::WriteBatch records;
        records.Put("version", "1");
        cleanup.Delete("version");
        for (const auto &[name, world]: mWorlds) {
            RedoWriter writer(name, records, cleanup);
            check(world.mBatch->Iterate(&writer));
        }
        for (const auto &[key, data]: mPlayers) {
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
    apply(journal, cleanup);
}

void SaveTransaction::apply(leveldb::DB &journal, leveldb::WriteBatch &cleanup) {
    // only final values and deletions: replaying a partially applied save is idempotent
    for (const auto &[name, world]: mWorlds)
        syncBatch(*world.mDb, *world.mBatch);
    for (const auto &[key, data]: mPlayers) {
        if (!replacePlayer(ServerPaths::resolve("players") / key, data))
            throw std::runtime_error("Could not install saved player " + key);
    }
    syncBatch(journal, cleanup);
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
    transaction.apply(*journal, cleanup);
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
        mWriter = {};
    }
    if (mFailure)
        std::rethrow_exception(mFailure);
}

void SaveJournal::commit(SaveTransaction transaction, bool wait) {
    finish();
    _database();
    {
        std::lock_guard lock(writerMutex);
        mWriter = std::async(std::launch::async, [db = mDatabase, save = std::move(transaction)]() mutable {
                      SaveTransaction snapshot = std::move(save);
                      snapshot.write(*db);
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
