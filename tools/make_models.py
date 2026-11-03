# -----------------------------------------------------------------------------
#  Model üretim betiği (Blender 4.x / bpy)
#  Ödevdeki 5 modeli (araba, insan, agac, kasa, varil) parça parça kurup
#  her birini ayrı bir FBX dosyası olarak dışa aktarır.
#
#  Kullanım:  blender -b -P tools/make_models.py -- models
#        ya da: python3 tools/make_models.py models   (pip install bpy)
# -----------------------------------------------------------------------------
import bpy, bmesh, sys, os, math

OUT = sys.argv[-1]
os.makedirs(OUT, exist_ok=True)


def sifirla():
    bpy.ops.wm.read_factory_settings(use_empty=True)


_mat_cache = {}
def renk(ad, rgb):
    """Diffuse rengi atanmış basit materyal (ufbx bunu okuyup köşe rengine yazar)."""
    if ad in _mat_cache and _mat_cache[ad].name in bpy.data.materials:
        return _mat_cache[ad]
    m = bpy.data.materials.new(ad)
    m.diffuse_color = (*rgb, 1.0)
    m.use_nodes = True
    bsdf = m.node_tree.nodes.get("Principled BSDF")
    if bsdf:
        bsdf.inputs["Base Color"].default_value = (*rgb, 1.0)
    _mat_cache[ad] = m
    return m


def parca(tur, konum, olcek=(1, 1, 1), donus=(0, 0, 0), mat=None, pah=0.0, **kw):
    """Blender primitifi ekler; istenirse kenarlarına pah (bevel) kırar."""
    getattr(bpy.ops.mesh, "primitive_" + tur + "_add")(location=konum, rotation=donus, **kw)
    o = bpy.context.active_object
    o.scale = olcek
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    if pah > 0:
        mod = o.modifiers.new("pah", "BEVEL")
        mod.width = pah
        mod.segments = 2
        mod.limit_method = "ANGLE"
    if mat:
        o.data.materials.append(mat)
    return o


def torna(profil, konum, mat, dilim=28):
    """(yarıçap, yükseklik) profilini Z ekseni etrafında döndürerek kapalı bir yüzey üretir."""
    me = bpy.data.meshes.new("torna")
    bm = bmesh.new()
    halkalar = []
    for r, z in profil:
        halka = [bm.verts.new((r * math.cos(2 * math.pi * i / dilim),
                               r * math.sin(2 * math.pi * i / dilim), z)) for i in range(dilim)]
        halkalar.append(halka)
    for a, b in zip(halkalar, halkalar[1:]):
        for i in range(dilim):
            j = (i + 1) % dilim
            bm.faces.new((a[i], a[j], b[j], b[i]))
    bm.faces.new(list(reversed(halkalar[0])))
    bm.faces.new(halkalar[-1])
    bm.normal_update()
    bm.to_mesh(me)
    bm.free()
    o = bpy.data.objects.new("torna", me)
    bpy.context.collection.objects.link(o)
    o.location = konum
    o.data.materials.append(mat)
    return o


def disa_aktar(ad):
    bpy.ops.object.select_all(action="SELECT")
    bpy.context.view_layer.objects.active = bpy.context.selected_objects[0]
    # pah değiştiricilerini uygula, sonra tüm parçaları tek mesh'te birleştir
    for o in bpy.context.selected_objects:
        bpy.context.view_layer.objects.active = o
        for m in list(o.modifiers):
            bpy.ops.object.modifier_apply(modifier=m.name)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    bpy.ops.object.join()
    o = bpy.context.active_object
    o.name = ad
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    bpy.ops.export_scene.fbx(filepath=os.path.join(OUT, ad + ".fbx"), use_selection=True,
                             axis_forward="-Z", axis_up="Y", apply_scale_options="FBX_SCALE_ALL",
                             mesh_smooth_type="FACE")
    print("yazıldı:", ad)


