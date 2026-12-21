// LiteStream NX: "Windows (área de trabalho)" session helpers.
// The PC maps the controller to the mouse by itself; here we only watch for a text field
// being clicked on the PC (GET /api/desktop) and open the Switch keyboard for it.
#include "lsnx_api.hpp"
#include <borealis.hpp>
#include <atomic>
#include <pthread.h>
#include <unistd.h>
#include <cstdio>

namespace {

std::atomic<bool> running{false};
std::atomic<bool> threadUp{false};
std::atomic<bool> keyboardOpen{false};

std::string urlEncode(const std::string& s) {
    std::string out;
    char b[4];
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
        else { std::snprintf(b, sizeof(b), "%%%02X", c); out += b; }
    }
    return out;
}

void openKeyboard(const std::string& text, bool password) {
    keyboardOpen = true;
    brls::Application::getPlatform()->getImeManager()->openForText(
        [](const std::string& typed) {
            std::string path = "/api/desktop/type?r=1&t=" + urlEncode(typed);
            lsnx::post(path);
            keyboardOpen = false;
        },
        password ? "Senha (PC)" : "Digitar no PC", "", 500, text, 0);
    keyboardOpen = false;
}

void* poll(void*) {
    int lastSeq = -1;
    while (running) {
        auto r = lsnx::get("/api/desktop");
        if (r.status == 200 && r.body.is_object()) {
            int seq = r.body.value("kbd", 0);
            if (lastSeq < 0) lastSeq = seq;  // ignore what happened before this session
            else if (seq != lastSeq && !keyboardOpen) {
                lastSeq = seq;
                std::string text = r.body.value("text", std::string());
                bool pw = r.body.value("password", false);
                brls::sync([text, pw] { openKeyboard(text, pw); });
            }
        }
        usleep(400 * 1000);
    }
    threadUp = false;
    return nullptr;
}

}  // namespace

bool lsnxIsDesktopApp(const std::string& name) { return name.rfind("Windows (", 0) == 0 || name == "Desktop"; }

// Called every frame by the streaming view.
void lsnxDesktopTick(const std::string& appName) {
    if (!lsnxIsDesktopApp(appName) || running) return;
    running = true;
    if (!threadUp.exchange(true)) {
        pthread_t t;
        if (pthread_create(&t, nullptr, poll, nullptr) == 0) pthread_detach(t);
        else threadUp = false;
    }
}

void lsnxDesktopStop() { running = false; }
