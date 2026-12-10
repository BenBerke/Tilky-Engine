"""Writes the Classic FPS Kit's WadSwap.json: for every kit file made from
Freedoom, how to make the same file from another Doom WAD. The editor reads it
when a WAD is dropped on a project made from this template and the user ticks
"Replace the template's art": each file is overwritten in place with the WAD's
version, so prefabs, levels and layouts keep pointing at it.

usage: python -I wad_swap.py <freedoom2.wad> <freedoom1.wad> <template project folder>

Run it after extract.py or freedoom_music.py changed the template's art, sound
or music: it records each file's MD5 so the editor can tell files the user
edited (never overwritten) from the template's own.

The recipes follow extract.py exactly (same tables, same canvases), so running
the swap with freedoom2.wad gives the template's own pixels back. Kinds (the
engine's WadSwap.cpp knows these and nothing else):
  wall, flat, sound, music  {"lump"}: the WAD's texture, flat, sound or song
  picture   {"lump"}: a picture at its own size
  compose   {"w", "h", "layers": [{"lump", "x", "y", "anchor"?, "yFree"?, "flat"?, "tile"?}]}:
            lumps drawn on a canvas; "anchor" places a picture by Doom's
            offsets (x - left, y - top); "yFree" is y when the WAD is a free
            one (Freedoom's Super Shotgun sits lower than Doom's)
  actor     a monster, item, decoration or effect: every frame on one canvas
            sized by its frames (extract_actor), "size" = the template's
            canvas. Files name a "frame" and "rot" (0 = all angles) of the
            recipe's "sprite", found in the WAD however it names its lumps. When the WAD's canvas differs, the editor resizes the
            prefabs drawn with these files (Transform scale) and keeps their
            colliders' world size.
  digits    number pictures on one canvas, right-aligned (write_digits)
Any file may carry "phase": 1 (only a Doom 1 / Phase 1 WAD replaces it) or 2.
Words come from the WAD's own word pictures where Doom has one (WORD_LUMPS);
the kit's other lettering and its font stay.
"""
import hashlib
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import extract as X  # noqa: E402
import freedoom_music  # noqa: E402
from texture_folders import all_paths  # noqa: E402
from wad import Wad  # noqa: E402

# Kit menu words (UI/Words/<name>.png) -> the WAD's picture of that word.
# Words Doom has no picture for keep the kit's letters.
WORD_LUMPS = {
    "New Game": "M_NGAME", "Quit Game": "M_QUITG", "Options": "M_OPTION", "Off": "M_MSGOFF",
    "Choose Skill Level": "M_SKILL", "Skill 1": "M_JKILL", "Skill 2": "M_ROUGH", "Skill 3": "M_HURT",
    "Skill 4": "M_ULTRA", "Skill 5": "M_NMARE", "Save Game": "M_SAVEG", "Load Game": "M_LOADG",
    "Finished": "WIF", "Kills": "WIOSTK", "Items": "WIOSTI", "Secret": "WISCRT2", "Time": "WITIME",
}

HUD_PICTURES = {"STBAR", "STARMS", "STKEYS0", "STKEYS1", "STKEYS2"}

ACTOR_GROUPS = {"Pickups": "items", "Decorations": "decorations", "Player": "monsters"}


def actor_recipe(wad, prefix, letters, ref, group, centred=False, extra="", decoration=None):
    """The files extract_actor writes for one actor, and which lump each is."""
    frames = X.sprite_frames(wad, prefix)
    if letters is None:
        letters = "".join(sorted(frames))
    files = {}
    half_w, up, down = 1, 1, 0
    for letter in letters + extra:
        rots = frames[letter]
        rotated = 0 not in rots
        file_letter = X.FRAME_FILE_LETTER.get(letter, letter)
        for rot, (lump, flipped) in rots.items():
            if letter in letters:
                w, h, left, top, _ = wad.picture(lump)
                half_w = max(half_w, abs(left), abs(w - left))
                up = max(up, top)
                down = max(down, h - top)
            if decoration is not None:
                path = decoration[letter] + ".png"
            else:
                slot = (9 - rot) % 8 if rotated else None
                path = "%s/%s%s.png" % (ref, file_letter, "" if slot is None else slot)
            # By frame and rotation, not lump name: WADs pair mirrored
            # rotations differently (Freedoom's SKELJ8J2 is Doom's SKELJ2 + SKELJ8).
            entry = {"frame": letter, "rot": rot}
            if letter not in letters:
                entry["sizes"] = False
            files[path] = entry
    if centred:
        up = down = max(up, down)
    else:
        down = 0
    return {"kind": "actor", "group": group, "sprite": prefix, "centred": centred, "size": [half_w * 2, up + down],
            "files": files}


