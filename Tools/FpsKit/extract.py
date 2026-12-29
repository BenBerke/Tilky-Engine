"""Extracts the Classic FPS Kit's art and sound from freedoom2.wad into the
template's Assets folder and writes art_manifest.json for gen/ (the prefab and
level generator).

usage: python -I extract.py <freedoom2.wad> <Assets folder> <manifest.json> [freedoom1.wad]

With freedoom1.wad it also writes the textures and pictures that Freedoom: Phase 1
draws differently, as "<NAME> (Phase 1).png", and Phase 1's own pictures.

Everything here is Freedoom's (BSD-3-Clause): see Assets/Freedoom/COPYING.txt."""
import json
import math
import os
import random
import shutil
import struct
import sys
import wave
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from letters import GLYPHS, draw_word, rows_of  # noqa: E402
from ttf import add_line_gap, write_pixel_font  # noqa: E402
from texture_folders import all_paths  # noqa: E402
from wad import Wad, decode_picture  # noqa: E402

# ── What to extract ─────────────────────────────────────────────────────────

# Folder under Sprites/Enemies -> (lump prefix, frame letters to keep). Rotated
# frames stay rotated; gibs are left out. Doom's own frame order.
ENEMIES = {
    "Zombie": ("POSS", "ABCDEFGHIJKL"),
    "Shotgun Zombie": ("SPOS", "ABCDEFGHIJKL"),
    "Minigun Zombie": ("CPOS", "ABCDEFGHIJKLMN"),
    "Serpentipede": ("TROO", "ABCDEFGHIJKLM"),
    "Flesh Worm": ("SARG", "ABCDEFGHIJKLMN"),
    "Trilobite": ("HEAD", "ABCDEFGHIJKL"),
    "Deadflare": ("SKUL", "ABCDEFGHIJK"),
    "Pain Bringer": ("BOS2", "ABCDEFGHIJKLMNO"),
    "Pain Lord": ("BOSS", "ABCDEFGHIJKLMNO"),
    "Hangman": ("SKEL", "ABCDEFGHIJKLMNOPQ"),
    "Combat Slug": ("FATT", "ABCDEFGHIJKLMNOPQRST"),
    "Technospider": ("BSPI", "ABCDEFGHIJKLMNOP"),
    "Matribite": ("PAIN", "ABCDEFGHIJKLM"),
    "Assault Tripod": ("CYBR", "ABCDEFGHIJKLMNOP"),
    "Large Technospider": ("SPID", "ABCDEFGHIJKLMNOPQRS"),
    # Added 2026-12-01: the rest of Freedoom's monsters. Art and sounds only;
    # gen/ makes no prefabs for them yet.
    "Sailor": ("SSWV", "ABCDEFGHIJKLMNOPQRSTUV"),
    "Necromancer": ("VILE", "ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]"),
    "Captive Pod": ("KEEN", "ABCDEFGHIJKLM"),
    "Boss Brain": ("BBRN", "AB"),
}

# Gib frames, drawn on the same canvas as the enemy's other frames so a flipbook
# can swap to them. The frames above size the canvas, so a gib frame taller or
# wider than those is cut at the edge (Zombie loses 4 pixels, Shotgun Zombie 6).
GIBS = {
    "Zombie": "MNOPQRSTU",
    "Shotgun Zombie": "MNOPQRSTU",
    "Minigun Zombie": "OPQRST",
    "Serpentipede": "NOPQRSTU",
}

# Doom's frame letters after Z ([, \ and ]) are saved as 1, 2 and 3: Windows can't
# have a backslash in a file name, and Ninja's glob of the template trips on brackets.
FRAME_FILE_LETTER = {"[": "1", "\\": "2", "]": "3"}

# Floor-standing things: folder under Sprites -> {name: lump prefix}.
PROPS = {
    "Pickups": {
        "Clip": "CLIP", "Ammo Box": "AMMO", "Shells": "SHEL", "Shell Box": "SBOX", "Rocket": "ROCK",
        "Rocket Box": "BROK", "Cell": "CELL", "Cell Pack": "CELP", "Backpack": "BPAK",
        "Stimpack": "STIM", "Medikit": "MEDI", "Health Bonus": "BON1", "Armor Bonus": "BON2",
        "Soul Sphere": "SOUL", "Mega Sphere": "MEGA", "Green Armor": "ARM1", "Blue Armor": "ARM2",
        "Red Key": "RKEY", "Blue Key": "BKEY", "Yellow Key": "YKEY",
        "Red Skull": "RSKU", "Blue Skull": "BSKU", "Yellow Skull": "YSKU",
        "Berserk": "PSTR", "Invulnerability": "PINV", "Invisibility": "PINS", "Radiation Suit": "SUIT",
        "Light Goggles": "PVIS", "Area Map": "PMAP",
        "Chainsaw": "CSAW", "Pistol": "PIST", "Shotgun": "SHOT", "Super Shotgun": "SGN2",
        "Minigun": "MGUN", "Rocket Launcher": "LAUN", "Plasma Rifle": "PLAS", "SKAG 1337": "BFUG",
    },
    "Decorations": {
        "Barrel": "BAR1", "Burning Barrel": "FCAN", "Candle": "CAND", "Candelabra": "CBRA",
        "Tall Lamp": "TLMP", "Short Lamp": "TLP2", "Column": "COLU", "Tall Green Pillar": "COL1",
        "Short Green Pillar": "COL2", "Tall Red Pillar": "COL3", "Short Red Pillar": "COL4",
        "Heart Pillar": "COL5", "Skull Pillar": "COL6", "Tech Pillar": "ELEC", "Evil Eye": "CEYE",
        "Floating Skull": "FSKU", "Blue Torch": "TBLU", "Green Torch": "TGRN", "Red Torch": "TRED",
        "Short Blue Torch": "SMBT", "Short Green Torch": "SMGT", "Short Red Torch": "SMRT",
        "Burnt Tree": "TRE1", "Big Tree": "TRE2", "Stump": "SMIT", "Skull Pile": "POL5", "Impaled": "POL1",
        "Skull On Pole": "POL4", "Skulls On Pole": "POL2", "Hanging Body": "GOR2", "Hanging Legs": "GOR3",
        "Hanging Torso": "GOR4", "Hanging Twitch": "GOR1", "Blood Pool": "POB1", "Small Blood Pool": "POB2", "Gore Pile": "BRS1",
        "Hanging Meat": "GOR5", "Hanging Victim 1": "HDB1", "Hanging Victim 2": "HDB2", "Hanging Victim 3": "HDB3",
        "Hanging Victim 4": "HDB4", "Hanging Victim 5": "HDB5", "Hanging Victim 6": "HDB6", "Fire Shrine": "POL3",
        "Impaled Twitching": "POL6", "Stone Figure": "SMT2",
    },
    "Player": {"Player": "PLAY", "Player Crouching": "PLYC"},
}

