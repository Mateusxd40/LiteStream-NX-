// LiteStream NX: in-app updater. Reads the newest GitHub release, downloads the app files
// (lsnx-main, lsnx-romfs.bin, lsnx-control.nacp, lsnx-icon.jpg), checks each SHA-256 against
// lsnx-update.json and installs them over the running title (no NRO, no PC needed).
#include "lsnx_update.hpp"
#include "lsnx_build.hpp"
#include <borealis/extern/nlohmann/json.hpp>
#include <curl/curl.h>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <map>
#include <mbedtls/sha256.h>

int lsnxInstallSelf(const std::string& dir);

using namespace brls;
using json = nlohmann::json;

namespace {

// Direct links to the newest release: no GitHub API, so no 60-requests-per-hour limit.
const std::string LATEST = "https://github.com/Mateusxd40/LiteStream-NX-/releases/latest/download/";
const char* CA = "romfs:/lsnx/cacert.pem";
const char* DIR = "sdmc:/switch/LiteStream-NX/update";
const char* FILES[] = {"main", "romfs.bin", "control.nacp", "icon.jpg"};

struct Progress { std::atomic<long long> now{0}, total{0}, base{0}, all{0}; };

size_t to_string_cb(char* p, size_t s, size_t n, void* u) { static_cast<std::string*>(u)->append(p, s * n); return s * n; }
size_t to_file_cb(char* p, size_t s, size_t n, void* u) { return std::fwrite(p, s, n, static_cast<FILE*>(u)) * s; }
int progress_cb(void* u, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
    auto* p = static_cast<Progress*>(u);
    p->total = (long long)total; p->now = (long long)now;
    return 0;
}

CURL* make(const std::string& url) {
    CURL* c = curl_easy_init();
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, "LiteStream-NX-updater");
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_CAINFO, CA);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
    return c;
}

bool fetch(const std::string& url, std::string& out, std::string& err) {
    CURL* c = make(url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_string_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
    CURLcode rc = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    if (rc == CURLE_HTTP_RETURNED_ERROR) {
        err = code == 404 ? "Ainda não tem versão publicada no GitHub." :
              (code == 403 || code == 429) ? "O GitHub pediu para esperar um pouco. Tente de novo em alguns minutos." :
              "O GitHub respondeu com erro " + std::to_string(code) + ".";
        return false;
    }
    if (rc != CURLE_OK) { err = std::string("Sem conexão com o GitHub (") + curl_easy_strerror(rc) + ")"; return false; }
    return true;
}

std::string sha256_file(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "";
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    std::vector<unsigned char> buf(1 << 16);
    size_t n;
    while ((n = std::fread(buf.data(), 1, buf.size(), f)) > 0) mbedtls_sha256_update(&ctx, buf.data(), n);
    std::fclose(f);
    unsigned char h[32];
    mbedtls_sha256_finish(&ctx, h);
    mbedtls_sha256_free(&ctx);
    char hex[65];
    for (int i = 0; i < 32; i++) std::snprintf(hex + i * 2, 3, "%02x", h[i]);
    return std::string(hex, 64);
}

}  // namespace

LsnxUpdateTab::LsnxUpdateTab() {
    alive = std::make_shared<bool>(true);
    setAxis(Axis::COLUMN);
    setGrow(1);
    auto* box = new Box(Axis::COLUMN);
    box->setPadding(30, 60, 40, 60);
    auto* header = new Header();
    header->setTitle("Atualizar o LiteStream NX");
    box->addView(header);
    status = new Label();
    status->setFontSize(20);
    status->setIsWrapping(true);
    status->setMargins(10, 0, 20, 0);
    box->addView(status);
    current = new DetailCell();
    current->setText("Versão instalada");
    current->setDetailText(LSNX_BUILD > 0 ? "build " + std::to_string(LSNX_BUILD) : "compilada no PC");
    current->setFocusable(false);
    box->addView(current);
    latest = new DetailCell();
    latest->setText("Versão mais nova no GitHub");
    latest->setDetailText("…");
    latest->setFocusable(false);
    box->addView(latest);
    action = new DetailCell();
    action->setText("Procurar atualização");
    action->registerClickAction([this](View*) { onAction(); return true; });
    box->addView(action);
    auto* reinstall = new DetailCell();
    reinstall->setText("Reinstalar a versão do GitHub");
    reinstall->setDetailText("mesmo se já estiver nela");
    reinstall->registerClickAction([this](View*) {
        if (state == 2 && !files.empty()) download();
        else if (state != 1 && state != 3) check();
        return true;
    });
    box->addView(reinstall);
    addView(box);
}

LsnxUpdateTab::~LsnxUpdateTab() { *alive = false; }

View* LsnxUpdateTab::create() { return new LsnxUpdateTab(); }

