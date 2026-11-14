// =============================================================================
//  Bilgisayar Grafiği - Ödev I : 3B Sahne, FBX Modeller ve Çarpışma Denetimi
//  Numan AK - B221210105
//
//  Sahne teması: kampüs içinde bir göbek (döner kavşak). Ortadaki ağacın
//  etrafında dönen araba; yoldaki varil ve kasaya, kaldırımda yürüyen insana
//  çarpar. Çevrede culling'i gözlemlemek için ek nesneler bulunur.
//
//  OpenGL 2.1 (GLSL 1.20) + GLFW + GLEW + GLM + ufbx  (+ stb_truetype: ekran yazısı, stb_easy_font: yedek)
//
//  Bileşenler (ödev tanımındaki adlarla):
//    FbxModel        ufbx ile mesh yükler, VBO'ya aktarır, çizer
//    PhysObj         nesne + çarpışma primitifi (Küre / Silindir / Kapsül)
//    CollisionSystem geniş faz + 6 kombinasyonlu analitik dar faz,
//                    GJK ile çapraz doğrulama, ikili arama ile ayırma
//    Camera          Orbit ve Arcball (quaternion) modları
//    Frustum         6 düzlemli View Frustum Culling
// =============================================================================
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "ufbx.h"
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_easy_font.h"   // public domain, Sean Barrett
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"    // public domain, Sean Barrett
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using glm::vec2;
using glm::vec3;
using glm::vec4;
using glm::mat4;
using glm::quat;

static const float PI = 3.14159265358979f;

// -----------------------------------------------------------------------------
//  Shader (GLSL 1.20, OpenGL 2.1 uyumlu)
// -----------------------------------------------------------------------------
// Tek program, birkaç çizim modu (uMode):
//   0 model (aydınlatmalı)   1 gölge (düz renk)   2 çizgi (wireframe)
//   3 gökyüzü (tam ekran)    4 zemin (prosedürel) 5 arayüz (panel + yazı)
static const char *VS_SRC = R"(
#version 120
attribute vec3 aPos;
attribute vec3 aNor;
attribute vec3 aCol;
uniform mat4 uMVP;
uniform mat4 uModel;
varying vec3 vNor;
varying vec3 vCol;
varying vec3 vWorld;
void main() {
    vWorld = (uModel * vec4(aPos, 1.0)).xyz;
    vNor = mat3(uModel) * aNor;
    vCol = aCol;
    gl_Position = uMVP * vec4(aPos, 1.0);
}
)";

static const char *FS_SRC = R"(
#version 120
varying vec3 vNor;
varying vec3 vCol;
varying vec3 vWorld;
uniform int uMode;
uniform float uAlpha;
uniform vec4 uFlatColor;
uniform vec3 uCamPos;
uniform vec3 uSunDir;
uniform mat4 uInvVP;
uniform float uHighlight;
uniform vec3 uTint;          // vurgu rengi: altın = seçili, mercan = çarpışıyor
uniform sampler2D uTex;

// "altın saat" paleti
const vec3 SUN      = vec3(1.08, 0.86, 0.64);
const vec3 SKY_TOP  = vec3(0.12, 0.20, 0.40);
const vec3 HORIZON  = vec3(0.98, 0.70, 0.50);
const vec3 SKY_AMB  = vec3(0.40, 0.50, 0.70);
const vec3 GRND_AMB = vec3(0.34, 0.27, 0.20);
const float PI = 3.14159265;

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}

vec3 skyColor(vec3 d) {
    vec3 c = mix(HORIZON, SKY_TOP, pow(clamp(d.y, 0.0, 1.0), 0.5));
    c = mix(c, HORIZON * 0.8, clamp(-d.y * 5.0, 0.0, 1.0));
    float s = max(dot(d, uSunDir), 0.0);
    c += SUN * (pow(s, 10.0) * 0.30 + pow(s, 90.0) * 0.35 + pow(s, 900.0) * 1.6);   // hale + güneş diski
    return c;
}

vec3 applyFog(vec3 c, vec3 p) {
    // Sis sahneye bağlıdır: göbekten uzaklaştıkça ufka karışır; kamera ne kadar
    // uzakta olursa olsun sahnenin kendisi net kalır. Üstüne hafif hava perspektifi.
    vec3 v = p - uCamPos;
    float atmosfer = smoothstep(24.0, 125.0, length(p.xz));
    float hava = 1.0 - exp(-pow(length(v) * 0.008, 1.5));
    float f = clamp(max(atmosfer, hava * 0.45), 0.0, 1.0);
    vec3 d = normalize(v);
    return mix(c, skyColor(vec3(d.x, 0.04, d.z)), f);
}

// Prosedürel zemin: çim, göbek adası, asfalt, şeritler, kaldırım, döşeme
vec3 groundColor(vec2 p, out float spec) {
    float r = length(p);
    float a = atan(p.y, p.x) / (2.0 * PI) + 0.5;   // 0..1
    float n = noise(p * 0.3) * 0.6 + noise(p * 1.9) * 0.3 + noise(p * 11.0) * 0.1;
    vec3 c = mix(vec3(0.16, 0.30, 0.10), vec3(0.30, 0.46, 0.15), n);
    spec = 0.04;
    if (r < 3.3) {                                        // bakımlı ada çimi, biçme şeritleri
        c = mix(vec3(0.24, 0.38, 0.13), vec3(0.31, 0.46, 0.17), noise(p * 2.5));
        c *= 0.93 + 0.07 * step(0.5, fract(p.x * 0.55 + p.y * 0.2));
    } else if (r < 3.6) {                                 // taş bordür
        c = vec3(0.74, 0.71, 0.66) * (0.88 + 0.12 * noise(p * 9.0));
        c *= 1.0 - 0.25 * step(0.97, fract(a * 72.0));
        spec = 0.15;
    } else if (r < 6.4) {                                 // asfalt
        c = vec3(0.16, 0.16, 0.18) * (0.82 + 0.36 * noise(p * 16.0));
        spec = 0.30;
        float dash = step(fract(a * 24.0), 0.55);
        float orta = 1.0 - smoothstep(0.05, 0.08, abs(r - 5.0));
        c = mix(c, vec3(0.94, 0.86, 0.62), orta * dash * 0.9);
        float kenar = (1.0 - smoothstep(0.035, 0.055, abs(r - 3.78))) + (1.0 - smoothstep(0.035, 0.055, abs(r - 6.22)));
        c = mix(c, vec3(0.90, 0.90, 0.88), clamp(kenar, 0.0, 1.0) * 0.8);
    } else if (r < 6.7) {                                 // kırmızı-beyaz kaldırım taşı
        c = mix(vec3(0.74, 0.14, 0.11), vec3(0.92, 0.90, 0.86), step(0.5, fract(a * 56.0)));
        spec = 0.25;
    } else if (r < 8.0) {                                 // yaya yolu döşemesi
        vec2 q = p * 1.5;
        vec2 g = abs(fract(q) - 0.5);
        float derz = smoothstep(0.45, 0.49, max(g.x, g.y));
        c = mix(vec3(0.62, 0.56, 0.48), vec3(0.72, 0.66, 0.57), hash(floor(q))) * (1.0 - 0.35 * derz);
        spec = 0.10;
    }
    return c;
}

vec3 shade(vec3 base, vec3 N, vec3 P, float spec) {
    vec3 V = normalize(uCamPos - P);
    float diff = max(dot(N, uSunDir), 0.0);
    vec3 amb = mix(GRND_AMB, SKY_AMB, N.y * 0.5 + 0.5);
    vec3 H = normalize(uSunDir + V);
    float sp = pow(max(dot(N, H), 0.0), 48.0) * spec * diff;
    float rim = pow(1.0 - max(dot(N, V), 0.0), 3.0);
    return base * (amb * 0.52 + SUN * diff * 0.92) + SUN * sp + SKY_AMB * rim * 0.16;
}

void main() {
    if (uMode == 1) { gl_FragColor = uFlatColor; return; }
    if (uMode == 2) { gl_FragColor = vec4(vCol, uAlpha); return; }
    if (uMode == 5) {   // arayüz: vNor.x < 0 düz renk, değilse yazı atlası; vNor.z = alfa
        float a = vNor.x < -0.5 ? 1.0 : texture2D(uTex, vNor.xy).a;
        gl_FragColor = vec4(vCol, a * vNor.z * uAlpha);
        return;
    }
    if (uMode == 3) {   // gökyüzü: piksel başına bakış yönü
        vec4 q = uInvVP * vec4(vWorld.xy, 1.0, 1.0);
        gl_FragColor = vec4(skyColor(normalize(q.xyz / q.w - uCamPos)), 1.0);
        return;
    }
    vec3 N = normalize(vNor);
    vec3 base = vCol;
    float spec = 0.35;
    if (uMode == 4) { base = groundColor(vWorld.xz, spec); N = vec3(0.0, 1.0, 0.0); }
    vec3 c = shade(base, N, vWorld, spec);
    if (uMode == 0 && uHighlight > 0.0) {   // seçili / çarpışan nesne: renkli kenar ışığı
        float rim = pow(1.0 - max(dot(N, normalize(uCamPos - vWorld)), 0.0), 2.0);
        c += uTint * (0.12 + rim) * uHighlight;
    }
    c = applyFog(c, vWorld);
    c = c / (1.0 + c * 0.22) * 1.10;   // yumuşak ton eşleme
    gl_FragColor = vec4(c, 1.0);
}
)";

struct Shader {
    GLuint prog = 0;
    GLint aPos, aNor, aCol;
    GLint uMVP, uModel, uMode, uAlpha, uFlatColor, uCamPos, uSunDir, uInvVP, uHighlight, uTint, uTex;

    static GLuint derle(GLenum tur, const char *kaynak) {
        GLuint s = glCreateShader(tur);
        glShaderSource(s, 1, &kaynak, nullptr);
        glCompileShader(s);
        GLint ok;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            fprintf(stderr, "Shader derleme hatası:\n%s\n", log);
        }
        return s;
    }
    void build() {
        prog = glCreateProgram();
        glAttachShader(prog, derle(GL_VERTEX_SHADER, VS_SRC));
        glAttachShader(prog, derle(GL_FRAGMENT_SHADER, FS_SRC));
        glLinkProgram(prog);
        GLint ok;
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
            fprintf(stderr, "Shader bağlama hatası:\n%s\n", log);
        }
        aPos = glGetAttribLocation(prog, "aPos");
        aNor = glGetAttribLocation(prog, "aNor");
        aCol = glGetAttribLocation(prog, "aCol");
        uMVP = glGetUniformLocation(prog, "uMVP");
        uModel = glGetUniformLocation(prog, "uModel");
        uMode = glGetUniformLocation(prog, "uMode");
        uAlpha = glGetUniformLocation(prog, "uAlpha");
        uFlatColor = glGetUniformLocation(prog, "uFlatColor");
        uCamPos = glGetUniformLocation(prog, "uCamPos");
        uSunDir = glGetUniformLocation(prog, "uSunDir");
        uInvVP = glGetUniformLocation(prog, "uInvVP");
        uHighlight = glGetUniformLocation(prog, "uHighlight");
        uTint = glGetUniformLocation(prog, "uTint");
        uTex = glGetUniformLocation(prog, "uTex");
    }
    void bindLayout() const;
};

struct Vertex {
    vec3 p, n, c;   // konum, normal (arayüzde: u, v, alfa), renk -> 9 float
};

void Shader::bindLayout() const {
    glVertexAttribPointer(aPos, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)0);
    glVertexAttribPointer(aNor, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)(3 * sizeof(float)));
    glVertexAttribPointer(aCol, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)(6 * sizeof(float)));
}

// -----------------------------------------------------------------------------
//  FbxModel
// -----------------------------------------------------------------------------
struct FbxModel {
    std::string path;
    GLuint vbo = 0;
    GLsizei vertexCount = 0;
    vec3 bmin{1e9f}, bmax{-1e9f};   // yerel AABB; taban y=0'da, XZ merkezi orijinde

    bool load(const std::string &dosya) {
        path = dosya;
        ufbx_load_opts opts = {};
        opts.target_axes = ufbx_axes_right_handed_y_up;   // OpenGL kuralı: Y yukarı
        opts.target_unit_meters = 1.0f;
        opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
        opts.generate_missing_normals = true;

        ufbx_error err;
        ufbx_scene *sahne = ufbx_load_file(dosya.c_str(), &opts, &err);
        if (!sahne) {
            char buf[512];
            ufbx_format_error(buf, sizeof(buf), &err);
            fprintf(stderr, "FBX yüklenemedi (%s):\n%s\n", dosya.c_str(), buf);
            return false;
        }

        std::vector<Vertex> kose;
        std::vector<uint32_t> ucgen;

        for (size_t ni = 0; ni < sahne->nodes.count; ni++) {
            ufbx_node *dugum = sahne->nodes.data[ni];
            ufbx_mesh *mesh = dugum->mesh;
            if (!mesh) continue;

            ufbx_matrix M = dugum->geometry_to_world;      // hiyerarşi dahil dünya matrisi
            ufbx_matrix MN = ufbx_matrix_for_normals(&M);  // normaller için ters-devrik
            ucgen.resize(mesh->max_face_triangles * 3);

            for (size_t fi = 0; fi < mesh->faces.count; fi++) {
                vec3 renk(0.7f);
                if (mesh->face_material.count > 0 && mesh->materials.count > 0) {
                    uint32_t mi = mesh->face_material.data[fi];
                    if (mi < mesh->materials.count) {
                        const ufbx_material *mat = mesh->materials.data[mi];
                        ufbx_vec4 v = mat->pbr.base_color.has_value ? mat->pbr.base_color.value_vec4
                                                                    : mat->fbx.diffuse_color.value_vec4;
                        renk = vec3(v.x, v.y, v.z);
                    }
                }
                uint32_t n = ufbx_triangulate_face(ucgen.data(), ucgen.size(), mesh, mesh->faces.data[fi]);
                for (uint32_t k = 0; k < n * 3; k++) {
                    uint32_t ix = ucgen[k];
                    ufbx_vec3 p = ufbx_transform_position(&M, ufbx_get_vertex_vec3(&mesh->vertex_position, ix));
                    ufbx_vec3 nn;   // normal yoksa yukarı
                    nn.x = 0, nn.y = 1, nn.z = 0;
                    if (mesh->vertex_normal.exists)
                        nn = ufbx_transform_direction(&MN, ufbx_get_vertex_vec3(&mesh->vertex_normal, ix));
                    Vertex v{vec3(p.x, p.y, p.z), glm::normalize(vec3(nn.x, nn.y, nn.z)), renk};
                    kose.push_back(v);
                    bmin = glm::min(bmin, v.p);
                    bmax = glm::max(bmax, v.p);
                }
            }
        }
        ufbx_free_scene(sahne);
        if (kose.empty()) {
            fprintf(stderr, "%s: mesh bulunamadı\n", dosya.c_str());
            return false;
        }

        vec3 kaydir(-(bmin.x + bmax.x) * 0.5f, -bmin.y, -(bmin.z + bmax.z) * 0.5f);
        for (auto &v : kose) v.p += kaydir;
        bmin += kaydir;
        bmax += kaydir;

        vertexCount = (GLsizei)kose.size();
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, kose.size() * sizeof(Vertex), kose.data(), GL_STATIC_DRAW);
        vec3 s = bmax - bmin;
        printf("[FBX] %-18s %5d üçgen  %.2f x %.2f x %.2f m\n", dosya.c_str(), vertexCount / 3, s.x, s.y, s.z);
        return true;
    }

    void draw(const Shader &sh, const mat4 &viewProj, const mat4 &model, int mod = 0) const {
        mat4 mvp = viewProj * model;
        glUniformMatrix4fv(sh.uMVP, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniformMatrix4fv(sh.uModel, 1, GL_FALSE, glm::value_ptr(model));
        glUniform1i(sh.uMode, mod);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        sh.bindLayout();
        glDrawArrays(GL_TRIANGLES, 0, vertexCount);
    }
};