# Centred effects: name -> lump prefix, frame letters.
EFFECTS = {
    "Puff": ("PUFF", "ABCD"), "Blood": ("BLUD", "ABC"),
    "Fireball": ("BAL1", "ABCDE"), "Plasma Ball Red": ("BAL2", "ABCDE"), "Plasma Ball Green": ("BAL7", "ABCDE"),
    "Rocket": ("MISL", "ABCD"), "Plasma": ("PLSS", "AB"), "Plasma Hit": ("PLSE", "ABCDE"),
    "SKAG Ball": ("BFS1", "AB"), "SKAG Hit": ("BFE1", "ABCDEF"), "Tracer": ("FATB", "AB"), "Tracer Hit": ("FBXP", "ABC"),
    "Slug Ball": ("MANF", "AB"), "Spider Plasma": ("APLS", "AB"), "Spider Hit": ("APBX", "ABCDE"),
    "Barrel Explosion": ("BEXP", "ABCDE"), "Teleport Fog": ("TFOG", "ABCDEFGHIJ"), "Item Fog": ("IFOG", "ABCDE"),
    "Necromancer Fire": ("FIRE", "ABCDEFGH"), "Spawn Cube": ("BOSF", "ABCD"), "SKAG Splash": ("BFE2", "ABCD"),
}

# Player weapons: drawn on Doom's full 320x200 screen the way Doom draws them. The
# HUD's Weapon View covers the whole screen height under the status bar, so the
# part of a gun below the bar is there when the gun is raised. name -> {frame name: [lumps, drawn in order]}.
WEAPONS = {
    "Fist": {"Ready": ["PUNGA0"], "B": ["PUNGB0"], "C": ["PUNGC0"], "D": ["PUNGD0"]},
    "Chainsaw": {"Ready1": ["SAWGC0"], "Ready2": ["SAWGD0"], "Fire1": ["SAWGA0"], "Fire2": ["SAWGB0"]},
    "Pistol": {"Ready": ["PISGA0"], "B": ["PISGB0"], "C": ["PISGC0"], "D": ["PISGD0"], "E": ["PISGE0"],
               "Flash": ["PISFA0", "PISGB0"]},
    "Shotgun": {"Ready": ["SHTGA0"], "B": ["SHTGB0"], "C": ["SHTGC0"], "D": ["SHTGD0"],
                "Flash1": ["SHTFA0", "SHTGA0"], "Flash2": ["SHTFB0", "SHTGA0"]},
    "Super Shotgun": {"Ready": ["SHT2A0"], "B": ["SHT2B0"], "C": ["SHT2C0"], "D": ["SHT2D0"], "E": ["SHT2E0"],
                      "F": ["SHT2F0"], "G": ["SHT2G0"], "H": ["SHT2H0"],
                      "Flash1": ["SHT2I0", "SHT2A0"], "Flash2": ["SHT2J0", "SHT2A0"]},
    "Minigun": {"Ready": ["CHGGA0"], "B": ["CHGGB0"], "Flash1": ["CHGFA0", "CHGGA0"], "Flash2": ["CHGFB0", "CHGGB0"]},
    "Rocket Launcher": {"Ready": ["MISGA0"], "B": ["MISGB0"], "Flash1": ["MISFA0", "MISGB0"], "Flash2": ["MISFB0", "MISGB0"],
                        "Flash3": ["MISFC0", "MISGB0"], "Flash4": ["MISFD0", "MISGB0"]},
    "Plasma Rifle": {"Ready": ["PLSGA0"], "B": ["PLSGB0"], "Flash1": ["PLSFA0", "PLSGA0"], "Flash2": ["PLSFB0", "PLSGA0"]},
    "SKAG 1337": {"Ready": ["BFGGA0"], "B": ["BFGGB0"], "C": ["BFGGC0"], "Flash1": ["BFGFA0", "BFGGB0"], "Flash2": ["BFGFB0", "BFGGB0"]},
}

# Pixels a weapon sits above Doom's spot. Every weapon is lifted WEAPON_RAISE so
# less of it hides behind the status bar. Freedoom's Super Shotgun is drawn so low
# that the status bar hides most of it, and firing's picture kick pushes it off screen.
WEAPON_RAISE = 10
WEAPON_LIFT = {"Super Shotgun": 12}

WALLS = """STARTAN1 STARTAN2 STARTAN3 STARG1 STARG2 STARG3 STARGR1 STARBR1 BROWN1 BROWN96 BROWN144 BROWNGRN BROWNHUG
BROWNPIP GRAY1 GRAY2 GRAY4 GRAY5 GRAY7 GRAYBIG GRAYTALL GRAYVINE BIGBRIK1 BIGBRIK2 BIGDOOR1 BIGDOOR2 BIGDOOR3 BIGDOOR4
BIGDOOR5 BIGDOOR6 BIGDOOR7 BRICK1 BRICK2 BRICK3 BRICK4 BRICK5 BRICK6 BRICK7 BRICK8 BRICK9 BRICK10 BRICK11 BRICK12
BRICKLIT CEMENT1 CEMENT2 CEMENT3 CEMENT4 CEMENT5 CEMENT6 CEMENT7 CEMENT8 CEMENT9 COMPBLUE COMPSPAN COMPSTA1 COMPSTA2
COMPTALL COMPTILE COMPUTE1 COMPUTE2 COMPUTE3 COMP2 CRATE1 CRATE2 CRATE3 CRATELIT CRATINY CRATWIDE DOOR1 DOOR3 DOORBLU
DOORBLU2 DOORHI DOORRED DOORRED2 DOORSTOP DOORTRAK DOORYEL DOORYEL2 EXITDOOR EXITSIGN EXITSTON FIREBLU1 FIREBLU2
FIRELAVA FIRELAV3 FIREWALA FIREWALB FIREWALL GSTONE1 GSTONE2 ICKWALL1 ICKWALL2 ICKWALL3 LITE3 LITE5 LITE96 LITEBLU1
LITEBLU4 LITERED LITEYEL1 MARBFACE MARBLE1 MARBLE2 MARBLE3 METAL METAL1 METAL2 METAL3 METAL4 METAL5 METAL6 METAL7
MIDBARS1 MIDBARS3 MIDBRN1 MIDGRATE MIDSPACE MODWALL1 MODWALL2 MODWALL3 MODWALL4 NUKE24 NUKEDGE1 PANEL1 PANEL2 PANEL3
PANEL4 PANEL5 PANEL6 PANEL7 PANEL8 PANEL9 PIPE1 PIPE2 PIPE3 PIPE4 PIPE6 PIPEWAL1 PIPEWAL2 PLAT1 REDWALL ROCK1 ROCK2
ROCK3 ROCK4 ROCK5 ROCKRED1 ROCKRED2 ROCKRED3 SHAWN1 SHAWN2 SHAWN3 SILVER1 SILVER2 SILVER3 SKIN2 SKINFACE SKSNAKE1
SKSPINE1 SKULWALL SLADWALL SLAD2 SLAD3 SLADPOIS SP_ROCK1 SP_HOT1 SP_FACE1 SPACEW2 SPACEW3 SPACEW4 SPCDOOR1 SPCDOOR2
SPCDOOR3 STEP1 STEP2 STEP3 STEP4 STEP5 STEP6 STEPLAD1 STEPTOP STONE STONE2 STONE3 STONE4 STONE5 STONE6 STONE7 STUCCO
SUPPORT2 SUPPORT3 SW1BRN1 SW2BRN1 SW1COMM SW2COMM SW1EXIT SW2EXIT SW1GRAY SW2GRAY SW1METAL SW2METAL SW1STRTN SW2STRTN
SW1COMP SW2COMP SW1TEK SW2TEK SW1BLUE SW2BLUE SW1SKIN SW2SKIN SW1HOT SW2HOT TANROCK2 TANROCK3 TANROCK4 TANROCK5
TEKBRON1 TEKGREN1 TEKGREN2 TEKGREN3 TEKGREN4 TEKLITE TEKWALL1 TEKWALL2 TEKWALL3 TEKWALL4 TEKWALL5 TEKWALL6 WOOD1 WOOD3
WOOD5 WOOD6 WOOD9 WOODMET1 ZIMMER1 ZIMMER2 ZIMMER3 ZDOORF1 ZDOORB1 ZELDOOR BFALL1 BFALL2 BFALL3 BFALL4 SFALL1 SFALL2
SFALL3 SFALL4 WFALL1 WFALL2 WFALL3 WFALL4 BLODRIP1 BLODRIP2 BLODRIP3 BLODRIP4""".split()

