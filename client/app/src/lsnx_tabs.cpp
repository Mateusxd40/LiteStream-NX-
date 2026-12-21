// LiteStream NX: PC library, downloads and PC usage tabs.
#include "lsnx_tabs.hpp"
#include "lsnx_api.hpp"
#include <algorithm>
#include <cstdio>
#include <functional>
#include <vector>

using namespace brls;
using json = nlohmann::json;

namespace {

struct Row {
    std::string key, title, detail;
    bool header = false;
    NVGcolor color = nvgRGB(160, 160, 160);
    std::function<void()> click;
};

NVGcolor GREEN = nvgRGB(80, 200, 120), YELLOW = nvgRGB(240, 190, 60), GREY = nvgRGB(150, 150, 150), RED = nvgRGB(235, 90, 80);

std::string kindName(const std::string& k) {
    if (k == "steam") return "Steam";
    if (k == "epic") return "Epic";
    if (k == "manual") return "Instalação direta";
    return "Outro";
}

bool focusInside(View* root) {
    View* v = Application::getCurrentFocus();
    while (v) {
        if (v == root) return true;
        v = v->getParent();
    }
    return false;
}

}  // namespace

// ---------- base ----------

LsnxTab::LsnxTab(const std::string& title, int refreshMs) : refreshMs(refreshMs) {
    alive = std::make_shared<bool>(true);
    setAxis(Axis::COLUMN);
    setGrow(1);
    auto* scroll = new ScrollingFrame();
    scroll->setGrow(1);
    content = new Box(Axis::COLUMN);
    content->setPadding(30, 60, 40, 60);
    header = new Header();
    header->setTitle(title);
    content->addView(header);
    scroll->setContentView(content);
    addView(scroll);
    registerAction("Atualizar", BUTTON_Y, [this](View*) {
        refresh();
        return true;
    });
    registerAction("PIN", BUTTON_RSB, [this](View*) {
        showMessage("", true);
        return true;
    }, true);
}

LsnxTab::~LsnxTab() { *alive = false; }

void LsnxTab::willAppear(bool resetState) {
    Box::willAppear(resetState);
    refresh();
}

void LsnxTab::scheduleNext() {
    if (refreshMs <= 0) return;
    std::weak_ptr<bool> weak = alive;
    brls::delay(refreshMs, [this, weak]() {
        auto a = weak.lock();
        if (a && *a) refresh();
    });
}

void LsnxTab::showMessage(const std::string& text, bool askPin) {
    bool hadFocus = focusInside(content);
    content->clearViews();
    cells.clear();
    header = new Header();
    header->setTitle("LiteStream NX");
    content->addView(header);
    if (!text.empty()) {
        auto* label = new Label();
        label->setText(text);
        label->setFontSize(20);
        label->setIsWrapping(true);
        label->setMargins(10, 0, 20, 0);
        content->addView(label);
    }
    auto* pinCell = new DetailCell();
    pinCell->setText("Digitar PIN do PC");
    pinCell->setDetailText(lsnx::pin().empty() ? "não definido" : "salvo");
    pinCell->registerClickAction([this](View*) {
        std::weak_ptr<bool> weak = alive;
        Application::getImeManager()->openForNumber(
            [this, weak](long number) {
                char b[8];
                std::snprintf(b, sizeof(b), "%04ld", number);
                lsnx::set_pin(b);
                auto a = weak.lock();
                if (a && *a) refresh();
            },
            "PIN do LiteStream NX", "Está na tela do programa no PC", 4, "", "", "", 0);
        return true;
    });
    content->addView(pinCell);
    auto* retry = new DetailCell();
    retry->setText("Tentar de novo");
    retry->registerClickAction([this](View*) {
        refresh();
        return true;
    });
    content->addView(retry);
    if (hadFocus || askPin) Application::giveFocus(askPin ? (View*)pinCell : (View*)retry);
}

static std::string signature(const std::vector<Row>& rows) {
    std::string s;
    for (auto& r : rows) s += r.key + "\n";
    return s;
}

