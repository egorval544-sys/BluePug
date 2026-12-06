#!/usr/bin/env python3
"""Rebuilds assets/sounds/*.wav, BluePug's UI sounds.

Sources (see assets/sounds/CREDITS.md):
  * earshot (https://github.com/Leonxlnx/earshot) renders the interface sounds
    from code: the kalimba "tine" ui set and one mechanical key;
  * Openverse (https://openverse.org) finds CC0 recordings: a pug woof, a pug
    snoring, a glass tap, a bubble pop and a water drop.

Every sound is trimmed, faded, levelled to its own loudness (so clicks stay
quiet and a woof is a woof) and written as 32 kHz mono 16 bit WAV.

Requirements:
  pip install "earshot @ git+https://github.com/Leonxlnx/earshot"
  ffmpeg on PATH (to decode the Openverse mp3 files)

Usage:
  python tools/make_sounds.py [--work DIR] [--out assets/sounds]
"""

import argparse
import json
import os
import subprocess
import sys
import urllib.request

import numpy as np
import soundfile as sf
import soxr
from earshot import audio
from earshot.gallery import lufs_max

OPENVERSE = {
    # local name: Openverse audio id (all CC0 1.0)
    'pug_woof': '2c16cd16-fd2f-4569-a7d1-c26c6b06408d',
    'pug_snore': '60583b61-242e-44ef-8e66-25509ba09ede',
    'glass_tap': '1b026f8d-b929-4e2e-9e76-c303123504bd',
    'bubble_pop_ui': '57fc1a1b-320c-4c70-a52c-fee4442d2272',
    'water_drop': '3b3af210-56e8-45be-882c-3005e07557bb',
}

# output name: (source, start s, end s or None, target momentary-max LUFS)
PLAN = {
    'tap':        ('ov/glass_tap',       0.0,   None, -24),
    'tab':        ('ui_tine/hover',      0.0,   None, -26),
    'toggle_on':  ('ui_tine/toggle_on',  0.0,   None, -24),
    'toggle_off': ('ui_tine/toggle_off', 0.0,   None, -24),
    'open':       ('ui_tine/open',       0.0,   None, -24),
    'close':      ('ui_tine/close',      0.0,   None, -25),
    'found':      ('ov/bubble_pop_ui',   0.03,  0.25, -25),
    'scan':       ('ov/water_drop',      0.0,   0.30, -22),
    'key':        ('ui_plain/type',      0.0,   None, -24),
    'notify':     ('ui_tine/notify',     0.0,   None, -19),
    'success':    ('ui_tine/success',    0.0,   None, -19),
    'connected':  ('ui_tine/complete',   0.0,   None, -18),
    'error':      ('ui_tine/error',      0.0,   None, -20),
    'woof':       ('ov/pug_woof',        0.895, 1.17, -17),
    'hello':      ('ov/pug_woof',        0.895, 1.70, -17),
    'snore':      ('ov/pug_snore',       0.0,   1.50, -22),
}

SR_IN, SR_OUT = 48000, 32000


def earshot_sets(work):
    for theme, folder in ((None, 'ui_plain'), ('tine', 'ui_tine')):
        dst = os.path.join(work, folder)
        if os.path.exists(os.path.join(dst, 'manifest.json')):
            continue
        cmd = [sys.executable, '-m', 'earshot', 'make', '--set', 'ui', '-o', dst, '--format', 'wav', '--mono']
        if theme:
            cmd += ['--theme', theme]
        print('+', ' '.join(cmd))
        subprocess.run(cmd, check=True)


def openverse(work):
    os.makedirs(os.path.join(work, 'ov'), exist_ok=True)
    credits = []
    for name, ident in OPENVERSE.items():
        req = urllib.request.Request(f'https://api.openverse.org/v1/audio/{ident}/',
                                     headers={'User-Agent': 'BluePug sound builder'})
        with urllib.request.urlopen(req, timeout=30) as r:
            meta = json.load(r)
        if meta.get('license') != 'cc0':
            raise SystemExit(f'{name}: licence changed to {meta.get("license")}, refusing to use it')
        ext = os.path.splitext(meta['url'])[1] or '.mp3'
        path = os.path.join(work, 'ov', name + ext)
        if not os.path.exists(path):
            req = urllib.request.Request(meta['url'], headers={'User-Agent': 'BluePug sound builder'})
            with urllib.request.urlopen(req, timeout=60) as r, open(path, 'wb') as f:
                f.write(r.read())
        credits.append((name, meta['title'], meta['creator'], meta['foreign_landing_url']))
        print(f'openverse: {name} <- "{meta["title"]}" by {meta["creator"]} (CC0)')
    return credits


def find_source(work, rel):
    base = os.path.join(work, rel)
    for ext in ('.wav', '.mp3', '.ogg', '.flac'):
        if os.path.exists(base + ext):
            return base + ext
    raise SystemExit(f'missing source {base}.*')


def build(work, out):
    os.makedirs(out, exist_ok=True)
    for name, (rel, a, b, target) in PLAN.items():
        x = audio.load(find_source(work, rel), sr=SR_IN, mono=True, cache=False).astype(np.float64)
        x = x[int(a * SR_IN): (int(b * SR_IN) if b else len(x))]
        x -= np.mean(x)
        env = np.abs(x)
        pk = env.max()
        first = int(np.argmax(env > pk * 10 ** (-40 / 20)))
        x = x[max(0, first - int(0.003 * SR_IN)):]
        hop = int(0.01 * SR_IN)
        e = np.array([np.sqrt(np.mean(x[i * hop:(i + 1) * hop] ** 2)) for i in range(len(x) // hop)])
        above = np.where(e > pk * 10 ** (-50 / 20))[0]
        x = x[:min(len(x), (above[-1] + 2) * hop) if len(above) else len(x)]
        fi, fo = int(0.0015 * SR_IN), min(int(0.03 * SR_IN), len(x) // 4)
        x[:fi] *= np.linspace(0, 1, fi)
        x[-fo:] *= np.cos(np.linspace(0, np.pi / 2, fo)) ** 2
        g = 10 ** ((target - lufs_max(x.astype(np.float32), SR_IN)) / 20)
        g = min(g, 10 ** (-1 / 20) / (np.abs(x).max() + 1e-12))   # never above -1 dBFS
        y = np.clip(soxr.resample(x * g, SR_IN, SR_OUT, quality='VHQ'), -1.0, 1.0)
        sf.write(os.path.join(out, name + '.wav'), y.astype(np.float32), SR_OUT, subtype='PCM_16')
        print(f'{name:11s} {len(y) / SR_OUT:.3f} s  {lufs_max((x * g).astype(np.float32), SR_IN):6.1f} LUFS')


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--work', default=os.path.join(root, 'build', 'sounds-work'))
    ap.add_argument('--out', default=os.path.join(root, 'assets', 'sounds'))
    args = ap.parse_args()
    os.makedirs(args.work, exist_ok=True)
    earshot_sets(args.work)
    openverse(args.work)
    build(args.work, args.out)


if __name__ == '__main__':
    main()