SKIES = ["SKY1", "SKY2", "SKY3", "SKY4"]

FLATS = """FLAT1 FLAT1_1 FLAT1_2 FLAT1_3 FLAT2 FLAT3 FLAT4 FLAT5 FLAT5_1 FLAT5_2 FLAT5_3 FLAT5_4 FLAT5_5 FLAT5_6 FLAT5_7
FLAT5_8 FLAT8 FLAT9 FLAT10 FLAT14 FLAT17 FLAT18 FLAT19 FLAT20 FLAT22 FLAT23 FLOOR0_1 FLOOR0_2 FLOOR0_3 FLOOR0_5 FLOOR0_6
FLOOR0_7 FLOOR1_1 FLOOR1_6 FLOOR1_7 FLOOR3_3 FLOOR4_1 FLOOR4_5 FLOOR4_6 FLOOR4_8 FLOOR5_1 FLOOR5_2 FLOOR5_3 FLOOR5_4
FLOOR6_1 FLOOR6_2 FLOOR7_1 FLOOR7_2 CEIL1_1 CEIL1_2 CEIL1_3 CEIL3_1 CEIL3_2 CEIL3_3 CEIL3_4 CEIL3_5 CEIL3_6 CEIL4_1
CEIL4_2 CEIL4_3 CEIL5_1 CEIL5_2 COMP01 CONS1_1 CONS1_5 CONS1_7 CRATOP1 CRATOP2 DEM1_1 DEM1_2 DEM1_3 DEM1_4 DEM1_5 DEM1_6
GATE1 GATE2 GATE3 GATE4 GRASS1 GRASS2 GRNLITE1 GRNROCK MFLR8_1 MFLR8_2 MFLR8_3 MFLR8_4 RROCK01 RROCK02 RROCK03 RROCK04
RROCK09 RROCK10 RROCK11 RROCK12 RROCK13 RROCK14 RROCK16 RROCK17 RROCK18 RROCK19 RROCK20 SFLR6_1 SFLR6_4 SFLR7_1 SFLR7_4
SLIME01 SLIME02 SLIME03 SLIME04 SLIME09 SLIME10 SLIME11 SLIME12 STEP1 STEP2 TLITE6_1 TLITE6_4 TLITE6_5 TLITE6_6 NUKAGE1
NUKAGE2 NUKAGE3 FWATER1 FWATER2 FWATER3 FWATER4 LAVA1 LAVA2 LAVA3 LAVA4 BLOOD1 BLOOD2 BLOOD3""".split()

