"""Build the training props from dimensions, without reading or copying game meshes."""
from collections import defaultdict
from math import sqrt
from struct import pack as struct_pack

WOOD = r"wood\wood_board_01"
OLD = r"wood\wood_old"
IRON = r"mtl\mtl_rust_dark"
STEEL = r"mtl\mtl_walls8_old"
RED = r"mtl\mtl_red_painted"
BLUE = r"mtl\mtl_rja_blue"
STRIPE = r"mtl\mtl_stripes"
ZERO = (0.,0.,0.)
I = (1,0,0,0,1,0,0,0,1)


def pack(fmt,*args):
    return struct_pack("<"+fmt,*args)


def block(i,b):
    return pack("II",i,len(b))+b


def z(s):
    return s.encode("ascii")+b"\0"


def header(kind,pts):
    lo, hi = [[f(v) for v in zip(*pts)] for f in (min,max)]
    c = [(x+y)/2 for x,y in zip(lo,hi)]
    radius = sqrt(sum((x-y)**2 for x,y in zip(hi,c)))
    return block(1,pack("BBH10f",4,kind,0,*lo,*hi,*c,radius))


class Prop:
    def __init__(self):
        self.parts = []
        self.groups = defaultdict(list)

    def bone(self,name,parent,mass,size,c=ZERO,offset=ZERO,limit=0.,axis=2):
        """One collision box and one rigid skin influence. Zero limit merges with the parent."""
        idx = len(self.parts)
        assert not parent or parent in [p[0] for p in self.parts]
        half = tuple(dim/2 for dim in size)
        obb = pack("15f",*I,*c,*half)
        r = sqrt(sum(x*x for x in half))
        data = pack("HH",1,0)+obb+pack("12f",*c,r,*c,0,1,0,size[1],max(half[0],half[2]))
        data += pack("I",2 if limit else 0)
        for k in range(3):
            a = limit if k == axis else 0.
            data += pack("4f",-a,a,1.,1.)
        data += pack("ffI3f",1.,1.,0,0.,0.,0.015 if limit else 0.)
        data += pack("10f",*ZERO,*offset,mass,*c)
        assert len(data)==228
        self.parts.append((name,z(name)+z(parent)+obb,pack("I",1)+z(r"objects\small_metal_trash")+data))
        return idx

    def box(self,bone,tex,center,size):
        # Geometry is in model coordinates. A separate local OBB is used for collision.
        for n in range(3):
            a,b=(n+1)%3,(n+2)%3
            for sign in (-1,1):
                normal,tangent,bitangent = [[0.]*3 for _ in range(3)]
                normal[n],tangent[a],bitangent[b] = sign,1,sign
                for u,v in ((0,0),(1,0),(1,1),(0,1)):
                    p = list(center)
                    p[n] += sign*size[n]/2
                    p[a] += (u-.5)*size[a]
                    p[b] += sign*(v-.5)*size[b]
                    scale = 1.4 if tex!=STRIPE else .8
                    self.groups[tex].append((tuple(p),pack("14fI",*p,*normal,*tangent,*bitangent,
                                                           u*size[a]/scale,v*size[b]/scale,bone)))

    def save(self,path):
        children = bytearray()
        for idx,(tex,verts) in enumerate(self.groups.items()):
            indices=[i+j for i in range(0,len(verts),4) for j in (0,1,2,0,2,3)]
            assert len(verts)<65536
            child = header(5,[p for p,v in verts])
            child += block(2,z(tex)+z(r"models\model"))
            child += block(3,pack("II",0x12071980,len(verts))+b"".join(v for p,v in verts))
            child += block(4,pack("I",len(indices))+pack(str(len(indices))+"H",*indices))
            children += block(idx,child)
        data = header(10,[p for verts in self.groups.values() for p,v in verts])+block(9,children)
        data += block(13,pack("I",len(self.parts))+b"".join(v for _,v,_ in self.parts))
        data += block(16,b"".join(v for _,_,v in self.parts))
        path.write_bytes(data)
        print(path.name,len(self.parts),"bones",sum(map(len,self.groups.values()))//2,"triangles")


def pontoon():
    p = Prop()
    b = p.bone("deck","",185,(2.6,.36,2.6))
    for k in range(13):
        p.box(b,WOOD if k%4 else OLD,(0,.148,(k-6)*.2),(2.6,.064,.196))
    for s in (-1,1):
        p.box(b,IRON,(s*1.23,.06,0),(.14,.11,2.58))
        p.box(b,STRIPE,(0,.058,s*1.248),(2.3,.114,.10))
        for x in (-1.20,1.20):
            p.box(b,STEEL,(x,.182,s*1.20),(.11,.009,.11))
    for x in (-.99,0,.99):
        p.box(b,BLUE,(x,-.087,0),(.49,.186,2.51))
        for z0 in (-.97,0,.97):
            p.box(b,IRON,(x,-.088,z0),(.51,.19,.075))
    return p


def lift():
    p = Prop()
    # Joint at the shaft. Sides of the submerged cage are merged into the
    # moving rigid body, while "anchor" is fixed by the level spawn.
    b = p.bone("anchor","",180,(.18,.18,2.96))
    p.box(b,STEEL,(0,0,0),(.18,.18,2.96))
    for side in (-1,1):
        p.box(b,IRON,(0,-1.77,side*1.47),(.20,3.83,.16))
        p.box(b,RED,(0,0,side*1.47),(.25,.25,.19))
    deck = p.bone("bridge","anchor",116,(2.62,.12,2.76),(1.425,0,0),limit=.205)
    for k in range(19):
        p.box(deck,STEEL,(.19+.137*k,.02,0),(.092,.08,2.76))
    for side in (-1,1):
        p.box(deck,IRON,(1.425,-.003,side*1.31),(2.62,.114,.14))
        p.box(deck,STRIPE,(1.425,.064,side*1.31),(2.62,.012,.14))
    for z0 in (-.7,0,.7):
        p.box(deck,IRON,(1.425,-.04,z0),(2.62,.04,.055))
    # The slats share a walkable contact plane. Four fences keep the loose
    # floats under the outer end, with access from below.
    for name,x in (("tip",2.69),("stop",1.14)):
        wall=p.bone(name,"bridge",3,(.076,.65,2.76),offset=(x,-.385,0))
        for z0 in (-1.33,-.67,0,.67,1.33):
            p.box(wall,RED,(x,-.34,z0),(.074,.66,.07))
        p.box(wall,RED,(x,-.68,0),(.076,.06,2.76))
    for i,side in enumerate((-1,1)):
        wall=p.bone("rail"+str(i),"bridge",2,(1.45,.65,.07),offset=(1.915,-.385,side*1.345))
        p.box(wall,RED,(1.915,-.68,side*1.345),(1.47,.06,.07))
        p.box(wall,IRON,(1.915,-.34,side*1.345),(.06,.65,.07))
    return p


def float_box():
    p=Prop()
    b=p.bone("float","",20,(.48,.46,.54))
    p.box(b,RED,ZERO,(.46,.44,.53))
    for z0 in (-.17,.17):
        p.box(b,STEEL,(0,0,z0),(.48,.46,.06))
    for s in (-1,1):
        p.box(b,STRIPE,(s*.234,0,0),(.01,.16,.28))
        p.box(b,IRON,(0,0,s*.269),(.14,.045,.02))
    return p


def pair():
    p=Prop()
    for i,side in enumerate((-1,1)):
        x=side*.57
        b=p.bone("left" if not i else "right","" if not i else "left",32,
                 (1.1,.24,1.0),(x,0,0),limit=.45 if i else 0.)
        p.box(b,BLUE,(x,-.025,0),(1.08,.19,.97))
        for k in range(5):
            p.box(b,WOOD,(x,.095,(k-2)*.2),(1.08,.05,.195))
        p.box(b,STEEL,(side*.03,0,0),(.06,.09,.94))
    return p


def build_props(root):
    root.mkdir(exist_ok=True,parents=True)
    for name,make in (("pontoon",pontoon),("float",float_box),("lift",lift),("pair",pair)):
        make().save(root/(name+".ogf"))