// Rebuild the list only when the set of rows changes; otherwise just update the texts
// so the cursor does not jump while the numbers move.
static void applyRows(LsnxTab* tab, Box* content, std::map<std::string, DetailCell*>& cells,
                      std::string& lastSig, const std::string& title, const std::vector<Row>& rows) {
    std::string sig = signature(rows);
    if (sig == lastSig && !cells.empty()) {
        for (auto& r : rows) {
            auto it = cells.find(r.key);
            if (it == cells.end()) continue;
            it->second->setText(r.title);
            it->second->setDetailText(r.detail);
            it->second->setDetailTextColor(r.color);
        }
        return;
    }
    bool hadFocus = focusInside(content);
    lastSig = sig;
    content->clearViews();
    cells.clear();
    auto* h = new Header();
    h->setTitle(title);
    content->addView(h);
    View* first = nullptr;
    for (auto& r : rows) {
        if (r.header) {
            auto* sh = new Header();
            sh->setTitle(r.title);
            sh->setSubtitle(r.detail);
            sh->setMarginTop(24);
            content->addView(sh);
            continue;
        }
        auto* c = new DetailCell();
        c->setText(r.title);
        c->setDetailText(r.detail);
        c->setDetailTextColor(r.color);
        auto click = r.click;
        if (click) c->registerClickAction([click](View*) { click(); return true; });
        content->addView(c);
        cells[r.key] = c;
        if (!first) first = c;
    }
    if (rows.empty()) {
        auto* l = new Label();
        l->setText("Nada por aqui.");
        l->setFontSize(20);
        content->addView(l);
    }
    if (hadFocus && first) Application::giveFocus(first);
    (void)tab;
}

// ---------- biblioteca ----------

static std::string libSig, dlSig, pcSig;

LsnxLibraryTab::LsnxLibraryTab() : LsnxTab("Biblioteca do PC", 0) {
    libSig.clear();
    registerAction("Instalados / todos", BUTTON_X, [this](View*) {
        installedOnly = !installedOnly;
        libSig.clear();
        refresh();
        return true;
    });
}

View* LsnxLibraryTab::create() { return new LsnxLibraryTab(); }

static void confirmAction(const std::string& text, const std::string& button, const std::string& path) {
    auto* d = new Dialog(text);
    d->addButton("Cancelar", []() {});
    d->addButton(button, [path]() {
        brls::async([path]() {
            auto r = lsnx::post(path);
            std::string msg = r.ok() ? r.body.value("message", std::string("Pedido enviado ao PC.")) : r.error;
            brls::sync([msg]() {
                auto* done = new Dialog(msg);
                done->addButton("OK", []() {});
                done->open();
            });
        });
    });
    d->open();
}

void LsnxLibraryTab::refresh() {
    if (busy) return;
    busy = true;
    std::weak_ptr<bool> weak = alive;
    bool onlyInst = installedOnly;
    brls::async([this, weak, onlyInst]() {
        auto r = lsnx::get("/api/library");
        brls::sync([this, weak, r, onlyInst]() {
            auto a = weak.lock();
            if (!a || !*a) return;
            busy = false;
            if (!r.ok()) { libSig.clear(); showMessage(r.error, r.status == 401); return; }
            std::vector<Row> inst, notInst;
            for (auto& g : r.body["games"]) {
                Row row;
                std::string id = g.value("id", ""), name = g.value("name", ""), kind = g.value("kind", "");
                bool installed = g.value("installed", false), running = g.value("running", false);
                double size = g.value("size", 0.0);
                bool canInstall = g.value("canInstall", false), canUninstall = g.value("canUninstall", false);
                row.key = id + (installed ? "+" : "-") + (running ? "r" : "");
                row.title = name;
                std::string det = kindName(kind);
                if (size > 0) det += "  •  " + lsnx::bytes(size);
                if (running) { det = "Jogando agora  •  " + det; row.color = GREEN; }
                else row.color = installed ? GREEN : GREY;
                row.detail = det;
                row.click = [id, name, installed, canInstall, canUninstall, size, kind]() {
                    if (canInstall) {
                        std::string extra = kind == "steam" ? "\n\nA Steam reinicia no PC para começar." : "\n\nA Epic abre a confirmação no PC.";
                        confirmAction("Baixar " + name + " no PC?" + extra, "Baixar", "/api/install/" + id);
                    } else if (canUninstall) {
                        confirmAction("Desinstalar " + name + " do disco do PC?\n\nLibera " + lsnx::bytes(size) + ". Os saves na nuvem não são apagados.",
                                      "Desinstalar", "/api/uninstall/" + id);
                    } else {
                        auto* d = new Dialog(installed ? name + "\n\nJogue pela aba do PC (Biblioteca)." : name + "\n\nEsse jogo não pode ser baixado por aqui.");
                        d->addButton("OK", []() {});
                        d->open();
                    }
                };
                (installed ? inst : notInst).push_back(row);
            }
            std::vector<Row> rows;
            Row h1; h1.header = true; h1.key = "#inst"; h1.title = "Instalados (" + std::to_string(inst.size()) + ")";
            h1.detail = "A: desinstalar  •  X: mostrar só instalados / todos  •  Y: atualizar";
            rows.push_back(h1);
            rows.insert(rows.end(), inst.begin(), inst.end());
            if (!onlyInst) {
                Row h2; h2.header = true; h2.key = "#not"; h2.title = "Não instalados (" + std::to_string(notInst.size()) + ")";
                h2.detail = "A: baixar no PC";
                rows.push_back(h2);
                rows.insert(rows.end(), notInst.begin(), notInst.end());
            }
            applyRows(this, content, cells, libSig, "Biblioteca do PC", rows);
        });
    });
}