# Added 2026-12-01: every other wall and flat in freedoom2.wad (not F_SKY1 and the
# DUMMY flats, which are placeholders). Folders: texture_folders.py.
EXTRA_WALLS = """AASHITTY ASHWALL2 ASHWALL3 ASHWALL4 ASHWALL6 ASHWALL7 BIGBRIK3 BLAKWAL1 BLAKWAL2 BRNPOIS BRNSMAL1 BRNSMAL2 BRNSMALC
BRNSMALL BRNSMALR BRONZE1 BRONZE2 BRONZE3 BRONZE4 BROVINE2 BRWINDOW BSTONE1 BSTONE2 BSTONE3 COMPWERD CRACKLE2 CRACKLE4
DBRAIN1 DBRAIN2 DBRAIN3 DBRAIN4 FIRELAV2 FIREMAG1 FIREMAG2 FIREMAG3 GRAYPOIS GSTFONT1 GSTFONT2 GSTFONT3 GSTGARG
GSTLION GSTSATYR GSTVINE1 GSTVINE2 ICKWALL4 ICKWALL5 ICKWALL7 MARBFAC2 MARBFAC3 MARBFAC4 MARBGRAY MARBLOD1 MIDBRONZ
NUKEPOIS PANBLACK PANBLUE PANBOOK PANBORD1 PANBORD2 PANCASE1 PANCASE2 PANRED PIPES SK_LEFT SK_RIGHT SKINCUT SKINEDGE
SKINLOW SKINMET1 SKINMET2 SKINSCAB SKINSYMB SKSNAKE2 SKSPINE2 SLADSKUL SLOPPY1 SLOPPY2 SP_DUDE1 SP_DUDE2 SP_DUDE4
SP_DUDE5 SP_DUDE7 SP_DUDE8 SP_FACE2 SPCDOOR4 STARBR2 STARGR2 STUCCO1 STUCCO2 STUCCO3 SW1BRCOM SW1BRIK SW1BRN2 SW1BRNGN
SW1BROWN SW1CMT SW1DIRT SW1GARG SW1GRAY1 SW1GSTON SW1LION SW1MARB SW1MET2 SW1MOD1 SW1PANEL SW1PIPE SW1ROCK SW1SATYR
SW1SKULL SW1SLAD SW1STARG SW1STON1 SW1STON2 SW1STON6 SW1STONE SW1VINE SW1WDMET SW1WOOD SW1ZIM SW2BRCOM SW2BRIK SW2BRN2
SW2BRNGN SW2BROWN SW2CMT SW2DIRT SW2GARG SW2GRAY1 SW2GSTON SW2LION SW2MARB SW2MET2 SW2MOD1 SW2PANEL SW2PIPE SW2ROCK
SW2SATYR SW2SKULL SW2SLAD SW2STARG SW2STON1 SW2STON2 SW2STON6 SW2STONE SW2VINE SW2WDMET SW2WOOD SW2ZIM TANROCK7
TANROCK8 TEKBRON2 TEKGREN5 TEKLITE2 WOOD10 WOOD12 WOOD4 WOOD7 WOOD8 WOODGARG WOODMET2 WOODMET3 WOODMET4 WOODVERT
ZIMMER4 ZIMMER5 ZIMMER7 ZIMMER8 ZZWOLF1 ZZWOLF10 ZZWOLF11 ZZWOLF12 ZZWOLF13 ZZWOLF2 ZZWOLF3 ZZWOLF4 ZZWOLF5 ZZWOLF6
ZZWOLF7 ZZWOLF9 ZZZFACE1 ZZZFACE2 ZZZFACE3 ZZZFACE4 ZZZFACE5 ZZZFACE6 ZZZFACE7 ZZZFACE8 ZZZFACE9 AASTINKY GRAY3 GRAY6
GRAY8 GRAY9 GRAY10 GRAYTALG GRAYWARN GRAYRED GRAYWIDE GRAYDANG GRAYTAN0 GRAYTAN1 GRAYTAN2 GRAYTAN3 GRAYTAN4 GRAYTAN5
GRAYTAN6 GRAYTAN7 GRAYTAN8 GRAYTAN9 ICKDOOR1 ICKWALL6 BLODGR1 BLODGR2 BLODGR3 BLODGR4 BROVINE BROWNWEL CEMPOIS
COMPOHSO LITEMET MIDVINE1 MIDVINE2 SKINBORD SKINTEK1 SKINTEK2 SKULWAL3 ASHWALL BRNBIGC BRNBIGL BRNBIGR BRNPOIS2 LITE2
LITE4 LITEBLU2 LITEBLU3 NUKESLAD PLANET1 SLADRIP1 SLADRIP2 SLADRIP3 STONPOIS ALTAQUA ASPHALT BIGMURAL BIGWALL BRNOPEN
BTNTMETL BTNTSLVR CARLLF1 CARLLF2 CARLRT1 CARLRT2 CAVERN1 CAVERN4 CAVERN5 CAVERN6 CAVERN7 CRBLWDH6 CRBWDH64 CRLWDL6B
CRWDL128 CRAWHBP CR64HBRM CR64HBBP CR64HGBP CR64SLGB CR64HBG CR128LG CR64LB CR64HBB CR64HGB CR64HGG CRBWHBP CRSMB
CRWDL64A CRWDL64B CRWDL64C CRLWDT3 CRWDT32 CRBWLBP CR128LB CRWDH64 CRWDH64B CRLWDS6 CR128HGB CRAWLBP CRWDS64 CRLWDH6B
CRLWDL6 CRLWDL6E CRLWDL6C CRLWDL6D CRTINYB CUBICLE CRLWDL12 CRLWDH6 CRBWDL12 CR64LG CRLWDVS DOC1 DOGRID DOWINDOW
DOGLPANL DOGRMSC DOKGRIR DOPUNK4 DRFRONT DRSIDE1 DRSIDE2 DRTOPFR DRTOPSID DORED DISASTER DOGLDIR DOKODO1B DOKODO2B
DOBWIRE DOBWIRE2 EGGREENI EGREDI EGSUPRT3 GRNMEN GRNOPEN LITEGRN1 LITERED1 LITERED2 LITEYEL2 LITEYEL3 LONGWALL MURAL1
MURAL2 MTNT1 METAL-BD METAL-RM METAL2BD METALDR M_TEC M_RDOOR M_YDOOR PILLAR PNK4EXIT REDOPEN SMGLASS1 SMSTONE6
STONEW1 STONEW5 SKIRTING STWALL TNTDOOR TYIRONLG TYIRONSM TYWHEEL1 TYUNDER1 WEBL WEBR YELMETAL A-BRBRK A-BRBRK2
A-BRICK1 A-BRICK2 A-BRICK3 A-BROCK2 A-BROWN1 A-BROWN2 A-BROWN3 A-BROWN4 A-BROWN5 A-DBRI1 A-DBRI2 A-CAMO1 A-CAMO2
A-CAMO3 A-CAMO4 A-CAMO5 A-CONCTE A-DROCK1 A-DROCK2 A-GRATE A-MARBLE A-MOSBRI A-MOSROK A-MOSRK2 A-MOULD A-MUD A-MYWOOD
A-POIS A-RAIL1 A-ASKIN1 A-ASKIN2 A-ASKIN3 A-ASKIN4 A-ASKIN5 A-REDROK A-ROCK SLIME1 SLIME2 SLIME3 SLIME4 SLIME5 SLIME8
A-TILE A-VINES A-VINE1 A-VINE2 A-VINE3 A-VINE4 A-WOOD1 A-YELLOW MIDSPCSM SPCDOOR0 SP_DUDE3 SP_DUDE6 SP_ROCK2 WOODSKUL
EXITSGN2 REDWALL1 STARG4 LITESTON STONGARG P-DBRAN1 MC2 MC3 MC4 MC5 MC6 MC7 MC8 MC10 MC11 MC12 MC13 MC14 MC15 MC16
MC17 MC18 MC19 P-DBRAN4 P-FRBLU1 AROCK2 AROCK3 AROCK4 AROCK5 P-FRBLU2 P-SKY1 P-SKY2 P-SKY3 SW1PSKUL SW2PSKUL T-BLODG1
SW1TSKUL BLOD3 T-BLODG4 T-WFALL1 SW2TSKUL FALL3 T-WFALL4 T-SKY1 T-SKY2 T-SKY3 T-SLDRP1 SLAD4 SLAD5 SLAD6 SLAD7 SLAD8
SLAD9 SLAD10 SLAD11 T-SLDRP3 SW1TSTON SW2TSTON PDUMMY PRED PBLUE PGREEN PORAN PWHITE DLEVSIGN AQCONC01 AQCONC02
AQCONC03 AQCONC04 AQCONC05 AQCONC06 AQCONC07 AQCONC08 AQCONC09 AQCONC10 AQCONC11 AQCONC12 AQCONC13 AQCONC14 AQCONC15
AQCONC16 AQCONC17 AQCONC18 AQDOOR01 AQDOOR02 AQLITE01 AQLITE02 AQLITE03 AQLITE04 AQLITE05 AQLITE06 AQLITE07 AQLITE08
AQLITE09 AQLITE10 AQLITE11 AQLITE12 AQLITE13 AQLITE14 AQLITE15 AQLITE16 AQLITE17 AQLITE18 AQLITE19 AQLITE20 AQLITE21
AQLITE22 AQLITE23 AQLITE24 AQLITE25 AQMETL01 AQMETL02 AQMETL03 AQMETL04 AQMETL05 AQMETL06 AQMETL07 AQMETL08 AQMETL09
AQMETL10 AQMETL11 AQMETL12 AQMETL13 AQMETL14 AQMETL15 AQMETL16 AQMETL17 AQMETL18 AQMETL19 AQMETL20 AQMETL21 AQMETL22
AQMETL23 AQMETL24 AQMETL25 AQMETL26 AQMETL27 AQMETL28 AQMETL29 AQMETL30 AQMETL31 AQMETL32 AQMETL33 AQPANL01 AQPANL02
AQPANL03 AQPANL04 AQPANL05 AQPANL06 AQPANL07 AQPANL08 AQPANL09 AQPANL10 AQPIPE01 AQPIPE02 AQPIPE03 AQPIPE04 AQPIPE05
AQPIPE06 AQPIPE07 AQPIPE08 AQPIPE09 AQPIPE10 AQPIPE11 AQPIPE12 AQPIPE13 AQPIPE14 AQRUST01 AQRUST02 AQRUST03 AQRUST04
AQRUST05 AQRUST06 AQRUST07 AQRUST08 AQRUST09 AQRUST10 AQSUPP01 AQSUPP02 AQSUPP03 AQSUPP04 AQSUPP05 AQSUPP06 AQSUPP07
AQSUPP08 AQSUPP09 AQSUPP10 AQSUPP11 AQSUPP12 AQSUPP13 AQTRIM01 AQTRIM02 AQTRIM03 AQTRIM04 AQTRIM05 AQTRIM06 AQTRIM07
AQTRIM08 AQDIRT01 AQDIRT02 AQDIRT03 AQBRIK01 AQBRIK02 AQBRIK03 AQSECT01 AQSECT02 AQSECT03 AQSECT04 AQSECT05 AQSECT06
AQSECT07 AQSECT08 AQSECT09 AQSECT10 AQSECT11 AQSECT12 AQSECT13 AQSECT14 AQSECT15 AQSECT16 AQCOMP01 AQTILE01 AQTILE02
AQTILE03 AMOD1 SHAWN01 SHAWN02 SHAWN03 MOD1 MOD2 MOD3 MOD4 MOD5 DEXAL BASE BASE2 BASE3 CEILVINE CGRATE1 A-BRBK8
A-BRBK28 A-PBRIK8 A-PBRK18 A-PBRK28 A-BROK28 A-DBRI18 A-DBRI28 A-MOSBK8 ESPITAN1 ESPITAN2 ESPITAN3 ESPIGR1 ESPIGR2
ESPIBR1 ESPIBR2 ESPIG1 ESPIG2 ESPIG3 BIGDOR6A DOOR3L SKSNAKE3 SKSNAKE4 ZZWOLF2B ZZWOLF3B ZZWOLF4B ZZWOLF7B ZZWOLF8
COMPUTE4 COMPLIT1 COMPLIT2 COMPLIT3 COMPVENT COMPWERA COMPWERB COMPWERC COMPWERE COMPWERF M_BDOOR METAL8 METAL9 PIPE7
PIPE8 SLADAGN LITE1 LITEBLU5 SAW2""".split()

