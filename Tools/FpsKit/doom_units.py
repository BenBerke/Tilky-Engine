"""Converts a Classic FPS Kit project from the kit's old quarter-Doom units to
Doom units (the engine's defaults since 2026-12-02).

    python -I doom_units.py <project folder> [--dry-run]

The kit was built at 4 texels per world unit: every size was Doom's divided
by 4 (a 128px wall 32 units tall, a step of 6, a melee range of 11). At the
engine's new 1 texel per unit, multiplying every length by 4 gives Doom's own
numbers, and every texture lines up exactly as before.

What changes, in every level, prefab, sector preset and UI layout under
Assets:
  - lengths x4: map points and heights, texture offsets and scrolling,
    entity positions and sizes, sprite/sound/particle offsets, step sizes,
    camera clip planes, pathfinder and monster ranges, door/lift/stairs/move
    distances and speeds, particle speeds/gravity/sizes, wall snap gaps,
    distance light and one-shot sound distances, editor comments and cameras,
    and the distance-valued public script fields listed in SCRIPT_LENGTHS.
  - Monster Missile Distance Scale /4: Doom compares a distance in map units
    with a random number, and the kit had made up for its small units by
    multiplying it by 4.
  - Gravity: the level's becomes Doom's 1225 units/s^2 and every Rigidbody's
    Gravity Scale is divided by 9.8 (the old level gravity), so 9.8 -> 1.
  - The player (any Player Controller): Doom's numbers, the engine defaults:
    eye 41, walk 291.67, run 583.33, strafe 280/466.67, friction 3.445, view bob 8, jump 280,
    use reach 64, and its collider is made Doom's 16 radius x 56 tall.
  - Last, entity_scale.py: Transform scale becomes a multiplier (1 = the
    picture's own size) and collider sizes world units, formatVersion 2.
  - project.tilky gets "texelsPerUnit": 1. A project with a level whose
    gravity is over 100 is refused (the old kit's is 9.8), so nothing is
    converted twice.

Scripts (.lua) are not touched: their own numbers were changed by hand in the
template. Everything else, sounds and pictures included, stays byte for byte.
"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bsonio  # noqa: E402
import entity_scale  # noqa: E402

K = 4.0
OLD_LEVEL_GRAVITY = 9.8
DOOM_GRAVITY = 1225.0

DOOM_PLAYER = {
    'eyeHeight': 41.0,
    'speed': 291.67,
    'runningSpeed': 583.33,
    'strafeSpeed': 280.0,
    'runningStrafeSpeed': 466.67,
    'friction': 3.445,
    'canOnlyRunForwards': False,
    'viewBob': True,
    'viewBobAmount': 8.0,
    'viewBobSpeed': 1.75,
    'jumpPower': 280.0,
    'useReach': 64.0,
}
DOOM_PLAYER_RADIUS = 16.0
DOOM_PLAYER_HEIGHT = 56.0

# Component fields that are lengths (or lengths per second).
COMPONENT_LENGTHS = {
    'transforms': ['position', 'scale'],
    'sprites': ['offset'],
    'audioSources': ['offset', 'referenceDistance', 'maxDistance'],
    'models': ['offset'],
    'colliders': ['stepSize'],
    'cameras': ['nearPlane', 'farPlane'],
    'playerControllers': ['velocity'],
    'rigidbodies': ['friction'],
    'pathfinders': ['speed', 'range', 'deadzone', 'floatSpeed', 'destination', 'offset'],
    'monsterAIs': ['nearRange', 'meleeRange', 'missileMinRange', 'missileMaxRange',
                   'missileDistanceOffset', 'sightRange'],
    'particleEmitters': ['offset', 'speedMin', 'speedMax', 'gravity', 'sizeMin', 'sizeMax',
                         'stainSizeMin', 'stainSizeMax'],
}

# Set Field targets that are lengths: the number and the fade speed scale.
SET_FIELD_LENGTHS = {
    'transform': {'position', 'scale'},
    'sprite': {'offset'},
    'audio_source': {'offset', 'referenceDistance', 'maxDistance'},
    'player_controller': {'eyeHeight', 'speed', 'runningSpeed', 'strafeSpeed',
                          'runningStrafeSpeed', 'jumpPower', 'useReach', 'viewBobAmount'},
    'camera': {'nearPlane', 'farPlane'},
    'collider': {'stepSize'},
    'rigidbody': {'velocity', 'friction'},
    'model': {'offset'},
    'pathfinder': {'speed', 'range', 'deadzone', 'floatSpeed', 'offset', 'destination'},
    'monster_ai': {'nearRange', 'meleeRange', 'missileMinRange', 'missileMaxRange',
                   'missileDistanceOffset', 'sightRange'},
    'particle_emitter': {'offset', 'speedMin', 'speedMax', 'gravity', 'sizeMin', 'sizeMax',
                         'stainSizeMin', 'stainSizeMax'},
}
UI_COMPONENTS = {'ui_transform', 'ui_sprite', 'ui_text', 'ui_button', 'ui_toggle', 'flipbook', 'script'}

# Dispatch payload fields that are lengths, by the payload's saved type.
PAYLOAD_LENGTHS = {
    'dispatch.sector.move_floor_to_ceiling': ['gap', 'speed'],
    'dispatch.sector.move_ceiling_to_floor': ['gap', 'speed'],
    'dispatch.sector.move_to_height': ['height', 'speed'],
    'dispatch.sector.door': ['lip', 'openHeight', 'floorLip', 'floorOpenHeight', 'openSpeed', 'closeSpeed'],
    'dispatch.sector.lift': ['lowLip', 'lowHeight', 'highLip', 'highHeight', 'speed'],
    'dispatch.sector.raise_stairs': ['stepHeight', 'speed'],
    'dispatch.entity.teleport': ['position'],
    'dispatch.sector.teleport_inside': ['position'],
    'dispatch.entity.change_velocity': ['velocity'],
    'dispatch.entity.move_to': ['position', 'speed'],
    'dispatch.entity.pathfinder': ['position', 'offset'],
    'dispatch.emit_particles': ['offset'],
    'dispatch.spawn_prefab': ['offset'],
}

# Public script fields that are lengths, by script file name (no folder).
SCRIPT_LENGTHS = {
    'Explosion': {'radius', 'knockback'},
    'Fx': {'holeSize'},
    'Grenade': {'gravity', 'stopSpeed', 'radius'},
    'Projectile': {'speed', 'radius'},
    'BossBrain': {'spread'},
    'BossCube': {'speed'},
    'BossSpitter': {'sightRange'},
    'FireProjectile': {'muzzleHeight'},
    'Necromancer': {'blastRadius', 'throwUp', 'raiseReach'},
    'LiquidSplashes': {'watchRadius', 'wadeSpeed', 'surfaceReach'},
    'Cheats': {'flySpeed'},
    'QuickActions': {'kickRange', 'kickForce', 'kickLift', 'throwSpeed', 'throwLift'},
    'ViewFeel': {'hardLandingSpeed', 'maxDip'},
    'Weapon': {'range', 'fullBobAtSpeed'},
}

warnings = []


def scaled(value, k=K):
    """value times k, keeping its type; lists element by element."""
    if isinstance(value, bool) or value is None:
        return value
    if isinstance(value, list):
        return [scaled(v, k) for v in value]
    if isinstance(value, int):
        return int(round(value * k))
    if isinstance(value, float):
        return value * k
    return value


def scale_keys(d, keys, k=K):
    for key in keys:
        if key in d:
            d[key] = scaled(d[key], k)


def convert_surface(surface):
    """A wall or flat surface: texture frame offsets, scrolling, and a flat's height."""
    if not isinstance(surface, dict):
        return
    if 'height' in surface:
        surface['height'] = scaled(surface['height'])
    for frame in surface.get('frames', []):
        scale_keys(frame, ['offset', 'offsetPerSecond'])


