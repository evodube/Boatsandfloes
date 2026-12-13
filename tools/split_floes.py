# Hearthfloat - boats and ice floes that react to your weight.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
#
# Splits a vanilla Skyrim SE ice-floe field mesh (icefloessolid01/02.nif, icefloes01.nif) into one piece per slab, so
# Hearthfloat can tip each slab on its own.
#
# The vanilla meshes hold a whole field of slabs in one shape with one collision. This writes the same field with each
# slab (each connected piece of the ice shape) under its own NiNode, with its own collision: a fixed bhkRigidBody
# holding a bhkConvexVerticesShape around the slab (its convex hull, in the game's ice material). The slush around the
# slabs (the alpha-tested shape) stays on the root as it was, and doesn't move. Pieces too flat for a hull stay on the
# root without collision.
#
#   python tools/split_floes.py <vanilla .nif>... <output folder>
#
# Run from the repo with the vanilla meshes extracted (BSA Browser); the results go in assets/meshes/landscape/ice/.
import os
import struct
import sys

import numpy as np
from scipy.spatial import ConvexHull

HAVOK_SCALE = 69.99  # game units per Havok unit in Skyrim collision data


class Reader:
    def __init__(self, data, pos=0):
        self.b, self.p = data, pos

    def take(self, fmt):
        v = struct.unpack_from('<' + fmt, self.b, self.p)
        self.p += struct.calcsize('<' + fmt)
        return v if len(v) > 1 else v[0]

    def sized(self):
        n = self.take('I')
        s = self.b[self.p:self.p + n]
        self.p += n
        return s

    def short_string(self):
        n = self.b[self.p]
        self.p += 1 + n


def sized(s):
    return struct.pack('<I', len(s)) + s


class Nif:
    def __init__(self, path):
        data = open(path, 'rb').read()
        r = Reader(data)
        while data[r.p] != 0x0A:
            r.p += 1
        r.p += 1
        self.version, _, self.user_version, nblocks, self.bsver = r.take('IBIII')
        assert self.version == 0x14020007 and self.bsver == 100, 'not a Skyrim SE mesh'
        self.export_info_start = r.p
        for _ in range(3):
            r.short_string()
        self.prefix = data[:self.export_info_start]
        self.export_info = data[self.export_info_start:r.p]
        ntypes = r.take('H')
        types = [r.sized().decode('latin1') for _ in range(ntypes)]
        idx = [r.take('H') for _ in range(nblocks)]
        sizes = [r.take('I') for _ in range(nblocks)]
        nstr = r.take('I')
        r.take('I')
        self.strings = [r.sized() for _ in range(nstr)]
        ngroups = r.take('I')
        r.p += 4 * ngroups
        self.blocks = []
        for i in range(nblocks):
            self.blocks.append([types[idx[i]], data[r.p:r.p + sizes[i]]])
            r.p += sizes[i]
        self.footer = data[r.p:]

    def string(self, i):
        return self.strings[i].decode('latin1') if 0 <= i < len(self.strings) else ''


# ---- reading and rewriting the blocks we keep (their references are renumbered)

def parse_av(b):
    """NiObjectNET + NiAVObject (SSE): returns fields and where the object ends."""
    r = Reader(b)
    name = r.take('i')
    nex = r.take('I')
    extra = [r.take('i') for _ in range(nex)]
    controller = r.take('i')
    flags = r.take('I')
    trans = r.take('3f')
    rot = r.take('9f')
    scale = r.take('f')
    collision = r.take('i')
    return dict(name=name, extra=extra, controller=controller, flags=flags, trans=list(trans), rot=list(rot), scale=scale,
                collision=collision), r.p


def write_av(f):
    out = struct.pack('<iI', f['name'], len(f['extra'])) + b''.join(struct.pack('<i', e) for e in f['extra'])
    out += struct.pack('<iI', f['controller'], f['flags'])
    out += struct.pack('<3f', *f['trans']) + struct.pack('<9f', *f['rot']) + struct.pack('<f', f['scale'])
    out += struct.pack('<i', f['collision'])
    return out


def parse_node(b):
    f, p = parse_av(b)
    r = Reader(b, p)
    f['children'] = [r.take('i') for _ in range(r.take('I'))]
    f['effects'] = [r.take('i') for _ in range(r.take('I'))]
    f['tail'] = b[r.p:]
    return f


