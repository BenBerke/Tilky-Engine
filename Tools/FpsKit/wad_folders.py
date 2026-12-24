"""Writes the Classic FPS Kit's WadFolders.json: which folder each picture and
sound of a dropped Doom WAD goes in, so an import is sorted the way the kit's
own Assets are (Walls/Metal, Sprites/Enemies/Imp, Sounds/Weapons...).

usage: python -I wad_folders.py [template project folder]

The editor reads it when a WAD is dropped on a project made from this template
(src/Editor/Wad/WadFolders.cpp); other projects get plain Walls/, Flats/... folders.

Rules come from the kit's own tables (texture_folders.py, extract.py), so the
same names land in the same folders as the kit's Freedoom art. Each kind's
rules are tried in order, first match wins; a name nothing matches goes in
"other". Patterns are lump names with * and ? (case ignored).

A rule's "doom" folder is used instead of "folder" when the WAD is one of id's
(DOOM.WAD, DOOM2.WAD, ...; for an add-on WAD, the game WAD it is imported over):
the kit's names are Freedoom's (Serpentipede), Doom players know it as the Imp.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import extract as X  # noqa: E402
from texture_folders import RULES as TEXTURE_RULES  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_PROJECT = os.path.join(HERE, "..", "..", "Templates", "fps-kit", "project")

OTHER = "Other"

# The kit's (Freedoom's) name -> Doom's, where they differ. Keyed by the folder
# under Sprites the kit uses, so "Minigun" the pickup and the weapon in hand
# can differ if ever needed.
DOOM_NAMES = {
    "Enemies": {
        "Zombie": "Zombieman", "Shotgun Zombie": "Shotgun Guy", "Minigun Zombie": "Heavy Weapon Dude",
        "Serpentipede": "Imp", "Flesh Worm": "Demon", "Trilobite": "Cacodemon", "Deadflare": "Lost Soul",
        "Pain Bringer": "Hell Knight", "Pain Lord": "Baron of Hell", "Hangman": "Revenant", "Combat Slug": "Mancubus",
        "Technospider": "Arachnotron", "Matribite": "Pain Elemental", "Assault Tripod": "Cyberdemon",
        "Large Technospider": "Spider Mastermind", "Sailor": "Wolfenstein SS", "Necromancer": "Arch-Vile",
        "Captive Pod": "Commander Keen", "Boss Brain": "Icon of Sin",
    },
    "Pickups": {
        "Ammo Box": "Box of Bullets", "Shell Box": "Box of Shells", "Rocket Box": "Box of Rockets",
        "Cell": "Energy Cell", "Cell Pack": "Energy Cell Pack", "Soul Sphere": "Soulsphere", "Mega Sphere": "Megasphere",
        "Blue Armor": "Mega Armor", "Red Key": "Red Keycard", "Blue Key": "Blue Keycard", "Yellow Key": "Yellow Keycard",
        "Red Skull": "Red Skull Key", "Blue Skull": "Blue Skull Key", "Yellow Skull": "Yellow Skull Key",
        "Invisibility": "Partial Invisibility", "Radiation Suit": "Radiation Shielding Suit",
        "Light Goggles": "Light Amplification Visor", "Area Map": "Computer Area Map", "Minigun": "Chaingun",
        "Plasma Rifle": "Plasma Gun", "SKAG 1337": "BFG9000",
    },
    "Weapons": {"Minigun": "Chaingun", "Plasma Rifle": "Plasma Gun", "SKAG 1337": "BFG9000"},
    "Effects": {
        "Puff": "Bullet Puff", "Fireball": "Imp Fireball", "Plasma Ball Red": "Cacodemon Fireball",
        "Plasma Ball Green": "Baron Fireball", "SKAG Ball": "BFG Ball", "SKAG Hit": "BFG Hit", "SKAG Splash": "BFG Splash",
        "Tracer": "Revenant Missile", "Tracer Hit": "Revenant Missile Hit", "Slug Ball": "Mancubus Fireball",
        "Spider Plasma": "Arachnotron Plasma", "Spider Hit": "Arachnotron Plasma Hit", "Item Fog": "Item Respawn Fog",
        "Necromancer Fire": "Arch-Vile Fire",
    },
    "Decorations": {
        "Barrel": "Exploding Barrel", "Column": "Floor Lamp", "Tech Pillar": "Tall Techno Column",
        "Tall Lamp": "Tall Techno Lamp", "Short Lamp": "Short Techno Lamp", "Heart Pillar": "Pillar with Heart",
        "Skull Pillar": "Pillar with Skull", "Floating Skull": "Floating Skull Rock", "Blue Torch": "Tall Blue Firestick",
        "Green Torch": "Tall Green Firestick", "Red Torch": "Tall Red Firestick", "Short Blue Torch": "Short Blue Firestick",
        "Short Green Torch": "Short Green Firestick", "Short Red Torch": "Short Red Firestick", "Big Tree": "Large Brown Tree",
        "Stump": "Stalagmite", "Skull Pile": "Pool of Blood and Flesh", "Impaled": "Impaled Human",
        "Skull On Pole": "Skull on a Pole", "Skulls On Pole": "Skewer with Heads", "Fire Shrine": "Pile of Skulls and Candles",
        "Impaled Twitching": "Twitching Impaled Human", "Gore Pile": "Pool of Brains", "Hanging Meat": "Hanging Leg",
        "Hanging Body": "Hanging Victim Arms Out", "Hanging Torso": "Hanging Victim One-Legged",
        "Hanging Twitch": "Hanging Victim Twitching", "Hanging Legs": "Hanging Pair of Legs",
    },
}

# Pictures outside the marker sections (status bar, menus, screens), sorted
# like the kit's UI folder. First match wins.
GRAPHIC_RULES = [
    (["STF*"], "Faces"),
    (["STTNUM*", "STTPRCNT", "STTMINUS", "STYSNUM*", "STGNUM*", "AMMNUM*", "WINUM*", "WIMINUS", "WIPCNT", "WICOLON"], "Digits"),
    (["STCFN*", "FONT*"], "Font"),
    (["M_SKULL*", "M_DOOM", "M_THERM*", "M_LSLEFT", "M_LSCNTR", "M_LSRGHT", "M_CELL*"], "Menu"),
    (["M_*"], "Words"),
    (["WI*", "CWILV*"], "Intermission"),
    (["ST*", "BRDR*"], "Status Bar"),
    (["TITLEPIC", "INTERPIC", "BOSSBACK", "CREDIT", "HELP*", "VICTORY*", "ENDPIC", "END?", "PFUB*"], "Pictures"),
]


def rule(patterns, folder, doom=None):
    out = {"match": patterns, "folder": folder}
    if doom and doom != folder:
        out["doom"] = doom
    return out


def texture_rules(kind):
    rules = []
    if kind == "wall":
        rules.append(rule(list(X.SKIES), "Sky"))  # skies are walls in a WAD
    for rule_kind, patterns, folder in TEXTURE_RULES:
        if rule_kind in ("*", kind):
            rules.append(rule(list(patterns), folder))
    return rules


def lump_prefix(lump):
    return lump[:4]


def sprite_rules():
    rules = []

    def add(group, name, prefixes):
        doom = DOOM_NAMES.get(group, {}).get(name)
        rules.append(rule(sorted({p + "*" for p in prefixes}), "%s/%s" % (group, name), doom and "%s/%s" % (group, doom)))

    for name, (prefix, _) in X.ENEMIES.items():
        add("Enemies", name, [prefix])
    for group, things in X.PROPS.items():
        for name, prefix in things.items():
            add(group, name, [prefix])
    for name, (prefix, _) in X.EFFECTS.items():
        add("Effects", name, [prefix])
    for name, frames in X.WEAPONS.items():
        add("Weapons", name, [lump_prefix(lump) for lumps in frames.values() for lump in lumps])
    return rules


def sound_rules():
    return [rule(sorted(lumps), folder) for folder, lumps in X.SOUNDS.items()]


def check_unique(kind, rules):
    """A sprite prefix in two rules would make the second one dead."""
    seen = {}
    for r in rules:
        for p in r["match"]:
            if p in seen and seen[p] != r["folder"]:
                raise ValueError("%s pattern %s is in both %s and %s" % (kind, p, seen[p], r["folder"]))
            seen[p] = r["folder"]


def main():
    project = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_PROJECT
    kinds = {
        "wall": texture_rules("wall"),
        "flat": texture_rules("flat"),
        "sprite": sprite_rules(),
        "graphic": [rule(patterns, folder) for patterns, folder in GRAPHIC_RULES],
        "sound": sound_rules(),
    }
    check_unique("sprite", kinds["sprite"])
    check_unique("sound", kinds["sound"])
    out = {
        "about": "Which folder each wall, flat, sprite, picture and sound of a WAD dropped on this project goes in "
                 "(under WAD/<name>/Walls, Flats, ...). Rules per kind, first match wins, * and ? patterns; \"doom\" "
                 "is the folder for id's WADs. Written by Tools/FpsKit/wad_folders.py.",
        "version": 1,
        "other": OTHER,
        "kinds": kinds,
    }
    path = os.path.join(project, "WadFolders.json")
    # One rule a line: easy to read and to edit by hand.
    text = json.dumps({k: v for k, v in out.items() if k != "kinds"}, indent=1)[:-2] + ',\n "kinds": {\n'
    text += ",\n".join('  "%s": [\n%s\n  ]' % (kind, ",\n".join("   " + json.dumps(r) for r in rules))
                       for kind, rules in kinds.items())
    text += "\n }\n}\n"
    json.loads(text)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("%s: %s" % (os.path.normpath(path), ", ".join("%d %s rules" % (len(v), k) for k, v in kinds.items())))


if __name__ == "__main__":
    main()