// -----------------------------------------------------------------------------
//  Shape: dünya uzayında bir çarpışma primitifi. Üç tip de aynı parametrelerle
//  ifade edilir:  merkez c, birim eksen a, yarıçap r, yarı uzunluk h
//    Küre    : h = 0
//    Silindir: eksen boyunca [-h, h] aralığında, r yarıçaplı dolu silindir
//    Kapsül  : [c - h a, c + h a] segmentinin r kadar şişirilmiş hali
// -----------------------------------------------------------------------------
enum PrimType { PRIM_SPHERE = 0, PRIM_CYLINDER = 1, PRIM_CAPSULE = 2 };
static const char *PRIM_ADI[] = {"Kure", "Silindir", "Kapsul"};   // HUD (ASCII)
static const char *PRIM_ADI_TR[] = {"Küre", "Silindir", "Kapsül"}; // konsol

struct Shape {
    PrimType type;
    vec3 c, a;
    float r, h;
    vec3 segA() const { return c - a * h; }
    vec3 segB() const { return c + a * h; }
};

// -----------------------------------------------------------------------------
//  PhysObj
// -----------------------------------------------------------------------------
struct PhysObj {
    std::string name;
    FbxModel *model = nullptr;
    PrimType type = PRIM_SPHERE;
    vec3 pos{0};        // modelin yere bastığı noktanın dünya konumu
    float yaw = 0;      // Y ekseni etrafında dönüş
    float tilt = 0;     // yerel X ekseni etrafında devrilme (ör. yere yatmış varil)

    // primitif, modelin yerel uzayında
    vec3 lc{0};         // yerel merkez
    vec3 la{0, 1, 0};   // yerel eksen
    float r = 1, h = 0;

    bool overlapping = false;   // bu karede gerçekten kesişiyor mu
    float hitFlash = 0;         // tepki modunda çarpışma anını kısa süre göstermek için
    bool visible = true;

    mat4 modelMatrix() const {
        mat4 M = glm::rotate(glm::translate(mat4(1), pos), yaw, vec3(0, 1, 0));
        return tilt != 0 ? glm::rotate(M, tilt, vec3(1, 0, 0)) : M;
    }
    Shape shape() const {
        mat4 M = modelMatrix();
        return Shape{type, vec3(M * vec4(lc, 1)), glm::normalize(vec3(M * vec4(la, 0))), r, h};
    }
    // primitifi tamamen saran küre yarıçapı (geniş faz)
    float boundRadius() const {
        if (type == PRIM_SPHERE) return r;
        if (type == PRIM_CAPSULE) return h + r;
        return std::sqrt(r * r + h * h);
    }
    // Culling yarıçapı: hem primitifi hem modelin kendisini sarar. Primitif modelin
    // AABB merkezinde durduğu için iki küre aynı merkezlidir; büyüğü alınır. Böylece
    // primitiften taşan model köşeleri (ör. arabanın tavanı) ekran kenarında erken kaybolmaz.
    float cullRadius() const { return std::max(boundRadius(), 0.5f * glm::length(model->bmax - model->bmin)); }

    // Primitifi modelin AABB'sinden otomatik yerleştir
    void fit(PrimType t) {
        type = t;
        vec3 s = model->bmax - model->bmin;
        lc = (model->bmin + model->bmax) * 0.5f;
        int uzun = 0;   // en uzun AABB ekseni
        if (s.y > s[uzun]) uzun = 1;
        if (s.z > s[uzun]) uzun = 2;
        la = vec3(0);
        la[uzun] = 1;
        float dikKesit = 0;   // eksene dik iki boyutun büyüğü
        for (int i = 0; i < 3; i++)
            if (i != uzun) dikKesit = std::max(dikKesit, s[i]);

        if (t == PRIM_SPHERE) {
            r = 0.5f * glm::length(s);
            h = 0;
        } else if (t == PRIM_CYLINDER) {
            // en uzun eksen boyunca; dik kesit dairesi kesit dikdörtgenini değil
            // dönel cismi saracak şekilde (varil/ağaç gibi yuvarlak modeller için)
            r = 0.5f * dikKesit;
            h = 0.5f * s[uzun];
        } else {
            r = 0.5f * dikKesit;
            h = std::max(0.0f, 0.5f * s[uzun] - r);
        }
    }
};

// -----------------------------------------------------------------------------
//  Geometri yardımcıları
// -----------------------------------------------------------------------------
static vec3 segmentClosest(const vec3 &p, const vec3 &a, const vec3 &b) {
    vec3 ab = b - a;
    float L2 = glm::dot(ab, ab);
    if (L2 < 1e-10f) return a;
    return a + ab * glm::clamp(glm::dot(p - a, ab) / L2, 0.0f, 1.0f);
}

// İki segment arası en kısa uzaklığın karesi (Ericson, RTCD §5.1.9)
static float segSegDist2(vec3 p1, vec3 q1, vec3 p2, vec3 q2) {
    const float EPS = 1e-9f;
    vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    float a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
    float s = 0, t = 0;
    if (a <= EPS && e <= EPS) return glm::dot(r, r);
    if (a <= EPS) {
        t = glm::clamp(f / e, 0.0f, 1.0f);
    } else {
        float c = glm::dot(d1, r);
        if (e <= EPS) {
            s = glm::clamp(-c / a, 0.0f, 1.0f);
        } else {
            float b = glm::dot(d1, d2), payda = a * e - b * b;
            s = payda > EPS ? glm::clamp((b * f - c * e) / payda, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0) { t = 0; s = glm::clamp(-c / a, 0.0f, 1.0f); }
            else if (t > 1) { t = 1; s = glm::clamp((b - c) / a, 0.0f, 1.0f); }
        }
    }
    vec3 k = (p1 + d1 * s) - (p2 + d2 * t);
    return glm::dot(k, k);
}

// Noktanın (keyfi eksenli) dolu silindire uzaklığı; içerideyse 0
static float pointCylinderDist(const vec3 &p, const Shape &cy) {
    vec3 v = p - cy.c;
    float y = glm::dot(v, cy.a);                     // eksen boyunca bileşen
    float radyal = glm::length(v - y * cy.a);        // eksene dik uzaklık
    float dr = std::max(radyal - cy.r, 0.0f);
    float dy = std::max(std::fabs(y) - cy.h, 0.0f);
    return std::sqrt(dr * dr + dy * dy);
}

// -----------------------------------------------------------------------------
//  GJK (Gilbert-Johnson-Keerthi) kesişim testi
//  Analitik testlerden bağımsız ikinci bir yöntem: yalnızca "destek fonksiyonu"
//  gerektirir. Burada (1) eksenleri paralel olmayan silindir çiftleri için ve
//  (2) analitik testlerin doğruluğunu çapraz kontrol etmek için kullanılır.
// -----------------------------------------------------------------------------
static vec3 support(const Shape &s, const vec3 &d) {
    float dl = glm::length(d);
    vec3 dn = dl > 1e-12f ? d / dl : vec3(1, 0, 0);
    float da = glm::dot(dn, s.a);
    switch (s.type) {
        case PRIM_SPHERE: return s.c + s.r * dn;
        case PRIM_CAPSULE: return s.c + (da >= 0 ? s.h : -s.h) * s.a + s.r * dn;
        case PRIM_CYLINDER: {
            vec3 dik = dn - da * s.a;
            float dikL = glm::length(dik);
            vec3 p = s.c + (da >= 0 ? s.h : -s.h) * s.a;
            if (dikL > 1e-9f) p += s.r * dik / dikL;
            return p;
        }
    }
    return s.c;
}

namespace gjk {
static vec3 tripleCross(const vec3 &a, const vec3 &b, const vec3 &c) { return glm::cross(glm::cross(a, b), c); }

// simplex: p[0] en yeni nokta. Orijini içeriyorsa true; değilse d'yi günceller.
static bool line(vec3 *p, int &n, vec3 &d) {
    vec3 a = p[0], b = p[1], ab = b - a, ao = -a;
    if (glm::dot(ab, ao) > 0) d = tripleCross(ab, ao, ab);
    else { n = 1; d = ao; }
    return glm::dot(d, d) < 1e-14f;   // orijin doğrunun üzerinde
}
static bool triangle(vec3 *p, int &n, vec3 &d) {
    vec3 a = p[0], b = p[1], c = p[2];
    vec3 ab = b - a, ac = c - a, ao = -a, abc = glm::cross(ab, ac);
    if (glm::dot(glm::cross(abc, ac), ao) > 0) {
        if (glm::dot(ac, ao) > 0) { p[1] = c; n = 2; d = tripleCross(ac, ao, ac); return glm::dot(d, d) < 1e-14f; }
        n = 2; return line(p, n, d);
    }
    if (glm::dot(glm::cross(ab, abc), ao) > 0) { n = 2; return line(p, n, d); }
    float s = glm::dot(abc, ao);
    if (std::fabs(s) < 1e-12f) return true;   // orijin üçgen düzleminde
    if (s > 0) d = abc;
    else { p[1] = c; p[2] = b; d = -abc; }
    return false;
}
static bool tetra(vec3 *p, int &n, vec3 &d) {
    vec3 a = p[0], b = p[1], c = p[2], e = p[3];
    vec3 ab = b - a, ac = c - a, ae = e - a, ao = -a;
    vec3 abc = glm::cross(ab, ac), ace = glm::cross(ac, ae), aeb = glm::cross(ae, ab);
    if (glm::dot(abc, ao) > 0) { n = 3; return triangle(p, n, d); }
    if (glm::dot(ace, ao) > 0) { p[1] = c; p[2] = e; n = 3; return triangle(p, n, d); }
    if (glm::dot(aeb, ao) > 0) { p[1] = e; p[2] = b; n = 3; return triangle(p, n, d); }
    return true;
}

static bool intersect(const Shape &A, const Shape &B) {
    vec3 d = A.c - B.c;
    if (glm::dot(d, d) < 1e-12f) return true;
    vec3 p[4];
    int n = 1;
    p[0] = support(A, d) - support(B, -d);
    d = -p[0];
    for (int it = 0; it < 64; it++) {
        if (glm::dot(d, d) < 1e-14f) return true;
        vec3 yeni = support(A, d) - support(B, -d);
        if (glm::dot(yeni, d) < 0) return false;   // orijini geçemedi -> ayrık
        for (int i = n; i > 0; i--) p[i] = p[i - 1];
        p[0] = yeni;
        n++;
        bool icinde = n == 2 ? line(p, n, d) : n == 3 ? triangle(p, n, d) : tetra(p, n, d);
        if (icinde) return true;
    }
    return true;   // yakınsamadıysa temas kabul
}
}  // namespace gjk

// -----------------------------------------------------------------------------
//  CollisionSystem
// -----------------------------------------------------------------------------
struct CollisionSystem {
    // istatistikler (HUD'da gösterilir)
    int narrowTests = 0, broadRejected = 0, overlaps = 0;
    std::vector<std::pair<int, int>> pairs;   // bu karede kesişen çiftler

    // ---------- 6 kombinasyon için analitik testler ----------
    static bool sphereSphere(const Shape &a, const Shape &b) {
        vec3 d = a.c - b.c;
        float r = a.r + b.r;
        return glm::dot(d, d) <= r * r;
    }
    static bool sphereCylinder(const Shape &s, const Shape &cy) { return pointCylinderDist(s.c, cy) <= s.r; }
    static bool sphereCapsule(const Shape &s, const Shape &k) {
        vec3 d = s.c - segmentClosest(s.c, k.segA(), k.segB());
        float r = s.r + k.r;
        return glm::dot(d, d) <= r * r;
    }
    static bool cylinderCylinder(const Shape &a, const Shape &b) {
        if (std::fabs(glm::dot(a.a, b.a)) > 0.9999f) {
            // Paralel eksenler: eksen boyunca aralıklar örtüşmeli VE dik düzlemdeki
            // daireler kesişmeli. Bu durumda test kapalı formda ve kesindir.
            vec3 d = b.c - a.c;
            float ay = glm::dot(d, a.a);
            float yatay = glm::length(d - ay * a.a);
            return std::fabs(ay) <= a.h + b.h && yatay <= a.r + b.r;
        }
        return gjk::intersect(a, b);   // genel durum
    }
    static bool cylinderCapsule(const Shape &cy, const Shape &k) {
        // f(t) = uzaklık(A + t(B - A), silindir) dışbükeydir (dışbükey kümeye uzaklık
        // dışbükeydir ve doğrusal parametreleme bunu korur) -> üçlü arama ile minimum.
        vec3 A = k.segA(), AB = k.segB() - A;
        float lo = 0, hi = 1;
        for (int i = 0; i < 40; i++) {
            float m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
            if (pointCylinderDist(A + AB * m1, cy) < pointCylinderDist(A + AB * m2, cy)) hi = m2;
            else lo = m1;
        }
        return pointCylinderDist(A + AB * (0.5f * (lo + hi)), cy) <= k.r;
    }
    static bool capsuleCapsule(const Shape &a, const Shape &b) {
        float r = a.r + b.r;
        return segSegDist2(a.segA(), a.segB(), b.segA(), b.segB()) <= r * r;
    }

