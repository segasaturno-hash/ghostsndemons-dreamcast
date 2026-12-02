#!/bin/bash
# paquete nativo con los modelos de st2 + st2boss juntos (sin cambio de paginas entre niveles)
cd ~/borc/dc-2509/tools || exit 1
python3 - <<'EOF'
import json, os
h = os.path.expanduser('~/borc/')
a = json.load(open(h + 'st2.json'))['models']
b = json.load(open(h + 'st2boss.json'))['models']
u = sorted(set(a) | set(b))
print('st2', len(a), 'st2boss', len(b), 'union', len(u), 'nuevos:', len(set(b) - set(a)))
json.dump({'models': u}, open(h + 'st2all.json', 'w'))
EOF
python3 -I dcsprpak.py ~/borc/paks/GNDbun.PAK ~/borc/paks/GNDnat2B.PAK ~/borc/st2all.json | tail -2
python3 -I adpcmconv.py ~/borc/paks/GNDnat2B.PAK ~/borc/paks/GNDnat2BA.PAK | tail -2
ls -la --time-style=+%T ~/borc/paks/GNDnat2A.PAK ~/borc/paks/GNDnat2BA.PAK