def convert_floors(floors):
    for floor in floors:
        convert_surface(floor.get('floor'))
        convert_surface(floor.get('ceiling'))


def convert_sector(sector):
    for corner in sector.get('corners', []):
        scale_keys(corner, ['x', 'y'])
    for loop in sector.get('innerLoops', []):
        for corner in loop:
            scale_keys(corner, ['x', 'y'])
    convert_floors(sector.get('floors', []))


def convert_wall(wall):
    scale_keys(wall, ['start', 'end'])
    for slot in ('top', 'bottom', 'middle'):
        convert_surface(wall.get(slot))


def convert_payloads(node, where):
    """Every dispatch payload anywhere below `node`, by its saved type."""
    if isinstance(node, dict):
        kind = node.get('type')
        if isinstance(kind, str) and kind.startswith('dispatch.'):
            if kind in PAYLOAD_LENGTHS:
                scale_keys(node, PAYLOAD_LENGTHS[kind])
            elif kind == 'dispatch.entity.set_field':
                component = node.get('component')
                field = node.get('field')
                if field in SET_FIELD_LENGTHS.get(component, ()):
                    scale_keys(node, ['number', 'speed'])
                elif component not in UI_COMPONENTS and component not in SET_FIELD_LENGTHS:
                    warnings.append('%s: Set Field on unknown component %r' % (where, component))
        for value in node.values():
            convert_payloads(value, where)
    elif isinstance(node, list):
        for value in node:
            convert_payloads(value, where)


def script_name(file_name):
    return os.path.splitext(os.path.basename(file_name or ''))[0]