    // Tipe göre yönlendirme
    static bool test(Shape a, Shape b) {
        if (a.type > b.type) std::swap(a, b);
        switch (a.type * 3 + b.type) {
            case PRIM_SPHERE * 3 + PRIM_SPHERE:     return sphereSphere(a, b);
            case PRIM_SPHERE * 3 + PRIM_CYLINDER:   return sphereCylinder(a, b);
            case PRIM_SPHERE * 3 + PRIM_CAPSULE:    return sphereCapsule(a, b);
            case PRIM_CYLINDER * 3 + PRIM_CYLINDER: return cylinderCylinder(a, b);
            case PRIM_CYLINDER * 3 + PRIM_CAPSULE:  return cylinderCapsule(a, b);
            case PRIM_CAPSULE * 3 + PRIM_CAPSULE:   return capsuleCapsule(a, b);
        }
        return false;
    }

    // Geniş faz + dar faz: iki nesne kesişiyor mu
    static bool pairOverlap(const PhysObj &A, const PhysObj &B, bool *broadOut = nullptr) {
        Shape a = A.shape(), b = B.shape();
        float R = A.boundRadius() + B.boundRadius();
        vec3 d = a.c - b.c;
        if (glm::dot(d, d) > R * R) {
            if (broadOut) *broadOut = true;
            return false;
        }
        if (broadOut) *broadOut = false;
        return test(a, b);
    }

    // i. nesne herhangi bir nesneyle kesişiyor mu (hareket kısıtı için)
    static int firstHit(const std::vector<PhysObj> &o, size_t i) {
        for (size_t j = 0; j < o.size(); j++)
            if (j != i && pairOverlap(o[i], o[j])) return (int)j;
        return -1;
    }

    // i. nesneyi j'den yatay düzlemde ayır: en küçük kaydırma miktarı ikili aramayla
    // bulunur. Test fonksiyonundan bağımsız olduğu için her primitif çiftinde çalışır.
    static void separate(std::vector<PhysObj> &o, size_t i, size_t j) {
        vec3 yon = o[i].shape().c - o[j].shape().c;
        yon.y = 0;
        yon = glm::length(yon) > 1e-4f ? glm::normalize(yon) : vec3(1, 0, 0);
        vec3 bas = o[i].pos;
        float lo = 0, hi = o[i].boundRadius() + o[j].boundRadius() + 0.01f;
        for (int k = 0; k < 24; k++) {
            float m = 0.5f * (lo + hi);
            o[i].pos = bas + yon * m;
            if (pairOverlap(o[i], o[j])) lo = m;
            else hi = m;
        }
        o[i].pos = bas + yon * (hi + 0.002f);
    }

    // Her karede tüm çiftler: n(n-1)/2
    void update(std::vector<PhysObj> &o) {
        narrowTests = broadRejected = overlaps = 0;
        pairs.clear();
        for (auto &x : o) x.overlapping = false;
        for (size_t i = 0; i < o.size(); i++)
            for (size_t j = i + 1; j < o.size(); j++) {
                bool elendi;
                bool hit = pairOverlap(o[i], o[j], &elendi);
                if (elendi) { broadRejected++; continue; }
                narrowTests++;
                if (hit) {
                    o[i].overlapping = o[j].overlapping = true;
                    overlaps++;
                    pairs.push_back({(int)i, (int)j});
                }
            }
    }
};

// -----------------------------------------------------------------------------
//  Camera: Orbit (yaw/pitch) ve Arcball (quaternion) modları
// -----------------------------------------------------------------------------
struct Camera {
    enum Mode { ORBIT, ARCBALL } mode = ORBIT;
    vec3 target{0, 1, 0};
    float yaw = 0.6f, pitch = 0.45f, dist = 18.0f;
    quat rot{1, 0, 0, 0};   // arcball yönelimi
    float fov = 50.0f, znear = 0.1f, zfar = 150.0f;

    quat orientation() const {
        if (mode == ARCBALL) return rot;
        return glm::angleAxis(yaw, vec3(0, 1, 0)) * glm::angleAxis(-pitch, vec3(1, 0, 0));
    }
    vec3 eye() const { return target + orientation() * vec3(0, 0, dist); }
    vec3 right() const { return orientation() * vec3(1, 0, 0); }
    vec3 up() const { return orientation() * vec3(0, 1, 0); }
    mat4 view() const { return glm::lookAt(eye(), target, up()); }
    mat4 proj(float aspect) const { return glm::perspective(glm::radians(fov), aspect, znear, zfar); }

    void toggleMode() {
        if (mode == ORBIT) {
            rot = orientation();
            mode = ARCBALL;
        } else {
            // arcball yöneliminden yaw/pitch'i geri çıkar
            vec3 f = rot * vec3(0, 0, 1);
            pitch = glm::clamp(std::asin(glm::clamp(f.y, -1.0f, 1.0f)), -1.5f, 1.5f);
            yaw = std::atan2(f.x, f.z);
            mode = ORBIT;
        }
    }
    void reset() {
        Mode m = mode;
        *this = Camera();
        if (m == ARCBALL) toggleMode();
    }
    // Klavye ile döndürme (iki modda da)
    void turn(float dYaw, float dPitch) {
        if (mode == ORBIT) {
            yaw += dYaw;
            pitch = glm::clamp(pitch + dPitch, -1.5f, 1.5f);   // kutuplarda takılmasın
        } else {
            rot = glm::normalize(glm::angleAxis(dYaw, vec3(0, 1, 0)) * glm::angleAxis(-dPitch, right()) * rot);
        }
    }
    // Shoemake arcball: ekran noktasını sanal küreye izdüşür
    static vec3 toSphere(double x, double y, int w, int h) {
        float s = (float)std::min(w, h);
        vec3 v((2.0f * (float)x - w) / s, (h - 2.0f * (float)y) / s, 0);
        float d2 = v.x * v.x + v.y * v.y;
        if (d2 <= 1) v.z = std::sqrt(1 - d2);
        else v = glm::normalize(v);
        return v;
    }
    void arcballDrag(double x0, double y0, double x1, double y1, int w, int h) {
        vec3 v0 = toSphere(x0, y0, w, h), v1 = toSphere(x1, y1, w, h);
        vec3 eksen = glm::cross(v0, v1);
        if (glm::length(eksen) < 1e-7f) return;
        float aci = std::acos(glm::clamp(glm::dot(v0, v1), -1.0f, 1.0f));
        // sahneyi R kadar döndürmek = kamerayı R^-1 kadar döndürmek
        rot = glm::normalize(glm::angleAxis(-2.0f * aci, rot * glm::normalize(eksen)) * rot);
    }
    void orbitDrag(float dx, float dy) { turn(-dx * 0.005f, dy * 0.005f); }
    void zoom(float k) { dist = glm::clamp(dist * k, 2.0f, 90.0f); }
    void pan(float dx, float dy) { target += (-dx * right() + dy * up()) * (dist * 0.0015f); }
};

// -----------------------------------------------------------------------------
//  Frustum (Gribb & Hartmann düzlem çıkarımı)
// -----------------------------------------------------------------------------
struct Frustum {
    vec4 planes[6];   // içerisi: dot(n, p) + d >= 0
    mat4 viewProj{1};

    void extract(const mat4 &m) {
        viewProj = m;
        auto satir = [&](int i) { return vec4(m[0][i], m[1][i], m[2][i], m[3][i]); };   // GLM sütun-öncelikli
        vec4 r0 = satir(0), r1 = satir(1), r2 = satir(2), r3 = satir(3);
        planes[0] = r3 + r0; planes[1] = r3 - r0;   // sol, sağ
        planes[2] = r3 + r1; planes[3] = r3 - r1;   // alt, üst
        planes[4] = r3 + r2; planes[5] = r3 - r2;   // yakın, uzak
        for (auto &p : planes) p /= glm::length(vec3(p));
    }
    bool sphereVisible(const vec3 &c, float r) const {
        for (const auto &p : planes)
            if (glm::dot(vec3(p), c) + p.w < -r) return false;
        return true;
    }
    void corners(vec3 out[8]) const {
        mat4 inv = glm::inverse(viewProj);
        int k = 0;
        for (int z = -1; z <= 1; z += 2)
            for (int y = -1; y <= 1; y += 2)
                for (int x = -1; x <= 1; x += 2) {
                    vec4 p = inv * vec4(x, y, z, 1);
                    out[k++] = vec3(p) / p.w;
                }
    }
};

// -----------------------------------------------------------------------------
//  LineBatch: wireframe çizgileri tek çizim çağrısında
// -----------------------------------------------------------------------------
struct LineBatch {
    std::vector<Vertex> v;
    GLuint vbo = 0;

    void line(const vec3 &a, const vec3 &b, const vec3 &c) {
        v.push_back({a, vec3(0, 1, 0), c});
        v.push_back({b, vec3(0, 1, 0), c});
    }
    void arc(const vec3 &m, const vec3 &u, const vec3 &w, float r, float a0, float a1, int seg, const vec3 &c) {
        for (int i = 0; i < seg; i++) {
            float t0 = a0 + (a1 - a0) * i / seg, t1 = a0 + (a1 - a0) * (i + 1) / seg;
            line(m + r * (std::cos(t0) * u + std::sin(t0) * w), m + r * (std::cos(t1) * u + std::sin(t1) * w), c);
        }
    }
    void circle(const vec3 &m, const vec3 &u, const vec3 &w, float r, const vec3 &c) { arc(m, u, w, r, 0, 2 * PI, 32, c); }
    static void basis(const vec3 &a, vec3 &u, vec3 &w) {
        vec3 yard = std::fabs(a.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
        u = glm::normalize(glm::cross(a, yard));
        w = glm::cross(a, u);
    }

    void shape(const Shape &s, const vec3 &c) {
        vec3 u, w;
        basis(s.a, u, w);
        if (s.type == PRIM_SPHERE) {
            circle(s.c, u, w, s.r, c);
            circle(s.c, u, s.a, s.r, c);
            circle(s.c, w, s.a, s.r, c);
            for (float k : {-0.6f, 0.6f}) circle(s.c + s.a * (k * s.r), u, w, s.r * std::sqrt(1 - k * k), c);
        } else if (s.type == PRIM_CYLINDER) {
            for (float k : {-1.0f, 0.0f, 1.0f}) circle(s.c + s.a * (k * s.h), u, w, s.r, c);
            for (int i = 0; i < 12; i++) {
                float t = 2 * PI * i / 12;
                vec3 o = s.r * (std::cos(t) * u + std::sin(t) * w);
                line(s.segA() + o, s.segB() + o, c);
            }
        } else {
            vec3 A = s.segA(), B = s.segB();
            circle(A, u, w, s.r, c);
            circle(B, u, w, s.r, c);
            for (int i = 0; i < 8; i++) {
                float t = 2 * PI * i / 8;
                vec3 o = s.r * (std::cos(t) * u + std::sin(t) * w);
                line(A + o, B + o, c);
            }
            arc(B, u, s.a, s.r, 0, PI, 16, c);
            arc(B, w, s.a, s.r, 0, PI, 16, c);
            arc(A, u, -s.a, s.r, 0, PI, 16, c);
            arc(A, w, -s.a, s.r, 0, PI, 16, c);
            circle(B + s.a * (0.7f * s.r), u, w, 0.714f * s.r, c);
            circle(A - s.a * (0.7f * s.r), u, w, 0.714f * s.r, c);
        }
    }

    void flush(const Shader &sh, const mat4 &viewProj, GLenum mode = GL_LINES, int shaderMode = 2) {
        if (v.empty()) return;
        if (!vbo) glGenBuffers(1, &vbo);
        mat4 I(1);
        glUniformMatrix4fv(sh.uMVP, 1, GL_FALSE, glm::value_ptr(viewProj));
        glUniformMatrix4fv(sh.uModel, 1, GL_FALSE, glm::value_ptr(I));
        glUniform1i(sh.uMode, shaderMode);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(Vertex), v.data(), GL_STREAM_DRAW);
        sh.bindLayout();
        glDrawArrays(mode, 0, (GLsizei)v.size());
        v.clear();
    }
};

// -----------------------------------------------------------------------------
//  Ui: ekran üstü arayüz. stb_truetype ile TrueType yazı tipi bir doku atlasına
//  basılır (Türkçe karakterler dahil). Paneller, rozetler ve yazılar tek bir
//  köşe dizisinde toplanıp tek çizim çağrısıyla gönderilir. Yazı tipi
//  bulunamazsa stb_easy_font'a geri düşülür.
// -----------------------------------------------------------------------------
struct Font {
    stbtt_packedchar r0[224];   // U+0020..U+00FF  (ASCII + Latin-1: ç ö ü Ç Ö Ü ·)
    stbtt_packedchar r1[66];    // U+011E..U+015F  (Ğ ğ İ ı Ş ş)
    float size = 0, ascent = 0;
};

static uint32_t utf8Next(const char *&s) {
    unsigned char c = (unsigned char)*s++;
    if (c < 0x80) return c;
    int n = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : 1;
    uint32_t cp = c & (0x3F >> n);
    for (int i = 0; i < n && (*s & 0xC0) == 0x80; i++) cp = (cp << 6) | (*s++ & 0x3F);
    return cp;
}