EXTRA_FLATS = """CEIL5_3 RROCK05 RROCK06 RROCK07 RROCK08 RROCK15 SLIME05 SLIME06 SLIME07 SLIME08 SLIME13 SLIME14 SLIME15 SLIME16
CONS1_9 SWATER1 SWATER2 SWATER3 SWATER4 AQF001 AQF002 AQF003 AQF004 AQF005 AQF006 AQF007 AQF008 AQF009 AQF010 AQF011
AQF012 AQF013 AQF014 AQF015 AQF016 AQF017 AQF018 AQF019 AQF020 AQF021 AQF022 AQF023 AQF024 AQF025 AQF026 AQF027 AQF028
AQF029 AQF030 AQF031 AQF032 AQF033 AQF034 AQF035 AQF036 AQF037 AQF038 AQF039 AQF040 AQF041 AQF042 AQF043 AQF044 AQF045
AQF046 AQF047 AQF048 AQF049 AQF050 AQF051 AQF052 AQF053 AQF054 AQF055 AQF056 AQF057 AQF058 AQF059 AQF060 AQF061 AQF062
AQF063 AQF064 AQF065 AQF066 AQF067 AQF068 AQF069 AQF070 AQF071 AQF072 AQF073 AQF074 AQF075 AQF076 FCGRATE1 FCGRATE2
FLAT5_6B FLAT5_6C SFLR4_1 SFLR4_4 SFLR5_1 SFLR5_4""".split()

WALLS += EXTRA_WALLS
FLATS += EXTRA_FLATS

# Textures Freedoom: Phase 1 (freedoom1.wad) draws differently under the same
# name; written beside the Phase 2 one as "<NAME> (Phase 1).png".
PHASE1_TEXTURES = """BIGDOOR7 BRNPOIS NUKEPOIS SHAWN1 SKY1 SKY2 SKY3 STEP1 STEP2 STEP3 STEP5 SW1BRN1 SW1STARG SW1STON2 SW1STONE SW2BRN1
SW2STARG SW2STON2 SW2STONE""".split()

# Switch plates: the small picture a switch texture pastes on its wall, as a
# sprite to stick on any wall. name -> (off patch, on patch); SW1 textures use
# the off one, SW2 the on one.
SWITCH_PLATES = {
    "Panel Lever": ("SW1S0", "SW1S1"), "Screen Panel": ("SW2S0", "SW2S1"), "Hourglass Lever": ("SW3S0", "SW3S1"),
    "Small Screen Panel": ("SW4S0", "SW4S1"), "Skull Niche": ("SW2_7", "SW2_8"), "Flesh Eye": ("SW2_5", "SW2_6"),
    "Warning Light": ("WARNB0", "WARNA0"), "Gem Button": ("W108_2", "W108_3"), "Metal Mask": ("SW1SKULL", "SW2SKULL"),
    "Gargoyle": ("WALL42_6", "WALL47_5"), "Lion": ("WALL42_5", "WALL47_4"), "Satyr": ("WALL42_1", "WALL47_3"),
}

UI_PICS = """TITLEPIC INTERPIC BOSSBACK STBAR STARMS M_DOOM M_SKULL1 M_SKULL2 STKEYS0 STKEYS1 STKEYS2""".split()

# Number pictures, each set on one canvas so a narrow "1" isn't stretched.
DIGITS = {
    "Big": ["STTNUM%d" % n for n in range(10)] + ["STTPRCNT"],
    "Yellow": ["STYSNUM%d" % n for n in range(10)],
    "Gray": ["STGNUM%d" % n for n in range(10)],
}

# The status bar faces. Doom places them with their offsets on a 33 x 32 spot of the bar.
FACES = ["STFST%d%d" % (band, look) for band in range(5) for look in range(3)] + \
        ["STFTL%d0" % band for band in range(5)] + ["STFTR%d0" % band for band in range(5)] + \
        ["STFOUCH%d" % band for band in range(5)] + ["STFEVL%d" % band for band in range(5)] + \
        ["STFKILL%d" % band for band in range(5)] + ["STFDEAD0", "STFGOD0"]

# Every word the menus show, drawn with letters.py. Add one here to use it in a layout.
WORDS = ["New Game", "Select Level", "Quit Game", "Resume", "Restart Level", "Main Menu", "Try Again", "You Died",
         "You Win", "Continue", "Back", "Choose Level", "Outpost", "Keys", "Courtyard", "The Tripod", "Finished",
         "Kills", "Items", "Secret", "Time", "Loading"]

# Menu words whose text can't be a file name (Windows forbids "?"): file name -> text.
# The skill names are Freedoom's own, from its M_JKILL ... M_NMARE pictures.
WORD_PICTURES = {"Choose Skill Level": "Choose Skill Level", "Skill 1": "Please don't kill me!",
                 "Skill 2": "Will this hurt?", "Skill 3": "Bring on the pain.", "Skill 4": "Extreme Carnage",
                 "Skill 5": "Mayhem!", "Arrow Left": "<", "Arrow Right": ">", "Save Game": "Save Game",
                 "Load Game": "Load Game"}

