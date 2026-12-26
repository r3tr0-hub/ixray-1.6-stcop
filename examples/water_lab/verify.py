"""Check the real Level Editor and xrLevelBuilder outputs. Python 3.10+."""
import argparse
from collections import Counter
import math
from pathlib import Path
import struct
from generate import chunks, geometry, PROPS, LIFT_ID, LIFT


def require(ok, message):
    if not ok:
        raise ValueError(message)


def verify_cform(data):
    version, nv, nf = struct.unpack_from("<III", data)
    require(version == 4 and len(data) == 36+12*nv+16*nf, "Expected a vanilla level.cform")
    xyz = list(struct.iter_unpack("<fff", data[36:36+12*nv]))
    faces = struct.iter_unpack("<IIII", data[36+12*nv:])
    require(all(math.isfinite(v) for p in xyz for v in p), "Non-finite collision coordinate")
    edges = Counter()
    for a,b,c,_ in faces:
        require(max(a,b,c)<nv and len({a,b,c})==3, "Broken collision face")
        for u,w in [(a,b),(b,c),(c,a)]:
            edges[tuple(sorted([u,w]))] += 1
        verts = [xyz[k] for k in (a,b,c)]
        # A step at exactly Y = 0 is intentionally solid. Neither pool is.
        for y in (0,1.3):
            if all(abs(p[1]-y)<1e-4 for p in verts):
                on_step = all(5.49<p[0]<7.91 and 10.79<p[2]<11.21 for p in verts)
                require(y == 0 and on_step, "Solid triangle at the liquid plane")
    require(max(edges.values()) <= 2, "Non-manifold edge in collision geometry")
    print(f"Collision: {nv} vertices, {nf} triangles, clear water surfaces")


def verify_spawn(data, extra):
    objects = Counter()
    for _,packet in chunks(data):
        section, name, payload = packet[2:].split(b"\0", 2)
        objects[section] += 1
        x,y,z = struct.unpack_from("<fff",payload,2)
        if section in (b"wp_lab_lift",b"wp_lab_float",b"wp_lab_pontoon",b"wp_lab_pair",b"wp_lab_barrel"):
            model = b"water_lab\\" + section[7:] + b"\0"
            require(model in packet, f"Bad fixture {name!r}")
            require(-11<x<8 and -4<z<12 and -4<y<1, f"Fixture outside pool {name!r}")
            if section==b"wp_lab_lift":
                require(b"anchor\0" in packet, "Pivot not fixed")
        if section == b"water_lab_actor":
            require(math.dist((x,y,z),(-14,.46,-7)) < 1e-4, "Actor off the dry deck")
        if section in (b"physic_object", b"wp_demo_raft", b"wp_demo_load", b"wp_demo_case"):
            require(math.dist((x,y,z),(-14,.46,-7)) > 3, "Prop near actor")
            require(-11<x<8 and -4<z<12 and y>0, f"Bad drop position of {name!r}")
            require(any(prop.replace("/", "\\").encode()+b"\0" in packet for prop in PROPS),
                    f"Missing visual for {name!r}")
    require(objects == {b"climable_object":1,b"graph_point":1,b"water_lab_actor":1,b"physic_object":5+extra,
                        b"wp_demo_raft":1,b"wp_demo_load":1,b"wp_demo_case":1,
                        b"wp_lab_lift":1,b"wp_lab_float":3,b"wp_lab_barrel":1,b"wp_lab_pontoon":1,b"wp_lab_pair":1},
            f"Unexpected spawn counts {objects}")
    print(f"Spawn: lab actor, graph point, ladder and {15+extra} physical objects")


def verify_water(path):
    rows = path.read_text(encoding="utf-8-sig").splitlines()
    require(rows[0] == "IXWATER 1","Unknown water format")
    source = geometry()[2]
    require(len(rows) == len(source)+1, "Volume count differs from source")
    for row,text in zip(source,rows[1:]):
        fields = text.split()
        if row[0] == LIFT_ID:
            require(len(fields) == len(row)+3 and fields[-3] == "lift" and
                    all(abs(float(a)-b)<1e-5 for a,b in zip(fields[-2:], LIFT)), "Wrong lift settings")
            fields = fields[:-3]
        values = list(map(float,fields))
        require(len(values)==len(row) and all(abs(a-b)<1e-5 for a,b in zip(values,row)),
                f"Export differs from source at volume {row[0]}")
    print(f"Water: {len(source)} exported volumes match the source within 0.01 mm")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level",type=Path,help="compiled gamedata/levels/water_lab directory")
    parser.add_argument("--stress",type=int,default=0,help="number of extra boxes passed to generate.py")
    parser.add_argument("--editor-only",action="store_true",help="verify the intermediate Make All output")
    args = parser.parse_args()
    root = args.level
    verify_spawn((root/"level.spawn").read_bytes(),args.stress)
    verify_water(root/"level.water")
    if args.editor_only:
        for name in ("build.aimap","build.prj","level.game"):
            require((root/name).stat().st_size>0, f"Empty {name}")
        return
    verify_cform((root/"level.cform").read_bytes())
    require(b"effects\\water/water\\water_water\0" in (root/"level").read_bytes(), "Missing water shader")
    for name in ("level.ai","level.geom","level.geomx","level.game","level.ltx"):
        require((root/name).stat().st_size>0, f"Empty {name}")
    print("Geometry, shader and AI-map present")


if __name__ == "__main__":
    main()