struct Ui {
    int AW = 1024, AH = 1024;
    float k = 1.0f;   // ekran ölçeği (Retina / yüksek DPI: 2.0). Yazılar bu ölçekte basılır, mantıksal boyutta çizilir.
    GLuint tex = 0, vbo = 0;
    bool ok = false;
    Font reg, bold, title, small;
    std::vector<Vertex> v;
    std::vector<unsigned char> ttfReg, ttfBold;

    static bool readFile(const std::string &yol, std::vector<unsigned char> &out) {
        FILE *f = fopen(yol.c_str(), "rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        out.resize((size_t)n);
        bool tamam = fread(out.data(), 1, (size_t)n, f) == (size_t)n;
        fclose(f);
        return tamam;
    }

    bool load(const std::string &regYol, const std::string &boldYol, float olcek) {
        k = std::max(1.0f, olcek);
        if (k > 1.25f) AW = AH = 2048;
        if (!readFile(regYol, ttfReg) || !readFile(boldYol, ttfBold)) {
            fprintf(stderr, "Yazı tipi bulunamadı (%s); basit yazıya geçiliyor.\n", regYol.c_str());
            return false;
        }
        std::vector<unsigned char> atlas(AW * AH);
        stbtt_pack_context pc;
        if (!stbtt_PackBegin(&pc, atlas.data(), AW, AH, 0, 1, nullptr)) return false;
        stbtt_PackSetOversampling(&pc, k > 1.5f ? 1 : 2, k > 1.5f ? 1 : 2);
        auto paketle = [&](Font &f, const std::vector<unsigned char> &ttf, float boyut) {
            f.size = boyut;
            stbtt_pack_range rg[2];
            memset(rg, 0, sizeof(rg));
            rg[0].font_size = boyut;
            rg[0].first_unicode_codepoint_in_range = 32;
            rg[0].num_chars = 224;
            rg[0].chardata_for_range = f.r0;
            rg[1].font_size = boyut;
            rg[1].first_unicode_codepoint_in_range = 0x11E;
            rg[1].num_chars = 66;
            rg[1].chardata_for_range = f.r1;
            stbtt_PackFontRanges(&pc, ttf.data(), 0, rg, 2);
            stbtt_fontinfo info;
            stbtt_InitFont(&info, ttf.data(), stbtt_GetFontOffsetForIndex(ttf.data(), 0));
            int asc, desc, gap;
            stbtt_GetFontVMetrics(&info, &asc, &desc, &gap);
            f.ascent = asc * stbtt_ScaleForPixelHeight(&info, boyut);
        };
        paketle(small, ttfReg, 13.0f * k);
        paketle(reg, ttfReg, 15.5f * k);
        paketle(bold, ttfBold, 15.5f * k);
        paketle(title, ttfBold, 25.0f * k);
        stbtt_PackEnd(&pc);

        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, AW, AH, 0, GL_ALPHA, GL_UNSIGNED_BYTE, atlas.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        ok = true;
        return true;
    }

    static const stbtt_packedchar *glyph(const Font &f, uint32_t cp, int &ix) {
        if (cp >= 32 && cp < 256) { ix = (int)cp - 32; return f.r0; }
        if (cp >= 0x11E && cp < 0x11E + 66) { ix = (int)cp - 0x11E; return f.r1; }
        ix = '?' - 32;
        return f.r0;
    }

    // --- düz şekiller (vNor.x = -1: dokusuz; vNor.z = alfa)
    void tri(vec2 a, vec2 b, vec2 c, vec3 col, float al) {
        vec3 n(-1, 0, al);
        v.push_back({vec3(a, 0), n, col});
        v.push_back({vec3(b, 0), n, col});
        v.push_back({vec3(c, 0), n, col});
    }
    void rect(float x0, float y0, float x1, float y1, vec3 col, float al) {
        tri({x0, y0}, {x1, y0}, {x1, y1}, col, al);
        tri({x0, y0}, {x1, y1}, {x0, y1}, col, al);
    }
    void roundRect(float x0, float y0, float x1, float y1, float r, vec3 col, float al) {
        r = std::min(r, 0.5f * std::min(x1 - x0, y1 - y0));
        vec2 merkez(0.5f * (x0 + x1), 0.5f * (y0 + y1));
        vec2 koseler[4] = {{x1 - r, y0 + r}, {x1 - r, y1 - r}, {x0 + r, y1 - r}, {x0 + r, y0 + r}};
        std::vector<vec2> kontur;
        for (int k = 0; k < 4; k++)
            for (int i = 0; i <= 6; i++) {
                float a = (-0.5f + k * 0.5f + i / 12.0f) * PI;
                kontur.push_back(koseler[k] + r * vec2(std::cos(a), std::sin(a)));
            }
        for (size_t i = 0; i < kontur.size(); i++) tri(merkez, kontur[i], kontur[(i + 1) % kontur.size()], col, al);
    }
    void dot(float cx, float cy, float r, vec3 col, float al) {
        for (int i = 0; i < 16; i++) {
            float a0 = 2 * PI * i / 16, a1 = 2 * PI * (i + 1) / 16;
            tri({cx, cy}, {cx + r * std::cos(a0), cy + r * std::sin(a0)}, {cx + r * std::cos(a1), cy + r * std::sin(a1)}, col, al);
        }
    }

    // --- yazı
    float textWidth(const Font &f, const char *s, float aralik = 0) const {
        if (!ok) return (float)stb_easy_font_width((char *)s) * 1.5f;
        float x = 0, y = 0, w = 0;   // atlas (basılı) birimlerinde
        while (*s) {
            uint32_t cp = utf8Next(s);
            int ix;
            const stbtt_packedchar *pcs = glyph(f, cp, ix);
            stbtt_aligned_quad q;
            stbtt_GetPackedQuad(pcs, AW, AH, ix, &x, &y, &q, 0);
            x += aralik * k;
            w = x;
        }
        return (w - aralik * k) / k;
    }
    // (x, y) yazının sol ÜST köşesi
    float text(float x, float y, const char *s, const Font &f, vec3 col, float al = 1.0f, float aralik = 0) {
        if (!ok) return fallbackText(x, y, s, col, al);
        float bx = 0, by = 0;              // atlas birimlerinde imleç
        float ox = x, oy = y + f.ascent / k; // mantıksal taban çizgisi
        while (*s) {
            uint32_t cp = utf8Next(s);
            int ix;
            const stbtt_packedchar *pcs = glyph(f, cp, ix);
            stbtt_aligned_quad q;
            stbtt_GetPackedQuad(pcs, AW, AH, ix, &bx, &by, &q, 0);
            bx += aralik * k;
            float x0 = ox + q.x0 / k, x1 = ox + q.x1 / k, y0 = oy + q.y0 / k, y1 = oy + q.y1 / k;
            Vertex a{{x0, y0, 0}, {q.s0, q.t0, al}, col}, b{{x1, y0, 0}, {q.s1, q.t0, al}, col};
            Vertex c{{x1, y1, 0}, {q.s1, q.t1, al}, col}, d{{x0, y1, 0}, {q.s0, q.t1, al}, col};
            v.insert(v.end(), {a, b, c, a, c, d});
        }
        return bx / k;
    }
    float textRight(float xr, float y, const char *s, const Font &f, vec3 col, float al = 1.0f) {
        return text(xr - textWidth(f, s), y, s, f, col, al);
    }
    // Yazı tipi yoksa: ASCII'ye indirgenmiş stb_easy_font
    float fallbackText(float x, float y, const char *s, vec3 col, float al) {
        std::string ascii;
        while (*s) {
            uint32_t cp = utf8Next(s);
            const char *tr = nullptr;
            switch (cp) {
                case 0xE7: tr = "c"; break; case 0xC7: tr = "C"; break; case 0x11F: tr = "g"; break;
                case 0x11E: tr = "G"; break; case 0x131: tr = "i"; break; case 0x130: tr = "I"; break;
                case 0xF6: tr = "o"; break; case 0xD6: tr = "O"; break; case 0x15F: tr = "s"; break;
                case 0x15E: tr = "S"; break; case 0xFC: tr = "u"; break; case 0xDC: tr = "U"; break;
                case 0xB7: tr = "-"; break; case 0xD7: tr = "x"; break; case 0xBB: tr = ">"; break;
            }
            if (tr) ascii += tr;
            else ascii += cp < 128 ? (char)cp : '?';
        }
        static char buf[60000];
        unsigned char rgba[4] = {255, 255, 255, 255};
        int quads = stb_easy_font_print(0, 0, (char *)ascii.c_str(), rgba, buf, sizeof(buf));
        for (int qd = 0; qd < quads; qd++) {
            vec2 k[4];
            for (int i = 0; i < 4; i++) {
                float *f = (float *)(buf + (qd * 4 + i) * 16);
                k[i] = vec2(x + f[0] * 1.5f, y + f[1] * 1.5f);
            }
            tri(k[0], k[1], k[2], col, al);
            tri(k[0], k[2], k[3], col, al);
        }
        return stb_easy_font_width((char *)ascii.c_str()) * 1.5f;
    }

    void flush(const Shader &sh, int w, int h) {
        if (v.empty()) return;
        if (!vbo) glGenBuffers(1, &vbo);
        mat4 ortho = glm::ortho(0.0f, (float)w, (float)h, 0.0f, -1.0f, 1.0f), I(1);
        glUniformMatrix4fv(sh.uMVP, 1, GL_FALSE, glm::value_ptr(ortho));
        glUniformMatrix4fv(sh.uModel, 1, GL_FALSE, glm::value_ptr(I));
        glUniform1i(sh.uMode, 5);
        glUniform1f(sh.uAlpha, 1.0f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glUniform1i(sh.uTex, 0);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, v.size() * sizeof(Vertex), v.data(), GL_STREAM_DRAW);
        sh.bindLayout();
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)v.size());
        v.clear();
    }
};

// -----------------------------------------------------------------------------
//  Uygulama
// -----------------------------------------------------------------------------
enum { ARABA = 0, INSAN = 1, AGAC = 2, KASA = 3, VARIL = 4 };

struct App {
    Camera cam;
    Frustum frustum, frozen;
    bool frustumFrozen = false;
    std::vector<FbxModel> models;
    std::vector<PhysObj> objs;
    CollisionSystem col;
    int selected = KASA;   // animasyonlu olmayan bir nesneyle başla
    bool animate = true, showPrims = true, showModels = true, showHelp = false, response = true, shadows = true;
    // animasyon durumu: araba göbekte dönüyor, insan kaldırımda yürüyor
    float carAngle = 0.35f, carDir = 1, manPhase = -PI / 2, manDir = 1;
    int visibleCount = 0;
    bool screenshotRequest = false;
    bool lmb = false, rmb = false;
    double mx = 0, my = 0;
    int winW = 1280, winH = 720;   // framebuffer boyutu (piksel)
    int curW = 1280, curH = 720;   // pencere boyutu (fare koordinatları; HiDPI'da farklı olabilir)
    // fare ile sürükleme
    bool dragging = false;
    vec3 grabOffset{0};
    int spawnCount = 0;
    float uiScale = 1.0f;
    // görsel durum
    float time = 0;
    float introT = 1;          // açılış kamera hareketi (0..1), 1 = bitti
    Camera introBase;
    struct Toast { std::string text; float age; vec3 color; };
    std::vector<Toast> toasts;
    std::vector<std::pair<int, int>> prevPairs;
    struct Contact { int i, j; float age; };
    std::vector<Contact> contacts;   // tepki modunda engellenen temaslar (kısa süre listelenir)
} app;

static const size_t SILINEBILIR_ILK = 5;   // ilk 5 ana nesne silinemez

static void pairToast(size_t i, size_t j);
static void primitiveToast(size_t i, int eski);

// Ekran görüntüsünü 24 bit BMP olarak kaydet (Windows'ta doğrudan açılır)
static void saveScreenshot(const char *yol, int w, int h) {
    int satir = (w * 3 + 3) & ~3;   // BMP satırları 4 bayta hizalı
    std::vector<unsigned char> px((size_t)satir * h);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, w, h, GL_BGR, GL_UNSIGNED_BYTE, px.data());   // BMP de alttan üste
    FILE *f = fopen(yol, "wb");
    if (!f) return;
    uint32_t boyut = 54 + (uint32_t)px.size();
    unsigned char bas[54] = {'B', 'M'};
    auto yaz32 = [&](int o, uint32_t v) { for (int i = 0; i < 4; i++) bas[o + i] = (v >> (8 * i)) & 255; };
    yaz32(2, boyut);
    yaz32(10, 54);
    yaz32(14, 40);
    yaz32(18, (uint32_t)w);
    yaz32(22, (uint32_t)h);
    bas[26] = 1;
    bas[28] = 24;
    yaz32(34, (uint32_t)px.size());
    fwrite(bas, 1, 54, f);
    fwrite(px.data(), 1, px.size(), f);
    fclose(f);
    printf("Ekran görüntüsü: %s\n", yol);
}

// Tepki modunda bir nesneyi hareket ettir; çarpışırsa hareketi geri al
// Hareketten önce zaten iç içe olunan nesneler engel sayılmaz, yeter ki hareket
// onlardan UZAKLAŞTIRSIN; aksi halde iç içe başlayan bir nesne hiç kıpırdayamazdı.
static bool tryMove(size_t i, vec3 yeniPos, float yeniYaw) {
    PhysObj &o = app.objs[i];
    vec3 eskiPos = o.pos;
    float eskiYaw = o.yaw;
    vec3 eskiMerkez = o.shape().c;
    std::vector<char> onceden;
    if (app.response) {
        onceden.assign(app.objs.size(), 0);
        for (size_t j = 0; j < app.objs.size(); j++)
            if (j != i) onceden[j] = CollisionSystem::pairOverlap(o, app.objs[j]);
    }
    o.pos = yeniPos;
    o.yaw = yeniYaw;
    if (!app.response) return true;
    auto yatay = [](vec3 v) { return std::sqrt(v.x * v.x + v.z * v.z); };
    for (size_t j = 0; j < app.objs.size(); j++) {
        if (j == i || !CollisionSystem::pairOverlap(o, app.objs[j])) continue;
        vec3 cj = app.objs[j].shape().c;
        if (onceden[j] && yatay(o.shape().c - cj) > yatay(eskiMerkez - cj) + 1e-5f) continue;
        o.pos = eskiPos;
        o.yaw = eskiYaw;
        if (o.hitFlash <= 0) pairToast(i, j);
        {
            int a = (int)std::min(i, j), b = (int)std::max(i, j);
            bool var = false;
            for (auto &c : app.contacts)
                if (c.i == a && c.j == b) { c.age = 0; var = true; }
            if (!var) app.contacts.push_back({a, b, 0.0f});
        }
        o.hitFlash = app.objs[j].hitFlash = 0.35f;
        return false;
    }
    return true;
}