def convert_components(components, where):
    for kind, keys in COMPONENT_LENGTHS.items():
        for component in components.get(kind, []):
            scale_keys(component, keys)

    for ai in components.get('monsterAIs', []):
        if 'missileDistanceScale' in ai:
            ai['missileDistanceScale'] = ai['missileDistanceScale'] / K

    for body in components.get('rigidbodies', []):
        if 'gravityScale' in body:
            body['gravityScale'] = body['gravityScale'] / OLD_LEVEL_GRAVITY

    for script in components.get('scripts', []):
        lengths = SCRIPT_LENGTHS.get(script_name(script.get('fileName')), set())
        for name, public in script.get('publicValues', {}).items():
            if name in lengths and isinstance(public, dict) and 'value' in public:
                public['value'] = scaled(public['value'])

    # The player: Doom's numbers, and Doom's 16 x 56 body.
    transforms = {t.get('ownerID'): t for t in components.get('transforms', [])}
    for controller in components.get('playerControllers', []):
        controller.update(DOOM_PLAYER)
        owner = controller.get('ownerID')
        transform = transforms.get(owner)
        for collider in components.get('colliders', []):
            if collider.get('ownerID') != owner or transform is None:
                continue
            sx, sy, sz = transform['scale']
            if sx == 0 or sy == 0 or sz == 0:
                warnings.append('%s: player transform has a zero scale' % where)
                continue
            collider['scale'] = [DOOM_PLAYER_RADIUS / sx, DOOM_PLAYER_HEIGHT / sy, DOOM_PLAYER_RADIUS / sz]


def convert_metadata(metadata):
    for comment in metadata.get('comments', []):
        scale_keys(comment, ['position'])
    scale_keys(metadata, ['editorCamPos', 'runtimeCamPos'])
    if isinstance(metadata.get('grid'), dict):
        scale_keys(metadata['grid'], ['origin'])
    if isinstance(metadata.get('backgroundImage'), dict):
        scale_keys(metadata['backgroundImage'], ['scale'])
    for snap in metadata.get('wallSnaps', []):
        scale_keys(snap, ['gap'])


def convert_level_stats(stats):
    listener = stats.get('listenerSettings', {})
    scale_keys(listener, ['oneShotReferenceDistance', 'oneShotMaxDistance'])
    renderer = stats.get('rendererSettings', {})
    scale_keys(renderer, ['distanceLightStart', 'distanceLightEnd'])
    world = stats.get('worldSettings', {})
    if 'gravity' in world:
        world['gravity'] = DOOM_GRAVITY


def convert_document(doc, where):
    if isinstance(doc.get('components'), dict):
        convert_components(doc['components'], where)
    for sector in doc.get('sectors', []):
        convert_sector(sector)
    if isinstance(doc.get('sector'), dict):  # a sector preset
        convert_sector(doc['sector'])
    for wall in doc.get('walls', []):
        convert_wall(wall)
    for linedef in doc.get('linedefs', []):
        scale_keys(linedef, ['start', 'end'])
    if isinstance(doc.get('metadata'), dict):
        convert_metadata(doc['metadata'])
    if isinstance(doc.get('levelStats'), dict):
        convert_level_stats(doc['levelStats'])
    convert_payloads(doc, where)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    dry_run = '--dry-run' in sys.argv
    if len(args) != 1:
        print(__doc__)
        return 2

    project = args[0]
    project_file = os.path.join(project, 'project.tilky')
    with open(project_file, encoding='utf-8') as f:
        settings = json.load(f)
    assets = os.path.join(project, settings.get('assetsFolder', 'Assets'))
    documents = []
    for folder, _, files in os.walk(assets):
        for name in sorted(files):
            if os.path.splitext(name)[1] in ('.bson', '.prefab', '.sectorpreset', '.uilayout'):
                path = os.path.join(folder, name)
                documents.append((path, bsonio.load(path)))

    # Converted before? project.tilky can't tell (the editor writes texelsPerUnit
    # 1 into any project it saves now), but a level's gravity can: the kit's old
    # levels all have 9.8 and converted ones 1225.
    for path, doc in documents:
        gravity = doc.get('levelStats', {}).get('worldSettings', {}).get('gravity')
        if isinstance(gravity, (int, float)) and gravity > 100:
            print('Refusing: %s has gravity %g, so this project is in Doom units already'
                  % (os.path.relpath(path, project), gravity))
            return 1

    for path, doc in documents:
        convert_document(doc, os.path.relpath(path, project))
        # Then the Transform scale's new meaning (entity_scale.py). The
        # generator saves through the engine, which stamps the current
        # formatVersion on numbers still in the old meaning: drop it first.
        if os.path.splitext(path)[1] != '.sectorpreset':
            doc.pop('formatVersion', None)
            entity_scale.convert_document(doc, assets, 1.0)
        if not dry_run:
            bsonio.save(path, doc)
    count = len(documents)

    settings['texelsPerUnit'] = 1.0
    if not dry_run:
        with open(project_file, 'w', encoding='utf-8', newline='\n') as f:
            json.dump(settings, f, indent=4)
            f.write('\n')

    for warning in warnings:
        print('WARNING', warning)
    print('%s %d files in %s' % ('Would convert' if dry_run else 'Converted', count, project))
    return 0


if __name__ == '__main__':
    sys.exit(main())