# ============================== ARABA ==============================
sifirla()
govde, cam, lastik = renk("govde", (0.72, 0.08, 0.10)), renk("cam", (0.18, 0.32, 0.48)), renk("lastik", (0.05, 0.05, 0.05))
jant, far, stop, krom = renk("jant", (0.75, 0.75, 0.78)), renk("far", (1.0, 0.95, 0.6)), renk("stop", (0.9, 0.1, 0.05)), renk("krom", (0.55, 0.55, 0.6))
parca("cube", (0, 0, 0.62), (2.0, 0.88, 0.32), mat=govde, pah=0.12)          # alt gövde
parca("cube", (-0.25, 0, 1.12), (1.05, 0.78, 0.26), mat=govde, pah=0.14)     # kabin
parca("cube", (-0.25, 0, 1.13), (1.07, 0.70, 0.18), mat=cam, pah=0.05)       # yan camlar
parca("cube", (0.55, 0, 1.08), (0.30, 0.72, 0.18), donus=(0, -0.6, 0), mat=cam)   # ön cam
parca("cube", (-1.08, 0, 1.08), (0.26, 0.72, 0.17), donus=(0, 0.7, 0), mat=cam)   # arka cam
for y in (-0.6, 0.6):
    parca("cube", (2.0, y, 0.70), (0.03, 0.17, 0.08), mat=far)
    parca("cube", (-2.0, y, 0.72), (0.03, 0.15, 0.06), mat=stop)
for x in (2.04, -2.04):
    parca("cube", (x, 0, 0.42), (0.06, 0.86, 0.07), mat=krom, pah=0.03)      # tamponlar
for x in (-1.3, 1.3):
    for y in (-0.88, 0.88):
        parca("cylinder", (x, y, 0.40), (0.40, 0.40, 0.14), donus=(math.pi / 2, 0, 0), mat=lastik, vertices=28)
        yy = y + (0.12 if y > 0 else -0.12)
        parca("cylinder", (x, yy, 0.40), (0.24, 0.24, 0.03), donus=(math.pi / 2, 0, 0), mat=jant, vertices=16)
disa_aktar("araba")

# ============================== İNSAN ==============================
sifirla()
ten, sac, gomlek = renk("ten", (0.88, 0.68, 0.52)), renk("sac", (0.15, 0.09, 0.05)), renk("gomlek", (0.16, 0.45, 0.70))
pantolon, ayakkabi, kemer = renk("pantolon", (0.18, 0.20, 0.28)), renk("ayakkabi", (0.10, 0.08, 0.07)), renk("kemer", (0.3, 0.2, 0.1))
parca("uv_sphere", (0, 0, 1.64), (0.11, 0.12, 0.13), mat=ten, segments=20, ring_count=12)    # baş
parca("uv_sphere", (0, -0.015, 1.69), (0.115, 0.125, 0.10), mat=sac, segments=20, ring_count=12)
parca("cylinder", (0, 0, 1.49), (0.05, 0.05, 0.05), mat=ten, vertices=12)                     # boyun
parca("cube", (0, 0, 1.22), (0.20, 0.11, 0.24), mat=gomlek, pah=0.05)                         # gövde
parca("cube", (0, 0, 0.96), (0.19, 0.105, 0.03), mat=kemer)
for s in (-1, 1):
    parca("uv_sphere", (s * 0.235, 0, 1.40), (0.07, 0.07, 0.07), mat=gomlek, segments=12, ring_count=8)  # omuz
    parca("cylinder", (s * 0.255, 0, 1.24), (0.05, 0.05, 0.16), donus=(0, s * 0.12, 0), mat=gomlek, vertices=12)
    parca("cylinder", (s * 0.28, 0.02, 0.97), (0.042, 0.042, 0.13), donus=(0, s * 0.05, 0), mat=ten, vertices=12)
    parca("uv_sphere", (s * 0.285, 0.02, 0.81), (0.045, 0.035, 0.06), mat=ten, segments=10, ring_count=6)  # el
    parca("cylinder", (s * 0.095, 0, 0.70), (0.075, 0.075, 0.25), mat=pantolon, vertices=12)  # üst bacak
    parca("cylinder", (s * 0.095, 0, 0.28), (0.062, 0.062, 0.21), mat=pantolon, vertices=12)  # alt bacak
    parca("cube", (s * 0.095, 0.04, 0.035), (0.06, 0.12, 0.035), mat=ayakkabi, pah=0.02)