// Engel varsa önce yalnızca X, sonra yalnızca Z bileşenini dene (yüzey boyunca kayma)
static void moveWithSlide(size_t i, vec3 d, float yaw) {
    PhysObj &o = app.objs[i];
    if (!tryMove(i, o.pos + d, yaw))
        if (!tryMove(i, o.pos + vec3(d.x, 0, 0), o.yaw)) tryMove(i, o.pos + vec3(0, 0, d.z), o.yaw);
}

// Zaten iç içe olan nesneyi dışarı it (tepki açıldığında veya başlangıçta)
static void depenetrate(size_t i) {
    for (int tur = 0; tur < 4; tur++) {
        int j = CollisionSystem::firstHit(app.objs, i);
        if (j < 0) return;
        CollisionSystem::separate(app.objs, i, (size_t)j);
    }
}

static void placeCar(float a, vec3 &p, float &yaw) {
    const float R = 5.0f;
    p = vec3(R * std::cos(a), 0, R * std::sin(a));
    yaw = std::atan2(-std::cos(a), -std::sin(a));   // yerel +X teğet yönünde
}
static vec3 placeMan(float f) { return vec3(4.6f + 2.1f * std::sin(f), 0, 1.6f); }

static void stepAnimation(float dt) {
    for (auto &o : app.objs) o.hitFlash = std::max(0.0f, o.hitFlash - dt);
    if (!app.animate) return;

    if (app.selected != ARABA) {
        if (app.response) depenetrate(ARABA);
        float a = app.carAngle + app.carDir * 0.45f * dt;
        vec3 p;
        float y;
        placeCar(a, p, y);
        if (tryMove(ARABA, p, y)) app.carAngle = a;
        else app.carDir = -app.carDir;   // engel: geri vites
    }
    if (app.selected != INSAN) {
        if (app.response) depenetrate(INSAN);
        float f = app.manPhase + app.manDir * 0.7f * dt;
        float yon = std::cos(f) * app.manDir;   // x yönündeki hız işareti
        if (tryMove(INSAN, placeMan(f), yon > 0 ? PI / 2 : -PI / 2)) app.manPhase = f;
        else app.manDir = -app.manDir;
    }
}

// -----------------------------------------------------------------------------
//  Fare ile seçme: ekrandaki noktadan bir ışın gönderilir ve primitiflerle
//  "sphere tracing" (işaretli uzaklık fonksiyonu boyunca adımlama) ile kesiştirilir.
//  Uzaklık fonksiyonları çarpışma testlerinde kullanılanlarla aynıdır; ışın her
//  adımda cisme olan en kısa uzaklık kadar ilerlediği için cismi asla atlamaz.
// -----------------------------------------------------------------------------
static float shapeDistance(const Shape &s, const vec3 &p) {
    switch (s.type) {
        case PRIM_SPHERE: return glm::length(p - s.c) - s.r;
        case PRIM_CAPSULE: return glm::length(p - segmentClosest(p, s.segA(), s.segB())) - s.r;
        case PRIM_CYLINDER: return pointCylinderDist(p, s);
    }
    return 1e9f;
}

static float rayMarch(const Shape &s, const vec3 &o, const vec3 &d, float tmax) {
    float t = 0;
    for (int i = 0; i < 256 && t < tmax; i++) {
        float h = shapeDistance(s, o + d * t);
        if (h < 1e-3f) return t;
        t += h;
    }
    return -1;
}

static void mouseRay(double mx, double my, vec3 &o, vec3 &d) {
    float x = 2.0f * (float)mx / app.curW - 1.0f, y = 1.0f - 2.0f * (float)my / app.curH;
    float aspect = app.winH > 0 ? (float)app.winW / app.winH : 1.0f;
    mat4 inv = glm::inverse(app.cam.proj(aspect) * app.cam.view());
    vec4 a = inv * vec4(x, y, -1, 1), b = inv * vec4(x, y, 1, 1);
    o = vec3(a) / a.w;
    d = glm::normalize(vec3(b) / b.w - o);
}

// En yakın kesişen (görünür) nesnenin indeksi, yoksa -1
static int pickObject(double mx, double my) {
    vec3 o, d;
    mouseRay(mx, my, o, d);
    int en = -1;
    float enT = 1e9f;
    for (size_t i = 0; i < app.objs.size(); i++) {
        const PhysObj &ob = app.objs[i];
        if (!ob.visible) continue;
        Shape s = ob.shape();
        // önce sınırlayıcı küre ile hızlı eleme (ışın-küre)
        vec3 oc = o - s.c;
        float b = glm::dot(oc, d), c = glm::dot(oc, oc) - ob.boundRadius() * ob.boundRadius();
        if (b * b - c < 0) continue;
        float t = rayMarch(s, o, d, enT);
        if (t >= 0 && t < enT) {
            enT = t;
            en = (int)i;
        }
    }
    return en;
}

// Fare ışınının y = yükseklik düzlemiyle kesiştiği nokta
static bool groundPoint(double mx, double my, float yukseklik, vec3 &out) {
    vec3 o, d;
    mouseRay(mx, my, o, d);
    if (std::fabs(d.y) < 1e-4f) return false;
    float t = (yukseklik - o.y) / d.y;
    if (t < 0) return false;
    out = o + d * t;
    return true;
}

// Sürüklenen nesneyi hedefe küçük adımlarla taşı (adım başına en fazla 10 cm;
// böylece tepki açıkken nesne ince engellerin içinden atlayamaz)
static void dragTo(double mx, double my) {
    PhysObj &o = app.objs[app.selected];
    vec3 g;
    if (!groundPoint(mx, my, 0.0f, g)) return;
    vec3 hedef = g + app.grabOffset, fark = hedef - o.pos;
    fark.y = 0;
    float L = glm::length(fark);
    if (L < 1e-4f) return;
    int n = std::min(200, (int)std::ceil(L / 0.1f));
    for (int k = 0; k < n; k++) moveWithSlide((size_t)app.selected, fark / (float)n, o.yaw);
}

static void addObject(const std::string &ad, int m, PrimType t, vec3 p, float yaw) {
    PhysObj o;
    o.name = ad;
    o.model = &app.models[m];
    o.pos = p;
    o.yaw = yaw;
    o.fit(t);
    app.objs.push_back(o);
}

// N: kameranın baktığı yerin çevresinde boş bir konuma rastgele nesne ekle
static void spawnObject() {
    static std::mt19937 rng(105u);
    std::uniform_real_distribution<float> U(0.0f, 1.0f);
    const int tur[4] = {INSAN, AGAC, KASA, VARIL};
    const PrimType prim[4] = {PRIM_CAPSULE, PRIM_CYLINDER, PRIM_SPHERE, PRIM_CYLINDER};
    const char *ad[4] = {"insan", "agac", "kasa", "varil"};
    int k = (int)(U(rng) * 4) % 4;
    vec3 merkez(app.cam.target.x, 0, app.cam.target.z);
    for (int deneme = 0; deneme < 60; deneme++) {
        float a = U(rng) * 2 * PI, r = 2.0f + U(rng) * 6.0f;
        vec3 p = merkez + vec3(r * std::cos(a), 0, r * std::sin(a));
        addObject(std::string("ek-") + ad[k] + "-" + std::to_string(++app.spawnCount), tur[k], prim[k], p, U(rng) * 2 * PI);
        if (CollisionSystem::firstHit(app.objs, app.objs.size() - 1) < 0) {
            app.selected = (int)app.objs.size() - 1;
            return;
        }
        app.objs.pop_back();
        app.spawnCount--;
    }
}

static void deleteSelected() {
    if ((size_t)app.selected < SILINEBILIR_ILK) return;   // ana 5 nesne korunur
    app.objs.erase(app.objs.begin() + app.selected);
    app.contacts.clear();   // indeksler kaydı
    app.prevPairs.clear();
    app.selected = KASA;
}

// --- girdi ---
static void keyCallback(GLFWwindow *win, int key, int, int action, int) {
    if (action != GLFW_PRESS) return;
    app.introT = 1;
    switch (key) {
        case GLFW_KEY_ESCAPE: glfwSetWindowShouldClose(win, 1); break;
        case GLFW_KEY_TAB: app.selected = (app.selected + 1) % (int)app.objs.size(); break;
        case GLFW_KEY_SPACE: app.animate = !app.animate; break;
        case GLFW_KEY_B: app.showPrims = !app.showPrims; break;
        case GLFW_KEY_M: app.showModels = !app.showModels; break;
        case GLFW_KEY_H: app.showHelp = !app.showHelp; break;
        case GLFW_KEY_K: app.cam.toggleMode(); break;
        case GLFW_KEY_F: app.cam.reset(); break;
        case GLFW_KEY_P: app.screenshotRequest = true; break;
        case GLFW_KEY_R:
            app.response = !app.response;
            if (app.response)
                for (size_t i = 0; i < app.objs.size(); i++) depenetrate(i);
            break;
        case GLFW_KEY_N: spawnObject(); break;
        case GLFW_KEY_DELETE:
        case GLFW_KEY_BACKSPACE: deleteSelected(); break;
        case GLFW_KEY_G: app.shadows = !app.shadows; break;
        case GLFW_KEY_T: {   // seçili nesnenin primitifini değiştir: Küre -> Silindir -> Kapsül
            PhysObj &o = app.objs[app.selected];
            int eski = o.type;
            o.fit((PrimType)((o.type + 1) % 3));
            primitiveToast((size_t)app.selected, eski);
            break;
        }
        case GLFW_KEY_C:
            app.frustumFrozen = !app.frustumFrozen;
            if (app.frustumFrozen) app.frozen = app.frustum;
            break;
        default:
            if (key >= GLFW_KEY_1 && key <= GLFW_KEY_9 && key - GLFW_KEY_1 < (int)app.objs.size())
                app.selected = key - GLFW_KEY_1;
    }
}
// Sol tık bir nesnenin üzerindeyse: seç ve sürükle. Boş alandaysa: kamerayı döndür.
static void mouseButtonCallback(GLFWwindow *win, int b, int action, int mods) {
    bool bas = action == GLFW_PRESS;
    app.introT = 1;
    glfwGetCursorPos(win, &app.mx, &app.my);
    if (b == GLFW_MOUSE_BUTTON_LEFT) {
        app.lmb = bas;
        app.dragging = false;
        if (bas && !(mods & GLFW_MOD_SHIFT)) {   // Shift basılıysa her zaman kamera
            int i = pickObject(app.mx, app.my);
            if (i >= 0) {
                app.selected = i;
                vec3 g;
                if (groundPoint(app.mx, app.my, 0.0f, g)) {
                    app.grabOffset = app.objs[i].pos - g;
                    app.grabOffset.y = 0;
                    app.dragging = true;
                }
            }
        }
    }
    if (b == GLFW_MOUSE_BUTTON_RIGHT || b == GLFW_MOUSE_BUTTON_MIDDLE) app.rmb = bas;
}
static void cursorCallback(GLFWwindow *, double x, double y) {
    if (app.lmb && app.dragging) dragTo(x, y);
    else if (app.lmb) {
        if (app.cam.mode == Camera::ARCBALL) app.cam.arcballDrag(app.mx, app.my, x, y, app.curW, app.curH);
        else app.cam.orbitDrag(float(x - app.mx), float(y - app.my));
    }
    if (app.rmb) app.cam.pan(float(x - app.mx), float(y - app.my));
    app.mx = x;
    app.my = y;
}
static void scrollCallback(GLFWwindow *, double, double dy) {
    app.introT = 1;
    app.cam.zoom(dy > 0 ? 0.9f : 1.1f);
}

static void heldKeys(GLFWwindow *win, float dt) {
    auto bas = [&](int k) { return glfwGetKey(win, k) == GLFW_PRESS; };
    if (bas(GLFW_KEY_A)) app.cam.turn(-1.5f * dt, 0);
    if (bas(GLFW_KEY_D)) app.cam.turn(1.5f * dt, 0);
    if (bas(GLFW_KEY_W)) app.cam.turn(0, 1.0f * dt);
    if (bas(GLFW_KEY_S)) app.cam.turn(0, -1.0f * dt);
    if (bas(GLFW_KEY_Q)) app.cam.zoom(1.0f - 1.5f * dt);
    if (bas(GLFW_KEY_E)) app.cam.zoom(1.0f + 1.5f * dt);

    // Seçili nesne: kameraya göre XZ düzleminde hareket. Tepki açıksa önce tam
    // hareket, olmazsa eksenlerden yalnızca biri denenir (engele sürtünerek kayma).
    size_t i = (size_t)app.selected;
    PhysObj &o = app.objs[i];
    vec3 ileri = app.cam.target - app.cam.eye();
    ileri.y = 0;
    if (glm::length(ileri) < 1e-4f) ileri = vec3(0, 0, -1);
    ileri = glm::normalize(ileri);
    vec3 sag = glm::cross(ileri, vec3(0, 1, 0));
    vec3 hiz(0);
    if (bas(GLFW_KEY_UP)) hiz += ileri;
    if (bas(GLFW_KEY_DOWN)) hiz -= ileri;
    if (bas(GLFW_KEY_RIGHT)) hiz += sag;
    if (bas(GLFW_KEY_LEFT)) hiz -= sag;
    float dyaw = (bas(GLFW_KEY_Z) ? 1.5f : 0.0f) - (bas(GLFW_KEY_X) ? 1.5f : 0.0f);
    if (glm::length(hiz) > 0 || dyaw != 0) {
        vec3 d = glm::length(hiz) > 0 ? glm::normalize(hiz) * 4.0f * dt : vec3(0);
        float y = o.yaw + dyaw * dt;
        moveWithSlide(i, d, y);
    }
}