def write_node(f):
    out = write_av(f)
    out += struct.pack('<I', len(f['children'])) + b''.join(struct.pack('<i', c) for c in f['children'])
    out += struct.pack('<I', len(f['effects'])) + b''.join(struct.pack('<i', e) for e in f['effects'])
    return out + f.get('tail', b'')


def parse_trishape(b):
    f, p = parse_av(b)
    r = Reader(b, p)
    f['sphere'] = list(r.take('4f'))
    f['skin'], f['shader'], f['alpha'] = r.take('3i')
    f['desc'] = r.take('Q')
    ntri = r.take('H')
    nverts = r.take('H')
    dsize = r.take('I')
    vsize = (f['desc'] & 0xF) * 4
    assert dsize == nverts * vsize + ntri * 6, 'unexpected data size'  # vertices and triangles together
    f['vsize'] = vsize
    f['verts'] = [b[r.p + i * vsize:r.p + (i + 1) * vsize] for i in range(nverts)]
    r.p += nverts * vsize
    f['tris'] = [r.take('3H') for _ in range(ntri)]
    f['tail'] = b[r.p:]  # SSE particle data size (0) and anything after
    return f


def write_trishape(f):
    out = write_av(f)
    out += struct.pack('<4f', *f['sphere']) + struct.pack('<3i', f['skin'], f['shader'], f['alpha'])
    out += struct.pack('<QHHI', f['desc'], len(f['tris']), len(f['verts']), len(f['verts']) * f['vsize'] + len(f['tris']) * 6)
    out += b''.join(f['verts']) + b''.join(struct.pack('<3H', *t) for t in f['tris'])
    return out + f['tail']


def remap_net_header(b, remap, offset=0):
    """Renumbers the extra data and controller references of an NiObjectNET starting at `offset`."""
    r = Reader(b, offset + 4)
    nex = r.take('I')
    out = bytearray(b)
    for k in range(nex):
        o = offset + 8 + 4 * k
        struct.pack_into('<i', out, o, remap(struct.unpack_from('<i', b, o)[0]))
    o = offset + 8 + 4 * nex
    struct.pack_into('<i', out, o, remap(struct.unpack_from('<i', b, o)[0]))
    return bytes(out), o + 4


def position(vbytes):
    return struct.unpack_from('<3f', vbytes, 0)  # SSE: positions are always full floats


def mat_vec(m, v):
    return [m[0] * v[0] + m[1] * v[1] + m[2] * v[2], m[3] * v[0] + m[4] * v[1] + m[5] * v[2], m[6] * v[0] + m[7] * v[1] + m[8] * v[2]]


# ---- splitting a shape into its connected pieces

def pieces(shape):
    weld = {}
    ids = []
    for v in shape['verts']:
        p = position(v)
        ids.append(weld.setdefault((round(p[0], 2), round(p[1], 2), round(p[2], 2)), len(weld)))
    parent = list(range(len(weld)))

    def find(a):
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    for a, b, c in shape['tris']:
        ra, rb, rc = find(ids[a]), find(ids[b]), find(ids[c])
        parent[rb] = ra
        parent[rc] = ra
    groups = {}
    for t in shape['tris']:
        groups.setdefault(find(ids[t[0]]), []).append(t)
    return list(groups.values())


def hull_planes(points):
    """Convex hull of points (Havok units): its corners and its face planes (outward normal, -distance)."""
    pts = np.asarray(points, dtype=float)
    hull = ConvexHull(pts)
    planes = []
    for eq in hull.equations:
        n = eq[:3] / np.linalg.norm(eq[:3])
        d = eq[3] / np.linalg.norm(eq[:3])
        if not any(np.allclose(n, q[:3], atol=1e-4) and abs(d - q[3]) < 1e-4 for q in planes):
            planes.append(np.array([n[0], n[1], n[2], d]))
    return pts[hull.vertices], planes


# ---- the split

