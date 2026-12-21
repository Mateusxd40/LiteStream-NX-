// LiteStream NX: "Biblioteca do PC" tab, a grid of game covers like the app's own game list.
#include "lsnx_tabs.hpp"
#include "lsnx_api.hpp"
#include "grid_view.hpp"
#include "Settings.hpp"
#include <deque>
#include <map>
#include <fstream>
#include <functional>
#include <mutex>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>
#include <vector>

using namespace brls;

namespace {

const float CELL_W = 170, CELL_H = 227, RADIUS = 10;
const int COLUMNS = 4;

bool focusInside(View* root) {
    for (View* v = Application::getCurrentFocus(); v; v = v->getParent())
        if (v == root) return true;
    return false;
}

std::string kindName(const std::string& k) {
    if (k == "steam") return "Steam";
    if (k == "epic") return "Epic Games";
    if (k == "xbox") return "Xbox";
    if (k == "ea") return "EA app";
    return "Nativo";
}

// ---------- covers: one at a time, newest request first, cached on the SD card ----------

struct CoverJob {
    std::string id;
    std::weak_ptr<bool> alive;
    Image* image;
};

std::mutex coverMutex;

std::deque<CoverJob> coverQueue;
bool coverThreadStarted = false;

std::string coverDir() { return Settings::instance().working_dir() + "/lsnx_covers/"; }

bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !out.empty();
}

void coverLoad(const CoverJob& job) {
    std::string path = coverDir() + job.id + ".jpg", data;
    // 1) inside the NSP, 2) saved on the SD card, 3) asked to the PC (then saved).
    if (!readFile("romfs:/lsnx/covers/" + job.id + ".jpg", data) && !readFile(path, data)) {
        auto r = lsnx::get("/api/cover/" + job.id);
        if (r.status == 200 && r.raw.size() > 4 && (unsigned char)r.raw[0] == 0xFF && (unsigned char)r.raw[1] == 0xD8) {
            data = r.raw;
            mkdir(coverDir().c_str(), 0777);
            std::ofstream f(path + ".tmp", std::ios::binary);
            f.write(data.data(), (std::streamsize)data.size());
            f.close();
            std::rename((path + ".tmp").c_str(), path.c_str());
        }
    }
    if (data.empty()) { lsnx::log("capa sem dados " + job.id); return; }
    brls::sync([job, data]() {
        auto a = job.alive.lock();
        if (a && *a) {
            lsnx::log("capa aplicando " + job.id + " " + std::to_string(data.size()));
            try { job.image->setImageFromMem((const unsigned char*)data.data(), (int)data.size()); } catch (...) { lsnx::log("capa excecao"); }
            lsnx::log("capa ok");
        }
    });
}

// Own thread: borealis' async loop sleeps 500 ms between tasks, too slow for covers.
// pthread like borealis: std::thread / condition_variable throw "Function not implemented" on the Switch.
void* coverThread(void*) {
    for (;;) {
        CoverJob job;
        bool have = false;
        {
            std::lock_guard<std::mutex> lock(coverMutex);
            if (!coverQueue.empty()) {
                job = coverQueue.front();
                coverQueue.pop_front();
                have = true;
            }
        }
        if (!have) { usleep(20000); continue; }
        auto a = job.alive.lock();
        if (!a || !*a) continue;  // cell already gone
        a.reset();
        try { coverLoad(job); } catch (...) {}
    }
    return nullptr;
}

void coverRequest(const std::string& id, std::weak_ptr<bool> alive, Image* image) {
    std::lock_guard<std::mutex> lock(coverMutex);
    if (!coverThreadStarted) {
        coverThreadStarted = true;
        pthread_t th;
        if (pthread_create(&th, nullptr, coverThread, nullptr) == 0) pthread_detach(th);
        else lsnx::log("capas: nao consegui criar a thread");
    }
    coverQueue.push_front({id, alive, image});  // newest first: what is on screen now
    lsnx::log("capa pedida " + id + " fila=" + std::to_string(coverQueue.size()));
}
// ---------- one game ----------

class GameCell;
std::map<std::string, GameCell*> liveCells;

