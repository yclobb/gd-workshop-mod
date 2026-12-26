// Better-looking visual triggers (Graphics > "Better triggers"). Purely cosmetic, never gameplay:
//  - Color + Pulse triggers blend in OKLab (perceptual) + half the lost saturation, with a smooth ease, instead of
//    straight RGB lines that go grey/dark mid-fade (yellow->blue passes pure grey in RGB; strips + numbers 2026-12-26). Same start, same end, same duration: only the in-between colours change.
//  - Lens Circle: a minimum edge softness so a hard ring doesn't alias. Size/strength untouched.
// Safety: each hook first lets GD compute its own value and only replaces it when GD's value equals the plain RGB
// mix this code assumes (+-2 per channel). Anything else (copy colours, HSV pulses, player colours) stays GD's.
#include "ui.hpp"
#include <Geode/modify/ColorAction.hpp>
#include <Geode/modify/GJEffectManager.hpp>
#include <Geode/modify/ShaderLayer.hpp>

bool workshopBetterTriggers();   // postfx.cpp (Graphics setting, off in Safe Mode)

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

class $modify(TFColor, ColorAction) {
    void step(float dt) {
        ColorAction::step(dt);
        if (!workshopBetterTriggers() || m_duration <= 0.f || m_copyID != 0 || m_playerColor > 0) return;
        float t = m_deltaTime / m_duration;
        if (t <= 0.f || t >= 1.f) return;
        if (!closeTo(m_color, lerpRgb(m_fromColor, m_toColor, t))) return;   // not the plain fade this assumes: leave GD's colour
        m_color = mixLch(m_fromColor, m_toColor, ease(t));
    }
};

class $modify(TFPulse, GJEffectManager) {
    ccColor3B colorForPulseEffect(ccColor3B const& base, PulseEffectAction* a) {
        auto r = GJEffectManager::colorForPulseEffect(base, a);
        if (!workshopBetterTriggers() || !a) return r;
        float v = std::clamp(a->m_currentValue, 0.f, 1.f);
        if (v <= 0.f || v >= 1.f) return r;
        if (!closeTo(r, lerpRgb(base, a->m_color, v))) return r;           // HSV pulse or anything else: GD's result
        return mixLch(base, a->m_color, ease(v));
    }
};

class $modify(TFLens, ShaderLayer) {
    void preLensCircleShader() {
        if (!workshopBetterTriggers() || m_state.m_lensCircleSize <= 0.f) { ShaderLayer::preLensCircleShader(); return; }
        float keep = m_state.m_lensCircleFade, minFade = m_state.m_lensCircleSize * .03f;
        if (keep >= minFade) { ShaderLayer::preLensCircleShader(); return; }
        m_state.m_lensCircleFade = minFade;                            // soften only the uniforms sent this frame
        ShaderLayer::preLensCircleShader();
        m_state.m_lensCircleFade = keep;                               // GD's own state stays exactly as it was
    }
};
