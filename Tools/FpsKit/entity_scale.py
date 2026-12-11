"""Converts the kit's entities from the old meaning of Transform scale to the
one the engine uses since formatVersion 2. The Python twin of the engine's
EntityScaleUpgrade (src/Map/EntityScaleUpgrade.cpp): keep the two in step.

    python -I entity_scale.py <project folder> [--dry-run]

doom_units.py runs it at the end, because the generator still writes the old
meaning. Before formatVersion 2 a Transform's scale was a size in world units
(a sprite was scale.x wide and scale.z tall) and collider sizes were fractions
of it. Now the scale is a multiplier, 1 = as authored (a sprite at its
picture's pixel size over texels per unit, a model at 64 units) and collider
sizes are world units, then multiplied by the scale:
  - with a Model: scale / 64;
  - else with a Sprite: x = old x / picture width, y = old z / picture
    height, z = the new x;
  - else: 1 on every axis (sign kept).
Colliders' sizes and offsets, and Set Field dispatches that set or add a fixed
value to the Transform's or a Collider's scale or offset, take the difference.
Every converted document gets "formatVersion": 2. Documents that already
have it are left alone.
"""
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bsonio  # noqa: E402

FORMAT_VERSION = 2
MODEL_BASE_SIZE = 64.0
FALLBACK_TILE_SIZE = 32.0       # TextureTiling::FALLBACK_TILE_SIZE
MIN_TEXELS_PER_UNIT = 0.0000001  # ProjectManager::MIN_TEXELS_PER_UNIT


def f32(value):
    """The engine keeps these as floats: round as it would."""
    return struct.unpack('<f', struct.pack('<f', value))[0]


_png_sizes = {}


def picture_size(assets, texture):
    """(width, height) in pixels, or None when unreadable."""
    path = os.path.join(assets, texture)
    if path not in _png_sizes:
        size = None
        try:
            with open(path, 'rb') as f:
                head = f.read(24)
            if head[:8] == b'\x89PNG\r\n\x1a\n':
                size = struct.unpack('>II', head[16:24])
        except OSError:
            pass
        _png_sizes[path] = size
    return _png_sizes[path]


def tile_size(assets, texture, texels_per_unit):
    size = picture_size(assets, texture) if texture else None
    if not size or size[0] <= 0 or size[1] <= 0:
        return FALLBACK_TILE_SIZE, FALLBACK_TILE_SIZE
    tpu = f32(max(MIN_TEXELS_PER_UNIT, texels_per_unit))
    return f32(size[0] / tpu), f32(size[1] / tpu)


def new_scale(components, owner, old, assets, texels_per_unit):
    for model in components.get('models', []):
        if model.get('ownerID') == owner and model.get('fileName'):
            return [f32(v / MODEL_BASE_SIZE) for v in old]

    for sprite in components.get('sprites', []):
        if sprite.get('ownerID') != owner:
            continue
        texture = next((name for name in sprite.get('textureFileNames', []) if name), None)
        if texture is None:
            continue
        width, height = tile_size(assets, texture, texels_per_unit)
        x = f32(old[0] / width)
        return [x, f32(old[2] / height), x]

    return [-1.0 if v < 0 else 1.0 for v in old]


def ratio(numerator, denominator):
    return [f32(n / d) if d != 0 else 1.0 for n, d in zip(numerator, denominator)]


def speed_factor(factor):
    for value in factor:
        if value != 1.0:
            return abs(value)
    return abs(factor[2])


def upgrade_set_fields(node, transform_factor, collider_factor):
    if isinstance(node, dict):
        if node.get('type') == 'dispatch.entity.set_field' and not node.get('fromVariable', False) \
                and node.get('operation', 'set') in ('set', 'add'):
            component, field = node.get('component'), node.get('field')
            factor = None
            if component == 'transform' and field == 'scale':
                factor = transform_factor
            elif component == 'collider' and field == 'offset':
                factor = collider_factor
            elif component == 'collider' and field == 'scale':
                factor = [abs(v) for v in collider_factor]
            if factor is not None:
                number = node.get('number', [0.0, 0.0, 0.0, 0.0])
                node['number'] = [f32(number[i] * factor[i]) for i in range(3)] + list(number[3:])
                node['speed'] = f32(node.get('speed', 1.0) * speed_factor(factor))
        for value in node.values():
            upgrade_set_fields(value, transform_factor, collider_factor)
    elif isinstance(node, list):
        for value in node:
            upgrade_set_fields(value, transform_factor, collider_factor)


def convert_document(doc, assets, texels_per_unit):
    """True when `doc` was converted."""
    if doc.get('formatVersion', 1) >= FORMAT_VERSION:
        return False
    components = doc.get('components')
    if isinstance(components, dict):
        entities = {e.get('id'): e for e in doc.get('entities', [])}
        for transform in components.get('transforms', []):
            owner = transform.get('ownerID')
            old = [float(v) for v in transform['scale']]
            now = new_scale(components, owner, old, assets, texels_per_unit)
            collider_factor = ratio(old, now)

            for collider in components.get('colliders', []):
                if collider.get('ownerID') != owner:
                    continue
                if 'scale' in collider:
                    collider['scale'] = [f32(collider['scale'][i] * abs(collider_factor[i])) for i in range(3)]
                if 'offset' in collider:
                    collider['offset'] = [f32(collider['offset'][i] * collider_factor[i]) for i in range(3)]

            if owner in entities:
                upgrade_set_fields(entities[owner], ratio(now, old), collider_factor)
            transform['scale'] = now
    doc['formatVersion'] = FORMAT_VERSION
    return True


def convert_project(project, dry_run=False):
    with open(os.path.join(project, 'project.tilky'), encoding='utf-8') as f:
        settings = json.load(f)
    assets = os.path.join(project, settings.get('assetsFolder', 'Assets'))
    texels_per_unit = float(settings.get('texelsPerUnit', 1.0))
    count = 0
    for folder, _, files in os.walk(assets):
        for name in sorted(files):
            if os.path.splitext(name)[1] not in ('.bson', '.prefab', '.uilayout'):
                continue
            path = os.path.join(folder, name)
            doc = bsonio.load(path)
            # Levels sit under Assets as .bson, next to other BSON data:
            # only documents with entities or map data are the engine's.
            if not any(key in doc for key in ('components', 'entities', 'sectors')):
                continue
            if convert_document(doc, assets, texels_per_unit):
                count += 1
                if not dry_run:
                    bsonio.save(path, doc)
    return count


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if len(args) != 1:
        print(__doc__)
        return 2
    dry_run = '--dry-run' in sys.argv
    count = convert_project(args[0], dry_run)
    print('%s %d files to formatVersion %d in %s' % ('Would convert' if dry_run else 'Converted', count, FORMAT_VERSION, args[0]))
    return 0


if __name__ == '__main__':
    sys.exit(main())