class GameCell : public Box {
  public:
    GameCell(const nlohmann::json& g, std::function<void()> click) : Box(Axis::COLUMN) {
        alive = std::make_shared<bool>(true);
        id = g.value("id", std::string());
        hasCover = g.value("cover", false);
        std::string name = g.value("name", std::string()), kind = g.value("kind", std::string());
        bool installed = g.value("installed", false), running = g.value("running", false);

        setWidth(CELL_W);
        setHeight(CELL_H);
        setFocusable(true);
        setCornerRadius(RADIUS);
        setHighlightCornerRadius(RADIUS + 3);
        setBackgroundColor(kind == "steam" ? nvgRGB(27, 40, 56) : kind == "epic" ? nvgRGB(42, 42, 46) : nvgRGB(40, 48, 60));

        // Name in the middle when the game has no cover.
        if (!hasCover) {
        auto* holder = new Box(Axis::COLUMN);
        holder->setDetachedPosition(0, 0);
        holder->setWidth(CELL_W);
        holder->setHeight(CELL_H - 50);
        holder->setJustifyContent(JustifyContent::CENTER);
        holder->setAlignItems(AlignItems::CENTER);
        holder->setPadding(10, 12, 10, 12);
        auto* big = new Label();
        big->setText(name);
        big->setFontSize(20);
        big->setIsWrapping(true);
        big->setHorizontalAlign(HorizontalAlign::CENTER);
        big->setTextColor(nvgRGBA(255, 255, 255, 170));
        holder->addView(big);
        addView(holder);
        }

        image = new Image();
        image->setWidth(CELL_W);
        image->setHeight(CELL_H);
        image->setScalingType(ImageScalingType::FILL);
        image->setCornerRadius(RADIUS);
        addView(image);

        // Badge in the top-left corner.
        if (installed || running) {
            auto* badge = new Box(Axis::ROW);
            badge->setDetachedPosition(8, 8);
            badge->setPadding(3, 8, 3, 8);
            badge->setCornerRadius(6);
            badge->setBackgroundColor(running ? nvgRGB(230, 140, 30) : nvgRGB(40, 170, 90));
            auto* t = new Label();
            t->setText(running ? "JOGANDO" : "INSTALADO");
            t->setFontSize(12);
            t->setTextColor(nvgRGB(255, 255, 255));
            badge->addView(t);
            addView(badge);
        }

        // Name bar at the bottom, like the app's own game list.
        auto* bottom = new Box(Axis::COLUMN);
        bottom->setDetachedPosition(0, 0);
        bottom->setWidth(CELL_W);
        bottom->setHeight(CELL_H);
        bottom->setJustifyContent(JustifyContent::FLEX_END);
        auto* bar = new Box(Axis::COLUMN);
        bar->setPadding(6, 8, 6, 8);
        bar->setCornerRadius(RADIUS);
        bar->setBackgroundColor(nvgRGBA(0, 0, 0, 185));
        title = new Label();
        title->setText(name);
        title->setFontSize(15);
        title->setSingleLine(true);
        title->setAutoAnimate(true);
        title->setHorizontalAlign(HorizontalAlign::CENTER);
        title->setTextColor(nvgRGB(255, 255, 255));
        bar->addView(title);
        auto* sub = new Label();
        double size = g.value("size", 0.0);
        sub->setText(kindName(kind) + (size > 0 ? "  •  " + lsnx::bytes(size) : ""));
        sub->setFontSize(11);
        sub->setSingleLine(true);
        sub->setHorizontalAlign(HorizontalAlign::CENTER);
        sub->setTextColor(nvgRGB(190, 190, 190));
        bar->addView(sub);
        bottom->addView(bar);
        addView(bottom);

        // Task overlay (uninstalling / installing) with a progress bar drawn in frame().
        taskBox = new Box(Axis::COLUMN);
        taskBox->setDetachedPosition(0, CELL_H / 2 - 34);
        taskBox->setWidth(CELL_W);
        taskBox->setHeight(48);
        taskBox->setBackgroundColor(nvgRGBA(0, 0, 0, 210));
        taskBox->setAlignItems(AlignItems::CENTER);
        taskBox->setPadding(6, 6, 6, 6);
        taskLabel = new Label();
        taskLabel->setFontSize(13);
        taskLabel->setSingleLine(true);
        taskLabel->setHorizontalAlign(HorizontalAlign::CENTER);
        taskLabel->setTextColor(nvgRGB(255, 255, 255));
        taskBox->addView(taskLabel);
        addView(taskBox);
        setTask(g.value("task", std::string()), (float)g.value("taskProgress", -1.0));

        addGestureRecognizer(new TapGestureRecognizer(this));
        registerClickAction([click](View*) { click(); return true; });
        liveCells[id] = this;
    }

