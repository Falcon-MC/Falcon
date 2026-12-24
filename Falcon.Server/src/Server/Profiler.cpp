#include "Server/Profiler.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Threading/ThreadName.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace {
    const char *SECTION_NAMES[(int) ProfilerSection::Count] = {"Console commands",
                                                               "Network drain",
                                                               "LevelChunk drain",
                                                               "Fluid physics",
                                                               "Player tick",
                                                               "LevelChunk streaming",
                                                               "Block actors",
                                                               "Item actors",
                                                               "Announcement",
                                                               "Fluid broadcast",
                                                               "Redstone",
                                                               "Actor physics",
                                                               "Actor environment",
                                                               "Actor projectiles",
                                                               "Actor persistence",
                                                               "Sky light",
                                                               "Weather",
                                                               "Network pump io",
                                                               "Network connection",
                                                               "Network decode",
                                                               "Network handle packet",
                                                               "Fire",
                                                               "LevelChunk population",
                                                               "Random ticks",
                                                               "Precipitation",
                                                               "Tick preparation",
                                                               "Plugins and tick callbacks",
                                                               "Network events",
                                                               "Overworld maintenance",
                                                               "Actor AI and updates",
                                                               "Actor and player visibility",
                                                               "Chunk unloads",
                                                               "Other dimensions",
                                                               "Natural spawning",
                                                               "Pack functions and scripts",
                                                               "Client maintenance",
                                                               "Tick accounting"};

    const char *SECTION_COLORS[(int) ProfilerSection::Count] = {
            "#8b8b8b", "#4f9df7", "#7b61ff", "#00b8d4", "#ffb020", "#2dd4a7", "#f2622e", "#e0567c",
            "#9aa4b2", "#c084fc", "#e02f2f", "#5ed36a", "#37a86b", "#8fd94f", "#d98c00", "#7cc4ff",
            "#a0a0ff", "#1f6feb", "#79b8ff", "#b392f0", "#f97583", "#ff7043", "#00c2a8",
            "#99ca68", "#5caee6", "#858fc3", "#b392f0", "#79b8ff", "#5ed36a", "#37a86b",
            "#ffb020", "#d98c00", "#7b61ff", "#8fd94f", "#00b8d4", "#f97583", "#9aa4b2"};

    double threadCpuMs() {
#ifdef _WIN32
        FILETIME created{}, exited{}, kernel{}, user{};
        if (GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) {
            const auto milliseconds = [](FILETIME value) {
                const uint64_t ticks = (uint64_t{value.dwHighDateTime} << 32) | value.dwLowDateTime;
                return static_cast<double>(ticks) / 10000.0;
            };
            return milliseconds(kernel) + milliseconds(user);
        }
#elif defined(CLOCK_THREAD_CPUTIME_ID)
        timespec time{};
        if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) == 0)
            return static_cast<double>(time.tv_sec) * 1000.0 + static_cast<double>(time.tv_nsec) / 1000000.0;
#endif
        return -1.0;
    }

    bool createDirectory(const std::string &path) {
#ifdef _WIN32
        return _mkdir(path.c_str()) == 0 || errno == EEXIST;
#else
        return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST;
#endif
    }

    std::string timestampSuffix() {
        const std::time_t now = std::time(nullptr);
        std::tm parts{};
#ifdef _WIN32
        localtime_s(&parts, &now);
#else
        localtime_r(&now, &parts);
#endif

        char buffer[32];
        std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &parts);
        return std::string(buffer);
    }

    std::string escapeHtml(const std::string &value) {
        std::string result;
        result.reserve(value.size());

        for (char character: value) {
            switch (character) {
                case '&':
                    result += "&amp;";
                    break;
                case '<':
                    result += "&lt;";
                    break;
                case '>':
                    result += "&gt;";
                    break;
                case '"':
                    result += "&quot;";
                    break;
                default:
                    result.push_back(character);
                    break;
            }
        }

        return result;
    }

    std::string formatNumber(double value, int precision = 2) {
        std::ostringstream stream;
        stream << std::fixed << std::setprecision(precision) << value;
        return stream.str();
    }
}

