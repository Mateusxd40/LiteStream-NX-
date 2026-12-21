// LiteStream NX: "Biblioteca do PC" tab, a grid of game covers like the app's own game list.
#include "lsnx_tabs.hpp"
#include "lsnx_api.hpp"
#include "grid_view.hpp"
#include "Settings.hpp"
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>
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
    if (k == "manual") return "Instalação direta";
    return "Outro";
}

// ---------- covers: one at a time, newest request first, cached on the SD card ----------

struct CoverJob {
    std::string id;
    std::weak_ptr<bool> alive;
    Image* image;
};

std::mutex coverMutex;
std::deque<CoverJob> coverQueue;
bool coverRunning = false;

std::string coverDir() { return Settings::instance().working_dir() + "/lsnx_covers/"; }

bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !out.empty();
}

void coverStep();

void coverRequest(const std::string& id, std::weak_ptr<bool> alive, Image* image) {
    std::lock_guard<std::mutex> lock(coverMutex);
    coverQueue.push_front({id, alive, image});
    if (!coverRunning) {
        coverRunning = true;
        brls::async([]() { coverStep(); });
    }
}

// Runs on the async thread; one cover per call so other requests (install, refresh) are not held up.
void coverStepInner();
void coverStep() {
    try { coverStepInner(); } catch (...) {
        std::lock_guard<std::mutex> lock(coverMutex);
        coverQueue.clear();
        coverRunning = false;
    }
}
void coverStepInner() {
    CoverJob job;
    {
        std::lock_guard<std::mutex> lock(coverMutex);
        for (;;) {
            if (coverQueue.empty()) { coverRunning = false; return; }
            job = coverQueue.front();
            coverQueue.pop_front();
            auto a = job.alive.lock();
            if (a && *a) break;  // cell still on screen
        }
    }
    std::string path = coverDir() + job.id + ".jpg", data;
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
    if (!data.empty()) {
        brls::sync([job, data]() {
            auto a = job.alive.lock();
            if (a && *a) {
                try { job.image->setImageFromMem((const unsigned char*)data.data(), (int)data.size()); } catch (...) {}
            }
        });
    }
    brls::async([]() { coverStep(); });
}

// ---------- one game ----------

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

        addGestureRecognizer(new TapGestureRecognizer(this));
        registerClickAction([click](View*) { click(); return true; });
    }

    ~GameCell() override { *alive = false; }

    // 349 games: draw (and ask for the cover of) only the cells near the visible area.
    void frame(FrameContext* ctx) override {
        if (!nearScreen(0)) {
            if (hasCover && !requested && nearScreen(CELL_H * 2)) requestCover();
            return;
        }
        if (hasCover && !requested) requestCover();
        Box::frame(ctx);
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
};

void confirmAction(const std::string& text, const std::string& button, const std::string& path) {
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

std::function<void()> clickFor(const nlohmann::json& g) {
    std::string id = g.value("id", std::string()), name = g.value("name", std::string()), kind = g.value("kind", std::string());
    bool installed = g.value("installed", false), canInstall = g.value("canInstall", false), canUninstall = g.value("canUninstall", false);
    double size = g.value("size", 0.0);
    return [id, name, kind, installed, canInstall, canUninstall, size]() {
        if (canInstall) {
            std::string extra = kind == "steam" ? "\n\nA Steam reinicia no PC para começar." : "\n\nO PC confirma na Epic sozinho.";
            confirmAction("Baixar " + name + " no PC?" + (size > 0 ? "\nTamanho: " + lsnx::bytes(size) : "") + extra, "Baixar", "/api/install/" + id);
        } else if (canUninstall) {
            confirmAction("Desinstalar " + name + " do disco do PC?\n\nLibera " + lsnx::bytes(size) + ". Os saves na nuvem não são apagados.",
                          "Desinstalar", "/api/uninstall/" + id);
        } else {
            auto* d = new Dialog(installed ? name + "\n\nJogue pela aba do PC (lista de jogos)." : name + "\n\nEsse jogo não pode ser baixado por aqui.");
            d->addButton("OK", []() {});
            d->open();
        }
    };
}

std::string libSig;

}  // namespace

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
            try { build(r.body, onlyInst); } catch (...) { libSig.clear(); showMessage("Não consegui montar a biblioteca. Tente de novo (Y).", false); }
        });
    });
}

void LsnxLibraryTab::build(const nlohmann::json& body, bool onlyInst) {
    {
        {
            std::vector<nlohmann::json> inst, notInst;
            std::string sig = onlyInst ? "i|" : "a|";
            for (auto& g : body["games"]) {
                bool installed = g.value("installed", false);
                sig += g.value("id", std::string()) + (installed ? "+" : "-") + (g.value("running", false) ? "r" : "") + "\n";
                (installed ? inst : notInst).push_back(g);
            }
            if (sig == libSig) return;  // nothing changed: keep the grid and the cursor where they are
            libSig = sig;

            bool hadFocus = focusInside(content);
            content->clearViews();
            cells.clear();
            header = new Header();
            header->setTitle("Biblioteca do PC");
            header->setSubtitle("A: baixar ou desinstalar  •  X: só instalados / todos  •  Y: atualizar");
            content->addView(header);

            View* first = nullptr;
            auto section = [&](const std::string& title, const std::vector<nlohmann::json>& games) {
                auto* h = new Header();
                h->setTitle(title + " (" + std::to_string(games.size()) + ")");
                h->setMarginTop(16);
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
                for (auto& g : games) {
                    auto* cell = new GameCell(g, clickFor(g));
                    grid->addView(cell);
                    if (!first) first = cell;
                }
                content->addView(grid);
            };
            section("Instalados", inst);
            if (!onlyInst) section("Não instalados", notInst);
            if (hadFocus && first) Application::giveFocus(first);
        }
    }
}