    void setTask(const std::string& text, float p) {
        taskProgress = text.empty() ? -1 : p;
        taskBox->setVisibility(text.empty() ? Visibility::GONE : Visibility::VISIBLE);
        if (!text.empty()) taskLabel->setText(p >= 0 ? text + "  " + std::to_string((int)(std::min(1.f, p) * 100)) + "%" : text);
    }

    ~GameCell() override {
        *alive = false;
        auto it = liveCells.find(id);
        if (it != liveCells.end() && it->second == this) liveCells.erase(it);
    }
    bool drawnOnce = false;

    // 349 games: draw (and ask for the cover of) only the cells near the visible area.
    void frame(FrameContext* ctx) override {
        if (!nearScreen(0)) {
            if (hasCover && !requested && nearScreen(CELL_H * 2)) requestCover();
            return;
        }
        if (hasCover && !requested) requestCover();
        if (!drawnOnce) { drawnOnce = true; lsnx::log("desenhando celula " + id); }
        Box::frame(ctx);
        if (taskProgress >= 0) {
            Rect f = getFrame();
            float bx = f.getMinX() + 12, bw = f.getWidth() - 24, by = f.getMinY() + CELL_H / 2 - 4, bh = 7;
            float p = std::max(0.f, std::min(1.f, taskProgress));
            nvgBeginPath(ctx->vg);
            nvgRoundedRect(ctx->vg, bx, by, bw, bh, 3);
            nvgFillColor(ctx->vg, nvgRGBA(255, 255, 255, 60));
            nvgFill(ctx->vg);
            nvgBeginPath(ctx->vg);
            nvgRoundedRect(ctx->vg, bx, by, std::max(bh, bw * p), bh, 3);
            nvgFillColor(ctx->vg, nvgRGB(0, 160, 230));
            nvgFill(ctx->vg);
        }
    }

  private:
    bool nearScreen(float margin) {
        float top = getY(), bottom = top + getHeight();
        for (Box* b = getParent(); b; b = b->getParent()) {
            float t, r, bo, l;
            b->getCullingBounds(&t, &r, &bo, &l);
            if (bottom < t - margin || top > bo + margin) return false;
        }
        return true;
    }
    void requestCover() {
        requested = true;
        coverRequest(id, alive, image);
    }
    std::shared_ptr<bool> alive;
    std::string id;
    bool hasCover = false, requested = false;
    Image* image = nullptr;
    Label* title = nullptr;
    Box* taskBox = nullptr;
    Label* taskLabel = nullptr;
    float taskProgress = -1;
};

void sendAction(const std::string& path) {
    brls::async([path]() {
        auto r = lsnx::post(path);
        std::string msg = r.ok() ? r.body.value("message", std::string("Pedido enviado ao PC.")) : r.error;
        brls::sync([msg]() {
            auto* done = new Dialog(msg);
            done->addButton("OK", []() {});
            done->open();
        });
    });
}

std::function<void()> libRefreshSoon = [] {};

// A on a game: menu with what can be done to it.
std::function<void()> clickFor(const nlohmann::json& g) {
    std::string id = g.value("id", std::string()), name = g.value("name", std::string()), kind = g.value("kind", std::string());
    bool installed = g.value("installed", false), running = g.value("running", false);
    bool canInstall = g.value("canInstall", false), canUninstall = g.value("canUninstall", false);
    double size = g.value("size", 0.0);
    return [id, name, kind, installed, running, canInstall, canUninstall, size]() {
        std::string text = name + "\n" + kindName(kind) + (installed ? "  •  instalado" : "  •  não instalado") +
                           (size > 0 ? "  •  " + lsnx::bytes(size) : "");
        if (running) text += "\n\nEsse jogo está aberto agora.";
        else if (installed) text += "\n\nPara jogar, use a lista de jogos do PC (primeira aba).";
        auto* d = new Dialog(text);
        if (canInstall) {
            std::string how = kind == "steam" ? "A Steam reinicia no PC e começa o download." :
                              kind == "epic"  ? "O PC confirma na Epic sozinho." : "A Microsoft Store abre no PC.";
            d->addButton("Baixar no PC", [id, name, how]() {
                auto* c = new Dialog("Baixar " + name + "?\n\n" + how);
                c->addButton("Cancelar", []() {});
                c->addButton("Baixar", [id]() { sendAction("/api/install/" + id); libRefreshSoon(); });
                c->open();
            });
        }
        if (canUninstall && !running) {
            std::string how = kind == "steam"  ? "A Steam reinicia no PC. Saves na nuvem não são apagados." :
                              kind == "epic"   ? "O PC confirma na Epic sozinho. Saves na nuvem não são apagados." :
                              kind == "xbox"   ? "O Windows remove o jogo." : "O desinstalador do jogo abre na tela do PC.";
            d->addButton("Desinstalar", [id, name, size, how]() {
                auto* c = new Dialog("Desinstalar " + name + "?" + (size > 0 ? "\nLibera " + lsnx::bytes(size) + "." : "") + "\n\n" + how);
                c->addButton("Cancelar", []() {});
                c->addButton("Desinstalar", [id]() { sendAction("/api/uninstall/" + id); libRefreshSoon(); });
                c->open();
            });
        }
        d->addButton("Fechar", []() {});
        d->open();
    };
}