# Sound lumps grouped into plain, readable names.
SOUNDS = {
    "Weapons": {"DSPISTOL": "pistol", "DSSHOTGN": "shotgun", "DSSGCOCK": "shotgun cock", "DSDSHTGN": "super shotgun",
                "DSDBOPN": "super shotgun open", "DSDBLOAD": "super shotgun load", "DSDBCLS": "super shotgun close",
                "DSRLAUNC": "rocket launcher", "DSRXPLOD": "rocket explode", "DSPLASMA": "plasma", "DSBFG": "skag charge",
                "DSPUNCH": "punch", "DSSAWUP": "chainsaw start", "DSSAWIDL": "chainsaw idle", "DSSAWFUL": "chainsaw swing",
                "DSSAWHIT": "chainsaw hit", "DSWPNUP": "weapon pickup"},
    "World": {"DSDOROPN": "door open", "DSDORCLS": "door close", "DSBDOPN": "fast door open", "DSBDCLS": "fast door close",
              "DSPSTART": "lift start", "DSPSTOP": "lift stop", "DSSTNMOV": "floor move", "DSSWTCHN": "switch on",
              "DSSWTCHX": "switch exit", "DSTELEPT": "teleport", "DSBAREXP": "barrel explode", "DSFIRSHT": "fireball shoot",
              "DSFIRXPL": "fireball explode", "DSFLAME": "fire", "DSFLAMST": "fire start", "DSMETAL": "metal step",
              "DSRADIO": "radio", "DSTINK": "tink"},
    "Player": {"DSOOF": "oof", "DSNOWAY": "no way", "DSPLPAIN": "pain", "DSPLDETH": "death", "DSPDIEHI": "death loud",
               "DSJUMP": "jump", "DSSLOP": "gib", "DSOUCH": "ouch"},
    "Items": {"DSITEMUP": "item pickup", "DSGETPOW": "powerup pickup", "DSITMBK": "item respawn"},
    "Monsters": {"DSPOSIT1": "zombie sight 1", "DSPOSIT2": "zombie sight 2", "DSPOSIT3": "zombie sight 3",
                 "DSPODTH1": "zombie death 1", "DSPODTH2": "zombie death 2", "DSPODTH3": "zombie death 3",
                 "DSPOPAIN": "zombie pain", "DSPOSACT": "zombie active", "DSBGSIT1": "serpentipede sight 1",
                 "DSBGSIT2": "serpentipede sight 2", "DSBGDTH1": "serpentipede death 1", "DSBGDTH2": "serpentipede death 2",
                 "DSBGACT": "serpentipede active", "DSCLAW": "claw", "DSSGTSIT": "worm sight", "DSSGTATK": "worm attack",
                 "DSSGTDTH": "worm death", "DSDMPAIN": "worm pain", "DSDMACT": "worm active", "DSCACSIT": "trilobite sight",
                 "DSCACDTH": "trilobite death", "DSSKLATK": "deadflare attack", "DSSKLDTH": "deadflare death",
                 "DSKNTSIT": "pain bringer sight", "DSKNTDTH": "pain bringer death", "DSBRSSIT": "pain lord sight",
                 "DSBRSDTH": "pain lord death", "DSSKESIT": "hangman sight", "DSSKEDTH": "hangman death",
                 "DSSKEACT": "hangman active", "DSSKEATK": "hangman shoot", "DSSKESWG": "hangman swing",
                 "DSSKEPCH": "hangman punch", "DSMANSIT": "slug sight", "DSMANDTH": "slug death", "DSMANATK": "slug shoot",
                 "DSMNPAIN": "slug pain", "DSBSPSIT": "spider sight", "DSBSPDTH": "spider death", "DSBSPACT": "spider active",
                 "DSBSPWLK": "spider walk", "DSPESIT": "matribite sight", "DSPEPAIN": "matribite pain",
                 "DSPEDTH": "matribite death", "DSCYBSIT": "tripod sight", "DSCYBDTH": "tripod death", "DSHOOF": "tripod hoof",
                 "DSSPISIT": "large spider sight", "DSSPIDTH": "large spider death",
                 "DSSSSIT": "sailor sight", "DSSSDTH": "sailor death", "DSVILSIT": "necromancer sight",
                 "DSVILACT": "necromancer active", "DSVILATK": "necromancer attack", "DSVIPAIN": "necromancer pain",
                 "DSVILDTH": "necromancer death", "DSKEENPN": "captive pod pain", "DSKEENDT": "captive pod death",
                 "DSBOSSIT": "boss brain sight", "DSBOSPIT": "boss brain spit", "DSBOSCUB": "boss brain cube",
                 "DSBOSPN": "boss brain pain", "DSBOSDTH": "boss brain death"},
}

# ── PNG ─────────────────────────────────────────────────────────────────────


def write_png(path, w, h, rgba):
    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = bytearray()
    stride = w * 4
    for y in range(h):
        raw.append(0)
        raw += rgba[y * stride:(y + 1) * stride]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        f.write(chunk(b"IEND", b""))


def indices_to_rgba(pal, w, h, pixels, flip=False):
    out = bytearray(w * h * 4)
    for y in range(h):
        for x in range(w):
            c = pixels[y * w + (w - 1 - x if flip else x)]
            if c >= 0:
                r, g, b = pal[c]
                i = (y * w + x) * 4
                out[i], out[i + 1], out[i + 2], out[i + 3] = r, g, b, 255
    return out


def blit(canvas, cw, ch, pic, x0, y0, flip=False):
    """Draws a decoded picture onto a palette-index canvas."""
    w, h, _, _, pixels = pic
    for y in range(h):
        ty = y0 + y
        if ty < 0 or ty >= ch:
            continue
        for x in range(w):
            tx = x0 + x
            if tx < 0 or tx >= cw:
                continue
            c = pixels[y * w + (w - 1 - x if flip else x)]
            if c >= 0:
                canvas[ty * cw + tx] = c


# ── Sprites ─────────────────────────────────────────────────────────────────


def decoration_files(name, letters):
    """{letter: file without .png} for a decoration: one picture is
    Sprites/Decorations/<Name>.png; an animation gets a folder,
    Sprites/Decorations/<Name>/<Name> 1.png, 2..."""
    letters = sorted(letters)
    if len(letters) == 1:
        return {letters[0]: "Sprites/Decorations/" + name}
    return {letter: "Sprites/Decorations/%s/%s %d" % (name, name, i + 1) for i, letter in enumerate(letters)}


def flatten_decoration(assets, name, entry):
    """Moves a decoration extract_actor wrote as <Name>/A.png, B.png... to the
    decoration_files names, and records them in its manifest entry."""
    folder = os.path.join(assets, "Sprites", "Decorations", name)
    files = decoration_files(name, entry["frames"])
    staged = {}
    for letter in files:
        tmp = os.path.join(folder, "_" + letter + ".png")
        os.replace(os.path.join(folder, letter + ".png"), tmp)
        staged[letter] = tmp
    for letter, stem in files.items():
        os.replace(staged[letter], os.path.join(assets, stem + ".png"))
    if len(files) == 1:
        os.rmdir(folder)
    entry["files"] = files


def decoration_entry(assets, name):
    """The manifest entry for a decoration already in the decoration_files layout."""
    single = os.path.join(assets, "Sprites", "Decorations", name + ".png")
    if os.path.exists(single):
        letters = "A"
        first = single
    else:
        folder = os.path.join(assets, "Sprites", "Decorations", name)
        count = len([f for f in os.listdir(folder) if f.endswith(".png")])
        letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"[:count]
        first = os.path.join(folder, name + " 1.png")
    with open(first, "rb") as f:
        w, h = struct.unpack(">II", f.read(24)[16:24])
    return {"w": w, "h": h, "frames": {letter: False for letter in letters},
            "path": "Sprites/Decorations/" + name, "files": decoration_files(name, letters)}


def sprite_frames(wad, prefix):
    """{frame letter: {doom rotation 0-8: (lump, flipped)}}, from names like
    TROOA1 and TROOA2A8."""
    frames = {}
    for name in wad.names_between("S_START", "S_END"):
        if not name.startswith(prefix) or len(name) < 6:
            continue
        frames.setdefault(name[4], {})[int(name[5])] = (name, False)
        if len(name) >= 8:
            frames.setdefault(name[6], {})[int(name[7])] = (name, True)
    return frames


