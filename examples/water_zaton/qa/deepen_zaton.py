"""Build a standalone CoP Zaton swim-test overlay. Python 3.9+, no dependencies."""

import argparse
from collections import Counter
import hashlib
import math
from pathlib import Path
import struct
import sys
import tempfile

# Compiled indices and the shoreline stitch below apply to this exact retail map.
STOCK = {
    "level": "084cb2428bbe4c8e4d94281a4143d07fe4e1f1fdff3c952931fd85a110e31803",
    "level.geom": "1498b6e60c10db2891aa8b81279ef009e99fd13eab268c5bc6beb68af37b376d",
    "level.geomx": "722efece111f7a4c5e563aa666c00e54e83e616300e1938b518c3180ed12a743",
    "level.cform": "e565bedb8ae0de15c15efd51ce8e4fa299c3a5a2b9712b4dc8de5d5e2e3c8fc2",
}
TERRAIN = (6181, 6678, 6739, 7013)
OLD_FACES = (9001, 9143, 9144, 9145, 17158, 17159, 19857, 19859, 40466,
             40469, 40470, 40521, 40525, 40713, 40715, 40836, 40838)
DROP = 3.2


def check(ok, description):
    if not ok:
        raise ValueError(description)


def moved(p):
    x, y, z = p
    if y != -8.0:
        return p
    # Keep all existing water and shore vertices fixed. Fade over the outer 7 m.
    t = max(0.0, min(1.0, (14 - math.hypot(x + 268, z - 110)) / 7))
    return x, y - DROP * t * t * (3 - 2 * t), z


def stock_file(source, name):
    data = bytearray((source / name).read_bytes())
    check(hashlib.sha256(data).hexdigest() == STOCK[name],
          f"Unsupported {name}. Use an unmodified, unpacked CoP Zaton map.")
    return data


def chunks(data):
    pos = 0
    result = {}
    while pos < len(data):
        code, size = struct.unpack_from("<II", data, pos)
        pos += 8
        check(pos + size <= len(data), "Invalid chunk length")
        result[code] = data[pos:pos + size]
        pos += size
    return result


def vertex_buffers(data):
    # D3DVERTEXELEMENT9 declarations terminated by D3DDECL_END.
    widths = (4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8)
    pos = 4
    for _ in range(struct.unpack_from("<I", data)[0]):
        stride = 0
        while True:
            stream, offset, kind, _, _, _ = struct.unpack_from("<HH4B", data, pos)
            pos += 8
            if stream == 255 and kind == 17:
                break
            stride = max(stride, offset + widths[kind])
        count = struct.unpack_from("<I", data, pos)[0]
        pos += 4
        yield data[pos:pos + stride * count], stride
        pos += stride * count
    check(pos == len(data), "Invalid vertex buffers")


def index_buffers(data):
    pos = 4
    for _ in range(struct.unpack_from("<I", data)[0]):
        count = struct.unpack_from("<I", data, pos)[0]
        pos += 4
        yield data[pos:pos + count * 2]
        pos += count * 2
    check(pos == len(data), "Invalid index buffers")


def geometry(data, visuals, fast):
    parts = chunks(memoryview(data))
    vb, ib = list(vertex_buffers(parts[9])), list(index_buffers(parts[10]))
    faces = []
    for cid in TERRAIN:
        ogf = chunks(visuals[cid])
        if fast:
            ogf = chunks(ogf[22])
        vid, start, nv, iid, first, ni = struct.unpack("<6I", ogf[21])
        vertices, stride = vb[vid]
        check(stride == (12 if fast else 32), "Unexpected position format")
        positions = []
        changed = set()
        for i in range(nv):
            offset = (start + i) * stride
            point = struct.unpack_from("<3f", vertices, offset)
            positions.append(point)
            new = moved(point)
            if point != new:
                changed.add(i)
                struct.pack_into("<f", vertices, offset + 4, new[1])
        for indices in struct.iter_unpack("<3H", ib[iid][first * 2:(first + ni) * 2]):
            if changed.intersection(indices):
                faces.append(tuple(positions[i] for i in indices))
    check(len(faces) == 43, "Unexpected terrain tessellation")
    return faces


def expand_bounds(visuals):
    # Expand leaf and ancestor bounds conservatively without changing hierarchy.
    parents = {}
    for cid, sub in visuals.items():
        links = chunks(sub).get(10)
        if links is not None:
            for (child,) in struct.iter_unpack("<I", links[4:]):
                parents.setdefault(child, []).append(cid)
    todo, seen = list(TERRAIN), set()
    while todo:
        cid = todo.pop()
        if cid in seen:
            continue
        seen.add(cid)
        header = chunks(visuals[cid])[1]
        check(len(header) == 44, "Unexpected OGF header")
        for offset, delta in ((8, -DROP), (40, DROP)):
            value = struct.unpack_from("<f", header, offset)[0]
            struct.pack_into("<f", header, offset, value + delta)
        todo.extend(parents.get(cid, ()))
    print(f"Expanded {len(seen)} visual bounds.")


