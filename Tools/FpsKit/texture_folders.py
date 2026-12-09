"""Which folder under Assets/Textures each wall, flat and sky texture goes in.

Used by extract.py (writes the pictures there), manifest.py (tells gen/ where
they are) and wad_folders.py (sorts a dropped WAD the same way: rerun it after
changing a rule). Rules are tried in order, first match wins; names are Freedoom's lump
names. A wall and a flat may share a name (STEP1), so they must not end up in
the same folder.
"""
import fnmatch

# (kind, name patterns, folder). kind is "wall", "flat", "sky" or "*".
RULES = [
    ("sky", ["*"], "Sky"),

    ("*", ["SW1*", "SW2*"], "Switches"),
    ("wall", ["*DOOR*", "DOORSTOP", "DOORTRAK", "ZELDOOR"], "Doors"),
    ("flat", ["GATE*"], "Teleporters"),
    ("*", ["LITE*", "TLITE*", "GRNLITE*", "EXITSIGN"], "Lights"),

    ("wall", ["NUKE24", "NUKEDGE*", "BFALL*", "SFALL*", "WFALL*", "BLODRIP*"], "Liquids"),
    ("flat", ["FWATER*", "NUKAGE*", "LAVA*", "BLOOD*", "SLIME*"], "Liquids"),

    ("wall", ["SKIN*", "SKSNAKE*", "SKSPINE*", "SKULWALL", "SP_FACE*", "SP_HOT*", "MARBFACE", "REDWALL",
              "FIRE*", "SLAD*"], "Hell"),
    ("flat", ["DEM1_*", "SFLR*"], "Hell"),

    ("*", ["CRAT*"], "Crates"),
    ("wall", ["WOOD*", "PANEL*"], "Wood"),
    ("wall", ["STARTAN*", "STARG*", "STARBR*", "COMP*", "TEK*", "SPACEW*", "PLAT*", "SILVER*", "MODWALL*",
              "ICKWALL*"], "Technology"),
    ("flat", ["COMP*", "CONS*"], "Technology"),
    ("wall", ["METAL*", "SUPPORT*", "SHAWN*", "PIPE*", "BROWNPIP", "MIDBARS*", "MIDBRN*", "MIDGRATE", "MIDSPACE"], "Metal"),
    ("wall", ["BRICK*", "BIGBRIK*"], "Brick"),
    ("wall", ["STEP*"], "Steps"),
    ("wall", ["ROCK*", "TANROCK*", "SP_ROCK*"], "Nature"),
    ("flat", ["RROCK*", "GRNROCK", "GRASS*"], "Nature"),
    ("wall", ["STONE*", "GSTONE*", "MARBLE*", "CEMENT*", "GRAY*", "STUCCO*", "BROWN*", "EXITSTON", "ZIMMER*"], "Stone"),

    ("flat", ["CEIL*"], "Ceilings"),

    # The rest of Freedoom (added 2026-12-01). These come after every rule
    # above so no texture the kit already had changes folder.
    ("wall", ["P-SKY*", "T-SKY*", "SK_LEFT", "SK_RIGHT"], "Sky"),
    ("wall", ["BIGDOR*", "DR*", "AQDOOR*"], "Doors"),
    ("wall", ["AQLITE*", "EXITSGN*"], "Lights"),
    ("wall", ["BLODGR*", "BLOD3", "FALL*", "T-BLODG*", "T-SLDRP*", "T-WFALL*", "SLIME*", "NUKEPOIS", "NUKESLAD",
              "SLADRIP*", "A-POIS"], "Liquids"),
    ("flat", ["SWATER*"], "Liquids"),
    ("wall", ["A-ASKIN*", "AASHITTY", "CRACKLE*", "DBRAIN*", "MARBFAC*", "MARBLOD*", "MARBGRAY", "SKULWAL*",
              "SLOPPY*", "SP_DUDE*", "REDOPEN", "REDWALL1", "DORED", "DISASTER", "GSTFONT*", "GSTGARG", "GSTLION", "GSTSATYR",
              "WOODGARG", "WOODSKUL", "DEXAL"], "Hell"),
    ("wall", ["CR*"], "Crates"),
    ("wall", ["ZZWOLF*"], "Castle"),
    ("wall", ["ZZZFACE*", "BIGMURAL", "MURAL*", "PLANET1", "DLEVSIGN", "PNK4EXIT", "LONGWALL", "BIGWALL",
              "SKIRTING", "DOC1", "MTNT1", "WEBL", "WEBR", "TYWHEEL*", "SAW2"], "Decor"),
    ("wall", ["PBLUE", "PGREEN", "PRED", "PWHITE", "PORAN", "PDUMMY", "EGGREENI", "EGREDI"], "Plain Colors"),
    ("wall", ["A-MYWOOD", "A-WOOD*", "ESPI*", "PAN*", "DOGLPANL", "DOKODO*", "DOGLDIR"], "Wood"),
    ("wall", ["AQCOMP*", "AQPANL*", "AQSECT*", "BLAKWAL*", "CUBICLE", "M_TEC", "MOD*", "AMOD*", "DOWINDOW",
              "SMGLASS*", "TYUNDER*"], "Technology"),
    ("flat", ["FCGRATE*"], "Metal"),
    ("wall", ["AQMETL*", "AQRUST*", "AQPIPE*", "AQSUPP*", "AQTRIM*", "A-GRATE", "A-RAIL*", "BASE*", "BRN*",
              "BRONZE*", "MIDBRONZ", "MIDSPCSM", "BTNT*", "CGRATE*", "YELMETAL", "AASTINKY", "EGSUPRT*", "DOBWIRE*",
              "TYIRON*", "GRNOPEN", "MIDVINE*"], "Metal"),
    ("wall", ["A-BRBK*", "A-BRBRK*", "A-BRICK*", "A-BROK*", "A-BROCK*", "A-DBRI*", "A-MOSB*", "A-PBR*", "AQBRIK*",
              "STWALL", "PILLAR"], "Brick"),
    ("wall", ["A-CAMO*", "A-DROCK*", "A-MOSR*", "A-REDROK", "A-ROCK", "A-MUD", "A-MOULD", "A-VINE*", "AQDIRT*",
              "AROCK*", "ASHWALL*", "CAVERN*", "CARL*", "CEILVINE", "DOGRID", "DOGRMSC", "DOKGRIR", "DOPUNK*", "GRNMEN",
              "MC*", "P-DBRAN*", "P-FRBLU*", "ALTAQUA"], "Nature"),
    ("wall", ["A-BROWN*", "A-CONCTE", "A-MARBLE", "A-TILE", "A-YELLOW", "AQCONC*", "AQTILE*", "ASPHALT", "BROVINE*",
              "BRWINDOW", "BSTONE*", "CEMPOIS", "GSTVINE*", "SMSTONE*", "STONEW*", "STONGARG", "STONPOIS"], "Stone"),
    ("flat", ["*"], "Floors"),
]


def folder_for(kind, name):
    for rule_kind, patterns, folder in RULES:
        if rule_kind in ("*", kind) and any(fnmatch.fnmatchcase(name, p) for p in patterns):
            return folder
    raise KeyError("no texture folder for %s %s: add a rule to texture_folders.py" % (kind, name))


def path_for(kind, name):
    """The texture's path from the Assets folder, as levels store it."""
    return "Textures/%s/%s.png" % (folder_for(kind, name), name)


def all_paths(walls, flats, skies):
    """{"wall": {name: path}, "flat": {...}, "sky": {...}}; fails if two land on one file."""
    out, used = {}, {}
    for kind, names in (("wall", walls), ("flat", flats), ("sky", skies)):
        out[kind] = {}
        for name in names:
            path = path_for(kind, name)
            if path in used:
                raise ValueError("%s %s and %s both go to %s" % (kind, name, used[path], path))
            used[path] = "%s %s" % (kind, name)
            out[kind][name] = path
    return out
