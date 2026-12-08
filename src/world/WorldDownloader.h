#pragma once
#include "core/Types.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ─────────────────────────────────────────────────────────────
//  WorldDownloader.h  –  sorgt dafür, dass die Welt-Datei da ist
//
//  Sucht die Datei an den Kandidaten-Pfaden (zuerst neben dem Spiel).
//  Fehlt sie, wird sie einmalig aus dem GitHub-Release geladen und an
//  den ersten beschreibbaren Ort gelegt. Läuft im Hintergrund-Thread.
// ─────────────────────────────────────────────────────────────

namespace wg {

class WorldDownloader {
public:
    enum class State { Checking, Downloading, Ready, Failed };

    ~WorldDownloader();

    void start(std::vector<std::string> candidatePaths, std::string url);

    [[nodiscard]] State state() const { return m_state.load(); }
    [[nodiscard]] f32   progress() const { return m_progress.load(); }   // 0..1
    [[nodiscard]] f64   downloadedMB() const { return m_bytes.load() / 1e6; }
    [[nodiscard]] std::string path()  const;
    [[nodiscard]] std::string error() const;

private:
    void run();
    bool download(const std::string& target);
    static bool looksValid(const std::string& path);

    std::vector<std::string> m_candidates;
    std::string m_url;
    std::thread m_thread;

    std::atomic<State> m_state{ State::Checking };
    std::atomic<f32>   m_progress{ 0.f };
    std::atomic<u64>   m_bytes{ 0 };
    std::atomic<bool>  m_abort{ false };

    mutable std::mutex m_mutex;
    std::string m_path, m_error;

    friend int wgCurlProgress(void*, long long, long long, long long, long long);
};

} // namespace wg