void LsnxUpdateTab::willAppear(bool resetState) {
    Box::willAppear(resetState);
    if (state == 0) check();
}

void LsnxUpdateTab::onAction() {
    if (state == 1 || state == 3) return;
    if (state == 2 && hasUpdate) { download(); return; }
    if (state == 4) { relaunch(); return; }
    check();
}

void LsnxUpdateTab::check() {
    state = 1;
    status->setText("Procurando atualização…");
    std::weak_ptr<bool> weak = alive;
    brls::async([this, weak]() {
        std::string err, manifest;
        bool ok = fetch(LATEST + "lsnx-update.json", manifest, err);
        json m = ok ? json::parse(manifest, nullptr, false) : json();
        std::map<std::string, std::string> urls;
        for (auto* f : FILES) urls[std::string("lsnx-") + f] = LATEST + "lsnx-" + f;
        brls::sync([this, weak, ok, err, urls, m]() {
            auto a = weak.lock();
            if (!a || !*a) return;
            state = 2;
            hasUpdate = false;
            if (!ok || !m.is_object()) {
                status->setText(!ok ? err : "A versão no GitHub ainda não tem o pacote do app.");
                latest->setDetailText("--");
                action->setText("Tentar de novo");
                return;
            }
            int build = m.value("build", 0);
            latest->setDetailText("build " + std::to_string(build));
            files.clear();
            for (auto* f : FILES) {
                std::string asset = std::string("lsnx-") + f;
                auto it = urls.find(asset);
                std::string sha = m["files"].is_object() ? m["files"].value(f, std::string("")) : "";
                if (it == urls.end() || sha.size() != 64) {
                    status->setText("O pacote no GitHub está incompleto.");
                    action->setText("Procurar de novo");
                    return;
                }
                files.push_back({f, it->second, sha});
            }
            hasUpdate = build > LSNX_BUILD;
            status->setText(hasUpdate ? "Tem versão nova. O app baixa e se instala por cima; depois é só reabrir."
                                      : "Você já está na versão mais nova.");
            action->setText(hasUpdate ? "Baixar e instalar" : "Procurar de novo");
        });
    });
}

void LsnxUpdateTab::download() {
    state = 3;
    action->setText("Baixando…");
    status->setText("Baixando…");
    auto progress = std::make_shared<Progress>();
    std::weak_ptr<bool> weak = alive;
    auto list = files;
    auto tickp = std::make_shared<std::function<void()>>();
    *tickp = [this, weak, progress, tickp]() {
        auto a = weak.lock();
        if (!a || !*a || state != 3) return;
        long long n = progress->base + progress->now;
        status->setText("Baixando… " + std::to_string(n / 1048576) + " MB");
        brls::delay(500, *tickp);
    };
    brls::delay(500, *tickp);
    brls::async([this, weak, progress, list]() {
        std::string err;
        bool ok = true;
        std::error_code ec;
        std::filesystem::remove_all(DIR, ec);
        std::filesystem::create_directories(DIR, ec);
        for (auto& f : list) {
            std::string path = std::string(DIR) + "/" + f.name;
            FILE* out = std::fopen(path.c_str(), "wb");
            if (!out) { ok = false; err = "Não consegui gravar no cartão SD."; break; }
            CURL* c = make(f.url);
            curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, to_file_cb);
            curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
            curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progress_cb);
            curl_easy_setopt(c, CURLOPT_XFERINFODATA, progress.get());
            CURLcode rc = curl_easy_perform(c);
            curl_easy_cleanup(c);
            std::fclose(out);
            progress->base += progress->now; progress->now = 0;
            if (rc != CURLE_OK) { ok = false; err = std::string("O download falhou (") + curl_easy_strerror(rc) + ")"; break; }
            if (sha256_file(path) != f.sha) { ok = false; err = "Um arquivo baixado não confere (SHA-256). Nada foi instalado."; break; }
        }
        int rc = -1;
        if (ok) {
            brls::sync([this, weak]() { auto a = weak.lock(); if (a && *a) status->setText("Instalando…"); });
            rc = lsnxInstallSelf(DIR);
            if (rc != 0) { ok = false; char b[64]; std::snprintf(b, sizeof(b), "A instalação falhou (0x%X). Nada mudou.", rc); err = b; }
        }
        std::filesystem::remove_all(DIR, ec);
        brls::sync([this, weak, ok, err]() {
            auto a = weak.lock();
            if (!a || !*a) return;
            if (ok) {
                state = 4;
                status->setText("Atualizado! Feche o app e abra de novo para usar a versão nova.");
                action->setText("Fechar o app agora");
            } else {
                state = 2;
                hasUpdate = true;
                status->setText(err);
                action->setText("Tentar de novo");
            }
        });
    });
}

void LsnxUpdateTab::relaunch() { Application::quit(); }
