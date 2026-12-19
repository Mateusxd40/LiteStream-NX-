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
    # Do not change the tested upstream decoder, networking, or target names.
    r("CMakeLists.txt", '--create "${PROJECT_NAME}" "${PROJECT_AUTHOR}"', '--create "LiteStream NX" "${PROJECT_AUTHOR}"')
    r("app/src/main.cpp", 'getHomeDirectory("Moonlight-Switch")', 'getHomeDirectory("LiteStream-NX")')
    r("app/src/utils/Settings.hpp", "VideoCodec m_video_codec = H265;", "VideoCodec m_video_codec = H264;")
    r("app/src/utils/Settings.hpp", "int m_bitrate = 10000;", "int m_bitrate = 15000;")
    r("app/src/app_list_view.cpp", "gridView = new GridView();", "gridView = new GridView(5);")
    r("app/src/app_list_view.cpp", "AppInfoList sortedApps = result.value();", '''AppInfoList sortedApps = result.value();
                            // Only entries exported from the installed Playnite library.
                            const std::string prefix = "LSNX | ";
                            sortedApps.erase(std::remove_if(sortedApps.begin(), sortedApps.end(),
                                [&prefix](const AppInfo& app) {
                                    return app.name.rfind(prefix, 0) != 0;
                                }), sortedApps.end());
                            for (auto& entry : sortedApps)
                                entry.name.erase(0, prefix.size());
                            if (sortedApps.empty()) {
                                auto* empty = new brls::Label();
                                empty->setText("Nenhum jogo. Sincronize a biblioteca no PC e pressione X.");
                                empty->setFontSize(22);
                                empty->setMargins(16, 0, 16, 0);
                                gridView->addView(empty);
                                Application::giveFocus(this);
                                return;
                            }''')
    r("app/src/app_list_view.cpp", "return lScore > rScore;", "return lScore != rScore ? lScore > rScore : l.name < r.name;")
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
