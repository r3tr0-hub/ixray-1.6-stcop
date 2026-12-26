"""Create the IX-Ray water lab in a new, empty output directory. Python 3.10+."""
import argparse
import configparser
import math
from pathlib import Path
import shutil
import struct
from collections import defaultdict
from fixtures import build_props

GUID = (497024752931518512, 1570365217832460352)
GUID_SECTION = f"[guid]\nguid_g0 = {GUID[0]}\nguid_g1 = {GUID[1]}\n"
TOOL = GUID_SECTION + "[modif]\nname = water_lab\ntime = 0\n"
MATERIALS = {
    # editor name -> game shader, compiler shader, material, texture, two-sided
    "cement": ("default", "default", r"materials\concrete", r"crete\crete_beton_1", 0),
    "metal": ("default", "default", r"materials\metal", r"mtl\mtl_rusted_01", 0),
    "wood": ("default", "default", r"materials\wood", r"wood\wood_board_01", 0),
    "ladder": ("default", r"def_shaders\def_kolizion_lm", r"materials\fake_ladders", r"mtl\mtl_rusted_01", 0),
    "pool": (r"effects\water", r"def_shaders\def_vertex_ghost_no_shadow", r"materials\water", r"water\water_water", 1),
}
PROPS = ["box/box_wood_01", "fence/wooden_board_01_2m", "balon/bochka_close_1", "box/box_metall_01",
         "scene_objects/hospital/hospital_wooden_board_01"]
LIFT_ID = 82
LIFT = (1.25, 0.45)


def pack(fmt, *args):
    return struct.pack("<" + fmt, *args)


def zstr(value):
    return value.encode("ascii") + b"\0"


def chunk(number, data):
    return pack("II", number, len(data)) + data


def chunks(data):
    pos = 0
    while pos < len(data):
        number, length = struct.unpack_from("<II", data, pos)
        pos += 8
        assert pos + length <= len(data)
        yield number, data[pos:pos + length]
        pos += length


def write_text(path, data):
    path.write_text(data, encoding="ascii", newline="\r\n")


def tagged(kind, name, position, version):
    return f"""clsid = {kind}
co_flags = 0
rt_flags = 19
name = {name}
position = {position}
rotation = 0,0,0
scale = 1,1,1
version = {version}
"""


