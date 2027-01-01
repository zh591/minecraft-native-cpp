#!/usr/bin/env python3
"""Bake Minecraft 26.2 block-state data for the native client.

Inputs : 26.2.jar (blockstates / models / textures), C:/mcgen/out/reports/blocks.json
Outputs: mc_native/data/atlas.rgba   (u32 w, u32 h, RGBA bytes)
         mc_native/data/blocks.bin   (baked states + models)
         mc_native/data/registries.bin.json  (small json with dimension info)
"""
import json, math, struct, sys, re, zipfile, io, os
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
JAR = os.path.join(ROOT, '26.2.jar')
REPORTS = sys.argv[1] if len(sys.argv) > 1 else 'C:/mcgen/out/reports'
OUT = os.path.join(ROOT, 'mc_native', 'data')
os.makedirs(OUT, exist_ok=True)

z = zipfile.ZipFile(JAR)
names = set(z.namelist())

def read_json(path):
    try:
        return json.loads(z.read(path))
    except KeyError:
        return None

def strip_ns(s):
    return s.split(':', 1)[1] if ':' in s else s

# ---------------------------------------------------------------- models
_model_cache = {}
def load_model(name):
    name = strip_ns(name)
    if name in _model_cache:
        return _model_cache[name]
    m = read_json('assets/minecraft/models/%s.json' % name)
    _model_cache[name] = m
    return m

def resolve_model(name):
    """Return (elements, textures dict) with parents merged."""
    chain = []
    cur = strip_ns(name)
    guard = 0
    while cur and guard < 16:
        guard += 1
        if cur.startswith('builtin/'):
            break
        m = load_model(cur)
        if m is None:
            break
        chain.append(m)
        cur = strip_ns(m['parent']) if 'parent' in m else None
    elements = None
    textures = {}
    for m in chain:  # child first
        if elements is None and 'elements' in m:
            elements = m['elements']
    for m in reversed(chain):  # parent first, children override
        textures.update(m.get('textures', {}))
    return elements, textures

def resolve_tex(textures, ref):
    guard = 0
    while guard < 16:
        if isinstance(ref, dict):
            # 26.2 model JSON: {"sprite": "minecraft:block/glass", "force_translucent": true}
            ref = ref.get('sprite')
        elif isinstance(ref, str) and ref.startswith('#'):
            ref = textures.get(ref[1:])
        elif isinstance(ref, str) and '/' not in ref and ':' not in ref and ref in textures:
            # 26.2 models (e.g. heavy_core) sometimes omit the leading '#' on texture variable names
            ref = textures[ref]
        else:
            break
        guard += 1
    if isinstance(ref, str) and not ref.startswith('#'):
        return strip_ns(ref)
    return None

# ---------------------------------------------------------------- textures
tex_info = {}    # name -> (image RGBA (16x16 or 32x32), class, size)
custom_tex = {}  # virtual name -> (image RGBA (16x16), class, 16)

def _classify_alpha(im):
    alphas = [px[3] for px in im.getdata()]
    if any(0 < a < 255 for a in alphas):
        return 2
    if any(a == 0 for a in alphas):
        return 1
    return 0

