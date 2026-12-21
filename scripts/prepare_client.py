"""Apply a small, reproducible LiteStream NX overlay to Moonlight-Switch v1.5.0."""
import argparse
import json
from pathlib import Path

UPSTREAM_COMMIT = "4d093fe7c5f6a3b7d7c431ca4ba4903a391f008e"
PREFIX = "LSNX | "

def replace_once(root, path, old, new):
    p = root / path
    source = p.read_text(encoding="utf-8")
    if source.count(old) != 1:
        raise RuntimeError(f"{path}: expected exactly one occurrence: {old[:100]}")
    p.write_text(source.replace(old, new, 1), encoding="utf-8")

def apply(root):
    r = lambda p, a, b: replace_once(root, p, a, b)
    # LiteStream NX screens (PC library, downloads, PC usage) live in client/ and are copied in.
    extra = Path(__file__).resolve().parent.parent / "client"
    for f in extra.rglob("*"):
        if f.is_file():
            dst = root / f.relative_to(extra)
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(f.read_bytes())
    import os
    build = int(os.environ.get("LSNX_BUILD", "0") or 0)
    (root / "app/src/lsnx_build.hpp").write_text(f"#pragma once\n#define LSNX_BUILD {build}\n", encoding="utf-8")
    # Self-update: build and install the app NCAs on the console, reusing the forwarder code.
    inc = (Path(__file__).resolve().parent / "lsnx_selfinstall.inc").read_text(encoding="utf-8")
    r("app/src/forwarder_maker.cpp", "int makeForwarder(const Host& host, const App& app, bool add_moonlight_logo) {\n    return static_cast",
      inc + "int makeForwarder(const Host& host, const App& app, bool add_moonlight_logo) {\n    return static_cast")
    r("app/src/forwarder_maker.cpp", "#else\n\nint makeForwarder(",
      "#else\n\nvoid lsnxCleanupOld() {}\nint lsnxInstallSelf(const std::string&) { return -1; }\n\nint makeForwarder(")
    r("app/src/main_tabs_view.cpp", '#include "settings_tab.hpp"', '#include "settings_tab.hpp"\n#include "lsnx_tabs.hpp"\n#include "lsnx_update.hpp"\nvoid lsnxCrashInit();')
    r("app/src/main_tabs_view.cpp", "    MainTabs::instanse = this;", "    MainTabs::instanse = this;\n    lsnxCrashInit();\n    lsnxCleanupOld();")
    r("app/src/main_tabs_view.cpp", '    addTab("tabs/about"_i18n, AboutTab::create);', '    addTab("Atualizar o app", LsnxUpdateTab::create);\n    addTab("tabs/about"_i18n, AboutTab::create);')
    r("app/src/main_tabs_view.cpp", '    addTab("tabs/add_host"_i18n, AddHostTab::create);', '''    if (!hosts.empty()) {
        addTab("Downloads", LsnxDownloadsTab::create);
        addTab("Uso do PC", LsnxPcTab::create);
        addSeparator();
    }
    addTab("tabs/add_host"_i18n, AddHostTab::create);''')
    # Do not change the tested upstream decoder, networking, or target names.
    # Windows (desktop) session: Switch keyboard for text fields clicked on the PC (lsnx_desktop.cpp).
    r("app/src/streaming_view.cpp", '#include "streaming_input_overlay.hpp"',
      '#include "streaming_input_overlay.hpp"\nvoid lsnxDesktopTick(const std::string& appName);\nvoid lsnxDesktopStop();')
    r("app/src/streaming_view.cpp", "    session->draw(vg, (int) width, (int) height);\n",
      "    session->draw(vg, (int) width, (int) height);\n    lsnxDesktopTick(app.name);\n")
    r("app/src/streaming_view.cpp", "    terminated = true;\n", "    terminated = true;\n    lsnxDesktopStop();\n")    # Biblioteca do PC is always the first tab.
    r("app/src/main_tabs_view.cpp", "    auto hosts = Settings::instance().hosts();\n",
      "    auto hosts = Settings::instance().hosts();\n    if (!hosts.empty()) {\n        addTab(\"Biblioteca do PC\", LsnxLibraryTab::create);\n        addSeparator();\n    }\n")
    r("CMakeLists.txt", '--create "${PROJECT_NAME}" "${PROJECT_AUTHOR}"', '--create "LiteStream NX" "${PROJECT_AUTHOR}"')
    r("app/src/main.cpp", 'getHomeDirectory("Moonlight-Switch")', 'getHomeDirectory("LiteStream-NX")')
    # Starting video recording when the title's NACP does not say "Enabled" (1) crashes the
    # system's am (2128-0007) on an installed NSP. Only start it when the NACP allows it.
    r("app/src/main.cpp", "    appletInitializeGamePlayRecording();\n    appletSetWirelessPriorityMode",
      "    {\n        NacpStruct lsnx_nacp{};\n"
      "        if (R_SUCCEEDED(appletGetMainAppletApplicationControlProperty(&lsnx_nacp)) && lsnx_nacp.video_capture == 1)\n"
      "            appletInitializeGamePlayRecording();\n    }\n    appletSetWirelessPriorityMode")
    r("app/src/utils/Settings.hpp", "VideoCodec m_video_codec = H265;", "VideoCodec m_video_codec = H264;")
    r("app/src/utils/Settings.hpp", "int m_bitrate = 10000;", "int m_bitrate = 10000; // LiteStream: 10 Mbps, low latency")
    # Lowest latency: one decoded frame queued instead of three (each queued frame = ~16 ms of delay).
    r("app/src/utils/Settings.hpp", "int m_frames_queue_size = 3;", "int m_frames_queue_size = 1;")
    # One-time migration of saved settings to the low latency profile (720p60, H.264, 10 Mbps, queue 1).
    r("app/src/utils/Settings.cpp", "    if (m_frames_queue_size < 1) m_frames_queue_size = 1;\n",
      "    if (m_frames_queue_size < 1) m_frames_queue_size = 1;\n"
      "    if (!json_object_get(settings, \"lsnx_latency_v1\")) {\n"
      "        m_frames_queue_size = 1; m_bitrate = 10000; m_fps = 60; m_resolution = 720; m_video_codec = H264;\n"
      "    }\n")
    r("app/src/utils/Settings.cpp", '    json_object_set_new(settings, "bitrate", json_integer(m_bitrate));\n',
      '    json_object_set_new(settings, "bitrate", json_integer(m_bitrate));\n    json_object_set_new(settings, "lsnx_latency_v1", json_integer(1));\n')
    r("app/src/app_list_view.cpp", "gridView = new GridView();", "gridView = new GridView(5);")
    r("app/src/app_list_view.cpp", "AppInfoList sortedApps = result.value();", '''AppInfoList sortedApps = result.value();
                            // Only entries exported from the installed Playnite library.
                            const std::string prefix = "LSNX | ";
                            sortedApps.erase(std::remove_if(sortedApps.begin(), sortedApps.end(),
                                [&prefix](const AppInfo& app) {
                                    return app.name.rfind(prefix, 0) != 0 && app.name != "Desktop";
                                }), sortedApps.end());
                            // Sunshine's Desktop entry: the whole Windows screen (to answer prompts on the PC).
                            for (auto& entry : sortedApps) {
                                if (entry.name == "Desktop") entry.name = "Windows (área de trabalho)";
                                else entry.name.erase(0, prefix.size());
                            }
                            if (sortedApps.empty()) {
                                auto* empty = new brls::Label();
                                empty->setText("Nenhum jogo. Sincronize a biblioteca no PC e pressione X.");
                                empty->setFontSize(22);
                                empty->setMargins(16, 0, 16, 0);
                                gridView->addView(empty);
                                Application::giveFocus(this);
                                return;
                            }''')
    r("app/src/app_list_view.cpp", "return lScore > rScore;", "bool lw = l.name.rfind(\"Windows (\", 0) == 0, rw = r.name.rfind(\"Windows (\", 0) == 0;\n        if (lw != rw) return lw;\n        return lScore != rScore ? lScore > rScore : l.name < r.name;")
    r("app/src/app_list_view.cpp", "getAppletFrameItem()->title = host.hostname;", 'getAppletFrameItem()->title = "Biblioteca • " + host.hostname;')
    # Keep Sunshine's forced quit behind the upstream confirmation. Make the
    # in-stream quit action request normal Windows close instead.
    r("app/src/ingame_overlay_view.cpp", '#include <iomanip>', '#include <Limelight.h>\n#include <iomanip>')
    r("app/src/ingame_overlay_view.cpp", '''        this->dismiss([streamView] { streamView->terminate(true); });
        return true;''', '''        auto* dialog = new Dialog("Salvar o progresso antes de sair? O jogo receberá Alt+F4 e poderá pedir confirmação.");
        dialog->addButton("common/cancel"_i18n, [] {});
        dialog->addButton("Solicitar fechamento", [this] {
            this->dismiss([] {
                // Do not cancel Sunshine or kill the launcher. The game may
                // decline WM_CLOSE or show its own save confirmation.
                LiSendKeyboardEvent(0xA4, KEY_ACTION_DOWN, 0);
                LiSendKeyboardEvent(0x73, KEY_ACTION_DOWN, 0x04);
                LiSendKeyboardEvent(0x73, KEY_ACTION_UP, 0x04);
                LiSendKeyboardEvent(0xA4, KEY_ACTION_UP, 0);
            });
        });
        dialog->open();
        return true;''')
    # Cell dimensions: 5 readable covers rather than 7 small thumbnails.
    cell = root / "resources/xml/cells/app_cell.xml"
    xml = cell.read_text(encoding="utf-8")
    for old, new in [('width="150"', 'width="204"'), ('width="142"', 'width="196"'), ('height="200"', 'height="272"'), ('fontSize="12"', 'fontSize="18"'), ('minHeight="34"', 'minHeight="44"')]:
        if old not in xml:
            raise RuntimeError(f"Missing XML anchor: {old}")
        xml = xml.replace(old, new)
    cell.write_text(xml, encoding="utf-8")
    locale = root / "resources/i18n/pt-BR/main.json"
    pt = json.loads(locale.read_text(encoding="utf-8"))
    pt["title"] = "LiteStream NX"
    pt["about"]["about"] = "LiteStream NX — cliente para streaming local do seu PC. Base: Moonlight-Switch de XITRIX e Moonlight Common C."
    pt["about"]["version"] = "LiteStream NX (base Moonlight-Switch v{} — XITRIX)"
    pt["tabs"].update(add_host="Adicionar PC", favorites="Favoritos")
    pt["host"].update(connect="Abrir biblioteca", rename_title="Renomear PC")
    pt["common"]["close"] = "Fechar"
    pt["hints"]["submit"] = "Concluir"
    pt["add_host"]["host_ip"] = "Endereço IP do PC"
    pt["app_list"].update(terminate_current_app="Encerrar sessão (forçado)", reload_app_list="Atualizar biblioteca", terminate_postfix="\n\nEncerramento forçado: salve antes de continuar.")
    pt["streaming"].update(disconnect="Desconectar sem fechar o jogo", terminate="Solicitar saída do jogo", logout="Sessão", connection="Sessão de jogo", debug_info="Estatísticas de desempenho", show_logs="Mostrar registros")
    pt["settings"].update(use_hw_decoding="Decodificação por hardware", touchscreen_mouse_mode="Modo mouse na tela touch", select_language="Idioma", keyboard="Teclado", video_bitrate="Taxa de bits (vídeo)", audio_backend="Driver de áudio", decoder_threads="Threads de decodificação", rumble_force="Intensidade da vibração")
    locale.write_text(json.dumps(pt, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    # On consoles configured in English use the same Brazilian labels where
    # available; retain fallback keys that exist only in upstream English.
    english = root / "resources/i18n/en-US/main.json"
    en = json.loads(english.read_text(encoding="utf-8"))
    def merge(dst, src):
        for k, v in src.items():
            if isinstance(v, dict):
                merge(dst.setdefault(k, {}), v)
            else:
                dst[k] = v
    merge(en, pt)
    english.write_text(json.dumps(en, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("upstream", type=Path)
    args = parser.parse_args()
    apply(args.upstream)
