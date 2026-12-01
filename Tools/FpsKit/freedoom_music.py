"""Renders Freedoom's MIDI songs to .ogg for the Classic FPS Kit (the engine
doesn't play MIDI).

usage: python -I freedoom_music.py <freedoom1.wad> <freedoom2.wad> <fluidsynth.exe> <soundfont.sf2|sf3>
                                   <ffmpeg> <out folder>

Writes <out>/Phase 1/*.ogg and <out>/Phase 2/*.ogg, named after the level each song
plays on in Freedoom. The kit keeps them in "Freedoom Music" beside its Assets
folder, not in it: the editor loads every sound under Assets into memory, and these
come to about 2 GB. Used 2026-12-01 with FluidSynth 2.6.3 and MuseScore_General.sf3
(MIT licence); the folder's README.txt carries the credits.

The songs are Freedoom's (BSD-3-Clause, see Assets/Freedoom/COPYING.txt).
"""
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wad import Wad  # noqa: E402

PHASE2 = ["RUNNIN", "STALKS", "COUNTD", "BETWEE", "DOOM", "THE_DA", "SHAWN", "DDTBLU", "IN_CIT", "DEAD", "STLKS2",
          "THEDA2", "DOOM2", "DDTBL2", "RUNNI2", "DEAD2", "STLKS3", "ROMERO", "SHAWN2", "MESSAG", "COUNT2", "DDTBL3",
          "AMPIE", "THEDA3", "ADRIAN", "MESSG2", "ROMER2", "TENSE", "SHAWN3", "OPENIN", "EVIL", "ULTIMA"]
PHASE2_OTHER = {"DM2TTL": "Title", "DM2INT": "Intermission", "READ_M": "Story Text"}
PHASE1_OTHER = {"INTRO": "Title", "INTROA": "Title (Alternate)", "INTER": "Intermission", "VICTOR": "Victory",
                "BUNNY": "Ending"}


def songs(phase):
    """[(lump, file name)] for one phase."""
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


def main():
    wad1, wad2, fluidsynth, soundfont, ffmpeg, music = sys.argv[1:7]
    tmp = tempfile.mkdtemp(prefix="fdmusic")
    for phase, wad_path in ((1, wad1), (2, wad2)):
        wad = Wad(wad_path)
        folder = os.path.join(music, "Phase %d" % phase)
        os.makedirs(folder, exist_ok=True)
        for lump, name in songs(phase):
            if not wad.has(lump):
                print("missing", lump)
                continue
            mid = os.path.join(tmp, lump + ".mid")
            wav = os.path.join(tmp, lump + ".wav")
            with open(mid, "wb") as f:
                f.write(wad.lump(lump))
            subprocess.run([fluidsynth, "-ni", "-q", "-g", "0.5", "-r", "44100", "-F", wav, soundfont, mid],
                           check=True, stdout=subprocess.DEVNULL)
            out = os.path.join(folder, name + ".ogg")
            # Trailing silence goes, so Loop doesn't leave a gap; a limiter keeps loud songs from clipping.
            subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "error", "-y", "-i", wav, "-af",
                            "areverse,silenceremove=start_periods=1:start_threshold=-60dB,areverse,"
                            "alimiter=limit=0.95", "-c:a", "libvorbis", "-q:a", "3", out], check=True)
            os.remove(wav)
            print(phase, name)


if __name__ == "__main__":
    main()