def _dilate_transparent_rgb(im):
    """Bleed opaque RGB into alpha==0 pixels (keeping alpha=0) to prevent dark mipmap halos on cutout quads."""
    w, h = im.size
    px = list(im.getdata())
    if not any(p[3] == 0 for p in px) or not any(p[3] > 0 for p in px):
        return im
    grid = [list(px[y * w:(y + 1) * w]) for y in range(h)]
    filled = [[grid[y][x][3] > 0 for x in range(w)] for y in range(h)]
    for _ in range(8):
        changed = False
        new_grid = [row[:] for row in grid]
        new_filled = [row[:] for row in filled]
        for y in range(h):
            for x in range(w):
                if filled[y][x]:
                    continue
                sr = sg = sb = sw = 0
                for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)):
                    ny, nx = y + dy, x + dx
                    if 0 <= ny < h and 0 <= nx < w and filled[ny][nx]:
                        r, g, b, a = grid[ny][nx]
                        wt = 2 if (dx == 0 or dy == 0) else 1
                        sr += r * wt
                        sg += g * wt
                        sb += b * wt
                        sw += wt
                if sw > 0:
                    new_grid[y][x] = (sr // sw, sg // sw, sb // sw, 0)
                    new_filled[y][x] = True
                    changed = True
        grid = new_grid
        filled = new_filled
        if not changed:
            break
    out = Image.new('RGBA', (w, h))
    out.putdata([p for row in grid for p in row])
    return out

def register_custom_tex(name, im):
    im = im.convert('RGBA')
    if im.size != (16, 16):
        im = im.resize((16, 16), Image.NEAREST)
    cls = _classify_alpha(im)
    if cls != 0:
        im = _dilate_transparent_rgb(im)
    custom_tex[name] = (im, cls, 16)
    tex_info[name] = custom_tex[name]
    return custom_tex[name]

def _open_jar_rgba(tex_path):
    p = tex_path if tex_path.startswith('assets/') else f'assets/minecraft/textures/{tex_path}.png'
    if p not in names:
        return None
    return Image.open(io.BytesIO(z.read(p))).convert('RGBA')

def get_tex(name):
    if name in tex_info:
        return tex_info[name]
    if name in custom_tex:
        tex_info[name] = custom_tex[name]
        return tex_info[name]
    im = _open_jar_rgba(name)
    if im is None:
        tex_info[name] = None
        return None
    w, h = im.size
    if h > w and (h % w == 0):
        im = im.crop((0, 0, w, w))
        h = w
    # Preserve native 32x32 sign/hanging_sign/shelf/tentacle textures (except lava_flow used in fixed 16x16 fluid grid)
    if w == 32 and h == 32 and name != 'block/lava_flow':
        sz = 32
    else:
        sz = 16
        if im.size != (16, 16):
            im = im.resize((16, 16), Image.BOX if w > 16 else Image.NEAREST)
    cls = _classify_alpha(im)
    if cls != 0:
        im = _dilate_transparent_rgb(im)
    tex_info[name] = (im, cls, sz)
    return tex_info[name]

tex_index = {}
def tex_id(name):
    if name not in tex_index:
        tex_index[name] = len(tex_index)
    return tex_index[name]

# ---------------------------------------------------------------- geometry
DIRS = ['down', 'up', 'north', 'south', 'west', 'east']
DVEC = [(0, -1, 0), (0, 1, 0), (0, 0, -1), (0, 0, 1), (-1, 0, 0), (1, 0, 0)]
VEC_TO_DIR = {DVEC[i]: DIRS[i] for i in range(6)}

def face_verts(d, f, t):
    x1, y1, z1 = f
    x2, y2, z2 = t
    if d == 'down':
        return [(x1, y1, z2), (x1, y1, z1), (x2, y1, z1), (x2, y1, z2)]
    if d == 'up':
        return [(x1, y2, z1), (x1, y2, z2), (x2, y2, z2), (x2, y2, z1)]
    if d == 'north':
        return [(x2, y2, z1), (x2, y1, z1), (x1, y1, z1), (x1, y2, z1)]
    if d == 'south':
        return [(x1, y2, z2), (x1, y1, z2), (x2, y1, z2), (x2, y2, z2)]
    if d == 'west':
        return [(x1, y2, z1), (x1, y1, z1), (x1, y1, z2), (x1, y2, z2)]
    if d == 'east':
        return [(x2, y2, z2), (x2, y1, z2), (x2, y1, z1), (x2, y2, z1)]

def default_uv(d, f, t):
    x1, y1, z1 = f
    x2, y2, z2 = t
    if d == 'down':  return [x1, 16 - z2, x2, 16 - z1]
    if d == 'up':    return [x1, z1, x2, z2]
    if d == 'north': return [16 - x2, 16 - y2, 16 - x1, 16 - y1]
    if d == 'south': return [x1, 16 - y2, x2, 16 - y1]
    if d == 'west':  return [z1, 16 - y2, z2, 16 - y1]
    if d == 'east':  return [16 - z2, 16 - y2, 16 - z1, 16 - y1]

def rot_point_elem(p, origin, axis, ang, rescale):
    a = math.radians(ang)
    c, s = math.cos(a), math.sin(a)
    x, y, z = (p[0] - origin[0], p[1] - origin[1], p[2] - origin[2])
    if axis == 'x':
        y, z = y * c - z * s, y * s + z * c
    elif axis == 'y':
        x, z = x * c + z * s, -x * s + z * c
    else:
        x, y = x * c - y * s, x * s + y * c
    if rescale:
        k = 1.0 / max(abs(math.cos(a)), 1e-6)
        if axis == 'x': y *= k; z *= k
        elif axis == 'y': x *= k; z *= k
        else: x *= k; y *= k
    return (x + origin[0], y + origin[1], z + origin[2])

def rot_variant(p, rx, ry):
    # Matches Vanilla OctahedralGroup: BLOCK_ROT_X_90 == ROT_90_X_NEG, BLOCK_ROT_Y_90 == ROT_90_Y_NEG
    x, y, z = p[0] - 8, p[1] - 8, p[2] - 8
    if rx:
        a = math.radians(rx); c, s = math.cos(a), math.sin(a)
        y, z = y * c + z * s, -y * s + z * c
    if ry:
        a = math.radians(ry); c, s = math.cos(a), math.sin(a)
        x, z = x * c - z * s, x * s + z * c
    return (x + 8, y + 8, z + 8)

def rot_dir(d, rx, ry):
    v = DVEC[d]
    p = rot_variant((v[0] * 8 + 8, v[1] * 8 + 8, v[2] * 8 + 8), rx, ry)
    v2 = (round((p[0] - 8) / 8), round((p[1] - 8) / 8), round((p[2] - 8) / 8))
    return DVEC.index(v2) if v2 in DVEC else 255

# Exact BlockMath.getFaceTransformation inverse UV matrices for uvlock=true
def _m3_rotx(deg):
    a = math.radians(deg); c, s = round(math.cos(a)), round(math.sin(a))
    return ((1, 0, 0), (0, c, -s), (0, s, c))

def _m3_roty(deg):
    a = math.radians(deg); c, s = round(math.cos(a)), round(math.sin(a))
    return ((c, 0, s), (0, 1, 0), (-s, 0, c))

def _m3_mul(A, B):
    return tuple(tuple(sum(A[i][k] * B[k][j] for k in range(3)) for j in range(3)) for i in range(3))

def _m3_T(A):
    return tuple(tuple(A[j][i] for j in range(3)) for i in range(3))

def _m3_vec(A, v):
    return (A[0][0]*v[0] + A[0][1]*v[1] + A[0][2]*v[2],
            A[1][0]*v[0] + A[1][1]*v[1] + A[1][2]*v[2],
            A[2][0]*v[0] + A[2][1]*v[1] + A[2][2]*v[2])

_L_TO_G = {
    'south': ((1, 0, 0), (0, 1, 0), (0, 0, 1)),
    'east':  _m3_roty(90),
    'west':  _m3_roty(-90),
    'north': _m3_roty(180),
    'up':    _m3_rotx(-90),
    'down':  _m3_rotx(90),
}
_G_TO_L = {k: _m3_T(v) for k, v in _L_TO_G.items()}
_UVLOCK_CACHE = {}

def uvlock_transform(dname, rx, ry, u, v):
    rx_m, ry_m = int(rx) % 360, int(ry) % 360
    if rx_m == 0 and ry_m == 0:
        return u, v
    key = (dname, rx_m, ry_m)
    F_inv = _UVLOCK_CACHE.get(key)
    if F_inv is None:
        R_var = _m3_mul(_m3_roty(-ry_m), _m3_rotx(-rx_m))
        M_loc = _m3_mul(R_var, _L_TO_G[dname])
        d_rot = VEC_TO_DIR.get(_m3_vec(M_loc, (0, 0, 1)), dname)
        F_inv = _m3_T(_m3_mul(_G_TO_L[d_rot], M_loc))
        _UVLOCK_CACHE[key] = F_inv
    uc, vc = u / 16.0 - 0.5, v / 16.0 - 0.5
    nx, ny, _ = _m3_vec(F_inv, (uc, vc, 0.0))
    return ((nx + 0.5) * 16.0, (ny + 0.5) * 16.0)

GRASS = (145, 189, 89)
FOLIAGE = (119, 171, 47)
WATER = (63, 118, 228)

def tint_for(block, idx):
    if idx < 0:
        return (255, 255, 255)
    b = block
    if 'spruce_leaves' in b: return (97, 153, 97)
    if 'birch_leaves' in b: return (128, 167, 85)
    if 'leaves' in b or b == 'vine' or ('vine' in b and 'weeping' not in b and 'twisting' not in b): return FOLIAGE
    if b in ('water', 'bubble_column') or 'cauldron' in b: return WATER
    if b == 'lily_pad': return (32, 128, 48)
    if b == 'redstone_wire': return (200, 20, 20)
    if b in ('attached_melon_stem', 'attached_pumpkin_stem', 'melon_stem', 'pumpkin_stem'): return (224, 199, 25)
    return GRASS

def _ensure_chest_textures(variant):
    front_k = f'__builtin/chest_{variant}_front'
    if front_k in custom_tex:
        return {k: f'__builtin/chest_{variant}_{k}' for k in ('top', 'bottom', 'front', 'side', 'latch')}
    im = _open_jar_rgba(f'entity/chest/{variant}')
    if im is None:
        return None
    # 64x64 entity chest atlas: compose lid (height 5) + base (height 10) into crisp 16x16 face tiles
    def make_side(lx, bx):
        tile = Image.new('RGBA', (16, 16), (0, 0, 0, 0))
        lid = im.crop((lx, 14, lx + 14, 19)).resize((16, 6), Image.NEAREST)
        base = im.crop((bx, 33, bx + 14, 43)).resize((16, 10), Image.NEAREST)
        tile.paste(lid, (0, 0))
        tile.paste(base, (0, 6))
        return tile
    top_im = im.crop((14, 0, 28, 14)).resize((16, 16), Image.NEAREST)
    bot_im = im.crop((28, 19, 42, 33)).resize((16, 16), Image.NEAREST)
    front_im = make_side(14, 14)
    side_im = make_side(0, 0)
    latch_im = im.crop((1, 1, 3, 5)).resize((16, 16), Image.NEAREST)
    register_custom_tex(f'__builtin/chest_{variant}_top', top_im)
    register_custom_tex(f'__builtin/chest_{variant}_bottom', bot_im)
    register_custom_tex(f'__builtin/chest_{variant}_front', front_im)
    register_custom_tex(f'__builtin/chest_{variant}_side', side_im)
    register_custom_tex(f'__builtin/chest_{variant}_latch', latch_im)
    return {k: f'__builtin/chest_{variant}_{k}' for k in ('top', 'bottom', 'front', 'side', 'latch')}

def _ensure_skull_textures(variant):
    front_k = f'__builtin/skull_{variant}_front'
    if front_k in custom_tex:
        return {k: f'__builtin/skull_{variant}_{k}' for k in ('front', 'side', 'top', 'bottom')}
    tex_map = {
        'skeleton': ('entity/skeleton/skeleton', 8, 8, 8, 8),
        'wither_skeleton': ('entity/skeleton/wither_skeleton', 8, 8, 8, 8),
        'zombie': ('entity/zombie/zombie', 8, 8, 8, 8),
        'creeper': ('entity/creeper/creeper', 8, 8, 8, 8),
        'player': ('entity/player/wide/steve', 8, 8, 8, 8),
        'piglin': ('entity/piglin/piglin', 8, 8, 8, 8),
    }
    if variant not in tex_map:
        return None
    tpath, w, h, d, _ = tex_map[variant]
    im = _open_jar_rgba(tpath)
    if im is None:
        return None
    def crop8(x, y):
        return im.crop((x, y, x + 8, y + 8)).resize((16, 16), Image.NEAREST)
    register_custom_tex(f'__builtin/skull_{variant}_top', crop8(8, 0))
    register_custom_tex(f'__builtin/skull_{variant}_bottom', crop8(16, 0))
    register_custom_tex(f'__builtin/skull_{variant}_front', crop8(8, 8))
    register_custom_tex(f'__builtin/skull_{variant}_side', crop8(0, 8))
    return {k: f'__builtin/skull_{variant}_{k}' for k in ('front', 'side', 'top', 'bottom')}

def _ensure_pot_textures():
    side_k = '__builtin/decorated_pot_side_c'
    if side_k in custom_tex:
        return {'side': side_k, 'base': '__builtin/decorated_pot_base_c'}
    sim = _open_jar_rgba('entity/decorated_pot/decorated_pot_side')
    bim = _open_jar_rgba('entity/decorated_pot/decorated_pot_base')
    if sim is None:
        return None
    sc = sim.crop((1, 1, 15, 15)).resize((16, 16), Image.NEAREST)
    register_custom_tex(side_k, sc)
    if bim is not None:
        bc = bim.crop((0, 0, 16, 16)).resize((16, 16), Image.NEAREST)
    else:
        bc = sc
    register_custom_tex('__builtin/decorated_pot_base_c', bc)
    return {'side': side_k, 'base': '__builtin/decorated_pot_base_c'}

def _ensure_conduit_tex():
    k = '__builtin/conduit_c'
    if k in custom_tex:
        return k
    im = _open_jar_rgba('entity/conduit/base')
    if im is None:
        return None
    c = im.crop((6, 6, 12, 12)).resize((16, 16), Image.NEAREST)
    register_custom_tex(k, c)
    return k

_COLORS = ['white', 'orange', 'magenta', 'light_blue', 'yellow', 'lime', 'pink', 'gray',
           'light_gray', 'cyan', 'purple', 'blue', 'brown', 'green', 'red', 'black']

def _facing_y_rot(props):
    return {'north': 0, 'east': 90, 'south': 180, 'west': 270}.get(props.get('facing', 'north'), 0)

def _builtin_elements(block, textures, props):
    """Build accurate non-full elements/textures for builtin entity-rendered blocks."""
    props = props or {}
    if block in ('air', 'cave_air', 'void_air', 'barrier', 'light', 'structure_void', 'moving_piston'):
        return None, textures, 0
    part = resolve_tex(textures, textures.get('particle', None) or '')
    tex_out = dict(textures)
    if 'chest' in block:
        var = 'normal'
        if 'ender' in block: var = 'ender'
        elif 'trapped' in block: var = 'trapped'
        elif 'oxidized_copper' in block: var = 'copper_oxidized'
        elif 'weathered_copper' in block: var = 'copper_weathered'
        elif 'exposed_copper' in block: var = 'copper_exposed'
        elif 'copper' in block: var = 'copper'
        ct = _ensure_chest_textures(var) or {}
        if ct:
            tex_out.update(ct)
            t_top, t_bot, t_front, t_side, t_latch = '#top', '#bottom', '#front', '#side', '#latch'
        else:
            if part is None: return None, tex_out, 0
            tex_out['p'] = part
            t_top = t_bot = t_front = t_side = t_latch = '#p'
        ctype = props.get('type', 'single')
        x0 = 0 if ctype == 'right' else 1
        x1 = 16 if ctype == 'left' else 15
        lx0 = 0 if ctype == 'right' else (15 if ctype == 'left' else 7)
        lx1 = 1 if ctype == 'right' else (16 if ctype == 'left' else 9)
        elems = [
            {'from': [x0, 0, 1], 'to': [x1, 14, 15], 'faces': {
                'down': {'texture': t_bot}, 'up': {'texture': t_top},
                'north': {'texture': t_front}, 'south': {'texture': t_side},
                'west': {'texture': t_side}, 'east': {'texture': t_side},
            }},
            {'from': [lx0, 7, 0], 'to': [lx1, 11, 1], 'faces': {
                d: {'texture': t_latch} for d in DIRS
            }},
        ]
        return elems, tex_out, _facing_y_rot(props)

    if block.endswith('_banner'):
        color = next((c for c in _COLORS if block.startswith(c + '_')), 'white')
        wool = f'block/{color}_wool'
        tex_out['wool'] = wool
        tex_out['wood'] = 'block/oak_planks'
        if block.endswith('_wall_banner'):
            elems = [
                {'from': [1, 13, 14], 'to': [15, 15, 16], 'faces': {d: {'texture': '#wood'} for d in DIRS}},
                {'from': [1, 0, 14.5], 'to': [15, 14, 15.5], 'faces': {d: {'texture': '#wool'} for d in DIRS}},
            ]
            return elems, tex_out, _facing_y_rot(props)
        ang = -(int(props.get('rotation', '0')) * 22.5)
        elems = [
            {'from': [7, 0, 7], 'to': [9, 16, 9], 'faces': {d: {'texture': '#wood'} for d in DIRS}},
            {'from': [1, 14, 7], 'to': [15, 16, 9],
             'rotation': {'origin': [8, 8, 8], 'axis': 'y', 'angle': ang},
             'faces': {d: {'texture': '#wool'} for d in DIRS}},
            {'from': [1, 1, 6], 'to': [15, 15, 7],
             'rotation': {'origin': [8, 8, 8], 'axis': 'y', 'angle': ang},
             'faces': {d: {'texture': '#wool'} for d in DIRS}},
        ]
        return elems, tex_out, 0

    if block.endswith('_skull') or block.endswith('_head') or block.endswith('_wall_skull') or block.endswith('_wall_head'):
        var = 'skeleton'
        for k in ('wither_skeleton', 'skeleton', 'zombie', 'creeper', 'player', 'piglin'):
            if block.startswith(k):
                var = k
                break
        st = _ensure_skull_textures(var)
        if st:
            tex_out.update(st)
            faces = {'north': {'texture': '#front'}, 'south': {'texture': '#side'},
                     'west': {'texture': '#side'}, 'east': {'texture': '#side'},
                     'up': {'texture': '#top'}, 'down': {'texture': '#bottom'}}
        else:
            tex_out['p'] = part or 'block/bone_block_side'
            faces = {d: {'texture': '#p'} for d in DIRS}
        if '_wall_' in block:
            elems = [{'from': [4, 4, 8], 'to': [12, 12, 16], 'faces': faces}]
            return elems, tex_out, _facing_y_rot(props)
        ang = -(int(props.get('rotation', '0')) * 22.5)
        elems = [{'from': [4, 0, 4], 'to': [12, 8, 12],
                  'rotation': {'origin': [8, 4, 8], 'axis': 'y', 'angle': ang},
                  'faces': faces}]
        return elems, tex_out, 0

    if block == 'decorated_pot':
        pt = _ensure_pot_textures()
        if pt:
            tex_out.update(pt)
            tb, ts = '#base', '#side'
        else:
            tex_out['p'] = part or 'block/terracotta'
            tb = ts = '#p'
        elems = [
            {'from': [1, 0, 1], 'to': [15, 14, 15], 'faces': {
                'down': {'texture': tb}, 'up': {'texture': tb},
                'north': {'texture': ts}, 'south': {'texture': ts},
                'west': {'texture': ts}, 'east': {'texture': ts},
            }},
            {'from': [4, 14, 4], 'to': [12, 16, 12], 'faces': {d: {'texture': tb} for d in DIRS}},
        ]
        return elems, tex_out, _facing_y_rot(props)

    if block == 'conduit':
        ct = _ensure_conduit_tex() or part
        if ct is None: return None, tex_out, 0
        tex_out['p'] = ct
        return [{'from': [5, 5, 5], 'to': [11, 11, 11], 'faces': {d: {'texture': '#p'} for d in DIRS}}], tex_out, 0

    if 'copper_golem_statue' in block:
        if part is None: return None, tex_out, 0
        tex_out['p'] = part
        return [
            {'from': [4, 0, 5], 'to': [12, 10, 11], 'faces': {d: {'texture': '#p'} for d in DIRS}},
            {'from': [4, 10, 4], 'to': [12, 15, 12], 'faces': {d: {'texture': '#p'} for d in DIRS}},
        ], tex_out, _facing_y_rot(props)

    if block == 'end_portal':
        tex_out['p'] = 'block/obsidian'
        return [{'from': [0, 11, 0], 'to': [16, 12, 16], 'faces': {d: {'texture': '#p'} for d in DIRS}}], tex_out, 0

    if block == 'end_gateway':
        tex_out['p'] = part or 'block/obsidian'
        return [{'from': [0, 0, 0], 'to': [16, 16, 16], 'faces': {d: {'texture': '#p'} for d in DIRS}}], tex_out, 0

    if block.endswith('shulker_box'):
        if part is None: return None, tex_out, 0
        tex_out['p'] = part
        return [{'from': [0, 0, 0], 'to': [16, 16, 16], 'faces': {d: {'texture': '#p'} for d in DIRS}}], tex_out, 0

    h = 9 if block.endswith('_bed') else 16
    if part is None: return None, tex_out, 0
    tex_out['p'] = part
    return [{'from': [0, 0, 0], 'to': [16, h, 16], 'faces': {d: {'texture': '#p'} for d in DIRS}}], tex_out, 0

def bake_model(block, model_name, rx=0, ry=0, uvlock=False, props=None):
    """-> list of quads: dict(verts[4]=(x,y,z,u,v), cull, cls, shade, tint, tex)"""
    elements, textures = resolve_model(model_name)
    quads = []
    if elements is None:
        elements, textures, extra_ry = _builtin_elements(block, textures, props)
        if elements is None:
            return quads
        ry = (ry + extra_ry) % 360
    for el in elements:
        f, t = el['from'], el['to']
        rot = el.get('rotation')
        for dname, face in el.get('faces', {}).items():
            if dname not in DIRS:
                continue
            tname = resolve_tex(textures, face.get('texture', ''))
            if tname is None:
                continue
            ti = get_tex(tname)
            if ti is None:
                continue
            uv = face.get('uv') or default_uv(dname, f, t)
            u1, v1, u2, v2 = uv
            corners = [(u1, v1), (u1, v2), (u2, v2), (u2, v1)]
            r = (face.get('rotation', 0) // 90) % 4
            corners = corners[r:] + corners[:r] if r else corners
            if uvlock and (rx or ry):
                corners = [uvlock_transform(dname, rx, ry, cu, cv) for (cu, cv) in corners]
            verts = face_verts(dname, f, t)
            vv = []
            for p in verts:
                if rot:
                    if 'axis' in rot:
                        p = rot_point_elem(p, rot['origin'], rot['axis'], rot['angle'], rot.get('rescale', False))
                    else:
                        org = rot.get('origin', [8, 8, 8])
                        for ax in ('x', 'y', 'z'):
                            if rot.get(ax):
                                p = rot_point_elem(p, org, ax, rot[ax], False)
                if rx or ry:
                    p = rot_variant(p, rx, ry)
                vv.append(p)
            cf = face.get('cullface')
            cull = 255
            if cf in DIRS:
                cull = rot_dir(DIRS.index(cf), rx, ry)
            # normal -> shade
            ax, ay, az = [vv[1][i] - vv[0][i] for i in range(3)]
            bx, by, bz = [vv[2][i] - vv[1][i] for i in range(3)]
            nx, ny, nz = ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx
            ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1
            nx, ny, nz = nx / ln, ny / ln, nz / ln
            side = abs(nz) / (abs(nx) + abs(nz) + 1e-9)
            side_shade = 0.6 + 0.2 * side
            if ny > 0: shade = side_shade + (1.0 - side_shade) * ny
            else: shade = side_shade + (0.5 - side_shade) * (-ny)
            if abs(ny) >= abs(nx) and abs(ny) >= abs(nz):
                q_dir = 1 if ny >= 0 else 0
            elif abs(nz) >= abs(nx):
                q_dir = 3 if nz >= 0 else 2
            else:
                q_dir = 5 if nx >= 0 else 4
            tint = tint_for(block, face.get('tintindex', -1))
            quads.append({'verts': [(vv[i][0], vv[i][1], vv[i][2], corners[i][0], corners[i][1]) for i in range(4)],
                          'cull': cull, 'cls': ti[1], 'shade': shade, 'dir': q_dir, 'tint': tint, 'tex': tname})
    return quads

# ---------------------------------------------------------------- blockstates
def parse_key(k):
    d = {}
    if not k:
        return d
    for kv in k.split(','):
        a, _, b = kv.partition('=')
        d[a] = b
    return d

def first(v):
    return v[0] if isinstance(v, list) else v

def when_match(cond, props):
    if 'OR' in cond:
        return any(when_match(c, props) for c in cond['OR'])
    if 'AND' in cond:
        return all(when_match(c, props) for c in cond['AND'])
    for k, val in cond.items():
        val_s = str(val).lower() if isinstance(val, bool) else str(val)
        allowed = val_s.split('|')
        if props.get(k) not in allowed:
            return False
    return True

def state_models(block, props):
    """-> list of (model, rx, ry, uvlock)"""
    bs = read_json('assets/minecraft/blockstates/%s.json' % block)
    if bs is None:
        return []
    out = []
    if 'variants' in bs:
        best = None
        for k, v in bs['variants'].items():
            kp = parse_key(k)
            if all(props.get(a) == b for a, b in kp.items()):
                if best is None or len(kp) > best[0]:
                    best = (len(kp), v)
        if best:
            e = first(best[1])
            out.append((e['model'], e.get('x', 0), e.get('y', 0), bool(e.get('uvlock', False))))
    if 'multipart' in bs:
        for part in bs['multipart']:
            if 'when' in part and not when_match(part['when'], props):
                continue
            e = first(part['apply'])
            out.append((e['model'], e.get('x', 0), e.get('y', 0), bool(e.get('uvlock', False))))
    return out

# ---------------------------------------------------------------- vanilla shapes
VANILLA_SHAPES_PATH = os.path.join(OUT, 'vanilla_shapes.json')
if not os.path.exists(VANILLA_SHAPES_PATH):
    raise FileNotFoundError(f'Missing {VANILLA_SHAPES_PATH}; compile and run mc_native/tools/DumpShapes.java first')
vanilla_shapes = json.load(open(VANILLA_SHAPES_PATH, encoding='utf-8'))
vanilla_states = vanilla_shapes['states']

FLUID_NAMES = {'seagrass', 'tall_seagrass', 'kelp', 'kelp_plant', 'bubble_column'}

blocks = json.load(open(os.path.join(REPORTS, 'blocks.json'), encoding='utf-8'))
max_id = 0
for b in blocks.values():
    for s in b['states']:
        max_id = max(max_id, s['id'])
n_states = max_id + 1
assert vanilla_shapes['n_states'] == n_states, f"vanilla_shapes n_states {vanilla_shapes['n_states']} != blocks.json {n_states}"

block_names = []
model_table = {}     # key -> id
models = []          # list of dict
state_model = [0xFFFFFFFF] * n_states
state_name = [0] * n_states
state_fluid = [0] * n_states
state_level = [0] * n_states

fence_tall_blocks = set()
offset_blocks_seen = {}
invis_solid_blocks = set()

for full_name, b in blocks.items():
    name = strip_ns(full_name)
    block_names.append(name)
    nid = len(block_names) - 1
    for s in b['states']:
        sid = s['id']
        props = s.get('properties', {})
        vinfo = vanilla_states[sid]
        assert vinfo['name'] == name, f"state {sid} name mismatch: vanilla={vinfo['name']} vs blocks.json={name}"
        vcboxes = [tuple(float(x) for x in box) for box in vinfo['boxes']]
        assert len(vcboxes) <= 255, f"state {sid} ({name}) has {len(vcboxes)} > 255 boxes"
        voff = float(vinfo.get('offset_xz', 0.0))

        state_name[sid] = nid
        if name in ('water', 'lava'):
            state_fluid[sid] = 1 if name == 'water' else 2
            state_level[sid] = int(props.get('level', '0'))
        elif props.get('waterlogged') == 'true' or name in FLUID_NAMES:
            state_fluid[sid] = 1
            state_level[sid] = 0
        quads = []
        for (mname, rx, ry, uvlock) in state_models(name, props):
            quads += bake_model(name, mname, rx, ry, uvlock, props)
        if not quads and not vcboxes:
            continue
        # bbox, occlusion mask
        occl = 0
        if quads:
            xs = [v[0] for q in quads for v in q['verts']]
            ys = [v[1] for q in quads for v in q['verts']]
            zs = [v[2] for q in quads for v in q['verts']]
            bbox = (min(xs) / 16, min(ys) / 16, min(zs) / 16, max(xs) / 16, max(ys) / 16, max(zs) / 16)
            is_full_cube = (min(xs) < 1e-3 and min(ys) < 1e-3 and min(zs) < 1e-3 and
                            max(xs) > 15.999 and max(ys) > 15.999 and max(zs) > 15.999)
            non_occluding = (
                name.endswith(('_door', '_trapdoor', '_stairs', '_bed', '_banner', '_wall_banner',
                               '_skull', '_wall_skull', '_head', '_wall_head', 'shulker_box', '_chest',
                               '_copper_golem_statue')) or
                name in ('chest', 'trapped_chest', 'ender_chest', 'copper_chest', 'decorated_pot',
                         'conduit', 'end_portal', 'end_gateway', 'copper_golem_statue', 'spawner',
                         'trial_spawner', 'vault', 'composter', 'cauldron', 'water_cauldron',
                         'lava_cauldron', 'powder_snow_cauldron', 'hopper', 'lectern', 'stonecutter',
                         'scaffolding', 'mangrove_roots', 'muddy_mangrove_roots', 'pale_moss_carpet') or
                'pane' in name or 'fence' in name or name.endswith('_slab') and props.get('type') != 'double' or
                props.get('waterlogged') == 'true'
            )
            if is_full_cube and not non_occluding:
                for q in quads:
                    if q['cls'] != 0:
                        continue
                    vs = q['verts']
                    for d in range(6):
                        target = 16 if d in (1, 3, 5) else 0
                        axis_of = {0: 1, 1: 1, 2: 2, 3: 2, 4: 0, 5: 0}[d]
                        pos = [v[axis_of] for v in vs]
                        if all(abs(p - target) < 1e-3 for p in pos):
                            oth = [i for i in range(3) if i != axis_of]
                            lo0, hi0 = min(v[oth[0]] for v in vs), max(v[oth[0]] for v in vs)
                            lo1, hi1 = min(v[oth[1]] for v in vs), max(v[oth[1]] for v in vs)
                            if lo0 < 1e-3 and lo1 < 1e-3 and hi0 > 15.999 and hi1 > 15.999:
                                occl |= 1 << d
        else:
            bbox = (0.0, 0.0, 0.0, 1.0, 1.0, 1.0)
            invis_solid_blocks.add(name)

        cboxes = vcboxes
        nocoll = (len(cboxes) == 0)
        fence_tall = any(box[4] > 1.49 for box in cboxes)
        if fence_tall:
            fence_tall_blocks.add(name)
        scaff_flag = 0
        if name == 'scaffolding':
            scaff_flag = 16
            if props.get('bottom') == 'true' and int(props.get('distance', '0')) != 0:
                scaff_flag |= 32
        if abs(voff - 0.25) < 1e-4:
            offset_flag = 4
            offset_blocks_seen[name] = voff
        elif abs(voff - 0.125) < 1e-4:
            offset_flag = 8
            offset_blocks_seen[name] = voff
        else:
            assert voff == 0.0, f"Unexpected offset_xz {voff} on state {sid} ({name})"
            offset_flag = 0

        key = (tuple((tuple(q['verts']), q['cull'], q['cls'], round(q['shade'], 3), q['tint'], q['tex']) for q in quads),
               nocoll, fence_tall, offset_flag, scaff_flag, occl, tuple(cboxes))
        mid = model_table.get(key)
        if mid is None:
            mid = len(models)
            model_table[key] = mid
            models.append({'quads': quads, 'bbox': bbox, 'cboxes': cboxes,
                           'nocoll': nocoll, 'fence_tall': fence_tall,
                           'offset_flag': offset_flag, 'scaff_flag': scaff_flag, 'occl': occl})
        state_model[sid] = mid

assert all(n.endswith(('_fence', '_wall', '_fence_gate')) for n in fence_tall_blocks), \
    f"Unexpected fence_tall blocks: {[n for n in sorted(fence_tall_blocks) if not n.endswith(('_fence', '_wall', '_fence_gate'))]}"

# fluid textures
for t in ('block/water_still', 'block/lava_still', 'block/water_flow', 'block/lava_flow'):
    get_tex(t)
    tex_id(t)
for m in models:
    for q in m['quads']:
        tex_id(q['tex'])

# item textures
for n in names:
    if n.startswith('assets/minecraft/textures/item/') and n.endswith('.png'):
        tex_name = n[len('assets/minecraft/textures/'):-4]
        if get_tex(tex_name) is not None:
            tex_id(tex_name)

# ---------------------------------------------------------------- atlas
# Pack 16x16 tiles first (COLS=32, preserving fluid indices 0..3 for mesher.hpp), then 32x32 tiles below
COLS = 32
aw = COLS * 16
tiles16 = [name for name in tex_index if (get_tex(name) or (None, 0, 16))[2] == 16]
tiles32 = [name for name in tex_index if (get_tex(name) or (None, 0, 16))[2] == 32]
rows16 = (len(tiles16) + COLS - 1) // COLS
cols32 = COLS // 2
rows32 = (len(tiles32) + cols32 - 1) // cols32
ah = rows16 * 16 + rows32 * 32
atlas = Image.new('RGBA', (aw, ah), (0, 0, 0, 0))
tex_rect = {}  # name -> (ox, oy, sz)
for i, name in enumerate(tiles16):
    ox, oy = (i % COLS) * 16, (i // COLS) * 16
    tex_rect[name] = (ox, oy, 16)
    ti = get_tex(name)
    if ti:
        atlas.paste(ti[0], (ox, oy))
y32_base = rows16 * 16
for i, name in enumerate(tiles32):
    ox, oy = (i % cols32) * 32, y32_base + (i // cols32) * 32
    tex_rect[name] = (ox, oy, 32)
    ti = get_tex(name)
    if ti:
        atlas.paste(ti[0], (ox, oy))
n_tiles = len(tex_rect)
with open(os.path.join(OUT, 'atlas.rgba'), 'wb') as f:
    f.write(struct.pack('<II', aw, ah))
    f.write(atlas.tobytes())
atlas.save(os.path.join(OUT, 'atlas_preview.png'))

def uv_to_atlas(tex, u, v):
    ox, oy, sz = tex_rect[tex]
    scale = sz / 16.0
    eps = 0.02 * scale
    px = ox + min(max(u * scale, eps), sz - eps)
    py = oy + min(max(v * scale, eps), sz - eps)
    return px / aw, py / ah

# ---------------------------------------------------------------- blocks.bin
with open(os.path.join(OUT, 'blocks.bin'), 'wb') as f:
    f.write(b'MCB2')
    f.write(struct.pack('<IIII', n_states, len(models), len(block_names), COLS))
    f.write(struct.pack('<IIII', aw, ah, tex_index['block/water_still'], tex_index['block/lava_still']))
    for n in block_names:
        nb = n.encode()
        f.write(struct.pack('<B', len(nb)) + nb)
    for m in models:
        flags = (1 if m['nocoll'] else 0) | (2 if m['fence_tall'] else 0) | m['offset_flag'] | m['scaff_flag']
        f.write(struct.pack('<BBH', flags, m['occl'], len(m['quads'])))
        cbs = m.get('cboxes', [])
        f.write(struct.pack('<B', len(cbs)))
        for cb in cbs:
            f.write(struct.pack('<6f', *cb))
        for q in m['quads']:
            f.write(struct.pack('<BBBB', q['cull'], q['cls'], int(q['shade'] * 255), q.get('dir', 1)))
            f.write(struct.pack('<BBBB', q['tint'][0], q['tint'][1], q['tint'][2], 0))
            for (x, y, zz, u, v) in q['verts']:
                au, av = uv_to_atlas(q['tex'], u, v)
                f.write(struct.pack('<5f', x / 16, y / 16, zz / 16, au, av))
    for sid in range(n_states):
        f.write(struct.pack('<IHBB', state_model[sid], state_name[sid], state_fluid[sid], state_level[sid]))

# ---------------------------------------------------------------- item_uv.bin
item_names_path = os.path.join(OUT, 'item_names.txt')
if os.path.exists(item_names_path):
    with open(item_names_path, encoding='utf-8') as f:
        item_names = [line.strip() for line in f]
    
    item_to_state_path = os.path.join(OUT, 'item_to_state.bin')
    i2s = []
    if os.path.exists(item_to_state_path):
        with open(item_to_state_path, 'rb') as f:
            raw_i2s = f.read()
            i2s = list(struct.unpack(f'<{len(raw_i2s)//2}H', raw_i2s))
    
    def _rect_uv(tname):
        ox, oy, sz = tex_rect[tname]
        return (ox / aw, oy / ah, (ox + sz) / aw, (oy + sz) / ah)

    item_uvs = []
    for i, iname in enumerate(item_names):
        # 1. Direct item/iname
        t = f'item/{iname}'
        if t in tex_rect:
            item_uvs.append(_rect_uv(t))
            continue

        # 2. Try item json model
        t_found = None
        ij_path = f'assets/minecraft/items/{iname}.json'
        if ij_path in names:
            try:
                ij = read_json(ij_path)
                m = ij.get('model', {})
                if m.get('type') == 'minecraft:model':
                    mname = m.get('model', '').replace('minecraft:', '')
                    if mname:
                        el, tx = resolve_model(mname)
                        for tk in ('layer0', 'texture', 'particle', 'all', 'top'):
                            if tk in tx:
                                res_t = resolve_tex(tx, tx[tk])
                                if res_t and res_t in tex_rect:
                                    t_found = res_t
                                    break
            except Exception:
                pass

        if t_found and t_found in tex_rect:
            item_uvs.append(_rect_uv(t_found))
            continue

        # 3. Direct block/iname
        tb = f'block/{iname}'
        if tb in tex_rect:
            item_uvs.append(_rect_uv(tb))
            continue

        # 4. Fallback to block model quad
        st = i2s[i] if i < len(i2s) else 0
        if st > 0 and st < len(state_model):
            mid = state_model[st]
            if mid < len(models) and models[mid]['quads']:
                q = models[mid]['quads'][0]
                u_coords = [v[3] for v in q['verts']]
                v_coords = [v[4] for v in q['verts']]
                u1, v1 = uv_to_atlas(q['tex'], min(u_coords), min(v_coords))
                u2, v2 = uv_to_atlas(q['tex'], max(u_coords), max(v_coords))
                item_uvs.append((min(u1, u2), min(v1, v2), max(u1, u2), max(v1, v2)))
                continue

        # Default empty UV
        item_uvs.append((0.0, 0.0, 0.0, 0.0))
        
    with open(os.path.join(OUT, 'item_uv.bin'), 'wb') as f:
        for (u1, v1, u2, v2) in item_uvs:
            f.write(struct.pack('<4f', u1, v1, u2, v2))
    print(f'Wrote item_uv.bin with {len(item_uvs)} items')

# ---------------------------------------------------------------- registry info
info = {'n_states': n_states}
json.dump(info, open(os.path.join(OUT, 'info.json'), 'w'))
print('states', n_states, 'models', len(models), 'textures', n_tiles, 'blocks', len(block_names))
print('fence_tall_count', len(fence_tall_blocks), 'sample:', sorted(fence_tall_blocks)[:10])
print('non_fence_or_wall_tall:', [n for n in sorted(fence_tall_blocks) if not n.endswith(('_fence', '_wall', '_fence_gate'))])
print('offset_blocks_seen', offset_blocks_seen)
print('invis_solid_blocks', sorted(invis_solid_blocks))