def split(path, out_path):
    nif = Nif(path)
    blocks = nif.blocks
    root = parse_node(blocks[0][1])
    assert blocks[0][0] == 'BSFadeNode', 'root is not a BSFadeNode'

    shapes = [c for c in root['children'] if c >= 0 and blocks[c][0] == 'BSTriShape']
    ice = [c for c in shapes if parse_trishape(blocks[c][1])['alpha'] < 0]
    slush = [c for c in shapes if c not in ice]
    assert ice, 'no ice shape'

    # the collision we replace: its rigid body's settings, its collision object's flags, the ice material
    col = blocks[root['collision']][1]
    co_flags = struct.unpack_from('<H', col, 4)[0]
    body_index = struct.unpack_from('<i', col, 6)[0]
    body_bytes = blocks[body_index][1]
    material = None
    for t, b in blocks:
        if t == 'bhkCompressedMeshShapeData':
            o = 4 * 4 + 4 + 32 + 2
            for _ in range(3):
                o += 4 + 4 * struct.unpack_from('<I', b, o)[0]
            if struct.unpack_from('<I', b, o)[0]:
                material = struct.unpack_from('<I', b, o + 4)[0]
    assert material is not None, 'no collision material'

    # the blocks kept as they are (renumbered): the root's extra data, the slush shapes and their properties
    keep = [0] + [e for e in root['extra'] if e >= 0] + slush
    for s in slush + ice:
        f = parse_trishape(blocks[s][1])
        for ref in (f['shader'], f['alpha']):
            if ref >= 0 and ref not in keep:
                keep.append(ref)
                if blocks[ref][0] == 'BSLightingShaderProperty':
                    tex = struct.unpack_from('<i', blocks[ref][1], LIGHTING_TEXSET_OFFSET(blocks[ref][1]))[0]
                    if tex >= 0 and tex not in keep:
                        keep.append(tex)
    new_index = {old: i for i, old in enumerate(keep)}
    remap = lambda r: new_index.get(r, -1) if r >= 0 else r

    out_blocks = [None] * len(keep)
    strings = list(nif.strings)

    def add_string(s):
        strings.append(s.encode('latin1'))
        return len(strings) - 1

    def add_block(t, data):
        out_blocks.append([t, data])
        return len(out_blocks) - 1

    for old in keep[1:]:
        t, b = blocks[old]
        if t == 'BSTriShape':
            f = parse_trishape(b)
            f['extra'] = [remap(e) for e in f['extra']]
            f['controller'] = remap(f['controller'])
            f['collision'] = -1
            f['skin'], f['shader'], f['alpha'] = remap(f['skin']), remap(f['shader']), remap(f['alpha'])
            b = write_trishape(f)
        elif t == 'BSLightingShaderProperty':
            b, _ = remap_net_header(b, remap, offset=4)
            o = LIGHTING_TEXSET_OFFSET(b)
            b = bytearray(b)
            struct.pack_into('<i', b, o, remap(struct.unpack_from('<i', b, o)[0]))
            b = bytes(b)
        elif t == 'NiAlphaProperty':
            b, _ = remap_net_header(b, remap)
        elif t in ('BSXFlags', 'BSShaderTextureSet'):
            pass
        else:
            raise SystemExit(f'{t}: no renumbering written for this block type')
        out_blocks[new_index[old]] = [t, b]

    children = [remap(s) for s in slush]
    made, flat = 0, 0
    for s in ice:
        f = parse_trishape(blocks[s][1])
        R, t, sc = f['rot'], f['trans'], f['scale']
        for n, tris in enumerate(pieces(f)):
            used = sorted({i for tri in tris for i in tri})
            renum = {old: k for k, old in enumerate(used)}
            world = [[mat_vec(R, [x * sc for x in position(f['verts'][i])])[k] + t[k] for k in range(3)] for i in used]
            lo = [min(p[k] for p in world) for k in range(3)]
            hi = [max(p[k] for p in world) for k in range(3)]
            centre = [(lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, 0.0]

            piece = dict(f)
            piece['verts'] = [f['verts'][i] for i in used]
            piece['tris'] = [tuple(renum[i] for i in tri) for tri in tris]
            piece['extra'] = []
            piece['controller'] = -1
            piece['collision'] = -1
            piece['skin'], piece['shader'], piece['alpha'] = remap(f['skin']), remap(f['shader']), remap(f['alpha'])
            local = [position(v) for v in piece['verts']]
            lc = [(min(p[k] for p in local) + max(p[k] for p in local)) / 2 for k in range(3)]
            piece['sphere'] = lc + [max(sum((p[k] - lc[k]) ** 2 for k in range(3)) ** 0.5 for p in local)]

            try:
                corners, planes = hull_planes([[(p[k] - centre[k]) / HAVOK_SCALE for k in range(3)] for p in world])
            except Exception:
                corners = None
            if corners is None or len(planes) < 4:
                # too flat for a hull: it stays on the root as part of the field, without collision
                piece['name'] = add_string(f'{nif.string(f["name"])}:flat{n:02d}')
                children.append(add_block('BSTriShape', write_trishape(piece)))
                flat += 1
                continue

            node_name = add_string(f'HFPiece{made:02d}')
            piece['name'] = add_string(f'HFPiece{made:02d}:0')
            piece['trans'] = [t[k] - centre[k] for k in range(3)]
            node = dict(name=node_name, extra=[], controller=-1, flags=14, trans=centre, rot=[1, 0, 0, 0, 1, 0, 0, 0, 1],
                        scale=1.0, collision=-1, children=[], effects=[])
            node_index = add_block('NiNode', b'')
            shape_index = add_block('BSTriShape', write_trishape(piece))
            node['children'] = [shape_index]

            convex = struct.pack('<If', material, 0.01)
            convex += struct.pack('<3I', 0, 0, 0) + struct.pack('<3I', 0, 0, 0)
            convex += struct.pack('<I', len(corners)) + b''.join(struct.pack('<4f', c[0], c[1], c[2], 0.0) for c in corners)
            convex += struct.pack('<I', len(planes)) + b''.join(struct.pack('<4f', *p) for p in planes)
            convex_index = add_block('bhkConvexVerticesShape', convex)

            body = bytearray(body_bytes)
            struct.pack_into('<i', body, 0, convex_index)
            struct.pack_into('<4f', body, 52, 0.0, 0.0, 0.0, 0.0)  # no offset: the hull is in the node's own frame
            struct.pack_into('<4f', body, 68, 0.0, 0.0, 0.0, 1.0)
            body_index_new = add_block('bhkRigidBody', bytes(body))
            co_index = add_block('bhkCollisionObject', struct.pack('<iHi', node_index, co_flags, body_index_new))
            node['collision'] = co_index
            out_blocks[node_index] = ['NiNode', write_node(node)]
            children.append(node_index)
            made += 1

    root['extra'] = [remap(e) for e in root['extra']]
    root['controller'] = remap(root['controller'])
    root['collision'] = -1
    root['children'] = children
    root['effects'] = []
    out_blocks[0] = ['BSFadeNode', write_node(root)]

    # ---- write it out
    types = []
    for t, _ in out_blocks:
        if t not in types:
            types.append(t)
    out = nif.prefix.split(b'\n', 1)[0] + b'\n'
    out += struct.pack('<IBIII', nif.version, 1, nif.user_version, len(out_blocks), nif.bsver) + nif.export_info
    out += struct.pack('<H', len(types)) + b''.join(sized(t.encode('latin1')) for t in types)
    out += b''.join(struct.pack('<H', types.index(t)) for t, _ in out_blocks)
    out += b''.join(struct.pack('<I', len(b)) for _, b in out_blocks)
    out += struct.pack('<II', len(strings), max(len(s) for s in strings)) + b''.join(sized(s) for s in strings)
    out += struct.pack('<I', 0)
    out += b''.join(b for _, b in out_blocks)
    out += struct.pack('<Ii', 1, 0)
    os.makedirs(os.path.dirname(out_path) or '.', exist_ok=True)
    open(out_path, 'wb').write(out)
    print(f'{os.path.basename(path)}: {made} slabs with their own collision, {flat} too flat (left on the field), '
          f'{len(slush)} slush shape(s) kept -> {out_path}')


def LIGHTING_TEXSET_OFFSET(b):
    # BSLightingShaderProperty (SSE): shader type, NiObjectNET, flags 1 and 2, UV offset and scale, then the texture set
    nex = struct.unpack_from('<I', b, 8)[0]
    return 4 + 4 + 4 + 4 * nex + 4 + 4 + 4 + 8 + 8


if __name__ == '__main__':
    if len(sys.argv) < 3:
        raise SystemExit(__doc__ if __doc__ else 'usage: split_floes.py <vanilla .nif>... <output folder>')
    for src in sys.argv[1:-1]:
        split(src, os.path.join(sys.argv[-1], os.path.basename(src).lower()))
