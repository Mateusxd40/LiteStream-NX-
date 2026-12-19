"""Smoke-check an already prepared upstream checkout. No console emulation."""
from pathlib import Path
import json, sys, xml.etree.ElementTree as ET
root = Path(sys.argv[1])
def read(path): return (root / path).read_text()
def require(check, message):
    if not check: raise AssertionError(message)
require('GridView(5)' in read('app/src/app_list_view.cpp'), '5 columns')
require('LSNX | ' in read('app/src/app_list_view.cpp'), 'catalog filtering')
require('l.name < r.name' in read('app/src/app_list_view.cpp'), 'name sorting')
require('LiteStream-NX' in read('app/src/main.cpp'), 'isolated config')
require('m_resolution = 720' in read('app/src/utils/Settings.hpp'), '720p')
require('m_fps = 60' in read('app/src/utils/Settings.hpp'), '60 fps')
require('m_video_codec = H264' in read('app/src/utils/Settings.hpp'), 'H264')
require('m_bitrate = 15000' in read('app/src/utils/Settings.hpp'), '15 Mb/s')
require('LiSendKeyboardEvent' in read('app/src/ingame_overlay_view.cpp'), 'graceful close')
require('streamView->terminate(true)' not in read('app/src/ingame_overlay_view.cpp'), 'no force stop from game overlay')
xml = read('resources/xml/cells/app_cell.xml').replace('<brls:', '<').replace('</brls:', '</')
require(ET.fromstring(xml).get('width') == '204', 'cover size')
require(json.loads(read('resources/i18n/pt-BR/main.json'))['title'] == 'LiteStream NX', 'Portuguese title')
require(json.loads(read('resources/i18n/en-US/main.json'))['title'] == 'LiteStream NX', 'fallback title')
print("12 checks: native overlay, catalogue, profile, translation and safe-close request.")