// ---------- downloads ----------

LsnxDownloadsTab::LsnxDownloadsTab() : LsnxTab("Downloads", 2000) { dlSig.clear(); }
View* LsnxDownloadsTab::create() { return new LsnxDownloadsTab(); }

void LsnxDownloadsTab::refresh() {
    if (busy) return;
    busy = true;
    std::weak_ptr<bool> weak = alive;
    brls::async([this, weak]() {
        auto r = lsnx::get("/api/downloads");
        brls::sync([this, weak, r]() {
            auto a = weak.lock();
            if (!a || !*a) return;
            busy = false;
            if (!r.ok()) { dlSig.clear(); showMessage(r.error, r.status == 401); scheduleNext(); return; }
            std::vector<Row> rows;
            Row h1; h1.header = true; h1.key = "#games"; h1.title = "Jogos (Steam e Epic)"; h1.detail = "Atualiza sozinho";
            rows.push_back(h1);
            int n = 0;
            for (auto& it : r.body["items"]) {
                Row row;
                row.key = "g:" + it.value("source", "") + ":" + it.value("id", "");
                row.title = it.value("name", "") + "  (" + it.value("source", "") + ")";
                std::string st = it.value("state", "");
                double total = it.value("total", 0.0), done = it.value("done", 0.0), spd = it.value("speed", 0.0);
                long long eta = it.value("eta", -1LL);
                std::string det = st;
                if (total > 0) det += "  •  " + lsnx::percent(it.value("progress", 0.0)) + "  •  " + lsnx::bytes(done) + " de " + lsnx::bytes(total);
                if (spd > 0) det += "  •  " + lsnx::speed(spd);
                if (eta >= 0) det += "  •  falta " + lsnx::eta(eta);
                row.detail = det;
                row.color = st == "Baixando" ? GREEN : YELLOW;
                rows.push_back(row);
                n++;
            }
            if (n == 0) { Row e; e.key = "g:none"; e.title = "Nenhum download de jogo agora"; rows.push_back(e); }
            Row h2; h2.header = true; h2.key = "#qb"; h2.title = "qBittorrent (só leitura)";
            h2.detail = "Status: " + r.body.value("qbittorrent", std::string("?"));
            rows.push_back(h2);
            int t = 0;
            for (auto& it : r.body["torrents"]) {
                Row row;
                row.key = "t:" + it.value("name", "");
                row.title = it.value("name", "");
                std::string st = it.value("state", "");
                double total = it.value("total", 0.0), spd = it.value("speed", 0.0);
                long long eta = it.value("eta", -1LL);
                std::string det = st + "  •  " + lsnx::percent(it.value("progress", 0.0));
                if (total > 0) det += " de " + lsnx::bytes(total);
                if (spd > 0) det += "  •  " + lsnx::speed(spd);
                if (eta >= 0 && st == "Baixando") det += "  •  falta " + lsnx::eta(eta);
                det += "  •  " + std::to_string(it.value("seeds", 0)) + " fontes";
                row.detail = det;
                row.color = st == "Baixando" ? GREEN : (st == "Erro" ? RED : GREY);
                rows.push_back(row);
                t++;
            }
            if (t == 0) { Row e; e.key = "t:none"; e.title = "Nenhum torrent"; rows.push_back(e); }
            applyRows(this, content, cells, dlSig, "Downloads", rows);
            scheduleNext();
        });
    });
}

