#include "WorldDownloader.h"
#include "core/Log.h"

#include <curl/curl.h>

#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace wg {

int wgCurlProgress(void* user, long long total, long long now, long long, long long) {
    auto* self = static_cast<WorldDownloader*>(user);
    self->m_bytes.store((u64)now);
    if (total > 0) self->m_progress.store((f32)((f64)now / (f64)total));
    return self->m_abort.load() ? 1 : 0;   // != 0 bricht den Download ab
}

namespace {
size_t writeToFile(void* data, size_t size, size_t n, void* f) {
    return std::fwrite(data, size, n, static_cast<FILE*>(f));
}
} // namespace

WorldDownloader::~WorldDownloader() {
    m_abort = true;   // Spiel wird beendet → laufenden Download abbrechen
    if (m_thread.joinable()) m_thread.join();
}

void WorldDownloader::start(std::vector<std::string> candidatePaths, std::string url) {
    if (m_thread.joinable()) m_thread.join();   // erneut starten (z. B. veraltete Welt ersetzen)
    m_candidates = std::move(candidatePaths);
    m_url = std::move(url);
    m_state = State::Checking;
    m_progress = 0.f;
    m_thread = std::thread([this] { run(); });
}

std::string WorldDownloader::path() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_path;
}

std::string WorldDownloader::error() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_error;
}

bool WorldDownloader::looksValid(const std::string& p) {
    std::error_code ec;
    if (!fs::exists(p, ec) || fs::file_size(p, ec) < 64) return false;
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    char magic[4] = {};
    size_t n = std::fread(magic, 1, 4, f);
    std::fclose(f);
    return n == 4 && std::memcmp(magic, "WGW2", 4) == 0;
}

void WorldDownloader::run() {
    // 1. Schon vorhanden?
    for (const auto& p : m_candidates) {
        if (looksValid(p)) {
            WG_LOG_INFO("Welt gefunden: %s", p.c_str());
            { std::lock_guard<std::mutex> lk(m_mutex); m_path = p; }
            m_progress = 1.f;
            m_state = State::Ready;
            return;
        }
    }

    // 2. Herunterladen, an den ersten beschreibbaren Ort
    m_state = State::Downloading;
    for (const auto& p : m_candidates) {
        if (m_abort) break;
        if (download(p)) {
            { std::lock_guard<std::mutex> lk(m_mutex); m_path = p; }
            m_progress = 1.f;
            m_state = State::Ready;
            return;
        }
    }
    m_state = State::Failed;
}

bool WorldDownloader::download(const std::string& target) {
    std::error_code ec;
    fs::create_directories(fs::path(target).parent_path(), ec);
    const std::string part = target + ".part";
    FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) {
        WG_LOG_WARN("Nicht beschreibbar: %s", target.c_str());
        return false;
    }

    WG_LOG_INFO("Lade Welt: %s -> %s", m_url.c_str(), target.c_str());
    CURL* curl = curl_easy_init();
    char errbuf[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(curl, CURLOPT_URL, m_url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);      // GitHub leitet weiter
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "WorldGame/0.1");
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);  // abbrechen, wenn
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);     // 30 s fast nichts kommt
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeToFile);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, f);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, wgCurlProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
    CURLcode rc = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    std::fclose(f);

    if (rc != CURLE_OK || !looksValid(part)) {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_error = rc != CURLE_OK ? (errbuf[0] ? errbuf : curl_easy_strerror(rc))
                                 : "Heruntergeladene Datei ist keine Welt-Datei";
        WG_LOG_ERROR("Download fehlgeschlagen: %s", m_error.c_str());
        fs::remove(part, ec);
        return false;
    }
    fs::rename(part, target, ec);
    if (ec) {
        WG_LOG_ERROR("Umbenennen fehlgeschlagen: %s", ec.message().c_str());
        fs::remove(part, ec);
        return false;
    }
    WG_LOG_INFO("Welt gespeichert: %s (%.1f MB)", target.c_str(), downloadedMB());
    return true;
}

} // namespace wg
