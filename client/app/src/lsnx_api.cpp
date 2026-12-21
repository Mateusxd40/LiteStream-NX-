// LiteStream NX: client for the PC data server.
#include "lsnx_api.hpp"
#include "Settings.hpp"
#include <curl/curl.h>
#include <cstdio>
#ifdef __SWITCH__
#include <switch.h>
#endif
#include <fstream>
#include <mutex>

namespace lsnx {

static const int PORT = 47970;
static std::mutex pin_mutex;

static std::string pin_path() { return Settings::instance().working_dir() + "/lsnx_pin.txt"; }

std::string host() {
    auto hosts = Settings::instance().hosts();
    for (auto& h : hosts) {
        auto a = h.preferred_address();
        if (!a.empty()) return a;
    }
    return "";
}

std::string pin() {
    std::lock_guard<std::mutex> g(pin_mutex);
    std::ifstream f(pin_path());
    std::string p;
    if (f) std::getline(f, p);
    while (!p.empty() && (p.back() == '\r' || p.back() == '\n' || p.back() == ' ')) p.pop_back();
    return p;
}

void set_pin(const std::string& p) {
    std::lock_guard<std::mutex> g(pin_mutex);
    std::ofstream f(pin_path(), std::ios::trunc);
    f << p;
}

static size_t write_cb(char* ptr, size_t size, size_t n, void* user) {
    static_cast<std::string*>(user)->append(ptr, size * n);
    return size * n;
}

static Reply request(const std::string& path, bool is_post) {
    Reply r;
    std::string h = host();
    if (h.empty()) { r.error = "Nenhum PC pareado. Adicione o PC primeiro."; return r; }
    std::string url = "http://" + h + ":" + std::to_string(PORT) + path;
    CURL* curl = curl_easy_init();
    if (!curl) { r.error = "Falha ao iniciar a rede."; return r; }
    std::string data;
    std::string pin_header = "X-LSNX-Pin: " + pin();
    struct curl_slist* headers = curl_slist_append(nullptr, pin_header.c_str());
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &data);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (is_post) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
    }
    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK) {
        r.error = "O PC não respondeu. Abra o LiteStream NX no PC e clique em Executar.";
        return r;
    }
    r.status = (int)status;
    r.raw = data;
    r.body = nlohmann::json::parse(data, nullptr, false);
    if (r.body.is_discarded()) r.body = nullptr;
    if (r.status == 401) r.error = "PIN errado. Veja o PIN na tela do LiteStream NX no PC.";
    else if (r.status == 429) r.error = "Muitas tentativas com PIN errado. Aguarde 1 minuto.";
    else if (!r.ok()) r.error = r.body.is_object() ? r.body.value("error", std::string("Erro no PC.")) : "Erro no PC.";
    return r;
}

void log(const std::string& msg) {
    static std::mutex m;
    static bool first = true;
    std::lock_guard<std::mutex> lock(m);
    FILE* f = std::fopen("sdmc:/switch/LiteStream-NX/lsnx_log.txt", first ? "w" : "a");
    first = false;
    if (!f) return;
#ifdef __SWITCH__
    unsigned long ms = (unsigned long)(armTicksToNs(armGetSystemTick()) / 1000000ULL);
#else
    unsigned long ms = 0;
#endif
    std::fprintf(f, "%lu %s\n", ms, msg.c_str());
    std::fclose(f);
}

Reply get(const std::string& path) { return request(path, false); }
Reply post(const std::string& path) { return request(path, true); }

static std::string fmt1(double v) {
    char b[32];
    std::snprintf(b, sizeof(b), v >= 100 ? "%.0f" : "%.1f", v);
    std::string s = b;
    for (auto& c : s) if (c == '.') c = ',';
    return s;
}

std::string bytes(double b) {
    if (b <= 0) return "0 B";
    const char* u[] = {"B", "KB", "MB", "GB", "TB"};
    int i = 0;
    while (b >= 1024 && i < 4) { b /= 1024; i++; }
    return fmt1(b) + " " + u[i];
}

std::string speed(double bps) { return bytes(bps) + "/s"; }

std::string eta(long long s) {
    if (s < 0) return "--";
    if (s < 60) return std::to_string(s) + " s";
    long long m = s / 60;
    if (m < 60) return std::to_string(m) + " min";
    char b[32];
    std::snprintf(b, sizeof(b), "%lld h %02lld min", m / 60, m % 60);
    return b;
}

std::string percent(double p) { return std::to_string((int)(p * 100 + 0.5)) + "%"; }

}