// ---------- uso do PC ----------

LsnxPcTab::LsnxPcTab() : LsnxTab("Uso do PC", 2000) { pcSig.clear(); }
View* LsnxPcTab::create() { return new LsnxPcTab(); }

void LsnxPcTab::refresh() {
    if (busy) return;
    busy = true;
    std::weak_ptr<bool> weak = alive;
    brls::async([this, weak]() {
        auto r = lsnx::get("/api/stats");
        brls::sync([this, weak, r]() {
            auto a = weak.lock();
            if (!a || !*a) return;
            busy = false;
            if (!r.ok()) { pcSig.clear(); showMessage(r.error, r.status == 401); scheduleNext(); return; }
            auto& s = r.body;
            std::vector<Row> rows;
            if (s.value("warming", false)) {
                Row w; w.key = "warm"; w.title = "Medindo…"; rows.push_back(w);
                applyRows(this, content, cells, pcSig, "Uso do PC", rows);
                scheduleNext();
                return;
            }
            auto add = [&rows](const std::string& key, const std::string& title, const std::string& det, NVGcolor c) {
                Row x; x.key = key; x.title = title; x.detail = det; x.color = c; rows.push_back(x);
            };
            auto level = [](double p) { return p >= 90 ? RED : (p >= 70 ? YELLOW : GREEN); };
            Row h; h.header = true; h.key = "#sys"; h.title = s.value("name", std::string("PC")); h.detail = s.value("cpuName", std::string(""));
            rows.push_back(h);
            double cpu = s.value("cpu", 0.0);
            add("cpu", "Processador", lsnx::percent(cpu / 100) + "  •  " + std::to_string(s.value("physicalCores", 0)) + " núcleos / " +
                std::to_string(s.value("logicalCores", 0)) + " threads lógicas", level(cpu));
            std::string cores;
            for (auto& c : s["cores"]) { if (!cores.empty()) cores += " "; cores += std::to_string(c.get<int>()); }
            add("cores", "Por thread (%)", cores, GREY);
            double ru = s.value("ramUsed", 0.0), rt = s.value("ramTotal", 1.0);
            add("ram", "Memória RAM", lsnx::bytes(ru) + " de " + lsnx::bytes(rt) + "  •  " + lsnx::percent(ru / rt), level(ru * 100 / rt));
            add("thr", "Threads / processos", std::to_string(s.value("threads", 0)) + " threads  •  " + std::to_string(s.value("processes", 0)) + " processos", GREY);
            int gi = 0;
            for (auto& g : s["gpus"]) {
                std::string k = "gpu" + std::to_string(gi++);
                double use = g.value("use", 0.0), vu = g.value("vramUsed", 0.0), vt = g.value("vramTotal", 1.0);
                add(k, g.value("name", std::string("GPU")), lsnx::percent(use / 100) + "  •  " + std::to_string((int)g.value("temp", 0.0)) + " °C  •  " +
                    std::to_string((int)g.value("power", 0.0)) + " W", level(use));
                add(k + "v", "Memória de vídeo", lsnx::bytes(vu) + " de " + lsnx::bytes(vt), level(vu * 100 / vt));
            }
            add("enc", "Codificador de vídeo (stream)", lsnx::percent(s.value("encoder", 0.0) / 100), GREY);
            add("net", "Rede", "↓ " + lsnx::speed(s.value("netDown", 0.0)) + "   ↑ " + lsnx::speed(s.value("netUp", 0.0)), GREY);
            for (auto& d : s["disks"]) {
                double tot = d.value("total", 1.0), fr = d.value("free", 0.0);
                add("disk" + d.value("name", std::string("")), "Disco " + d.value("name", std::string("")),
                    lsnx::bytes(fr) + " livres de " + lsnx::bytes(tot), level((tot - fr) * 100 / tot));
            }
            Row h2; h2.header = true; h2.key = "#top"; h2.title = "Mais memória agora"; rows.push_back(h2);
            int i = 0;
            for (auto& p : s["top"]) add("top" + std::to_string(i++), p.value("name", std::string("")), lsnx::bytes(p.value("ram", 0.0)), GREY);
            applyRows(this, content, cells, pcSig, "Uso do PC", rows);
            scheduleNext();
        });
    });
}