std::string libSig;
nlohmann::json libCache;

const char* STORES[] = {"steam", "epic", "xbox", "ea", "nativo"};
const int STORE_COUNT = 5;
const size_t PAGE = 24;

}  // namespace

LsnxLibraryTab::LsnxLibraryTab() : LsnxTab("Biblioteca do PC", 0) {
    libSig.clear();
    std::weak_ptr<bool> weak = alive;
    libRefreshSoon = [this, weak]() {
        brls::delay(1500, [this, weak]() { auto a = weak.lock(); if (a && *a) refresh(); });
    };
    registerAction("Instalados / todos", BUTTON_X, [this](View*) {
        installedOnly = !installedOnly;
        shown = PAGE;
        libSig.clear();
        build(libCache, installedOnly);
        return true;
    });
    registerAction("Loja anterior", BUTTON_LB, [this](View*) { selectStore((storeIndex + STORE_COUNT - 1) % STORE_COUNT); return true; });
    registerAction("Próxima loja", BUTTON_RB, [this](View*) { selectStore((storeIndex + 1) % STORE_COUNT); return true; });
}

View* LsnxLibraryTab::create() { return new LsnxLibraryTab(); }

void LsnxLibraryTab::selectStore(int index) {
    lsnx::log("loja " + std::to_string(index));
    storeIndex = index;
    shown = PAGE;
    libSig.clear();
    focusStore = true;
    build(libCache, installedOnly);
}

// Y: the PC refreshes Playnite and the game list (installed / uninstalled games).
void LsnxLibraryTab::userRefresh() { sendAction("/api/sync"); }

void LsnxLibraryTab::refresh() {
    if (busy) return;
    busy = true;
    std::weak_ptr<bool> weak = alive;
    brls::async([this, weak]() {
        lsnx::log("biblioteca: pedindo ao PC");
        auto r = lsnx::get("/api/library");
        lsnx::log("biblioteca: resposta " + std::to_string(r.status) + " " + std::to_string(r.raw.size()) + " bytes");
        brls::sync([this, weak, r]() {
            auto a = weak.lock();
            if (!a || !*a) return;
            busy = false;
            if (!r.ok()) { libSig.clear(); showMessage(r.error, r.status == 401); return; }
            libCache = r.body;
            try { build(libCache, installedOnly); } catch (...) { libSig.clear(); showMessage("Não consegui montar a biblioteca. Tente de novo (Y).", false); }
            bool tasks = false;
            if (libCache.is_object() && libCache.contains("games"))
                for (auto& g : libCache["games"]) if (!g.value("task", std::string()).empty()) { tasks = true; break; }
            refreshMs = tasks ? 1500 : 0;
            scheduleNext();
        });
    });
}

// Store chip: solid colours that read on light and dark themes; turns white while the cursor is on it.
class StoreChip : public Box {
  public:
    StoreChip(const std::string& text, bool selected) : Box(Axis::ROW), selected(selected) {
        setFocusable(true);
        setPadding(8, 18, 8, 18);
        setMarginRight(10);
        setCornerRadius(18);
        setHighlightCornerRadius(20);
        label = new Label();
        label->setText(text);
        label->setFontSize(17);
        addView(label);
        paint(false);
    }
    void onFocusGained() override { Box::onFocusGained(); paint(true); }
    void onFocusLost() override { Box::onFocusLost(); paint(false); }