const char *getProfilerSectionName(ProfilerSection section) {
    const int index = (int) section;
    if (index < 0 || index >= (int) ProfilerSection::Count)
        return "Unknown";

    return SECTION_NAMES[index];
}

ProfilerScopedSection::ProfilerScopedSection(Profiler &profiler, ProfilerSection section, bool active)
        : mProfiler(profiler), mSection(section), mActive(active) {
    if (mActive)
        mProfiler.beginSection(mSection);
}

ProfilerScopedSection::~ProfilerScopedSection() {
    if (mActive)
        mProfiler.endSection(mSection);
}

void Profiler::start(int64_t tick) {
    mActive = true;
    mTickStarted = false;
    mStartTick = tick;
    mStartTime = std::chrono::steady_clock::now();
    mSamples.clear();
    mSectionStack.clear();
    mPlayers.clear();
    mCurrent = ProfilerTickSample();
    mMetricsStart = WorldGenMetrics::snapshot();
}

void Profiler::beginTick(int64_t tick, std::chrono::steady_clock::time_point start) {
    if (!mActive || mSamples.size() >= MAX_SAMPLES)
        return;

    mCurrent = ProfilerTickSample();
    mCurrent.mTick = tick;
    mTickStart = start;
    mTickCpuStartMs = threadCpuMs();
    mSectionStack.clear();
    mTickStarted = true;
}

void Profiler::endTick(uint32_t playerCount, uint32_t loadedChunks, uint32_t pendingChunkTasks, uint32_t fluidProcessed,
                       uint32_t fluidScheduled) {
    if (!mActive || !mTickStarted || mSamples.size() >= MAX_SAMPLES)
        return;

    mCurrent.mTotalMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - mTickStart).count();
    const double cpuEndMs = threadCpuMs();
    if (mTickCpuStartMs >= 0.0 && cpuEndMs >= mTickCpuStartMs)
        mCurrent.mThreadCpuMs = cpuEndMs - mTickCpuStartMs;
    mTickStarted = false;
    mCurrent.mPlayerCount = playerCount;
    mCurrent.mLoadedChunks = loadedChunks;
    mCurrent.mPendingChunkTasks = pendingChunkTasks;
    mCurrent.mFluidProcessed = fluidProcessed;
    mCurrent.mFluidScheduled = fluidScheduled;

    if (mSamples.empty())
        mFirstSampleStart = mTickStart;
    mLastSampleStart = mTickStart;
    mSamples.push_back(mCurrent);
}

void Profiler::beginSection(ProfilerSection section) {
    if (!mActive || !mTickStarted)
        return;

    const auto now = std::chrono::steady_clock::now();
    if (!mSectionStack.empty()) {
        mCurrent.mSectionMs[(int) mSectionStack.back()] +=
                std::chrono::duration<double, std::milli>(now - mSectionStart).count();
    }
    mSectionStack.push_back(section);
    mSectionStart = now;
}

void Profiler::endSection(ProfilerSection section) {
    if (!mActive || !mTickStarted || mSectionStack.empty() || mSectionStack.back() != section)
        return;

    const auto now = std::chrono::steady_clock::now();
    mCurrent.mSectionMs[(int) section] += std::chrono::duration<double, std::milli>(now - mSectionStart).count();
    mSectionStack.pop_back();
    mSectionStart = now;
}

void Profiler::recordPlayer(const std::string &name, double milliseconds, uint32_t chunksSent) {
    if (!mActive)
        return;

    auto [entry, inserted] = mPlayers.try_emplace(name);
    ProfilerPlayerStats &stats = entry->second;
    if (inserted)
        stats.mName = name;
    stats.mTotalMs += milliseconds;
    stats.mTicks++;
    stats.mChunksSent += chunksSent;

    if (milliseconds > stats.mPeakMs)
        stats.mPeakMs = milliseconds;
}

Profiler::~Profiler() {
    if (mWriterThread.joinable())
        mWriterThread.join();
}

