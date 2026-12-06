"""Copies Freedoom's songs into the Classic FPS Kit as .mid files.

usage: python -I freedoom_music.py <freedoom1.wad> <freedoom2.wad> <template Assets folder>

Writes Assets/Music/Phase 1/*.mid and Assets/Music/Phase 2/*.mid, named after the
level each song plays on in Freedoom (E1M1 ... E4M9, MAP01 ... MAP32, plus Title,
Intermission...). Freedoom stores its songs as MIDI, so they are copied byte for
byte; the engine plays MIDI itself (Project Settings > MIDI picks the synth).

songs() is also what wad_swap.py reads: Music/Phase 2/MAP01.mid is D_RUNNIN in
freedoom2.wad and in DOOM2.WAD alike, so a Doom WAD can replace it.

The songs are Freedoom's (BSD-3-Clause, see Assets/Freedoom/COPYING.txt).
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wad import Wad  # noqa: E402

PHASE2 = ["RUNNIN", "STALKS", "COUNTD", "BETWEE", "DOOM", "THE_DA", "SHAWN", "DDTBLU", "IN_CIT", "DEAD", "STLKS2",
          "THEDA2", "DOOM2", "DDTBL2", "RUNNI2", "DEAD2", "STLKS3", "ROMERO", "SHAWN2", "MESSAG", "COUNT2", "DDTBL3",
          "AMPIE", "THEDA3", "ADRIAN", "MESSG2", "ROMER2", "TENSE", "SHAWN3", "OPENIN", "EVIL", "ULTIMA"]
PHASE2_OTHER = {"DM2TTL": "Title", "DM2INT": "Intermission", "READ_M": "Story Text"}
PHASE1_OTHER = {"INTRO": "Title", "INTROA": "Title (Alternate)", "INTER": "Intermission", "VICTOR": "Victory",
                "BUNNY": "Ending"}


def songs(phase):
    """[(lump, file name without .mid)] for one phase."""
    out = []
    if phase == 2:
        for i, lump in enumerate(PHASE2):
            out.append(("D_" + lump, "MAP%02d" % (i + 1)))
        out += [("D_" + lump, name) for lump, name in PHASE2_OTHER.items()]
    else:
        for e in range(1, 5):
            for m in range(1, 10):
                out.append(("D_E%dM%d" % (e, m), "E%dM%d" % (e, m)))
        out += [("D_" + lump, name) for lump, name in PHASE1_OTHER.items()]
    return out


def song_files():
    """[(phase, lump, path under Assets)] for every song the kit has."""
    return [(phase, lump, "Music/Phase %d/%s.mid" % (phase, name)) for phase in (1, 2) for lump, name in songs(phase)]


def main():
    wad1, wad2, assets = sys.argv[1:4]
    wads = {1: Wad(wad1), 2: Wad(wad2)}
    for phase, lump, path in song_files():
        wad = wads[phase]
        if not wad.has(lump):
            print("missing", lump)
            continue
        data = wad.lump(lump)
        if data[:4] != b"MThd":
            sys.exit("%s in phase %d is not MIDI" % (lump, phase))
        out = os.path.join(assets, path)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        with open(out, "wb") as f:
            f.write(data)
        print(path)


if __name__ == "__main__":
    main()
