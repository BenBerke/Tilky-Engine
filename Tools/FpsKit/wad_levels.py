"""Writes Templates/fps-kit/project/WadLevels.json: how the editor turns a Doom
WAD's maps into Tilky levels made of the FPS kit (see Headers/Editor/Wad/WadLevels.hpp).

usage: python -I Tools/FpsKit/wad_levels.py

The JSON is meant to be edited by hand too (it is the user's recipe). This script
is only the first version of it, written from Doom's own tables (p_spec.c,
p_switch.c, info.c, g_game.c). Running it again overwrites hand edits.

Units: Doom's. Speeds in units a second (Doom's per tic x 35), waits in tics.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "Templates", "fps-kit", "project", "WadLevels.json")

FLOOR = 35.0          # FLOORSPEED: 1 unit a tic
CEIL = 35.0           # CEILSPEED
DOOR = 70.0           # VDOORSPEED
BLAZE = DOOR * 4
LIFT = 140.0          # PLATSPEED * 4
LIFT_BLAZE = 280.0    # PLATSPEED * 8
PLAT_SLOW = 17.5      # PLATSPEED / 2: the raise-and-change plats


def door(trigger, kind, label, *, speed=DOOR, blaze=False, key=None, monsters=False, manual=False):
    d = {"trigger": trigger, "action": "door", "type": kind, "label": label, "speed": speed}
    if blaze:
        d["blaze"] = True
    if key:
        d["key"] = key
    if monsters:
        d["monsters"] = True
        d["monstersOpen"] = True
    if manual:
        d["manual"] = True
    if kind == "closeWaitOpen":
        d["waitTics"] = 30 * 35
    return d


def floor(trigger, to, label, *, speed=FLOOR, offset=None, change=None, model=None, crush=False):
    d = {"trigger": trigger, "action": "floor", "to": to, "label": label, "speed": speed}
    if offset is not None:
        d["offset"] = offset
    if change:
        d["change"] = change
        d["model"] = model or "trigger"
    if crush:
        d["crush"] = True
    return d


def ceiling(trigger, to, label, *, speed=CEIL, offset=None):
    d = {"trigger": trigger, "action": "ceiling", "to": to, "label": label, "speed": speed}
    if offset is not None:
        d["offset"] = offset
    return d


def lift(trigger, kind, label, *, speed=LIFT, monsters=False):
    d = {"trigger": trigger, "action": "lift", "type": kind, "label": label, "speed": speed, "waitTics": 105}
    if monsters:
        d["monsters"] = True
    return d


def crusher(trigger, op, label, *, speed=CEIL, fast=False, silent=False):
    d = {"trigger": trigger, "action": "crusher", "op": op, "label": label, "speed": speed}
    if fast:
        d["fast"] = True
    if silent:
        d["silent"] = True
    return d


def light(trigger, to, label, value=None):
    d = {"trigger": trigger, "action": "light", "to": to, "label": label}
    if value is not None:
        d["value"] = value
    return d


def stairs(trigger, label, step, speed):
    return {"trigger": trigger, "action": "stairs", "label": label, "step": step, "speed": speed}


def teleport(trigger, *, monsters=True, monsters_only=False):
    d = {"trigger": trigger, "action": "teleport"}
    if monsters_only:
        d["monstersOnly"] = True
    elif monsters:
        d["monsters"] = True
    return d


def exit_(trigger, kind="normal"):
    return {"trigger": trigger, "action": "exit", "type": kind}


# Doom's vanilla line specials (p_spec.c P_CrossSpecialLine / P_UseSpecialLine /
# P_ShootSpecialLine). 78 and 85 are not vanilla; 141 is the silent crusher.
SPECIALS = {
    1: door("DR", "openWaitClose", "Door", monsters=True, manual=True),
    2: door("W1", "openStay", "Open Door"),
    3: door("W1", "closeStay", "Close Door"),
    4: door("W1", "openWaitClose", "Door", monsters=True),
    5: floor("W1", "lowestNeighborCeilingCapped", "Raise Floor"),
    6: crusher("W1", "start", "Crusher", speed=CEIL * 2, fast=True),
    7: stairs("S1", "Stairs", 8, FLOOR / 4),
    8: stairs("W1", "Stairs", 8, FLOOR / 4),
    9: {"trigger": "S1", "action": "donut", "label": "Donut", "speed": FLOOR / 2},
    10: lift("W1", "downWaitUp", "Lift", monsters=True),
    11: exit_("S1"),
    12: light("W1", "brightestNeighbor", "Lights On"),
    13: light("W1", "value", "Lights On", 255),
    14: floor("S1", "relative", "Raise Floor 32", speed=PLAT_SLOW, offset=32, change="texture"),
    15: floor("S1", "relative", "Raise Floor 24", speed=PLAT_SLOW, offset=24, change="texture"),
    16: door("W1", "closeWaitOpen", "Close Door 30s"),
    17: light("W1", "strobe", "Strobe"),
    18: floor("S1", "nextHigherNeighborFloor", "Raise Floor"),
    19: floor("W1", "highestNeighborFloor", "Lower Floor"),
    20: floor("S1", "nextHigherNeighborFloor", "Raise Floor", speed=PLAT_SLOW, change="textureClearType"),
    21: lift("S1", "downWaitUp", "Lift"),
    22: floor("W1", "nextHigherNeighborFloor", "Raise Floor", speed=PLAT_SLOW, change="textureClearType"),
    23: floor("S1", "lowestNeighborFloor", "Lower Floor"),
    24: floor("G1", "lowestNeighborCeilingCapped", "Raise Floor"),
    25: crusher("W1", "start", "Crusher"),
    26: door("DR", "openWaitClose", "Blue Door", key="blue", manual=True),
    27: door("DR", "openWaitClose", "Yellow Door", key="yellow", manual=True),
    28: door("DR", "openWaitClose", "Red Door", key="red", manual=True),
    29: door("S1", "openWaitClose", "Door"),
    30: floor("W1", "shortestLowerTexture", "Raise Floor"),
    31: door("D1", "openStay", "Door", manual=True),
    32: door("D1", "openStay", "Blue Door", key="blue", manual=True),
    33: door("D1", "openStay", "Red Door", key="red", manual=True),
    34: door("D1", "openStay", "Yellow Door", key="yellow", manual=True),
    35: light("W1", "value", "Lights Off", 35),
    36: floor("W1", "highestNeighborFloorAbove", "Lower Floor", speed=FLOOR * 4, offset=8),
    37: floor("W1", "lowestNeighborFloor", "Lower Floor", change="textureAndType", model="numeric"),
    38: floor("W1", "lowestNeighborFloor", "Lower Floor"),
    39: teleport("W1"),
    # Doom raises the ceiling AND lowers the floor (EV_DoCeiling + EV_DoFloor).
    40: dict(ceiling("W1", "highestNeighborCeiling", "Open Up"), also=floor("W1", "lowestNeighborFloor", "Open Up")),
    41: ceiling("S1", "floor", "Lower Ceiling"),
    42: door("SR", "closeStay", "Close Door"),
    43: ceiling("SR", "floor", "Lower Ceiling"),
    44: crusher("W1", "lowerAndCrush", "Crusher"),
    45: floor("SR", "highestNeighborFloor", "Lower Floor"),
    46: door("GR", "openStay", "Open Door"),
    47: floor("G1", "nextHigherNeighborFloor", "Raise Floor", speed=PLAT_SLOW, change="textureClearType"),
    48: {"action": "scroll", "speed": 35.0},
    49: crusher("S1", "start", "Crusher"),
    50: door("S1", "closeStay", "Close Door"),
    51: exit_("S1", "secret"),
    52: exit_("W1"),
    53: lift("W1", "perpetual", "Moving Floor"),
    54: lift("W1", "stop", "Stop Moving Floor"),
    55: crusher("S1", "raiseFloor", "Crushing Floor"),
    56: crusher("W1", "raiseFloor", "Crushing Floor"),
    57: crusher("W1", "stop", "Stop Crusher"),
    58: floor("W1", "relative", "Raise Floor 24", offset=24),
    59: floor("W1", "relative", "Raise Floor 24", offset=24, change="textureAndType"),
    60: floor("SR", "lowestNeighborFloor", "Lower Floor"),
    61: door("SR", "openStay", "Open Door"),
    62: lift("SR", "downWaitUp", "Lift"),
    63: door("SR", "openWaitClose", "Door"),
    64: floor("SR", "lowestNeighborCeilingCapped", "Raise Floor"),
    65: crusher("SR", "raiseFloor", "Crushing Floor"),
    66: floor("SR", "relative", "Raise Floor 24", speed=PLAT_SLOW, offset=24, change="texture"),
    67: floor("SR", "relative", "Raise Floor 32", speed=PLAT_SLOW, offset=32, change="texture"),
    68: floor("SR", "nextHigherNeighborFloor", "Raise Floor", speed=PLAT_SLOW, change="textureClearType"),
    69: floor("SR", "nextHigherNeighborFloor", "Raise Floor"),
    70: floor("SR", "highestNeighborFloorAbove", "Lower Floor", speed=FLOOR * 4, offset=8),
    71: floor("S1", "highestNeighborFloorAbove", "Lower Floor", speed=FLOOR * 4, offset=8),
    72: crusher("WR", "lowerAndCrush", "Crusher"),
    73: crusher("WR", "start", "Crusher"),
    74: crusher("WR", "stop", "Stop Crusher"),
    75: door("WR", "closeStay", "Close Door"),
    76: door("WR", "closeWaitOpen", "Close Door 30s"),
    77: crusher("WR", "start", "Crusher", speed=CEIL * 2, fast=True),
    79: light("WR", "value", "Lights Off", 35),
    80: light("WR", "brightestNeighbor", "Lights On"),
    81: light("WR", "value", "Lights On", 255),
    82: floor("WR", "lowestNeighborFloor", "Lower Floor"),
    83: floor("WR", "highestNeighborFloor", "Lower Floor"),
    84: floor("WR", "lowestNeighborFloor", "Lower Floor", change="textureAndType", model="numeric"),
    86: door("WR", "openStay", "Open Door"),
    87: lift("WR", "perpetual", "Moving Floor"),
    88: lift("WR", "downWaitUp", "Lift", monsters=True),
    89: lift("WR", "stop", "Stop Moving Floor"),
    90: door("WR", "openWaitClose", "Door"),
    91: floor("WR", "lowestNeighborCeilingCapped", "Raise Floor"),
    92: floor("WR", "relative", "Raise Floor 24", offset=24),
    93: floor("WR", "relative", "Raise Floor 24", offset=24, change="textureAndType"),
    94: crusher("WR", "raiseFloor", "Crushing Floor"),
    95: floor("WR", "nextHigherNeighborFloor", "Raise Floor", speed=PLAT_SLOW, change="textureClearType"),
    96: floor("WR", "shortestLowerTexture", "Raise Floor"),
    97: teleport("WR"),
    98: floor("WR", "highestNeighborFloorAbove", "Lower Floor", speed=FLOOR * 4, offset=8),
    99: door("SR", "openStay", "Blue Door", speed=BLAZE, blaze=True, key="blue"),
    100: stairs("W1", "Stairs", 16, FLOOR * 4),
    101: floor("S1", "lowestNeighborCeilingCapped", "Raise Floor"),
    102: floor("S1", "highestNeighborFloor", "Lower Floor"),
    103: door("S1", "openStay", "Open Door"),
    104: light("W1", "darkestNeighbor", "Lights Off"),
    105: door("WR", "openWaitClose", "Fast Door", speed=BLAZE, blaze=True),
    106: door("WR", "openStay", "Fast Door", speed=BLAZE, blaze=True),
    107: door("WR", "closeStay", "Fast Door", speed=BLAZE, blaze=True),
    108: door("W1", "openWaitClose", "Fast Door", speed=BLAZE, blaze=True),
    109: door("W1", "openStay", "Fast Door", speed=BLAZE, blaze=True),
    110: door("W1", "closeStay", "Fast Door", speed=BLAZE, blaze=True),
    111: door("S1", "openWaitClose", "Fast Door", speed=BLAZE, blaze=True),
    112: door("S1", "openStay", "Fast Door", speed=BLAZE, blaze=True),
    113: door("S1", "closeStay", "Fast Door", speed=BLAZE, blaze=True),
    114: door("SR", "openWaitClose", "Fast Door", speed=BLAZE, blaze=True),
    115: door("SR", "openStay", "Fast Door", speed=BLAZE, blaze=True),
    116: door("SR", "closeStay", "Fast Door", speed=BLAZE, blaze=True),
    117: door("DR", "openWaitClose", "Fast Door", speed=BLAZE, blaze=True, manual=True),
    118: door("D1", "openStay", "Fast Door", speed=BLAZE, blaze=True, manual=True),
    119: floor("W1", "nextHigherNeighborFloor", "Raise Floor"),
    120: lift("WR", "downWaitUp", "Fast Lift", speed=LIFT_BLAZE),
    121: lift("W1", "downWaitUp", "Fast Lift", speed=LIFT_BLAZE),
    122: lift("S1", "downWaitUp", "Fast Lift", speed=LIFT_BLAZE),
    123: lift("SR", "downWaitUp", "Fast Lift", speed=LIFT_BLAZE),
    124: exit_("W1", "secret"),
    125: teleport("W1", monsters_only=True),
    126: teleport("WR", monsters_only=True),
    127: stairs("S1", "Stairs", 16, FLOOR * 4),
    128: floor("WR", "nextHigherNeighborFloor", "Raise Floor"),
    129: floor("WR", "nextHigherNeighborFloor", "Raise Floor", speed=FLOOR * 4),
    130: floor("W1", "nextHigherNeighborFloor", "Raise Floor", speed=FLOOR * 4),
    131: floor("S1", "nextHigherNeighborFloor", "Raise Floor", speed=FLOOR * 4),
    132: floor("SR", "nextHigherNeighborFloor", "Raise Floor", speed=FLOOR * 4),
    133: door("S1", "openStay", "Blue Door", speed=BLAZE, blaze=True, key="blue"),
    134: door("SR", "openStay", "Red Door", speed=BLAZE, blaze=True, key="red"),
    135: door("S1", "openStay", "Red Door", speed=BLAZE, blaze=True, key="red"),
    136: door("SR", "openStay", "Yellow Door", speed=BLAZE, blaze=True, key="yellow"),
    137: door("S1", "openStay", "Yellow Door", speed=BLAZE, blaze=True, key="yellow"),
    138: light("SR", "value", "Lights On", 255),
    139: light("SR", "value", "Lights Off", 35),
    140: floor("S1", "relative", "Raise Floor 512", offset=512),
    141: crusher("W1", "start", "Crusher", silent=True),
}

# Doom's sector types (p_spec.c P_SpawnSpecials, P_PlayerInSpecialSector).
SECTOR_TYPES = {
    1: {"light": {"type": "flicker", "brightTics": 64, "dimTics": 7}},
    2: {"light": {"type": "strobe", "brightTics": 5, "dimTics": 15}},
    3: {"light": {"type": "strobe", "brightTics": 5, "dimTics": 35}},
    4: {"preset": "Presets/Damage Floor 20.sectorpreset", "damage": True,
        "light": {"type": "strobe", "brightTics": 5, "dimTics": 15}},
    5: {"preset": "Presets/Damage Floor 10.sectorpreset", "damage": True},
    7: {"preset": "Presets/Damage Floor 5.sectorpreset", "damage": True},
    8: {"light": {"type": "glow", "speed": 280}},
    9: {"preset": "Presets/Secret.sectorpreset"},
    10: {"door": {"type": "close", "afterSeconds": 30}},
    11: {"preset": "Presets/Exit Damage Floor.sectorpreset", "damage": True, "exitLevel": True},
    12: {"light": {"type": "strobe", "brightTics": 5, "dimTics": 35, "sync": True}},
    13: {"light": {"type": "strobe", "brightTics": 5, "dimTics": 15, "sync": True}},
    14: {"door": {"type": "open", "afterSeconds": 300}},
    16: {"preset": "Presets/Damage Floor 20.sectorpreset", "damage": True},
    17: {"light": {"type": "fireFlicker", "intervalTics": 4}},
}

# Doom thing number -> kit prefab (the Freedoom names). info.c / the Doom wiki.
P = "Prefabs/"
THINGS = {
    1: {"player": True},
    2: {"skip": True}, 3: {"skip": True}, 4: {"skip": True}, 11: {"skip": True},  # other players, deathmatch
    14: {"prefab": P + "Level Logic/Teleport Destination.prefab", "teleportDestination": True},
    # Monsters
    3004: {"prefab": P + "Enemies/Zombie.prefab"},                 # Former Human
    9: {"prefab": P + "Enemies/Shotgun Zombie.prefab"},            # Former Sergeant
    65: {"prefab": P + "Enemies/Minigun Zombie.prefab"},           # Chaingunner
    3001: {"prefab": P + "Enemies/Serpentipede.prefab"},           # Imp
    3002: {"prefab": P + "Enemies/Flesh Worm.prefab"},             # Demon
    58: {"prefab": P + "Enemies/Stealth Worm.prefab"},             # Spectre
    3006: {"prefab": P + "Enemies/Deadflare.prefab"},              # Lost Soul
    3005: {"prefab": P + "Enemies/Trilobite.prefab"},              # Cacodemon
    69: {"prefab": P + "Enemies/Pain Bringer.prefab"},             # Hell Knight
    3003: {"prefab": P + "Enemies/Pain Lord.prefab"},              # Baron of Hell
    68: {"prefab": P + "Enemies/Technospider.prefab"},             # Arachnotron
    71: {"prefab": P + "Enemies/Matribite.prefab"},                # Pain Elemental
    66: {"prefab": P + "Enemies/Hangman.prefab"},                  # Revenant
    67: {"prefab": P + "Enemies/Combat Slug.prefab"},              # Mancubus
    64: {"prefab": P + "Enemies/Necromancer.prefab"},              # Arch-vile
    7: {"prefab": P + "Enemies/Large Technospider.prefab"},        # Spider Mastermind
    16: {"prefab": P + "Enemies/Assault Tripod.prefab"},           # Cyberdemon
    84: {"prefab": P + "Enemies/Sailor.prefab"},                   # Wolfenstein SS
    72: {"prefab": P + "Enemies/Captive Pod.prefab"},              # Commander Keen
    88: {"prefab": P + "Enemies/Boss Brain.prefab"},               # Icon of Sin
    89: {"prefab": P + "Level Logic/Boss Spitter.prefab"},         # monster spawner
    87: {"prefab": P + "Level Logic/Boss Target.prefab"},          # spawn spot
    # Weapons
    2005: {"prefab": P + "Weapons/Pickups/Chainsaw.prefab"},
    2001: {"prefab": P + "Weapons/Pickups/Shotgun.prefab"},
    82: {"prefab": P + "Weapons/Pickups/Super Shotgun.prefab"},
    2002: {"prefab": P + "Weapons/Pickups/Minigun.prefab"},
    2003: {"prefab": P + "Weapons/Pickups/Rocket Launcher.prefab"},
    2004: {"prefab": P + "Weapons/Pickups/Plasma Rifle.prefab"},
    2006: {"prefab": P + "Weapons/Pickups/SKAG 1337.prefab"},
    # Ammo
    2007: {"prefab": P + "Pickups/Ammo/Clip.prefab"},
    2048: {"prefab": P + "Pickups/Ammo/Ammo Box.prefab"},
    2008: {"prefab": P + "Pickups/Ammo/Shells.prefab"},
    2049: {"prefab": P + "Pickups/Ammo/Shell Box.prefab"},
    2010: {"prefab": P + "Pickups/Ammo/Rocket.prefab"},
    2046: {"prefab": P + "Pickups/Ammo/Rocket Box.prefab"},
    2047: {"prefab": P + "Pickups/Ammo/Cell.prefab"},
    17: {"prefab": P + "Pickups/Ammo/Cell Pack.prefab"},
    8: {"prefab": P + "Pickups/Ammo/Backpack.prefab"},
    # Health and armor
    2011: {"prefab": P + "Pickups/Health/Stimpack.prefab"},
    2012: {"prefab": P + "Pickups/Health/Medikit.prefab"},
    2014: {"prefab": P + "Pickups/Health/Health Bonus.prefab"},
    2013: {"prefab": P + "Pickups/Health/Soul Sphere.prefab"},
    83: {"prefab": P + "Pickups/Health/Mega Sphere.prefab"},
    2015: {"prefab": P + "Pickups/Armor/Armor Bonus.prefab"},
    2018: {"prefab": P + "Pickups/Armor/Green Armor.prefab"},
    2019: {"prefab": P + "Pickups/Armor/Blue Armor.prefab"},
    # Power-ups
    2023: {"prefab": P + "Pickups/Powerups/Berserk.prefab"},
    2022: {"prefab": P + "Pickups/Powerups/Invulnerability.prefab"},
    2024: {"prefab": P + "Pickups/Powerups/Partial Invisibility.prefab"},
    2025: {"prefab": P + "Pickups/Powerups/Radiation Suit.prefab"},
    2045: {"prefab": P + "Pickups/Powerups/Vision Goggles.prefab"},
    2026: {"prefab": P + "Pickups/Powerups/Computer Map.prefab"},
    # Keys
    5: {"prefab": P + "Pickups/Keys/Blue Key.prefab"},
    6: {"prefab": P + "Pickups/Keys/Yellow Key.prefab"},
    13: {"prefab": P + "Pickups/Keys/Red Key.prefab"},
    40: {"prefab": P + "Pickups/Keys/Blue Skull.prefab"},
    39: {"prefab": P + "Pickups/Keys/Yellow Skull.prefab"},
    38: {"prefab": P + "Pickups/Keys/Red Skull.prefab"},
    # Hazards and lights
    2035: {"prefab": P + "Hazards/Explosive Barrel.prefab"},
    70: {"prefab": P + "Decorations/Burning Barrel.prefab"},
    34: {"prefab": P + "Decorations/Candle.prefab"},
    35: {"prefab": P + "Decorations/Candelabra.prefab"},
    85: {"prefab": P + "Decorations/Tall Lamp.prefab"},
    86: {"prefab": P + "Decorations/Short Lamp.prefab"},
    2028: {"prefab": P + "Decorations/Column.prefab"},
    44: {"prefab": P + "Decorations/Blue Torch.prefab"},
    45: {"prefab": P + "Decorations/Green Torch.prefab"},
    46: {"prefab": P + "Decorations/Red Torch.prefab"},
    55: {"prefab": P + "Decorations/Short Blue Torch.prefab"},
    56: {"prefab": P + "Decorations/Short Green Torch.prefab"},
    57: {"prefab": P + "Decorations/Short Red Torch.prefab"},
    # Pillars, trees, gore
    30: {"prefab": P + "Decorations/Tall Green Pillar.prefab"},
    31: {"prefab": P + "Decorations/Short Green Pillar.prefab"},
    32: {"prefab": P + "Decorations/Tall Red Pillar.prefab"},
    33: {"prefab": P + "Decorations/Short Red Pillar.prefab"},
    36: {"prefab": P + "Decorations/Heart Pillar.prefab"},
    37: {"prefab": P + "Decorations/Skull Pillar.prefab"},
    48: {"prefab": P + "Decorations/Tech Pillar.prefab"},
    41: {"prefab": P + "Decorations/Evil Eye.prefab"},
    42: {"prefab": P + "Decorations/Floating Skull.prefab"},
    43: {"prefab": P + "Decorations/Burnt Tree.prefab"},
    54: {"prefab": P + "Decorations/Big Tree.prefab"},
    47: {"prefab": P + "Decorations/Stump.prefab"},
    24: {"prefab": P + "Decorations/Skull Pile.prefab"},           # POL5 pool of blood and flesh
    25: {"prefab": P + "Decorations/Impaled.prefab"},              # POL1
    26: {"prefab": P + "Decorations/Impaled Twitching.prefab"},    # POL6
    27: {"prefab": P + "Decorations/Skull On Pole.prefab"},        # POL4
    28: {"prefab": P + "Decorations/Skulls On Pole.prefab"},       # POL2
    29: {"prefab": P + "Decorations/Fire Shrine.prefab"},          # POL3 pile of skulls and candles
    # Hanging bodies: 49-53 block, 59-63 are the same pictures without blocking
    49: {"prefab": P + "Decorations/Hanging Twitch.prefab"},
    63: {"prefab": P + "Decorations/Hanging Twitch.prefab"},
    50: {"prefab": P + "Decorations/Hanging Body.prefab"},
    59: {"prefab": P + "Decorations/Hanging Body.prefab"},
    51: {"prefab": P + "Decorations/Hanging Legs.prefab"},
    61: {"prefab": P + "Decorations/Hanging Legs.prefab"},
    52: {"prefab": P + "Decorations/Hanging Torso.prefab"},
    60: {"prefab": P + "Decorations/Hanging Torso.prefab"},
    53: {"prefab": P + "Decorations/Hanging Meat.prefab"},
    62: {"prefab": P + "Decorations/Hanging Meat.prefab"},
    73: {"prefab": P + "Decorations/Hanging Victim 1.prefab"},
    74: {"prefab": P + "Decorations/Hanging Victim 2.prefab"},
    75: {"prefab": P + "Decorations/Hanging Victim 3.prefab"},
    76: {"prefab": P + "Decorations/Hanging Victim 4.prefab"},
    77: {"prefab": P + "Decorations/Hanging Victim 5.prefab"},
    78: {"prefab": P + "Decorations/Hanging Victim 6.prefab"},
    79: {"prefab": P + "Decorations/Blood Pool.prefab"},
    80: {"prefab": P + "Decorations/Small Blood Pool.prefab"},
    81: {"prefab": P + "Decorations/Gore Pile.prefab"},
    # Corpses
    10: {"prefab": P + "Decorations/Bloody Mess.prefab"},
    12: {"prefab": P + "Decorations/Bloody Mess.prefab"},
    15: {"prefab": P + "Decorations/Dead Player.prefab"},
    18: {"prefab": P + "Decorations/Dead Zombie.prefab"},
    19: {"prefab": P + "Decorations/Dead Shotgun Zombie.prefab"},
    20: {"prefab": P + "Decorations/Dead Serpentipede.prefab"},
    21: {"prefab": P + "Decorations/Dead Flesh Worm.prefab"},
    22: {"prefab": P + "Decorations/Dead Trilobite.prefab"},
    23: {"skip": True},  # dead Lost Soul: vanishes at once in Doom
}

# p_spec.c animdefs: first and last of each range, 8 tics a frame.
ANIMATIONS = [
    (True, "NUKAGE1", "NUKAGE3"), (True, "FWATER1", "FWATER4"), (True, "SWATER1", "SWATER4"),
    (True, "LAVA1", "LAVA4"), (True, "BLOOD1", "BLOOD3"), (True, "RROCK05", "RROCK08"),
    (True, "SLIME01", "SLIME04"), (True, "SLIME05", "SLIME08"), (True, "SLIME09", "SLIME12"),
    (False, "BLODGR1", "BLODGR4"), (False, "SLADRIP1", "SLADRIP3"), (False, "BLODRIP1", "BLODRIP4"),
    (False, "FIREWALA", "FIREWALL"), (False, "GSTFONT1", "GSTFONT3"), (False, "FIRELAVA", "FIRELAV3"),
    (False, "FIREMAG1", "FIREMAG3"), (False, "FIREBLU1", "FIREBLU2"), (False, "ROCKRED1", "ROCKRED3"),
    (False, "BFALL1", "BFALL4"), (False, "SFALL1", "SFALL4"), (False, "WFALL1", "WFALL4"),
    (False, "DBRAIN1", "DBRAIN4"),
]

# p_switch.c alphSwitchList.
SWITCHES = [
    "BRCOM", "BRIK", "BRN1", "BRN2", "BRNGN", "BROWN", "COMM", "COMP", "DIRT", "EXIT", "GRAY", "GRAY1",
    "METAL", "PIPE", "SLAD", "STARG", "STON1", "STON2", "STONE", "STRTN",
    "BLUE", "CMT", "GARG", "GSTON", "HOT", "LION", "SATYR", "SKIN", "VINE", "WOOD",
    "PANEL", "ROCK", "MET2", "WDMET", "BRIK", "MOD1", "ZIM", "STON6", "TEK", "MARB", "SKULL",
]

# Floors by flat name prefix: the kit's liquid tags (splashes, no blood stains).
FLAT_TAGS = {
    "NUKAGE": ["Liquid", "Nukage"], "SLIME": ["Liquid", "Nukage"],
    "FWATER": ["Liquid", "Water"], "SWATER": ["Liquid", "Water"], "BLOOD": ["Liquid", "Water"],
    "LAVA": ["Liquid", "Lava"],
}


def doom1_maps():
    maps = {}
    # Ultimate Doom's E4 borrows other episodes' songs (s_sound.c).
    e4_music = ["E3M4", "E3M2", "E3M3", "E1M5", "E2M7", "E2M4", "E2M6", "E2M5", "E1M9"]
    returns = {1: 4, 2: 6, 3: 7, 4: 3}       # ExM9 goes back to
    secrets = {1: 3, 2: 5, 3: 6, 4: 2}       # the map with the secret exit
    for e in range(1, 5):
        for m in range(1, 10):
            name = f"E{e}M{m}"
            info = {"sky": f"SKY{e}", "music": "D_" + (e4_music[m - 1] if e == 4 else name)}
            if m < 8:
                info["next"] = f"E{e}M{m + 1}"
            elif m == 8:
                info["next"] = "Main Menu"   # episode end (no finale text yet)
            else:
                info["next"] = f"E{e}M{returns[e]}"
            if m == secrets[e]:
                info["secret"] = f"E{e}M9"
            maps[name] = info
    # A_BossDeath (p_enemy.c): who has to die on which map, and what happens.
    lower = {"action": "floor", "to": "lowestNeighborFloor", "label": "Boss Floor", "speed": FLOOR}
    maps["E1M8"]["bossDeaths"] = [{"enemy": "Pain Lord", "tag": 666, "action": lower}]
    maps["E2M8"]["bossDeaths"] = [{"enemy": "Assault Tripod", "exit": True}]
    maps["E3M8"]["bossDeaths"] = [{"enemy": "Large Technospider", "exit": True}]
    maps["E4M6"]["bossDeaths"] = [{"enemy": "Assault Tripod", "tag": 666,
                                   "action": {"action": "door", "type": "openStay", "label": "Boss Door",
                                              "speed": BLAZE, "blaze": True}}]
    maps["E4M8"]["bossDeaths"] = [{"enemy": "Large Technospider", "tag": 666, "action": lower}]
    return maps


def doom2_maps():
    music = ["RUNNIN", "STALKS", "COUNTD", "BETWEE", "DOOM", "THE_DA", "SHAWN", "DDTBLU", "IN_CIT", "DEAD",
             "STLKS2", "THEDA2", "DOOM2", "DDTBL2", "RUNNI2", "DEAD2", "STLKS3", "ROMERO", "SHAWN2", "MESSAG",
             "COUNT2", "DDTBL3", "AMPIE", "THEDA3", "ADRIAN", "MESSG2", "ROMER2", "TENSE", "SHAWN3", "OPENIN",
             "EVIL", "ULTIMA"]
    maps = {}
    for n in range(1, 33):
        name = f"MAP{n:02d}"
        sky = "SKY1" if n < 12 else "SKY2" if n < 21 else "SKY3"
        info = {"sky": sky, "music": "D_" + music[n - 1]}
        if n < 30:
            info["next"] = f"MAP{n + 1:02d}"
        elif n == 30:
            info["next"] = "Main Menu"
        else:
            info["next"] = "MAP16"
        maps[name] = info
    maps["MAP15"]["secret"] = "MAP31"
    maps["MAP31"]["secret"] = "MAP32"
    maps["MAP07"]["bossDeaths"] = [
        {"enemy": "Combat Slug", "tag": 666,
         "action": {"action": "floor", "to": "lowestNeighborFloor", "label": "Boss Floor", "speed": FLOOR}},
        {"enemy": "Technospider", "tag": 667,
         "action": {"action": "floor", "to": "shortestLowerTexture", "label": "Boss Floor", "speed": FLOOR}},
    ]
    # A_KeenDie: the last Keen opens tag 666.
    maps["MAP32"]["bossDeaths"] = [{"enemy": "Captive Pod", "tag": 666,
                                    "action": {"action": "door", "type": "openStay", "label": "Keen Door", "speed": DOOR}}]
    return maps


def main():
    maps = doom1_maps()
    maps.update(doom2_maps())
    switches = []
    for name in SWITCHES:
        pair = ["SW1" + name, "SW2" + name]
        if pair not in switches:
            switches.append(pair)
    recipe = {
        "about": "How the editor turns a Doom WAD's maps into levels made of this template (Import WAD > Convert the maps). "
                 "Edit it to change what a Doom line special, sector type or thing becomes. Units are Doom's: speeds in "
                 "units a second, waits in tics (35 a second). Written by Tools/FpsKit/wad_levels.py.",
        "version": 1,
        "baseLevel": "Levels/Blank Base Level.bson",
        "playerEntity": "Player",
        "skyFlat": "F_SKY1",
        "tags": {"player": "Player", "monster": "Enemy", "hurts": "Hurts", "intermission": "Intermission",
                 "easy": "Easy", "normal": "Normal", "hard": "Hard"},
        "keys": {
            "blue": {"tag": "BlueKey", "doorMessage": "You need a blue key to open this door.",
                     "switchMessage": "You need a blue key to activate this object."},
            "yellow": {"tag": "YellowKey", "doorMessage": "You need a yellow key to open this door.",
                       "switchMessage": "You need a yellow key to activate this object."},
            "red": {"tag": "RedKey", "doorMessage": "You need a red key to open this door.",
                    "switchMessage": "You need a red key to activate this object."},
        },
        "sounds": {
            "doorOpen": "Sounds/World/door open.wav", "doorClose": "Sounds/World/door close.wav",
            "blazeOpen": "Sounds/World/fast door open.wav", "blazeClose": "Sounds/World/fast door close.wav",
            "liftStart": "Sounds/World/lift start.wav", "liftStop": "Sounds/World/lift stop.wav",
            "floorMove": "Sounds/World/floor move.wav", "switchOn": "Sounds/World/switch on.wav",
            "switchExit": "Sounds/World/switch exit.wav", "teleport": "Sounds/World/teleport.wav",
            "locked": "Sounds/Player/no way.wav",
        },
        "scripts": {"levelExit": "Scripts/Level Logic/LevelExit", "crusher": "Scripts/World/Crusher"},
        "prefabs": {"bossDeath": "Prefabs/Level Logic/Boss Death.prefab"},
        "presets": {"crusher": "Presets/Crusher.sectorpreset"},
        "lineSpecials": {str(k): v for k, v in sorted(SPECIALS.items())},
        "sectorTypes": {str(k): v for k, v in sorted(SECTOR_TYPES.items())},
        "things": {str(k): v for k, v in sorted(THINGS.items())},
        "flatTags": FLAT_TAGS,
        "animations": [{"flat": flat, "first": a, "last": b, "tics": 8} for flat, a, b in ANIMATIONS],
        "switches": switches,
        "maps": maps,
    }
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        json.dump(recipe, f, indent=1)
        f.write("\n")
    print("wrote", os.path.normpath(OUT), f"({len(SPECIALS)} line specials, {len(THINGS)} things, {len(maps)} maps)")


if __name__ == "__main__":
    sys.exit(main())