def extract_actor(wad, prefix, letters, out_dir, reference, centred=False, extra=""):
    """Writes every frame on one canvas, so the feet (or centre, for effects)
    stay in place from frame to frame. Doom rotation N goes in Tilky's 8-sided
    sprite slot (9 - N) % 8. Letters in extra are drawn on the same canvas but
    don't size it. Returns the manifest entry."""
    frames = sprite_frames(wad, prefix)
    if letters is None:
        letters = "".join(sorted(frames))
    pics = {}
    half_w, up, down = 1, 1, 0
    for letter in letters:
        if letter not in frames:
            raise KeyError(prefix + letter)
        for rot, (lump, _) in frames[letter].items():
            if lump not in pics:
                pics[lump] = wad.picture(lump)
            w, h, left, top, _ = pics[lump]
            half_w = max(half_w, abs(left), abs(w - left))
            up = max(up, top)
            down = max(down, h - top)
    if centred:
        up = down = max(up, down)
    else:
        down = 0  # below the floor: cut off, as Doom's floor would
    cw, ch = half_w * 2, up + down

    for letter in extra:
        for rot, (lump, _) in frames[letter].items():
            if lump not in pics:
                pics[lump] = wad.picture(lump)

    manifest = {"w": cw, "h": ch, "frames": {}}
    for letter in letters + extra:
        rots = frames[letter]
        rotated = 0 not in rots
        manifest["frames"][FRAME_FILE_LETTER.get(letter, letter)] = rotated
        for rot, (lump, flipped) in rots.items():
            w, h, left, top, _ = pics[lump]
            canvas = [-1] * (cw * ch)
            # A mirrored lump's left offset mirrors too.
            x0 = half_w - (w - left if flipped else left)
            blit(canvas, cw, ch, pics[lump], x0, up - top, flipped)
            slot = (9 - rot) % 8 if rotated else None
            name = FRAME_FILE_LETTER.get(letter, letter) + (str(slot) if rotated else "") + ".png"
            write_png(os.path.join(out_dir, name), cw, ch, indices_to_rgba(wad.palette, cw, ch, canvas))
    manifest["path"] = reference
    return manifest


def extract_weapon(wad, frames, out_dir, lift=0):
    for frame, lumps in frames.items():
        cw, ch = 320, 200
        canvas = [-1] * (cw * ch)
        for lump in lumps:
            pic = wad.picture(lump)
            # R_DrawPSprite: x = 1 - leftoffset, y = 32 - topoffset (WEAPONTOP).
            blit(canvas, cw, ch, pic, 1 - pic[2], 32 - pic[3] - lift)
        write_png(os.path.join(out_dir, frame + ".png"), cw, ch, indices_to_rgba(wad.palette, cw, ch, canvas))


# ── The status bar and menus ────────────────────────────────────────────────


def write_digits(wad, assets):
    """UI/Digits/<set> <0-9>.png, plus "percent" and "colon" for the sets that have them."""
    names = {"STTPRCNT": "percent"}
    for name, lumps in DIGITS.items():
        pics = [wad.picture(lump) for lump in lumps]
        w, h = max(p[0] for p in pics), max(p[1] for p in pics)
        for lump, pic in zip(lumps, pics):
            canvas = [-1] * (w * h)
            blit(canvas, w, h, pic, w - pic[0], h - pic[1])  # right-aligned, like Doom's numbers
            label = names.get(lump, lump[-1])
            write_png(os.path.join(assets, "UI", "Digits", "%s %s.png" % (name, label)), w, h,
                      indices_to_rgba(wad.palette, w, h, canvas))


def write_faces(wad, assets):
    for lump in FACES:
        pic = wad.picture(lump)
        canvas = [-1] * (33 * 32)
        blit(canvas, 33, 32, pic, -pic[2], -pic[3])
        write_png(os.path.join(assets, "UI", "Faces", lump + ".png"), 33, 32, indices_to_rgba(wad.palette, 33, 32, canvas))


def write_bar_side(wad, assets):
    """What fills the space beside the status bar on a wide screen: Doom's border flat."""
    fw, fh, flat = wad.flat("FLOOR7_2")
    w, h = 40, 32
    canvas = [flat[(y % fh) * fw + (x % fw)] for y in range(h) for x in range(w)]
    write_png(os.path.join(assets, "UI", "Pictures", "BARSIDE.png"), w, h, indices_to_rgba(wad.palette, w, h, canvas))


def write_tally_digits(assets, manifest):
    """The score numbers between levels, in the same letters as the words above them."""
    labels = {str(n): str(n) for n in range(10)}
    labels.update({"%": "percent", ":": "colon"})
    drawn = {char: draw_word(char) for char in labels}
    w, h = max(d[0] for d in drawn.values()), max(d[1] for d in drawn.values())
    for char, (dw, dh, rgba) in drawn.items():
        canvas = bytearray(w * h * 4)
        for y in range(dh):
            start = (y * w + (w - dw)) * 4  # right-aligned, like the bar's numbers
            canvas[start:start + dw * 4] = rgba[y * dw * 4:(y + 1) * dw * 4]
        write_png(os.path.join(assets, "UI", "Digits", "Tally %s.png" % labels[char]), w, h, bytes(canvas))
    manifest.setdefault("words", {})["Tally Digit"] = [w, h]


def write_words(assets, manifest):
    for word in WORDS:
        w, h, rgba = draw_word(word)
        write_png(os.path.join(assets, "UI", "Words", word + ".png"), w, h, rgba)
        manifest.setdefault("words", {})[word] = [w, h]
    write_word_pictures(assets, manifest)


def write_word_pictures(assets, manifest):
    """WORD_PICTURES only. `python -I extract.py --words <Assets>` runs just this, without a WAD."""
    for name, text in WORD_PICTURES.items():
        w, h, rgba = draw_word(text)
        write_png(os.path.join(assets, "UI", "Words", name + ".png"), w, h, rgba)
        manifest.setdefault("words", {})[name] = [w, h]


def write_font(assets):
    """The same letters as the menu words, for messages and labels."""
    glyphs = {" ": (4, [])}
    for char in GLYPHS:
        rows = rows_of(char)
        glyphs[char] = (len(rows[0]) + 1, rows)
        if char.isalpha():
            glyphs[char.lower()] = glyphs[char]
    write_pixel_font(os.path.join(assets, "Fonts", "Classic HUD.ttf"), "Classic HUD", glyphs, height=8, descent=0)
    write_dialogue_font(assets)


def write_dialogue_font(assets):
    """The message font with space between its lines, for text that wraps (the Dialogue message template)."""
    fonts = os.path.join(assets, "Fonts")
    add_line_gap(os.path.join(fonts, "Classic HUD.ttf"), os.path.join(fonts, "Classic Dialogue.ttf"), "Classic Dialogue", 3)