bool Profiler::stop(const std::string &directory, std::string &outPath, std::string &outError) {
    if (!mActive) {
        outError = "The profiler is not running";
        return false;
    }

    mActive = false;
    mStopTime = std::chrono::steady_clock::now();

    if (mSamples.empty()) {
        outError = "No tick was recorded";
        return false;
    }

    if (!createDirectory(directory)) {
        outError = "Could not create the directory " + directory;
        return false;
    }

    const std::string path = directory + "/profile-" + timestampSuffix() + ".html";

    ReportSnapshot snapshot;
    snapshot.mStartTick = mStartTick;
    snapshot.mStartTime = mStartTime;
    snapshot.mStopTime = mStopTime;
    snapshot.mFirstSampleStart = mFirstSampleStart;
    snapshot.mLastSampleStart = mLastSampleStart;
    snapshot.mSamples = std::move(mSamples);
    snapshot.mPlayers = std::move(mPlayers);
    snapshot.mMetricsStart = mMetricsStart;
    snapshot.mMetricsEnd = WorldGenMetrics::snapshot();

    if (mWriterThread.joinable())
        mWriterThread.join();

    // report formatting and disk write run off the tick thread so stopping the profiler does not spike MSPT
    mWriterThread = std::thread([snapshot = std::move(snapshot), path]() {
        falcon::setCurrentThreadName("Falcon-ProfOut");
        std::ofstream file(path.c_str(), std::ios::binary);
        if (!file.is_open()) {
            LOG_ERROR(LogAreaID::Server, "Profiler could not write %s", path.c_str());
            return;
        }
        const std::string report = _buildReport(snapshot);
        file.write(report.data(), (std::streamsize) report.size());
        file.close();
        if (!file)
            LOG_ERROR(LogAreaID::Server, "Profiler could not finish writing %s", path.c_str());
    });

    outPath = path;
    return true;
}