static std::string modelYolu(const char *ad) {
    // Program proje klasöründen ya da build/ altından çalıştırılabilsin
    for (const char *on : {"models/", "../models/", "../../models/"}) {
        std::string p = std::string(on) + ad;
        if (FILE *f = fopen(p.c_str(), "rb")) {
            fclose(f);
            return p;
        }
    }
    return std::string("models/") + ad;
}

static std::string assetYolu(const char *rel) {
    for (const char *on : {"", "../", "../../"}) {
        std::string p = std::string(on) + rel;
        if (FILE *f = fopen(p.c_str(), "rb")) {
            fclose(f);
            return p;
        }
    }
    return rel;
}

// Pencere simgesi: lacivert zemin üzerinde altın halka (kodla üretilir)
static void setWindowIcon(GLFWwindow *win) {
    const int N = 48;
    static unsigned char px[N * N * 4];
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float dx = x + 0.5f - N / 2.0f, dy = y + 0.5f - N / 2.0f, r = std::sqrt(dx * dx + dy * dy) / (N / 2.0f);
            unsigned char *p = &px[(y * N + x) * 4];
            float halka = glm::clamp(1.0f - std::fabs(r - 0.62f) / 0.12f, 0.0f, 1.0f);
            float zemin = r < 0.98f ? 1.0f : 0.0f;
            vec3 c = glm::mix(vec3(0.07f, 0.10f, 0.20f), vec3(0.98f, 0.76f, 0.38f), halka);
            if (r < 0.28f) c = vec3(0.42f, 0.96f, 0.82f);   // merkezde nane nokta
            p[0] = (unsigned char)(c.r * 255); p[1] = (unsigned char)(c.g * 255); p[2] = (unsigned char)(c.b * 255);
            p[3] = (unsigned char)(zemin * 255);
        }
    GLFWimage img{N, N, px};
    glfwSetWindowIcon(win, 1, &img);
}

static void buildScene() {
    const char *dosyalar[5] = {"araba.fbx", "insan.fbx", "agac.fbx", "kasa.fbx", "varil.fbx"};
    app.models.resize(5);
    for (int i = 0; i < 5; i++) {
        std::string yol = modelYolu(dosyalar[i]);
        if (FILE *f = fopen(yol.c_str(), "rb")) fclose(f);
        else {   // teslim tablosundaki adlandırma: model1..5.fbx (araba, insan, agac, kasa, varil sırasıyla)
            std::string alt = "model" + std::to_string(i + 1) + ".fbx";
            yol = modelYolu(alt.c_str());
        }
        if (!app.models[i].load(yol)) {
            fprintf(stderr, "models/ klasörü bulunamadı; programı proje klasöründen çalıştırın.\n");
            exit(1);
        }
    }

    auto ekle = addObject;
    vec3 p;
    float y;
    placeCar(app.carAngle, p, y);
    ekle("araba", ARABA, PRIM_CAPSULE, p, y);                // uzun gövde -> yatay kapsül
    ekle("insan", INSAN, PRIM_CAPSULE, placeMan(app.manPhase), PI / 2);   // dikey kapsül
    ekle("agac", AGAC, PRIM_CYLINDER, {0, 0, 0}, 0);          // göbekteki ağaç
    ekle("kasa", KASA, PRIM_SPHERE, {3.55f, 0, -3.5f}, 0.4f); // yolda unutulmuş kasa
    ekle("varil", VARIL, PRIM_CYLINDER, {-0.4f, 0, 5.0f}, 0); // yoldaki varil

    // devrilmiş varil: yatay eksenli silindir (keyfi eksen desteğini göstermek için)
    ekle("varil-yatik", VARIL, PRIM_CYLINDER, {-7.5f, 0, -1.5f}, 0.3f);
    app.objs.back().tilt = PI / 2;
    app.objs.back().pos.y = 0.43f;   // yarıçap kadar yukarıda, yere değsin
    // devrik varile yaslanmış dik varil: eksenleri dik -> silindir-silindir genel durumu (GJK)
    ekle("varil-2", VARIL, PRIM_CYLINDER, {-6.58f, 0, -1.17f}, 0);
    // çevre: culling'i gözlemlemek için
    for (int i = 0; i < 16; i++) {
        float a = 2 * PI * i / 16 + 0.1f;
        float R = (i % 2) ? 15.0f : 19.0f;
        vec3 q(R * std::cos(a), 0, R * std::sin(a));
        if (i % 3 == 0) ekle("agac*", AGAC, PRIM_CYLINDER, q, a);
        else if (i % 3 == 1) ekle("varil*", VARIL, PRIM_CYLINDER, q, 0);
        else ekle("kasa*", KASA, PRIM_SPHERE, q, a);
    }
}

// -----------------------------------------------------------------------------
//  Arayüz yerleşimi ve bildirimler
// -----------------------------------------------------------------------------
static const vec3 COL_FREE(0.42f, 0.96f, 0.82f);    // nane: serbest
static const vec3 COL_HIT(1.00f, 0.36f, 0.30f);     // mercan: çarpışıyor
static const vec3 COL_SELECT(1.00f, 0.80f, 0.34f);  // altın: seçili
static const vec3 UI_BG(0.055f, 0.07f, 0.11f);
static const vec3 UI_TEXT(0.95f, 0.95f, 0.97f);
static const vec3 UI_MUTED(0.62f, 0.66f, 0.74f);
static const vec3 UI_GOLD(0.98f, 0.76f, 0.38f);
static const vec3 UI_OK(0.40f, 0.88f, 0.55f);
static const vec3 UI_OFF(0.45f, 0.47f, 0.52f);

static Ui ui;

// İç adlardan ekranda gösterilecek Türkçe adlar
static std::string gorunenAd(const std::string &ad) {
    std::string k = ad;
    bool cevre = !k.empty() && k.back() == '*';
    if (cevre) k.pop_back();
    std::string ek;
    if (k.rfind("ek-", 0) == 0) {   // ek-kasa-3 -> Kasa #3
        size_t son = k.rfind('-');
        ek = " #" + k.substr(son + 1);
        k = k.substr(3, son - 3);
    }
    static const std::pair<const char *, const char *> tablo[] = {
        {"araba", "Araba"}, {"insan", "İnsan"}, {"agac", "Ağaç"}, {"kasa", "Kasa"},
        {"varil-yatik", "Devrik varil"}, {"varil-2", "Yaslanan varil"}, {"varil", "Varil"}};
    for (auto &t : tablo)
        if (k == t.first) return std::string(t.second) + ek + (cevre ? " (çevre)" : "");
    return ad;
}
static const char *PRIM_TR[] = {"Küre", "Silindir", "Kapsül"};

static void pushToast(const std::string &metin, vec3 renk) {
    for (auto &t : app.toasts)
        if (t.text == metin && t.age < 2.0f) return;   // aynı bildirim tekrar etmesin
    if (app.toasts.size() >= 4) app.toasts.erase(app.toasts.begin());
    app.toasts.push_back({metin, 0.0f, renk});
}
static void pairToast(size_t i, size_t j) {
    pushToast(gorunenAd(app.objs[i].name) + "  ×  " + gorunenAd(app.objs[j].name), COL_HIT);
}
static void primitiveToast(size_t i, int eski) {
    const PhysObj &o = app.objs[i];
    pushToast(gorunenAd(o.name) + ":  " + PRIM_TR[eski] + "  »  " + PRIM_TR[o.type], UI_GOLD);
}

// Bir çift için CollisionSystem::test'in seçtiği yöntemin adı (arayüzde gösterilir)
static std::string testYontemi(const PhysObj &A, const PhysObj &B) {
    Shape a = A.shape(), b = B.shape();
    if (a.type > b.type) std::swap(a, b);
    std::string cift = std::string(PRIM_TR[a.type]) + "-" + PRIM_TR[b.type] + "  ·  ";
    switch (a.type * 3 + b.type) {
        case PRIM_SPHERE * 3 + PRIM_SPHERE: return cift + "merkez uzaklığı";
        case PRIM_SPHERE * 3 + PRIM_CYLINDER: return cift + "nokta-silindir uzaklığı";
        case PRIM_SPHERE * 3 + PRIM_CAPSULE: return cift + "nokta-segment uzaklığı";
        case PRIM_CYLINDER * 3 + PRIM_CYLINDER:
            return cift + (std::fabs(glm::dot(a.a, b.a)) > 0.9999f ? "paralel eksen testi" : "GJK");
        case PRIM_CYLINDER * 3 + PRIM_CAPSULE: return cift + "üçlü arama";
        case PRIM_CAPSULE * 3 + PRIM_CAPSULE: return cift + "segment-segment uzaklığı";
    }
    return cift;
}

static void keycap(float x, float y, const char *k) {
    float w = ui.textWidth(ui.small, k) + 14;
    ui.roundRect(x, y, x + w, y + 21, 5, vec3(1), 0.10f);
    ui.text(x + 7, y + 3, k, ui.small, UI_TEXT, 0.95f);
}

