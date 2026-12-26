// Native test of src/triggerfx.cpp colour maths. Build: clang -std=c++20 tools-lchtest.cpp -o lchtest.exe
#include <cmath>
#include <algorithm>
#include <cstdio>
typedef unsigned char GLubyte; struct ccColor3B { GLubyte r, g, b; };
namespace {
float s2l(float c) { c /= 255.f; return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f); }
float l2s(float c) { c = std::clamp(c, 0.f, 1.f); return 255.f * (c <= .0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.f / 2.4f) - .055f); }
struct Lab { float L, a, b; };
Lab toLab(ccColor3B c) {
    float r = s2l(c.r), g = s2l(c.g), b = s2l(c.b);
    float l = std::cbrt(.4122214708f * r + .5363325363f * g + .0514459929f * b);
    float m = std::cbrt(.2119034982f * r + .6806995451f * g + .1073969566f * b);
    float s = std::cbrt(.0883024619f * r + .2817188376f * g + .6299787005f * b);
    return {.2104542553f * l + .7936177850f * m - .0040720468f * s, 1.9779984951f * l - 2.4285922050f * m + .4505937099f * s,
            .0259040371f * l + .7827717662f * m - .8086757660f * s};
}
bool labToLinear(Lab k, float out[3]) {
    float l = k.L + .3963377774f * k.a + .2158037573f * k.b, m = k.L - .1055613458f * k.a - .0638541728f * k.b, s = k.L - .0894841775f * k.a - 1.2914855480f * k.b;
    l = l * l * l; m = m * m * m; s = s * s * s;
    out[0] = 4.0767416621f * l - 3.3077115913f * m + .2309699292f * s;
    out[1] = -1.2684380046f * l + 2.6097574011f * m - .3413193965f * s;
    out[2] = -.0041960863f * l - .7034186147f * m + 1.7076147010f * s;
    const float e = 1e-4f;
    return out[0] >= -e && out[0] <= 1 + e && out[1] >= -e && out[1] <= 1 + e && out[2] >= -e && out[2] <= 1 + e;
}
ccColor3B fromLab(Lab k) {
    float rgb[3];
    if (!labToLinear(k, rgb)) {                    // outside the screen's colours: lower chroma (keep lightness + hue)
        float lo = 0.f, hi = 1.f;                   // instead of clipping channels, which bends the hue and jumps
        for (int i = 0; i < 12; i++) { float mid = (lo + hi) * .5f; if (labToLinear({k.L, k.a * mid, k.b * mid}, rgb)) lo = mid; else hi = mid; }
        labToLinear({k.L, k.a * lo, k.b * lo}, rgb);
    }
    auto q = [](float v) { return (GLubyte)std::lround(l2s(v)); };
    return {q(rgb[0]), q(rgb[1]), q(rgb[2])};
}
// Straight line in OKLab (no hue rotation: hue-wheel blending kinked into a visible seam at gamut corners and detoured
// orange->blue through pink, seen in rendered strips 2026-12-26), plus half of the saturation a straight line loses.
ccColor3B mixLch(ccColor3B A, ccColor3B B, float t) {
    if (t <= 0.f) return A; if (t >= 1.f) return B;              // exact endpoints, always GD's colours
    Lab p = toLab(A), q = toLab(B);
    Lab k{p.L + (q.L - p.L) * t, p.a + (q.a - p.a) * t, p.b + (q.b - p.b) * t};
    float c = std::hypot(k.a, k.b), want = std::hypot(p.a, p.b) + (std::hypot(q.a, q.b) - std::hypot(p.a, p.b)) * t;
    if (c > 1e-4f && want > c) { float f = std::min(1.f + (want / c - 1.f) * .5f, 2.f); k.a *= f; k.b *= f; }
    ccColor3B m = fromLab(k);
    // near either end, ease into the plain RGB blend so colours on a sharp gamut corner (pure blue) can't snap
    float edge = std::min(t, 1.f - t) / .20f;
    if (edge < 1.f) {
        float w = 1.f - edge * edge * (3.f - 2.f * edge);
        auto lerpB = [](GLubyte x, GLubyte y, float kk) { return (GLubyte)std::lround(x + (y - x) * kk); };
        m = {lerpB(m.r, lerpB(A.r, B.r, t), w), lerpB(m.g, lerpB(A.g, B.g, t), w), lerpB(m.b, lerpB(A.b, B.b, t), w)};
    }
    return m;
}
float ease(float t) { return t * t * (3.f - 2.f * t); }        // smoothstep: soft start, soft landing
ccColor3B lerpRgb(ccColor3B a, ccColor3B b, float t) {
    return {(GLubyte)std::lround(a.r + (b.r - a.r) * t), (GLubyte)std::lround(a.g + (b.g - a.g) * t), (GLubyte)std::lround(a.b + (b.b - a.b) * t)};
}
bool closeTo(ccColor3B a, ccColor3B b) { return std::abs(a.r - b.r) <= 2 && std::abs(a.g - b.g) <= 2 && std::abs(a.b - b.b) <= 2; }
}

float dE(ccColor3B a, ccColor3B b) { auto p = toLab(a), q = toLab(b); return std::sqrt((p.L-q.L)*(p.L-q.L)+(p.a-q.a)*(p.a-q.a)+(p.b-q.b)*(p.b-q.b)); }
int main() {
    ccColor3B cases[][2] = {{{255,0,0},{0,255,0}}, {{255,255,0},{0,0,255}}, {{255,0,0},{0,0,255}}, {{0,0,0},{255,128,0}}, {{255,255,255},{40,40,40}}, {{0,255,255},{255,0,255}}, {{20,0,60},{255,220,0}}, {{255,255,255},{0,0,255}}, {{0,0,255},{255,0,0}}, {{255,0,255},{0,255,0}}};
    int fails = 0;
    for (auto& c : cases) {
        float mxL = 0, mxR = 0; ccColor3B pL = c[0], pR = c[0];
        for (int i = 1; i <= 100; i++) { float t = i / 100.f; auto qL = mixLch(c[0], c[1], t), qR = lerpRgb(c[0], c[1], t);
            mxL = std::max(mxL, dE(pL, qL)); mxR = std::max(mxR, dE(pR, qR)); pL = qL; pR = qR; }
        float total = dE(c[0], c[1]);
        bool ends = closeTo(mixLch(c[0], c[1], 0.f), c[0]) && closeTo(mixLch(c[0], c[1], 1.f), c[1]);
        bool smooth = mxL <= std::max(mxR * 2.f, total * .04f);   // biggest 1% step: at most 2x GD's own RGB fade (or 4% of the whole change)
        if (!ends || !smooth) fails++;
        auto m = mixLch(c[0], c[1], .5f);
        printf("(%3d,%3d,%3d)->(%3d,%3d,%3d) mid(%3d,%3d,%3d) max 1%%-step dE: oklch %.4f vs rgb %.4f (total %.3f) %s\n", c[0].r,c[0].g,c[0].b,c[1].r,c[1].g,c[1].b,m.r,m.g,m.b, mxL, mxR, total, ends && smooth ? "ok" : "FAIL");
    }
    printf("fails %d\n", fails); return fails;
}