def write_typing_sound(assets):
    """The Dialogue message template's tick: 30 ms, not from the WAD."""
    rate, noise, samples = 44100, random.Random(1), b""
    for i in range(int(rate * 0.03)):
        t = i / rate
        square = 1 if math.sin(2 * math.pi * 620 * t) > 0 else -1
        value = (0.7 * square + 0.3 * noise.uniform(-1, 1)) * min(1, i / 40) * math.exp(-t * 130)
        samples += struct.pack("<h", int(value * 9000))
    with wave.open(os.path.join(assets, "Sounds", "FX", "typing.wav"), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(samples)


def write_switch_plates(wad, assets):
    for name, (off, on) in SWITCH_PLATES.items():
        for state, lump in (("Off", off), ("On", on)):
            w, h, _, _, pixels = wad.picture(lump)
            write_png(os.path.join(assets, "Sprites", "Switch Plates", "%s %s.png" % (name, state)), w, h,
                      indices_to_rgba(wad.palette, w, h, pixels))


# Lumps that aren't pictures, or are data that happens to read as one.
NOT_PICTURES = {"PLAYPAL", "COLORMAP", "ENDOOM", "GENMIDI", "DMXGUS", "DMXGUSC", "PNAMES", "TEXTURE1", "TEXTURE2"}
MAP_LUMPS = {"THINGS", "LINEDEFS", "SIDEDEFS", "VERTEXES", "SEGS", "SSECTORS", "NODES", "SECTORS", "REJECT",
             "BLOCKMAP", "BEHAVIOR"}


def picture_lumps(wad):
    """Every loose lump (outside the sprite, patch and flat ranges, not a sound,
    song or map) that reads as a Doom picture."""
    names, depth = [], 0
    for name, _, size in wad.lumps:
        if name.endswith("_START"):
            depth += 1
            continue
        if name.endswith("_END"):
            depth = max(0, depth - 1)
            continue
        if depth or size < 12 or name in NOT_PICTURES or name in MAP_LUMPS:
            continue
        if name.startswith(("DS", "DP", "D_", "DEMO", "MAP")) or (len(name) == 4 and name[0] == "E" and name[2] == "M"):
            continue
        if is_picture(wad.lump(name)):
            names.append(name)
    return names


def is_picture(raw):
    w, h = struct.unpack_from("<hh", raw, 0)
    if not (0 < w <= 2048 and 0 < h <= 2048) or len(raw) < 8 + 4 * w:
        return False
    for x in range(w):
        p = struct.unpack_from("<i", raw, 8 + 4 * x)[0]
        if p < 8 + 4 * w or p >= len(raw):
            return False
    try:
        decode_picture(raw)
    except (IndexError, struct.error):
        return False
    return True


def write_extra_pictures(wad, assets, phase1=None):
    """UI/Extra Pictures: every menu, status bar, intermission and title picture
    not already in UI/Pictures, Digits or Faces. With Phase 1's WAD, its own
    pictures too, and "(Phase 1)" copies of those it draws differently."""
    taken = set(UI_PICS) | set(FACES) | {lump for lumps in DIGITS.values() for lump in lumps}
    folder = os.path.join(assets, "UI", "Extra Pictures")
    for name in picture_lumps(wad):
        if name in taken:
            continue
        w, h, _, _, pixels = wad.picture(name)
        write_png(os.path.join(folder, name + ".png"), w, h, indices_to_rgba(wad.palette, w, h, pixels))
    if phase1 is None:
        return
    for name in picture_lumps(phase1):
        if wad.has(name) and phase1.lump(name) == wad.lump(name):
            continue
        label = name + (" (Phase 1)" if wad.has(name) else "")
        w, h, _, _, pixels = phase1.picture(name)
        write_png(os.path.join(folder, label + ".png"), w, h, indices_to_rgba(phase1.palette, w, h, pixels))


def write_phase1_textures(phase1, assets, paths):
    for name in PHASE1_TEXTURES:
        kind = "sky" if name in SKIES else "wall"
        w, h, pixels = phase1.texture(name)
        path = paths[kind][name][:-4] + " (Phase 1).png"
        write_png(os.path.join(assets, path), w, h, indices_to_rgba(phase1.palette, w, h, pixels))


# ── Main ────────────────────────────────────────────────────────────────────


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--words":
        write_word_pictures(sys.argv[2], {})
        return
    wad = Wad(sys.argv[1])
    assets = sys.argv[2]
    manifest = {"enemies": {}, "props": {}, "effects": {}}

    # These folders hold only what this tool writes.
    for folder in ("Pictures", "Digits", "Faces", "Words", "Extra Pictures"):
        shutil.rmtree(os.path.join(assets, "UI", folder), ignore_errors=True)
    shutil.rmtree(os.path.join(assets, "Fonts"), ignore_errors=True)
    shutil.rmtree(os.path.join(assets, "Sprites", "Switch Plates"), ignore_errors=True)
    phase1 = Wad(sys.argv[4]) if len(sys.argv) > 4 else None

    for name, (prefix, letters) in ENEMIES.items():
        ref = "Sprites/Enemies/" + name
        manifest["enemies"][name] = extract_actor(wad, prefix, letters, os.path.join(assets, ref), ref,
                                                  extra=GIBS.get(name, ""))
        print("enemy", name, manifest["enemies"][name]["w"], manifest["enemies"][name]["h"])

    for group, things in PROPS.items():
        for name, prefix in things.items():
            ref = "Sprites/%s/%s" % (group, name)
            manifest["props"][name] = extract_actor(wad, prefix, None, os.path.join(assets, ref), ref)
            if group == "Decorations":
                flatten_decoration(assets, name, manifest["props"][name])

    for name, (prefix, letters) in EFFECTS.items():
        ref = "Sprites/Effects/" + name
        manifest["effects"][name] = extract_actor(wad, prefix, letters, os.path.join(assets, ref), ref, centred=True)

    for name, frames in WEAPONS.items():
        extract_weapon(wad, frames, os.path.join(assets, "Sprites", "Weapons", name),
                       WEAPON_RAISE + WEAPON_LIFT.get(name, 0))

    missing = []
    # Textures/<folder>/<name>.png, folders from texture_folders.py. The old
    # Walls/Flats folders go, so a moved texture isn't left behind twice.
    for folder in os.listdir(os.path.join(assets, "Textures")) if os.path.isdir(os.path.join(assets, "Textures")) else []:
        shutil.rmtree(os.path.join(assets, "Textures", folder), ignore_errors=True)
    walls = [n for n in WALLS if n in wad.texture_defs()]
    flats = [n for n in FLATS if wad.has(n)]
    missing += [n for n in WALLS if n not in walls] + [n for n in FLATS if n not in flats]
    manifest["textures"] = paths = all_paths(walls, flats, SKIES)
    for name in walls + SKIES:
        w, h, pixels = wad.texture(name)
        path = paths["sky" if name in SKIES else "wall"][name]
        write_png(os.path.join(assets, path), w, h, indices_to_rgba(wad.palette, w, h, pixels))
    for name in flats:
        w, h, pixels = wad.flat(name)
        write_png(os.path.join(assets, paths["flat"][name]), w, h, indices_to_rgba(wad.palette, w, h, pixels))
    for name in UI_PICS:
        if not wad.has(name):
            missing.append(name)
            continue
        w, h, _, _, pixels = wad.picture(name)
        write_png(os.path.join(assets, "UI", "Pictures", name + ".png"), w, h, indices_to_rgba(wad.palette, w, h, pixels))
        manifest.setdefault("pictures", {})[name] = [w, h]

    if phase1 is not None:
        write_phase1_textures(phase1, assets, paths)
    write_switch_plates(wad, assets)
    write_extra_pictures(wad, assets, phase1)

    write_digits(wad, assets)
    write_faces(wad, assets)
    write_bar_side(wad, assets)
    write_tally_digits(assets, manifest)
    write_words(assets, manifest)
    write_font(assets)

    for folder, sounds in SOUNDS.items():
        os.makedirs(os.path.join(assets, "Sounds", folder), exist_ok=True)
        for lump, name in sounds.items():
            if not wad.has(lump) or not wad.sound_to_wav(lump, os.path.join(assets, "Sounds", folder, name + ".wav")):
                missing.append(lump)
    write_typing_sound(assets)

    with open(sys.argv[3], "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=1)
    if missing:
        print("MISSING:", " ".join(missing))
    print("Now run wad_swap.py so the template's WadSwap.json matches the new files.")
    print("If a folder or sprite table changed, run wad_folders.py too (WadFolders.json sorts WAD imports).")


if __name__ == "__main__":
    main()