static void drawHud(Ui &u, int w, int h, float fps) {
    char buf[160];

    // --- sol üst: başlık ve istatistik kartı
    {
        float x0 = 20, y0 = 20, x1 = 330;
        float y1 = y0 + 236;
        u.roundRect(x0, y0, x1, y1, 14, UI_BG, 0.80f);
        u.roundRect(x0, y0 + 18, x0 + 3, y1 - 18, 1.5f, UI_GOLD, 0.9f);
        u.text(x0 + 22, y0 + 16, "BİLGİSAYAR GRAFİĞİ  ·  ÖDEV I", u.small, UI_GOLD, 0.95f, 1.2f);
        u.text(x0 + 22, y0 + 36, "Kampüs Göbeği", u.title, UI_TEXT);
        u.text(x0 + 22, y0 + 70, "Çarpışma denetimi  ·  Numan AK", u.small, UI_MUTED);
        u.rect(x0 + 22, y0 + 96, x1 - 22, y0 + 97, UI_GOLD, 0.30f);
        struct Satir { const char *etiket; std::string deger; vec3 renk; };
        snprintf(buf, sizeof(buf), "%.0f FPS", fps);
        std::string fpsS = fps >= 1 ? buf : "-";
        snprintf(buf, sizeof(buf), "%d / %zu", app.visibleCount, app.objs.size());
        std::string cizS = buf;
        Satir satirlar[] = {
            {"Kare hızı", fpsS, UI_TEXT},
            {"Çizilen nesne", cizS, UI_TEXT},
            {"Çarpışan çift", std::to_string(app.col.overlaps), app.col.overlaps ? COL_HIT : UI_TEXT},
            {"Dar faz testi", std::to_string(app.col.narrowTests), UI_TEXT},
            {"Geniş fazda elenen", std::to_string(app.col.broadRejected), UI_TEXT}};
        float y = y0 + 108;
        for (auto &s : satirlar) {
            u.text(x0 + 22, y, s.etiket, u.reg, UI_MUTED);
            u.textRight(x1 - 22, y, s.deger.c_str(), u.bold, s.renk);
            y += 24;
        }
    }

    // --- sol: aktif çarpışmalar (çift + kullanılan algoritma)
    {
        struct Kayit { int i, j; bool temas; };
        std::vector<Kayit> liste;
        for (auto &pr : app.col.pairs) liste.push_back({pr.first, pr.second, false});
        for (auto &c : app.contacts) {
            bool var = false;
            for (auto &k : liste) var |= (k.i == c.i && k.j == c.j);
            if (!var && c.i < (int)app.objs.size() && c.j < (int)app.objs.size()) liste.push_back({c.i, c.j, true});
        }
        int n = std::min<int>((int)liste.size(), 4);
        float x0 = 20, x1 = 330, y0 = 268;
        float y1 = y0 + 44 + std::max(n, 1) * 44.0f + (liste.size() > 4 ? 18.0f : 0.0f);
        u.roundRect(x0, y0, x1, y1, 14, UI_BG, 0.80f);
        u.roundRect(x0, y0 + 16, x0 + 3, y1 - 16, 1.5f, COL_HIT, 0.9f);
        u.text(x0 + 22, y0 + 14, "AKTİF ÇARPIŞMALAR", u.small, UI_GOLD, 0.95f, 1.2f);
        if (liste.empty()) u.text(x0 + 22, y0 + 44, "Şu an çarpışma yok", u.reg, UI_MUTED);
        float y = y0 + 40;
        for (int k = 0; k < n; k++) {
            const Kayit &c = liste[k];
            std::string ad = gorunenAd(app.objs[c.i].name) + "  ×  " + gorunenAd(app.objs[c.j].name);
            u.dot(x0 + 27, y + 10, 4.0f, c.temas ? UI_GOLD : COL_HIT, 1.0f);
            u.text(x0 + 38, y + 1, ad.c_str(), u.bold, UI_TEXT);
            std::string yontem = testYontemi(app.objs[c.i], app.objs[c.j]);   // altın nokta: tepkiyle engellenen temas
            u.text(x0 + 38, y + 21, yontem.c_str(), u.small, UI_MUTED);
            y += 44;
        }
        if (liste.size() > 4) {
            snprintf(buf, sizeof(buf), "+%zu çift daha", liste.size() - 4);
            u.text(x0 + 38, y, buf, u.small, UI_MUTED);
        }
    }

    // --- sağ üst: durum rozetleri (sağdan sola)
    {
        struct Rozet { std::string metin; const char *tus; vec3 nokta; };
        std::vector<Rozet> r = {
            {app.cam.mode == Camera::ORBIT ? "Orbit" : "Arcball", "K", UI_GOLD},
            {"Tepki", "R", app.response ? UI_OK : UI_OFF},
            {"Animasyon", "Space", app.animate ? UI_OK : UI_OFF},
            {"Gölge", "G", app.shadows ? UI_OK : UI_OFF}};
        if (app.frustumFrozen) r.insert(r.begin(), {"Frustum donduruldu", "C", COL_SELECT});
        float x = w - 20.0f, y = 20;
        for (auto it = r.rbegin(); it != r.rend(); ++it) {
            float tw = u.textWidth(u.reg, it->metin.c_str()), kw = u.textWidth(u.small, it->tus);
            float pw = 16 + 10 + tw + 10 + kw + 16;
            u.roundRect(x - pw, y, x, y + 32, 16, UI_BG, 0.80f);
            u.dot(x - pw + 18, y + 16, 4.5f, it->nokta, 1.0f);
            u.text(x - pw + 30, y + 7, it->metin.c_str(), u.reg, UI_TEXT);
            u.text(x - 16 - kw, y + 9, it->tus, u.small, UI_MUTED);
            x -= pw + 8;
        }
    }

    // --- üst orta: bildirimler
    {
        float y = 66;
        for (auto &t : app.toasts) {
            float al = std::min(1.0f, t.age * 6.0f) * std::min(1.0f, (2.6f - t.age) * 2.5f);
            if (al <= 0) continue;
            float tw = u.textWidth(u.bold, t.text.c_str()), pw = tw + 52;
            float x0 = w * 0.5f - pw * 0.5f, yy = y - (1.0f - std::min(1.0f, t.age * 6.0f)) * 10.0f;
            u.roundRect(x0, yy, x0 + pw, yy + 34, 17, UI_BG, 0.86f * al);
            u.dot(x0 + 20, yy + 17, 5.0f, t.color, al);
            u.text(x0 + 34, yy + 8, t.text.c_str(), u.bold, UI_TEXT, al);
            y += 42;
        }
    }

    // --- sol alt: seçili nesne kartı
    {
        const PhysObj &s = app.objs[app.selected];
        float x0 = 20, x1 = 330, y1 = h - 20.0f, y0 = y1 - 122;
        u.roundRect(x0, y0, x1, y1, 14, UI_BG, 0.80f);
        u.roundRect(x0, y0 + 18, x0 + 3, y1 - 18, 1.5f, COL_SELECT, 0.9f);
        u.text(x0 + 22, y0 + 14, "SEÇİLİ NESNE", u.small, UI_GOLD, 0.95f, 1.2f);
        u.text(x0 + 22, y0 + 32, gorunenAd(s.name).c_str(), u.title, UI_TEXT);
        float bx = x0 + 22, by = y0 + 68;
        auto rozet = [&](const char *t, vec3 nokta) {
            float tw = u.textWidth(u.small, t);
            u.roundRect(bx, by, bx + tw + 30, by + 22, 11, vec3(1), 0.08f);
            u.dot(bx + 11, by + 11, 3.5f, nokta, 1.0f);
            u.text(bx + 20, by + 4, t, u.small, UI_TEXT);
            bx += tw + 38;
        };
        rozet(PRIM_TR[s.type], COL_SELECT);
        bool carp = s.overlapping || s.hitFlash > 0;
        rozet(app.dragging ? "Sürükleniyor" : carp ? "Çarpışıyor" : "Serbest", app.dragging ? UI_GOLD : carp ? COL_HIT : COL_FREE);
        const char *ipucu = "Sürükle: taşı  ·  T: primitif  ·  Z / X: döndür";
        u.text(x0 + 22, y0 + 98, ipucu, u.small, UI_MUTED);
    }

    // --- sağ alt: renk açıklaması
    {
        float x1 = w - 20.0f, x0 = x1 - 210, y1 = h - 20.0f, y0 = y1 - 150;
        u.roundRect(x0, y0, x1, y1, 14, UI_BG, 0.80f);
        u.text(x0 + 20, y0 + 14, "PRİMİTİFLER", u.small, UI_GOLD, 0.95f, 1.2f);
        struct { const char *t; vec3 c; } satir[] = {{"Serbest", COL_FREE}, {"Çarpışıyor", COL_HIT}, {"Seçili", COL_SELECT}};
        float y = y0 + 38;
        for (auto &s : satir) {
            u.roundRect(x0 + 20, y + 7, x0 + 44, y + 10, 1.5f, s.c, 1.0f);
            u.text(x0 + 54, y, s.t, u.reg, UI_TEXT);
            y += 23;
        }
        u.rect(x0 + 20, y1 - 42, x1 - 20, y1 - 41, vec3(1), 0.10f);
        keycap(x0 + 20, y1 - 32, "H");
        u.text(x0 + 52, y1 - 31, "Kontroller", u.reg, UI_MUTED);
    }

    // --- orta: kontroller paneli (H)
    if (app.showHelp) {
        float pw = 640, ph = 412, x0 = w * 0.5f - pw * 0.5f, y0 = h * 0.5f - ph * 0.5f;
        u.rect(0, 0, (float)w, (float)h, vec3(0.02f, 0.03f, 0.06f), 0.35f);
        u.roundRect(x0, y0, x0 + pw, y0 + ph, 18, UI_BG, 0.94f);
        u.text(x0 + 30, y0 + 24, "KONTROLLER", u.small, UI_GOLD, 0.95f, 1.2f);
        u.text(x0 + 30, y0 + 42, "Sahneyi keşfet", u.title, UI_TEXT);
        const char *sol[][2] = {{"Sol tık", "Nesne seç"}, {"Sürükle", "Nesneyi zeminde taşı"}, {"Shift + sürükle", "Kamerayı döndür"},
                                {"Sağ tık", "Kaydır"}, {"Tekerlek", "Yakınlaş"}, {"W A S D", "Döndür"}, {"Q  E", "Yakınlaş / uzaklaş"},
                                {"K", "Orbit / Arcball"}, {"F", "Kamerayı sıfırla"}, {"T", "Primitif tipini değiştir"}};
        const char *sag[][2] = {{"Tab  1-9", "Nesne seç"}, {"Oklar", "Seçileni taşı"}, {"Z  X", "Seçileni döndür"},
                                {"N  ·  Del", "Nesne ekle / sil"}, {"R", "Çarpışma tepkisi"}, {"Space", "Animasyon"},
                                {"B  M  G", "Primitif · model · gölge"}, {"C", "Frustumu dondur"}, {"P", "Ekran görüntüsü"},
                                {"Esc", "Çıkış"}};
        for (int c = 0; c < 2; c++) {
            float x = x0 + 30 + c * 305, y = y0 + 92;
            auto &liste = c == 0 ? sol : sag;
            for (int i = 0; i < 10; i++) {
                keycap(x, y, liste[i][0]);
                u.text(x + 132, y + 2, liste[i][1], u.reg, UI_TEXT);
                y += 29;
            }
        }
        u.text(x0 + 30, y0 + ph - 30, "Kapatmak için H", u.small, UI_MUTED);
    }
}

// -----------------------------------------------------------------------------
//  Öz-test: rastgele primitif çiftlerinde analitik testler ile GJK'yı karşılaştır
// -----------------------------------------------------------------------------
static int runSelfTest(int N) {
    std::mt19937 rng(221210105u);   // öğrenci numarası tohum olarak
    std::uniform_real_distribution<float> U(-1.f, 1.f), R(0.15f, 1.0f), H(0.0f, 1.2f);
    auto rastgele = [&](PrimType t, bool dikey) {
        vec3 a = dikey ? vec3(0, 1, 0) : glm::normalize(vec3(U(rng), U(rng), U(rng)) + vec3(1e-4f));
        return Shape{t, vec3(U(rng), U(rng), U(rng)) * 2.2f, a, R(rng), t == PRIM_SPHERE ? 0.0f : H(rng)};
    };
    printf("Öz-test: her kombinasyon için %d rastgele çift (analitik vs GJK)\n\n", N);
    printf("%-22s %10s %10s %12s %12s\n", "Cift", "uyusma %", "kesisen %", "analitik ns", "GJK ns");
    int toplamHata = 0;
    for (int ta = 0; ta < 3; ta++)
        for (int tb = ta; tb < 3; tb++) {
            std::vector<std::pair<Shape, Shape>> ciftler;
            for (int i = 0; i < N; i++) {
                bool dikey = (ta == 1 && tb == 1) && (i % 2 == 0);   // silindir-silindir: yarısı paralel
                ciftler.push_back({rastgele((PrimType)ta, dikey), rastgele((PrimType)tb, dikey)});
            }
            std::vector<char> an(N), gj(N);
            auto t0 = std::chrono::high_resolution_clock::now();
            for (int i = 0; i < N; i++) an[i] = CollisionSystem::test(ciftler[i].first, ciftler[i].second);
            auto t1 = std::chrono::high_resolution_clock::now();
            for (int i = 0; i < N; i++) gj[i] = gjk::intersect(ciftler[i].first, ciftler[i].second);
            auto t2 = std::chrono::high_resolution_clock::now();
            int uyus = 0, kes = 0;
            for (int i = 0; i < N; i++) {
                uyus += an[i] == gj[i];
                kes += an[i];
            }
            toplamHata += N - uyus;
            char ad[64];
            snprintf(ad, sizeof(ad), "%s-%s", PRIM_ADI[ta], PRIM_ADI[tb]);
            printf("%-22s %9.3f %10.1f %12.1f %12.1f\n", ad, 100.0 * uyus / N, 100.0 * kes / N,
                   std::chrono::duration<double, std::nano>(t1 - t0).count() / N,
                   std::chrono::duration<double, std::nano>(t2 - t1).count() / N);
        }
    printf("\nToplam uyuşmazlık: %d / %d\n", toplamHata, 6 * N);
    return toplamHata == 0 ? 0 : 2;   // otomatik testlerde (CI) hata kodu
}