class Mesh:
    """One indexed mesh with independent UV coordinates at each corner."""
    def __init__(self):
        self.verts = {}
        self.faces = []
        self.uv = []
        self.groups = defaultdict(list)

    def quad(self, material, a, b, c, d):
        u, v = math.dist(a, b) / 2, math.dist(a, d) / 2
        assert u > 0 and v > 0
        points = [a, b, c, d]
        coords = [(0, 0), (u, 0), (u, v), (0, v)]
        for indices in [(0, 1, 2), (0, 2, 3)]:
            face = []
            for n in indices:
                p = points[n]
                face.append((self.verts.setdefault(p, len(self.verts)), len(self.uv)))
                self.uv.append(coords[n])
            self.groups[material].append(len(self.faces))
            self.faces.append(face)

    def top(self, x, x1, z, z1, y, mat="cement"):
        self.quad(mat, (x,y,z), (x,y,z1), (x1,y,z1), (x1,y,z))

    def xwall(self, x, z, z1, bottom, top, normal, mat="cement"):
        if normal < 0:
            z, z1 = z1, z
        self.quad(mat, (x,bottom,z), (x,top,z), (x,top,z1), (x,bottom,z1))

    def zwall(self, z, x, x1, bottom, top, normal, mat="cement"):
        if normal < 0:
            x, x1 = x1, x
        self.quad(mat, (x,bottom,z), (x1,bottom,z), (x1,top,z), (x,top,z))

    def box(self, x, x1, z, z1, low, high, mat="cement", underside=True):
        assert x1 > x and z1 > z and high > low
        self.top(x,x1,z,z1,high,mat)
        if underside:
            self.top(x1,x,z,z1,low,mat)
        self.xwall(x,z,z1,low,high,-1,mat)
        self.xwall(x1,z,z1,low,high,1,mat)
        self.zwall(z,x,x1,low,high,-1,mat)
        self.zwall(z1,x,x1,low,high,1,mat)

    def save(self, path, name):
        bounds = [fn(a) for fn in (min, max) for a in zip(*self.verts)]
        data = chunk(0x1000,pack("H",17)) + chunk(0x1001,zstr(name))
        data += chunk(0x1004,pack("6f",*bounds)) + chunk(0x1002,b"\x09") + chunk(0x1010,bytes(8))
        data += chunk(0x1005,pack("I",len(self.verts))+b"".join(pack("3f",*p) for p in self.verts))
        corners = [pair for face in self.faces for pair in face]
        data += chunk(0x1006,pack("I",len(self.faces))+b"".join(pack("II",*p) for p in corners))
        data += chunk(0x1013,b"\xff"*4*len(self.faces))
        data += chunk(0x1008,pack("I",len(corners))+b"".join(pack("BII",1,0,i) for _,i in corners))
        surfaces = pack("I",len(self.groups))
        indices = pack("H",len(self.groups))
        for key, ids in self.groups.items():
            shader, compile_shader, material, texture, flags = MATERIALS[key]
            surfaces += b"".join(zstr(s) for s in (key,shader,compile_shader,material,texture,"Texture"))
            surfaces += pack("III",flags,0x112,1)
            indices += zstr(key) + pack("I",len(ids)) + pack(f"{len(ids)}I",*ids)
        data += chunk(0x1009,indices)
        mapping = pack("I",1)+zstr("Texture")+pack("BBBI",2,1,0,len(corners))
        mapping += b"".join(pack("ff",*uv) for uv in self.uv)
        mapping += b"".join(pack("I",v) for v,_ in corners)
        mapping += b"".join(pack("I",i//3) for i in range(len(corners)))
        data += chunk(0x1012,mapping)
        body = chunk(0x900,pack("H",16)) + chunk(0x903,pack("I",0)) + chunk(0x912,b"\0") + chunk(0x925,b"\0")
        path.write_bytes(chunk(0x7777,body + chunk(0x907,surfaces) + chunk(0x910,chunk(0,data))))
        # Check the emitted object independently of the in-memory counters.
        root = dict(chunks(path.read_bytes()))[0x7777]
        parts = dict(chunks(dict(chunks(dict(chunks(root))[0x910]))[0]))
        assert len(parts[0x1006]) == 4 + len(self.faces)*24
        assert len(parts[0x1008]) == 4 + len(self.faces)*27
        assert len(parts[0x1005]) == 4 + len(self.verts)*12
        assert len({tuple(sorted(v for v,_ in f)) for f in self.faces}) == len(self.faces)
        print(path.name, len(self.verts), "vertices,",len(self.faces),"triangles")


def geometry():
    lab, water = Mesh(), Mesh()
    volumes = []

    def pool(x, x1, z, z1, bottom, surface, priority=0, flow=0, dry=False):
        volumes.append((len(volumes)+1, priority, bottom, surface, 0 if dry else 1000, 3, 2,
                        0, 0, flow, 0, 0, 0, 4, x,z, x,z1, x1,z1, x1,z))

    # Walkable deck, leaving an opening for the ramp into the lower dry gallery.
    lab.top(-18,24,-24,-20,0.4)
    for x, x1 in [(-18,0),(2.5,24)]:
        lab.top(x,x1,-20,-4,0.4)
    for x, x1 in [(-18,-12),(8,12),(20,24)]:
        lab.top(x,x1,-4,12,0.4)
    lab.top(-18,24,12,16,0.4)
    for x, n in [(-18,1),(24,-1)]:
        lab.xwall(x,-24,16,0.4,2,n)
    for z, n in [(-24,1),(16,-1)]:
        lab.zwall(z,-18,24,0.4,2,n)

    # Main tank. First 10 m of wet bed descend 0.4 m per metre.
    lab.quad("cement",(-12,.4,-4),(-12,.4,12),(-1,-4,12),(-1,-4,-4))
    lab.top(-1,8,-4,12,-4)
    for z,n in [(-4,1),(12,-1)]:
        lab.zwall(z,-1,8,-4,.4,n)
        # One wedge with a split midpoint on the vertical edge.
        a,b,c,d = (-12,.4,z),(-1,-4,z),(-1,-1.8,z),(-1,.4,z)
        lab.quad("cement",*( [a,b,c,d] if n == 1 else [a,d,c,b] ))
    lab.xwall(8,-4,12,-4,.4,-1)
    water.top(-11,8,-4,12,0,"pool")
    for i in range(40):
        pool(-11+i/4,-11+(i+1)/4,-4,12,-(i+1)/10,0)
    pool(-1,8,-4,12,-4,0)
    pool(-1,2,-3,11,-4,0,1,1.3)

    # A cased, dry dead-end tunnel with a 2.3 m clearance underneath the tank.
    lab.quad("cement",(0,.4,-20),(0,-6.5,-4),(2.5,-6.5,-4),(2.5,.4,-20))
    for x,n in [(0,1),(2.5,-1)]:
        a,b,c,d = (x,.4,-20),(x,-6.5,-4),(x,-3,-4),(x,.4,-4)
        lab.quad("cement",*( [a,b,c,d] if n < 0 else [a,d,c,b] ))
        lab.xwall(x,-4,6,-6.5,-4.2,n)
    lab.top(0,2.5,-4,6,-6.5)
    lab.top(2.5,0,-4,6,-4.2)
    lab.zwall(6,0,2.5,-6.5,-4.2,-1)
    lab.zwall(-4,0,2.5,-4.2,-4,-1)

    # Submerged swim-through arch. Subtract the actual solids with dry masks.
    # Keep the dive from the loose barrel to the basket clear.
    for x in (2.5,5):
        lab.xwall(x,2,4.7,-4,-1.3,-1,"metal")
        lab.xwall(x+.25,2,4.7,-4,-1.3,1,"metal")
        for z,n in [(2,-1),(4.7,1)]:
            lab.zwall(z,x,x+.25,-4,-1.3,n,"metal")
        pool(x,x+.25,2,4.7,-4,-1.3,4,dry=True)
    # Leave only the exposed underside of the roof between the piers.
    lab.top(2.5,5.25,2,4.7,-1.05,"metal")
    lab.top(5,2.75,2,4.7,-1.3,"metal")
    lab.xwall(2.5,2,4.7,-1.3,-1.05,-1,"metal")
    lab.xwall(5.25,2,4.7,-1.3,-1.05,1,"metal")
    for z,n in [(2,-1),(4.7,1)]:
        lab.zwall(z,2.5,5.25,-1.3,-1.05,n,"metal")
    pool(2.5,5.25,2,4.7,-1.3,-1.05,4,dry=True)

    def stairs(x,x1,z,start,n,step,rise,wet_height):
        for i in range(n):
            a = z + step*i
            b = z + step*(i+1)
            h = start + rise*(i+1)
            lab.top(x,x1,a,b,h)
            lab.zwall(a,x,x1,h-rise,h,-1)
            for edge,normal in [(x,-1),(x1,1)]:
                lab.xwall(edge,a,b,start,h,normal)
            if wet_height is not None:
                pool(x,x1,a,b,start,min(wet_height,h),5,dry=True)

    stairs(5.5,7.9,3.2,-4,22,.4,.2,0)
    # Ladder. The invisible climb material is separate from the visible rungs.
    for z in (-1.9,-.6):
        lab.box(7.74,7.83,z,z+.08,-4,1.25,"metal",False)
    for i in range(15):
        y = -3.72 + .3*i
        lab.box(7.69,7.74,-1.90,-.52,y,y+.045,"metal")
    lab.xwall(7.65,-1.96,-.46,-4,.9,-1,"ladder")

    # Raised second pool and access from both sides of the south rim.
    lab.top(12,20,-4,12,-1.5)
    for x,n in [(12,1),(20,-1)]:
        lab.xwall(x,-4,12,-1.5,1.6,n)
        lab.xwall(x-.15*n,-4,12,.4,1.6,-n)
        lab.top(min(x,x-.15*n),max(x,x-.15*n),-4,12,1.6)
    for z,n in [(-4,1),(12,-1)]:
        lab.zwall(z,12,20,-1.5,1.6,n)
        lab.zwall(z-.6*n,11.85,20.15,.4,1.6,-n)
        lab.top(11.85,20.15,min(z,z-.6*n),max(z,z-.6*n),1.6)
    stairs(15,17,-7,.4,6,.4,.2,None)
    # Descend north into the second pool.
    for i in range(15):
        z = -4+i*.4
        y = 1.6-(i+1)*3.1/15
        if i < 14:
            lab.top(15,17,z,z+.4,y)
        if i:
            lab.zwall(z,15,17,y,y+3.1/15,1)
        if i < 14:
            lab.xwall(15,z,z+.4,-1.5,y,-1)
            lab.xwall(17,z,z+.4,-1.5,y,1)
            pool(15,17,z,z+.4,-1.5,min(y,1.3),5,dry=True)
    water.top(12,20,-4,12,1.3,"pool")
    pool(12,20,-4,12,-1.5,1.3)

    # Drop platform and a pair of steel support columns on the dry approach.
    stairs(3,5,-11,.4,15,.4,.2,None)
    lab.top(3,5,-5,-2.5,3.4,"wood")
    lab.top(5,3,-5,-2.5,3.2,"wood")
    lab.xwall(3,-5,-2.5,3.2,3.4,-1,"wood")
    lab.xwall(5,-5,-2.5,3.2,3.4,1,"wood")
    lab.zwall(-2.5,3,5,3.2,3.4,1,"wood")
    lab.zwall(-5,3,5,.4,3.2,1)
    for x in (3.15,4.7):
        lab.box(x,x+.12,-4.8,-4.65,.4,3.2,"metal")
    return lab, water, volumes


def water_part(volumes, stress):
    bodies = []
    for i, row in enumerate(volumes):
        uid, priority, bottom, surface = row[:4]
        points = list(zip(row[14::2], row[15::2]))
        cx = sum(p[0] for p in points) / len(points)
        cz = sum(p[1] for p in points) / len(points)
        body = chunk(0xf906, pack("I", 0)) + chunk(0xf907, zstr(f"lab_water_{uid:03d}"))
        body += chunk(0xf903, pack("9f", cx, surface, cz, 0, 0, 0, 1, surface-bottom, 1))
        data = pack("IIi7fIII", 2 if uid == LIFT_ID else 1, uid, priority, *row[4:14])
        data += b"".join(pack("2f", x-cx, z-cz) for x,z in points)
        data += b"\0" + (zstr("water_lab_skin") + zstr("skin") + zstr("pool") if row[4] else bytes(3))
        if uid == LIFT_ID:
            data += pack("ff", *LIFT)
        body += chunk(0x5741, data)
        bodies.append(chunk(i, chunk(0x7703, pack("I",20)) + chunk(0x7777,body)))
    # Kind, X, Y, Z, pitch (rad), mass (kg). The OGF skeleton defines barrel mass.
    props = [(0,-14,.46,-7,0,1), (1,-14,.42,-8.4,0,1),
             (2,3,1,.4,0,250), (3,4,1,9,math.pi/2,4.5),
             (4,4.5,1,-1.7,0,75), (5,4,1,.6,0,110), (5,5,1,.6,0,46.5),
             # Stock board laid flat, a removable load and a sealed case.
             # Avoid the current, path from shore, gallery and second basin.
             (6,-6.18,.03,9.17,math.pi/2,10), (7,-7,.16,8,0,15), (8,-8.7,.32,8,0,15),
             # The pontoon and two articulated sections are outside the shore test lane.
             (9,-4.75,.15,4.35,0,185), (12,-4.6,.12,-2.62,0,64),
             # Anchored joint, one submerged float, one free barrel, two spare floats.
             (10,2.38,-.315,9.38,0,306),
             (13,4.31,.24,6.71,0,20), (11,4.31,-2.19,10.05,0,20),
             (11,2.52,.18,6.57,0,20), (11,6.00,.18,6.57,0,20)]
    for i in range(stress):
        props.append((2,-4.5+(i%6)*1.2, .8+(i//60)*1.4,-2+(i//6%10)*1.3,0,250))
    seeds = pack("II",1,len(props)) + b"".join(pack("I5f",*p) for p in props)
    content = chunk(3,b"".join(bodies)) + chunk(2,pack("I",len(volumes))) + chunk(0x5742,seeds)
    return chunk(0x7000,pack("QQ",*GUID)) + chunk(0x8014,content)


def level():
    return GUID_SECTION + """[version]
value = 5
[level_tag]
owner = water_lab
create_time = 0
[camera]
hpb = 0.3,-0.36,0
pos = -13,9,-18
[level_options]
version = 12
version_bp = 9
level_path = water_lab
level_prefix = wlab
bop = ""
map_version = 1.0
light_hemi_quality = 0
light_sun_quality = 0
game_type = 1
[build_params]
smooth_angle = 75
weld_distance = 0.005
light_pixel_per_meter = 1
light_jitter_samples = 1
light_rms_zero = 4
light_rms = 4
light_quality = 2
light_quality_reserved = 0
""" + "".join(f"reserved_{i} = 0\n" for i in range(6))


def objects():
    data = TOOL + """[main]
version = 0
objects_count = 2
flags = 0
[AppendRandom]
AppendRandomMinScale = 1,1,1
AppendRandomMaxScale = 1,1,1
AppendRandomMinRotation = 0,0,0
AppendRandomMaxRotation = 0,0,0
AppendRandomObjects_size = 0
"""
    for i,name in enumerate(("structure","skin")):
        data += f"[object_{i}]\n" + tagged(2,"water_lab_"+name,"0,0,0",18)
        data += f"flags = 0\nreference_name = water_lab\\{name}\n"
    return data


def lights():
    data = TOOL + """[main]
version = 0
objects_count = 2
flags = 0
sun_shadow_dir = -0.7,0.2
lcontrol_last_idx = 3
[lcontrols]
$static = 0
$hemi = 1
$sun = 2
"""
    for i,pos in enumerate(["1.25,-4.4,1","3.7,2.3,-3"]):
        data += f"[object_{i}]\n" + tagged(3,f"wlab_light_{i}",pos,17)
        data += """type = 1
color = 1,0.85,0.7,1
brightness = 1
range = 8
attenuation0 = 1
attenuation1 = 0
attenuation2 = 0
cone = 1
virtual_size = 0.1
use_in_d3d = 1
light_flags = 1
light_control = 0
anim_ref_name =
fallof_texture =
"""
    return data


def ai_map():
    # A single connected navigation patch under the actor and graph point.
    nodes = [(x,z) for x in range(-23,-1) for z in range(-26,-6)]
    ids = {p:i for i,p in enumerate(nodes)}
    data = TOOL + f"""[main]
version = 2
flags = 0
bbox_min = -18,-7,-24
bbox_max = 24,8,16
ai_nodes_count = {len(nodes)}
vis_radius = 50
brush_size = 1
smooth_height = 0.5
snap_objects_count = 1
[snap_object_0]
name = water_lab_structure
[params]
patch_size = 0.7
test_height = 1
can_up = 0.75
can_down = 1
"""
    for i,(x,z) in enumerate(nodes):
        data += f"[ai_node_{i}]\n"
        for n,p in enumerate([(x-1,z),(x,z+1),(x+1,z),(x,z-1)]):
            data += f"n{n+1} = {ids.get(p,16777215)}\n"
        data += f"plane = 126\nnp = {x},{round(7.4/15*65535)},{z}\nflags = 0\n"
    return data


def check_retail(path):
    library = (path/"gamemtl.xr").read_bytes()
    missing = []
    for _,_,material,texture,_ in MATERIALS.values():
        if zstr(material) not in library:
            missing.append(material)
        if not (path/"textures"/(texture.replace("\\","/")+".dds")).is_file():
            missing.append(texture)
    for prop in PROPS:
        if not (path/"meshes"/"dynamics"/(prop+".ogf")).is_file():
            missing.append(prop)
    if missing:
        raise ValueError(f"Missing retail assets: {missing}")


def minimap(path):
    """Top-down diagram, no game texture data. BGRA8 DDS with a north-up map."""
    n = 256
    header = pack("31I",124,0x100f,n,n,n*4,0,0,*([0]*11),
                  32,0x41,0,32,0xff0000,0xff00,0xff,0xff000000,0x1000,0,0,0,0)
    pixels = bytearray()
    for j in range(n):
        z = 16-(j+.5)*40/n
        for i in range(n):
            x = -18+(i+.5)*42/n
            c = 0x686b66
            if -11 < x < 8 and -4 < z < 12:
                depth = min(1,(x+11)/10)
                c = (int(79-depth*46)<<16) + (int(165-depth*61)<<8) + int(177-depth*48)
                if -1 < x < 2 and -3 < z < 11:
                    c = 0x2d99a3 if z%3 > abs(x-.5) else 0x2a8799
                if 2.5 < x < 5.25 and 2 < z < 4.7:
                    c = 0x435969
                if 5.5 < x < 7.9 and 3.2 < z:
                    c = 0x8e9a98 if z%.8<.4 else 0x71858a
            if 12 < x < 20 and -4 < z < 12:
                c = 0x368ea6
            if 15 < x < 17 and -7 < z < 2:
                c = 0x869395 if z%.8<.4 else 0x6a8087
            if 0 < x < 2.5 and -20 < z < -4:
                c = 0x3e4543
            if 3 < x < 5 and -11 < z < -2.5:
                c = 0xaa8660
            if min(i,j,n-1-i,n-1-j)<2:
                c = 0x313939
            pixels.extend(pack("I",0xff000000+c))
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_bytes(b"DDS "+header+pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--retail",type=Path,help="Verify materials, texture and mesh names in unpacked CoP gamedata")
    parser.add_argument("--stress",type=int,default=0,help="Additional floating boxes, 0 to 200")
    args = parser.parse_args()
    if not 0 <= args.stress <= 200:
        parser.error("--stress must be in [0, 200]")
    if args.output.exists() and any(args.output.iterdir()):
        parser.error("Choose an empty output directory")
    if args.retail:
        check_retail(args.retail)
    shutil.copytree(Path(__file__).parent/"gamedata",args.output/"gamedata")
    build_props(args.output/"gamedata"/"meshes"/"water_lab")
    minimap(args.output/"gamedata"/"textures"/"map"/"map_water_lab.dds")
    refs = args.output/"rawdata"/"objects"/"water_lab"
    scene = args.output/"rawdata"/"levels"/"water_lab"
    runtime = args.output/"gamedata"/"levels"/"water_lab"
    lab, water, volumes = geometry()
    for d in (refs,scene,runtime):
        d.mkdir(parents=True,exist_ok=True)
    lab.save(refs/"structure.object","structure")
    water.save(refs/"skin.object","skin")
    for path, content in [(scene.with_suffix(".level"), level()),(scene/"scene_object.part",objects()),
                          (scene/"light.part",lights()),(scene/"ai_map_ixray.part",ai_map())]:
        write_text(path,content)
        ini = configparser.ConfigParser(interpolation=None)
        ini.read(path)
        assert ini.getint("guid","guid_g0") == GUID[0]
    part = scene/"water.part"
    part.write_bytes(water_part(volumes,args.stress))
    sections = dict(chunks(dict(chunks(part.read_bytes()))[0x8014]))
    assert len(list(chunks(sections[3]))) == len(volumes)
    assert len(sections[0x5742]) == 8+24*(17+args.stress)
    assert volumes[-1][0] == LIFT_ID and volumes[-1][3] == 1.3
    records = "".join(" ".join(f"{n:.8g}" for n in row)
                      + (" lift %g %g" % LIFT if row[0] == LIFT_ID else "") + "\n" for row in volumes)
    write_text(runtime/"level.water","IXWATER 1\n"+records)
    print(len(volumes),"volumes,",15+args.stress,"physical objects")


if __name__ == "__main__":
    main()