std::string Profiler::_buildReport(const ReportSnapshot &snapshot) {
    const double durationSeconds = std::chrono::duration<double>(snapshot.mStopTime - snapshot.mStartTime).count();

    double totalMs = 0.0;
    double peakMs = 0.0;
    double minMs = snapshot.mSamples.front().mTotalMs;
    double sectionTotals[(int) ProfilerSection::Count] = {};
    double sectionPeaks[(int) ProfilerSection::Count] = {};
    uint32_t peakPending = 0;

    for (const ProfilerTickSample &sample: snapshot.mSamples) {
        totalMs += sample.mTotalMs;
        peakMs = std::max(peakMs, sample.mTotalMs);
        minMs = std::min(minMs, sample.mTotalMs);
        peakPending = std::max(peakPending, sample.mPendingChunkTasks);

        for (int i = 0; i < (int) ProfilerSection::Count; ++i) {
            sectionTotals[i] += sample.mSectionMs[i];
            sectionPeaks[i] = std::max(sectionPeaks[i], sample.mSectionMs[i]);
        }
    }

    std::vector<const ProfilerTickSample *> slowest;
    slowest.reserve(snapshot.mSamples.size());
    for (const ProfilerTickSample &sample: snapshot.mSamples)
        slowest.push_back(&sample);

    std::sort(slowest.begin(), slowest.end(), [](const ProfilerTickSample *left, const ProfilerTickSample *right) {
        return left->mTotalMs > right->mTotalMs;
    });

    const auto percentile = [&slowest](double fraction) {
        const double rank = (1.0 - fraction) * (double) (slowest.size() - 1);
        const size_t index = (size_t) rank;
        const size_t next = std::min(index + 1, slowest.size() - 1);
        return std::lerp(slowest[index]->mTotalMs, slowest[next]->mTotalMs, rank - (double) index);
    };

    const double sampleCount = (double) snapshot.mSamples.size();
    const double averageMs = totalMs / sampleCount;
    const double sampledSeconds =
            std::chrono::duration<double>(snapshot.mLastSampleStart - snapshot.mFirstSampleStart).count();
    const double averageTps = sampledSeconds > 0.0 ? std::min(20.0, (sampleCount - 1.0) / sampledSeconds) : 0.0;
    const auto slowTicks = std::count_if(slowest.begin(), slowest.end(),
                                        [](const ProfilerTickSample *sample) { return sample->mTotalMs > 50.0; });

    std::vector<ProfilerPlayerStats> players;
    players.reserve(snapshot.mPlayers.size());
    for (const auto &entry: snapshot.mPlayers)
        players.push_back(entry.second);

    std::sort(players.begin(), players.end(), [](const ProfilerPlayerStats &left, const ProfilerPlayerStats &right) {
        return left.mTotalMs > right.mTotalMs;
    });

    std::vector<int> sectionOrder;
    for (int i = 0; i < (int) ProfilerSection::Count; ++i)
        sectionOrder.push_back(i);

    std::sort(sectionOrder.begin(), sectionOrder.end(),
              [&sectionTotals](int left, int right) { return sectionTotals[left] > sectionTotals[right]; });

    std::ostringstream out;

    out << "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
        << "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
        << "<title>Falcon profiler report</title><style>"
        << ":root{--bg:#0f1115;--panel:#171a21;--line:#242833;--text:#e6e9ef;--muted:#9aa4b2;--good:#2dd4a7;"
        << "--warn:#ffb020;--bad:#f2622e;}"
        << "*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);"
        << "font-family:ui-sans-serif,system-ui,'Segoe UI',Roboto,sans-serif;line-height:1.5}"
        << ".wrap{max-width:1180px;margin:0 auto;padding:32px 20px 64px}"
        << "h1{font-size:26px;margin:0 0 4px}h2{font-size:17px;margin:32px 0 12px;font-weight:600}"
        << ".sub{color:var(--muted);font-size:14px;margin-bottom:24px}"
        << ".cards{display:grid;grid-template-columns:repeat(auto-fit,minmax(168px,1fr));gap:12px}"
        << ".card{background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:14px 16px}"
        << ".card .k{color:var(--muted);font-size:12px;text-transform:uppercase;letter-spacing:.05em}"
        << ".card .v{font-size:22px;font-weight:600;margin-top:4px;font-variant-numeric:tabular-nums}"
        << ".panel{background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:16px;overflow-x:auto}"
        << "table{width:100%;border-collapse:collapse;font-size:14px;min-width:520px}"
        << "th,td{text-align:left;padding:9px 10px;border-bottom:1px solid var(--line)}"
        << "th{color:var(--muted);font-weight:600;font-size:12px;text-transform:uppercase;letter-spacing:.04em}"
        << "td.n,th.n{text-align:right;font-variant-numeric:tabular-nums}"
        << "tr:last-child td{border-bottom:none}"
        << ".sw{display:inline-block;width:10px;height:10px;border-radius:2px;margin-right:8px;vertical-align:middle}"
        << ".bar{height:6px;border-radius:3px;background:var(--line);overflow:hidden;margin-top:6px}"
        << ".bar>i{display:block;height:100%}"
        << ".good{color:var(--good)}.warn{color:var(--warn)}.bad{color:var(--bad)}"
        << ".legend{display:flex;flex-wrap:wrap;gap:14px;margin-top:12px;font-size:13px;color:var(--muted)}"
        << "</style></head><body><div class=\"wrap\">";

    out << "<h1>Falcon profiler report</h1>"
        << "<div class=\"sub\">" << formatNumber(durationSeconds, 1) << " s &middot; " << snapshot.mSamples.size()
        << " ticks recorded &middot; starting at tick " << snapshot.mStartTick << "</div>";

    const char *msptClass = averageMs < 35.0 ? "good" : (averageMs < 50.0 ? "warn" : "bad");
    const char *tpsClass = averageTps > 19.5 ? "good" : (averageTps > 17.0 ? "warn" : "bad");

    out << "<div class=\"cards\">"
        << "<div class=\"card\"><div class=\"k\">Average TPS</div><div class=\"v " << tpsClass << "\">"
        << (sampledSeconds > 0.0 ? formatNumber(averageTps) : "N/A") << "</div></div>"
        << "<div class=\"card\"><div class=\"k\">Average MSPT</div><div class=\"v " << msptClass << "\">"
        << formatNumber(averageMs) << " ms</div></div>"
        << "<div class=\"card\"><div class=\"k\">p95 MSPT</div><div class=\"v\">" << formatNumber(percentile(0.95))
        << " ms</div></div>"
        << "<div class=\"card\"><div class=\"k\">p99 MSPT</div><div class=\"v\">" << formatNumber(percentile(0.99))
        << " ms</div></div>"
        << "<div class=\"card\"><div class=\"k\">Ticks over 50 ms</div><div class=\"v\">" << slowTicks
        << "</div></div>"
        << "<div class=\"card\"><div class=\"k\">Peak MSPT</div><div class=\"v\">" << formatNumber(peakMs)
        << " ms</div></div>"
        << "<div class=\"card\"><div class=\"k\">Lowest MSPT</div><div class=\"v\">" << formatNumber(minMs)
        << " ms</div></div>"
        << "<div class=\"card\"><div class=\"k\">Budget used</div><div class=\"v\">"
        << formatNumber(averageMs / 50.0 * 100.0, 1) << " %</div></div>"
        << "<div class=\"card\"><div class=\"k\">Peak chunk queue</div><div class=\"v\">" << peakPending
        << "</div></div>"
        << "</div>";

    out << "<h2>Tick duration</h2><div class=\"panel\">";

    const double chartMax = std::max(peakMs, 50.0) * 1.1;
    const double chartWidth = 1100.0;
    const double chartHeight = 260.0;

    out << "<svg viewBox=\"0 0 " << (int) chartWidth << " " << (int) chartHeight
        << "\" width=\"100%\" height=\"260\" preserveAspectRatio=\"none\">";

    const double budgetY = chartHeight - (50.0 / chartMax) * chartHeight;
    out << "<line x1=\"0\" y1=\"" << formatNumber(budgetY, 1) << "\" x2=\"" << (int) chartWidth << "\" y2=\""
        << formatNumber(budgetY, 1) << "\" stroke=\"#f2622e\" stroke-width=\"1\" stroke-dasharray=\"4 4\"/>";
    out << "<text x=\"6\" y=\"" << formatNumber(budgetY - 6.0, 1)
        << "\" fill=\"#f2622e\" font-size=\"11\">50 ms budget (20 TPS)</text>";

    out << "<polyline fill=\"none\" stroke=\"#4f9df7\" stroke-width=\"1.5\" points=\"";
    for (size_t i = 0; i < snapshot.mSamples.size(); ++i) {
        const double x = sampleCount <= 1.0 ? 0.0 : (double) i / (sampleCount - 1.0) * chartWidth;
        const double y = chartHeight - std::min(1.0, snapshot.mSamples[i].mTotalMs / chartMax) * chartHeight;
        out << formatNumber(x, 1) << "," << formatNumber(y, 1) << " ";
    }
    out << "\"/></svg>";

    out << "<div class=\"legend\"><span>Blue line: tick duration in milliseconds</span>"
        << "<span>Y axis peak: " << formatNumber(chartMax) << " ms</span></div></div>";

    out << "<h2>Where the time goes</h2><div class=\"panel\"><table>"
        << "<thead><tr><th>Section</th><th class=\"n\">Average</th><th class=\"n\">Peak</th>"
        << "<th class=\"n\">Total</th><th class=\"n\">Share</th></tr></thead><tbody>";

    for (int index: sectionOrder) {
        const double average = sectionTotals[index] / sampleCount;
        const double share = totalMs > 0.0 ? sectionTotals[index] / totalMs * 100.0 : 0.0;

        out << "<tr><td><span class=\"sw\" style=\"background:" << SECTION_COLORS[index] << "\"></span>"
            << escapeHtml(SECTION_NAMES[index]) << "</td>"
            << "<td class=\"n\">" << formatNumber(average, 3) << " ms</td>"
            << "<td class=\"n\">" << formatNumber(sectionPeaks[index], 3) << " ms</td>"
            << "<td class=\"n\">" << formatNumber(sectionTotals[index], 1) << " ms</td>"
            << "<td class=\"n\">" << formatNumber(share, 1) << " %"
            << "<div class=\"bar\"><i style=\"width:" << formatNumber(share, 1)
            << "%;background:" << SECTION_COLORS[index] << "\"></i></div></td></tr>";
    }

    const double accounted = std::max(
            0.0, totalMs - [&sectionTotals]() {
                double sum = 0.0;
                for (int i = 0; i < (int) ProfilerSection::Count; ++i)
                    sum += sectionTotals[i];
                return sum;
            }());

    out << "<tr><td><span class=\"sw\" style=\"background:#3a3f4b\"></span>Unaccounted</td>"
        << "<td class=\"n\">" << formatNumber(accounted / sampleCount, 3) << " ms</td>"
        << "<td class=\"n\">-</td>"
        << "<td class=\"n\">" << formatNumber(accounted, 1) << " ms</td>"
        << "<td class=\"n\">" << formatNumber(totalMs > 0.0 ? accounted / totalMs * 100.0 : 0.0, 1) << " %</td></tr>";

    out << "</tbody></table></div>";

    // deltas over the capture: workers and the cache run concurrently with the tick
    const WorldGenMetrics::Snapshot &metricsEnd = snapshot.mMetricsEnd;
    const uint64_t lookups = metricsEnd.mCacheLookups - snapshot.mMetricsStart.mCacheLookups;
    const uint64_t hits = metricsEnd.mCacheHits - snapshot.mMetricsStart.mCacheHits;
    const uint64_t cancelled = metricsEnd.mCancelledRequests - snapshot.mMetricsStart.mCancelledRequests;
    const uint64_t diskLoads = metricsEnd.mDiskLoads - snapshot.mMetricsStart.mDiskLoads;
    const uint64_t generations = metricsEnd.mGenerations - snapshot.mMetricsStart.mGenerations;
    const double loadMs = metricsEnd.mDiskLoadMs - snapshot.mMetricsStart.mDiskLoadMs;
    const double generateMs = metricsEnd.mGenerateMs - snapshot.mMetricsStart.mGenerateMs;

    const double cacheHitRate = lookups > 0 ? (double) hits / (double) lookups * 100.0 : 0.0;
    const double averageLoadMs = diskLoads > 0 ? loadMs / (double) diskLoads : 0.0;
    const double averageGenerateMs = generations > 0 ? generateMs / (double) generations : 0.0;

    out << "<h2>World generation</h2><div class=\"panel\"><table>"
        << "<thead><tr><th>Metric</th><th class=\"n\">Value</th></tr></thead><tbody>"
        << "<tr><td>Terrain cache hit rate</td><td class=\"n\">" << formatNumber(cacheHitRate, 1) << " % ("
        << hits << "/" << lookups << ")</td></tr>"
        << "<tr><td>Cancelled chunk requests</td><td class=\"n\">" << cancelled << "</td></tr>"
        << "<tr><td>Chunk loads from disk</td><td class=\"n\">" << diskLoads << " (avg "
        << formatNumber(averageLoadMs, 2) << " ms)</td></tr>"
        << "<tr><td>Chunk generations</td><td class=\"n\">" << generations << " (avg "
        << formatNumber(averageGenerateMs, 2) << " ms)</td></tr>"
        << "</tbody></table></div>";

    out << "<h2>Players</h2><div class=\"panel\">";

    if (players.empty()) {
        out << "<div class=\"sub\" style=\"margin:0\">No player was ticked during the capture.</div>";
    } else {
        out << "<table><thead><tr><th>Player</th><th class=\"n\">Total</th><th class=\"n\">Average / tick</th>"
            << "<th class=\"n\">Peak</th><th class=\"n\">Ticks</th><th class=\"n\">Chunks sent</th>"
            << "</tr></thead><tbody>";

        for (const ProfilerPlayerStats &player: players) {
            const double average = player.mTicks == 0 ? 0.0 : player.mTotalMs / (double) player.mTicks;

            out << "<tr><td>" << escapeHtml(player.mName) << "</td>"
                << "<td class=\"n\">" << formatNumber(player.mTotalMs, 1) << " ms</td>"
                << "<td class=\"n\">" << formatNumber(average, 3) << " ms</td>"
                << "<td class=\"n\">" << formatNumber(player.mPeakMs, 3) << " ms</td>"
                << "<td class=\"n\">" << player.mTicks << "</td>"
                << "<td class=\"n\">" << player.mChunksSent << "</td></tr>";
        }

        out << "</tbody></table>";
    }

    out << "</div>";

    out << "<h2>Slowest ticks</h2><div class=\"panel\"><table>"
        << "<thead><tr><th class=\"n\">Tick</th><th class=\"n\">Duration</th><th>Dominant section</th>"
        << "<th class=\"n\">Players</th><th class=\"n\">Chunks</th><th class=\"n\">LevelChunk queue</th>"
        << "<th class=\"n\">Fluid done</th><th class=\"n\">Fluid queue</th>"
        << "</tr></thead><tbody>";

    const size_t slowestCount = std::min<size_t>(15, slowest.size());
    for (size_t i = 0; i < slowestCount; ++i) {
        const ProfilerTickSample &sample = *slowest[i];

        int dominant = 0;
        double measuredMs = 0.0;
        for (int index = 0; index < (int) ProfilerSection::Count; ++index) {
            measuredMs += sample.mSectionMs[index];
            if (sample.mSectionMs[index] > sample.mSectionMs[dominant])
                dominant = index;
        }

        const double unaccountedMs = sample.mTotalMs - measuredMs;
        const bool unaccountedDominates = unaccountedMs > sample.mSectionMs[dominant];

        out << "<tr><td class=\"n\">" << sample.mTick << "</td>"
            << "<td class=\"n\">" << formatNumber(sample.mTotalMs, 2) << " ms</td>";

        if (unaccountedDominates) {
            out << "<td><span class=\"sw\" style=\"background:#ff2d55\"></span>Unaccounted ("
                << formatNumber(unaccountedMs, 2) << " ms)</td>";
        } else {
            out << "<td><span class=\"sw\" style=\"background:" << SECTION_COLORS[dominant] << "\"></span>"
                << escapeHtml(SECTION_NAMES[dominant]) << " (" << formatNumber(sample.mSectionMs[dominant], 2)
                << " ms)</td>";
        }

        out << "<td class=\"n\">" << sample.mPlayerCount << "</td>"
            << "<td class=\"n\">" << sample.mLoadedChunks << "</td>"
            << "<td class=\"n\">" << sample.mPendingChunkTasks << "</td>"
            << "<td class=\"n\">" << sample.mFluidProcessed << "</td>"
            << "<td class=\"n\">" << sample.mFluidScheduled << "</td></tr>";
    }

    out << "</tbody></table></div>";

    out << "<script id=\"falcon-tick-samples\" type=\"application/json\">{\"columns\":["
        << "\"tick\",\"wall_ms\",\"thread_cpu_ms\",\"players\",\"chunks\",\"pending_chunks\"";
    for (const char *name: SECTION_NAMES)
        out << ",\"" << name << "\"";
    out << "],\"ticks\":[" << std::fixed << std::setprecision(3);
    for (size_t index = 0; index < snapshot.mSamples.size(); ++index) {
        const auto &sample = snapshot.mSamples[index];
        if (index != 0)
            out << ',';
        out << '[' << sample.mTick << ',' << sample.mTotalMs << ',' << sample.mThreadCpuMs << ','
            << sample.mPlayerCount << ',' << sample.mLoadedChunks << ',' << sample.mPendingChunkTasks;
        for (double duration: sample.mSectionMs)
            out << ',' << duration;
        out << ']';
    }
    out << "]}</script></div></body></html>";

    return out.str();
}