disa_aktar("insan")

# ============================== AĞAÇ ==============================
sifirla()
kabuk, yaprak1, yaprak2 = renk("kabuk", (0.36, 0.22, 0.10)), renk("yaprak_koyu", (0.07, 0.36, 0.12)), renk("yaprak_acik", (0.16, 0.52, 0.18))
parca("cone", (0, 0, 1.1), (1, 1, 1), mat=kabuk, vertices=14, radius1=0.30, radius2=0.14, depth=2.2)
katmanlar = [(1.55, 1.55, 1.1), (1.25, 2.35, 1.0), (0.95, 3.10, 0.9), (0.62, 3.75, 0.8)]
for i, (r, z, d) in enumerate(katmanlar):
    parca("cone", (0, 0, z), (1, 1, 1), donus=(0, 0, i * 0.4), mat=yaprak1 if i % 2 == 0 else yaprak2,
          vertices=18, radius1=r, radius2=0.05, depth=d)
for a in range(5):                                      # kökler
    t = 2 * math.pi * a / 5
    parca("cone", (0.28 * math.cos(t), 0.28 * math.sin(t), 0.08), (1, 1, 1), donus=(0, math.pi / 2.4, t),
          mat=kabuk, vertices=6, radius1=0.08, radius2=0.01, depth=0.4)
disa_aktar("agac")

# ============================== KASA ==============================
sifirla()
tahta, cita = renk("tahta", (0.70, 0.50, 0.26)), renk("cita", (0.45, 0.29, 0.13))
parca("cube", (0, 0, 0.5), (0.47, 0.47, 0.47), mat=tahta)          # panel
H = 0.5
for x in (-H, H):                                                 # 12 kenar kirişi
    for y in (-H, H):
        parca("cube", (x * 0.94, y * 0.94, 0.5), (0.05, 0.05, 0.5), mat=cita, pah=0.01)
for z in (0.03, 0.97):
    for s in (-1, 1):
        parca("cube", (0, s * 0.47, z), (0.5, 0.05, 0.05), mat=cita, pah=0.01)
        parca("cube", (s * 0.47, 0, z), (0.05, 0.5, 0.05), mat=cita, pah=0.01)
for s in (-1, 1):                                                 # çapraz destekler
    parca("cube", (0, s * 0.485, 0.5), (0.62, 0.02, 0.045), donus=(0, math.pi / 4, 0), mat=cita)
    parca("cube", (s * 0.485, 0, 0.5), (0.02, 0.62, 0.045), donus=(math.pi / 4, 0, 0), mat=cita)
disa_aktar("kasa")

# ============================== VARİL ==============================
sifirla()
mavi, gri, etiket = renk("varil", (0.10, 0.30, 0.62)), renk("cember", (0.32, 0.33, 0.36)), renk("etiket", (0.92, 0.75, 0.10))
profil = [(0.0, 0.0), (0.37, 0.0), (0.39, 0.06)]
for i in range(9):                                     # hafif şişkin gövde profili
    z = 0.06 + 1.08 * i / 8
    profil.append((0.39 + 0.03 * math.sin(math.pi * i / 8), z))
profil += [(0.37, 1.2), (0.0, 1.2)]
torna(profil[1:-1], (0, 0, 0), mavi)
for z in (0.06, 0.38, 0.82, 1.14):
    parca("torus", (0, 0, z), (1, 1, 1), mat=gri, major_radius=0.405 if 0.2 < z < 1 else 0.39,
          minor_radius=0.022, major_segments=28, minor_segments=6)
parca("cylinder", (0, 0, 0.6), (0.418, 0.418, 0.1), mat=etiket, vertices=28)
parca("cylinder", (0.18, 0, 1.205), (0.05, 0.05, 0.012), mat=gri, vertices=10)   # kapak tıpası
disa_aktar("varil")
print("OK")