// -----------------------------------------------------------------------------
int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);   // Türkçe karakterler konsolda düzgün görünsün
#endif
    // Rapor/test için parametreler
    const char *shotPath = nullptr;
    bool freezeDemo = false;
    float fyaw = 0, fpitch = 0, fdist = 0, simTime = 0;
    Camera ilkKamera;
    bool arcball = false;
    float clickX = -1, clickY = -1, dragX = -1, dragY = -1;
    int spawnN = 0, setTypeObj = -1, setTypeVal = 0;
    float forceUiScale = 0;
    for (int i = 1; i < argc; i++) {
        auto f = [&](int k) { return (float)atof(argv[i + k]); };
        if (!strcmp(argv[i], "--selftest")) return runSelfTest(i + 1 < argc ? atoi(argv[i + 1]) : 100000);
        else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shotPath = argv[++i];
        else if (!strcmp(argv[i], "--cam") && i + 3 < argc) { ilkKamera.yaw = f(1); ilkKamera.pitch = f(2); ilkKamera.dist = f(3); i += 3; }
        else if (!strcmp(argv[i], "--target") && i + 3 < argc) { ilkKamera.target = vec3(f(1), f(2), f(3)); i += 3; }
        else if (!strcmp(argv[i], "--time") && i + 1 < argc) simTime = f(1), i++;
        else if (!strcmp(argv[i], "--freeze") && i + 3 < argc) { freezeDemo = true; fyaw = f(1); fpitch = f(2); fdist = f(3); i += 3; }
        else if (!strcmp(argv[i], "--noresponse")) app.response = false;
        else if (!strcmp(argv[i], "--nohelp")) app.showHelp = false;
        else if (!strcmp(argv[i], "--help-panel")) app.showHelp = true;
        else if (!strcmp(argv[i], "--noprims")) app.showPrims = false;
        else if (!strcmp(argv[i], "--uiscale") && i + 1 < argc) forceUiScale = f(1), i++;
        else if (!strcmp(argv[i], "--winsize") && i + 2 < argc) { app.winW = atoi(argv[i + 1]); app.winH = atoi(argv[i + 2]); i += 2; }
        else if (!strcmp(argv[i], "--arcball")) arcball = true;
        else if (!strcmp(argv[i], "--select") && i + 1 < argc) app.selected = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--click") && i + 2 < argc) { clickX = f(1); clickY = f(2); i += 2; }
        else if (!strcmp(argv[i], "--drag") && i + 2 < argc) { dragX = f(1); dragY = f(2); i += 2; }
        else if (!strcmp(argv[i], "--spawn") && i + 1 < argc) spawnN = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--settype") && i + 2 < argc) { setTypeObj = atoi(argv[i + 1]); setTypeVal = atoi(argv[i + 2]); i += 2; }
    }

    if (!glfwInit()) {
        fprintf(stderr, "GLFW başlatılamadı\n");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_SAMPLES, 4);
    glfwWindowHint(GLFW_STENCIL_BITS, 8);   // gölgeler için
    GLFWwindow *win = glfwCreateWindow(app.winW, app.winH, "Kampüs Göbeği — Çarpışma Denetimi · Numan AK", nullptr, nullptr);
    if (!win) {
        fprintf(stderr, "Pencere oluşturulamadı (OpenGL 2.1 gerekli)\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);
    glewExperimental = GL_TRUE;
    GLenum glewHata = glewInit();
#ifdef GLEW_ERROR_NO_GLX_DISPLAY
    // Wayland (GLFW 3.4+ varsayılanı): GLX olmadığı için glewInit bu kodu döndürür,
    // ancak OpenGL fonksiyonları o noktada zaten yüklenmiştir -> güvenle yok sayılır.
    if (glewHata == GLEW_ERROR_NO_GLX_DISPLAY) glewHata = GLEW_OK;
#endif
    if (glewHata != GLEW_OK) {
        fprintf(stderr, "GLEW başlatılamadı\n");
        return 1;
    }
    printf("OpenGL %s | GLSL %s | %s\n", glGetString(GL_VERSION), glGetString(GL_SHADING_LANGUAGE_VERSION),
           glGetString(GL_RENDERER));

    glfwSetKeyCallback(win, keyCallback);
    glfwSetMouseButtonCallback(win, mouseButtonCallback);
    glfwSetCursorPosCallback(win, cursorCallback);
    glfwSetScrollCallback(win, scrollCallback);

    Shader sh;
    sh.build();
    buildScene();
    app.cam = ilkKamera;
    if (arcball) app.cam.toggleMode();

    if (setTypeObj >= 0 && setTypeObj < (int)app.objs.size()) {
        int eski = app.objs[setTypeObj].type;
        app.objs[setTypeObj].fit((PrimType)(setTypeVal % 3));
        app.selected = setTypeObj;
        primitiveToast((size_t)setTypeObj, eski);
        for (auto &t : app.toasts) t.age = 0.5f;
    }
    // --time: animasyonu sabit adımlarla t saniye ileri sar (tepki modunda da tekrarlanabilir sonuç)
    for (float t = 0; t < simTime; t += 1.0f / 120) {
        stepAnimation(1.0f / 120);
        for (auto &ts : app.toasts) ts.age += 1.0f / 120;
        for (auto &c : app.contacts) c.age += 1.0f / 120;
        app.contacts.erase(std::remove_if(app.contacts.begin(), app.contacts.end(), [](const App::Contact &c) { return c.age > 1.2f; }),
                           app.contacts.end());
    }
    app.toasts.erase(std::remove_if(app.toasts.begin(), app.toasts.end(), [](const App::Toast &t) { return t.age > 2.0f; }), app.toasts.end());
    for (auto &ts : app.toasts) ts.age = std::max(ts.age, 0.5f);   // ekran görüntüsünde tam görünür

    LineBatch lines;
    // Arayüz ölçeği: macOS Retina'da framebuffer pencerenin 2 katıdır; Windows'ta
    // ekran ölçeklendirmesi (%150 vb.) içerik ölçeği olarak gelir. Arayüz mantıksal
    // koordinatlarda yerleşir, yazılar bu ölçekte basılır -> her ekranda aynı boyut ve netlik.
    {
        int fbw, fbh, ww, wh;
        float sx = 1, sy = 1;
        glfwGetFramebufferSize(win, &fbw, &fbh);
        glfwGetWindowSize(win, &ww, &wh);
        glfwGetWindowContentScale(win, &sx, &sy);
        app.uiScale = std::max(1.0f, std::max(ww > 0 ? (float)fbw / ww : 1.0f, sx));
        if (forceUiScale > 0) app.uiScale = forceUiScale;
        if (app.uiScale > 1.01f) printf("Arayüz ölçeği: %.2f\n", app.uiScale);
    }
    ui.load(assetYolu("assets/fonts/DejaVuSans.ttf"), assetYolu("assets/fonts/DejaVuSans-Bold.ttf"), app.uiScale);
#ifndef __APPLE__
    setWindowIcon(win);   // macOS pencere simgesini desteklemez (Dock simgesi uygulama paketinden gelir)
#endif
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_MULTISAMPLE);
    glLineWidth(1.6f * app.uiScale);   // Retina'da çizgiler incelmesin
    if (!shotPath && !arcball) {   // açılışta kamera yukarıdan süzülerek yerine gelsin
        app.introBase = app.cam;
        app.introT = 0;
    }
    if (!shotPath) pushToast("Kontroller için H tuşuna basın", UI_GOLD);

    double son = glfwGetTime(), fpsSayac = 0;
    int kare = 0, fpsKare = 0;
    float fps = 0;

    while (!glfwWindowShouldClose(win)) {
        double simdi = glfwGetTime();
        float dt = std::min(float(simdi - son), 0.05f);
        son = simdi;

        glfwPollEvents();
        app.time += dt;
        for (auto &t : app.toasts) t.age += dt;
        for (auto &c : app.contacts) c.age += dt;
        app.contacts.erase(std::remove_if(app.contacts.begin(), app.contacts.end(), [](const App::Contact &c) { return c.age > 1.2f; }),
                           app.contacts.end());
        app.toasts.erase(std::remove_if(app.toasts.begin(), app.toasts.end(), [](const App::Toast &t) { return t.age > 2.6f; }),
                         app.toasts.end());
        if (app.introT < 1) {
            app.introT = std::min(1.0f, app.introT + dt / 3.2f);
            float e = 1 - std::pow(1 - app.introT, 3.0f);   // yumuşak yavaşlama
            app.cam.dist = glm::mix(48.0f, app.introBase.dist, e);
            app.cam.pitch = glm::mix(1.15f, app.introBase.pitch, e);
            app.cam.yaw = app.introBase.yaw - (1 - e) * 1.6f;
        }
        if (!shotPath) {
            heldKeys(win, dt);
            stepAnimation(dt);
        }

        glfwGetFramebufferSize(win, &app.winW, &app.winH);
        glfwGetWindowSize(win, &app.curW, &app.curH);
        int w = app.winW, h = app.winH;
        glViewport(0, 0, w, h);
        float aspect = h > 0 ? float(w) / h : 1.0f;

        if (freezeDemo && kare == 0) {
            app.frustum.extract(app.cam.proj(aspect) * app.cam.view());
            app.frozen = app.frustum;
            app.frustumFrozen = true;
            app.cam.yaw = fyaw;
            app.cam.pitch = fpitch;
            app.cam.dist = fdist;
            app.cam.zfar = 250;
        }

        mat4 viewProj = app.cam.proj(aspect) * app.cam.view();
        app.frustum.extract(viewProj);
        const Frustum &kirp = app.frustumFrozen ? app.frozen : app.frustum;

        // 1) çarpışma
        app.col.update(app.objs);
        for (auto &pr : app.col.pairs)   // yeni başlayan çarpışmalar için bildirim
            if (std::find(app.prevPairs.begin(), app.prevPairs.end(), pr) == app.prevPairs.end() && kare > 0)
                pairToast((size_t)pr.first, (size_t)pr.second);
        app.prevPairs = app.col.pairs;

        // 2) culling
        app.visibleCount = 0;
        for (auto &o : app.objs) {
            o.visible = kirp.sphereVisible(o.shape().c, o.cullRadius());
            app.visibleCount += o.visible;
        }

        // test parametreleri: fare tıklaması / sürükleme / nesne ekleme benzetimi
        if (kare == 0 && (clickX >= 0 || spawnN > 0)) {
            for (int k = 0; k < spawnN; k++) spawnObject();
            if (clickX >= 0) {
                int sec = pickObject(clickX, clickY);
                printf("Tıklama (%.0f, %.0f) -> %s\n", clickX, clickY, sec >= 0 ? app.objs[sec].name.c_str() : "(boş alan)");
                if (sec >= 0 && dragX >= 0) {
                    app.selected = sec;
                    vec3 g;
                    if (groundPoint(clickX, clickY, 0.0f, g)) {
                        app.grabOffset = app.objs[sec].pos - g;
                        app.grabOffset.y = 0;
                        vec3 once = app.objs[sec].pos;
                        dragTo(dragX, dragY);
                        vec3 sonra = app.objs[sec].pos;
                        printf("Sürükleme: (%.2f, %.2f) -> (%.2f, %.2f)\n", once.x, once.z, sonra.x, sonra.z);
                    }
                } else if (sec >= 0) app.selected = sec;
            }
            app.col.update(app.objs);
            for (auto &o : app.objs) o.visible = kirp.sphereVisible(o.shape().c, o.cullRadius());
        }

        // 3) çizim -------------------------------------------------------------
        const vec3 SUN_DIR = glm::normalize(vec3(0.55f, 0.50f, 0.42f));   // alçak "altın saat" güneşi
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glUseProgram(sh.prog);
        glEnableVertexAttribArray(sh.aPos);
        glEnableVertexAttribArray(sh.aNor);
        glEnableVertexAttribArray(sh.aCol);
        glUniform1f(sh.uAlpha, 1.0f);
        glUniform1f(sh.uHighlight, 0.0f);
        glUniform3fv(sh.uCamPos, 1, glm::value_ptr(app.cam.eye()));
        glUniform3fv(sh.uSunDir, 1, glm::value_ptr(SUN_DIR));
        mat4 invVP = glm::inverse(viewProj);
        glUniformMatrix4fv(sh.uInvVP, 1, GL_FALSE, glm::value_ptr(invVP));

        // gökyüzü: tam ekran dörtgen, her piksel kendi bakış yönünü hesaplar
        glDisable(GL_DEPTH_TEST);
        {
            vec3 n(0), c(0);
            Vertex a{{-1, -1, 0}, n, c}, b{{1, -1, 0}, n, c}, e{{1, 1, 0}, n, c}, f{{-1, 1, 0}, n, c};
            lines.v.insert(lines.v.end(), {a, b, e, a, e, f});
            lines.flush(sh, mat4(1), GL_TRIANGLES, 3);
        }
        glEnable(GL_DEPTH_TEST);

        // zemin: tek büyük dörtgen; çim, yol ve kaldırım fragment shader'da üretilir
        {
            const float Z = 160;
            vec3 n(0, 1, 0), c(1);
            Vertex a{{-Z, 0, -Z}, n, c}, b{{Z, 0, -Z}, n, c}, e{{Z, 0, Z}, n, c}, f{{-Z, 0, Z}, n, c};
            lines.v.insert(lines.v.end(), {a, b, e, a, e, f});
            lines.flush(sh, viewProj, GL_TRIANGLES, 4);
        }

        // Düzlemsel gölgeler: model, ışık yönünde y=0 düzlemine izdüşürülür:
        //   p' = p - (p.y / L.y) L    -> tek bir 4x4 matris (S)
        // Stencil tamponu her pikseli yalnızca bir kez karartır.
        if (app.shadows && app.showModels) {
            const vec3 &L = SUN_DIR;
            mat4 S(1);
            S[1] = vec4(-L.x / L.y, 0, -L.z / L.y, 0);
            S[3] = vec4(0, 0.003f, 0, 1);
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(GL_EQUAL, 0, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-1, -1);
            glUniform4f(sh.uFlatColor, 0.03f, 0.04f, 0.12f, 0.55f);   // mavimsi akşam gölgesi
            for (auto &o : app.objs)
                if (o.visible) o.model->draw(sh, viewProj, S * o.modelMatrix(), 1);   // mod 1: düz gölge rengi
            glDisable(GL_POLYGON_OFFSET_FILL);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
            glDisable(GL_STENCIL_TEST);
        }
        // gölge geçişi modu 1'de çizer; model çizimi modu 0'a döner
        if (app.showModels) {
            float nabiz = 0.55f + 0.45f * std::sin(app.time * 4.0f);
            for (size_t i = 0; i < app.objs.size(); i++) {
                const PhysObj &o = app.objs[i];
                if (!o.visible) continue;
                bool carp = o.overlapping || o.hitFlash > 0;
                if (carp) {   // ödevdeki "çarpışmada renk değiştirmek": model de mercan tonunda parlar
                    glUniform3f(sh.uTint, COL_HIT.r, COL_HIT.g, COL_HIT.b);
                    glUniform1f(sh.uHighlight, 0.6f + 0.2f * std::sin(app.time * 10.0f));
                } else if ((int)i == app.selected) {
                    glUniform3f(sh.uTint, 1.0f, 0.76f, 0.30f);
                    glUniform1f(sh.uHighlight, nabiz * 0.9f);
                } else {
                    glUniform1f(sh.uHighlight, 0.0f);
                }
                o.model->draw(sh, viewProj, o.modelMatrix());
            }
            glUniform1f(sh.uHighlight, 0.0f);
        }

        // çarpışma primitifleri: nane = serbest, mercan = çarpışıyor, altın = seçili
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_LINE_SMOOTH);
        glHint(GL_LINE_SMOOTH_HINT, GL_NICEST);
        glDisable(GL_DEPTH_TEST);   // primitifler modelin içinde kalsa da görünsün
        if (app.showPrims && app.frustumFrozen) {   // culling ile elenenler: soluk gri hayalet
            for (auto &o : app.objs)
                if (!o.visible) lines.shape(o.shape(), vec3(0.62f, 0.66f, 0.76f));
            glUniform1f(sh.uAlpha, 0.30f);
            lines.flush(sh, viewProj, GL_LINES, 2);
        }
        if (app.showPrims) {
            float nabiz = 0.6f + 0.4f * std::sin(app.time * 10.0f);
            for (size_t i = 0; i < app.objs.size(); i++) {
                const PhysObj &o = app.objs[i];
                if (!o.visible) continue;
                vec3 c = COL_FREE;
                if ((int)i == app.selected) c = COL_SELECT;
                if (o.overlapping || o.hitFlash > 0) c = COL_HIT * (0.75f + 0.25f * nabiz);
                lines.shape(o.shape(), c);
            }
        }
        if (app.frustumFrozen) {
            vec3 k[8];
            app.frozen.corners(k);
            int e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
            for (auto &ed : e) lines.line(k[ed[0]], k[ed[1]], COL_SELECT);
        }
        glUniform1f(sh.uAlpha, 0.72f);
        lines.flush(sh, viewProj, GL_LINES, 2);
        glUniform1f(sh.uAlpha, 1.0f);
        glDisable(GL_LINE_SMOOTH);

        // 4) arayüz ---------------------------------------------------------------
        fpsKare++;
        fpsSayac += dt;
        if (fpsSayac > 0.25) {
            fps = fpsKare / (float)fpsSayac;
            fpsKare = 0;
            fpsSayac = 0;
        }
        {
            int lw = (int)std::lround(w / app.uiScale), lh = (int)std::lround(h / app.uiScale);   // mantıksal boyut
            drawHud(ui, lw, lh, fps);
            ui.flush(sh, lw, lh);
        }
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);

        kare++;
        if (app.screenshotRequest) {
            char ad[64];
            snprintf(ad, sizeof(ad), "ekran_%d.bmp", kare);
            saveScreenshot(ad, w, h);
            app.screenshotRequest = false;
        }
        if (shotPath && kare == 3) {
            saveScreenshot(shotPath, w, h);
            printf("Çizilen %d/%zu | Çarpışma %d | Dar faz %d | Elenen %d\n", app.visibleCount, app.objs.size(),
                   app.col.overlaps, app.col.narrowTests, app.col.broadRejected);
            for (auto &o : app.objs)
                if (o.overlapping || o.hitFlash > 0) printf("  çarpışan: %s (%s)\n", o.name.c_str(), PRIM_ADI_TR[o.type]);
            break;
        }
        glfwSwapBuffers(win);
    }
    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