def build(fd2, fd1, assets):
    recipes = []

    # Textures and skies. A name Phase 1 draws differently also has a
    # "(Phase 1)" file, which only a Doom 1 WAD replaces.
    walls = [n for n in X.WALLS if n in fd2.texture_defs()]
    flats = [n for n in X.FLATS if fd2.has(n)]
    paths = all_paths(walls, flats, X.SKIES)
    for kind, names in (("wall", walls + X.SKIES), ("flat", flats)):
        files = {}
        for name in names:
            path = paths["sky" if name in X.SKIES else kind][name]
            files[path] = {"lump": name}
            if kind == "wall" and name in X.PHASE1_TEXTURES:
                files[path[:-4] + " (Phase 1).png"] = {"lump": name, "phase": 1}
        recipes.append({"kind": kind, "group": "textures", "files": files})

    # Monsters, items, decorations, effects.
    for name, (prefix, letters) in X.ENEMIES.items():
        ref = "Sprites/Enemies/" + name
        recipes.append(actor_recipe(fd2, prefix, letters, ref, "monsters", extra=X.GIBS.get(name, "")))
    for folder, things in X.PROPS.items():
        for name, prefix in things.items():
            ref = "Sprites/%s/%s" % (folder, name)
            decoration = None
            if folder == "Decorations":
                decoration = X.decoration_files(name, sorted(X.sprite_frames(fd2, prefix)))
            recipes.append(actor_recipe(fd2, prefix, None, ref, ACTOR_GROUPS[folder], decoration=decoration))
    for name, (prefix, letters) in X.EFFECTS.items():
        recipes.append(actor_recipe(fd2, prefix, letters, "Sprites/Effects/" + name, "effects", centred=True))

    # Weapons on Doom's 320x200 screen (extract_weapon).
    files = {}
    for name, frames in X.WEAPONS.items():
        lift = X.WEAPON_LIFT.get(name, 0)
        for frame, lumps in frames.items():
            layers = []
            for lump in lumps:
                layer = {"lump": lump, "x": 1, "y": 32 - X.WEAPON_RAISE, "anchor": True}
                if lift:
                    layer["yFree"] = 32 - X.WEAPON_RAISE - lift
                layers.append(layer)
            files["Sprites/Weapons/%s/%s.png" % (name, frame)] = {"w": 320, "h": 200, "layers": layers}
    recipes.append({"kind": "compose", "group": "weapons", "files": files})

    # Switch plates: a patch each.
    files = {}
    for name, (off, on) in X.SWITCH_PLATES.items():
        files["Sprites/Switch Plates/%s Off.png" % name] = {"lump": off}
        files["Sprites/Switch Plates/%s On.png" % name] = {"lump": on}
    recipes.append({"kind": "picture", "group": "decorations", "files": files})

    # Status bar, menus, intermission.
    hud, menus = {}, {}
    for name in X.UI_PICS:
        (hud if name in HUD_PICTURES else menus)["UI/Pictures/%s.png" % name] = {"lump": name}
    for word, lump in WORD_LUMPS.items():
        menus["UI/Words/%s.png" % word] = {"lump": lump}
    taken = set(X.UI_PICS) | set(X.FACES) | {lump for lumps in X.DIGITS.values() for lump in lumps}
    for name in X.picture_lumps(fd2):
        if name not in taken:
            menus["UI/Extra Pictures/%s.png" % name] = {"lump": name}
    for name in X.picture_lumps(fd1):
        if fd2.has(name) and fd1.lump(name) == fd2.lump(name):
            continue
        label = name + (" (Phase 1)" if fd2.has(name) else "")
        menus["UI/Extra Pictures/%s.png" % label] = {"lump": name, "phase": 1}
    recipes.append({"kind": "picture", "group": "hud", "files": hud})
    recipes.append({"kind": "picture", "group": "menus", "files": menus})

    files = {"UI/Faces/%s.png" % lump: {"w": 33, "h": 32, "layers": [{"lump": lump, "x": 0, "y": 0, "anchor": True}]}
             for lump in X.FACES}
    files["UI/Pictures/BARSIDE.png"] = {"w": 40, "h": 32, "layers": [{"lump": "FLOOR7_2", "x": 0, "y": 0, "flat": True, "tile": True}]}
    recipes.append({"kind": "compose", "group": "hud", "files": files})

    names = {"STTPRCNT": "percent"}
    for name, lumps in X.DIGITS.items():
        files = {"UI/Digits/%s %s.png" % (name, names.get(lump, lump[-1])): {"lump": lump} for lump in lumps}
        recipes.append({"kind": "digits", "group": "hud", "files": files})

    # Sounds and music.
    files = {}
    for folder, sounds in X.SOUNDS.items():
        for lump, name in sounds.items():
            files["Sounds/%s/%s.wav" % (folder, name)] = {"lump": lump}
    recipes.append({"kind": "sound", "group": "sounds", "files": files})
    recipes.append({"kind": "music", "group": "music",
                    "files": {path: {"lump": lump, "phase": phase} for phase, lump, path in freedoom_music.song_files()}})

    # Only what the template has; each with its MD5.
    md5, missing = {}, []
    for recipe in recipes:
        for path in list(recipe["files"]):
            full = os.path.join(assets, path)
            if not os.path.isfile(full):
                missing.append(path)
                del recipe["files"][path]
                continue
            with open(full, "rb") as f:
                md5[path] = hashlib.md5(f.read()).hexdigest()
    recipes = [r for r in recipes if r["files"]]
    return recipes, md5, missing


def main():
    fd2, fd1, project = Wad(sys.argv[1]), Wad(sys.argv[2]), sys.argv[3]
    recipes, md5, missing = build(fd2, fd1, os.path.join(project, "Assets"))
    out = {
        "about": "How the editor makes this template's art, sounds and music from a Doom WAD dropped on the project "
                 "(Import WAD > Replace the template's art). Written by Tools/FpsKit/wad_swap.py.",
        "version": 1,
        "groups": ["textures", "monsters", "items", "decorations", "effects", "weapons", "hud", "menus", "sounds", "music"],
        "recipes": recipes,
        "md5": md5,
    }
    with open(os.path.join(project, "WadSwap.json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(out, f, indent=1, sort_keys=False)
        f.write("\n")
    print("%d files in %d recipes" % (len(md5), len(recipes)))
    if missing:
        print("not in the template (left out): %d, e.g. %s" % (len(missing), ", ".join(missing[:8])))


if __name__ == "__main__":
    main()
