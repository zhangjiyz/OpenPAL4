// The presentation never borrows a Vulkan image or a live battle object. The
// artwork worker reads the area BSP once and projects only its static terrain.
#include "core/combat/combat_world_resources.h"
#include "core/resources/package.h"
#include <algorithm>
#include <android/log.h>
#include <bit>
#include <cmath>
#include <fstream>
#include <jni.h>
#include <string>
#include <vector>

namespace {
using namespace pal4::portable;
using namespace std;

string utf(JNIEnv *env, jstring value) {
    auto *p = env->GetStringUTFChars(value, nullptr);
    if (!p)
        return {};
    string result(p);
    env->ReleaseStringUTFChars(value, p);
    return result;
}
using V = array<float, 3>;
V operator+(V a, V b) {
    for (int i = 0; i < 3; i++)
        a[i] += b[i];
    return a;
}
V operator-(V a, V b) {
    for (int i = 0; i < 3; i++)
        a[i] -= b[i];
    return a;
}
V operator*(V a, float k) {
    for (auto &x : a)
        x *= k;
    return a;
}
float dot(V a, V b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V norm(V a) { return a * (1 / sqrtf(dot(a, a))); }
V cross(V a, V b) {
    return V{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
struct Terrain {
    static constexpr int w = 960, h = 720;
    vector<jint> pixels = vector<jint>(w * h, static_cast<jint>(0xff77bdefu));
    vector<float> z = vector<float>(w * h, 1.e8f);
    using C = array<float, 4>;
    C tex(const Texture &t, float u, float v) {
        if (!t.width || !t.height || t.rgba.size() < size_t(t.width) * t.height * 4)
            return {1, 1, 1, 1};
        float x = u * t.width - .5f, y = v * t.height - .5f;
        int a = floor(x), b = floor(y);
        float fx = x - a, fy = y - b;
        C out{};
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++) {
                int px = (a + i) & (t.width - 1), py = (b + j) & (t.height - 1);
                float m = (i ? fx : 1 - fx) * (j ? fy : 1 - fy) / 255;
                for (int n = 0; n < 4; n++)
                    out[n] += m * t.rgba[(py * t.width + px) * 4 + n];
            }
        return out;
    }
    struct Point {
        Vertex v;
        float x, y, d;
    };
    void triangle(const Scene &s, const Draw &dr, Point a, Point b, Point c) {
        float det = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (!isfinite(det) || abs(det) < 1e-5)
            return;
        int l = max(0, int(floor(min({a.x, b.x, c.x})))), r = min(w - 1, int(ceil(max({a.x, b.x, c.x})))),
            t = max(0, int(floor(min({a.y, b.y, c.y})))), e = min(h - 1, int(ceil(max({a.y, b.y, c.y}))));
        for (int y = t; y <= e; y++)
            for (int x = l; x <= r; x++) {
                int at = y * w + x;
                float j = ((x - a.x) * (c.y - a.y) - (y - a.y) * (c.x - a.x)) / det,
                      k = ((y - a.y) * (b.x - a.x) - (x - a.x) * (b.y - a.y)) / det, i = 1 - j - k;
                if (min({i, j, k}) < -.00001)
                    continue;
                i /= a.d;
                j /= b.d;
                k /= c.d;
                float depth = 1 / (i + j + k);
                if (depth > z[at])
                    continue;
                i *= depth;
                j *= depth;
                k *= depth;
#define L(F) (i * a.v.F + j * b.v.F + k * c.v.F)
                C col = {1, 1, 1, 1};
                if (dr.diffuse >= 0)
                    col = tex(s.textures[dr.diffuse], L(uv0[0]), L(uv0[1]));
                if (col[3] < .38)
                    continue;
                if (dr.lightmap >= 0) {
                    auto light = tex(s.textures[dr.lightmap], L(uv1[0]), L(uv1[1]));
                    for (int m = 0; m < 3; m++)
                        col[m] *= light[m] * (1 + s.brightness) * s.saturation[m];
                } else
                    for (int m = 0; m < 3; m++)
                        col[m] *= L(color[m]);
                unsigned rgb = 0xff000000u;
                for (int m = 0; m < 3; m++)
                    rgb |= unsigned(clamp(255 * col[m] * dr.color[m], 0.f, 255.f)) << (16 - 8 * m);
                pixels[at] = bit_cast<jint>(rgb);
                z[at] = depth;
#undef L
            }
    }
    void render(const Scene &s, V pos, V to, float fov) {
        V dir = norm(to - pos), right = norm(cross(dir, {0, 1, 0})), up = cross(right, dir);
        float scale = h * .5f / tanf(fov * .008726646f);
        auto point = [&](Vertex v) {
            V q = V{v.position[0], v.position[1], v.position[2]} - pos;
            Point p{v};
            p.d = dot(q, dir);
            p.x = w * .5f + dot(q, right) * scale / p.d;
            p.y = h * .5f - dot(q, up) * scale / p.d;
            return p;
        };
        for (const auto &d : s.draws) {
            if (size_t(d.first) + d.count > s.vertices.size() || d.diffuse >= int(s.textures.size()) ||
                d.lightmap >= int(s.textures.size()))
                continue;
            for (unsigned n = d.first; n + 2 < d.first + d.count; n += 3) {
                Point src[3] = {point(s.vertices[n]), point(s.vertices[n + 1]), point(s.vertices[n + 2])},
                      out[6];
                int t = 0;
                for (int k = 0; k < 3; k++) {
                    auto a = src[k], b = src[(k + 1) % 3];
                    if (a.d >= 1)
                        out[t++] = a;
                    if ((a.d >= 1) != (b.d >= 1)) {
                        float f = (1 - a.d) / (b.d - a.d);
                        Vertex v = a.v;
                        auto mix = [f](auto &dst, const auto &end) {
                            for (size_t i = 0; i < size(dst); ++i)
                                dst[i] += f * (end[i] - dst[i]);
                        };
                        mix(v.position, b.v.position);
                        mix(v.uv0, b.v.uv0);
                        mix(v.uv1, b.v.uv1);
                        mix(v.color, b.v.color);
                        out[t++] = point(v);
                    }
                }
                for (int k = 2; k < t; k++)
                    triangle(s, d, out[0], out[k - 1], out[k]);
            }
        }
    }
};
} // namespace

extern "C" JNIEXPORT jintArray JNICALL
Java_org_pal4_port_BattleArt_nativeTerrain(JNIEnv *env, jclass, jstring root, jstring area) {
    try {
        CombatWorldResources resources(utf(env, root));
        resources.Load(utf(env, area));
        const auto lease = resources.Borrow();
        Terrain image;
        image.render(lease.World(), {427 * sinf(.075f), 148, 427 * cosf(.075f)}, {0, 38, 10}, 44);
        auto result = env->NewIntArray(image.pixels.size());
        if (result)
            env->SetIntArrayRegion(result, 0, image.pixels.size(), image.pixels.data());
        return result;
    } catch (const std::exception &e) {
        __android_log_print(ANDROID_LOG_WARN, "PAL4", "Battle background unavailable: %s", e.what());
        return nullptr;
    }
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_org_pal4_port_BattleArt_nativeArt(JNIEnv *env, jclass,
                                                                               jstring path, jint index) {
    static const char *members[] = {"imagesets\\gy0.png", "imagesets\\zi0.png", "fonts\\Figures5.png",
                                    "imagesets\\zhangdouxiaotouxiang0.png",
                                    "imagesets\\zhangdouxiaotouxiang_0.imageset"};
    if (index < 0 || index >= int(std::size(members)))
        return nullptr;
    try {
        std::ifstream input(utf(env, path), std::ios::binary);
        PackageReader archive(input);
        auto bytes = archive.ReadIfPresent(members[index], 8u * 1024 * 1024);
        if (!bytes)
            return nullptr;
        auto result = env->NewByteArray(bytes->size());
        if (result)
            env->SetByteArrayRegion(result, 0, bytes->size(), reinterpret_cast<const jbyte *>(bytes->data()));
        return result;
    } catch (const std::exception &e) {
        __android_log_print(ANDROID_LOG_WARN, "PAL4", "Battle atlas unavailable: %s", e.what());
        return nullptr;
    }
}
