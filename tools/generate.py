"""Turn vocabulary, fonts, icons and the flower into C++ sources. The build calls this by itself."""
import datetime
import json
import os
import struct
import subprocess
import sys
import zlib
from pathlib import Path

from flower_data import flower, resting
from icon_data import ICONS, mask

ROOT = Path(__file__).resolve().parents[1]
KEY = ROOT / '.farfara-local/ota-signing.pem'
# The order is part of the stored format. Only append.
TOPICS = dict(basis='Grundwortschatz', alltag='Alltag und Haushalt', reisen='Urlaub und Reisen',
              gesundheit='Apotheke und Gesundheit', kontakt='Gespräche und Kontakte',
              essen='Essen und Restaurant', freizeit='Freizeit, Kultur und Natur',
              einkaufen='Einkauf und Service', zeit='Zeit und Orientierung')


def array(name, content, prefix):
    rows = (','.join(map(str, content[i:i+48])) for i in range(0, len(content), 48))
    return f'{prefix} const unsigned char {name}[]={{\n' + ',\n'.join(rows) + '};\n'


def vocabulary():
    """One card per line, in learning order."""
    body, ids = bytearray(), set()
    for number, line in enumerate((ROOT/'data/vocabulary.jsonl').read_text(encoding='utf-8').splitlines(), 1):
        card = json.loads(line)
        where = f'data/vocabulary.jsonl, line {number}: '
        key = int(card['id'][1:])
        if not 0 < key < 10000 or key in ids:
            sys.exit(where + 'id must be unique, v0001 to v9999')
        if not card['topics'] or not set(card['topics']) <= TOPICS.keys():
            sys.exit(where + 'unknown or missing topic')
        if any(not card[k].strip() or '\0' in card[k] or len(card[k].encode()) > 511 for k in ('de', 'en')):
            sys.exit(where + 'text is empty or too long')
        ids.add(key)
        body += struct.pack('<HH', key, sum(1 << list(TOPICS).index(t) for t in card['topics']))
        body += (card['de'] + '\0' + card['en'] + '\0').encode()
    return struct.pack('<4sIII', b'FAR1', len(ids), len(body), zlib.crc32(body)) + body


def assets():
    out = ['#include "ui/kit.hpp"\nnamespace far {\n']
    out.append('const char* const topics[]={"Alles gemischt",' +
               ','.join(json.dumps(t, ensure_ascii=False) for t in TOPICS.values()) + '};\nnamespace ui {\n')
    for name, file in (('fontMedium', 'Montserrat-Medium.ttf'), ('fontBold', 'Montserrat-SemiBold.ttf')):
        content = (ROOT/'assets/fonts'/file).read_bytes()
        out.append(array(name, content, 'alignas(4) extern'))
        out.append(f'extern const unsigned {name}Size={len(content)};\n')
    for i, small in enumerate((False, True)):
        w, h, pixels, born = flower(small)
        out.append(array(f'flowerPixels{i}', pixels, 'alignas(4) static'))
        out.append(array(f'flowerBorn{i}', born, 'alignas(4) static'))
        out.append(f'extern const Artwork flower{"Small" if small else "Large"}={{{w},{h},flowerPixels{i},flowerBorn{i}}};\n')
    w, h, content = resting()
    out.append(array('flowerRestData', content, 'alignas(4) static'))
    out.append(f'extern const Picture flowerRest={{{w},{h},flowerRestData,{len(content)}}};\n')
    entries = []
    for name, (_, sizes) in ICONS.items():
        for size in sizes:
            out.append(array(f'icon{name}{size}', mask(name, size), 'alignas(4) static'))
            entries.append(f'{{Icon::{name},{size},icon{name}{size}}}')
    out.append('extern const IconMask iconMasks[]={' + ',\n'.join(entries) + '};\n')
    out.append(f'extern const unsigned iconCount={len(entries)};\n}}\n}}\n')
    return ''.join(out)


def update_key():
    """The private key for updates over Wi-Fi stays on this computer. Only its public half goes into the firmware."""
    if not KEY.exists():
        KEY.parent.mkdir(mode=0o700, exist_ok=True)
        pem = subprocess.check_output(['openssl', 'ecparam', '-name', 'prime256v1', '-genkey', '-noout'])
        with os.fdopen(os.open(KEY, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'wb') as f:
            f.write(pem)
    public = subprocess.check_output(['openssl', 'pkey', '-in', str(KEY), '-pubout'], text=True)
    return f'#pragma once\nstatic constexpr char otaPublicKey[]=R"KEY({public})KEY";\n'


def main():
    out, version, today = Path(sys.argv[1]), sys.argv[2], datetime.date.today()
    out.mkdir(parents=True, exist_ok=True)
    files = {
        'assets.cpp': assets(),
        'vocabulary.cpp': '#include <cstddef>\nnamespace far {\n' + array('builtinCatalog', vocabulary(), 'extern') +
                          'extern const size_t builtinCatalogSize=sizeof builtinCatalog;\n}\n',
        'version.hpp': f'#pragma once\n#include "app/calendar.hpp"\n'
                       f'inline constexpr char buildVersion[]="{version}\\n{today:%d.%m.%Y}";\n'
                       f'inline const uint32_t buildDay=far::Calendar{{{today.day},{today.month},{today.year}}}.ordinal();\n',
        'ota_public.hpp': update_key(),
    }
    for name, text in files.items():
        (out/name).write_text(text, encoding='utf-8')


if __name__ == '__main__':
    main()