  private:
    void paint(bool focused) {
        if (focused) {
            setBackgroundColor(nvgRGB(255, 255, 255));
            setBorderColor(nvgRGB(0, 160, 220));
            setBorderThickness(3);
            label->setTextColor(nvgRGB(10, 20, 30));
        } else if (selected) {
            setBackgroundColor(nvgRGB(0, 130, 200));
            setBorderThickness(0);
            label->setTextColor(nvgRGB(255, 255, 255));
        } else {
            setBackgroundColor(nvgRGB(55, 60, 70));
            setBorderThickness(0);
            label->setTextColor(nvgRGB(230, 232, 236));
        }
    }
    bool selected;
    Label* label;
};

void LsnxLibraryTab::build(const nlohmann::json& body, bool onlyInst) {
    if (!body.is_object()) return;
    std::string store = STORES[storeIndex];
    int counts[STORE_COUNT] = {0};
    std::vector<nlohmann::json> inst, notInst;
    std::string sig = std::to_string(storeIndex) + (onlyInst ? "i" : "a") + std::to_string(shown) + "|";
    for (auto& g : body["games"]) {
        std::string kind = g.value("kind", std::string());
        for (int i = 0; i < STORE_COUNT; i++) if (kind == STORES[i]) counts[i]++;
        if (kind != store) continue;
        bool installed = g.value("installed", false);
        sig += g.value("id", std::string()) + (installed ? "+" : "-") + (g.value("running", false) ? "r" : "") + "\n";
        (installed ? inst : notInst).push_back(g);
    }
    if (sig == libSig) {  // nothing changed: keep the grid and the cursor where they are, only update tasks
        for (auto* list : {&inst, &notInst})
            for (auto& g : *list) {
                auto it = liveCells.find(g.value("id", std::string()));
                if (it != liveCells.end()) it->second->setTask(g.value("task", std::string()), (float)g.value("taskProgress", -1.0));
            }
        return;
    }
    libSig = sig;
    lsnx::log("montando loja " + store + " inst=" + std::to_string(inst.size()) + " nao=" + std::to_string(notInst.size()));

    bool hadFocus = focusInside(content) || focusStore;
    content->clearViews();
    cells.clear();
    header = new Header();
    header->setTitle("Biblioteca do PC");
    header->setSubtitle("L / R: trocar de loja  •  A: baixar ou desinstalar  •  X: só instalados  •  Y: atualizar");
    content->addView(header);

    // Store chips.
    auto* chips = new Box(Axis::ROW);
    chips->setMarginBottom(6);
    View* storeChip = nullptr;
    for (int i = 0; i < STORE_COUNT; i++) {
        auto* chip = new StoreChip(kindName(STORES[i]) + "  " + std::to_string(counts[i]), i == storeIndex);
        chip->registerClickAction([this, i](View*) { selectStore(i); return true; });
        chip->addGestureRecognizer(new TapGestureRecognizer(chip));
        chips->addView(chip);
        if (i == storeIndex) storeChip = chip;
    }
    content->addView(chips);

    auto section = [&](const std::string& title, const std::vector<nlohmann::json>& games, size_t limit) {
        auto* h = new Header();
        h->setTitle(title + " (" + std::to_string(games.size()) + ")");
        h->setMarginTop(12);
        content->addView(h);
        if (games.empty()) {
            auto* l = new Label();
            l->setText("Nenhum jogo aqui.");
            l->setFontSize(18);
            l->setMarginBottom(10);
            content->addView(l);
            return;
        }
        auto* grid = new GridView(COLUMNS);
        grid->setMarginTop(8);
        size_t n = std::min(limit, games.size());
        for (size_t i = 0; i < n; i++) grid->addView(new GameCell(games[i], clickFor(games[i])));
        content->addView(grid);
        if (n < games.size()) {
            auto* more = new DetailCell();
            more->setText("Mostrar mais jogos");
            more->setDetailText(std::to_string(games.size() - n) + " restantes");
            more->setMarginTop(12);
            more->registerClickAction([this](View*) {
                shown += PAGE * 2;
                libSig.clear();
                build(libCache, installedOnly);
                return true;
            });
            content->addView(more);
        }
    };
    section("Instalados", inst, inst.size());
    if (!onlyInst) section("Não instalados", notInst, shown);
    if (hadFocus && storeChip) Application::giveFocus(storeChip);
    focusStore = false;
    lsnx::log("montagem pronta");
}