def boundary(faces):
    edges = Counter((f[i - 1], f[i]) for f in faces for i in range(3))
    check(max(edges.values()) == 1, "Duplicate directed edge")
    return {(a, b) for a, b in edges if (b, a) not in edges}


def projected_area(face):
    (ax, _, az), (bx, _, bz), (cx, _, cz) = face
    return ((bz - az) * (cx - ax) - (bx - ax) * (cz - az)) / 2


def collision(data, render_faces):
    # The original collision mesh is too coarse. Use the actual deformed
    # render triangles, plus eight flat triangles connecting the unchanged rim.
    version, nv, nf = struct.unpack_from("<3I", data)
    start = 36 + nv * 12
    check(version == 4 and len(data) == start + nf * 16, "Unexpected CFORM")
    old = [struct.unpack_from("<4I", data, start + 16 * i) for i in OLD_FACES]
    material = old[0][3]
    check(material & 0x3fff == 7 and all(f[3] == material for f in old),
          "Terrain material or sector mismatch")

    def point(index):
        return struct.unpack_from("<3f", data, 36 + 12 * index)

    indices = {point(i): i for face in old for i in face[:3]}
    patch = sorted({p for face in render_faces for p in face})
    check(len(patch) == 31, "Unexpected shoreline")
    # Indices below 31 address the lexicographically sorted patch vertices.
    # Higher indices address original vertices outside the render patch.
    stitch = ((5, 11337, 13), (13, 11337, 23), (23, 11337, 11336),
              (23, 11336, 25), (25, 11336, 29), (29, 11336, 30),
              (22, 27, 11347), (27, 30, 11347))
    rim = [tuple(patch[i] if i < 31 else point(i) for i in face) for face in stitch]
    check(all(moved(p)[1] == -8 for face in rim for p in face), "Non-flat seam")
    new_faces = render_faces + rim
    old_faces = [tuple(point(i) for i in f[:3]) for f in old]
    check(boundary(old_faces) == boundary(new_faces), "Open collision seam")
    check(all(moved(p) == p for edge in boundary(new_faces) for p in edge),
          "Moved boundary vertex")
    check(min(map(projected_area, new_faces)) > 0 and
          abs(sum(map(projected_area, old_faces)) - sum(map(projected_area, new_faces))) < 1e-6,
          "Collision winding or area mismatch")

    extra = bytearray()
    for p in patch:
        if p in indices:
            struct.pack_into("<3f", data, 36 + 12 * indices[p], *moved(p))
        else:
            indices[p] = nv + len(extra) // 12
            extra.extend(struct.pack("<3f", *moved(p)))
    # Reuse the old slots to keep all unrelated triangle IDs stable.
    for i, face in enumerate(new_faces):
        encoded = struct.pack("<4I", *(indices[p] for p in face), material)
        if i < len(OLD_FACES):
            offset = start + 16 * OLD_FACES[i]
            data[offset:offset + 16] = encoded
        else:
            data.extend(encoded)
    data[start:start] = extra
    struct.pack_into("<II", data, 4, nv + len(extra) // 12, nf + len(new_faces) - len(old))
    print(f"Replaced {len(old)} collision triangles with {len(new_faces)}."
          f" Added {len(extra) // 12} vertices. Boundary and winding verified.")


def build(source, destination):
    check(not destination.exists(), "Use a new output directory. No files will be overwritten.")
    check(source.is_dir() and source.resolve() not in destination.resolve().parents,
          "The output must be outside the stock map.")
    root = Path(__file__).resolve().parent
    if not getattr(sys, "frozen", False):
        root = root.parent
    water = (root / "level.water").read_text(encoding="ascii")
    check(water.count("\n1 0 -8.04 -7.2 ") == 1, "Unexpected shallow test volume")
    water = water.replace("\n1 0 -8.04 -7.2 ", "\n1 0 -11.24 -7.2 ")
    with tempfile.TemporaryDirectory(dir=destination.parent) as tmp:
        out = Path(tmp) / "zaton"
        out.mkdir()
        level = stock_file(source, "level")
        visuals = chunks(chunks(memoryview(level))[3])
        for name in ("level.geom", "level.geomx"):
            data = stock_file(source, name)
            faces = geometry(data, visuals, name == "level.geomx")
            if name == "level.geom":
                terrain = faces
            else:
                check(Counter(map(frozenset, faces)) == Counter(map(frozenset, terrain)),
                      "Shadow mesh mismatch")
            (out / name).write_bytes(data)
            del data
        expand_bounds(visuals)
        (out / "level").write_bytes(level)
        data = stock_file(source, "level.cform")
        collision(data, terrain)
        (out / "level.cform").write_bytes(data)
        (out / "level.water").write_text(water, encoding="ascii")
        out.rename(destination)
    print(f"Created {destination}. Install all five files together on an isolated test copy.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="stock unpacked levels/zaton directory")
    parser.add_argument("destination", type=Path, help="new directory in an existing test workspace")
    args = parser.parse_args()
    try:
        build(args.source, args.destination)
    except (OSError, ValueError, struct.error) as error:
        parser.error(str(error))
