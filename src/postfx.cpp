// Graphics: the level is drawn into a texture, then a chain of full-screen passes (bloom chain, composite, motion blur,
// lens/output stage) draws it to the screen. Also hosts White Cap (light sensitivity) + Focused Brightness (spotlight).
#include "ui.hpp"
#include <Geode/modify/GJBaseGameLayer.hpp>

// All passes draw one full-screen quad given straight in clip space (no cocos matrices involved).
static const char* kVsh = R"(
attribute vec4 a_position; attribute vec2 a_texCoord;
varying vec2 v_tex;
void main() { gl_Position = a_position; v_tex = a_texCoord; })";

// shared by every pass
static const char* kCommon = R"(
#ifdef GL_ES
precision highp float;
#endif
varying vec2 v_tex;
uniform float u_thresh;
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
float max3(vec3 c) { return max(max(c.r, c.g), c.b); }
float min3(vec3 c) { return min(min(c.r, c.g), c.b); }
float hash12(vec2 p) { vec3 p3 = fract(vec3(p.xyx) * 0.1031); p3 += dot(p3, p3.yzx + 33.33); return fract((p3.x + p3.y) * p3.z); }
// anti-flash: how much of the screen is bright? Read from u_lumTex: a 64x40 map of the WHOLE screen (each texel
// averages its cell) smoothed over ~0.25 s, so one object crossing a sample point can't flip the glow between
// frames (a 16-point grid did: Cinematic flickered +-10/255 frame to frame in a real recording).
// x = 0..1 (0 below 15% bright, 1 above 55%), y = average brightness, z = threshold used (rises toward 0.93)
uniform sampler2D u_lumTex;
vec3 g_cov;
void coverage() {
    vec2 s = vec2(0.0);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) s += texture2D(u_lumTex, vec2(0.125 + 0.25 * float(x), 0.125 + 0.25 * float(y))).rg;
    s /= 16.0;
    float k = smoothstep(0.15, 0.55, s.x);
    g_cov = vec3(k, s.y, mix(u_thresh, max(u_thresh, 0.93), k));
}
// what glows: a soft knee, so glow fades in with a fading object instead of popping on at the threshold, and
// scaled by the BASE threshold, so the raised anti-flash threshold really dims it
vec3 knee(vec3 c) {
    float th = g_cov.z, kn = 0.08, br = max3(c);   // 0.2 (12-26 evening) made far too much glow: neon outlines x0.63
    float rq = clamp(br - th + kn, 0.0, 2.0 * kn); rq = rq * rq / (4.0 * kn + 1e-4);
    return c * max(rq, br - th) / max(br, 1e-4) / (1.0 - u_thresh + 1e-3);
}
// 13-tap downsample (Jimenez 2014): smooth and stable when small bright things move (no shimmering halo).
// karis = weight each 2x2 group by 1/(1+brightness) so a single hot pixel can't flicker the whole halo.
vec3 down13(sampler2D t, vec2 uv, vec2 d, bool karis) {
    vec3 A = texture2D(t, uv + d * vec2(-2.0, -2.0)).rgb, B = texture2D(t, uv + d * vec2(0.0, -2.0)).rgb, C = texture2D(t, uv + d * vec2(2.0, -2.0)).rgb;
    vec3 D = texture2D(t, uv + d * vec2(-1.0, -1.0)).rgb, E = texture2D(t, uv + d * vec2(1.0, -1.0)).rgb;
    vec3 F = texture2D(t, uv + d * vec2(-2.0, 0.0)).rgb, G = texture2D(t, uv).rgb, H = texture2D(t, uv + d * vec2(2.0, 0.0)).rgb;
    vec3 I = texture2D(t, uv + d * vec2(-1.0, 1.0)).rgb, J = texture2D(t, uv + d * vec2(1.0, 1.0)).rgb;
    vec3 K = texture2D(t, uv + d * vec2(-2.0, 2.0)).rgb, L = texture2D(t, uv + d * vec2(0.0, 2.0)).rgb, M = texture2D(t, uv + d * vec2(2.0, 2.0)).rgb;
    vec3 g0 = (D + E + I + J) * 0.25, g1 = (A + B + F + G) * 0.25, g2 = (B + C + G + H) * 0.25, g3 = (F + G + K + L) * 0.25, g4 = (G + H + L + M) * 0.25;
    if (!karis) return g0 * 0.5 + (g1 + g2 + g3 + g4) * 0.125;
    float w0 = 0.5 / (1.0 + luma(g0)), w1 = 0.125 / (1.0 + luma(g1)), w2 = 0.125 / (1.0 + luma(g2)), w3 = 0.125 / (1.0 + luma(g3)), w4 = 0.125 / (1.0 + luma(g4));
    return (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
}
)";

// bloom prefilter: scene -> half size, keeps only what should glow (threshold BEFORE blurring, so small bright things
// like orbs keep their halo instead of being averaged away). Alpha = "star source": a small, nearly white hot spot.
static const char* kFshPre = R"(
uniform sampler2D CC_Texture0; uniform vec2 u_d; uniform float u_focus; uniform sampler2D u_whiteTex; uniform float u_wsoft;
void main() {
    coverage();
    vec3 c = down13(CC_Texture0, v_tex, u_d, true);
    vec3 b = knee(c);
    if (u_wsoft > 0.0) b *= 1.0 - 0.75 * u_wsoft * smoothstep(0.25, 0.7, texture2D(u_whiteTex, v_tex).r);   // big white areas glow less
    if (u_focus > 0.5 && u_focus < 1.5) b *= clamp((luma(c) - g_cov.y - 0.15) * 4.0, 0.0, 1.0);   // Highlights
    if (u_focus > 1.5) b *= 1.0 - smoothstep(0.25, 0.7, distance(v_tex, vec2(0.5)));               // Centre
    // star source: the centre must be almost pure white AND much brighter than a ring 6 texels out (a point, not an area)
    float w0 = min3(texture2D(CC_Texture0, v_tex).rgb);
    float ring = 0.25 * (min3(texture2D(CC_Texture0, v_tex + u_d * vec2(12.0, 0.0)).rgb) + min3(texture2D(CC_Texture0, v_tex - u_d * vec2(12.0, 0.0)).rgb)
                       + min3(texture2D(CC_Texture0, v_tex + u_d * vec2(0.0, 12.0)).rgb) + min3(texture2D(CC_Texture0, v_tex - u_d * vec2(0.0, 12.0)).rgb));
    float star = smoothstep(0.93, 0.99, w0) * clamp((w0 - ring) * 2.0, 0.0, 1.0) * (1.0 - g_cov.x);
    gl_FragColor = vec4(b, star);
})";
// whole-screen brightness map for anti-flash: each texel = its cell's share of bright pixels + average brightness
static const char* kFshLum = R"(
uniform sampler2D CC_Texture0; uniform vec2 u_cell; uniform float u_whiteMode;
void main() {
    vec2 a = vec2(0.0);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        vec3 s = texture2D(CC_Texture0, v_tex + (vec2(float(x), float(y)) - 1.5) * 0.25 * u_cell).rgb;
        float hot = u_whiteMode > 0.5 ? smoothstep(0.72, 0.9, min3(s)) : smoothstep(u_thresh - 0.04, u_thresh + 0.04, max3(s));
        a += vec2(hot, luma(s));
    }
    gl_FragColor = vec4(a / 16.0, 0.0, 1.0);
})";
static const char* kFshDown = R"(
uniform sampler2D CC_Texture0; uniform vec2 u_d;
void main() { gl_FragColor = vec4(down13(CC_Texture0, v_tex, u_d, false), 1.0); })";
// 3x3 tent upsample, added (blend ONE, ONE) onto the next bigger level: the sum of all levels = a long, soft glow tail
static const char* kFshUp = R"(
uniform sampler2D CC_Texture0; uniform vec2 u_d; uniform float u_w;
void main() {
    vec3 s = texture2D(CC_Texture0, v_tex + u_d * vec2(-1.0, -1.0)).rgb + texture2D(CC_Texture0, v_tex + u_d * vec2(1.0, -1.0)).rgb
           + texture2D(CC_Texture0, v_tex + u_d * vec2(-1.0, 1.0)).rgb + texture2D(CC_Texture0, v_tex + u_d * vec2(1.0, 1.0)).rgb
           + 2.0 * (texture2D(CC_Texture0, v_tex + u_d * vec2(0.0, -1.0)).rgb + texture2D(CC_Texture0, v_tex + u_d * vec2(0.0, 1.0)).rgb
                  + texture2D(CC_Texture0, v_tex + u_d * vec2(-1.0, 0.0)).rgb + texture2D(CC_Texture0, v_tex + u_d * vec2(1.0, 0.0)).rgb)
           + 4.0 * texture2D(CC_Texture0, v_tex).rgb;
    gl_FragColor = vec4(s / 16.0 * u_w, 1.0);
})";
static const char* kFshCopy = R"(
uniform sampler2D CC_Texture0;
void main() { gl_FragColor = vec4(texture2D(CC_Texture0, v_tex).rgb, 1.0); })";
// supersampling above 2x: a 4x4 box average down to screen size (bilinear alone would skip pixels and shimmer)
static const char* kFshBox = R"(
uniform sampler2D CC_Texture0; uniform vec2 u_d;
void main() {
    gl_FragColor = vec4((texture2D(CC_Texture0, v_tex + u_d * vec2(-1.0, -1.0)).rgb + texture2D(CC_Texture0, v_tex + u_d * vec2(1.0, -1.0)).rgb
                       + texture2D(CC_Texture0, v_tex + u_d * vec2(-1.0, 1.0)).rgb + texture2D(CC_Texture0, v_tex + u_d * vec2(1.0, 1.0)).rgb) * 0.25, 1.0);
})";

// lens/output stage: chromatic edge, vignette, grain, dithering, letterbox, A/B split. FINAL composite does it inline.
static const char* kOutputOps = R"(
uniform float u_vign; uniform float u_grain; uniform float u_dither; uniform float u_time; uniform float u_bars; uniform float u_split;
vec3 outputOps(vec3 c, vec3 plain) {
    if (u_vign > 0.0) c *= 1.0 - u_vign * smoothstep(0.35, 0.75, distance(v_tex, vec2(0.5)));
    if (u_grain > 0.0) {                            // film grain: strongest in the midtones, almost none in pure black/white
        float l = luma(c);
        c += (hash12(gl_FragCoord.xy + vec2(u_time * 61.7, u_time * 37.3)) - 0.5) * u_grain * (0.35 + 2.6 * l * (1.0 - l));
    }
    if (u_dither > 0.0) c += (fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5) / 255.0;   // kills banding
    if (u_bars > 0.0) c *= smoothstep(0.5 - u_bars, 0.5 - u_bars + 0.002, 0.5 - abs(v_tex.y - 0.5));                          // letterbox
    if (u_split > 0.0) {
        if (gl_FragCoord.x > u_split) c = plain;   // right of the line: no effects
        if (abs(gl_FragCoord.x - u_split) < 1.5) c = vec3(1.0);
    }
    return c;
}
)";
static const char* kFshOut = R"(
uniform sampler2D CC_Texture0; uniform sampler2D u_plainTex; uniform float u_ca;
void main() {
    vec3 c = texture2D(CC_Texture0, v_tex).rgb;
    if (u_ca > 0.0) {                               // edge chromatic aberration: red/blue split grows toward the corners
        vec2 d = v_tex - vec2(0.5); vec2 off = d * u_ca * dot(d, d) * 4.0 * 0.006;
        c.r = texture2D(CC_Texture0, v_tex + off).r; c.b = texture2D(CC_Texture0, v_tex - off).b;
    }
    gl_FragColor = vec4(outputOps(c, texture2D(u_plainTex, v_tex).rgb), 1.0);
})";

// the main look: sharpen, glow family, exposure, highlight rolloff, grade, ghost, White Cap, spotlight
static const char* kFshComp = R"(
uniform sampler2D CC_Texture0;
uniform sampler2D u_haloTex; uniform sampler2D u_flareTex; uniform sampler2D u_brightTex; uniform sampler2D u_dirtTex; uniform sampler2D u_histTex;
uniform vec2 u_texel; uniform vec2 u_btexel; uniform float u_aspect; uniform float u_chain;
uniform float u_cap; uniform float u_spotOn; uniform vec2 u_spot; uniform float u_radius; uniform float u_dark;
uniform float u_sharp; uniform float u_vib; uniform float u_bloom; uniform float u_bloomR; uniform float u_expo; uniform float u_atmos; uniform float u_focus;
uniform float u_halo; uniform float u_streak; uniform float u_rays; uniform vec2 u_rayC; uniform float u_ghost;
uniform sampler2D u_clarTex; uniform float u_clar;
uniform sampler2D u_dofA; uniform sampler2D u_dofB; uniform float u_dof; uniform float u_dofBand; uniform vec2 u_dofTA; uniform vec2 u_dofTB;
uniform float u_tone; uniform float u_pop; uniform float u_popHue; uniform float u_areaOn; uniform float u_dofMode; uniform float u_dofX;
uniform sampler2D u_whiteTex; uniform vec2 u_whiteT; uniform float u_wsoft;
vec3 tent9(sampler2D t, vec2 uv, vec2 d) {
    return (texture2D(t, uv + d * vec2(-1.0, -1.0)).rgb + texture2D(t, uv + d * vec2(1.0, -1.0)).rgb + texture2D(t, uv + d * vec2(-1.0, 1.0)).rgb
          + texture2D(t, uv + d * vec2(1.0, 1.0)).rgb + 2.0 * (texture2D(t, uv + vec2(0.0, -d.y)).rgb + texture2D(t, uv + vec2(0.0, d.y)).rgb
          + texture2D(t, uv + vec2(-d.x, 0.0)).rgb + texture2D(t, uv + vec2(d.x, 0.0)).rgb) + 4.0 * texture2D(t, uv).rgb) / 16.0;
}
uniform float u_flare; uniform float u_dirt; uniform float u_star; uniform float u_film; uniform float u_roll; uniform float u_pulse; uniform float u_hk;
#ifdef FINAL
uniform float u_ca;
#endif
vec3 bright(vec2 uv) {
    vec3 s = texture2D(CC_Texture0, uv).rgb;
    vec3 b = max(s - vec3(g_cov.z), 0.0) / (1.0 - g_cov.z + 1e-3);   // per channel (as measured x0.94); the hue-kept knee added ~50% more glow on saturated text
    if (u_focus > 0.5 && u_focus < 1.5) b *= clamp((luma(s) - g_cov.y - 0.15) * 4.0, 0.0, 1.0);
    return b;
}
void main() {
    vec3 c = texture2D(CC_Texture0, v_tex).rgb;
    vec3 plain = c;
#ifdef FINAL
    if (u_ca > 0.0) {
        vec2 d = v_tex - vec2(0.5); vec2 off = d * u_ca * dot(d, d) * 4.0 * 0.006;
        c.r = texture2D(CC_Texture0, v_tex + off).r; c.b = texture2D(CC_Texture0, v_tex - off).b;
    }
#endif
    if (u_sharp > 0.0) {                            // CAS-style: unsharp mask, weaker where local contrast is already high
        vec3 n = texture2D(CC_Texture0, v_tex + vec2(0.0, u_texel.y)).rgb, s = texture2D(CC_Texture0, v_tex - vec2(0.0, u_texel.y)).rgb;
        vec3 e = texture2D(CC_Texture0, v_tex + vec2(u_texel.x, 0.0)).rgb, w = texture2D(CC_Texture0, v_tex - vec2(u_texel.x, 0.0)).rgb;
        vec3 mx = max(max(max(n, s), max(e, w)), c), mn = min(min(min(n, s), min(e, w)), c);
        vec3 amp = clamp(min(mn, vec3(1.0) - mx) / max(mx, vec3(1e-3)), 0.0, 1.0);
        c = clamp(c + (c - (n + s + e + w) * 0.25) * sqrt(amp) * u_sharp * 2.0, 0.0, 1.0);
    }
    if (u_clar > 0.0) {                             // clarity: local contrast at ~20-40 px (bark, bevels), midtones only,
        float l = luma(c), b = texture2D(u_clarTex, v_tex).g;   // capped so bright edges get no halo, hue kept
        // gentle: at most +-3% at 100%, no divide by brightness (it blew dark areas up into a ~17 px block grid)
        float d = clamp(l - b, -0.1, 0.1) * 4.0 * l * (1.0 - l);
        c = clamp(c * (1.0 + d * u_clar * 0.3), 0.0, 1.0);
    }
    if (u_wsoft > 0.0) {                            // white soften: where a LOT of white sits together (local white share
        float dens = tent9(u_whiteTex, v_tex, u_whiteT).r;   // over ~50 px), dim it a little and soften its borders;
        float k = smoothstep(0.25, 0.7, dens) * u_wsoft;     // lone white details (text, orb cores) have low share: untouched
        if (k > 0.002) {
            float wp = smoothstep(0.7, 0.95, min3(c));
            // rim = white pixel next to a big white area but not deep inside it (lone white text: dens low -> no blur)
            float rim = wp * smoothstep(0.15, 0.35, dens) * (1.0 - smoothstep(0.45, 0.75, dens));
            c = mix(c, tent9(u_dofA, v_tex, u_dofTA), rim * u_wsoft * 0.4);   // feathered rim; the inside keeps its detail
            c *= 1.0 - 0.12 * k * wp;                                  // hue-preserving dim, up to -12% at 100%
        }
    }
    if (u_dof > 0.0) {                              // edge depth blur: sharp band in the middle, two blur layers toward top/bottom
        // Bands: top/bottom. Lens: an oval of full detail around the player (slightly left of centre), softer outward.
        float e = u_dofMode > 0.5
            ? length((v_tex - vec2(u_dofX, 0.5)) * vec2(u_aspect, 1.0)) / length(vec2(max(u_dofX, 1.0 - u_dofX) * u_aspect, 0.5))
            : abs(v_tex.y - 0.5) * 2.0;
        float m = smoothstep(u_dofBand, 1.0, e) * u_dof;
        if (m > 0.002) {
            c = mix(c, tent9(u_dofA, v_tex, u_dofTA), clamp(m * 2.0, 0.0, 1.0));
            c = mix(c, tent9(u_dofB, v_tex, u_dofTB), clamp(m * 2.0 - 1.0, 0.0, 1.0));
        }
    }
    vec3 L = vec3(0.0);                             // all added light, combined with the picture by the rolloff below
    if (u_bloom + u_halo + u_streak + u_rays + u_flare + u_dirt + u_star + u_film > 0.0) {
        coverage();
        float cap2 = mix(1.0, 0.25, g_cov.x);      // anti-flash: a mostly-bright screen gets a quarter of every light effect
        if (u_bloom > 0.0) {                        // tight glow: 12 taps on two rings
            vec3 g = vec3(0.0);
            for (int i = 0; i < 6; i++) {
                float an = float(i) * 1.0472;
                vec2 d = vec2(cos(an), sin(an)) * u_texel * u_bloomR;
                g += bright(v_tex + d) * 0.6 + bright(v_tex + d * 2.2 + d.yx * 0.5) * 0.4;
            }
            float capped = u_bloom * cap2;
            if (u_focus > 1.5) capped *= 1.0 - smoothstep(0.25, 0.7, distance(v_tex, vec2(0.5)));
            L += g / 6.0 * capped * 1.6;
        }
        if (u_chain > 0.5) {
            vec3 h = texture2D(u_haloTex, v_tex).rgb * u_hk;     // 5 blur radii summed -> wide, soft glow tail
            L += h * u_halo * 2.0 * cap2;
            L += h * vec3(1.0, 0.30, 0.10) * u_film * 1.2 * cap2;   // halation: film's warm red glow around bright lights
            if (u_dirt > 0.0) {                     // lens dirt: smudges only show where bright light falls on them
                vec3 wide = texture2D(u_flareTex, v_tex).rgb * 0.25;
                L += (wide * 2.5 + h) * texture2D(u_dirtTex, v_tex).r * u_dirt * 3.0 * cap2;
            }
            if (u_flare > 0.0) {                    // lens flare ghosts: bright spots reflected through the centre, rainbow edges
                vec2 tc = vec2(1.0) - v_tex, gv = (vec2(0.5) - tc) * 0.42;
                vec3 f = vec3(0.0);
                for (int i = 1; i <= 4; i++) {
                    vec2 o = tc + gv * float(i);
                    float w = pow(max(1.0 - length((vec2(0.5) - o) * vec2(u_aspect, 1.0)) / (0.75 * u_aspect), 0.0), 4.0);
                    w *= step(0.0, o.x) * step(o.x, 1.0) * step(0.0, o.y) * step(o.y, 1.0);
                    vec2 cd = normalize(gv + 1e-5) * 0.005 * float(i);
                    f += vec3(texture2D(u_flareTex, o + cd).r, texture2D(u_flareTex, o).g, texture2D(u_flareTex, o - cd).b) * w;
                }
                vec2 hv = normalize((vec2(0.5) - tc) * vec2(u_aspect, 1.0) + 1e-5) / vec2(u_aspect, 1.0) * 0.36;
                vec2 ho = tc + hv;
                float hw = pow(max(1.0 - length((vec2(0.5) - ho) * vec2(u_aspect, 1.0)) / (0.7 * u_aspect), 0.0), 5.0);
                f += texture2D(u_flareTex, ho).rgb * hw * 0.6;
                f *= mix(vec3(1.0, 0.55, 0.85), vec3(0.55, 0.85, 1.2), clamp(length(v_tex - 0.5) * 1.6, 0.0, 1.0));
                L += f * 0.25 * u_flare * 1.5 * cap2;
            }
            if (u_streak > 0.0) {                   // anamorphic streak: long, thin, cool-tinted
                vec3 st = vec3(0.0);
                for (int i = 1; i <= 16; i++) {
                    vec2 o = vec2(float(i) * u_btexel.x * 2.5, 0.0); float w = exp(-float(i) * 0.16);
                    st += (texture2D(u_brightTex, v_tex + o).rgb + texture2D(u_brightTex, v_tex - o).rgb) * w;
                }
                L += vec3(luma(st)) * vec3(0.7, 0.85, 1.1) * u_streak * 0.3 * cap2;
            }
            if (u_star > 0.0) {                     // star glints: 6 rays, only from small near-white hot spots, capped
                float sg = 0.0;
                for (int dIdx = 0; dIdx < 3; dIdx++) {
                    float an = 0.2618 + float(dIdx) * 1.0472;
                    vec2 dir = vec2(cos(an), sin(an)) * u_btexel * 2.0;
                    for (int i = 1; i <= 10; i++) { float w = 1.0 - float(i) / 11.0; sg += (texture2D(u_brightTex, v_tex + dir * float(i)).a + texture2D(u_brightTex, v_tex - dir * float(i)).a) * w * w; }
                }
                L += vec3(min(sg * 0.12, 0.6)) * u_star * cap2;
            }
        }
        if (u_rays > 0.0) {                         // god rays: bright pixels blurred outward from the player
            vec2 dir = v_tex - u_rayC; vec3 r = vec3(0.0);
            for (int i = 1; i <= 12; i++) { float f = float(i) / 12.0; r += bright(v_tex - dir * f * 0.35) * (1.0 - f); }
            L += r / 12.0 * u_rays * cap2 * 1.5;
        }
        L *= u_pulse;                               // beat pulse (1.0 when off)
    }
    c *= u_expo;                                    // exposure; brighter than 1x eases into white instead of clipping
    if (u_expo > 1.0) c = mix(c, 0.8 + 0.2 * (1.0 - exp(-(c - 0.8) / 0.2)), step(0.8, c));   // (Ultra's +1 clipped 48% of a blue level flat)
    c = min(c, vec3(1.0));
    // adding light: never clips. Hue-preserving part: the light goes in only as far as it fits without changing the
    // pixel's colour (exactly linear up to 60% of the room, then eases), so saturated colours (And Ever's pink-gold
    // text) keep their colour and the glow lands AROUND them. Highlight rolloff blends toward the camera-like
    // per-channel fill, where very hot light turns cores white. (Per-channel only: text saturation 0.59 -> 0.09.)
    // Light goes AROUND bright things, not onto them: a bright surface keeps its own detail (test clip:
    // the moon's craters were erased into a flat glowing disc, and the ship vanished in a white section).
    // Judged on the AREA (1/4-scale blur), not the pixel: per pixel, dark craters got more light than the bright rim
    // and were filled in (crater spread 34 -> 17 on a test frame).
    float area = u_areaOn > 0.5 ? luma(tent9(u_dofA, v_tex, u_dofTA)) : luma(c);
    L *= mix(1.0, 0.03, smoothstep(0.35, 0.75, area));
    vec3 hr = max(vec3(1.0) - c, 0.0);
    float xh = max3(L / max(hr, vec3(1e-4)));
    float kh = xh > 1e-5 ? (xh < 0.6 ? 1.0 : (0.6 + 0.4 * (1.0 - exp(-(xh - 0.6) / 0.4))) / xh) : 1.0;
    vec3 xc = L / max(hr, vec3(1e-3));
    vec3 pc = hr * mix(xc, 0.6 + 0.4 * (1.0 - exp(-(xc - 0.6) / 0.4)), step(0.6, xc));
    c += mix(L * kh, pc, u_roll);
    if (u_atmos > 0.0) {                            // atmosphere: tint the whole frame toward its own average colour
        vec3 avg = vec3(0.0);
        for (int y = 0; y < 3; y++) for (int x2 = 0; x2 < 3; x2++) avg += texture2D(CC_Texture0, vec2(0.17 + 0.33 * float(x2), 0.17 + 0.33 * float(y))).rgb;
        avg /= 9.0;
        vec3 t = c * clamp(avg / max(luma(avg), 0.04), 0.0, 2.0);
        t *= luma(c) / max(luma(t), 1e-4);          // tint only, same brightness (multiplying pushed blue levels' blue past 1: 45-55% clipped flat)
        t /= max(1.0, max3(t));                     // and never out of range: scale down, keeping the hue
        c = mix(c, t, u_atmos * 0.6) + avg * u_atmos * 0.03;
    }
    if (u_tone > 0.0) {                             // split tone: cool shadows / warm highlights, brightness kept, whites stay white
        float l = luma(c), wh = 1.0 - smoothstep(0.8, 1.0, min3(c));
        vec3 t = max(c + (vec3(-0.03, 0.01, 0.06) * (1.0 - l) * (1.0 - l) + vec3(0.06, 0.02, -0.04) * l * l * wh) * u_tone, 0.0);
        c = clamp(t * (l / max(luma(t), 1e-4)), 0.0, 1.0);
    }
    if (u_pop > 0.0) {                              // hue pop: more saturation for ONE hue; greys and whites untouched
        float mx = max3(c), mn = min3(c), d = mx - mn, h = 0.0;
        if (d > 1e-4) { if (mx == c.r) h = mod((c.g - c.b) / d, 6.0); else if (mx == c.g) h = (c.b - c.r) / d + 2.0; else h = (c.r - c.g) / d + 4.0; }
        float dh = abs(h / 6.0 - u_popHue); dh = min(dh, 1.0 - dh);
        float w = exp(-dh * dh / 0.0072) * smoothstep(0.08, 0.25, d / max(mx, 1e-4)), l = luma(c);
        c = clamp(mix(vec3(l), c, 1.0 + u_pop * w * 0.8), 0.0, 1.0);
    }
    if (u_vib > 0.0) {                              // vibrance: boosts dull colours more than already-saturated ones
        float sat = max3(c) - min3(c), l = luma(c);
        c = mix(vec3(l), c, 1.0 + u_vib * (1.0 - clamp(sat, 0.0, 1.0)));
    }
    if (u_film > 0.0) {                             // film look: gentle S-curve + cool shadows / warm highlights
        vec3 s = c + c * (1.0 - c) * (c - 0.45) * 1.2;
        c = mix(c, clamp(s, 0.0, 1.0), u_film * 0.6);
        float l = luma(c);
        c += (vec3(-0.02, 0.005, 0.03) * (1.0 - l) * (1.0 - l) + vec3(0.035, 0.012, -0.025) * l * l) * u_film;
    }
    if (u_ghost > 0.0) c = max(c, texture2D(u_histTex, v_tex).rgb * u_ghost);   // ghost trail (history is pre-lens: no vignette/grain)
    c = clamp(c, 0.0, 1.0);
    float m = max3(c);                              // White Cap: keep the hue, only the brightest parts come down
    if (m > u_cap) c *= u_cap / m;
    if (u_spotOn > 0.5) c *= 1.0 - u_dark * smoothstep(u_radius, u_radius * 1.7, distance(gl_FragCoord.xy, u_spot));
#ifdef FINAL
    c = outputOps(c, plain);
#endif
    gl_FragColor = vec4(c, 1.0);
})";

// all graphics settings; ints are percents (exposure: tenths of a stop, -10..+10)
struct Vis { int scale = 100, sharp = 0, vib = 0, splitPos = 50; bool split = false;
             int bloom = 0, thresh = 75, expo = 0, atmos = 0, trail = 0, focus = 1;
             int halo = 0, streak = 0, rays = 0, ghost = 0, vign = 0, grain = 0, ca = 0;
             int blur = 0, film = 0, roll = 0, beat = 0, flare = 0, dirt = 0, star = 0, bars = 0, clar = 0, wsoft = 0, tone = 0, pop = 0, popHue = 0, dof = 0, dofBand = 70, dofMode = 0, dofX = 42; bool smooth = true; bool trig = false; bool dither = true; };
#define VIS_FIELDS X(scale, 100) X(sharp, 0) X(vib, 0) X(splitPos, 50) X(bloom, 0) X(thresh, 75) X(expo, 0) X(atmos, 0) X(trail, 0) X(focus, 1) X(halo, 0) X(streak, 0) X(rays, 0) X(ghost, 0) X(vign, 0) X(grain, 0) X(ca, 0) \
    X(blur, 0) X(film, 0) X(roll, 0) X(beat, 0) X(flare, 0) X(dirt, 0) X(star, 0) X(bars, 0) X(clar, 0) X(wsoft, 0) X(tone, 0) X(pop, 0) X(popHue, 0) X(dof, 0) X(dofBand, 70) X(dofMode, 0) X(dofX, 42)
static const float kPopHue[8] = {0.92f, 0.12f, 0.51f, 0.33f, 0.76f, 0.0f, 0.07f, 0.62f};
static const char* kPopName[8] = {"Pink", "Gold", "Cyan", "Green", "Purple", "Red", "Orange", "Blue"};
static Vis loadVis() {
    auto v = Mod::get()->getSavedValue<matjson::Value>("visuals", matjson::Value::object()); Vis r;
#define X(f, d) r.f = (int)v[#f].asInt().unwrapOr(d);
    VIS_FIELDS
#undef X
    r.split = v["split"].asBool().unwrapOr(false); r.smooth = v["smooth"].asBool().unwrapOr(true); r.trig = v["trig"].asBool().unwrapOr(false); r.dither = v["dither"].asBool().unwrapOr(true); return r;
}
static void saveVis(Vis const& r) {
    matjson::Value v = matjson::Value::object();
#define X(f, d) v[#f] = r.f;
    VIS_FIELDS
#undef X
    v["split"] = r.split; v["smooth"] = r.smooth; v["trig"] = r.trig; v["dither"] = r.dither;
    Mod::get()->setSavedValue("visuals", v); (void)Mod::get()->saveData();
}
// presets: what "Recommended" means is written down here, not guessed per user
static constexpr int kPresets = 9;
static const char* kPresetNames[kPresets] = {"Off", "Light", "Recomm.", "Ultra", "Cinematic", "Vivid", "Neon", "Dreamy", "Film"};
static Vis presetVis(int i) {
    Vis v;
    if (i == 1) { v.sharp = 15; v.vib = 10; }                                                        // Light
    if (i == 2) { v.sharp = 20; v.vib = 15; v.bloom = 30; v.thresh = 75; v.atmos = 15; v.trail = 40; } // Recommended (Better triggers stays opt-in: it changes creators' fade colours)
    if (i == 3) { v.sharp = 25; v.vib = 25; v.bloom = 50; v.thresh = 70; v.atmos = 25; v.trail = 70; v.expo = 1; v.roll = 30; }   // Ultra
    // Cinematic: a chosen combination, not everything at max (measured on real + dark neon frames, tools-fx-render.py).
    // Left out on purpose: star glints (gaudy on orb spam), ghost trail (smears), motion blur (2-tick double image;
    // optional), visible grain (video bitrate; dither stays), chromatic edge (cost the most spike-outline contrast:
    // 0.87 -> 0.93 without it). Rolloff 25, not 60: 60 bleached gradient text (saturation 0.59 -> 0.42).
    // 1.5x, not 2x: 2x cost ~1.8x more pixels again for little visible gain ("look good, not expensive").
    // No lens dirt: on dark screens it showed as murky smudge rings around white text in the And Ever recording.
    if (i == 4) { v.scale = 150; v.wsoft = 50; v.sharp = 15;   // clarity left out until seen on screen (suspected of crunchy textures 12-26)
                  v.vib = 15; v.bloom = 35; v.thresh = 72; v.atmos = 10; v.trail = 60;
                  v.halo = 45; v.rays = 10; v.flare = 8;   // no streak: smeared text sideways (render 12-26)
                  v.film = 30; v.roll = 25; v.beat = 60; v.vign = 20; }
    if (i == 5) { v.sharp = 25; v.vib = 40; v.bloom = 35; v.thresh = 72; v.halo = 20; v.roll = 40; v.trail = 50; }                     // Vivid
    if (i == 6) { v.sharp = 15; v.vib = 25; v.bloom = 60; v.thresh = 62; v.halo = 60; v.streak = 35; v.star = 15; v.roll = 40; v.beat = 70; v.vign = 15; v.trail = 70; }   // Neon (dark neon levels)
    if (i == 7) { v.sharp = 0; v.vib = 10; v.bloom = 55; v.thresh = 60; v.halo = 65; v.flare = 15; v.film = 20; v.roll = 25; v.vign = 15; v.atmos = 20; v.blur = 40; }   // Dreamy
    if (i == 8) { v.sharp = 10; v.vib = 5; v.bloom = 25; v.thresh = 75; v.halo = 25; v.film = 70; v.roll = 70; v.vign = 30; v.grain = 3; v.ca = 15; v.dirt = 5; }        // Film
    return v;
}
int workshopTrailBoost();   // used by the dynamic trail (below)

static Vis g_vis; static int g_visTick = 0; static bool g_visLoaded = false;
extern int g_optScale;   // FPS Optimizer autopilot
extern bool g_optActive; extern float g_fxBudget;   // autopilot is steering; 0..1 share of effects it allows
bool workshopBetterTriggers() { if (!g_visLoaded) { g_vis = loadVis(); g_visLoaded = true; } return g_vis.trig && !safeMode(); }
int workshopTrailBoost() { return (int)(g_vis.trail * (g_optActive ? g_fxBudget : 1.f)); }

// ---------- raw-GL pass helpers (every pass = one full-screen quad into our own framebuffer) ----------
// GL state goes through cocos' state cache (program, textures, blend, vertex attribs) so cocos never draws with a
// stale binding afterwards; framebuffer and viewport are saved on entry and put back on exit.
static constexpr float kHaloGain = 0.2f;   // calibrated by tools-fx-render.py (small-orb ring vs bright-level wash)
namespace gfx {
struct Tgt { GLuint fbo = 0, tex = 0; int w = 0, h = 0; bool flt = false; bool fresh = true; };
static bool s_floatOk = true;
static void unbindUnits() { for (int u = 1; u <= 10; u++) ccGLBindTexture2DN(u, 0); ccGLBindTexture2DN(0, 0); glActiveTexture(GL_TEXTURE0); }
static void freeT(Tgt& t) {
    unbindUnits();
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    if (t.tex) glDeleteTextures(1, &t.tex);
    t = Tgt{};
}
static bool ensureT(Tgt& t, int w, int h, bool flt, GLint keepFbo) {
    w = std::max(1, w); h = std::max(1, h);
    if (t.fbo && t.w == w && t.h == h && t.flt == flt) return true;
    freeT(t);
    bool f = flt && s_floatOk;
    glGenTextures(1, &t.tex); ccGLBindTexture2DN(0, t.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, f ? GL_RGBA16F : GL_RGBA, w, h, 0, GL_RGBA, f ? GL_FLOAT : GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &t.fbo); glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex, 0);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, keepFbo);
    if (st != GL_FRAMEBUFFER_COMPLETE) {
        if (f) { s_floatOk = false; log::warn("[gfx] float framebuffers unsupported (status {:#x}), using 8-bit", st); freeT(t); return ensureT(t, w, h, flt, keepFbo); }
        log::error("[gfx] framebuffer {}x{} incomplete ({:#x})", w, h, st); freeT(t); return false;
    }
    t.w = w; t.h = h; t.flt = flt; t.fresh = true;
    return true;
}
static void quad() {
    static const GLfloat P[] = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f};
    static const GLfloat T[] = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.f};
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    ccGLEnableVertexAttribs(kCCVertexAttribFlag_Position | kCCVertexAttribFlag_TexCoords);
    glVertexAttribPointer(kCCVertexAttrib_Position, 2, GL_FLOAT, GL_FALSE, 0, P);
    glVertexAttribPointer(kCCVertexAttrib_TexCoords, 2, GL_FLOAT, GL_FALSE, 0, T);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static void target(GLuint fbo, int w, int h) { glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, w, h); }
struct Prog {
    CCGLProgram* p = nullptr;
    void use() { p->use(); }
    void f(const char* n, float v) { p->setUniformLocationWith1f(p->getUniformLocationForName(n), v); }
    void f2(const char* n, float a, float b) { p->setUniformLocationWith2f(p->getUniformLocationForName(n), a, b); }
    void tex(const char* n, int unit, GLuint t) { p->setUniformLocationWith1i(p->getUniformLocationForName(n), unit); ccGLBindTexture2DN(unit, t); }
};
static CCGLProgram* build(const char* name, const char* body, bool out, const char* defs) {
    std::string fs = std::string(defs) + kCommon + (out ? kOutputOps : "") + body;
    auto g = new CCGLProgram();
    if (!g->initWithVertexShaderByteArray(kVsh, fs.c_str())) { log::error("postfx shader {} compile failed", name); g->release(); return nullptr; }
    g->addAttribute(kCCAttributeNamePosition, kCCVertexAttrib_Position);
    g->addAttribute(kCCAttributeNameTexCoord, kCCVertexAttrib_TexCoords);
    if (!g->link()) { log::error("postfx shader {} link failed", name); g->release(); return nullptr; }
    g->updateUniforms();
    return g;   // kept for the whole session
}
struct Progs { Prog pre, down, up, copy, box, out, comp, compFinal, lum; bool ok = false; };
static Progs* progs() {
    static Progs P; static bool tried = false;
    if (!tried) {
        tried = true;
        P.pre.p = build("prefilter", kFshPre, false, ""); P.down.p = build("down", kFshDown, false, ""); P.up.p = build("up", kFshUp, false, "");
        P.copy.p = build("copy", kFshCopy, false, ""); P.box.p = build("box", kFshBox, false, ""); P.out.p = build("output", kFshOut, true, "");
        P.comp.p = build("composite", kFshComp, false, ""); P.compFinal.p = build("composite-final", kFshComp, true, "#define FINAL\n");
        P.lum.p = build("lum", kFshLum, false, "");
        P.ok = P.lum.p && P.pre.p && P.down.p && P.up.p && P.copy.p && P.box.p && P.out.p && P.comp.p && P.compFinal.p;
        log::info("{}", P.ok ? "postfx shaders ready" : "postfx shaders FAILED: effects disabled (game draws normally)");
    }
    return P.ok ? &P : nullptr;
}
// procedural lens dirt: soft smudges, a few rings and fine specks (made once, deterministic)
static GLuint dirtTex() {
    static GLuint t = 0;
    if (t) return t;
    const int W = 320, H = 200;
    std::vector<float> a(W * H, 0.f);
    uint32_t s = 0x9E3779B9u;
    auto rnd = [&] { s = s * 1664525u + 1013904223u; return (s >> 8) / 16777216.f; };
    auto blob = [&](float cx, float cy, float rx, float ry, float in, bool ring) {
        int x0 = std::max(0, (int)(cx - rx - 2)), x1 = std::min(W - 1, (int)(cx + rx + 2)), y0 = std::max(0, (int)(cy - ry - 2)), y1 = std::min(H - 1, (int)(cy + ry + 2));
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
            float dx = (x - cx) / rx, dy = (y - cy) / ry, d = std::sqrt(dx * dx + dy * dy);
            float v = ring ? std::exp(-std::pow((d - .85f) / .12f, 2.f)) : std::pow(std::max(1.f - d * d, 0.f), 1.5f);
            a[y * W + x] += v * in;
        }
    };
    for (int i = 0; i < 55; i++) { float r = 4.f + rnd() * 26.f; blob(rnd() * W, rnd() * H, r, r * (.7f + rnd() * .6f), .12f + rnd() * .4f, rnd() < .18f); }
    for (int i = 0; i < 6; i++) { float r = 20.f + rnd() * 40.f; blob(rnd() * W, rnd() * H, r, r * .15f, .2f + rnd() * .2f, false); }   // wipe smears
    for (int i = 0; i < 380; i++) { float r = .6f + rnd() * 1.2f; blob(rnd() * W, rnd() * H, r, r, .3f + rnd() * .6f, false); }      // specks
    std::vector<uint8_t> px(W * H * 4);
    for (int i = 0; i < W * H; i++) { auto v = (uint8_t)std::lround(std::clamp(a[i], 0.f, 1.f) * 255.f); px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = v; px[i * 4 + 3] = 255; }
    glGenTextures(1, &t); ccGLBindTexture2DN(0, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    return t;
}
}   // namespace gfx

// recording hooks (recorder.cpp): while a recording runs, the pipeline always runs and hands each finished video
// frame over; motion blur becomes an exact average of the sub-frames of one video frame.
bool g_recOn = false; int g_recIdx = 0, g_recN = 1; float g_recDt = 1.f / 240.f; double g_recTime = 0;
void workshopRecCapture(GLuint fbo, int w, int h);
bool workshopRecApplyPreset(std::string const& name) {   // in memory only: the saved Graphics settings stay untouched
    std::string n = name; bool blurOn = false;
    if (auto p = n.find("+blur"); p != std::string::npos) { n = n.substr(0, p); blurOn = true; }
    for (int i = 0; i < kPresets; i++) if (n == kPresetNames[i] || (n == "Recommended" && i == 2)) {
        auto keep = g_vis; g_vis = presetVis(i); g_vis.trig = keep.trig; if (blurOn) g_vis.blur = 50; g_visLoaded = true; return true;
    }
    return false;
}
void workshopRecRestoreVis() { g_vis = loadVis(); g_visLoaded = true; }

class $modify(FxLayer, GJBaseGameLayer) {
    void visit() {
        auto pl = typeinfo_cast<PlayLayer*>(this);
        if (!g_recOn && g_visTick++ % 60 == 0) g_vis = loadVis();   // the recorder sets each preset itself
        bool cap = setting("white-cap"), spot = setting("spotlight");
        auto& V = g_vis;
        bool vis = V.scale != 100 || (g_optActive && g_optScale != 100) || V.sharp > 0 || V.vib > 0 || V.split || V.bloom > 0 || V.expo != 0 || V.atmos > 0
                || V.halo > 0 || V.streak > 0 || V.rays > 0 || V.ghost > 0 || V.vign > 0 || V.grain > 0 || V.ca > 0
                || V.blur > 0 || V.film > 0 || V.flare > 0 || V.dirt > 0 || V.star > 0 || V.bars > 0;
        bool on = pl && !safeMode() && (cap || spot || vis || g_recOn);
        float rdt = g_recOn ? g_recDt : CCDirector::get()->getDeltaTime();
        if (pl && !g_recOn) {                       // FPS every 5 s in levels, so the cost is measured, not claimed
            static float acc = 0; static int frames = 0;
            acc += rdt; frames++;
            if (acc >= 5.f) { log::info("[fps] {:.1f} avg over 5 s | postfx {} | scale {}%", frames / acc, on ? "on" : "off", g_optActive ? g_optScale : V.scale); acc = 0; frames = 0; }
        }
        if (!on) { GJBaseGameLayer::visit(); return; }
        auto P = gfx::progs();
        if (!P) { GJBaseGameLayer::visit(); return; }
        GLint oldFbo = 0, vp[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &oldFbo); glGetIntegerv(GL_VIEWPORT, vp);
        const int OW = vp[2], OH = vp[3];
        if (OW <= 0 || OH <= 0) { GJBaseGameLayer::visit(); return; }
        auto win = CCDirector::get()->getWinSize();
        static GLint maxTex = 0; if (!maxTex) glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);

        // 1. the level into a texture at the chosen resolution (Autopilot owns it while steering). Sized in real pixels
        //    relative to the output, so 100% = 1:1 and 400% = 4x4 supersampling.
        float sc = std::clamp(g_optActive && !g_recOn ? g_optScale : V.scale, 50, 400) / 100.f;
        sc = std::min({sc, (float)maxTex / OW, (float)maxTex / OH});
        float csf = CC_CONTENT_SCALE_FACTOR();
        CCSize want(std::floor(OW * sc) / csf, std::floor(OH * sc) / csf);
        static Ref<CCRenderTexture> rt; static CCSize rtSize; static PlayLayer* rtOwner = nullptr;
        if (!rt || rtOwner != pl || rtSize.width != want.width || rtSize.height != want.height) {
            rtOwner = pl; rtSize = want;
            rt = CCRenderTexture::create((int)want.width, (int)want.height, kCCTexture2DPixelFormat_RGBA8888);
            if (rt) log::info("[gfx] level texture {}x{} px for a {}x{} output ({:.2f}x)", rt->getSprite()->getTexture()->getPixelsWide(), rt->getSprite()->getTexture()->getPixelsHigh(), OW, OH, sc);
        }
        if (!rt) { GJBaseGameLayer::visit(); return; }
        auto stex = rt->getSprite()->getTexture();
        if (V.smooth || sc > 1.01f) stex->setAntiAliasTexParameters(); else stex->setAliasTexParameters();
        // the HUD (percentage, progress bar, pause button) is drawn AFTER the effects: no glow, flares or blur on it
        std::vector<CCNode*> hud;
        if (m_uiLayer && m_uiLayer->getParent() == this && m_uiLayer->isVisible()) hud.push_back(m_uiLayer);
        if (pl) for (CCNode* n : {(CCNode*)pl->m_progressBar, (CCNode*)pl->m_percentageLabel})
            if (n && n->getParent() == this && n->isVisible()) hud.push_back(n);
        for (auto n : hud) n->setVisible(false);
        rt->beginWithClear(0, 0, 0, 0);
        // begin() keeps 1 screen pixel = 1 texture pixel (cocos2d-x v2), so a smaller texture caught only a corner of the
        // screen (the old "zoom"). Map the whole screen (points) onto the texture instead.
        kmGLMatrixMode(KM_GL_PROJECTION); kmGLPushMatrix(); kmGLLoadIdentity();
        { kmMat4 o; kmMat4OrthographicProjection(&o, 0, win.width, 0, win.height, -1024, 1024); kmGLMultMatrix(&o); }
        kmGLMatrixMode(KM_GL_MODELVIEW); kmGLPushMatrix(); kmGLLoadIdentity();
        GJBaseGameLayer::visit();
        kmGLMatrixMode(KM_GL_PROJECTION); kmGLPopMatrix();
        kmGLMatrixMode(KM_GL_MODELVIEW); kmGLPopMatrix();
        rt->end();
        for (auto n : hud) n->setVisible(true);

        GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST); if (scissor) glDisable(GL_SCISSOR_TEST);
        ccGLBlendFunc(GL_ONE, GL_ZERO);
        GLuint sceneTex = stex->getName(); int SW = stex->getPixelsWide(), SH = stex->getPixelsHigh();
        static gfx::Tgt ds, mip[7], comp[2], accum, capT;
        // above 2x: 4x4 box down to the output size first (bilinear would skip pixels)
        if (sc > 2.05f && gfx::ensureT(ds, OW, OH, false, oldFbo)) {
            gfx::target(ds.fbo, OW, OH); P->box.use(); P->box.f2("u_d", 1.f / SW, 1.f / SH); P->box.tex("CC_Texture0", 0, sceneTex); gfx::quad();
            sceneTex = ds.tex; SW = OW; SH = OH;
        }
        float fx = g_optActive && !g_recOn ? g_fxBudget : 1.f;   // the autopilot fades effects out before it touches resolution
        // beat pulse: GD's own music meter (read only), fast attack, ~0.15 s release; never with White Cap / Safe Mode
        static float beatEnv = 0.f;
        {
            float tgt = 0.f;
            if (V.beat > 0 && !cap) if (auto fm = FMODAudioEngine::get(); fm && fm->m_metering) tgt = std::clamp((fm->m_pulse1 - .1f) / .5f, 0.f, 1.f);
            beatEnv = tgt > beatEnv ? tgt : beatEnv * std::exp(-rdt / .15f);
        }
        float pulse = 1.f + beatEnv * V.beat / 100.f * .15f * fx;
        // anti-flash brightness map, blended over ~0.25 s of game time (stable from frame to frame)
        static gfx::Tgt lumT;
        bool lumOk = gfx::ensureT(lumT, 64, 40, true, oldFbo);
        if (lumOk) {
            float w = lumT.fresh ? 1.f : 1.f - std::exp(-rdt / .25f);
            if (!lumT.flt || !gfx::s_floatOk) w = std::max(w, .06f);   // 8-bit history can't take tiny steps
            gfx::target(lumT.fbo, 64, 40); P->lum.use();
            P->lum.f("u_thresh", V.thresh / 100.f); P->lum.f2("u_cell", 1.f / 64.f, 1.f / 40.f); P->lum.tex("CC_Texture0", 0, sceneTex);
            glBlendColor(0.f, 0.f, 0.f, w); ccGLBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA); gfx::quad(); ccGLBlendFunc(GL_ONE, GL_ZERO);
            lumT.fresh = false;
        }
        // clarity: an unsmoothed 1/~17 scale luma map (each texel averages its cell, so it doesn't shimmer when scrolling)
        static gfx::Tgt clarT;
        bool clarOk = V.clar > 0 && gfx::ensureT(clarT, 128, 80, true, oldFbo);
        if (clarOk) {
            gfx::target(clarT.fbo, 128, 80); P->lum.use(); ccGLBlendFunc(GL_ONE, GL_ZERO);
            P->lum.f("u_thresh", V.thresh / 100.f); P->lum.f2("u_cell", 1.f / 128.f, 1.f / 80.f); P->lum.tex("CC_Texture0", 0, sceneTex); gfx::quad();
        }
        // edge depth blur: the plain scene at 1/2 -> 1/4 -> 1/8 (two blur layers for the composite)
        static gfx::Tgt sb[4];
        bool lightOn = (V.bloom + V.halo + V.streak + V.rays + V.flare + V.star + V.film + V.dirt) > 0;
        bool dofOk = V.dof > 0 || V.wsoft > 0 || lightOn;   // the 1/4 layer also tells the light add which AREAS are already bright   // white soften borrows the 1/4 layer for its border fade
        for (int i = 1; i <= 3 && dofOk; i++) dofOk = gfx::ensureT(sb[i], std::max(1, OW >> i), std::max(1, OH >> i), false, oldFbo);
        if (dofOk) {
            P->down.use(); ccGLBlendFunc(GL_ONE, GL_ZERO);
            for (int i = 1; i <= 3; i++) {
                gfx::target(sb[i].fbo, sb[i].w, sb[i].h);
                P->down.f2("u_d", .5f / sb[i].w, .5f / sb[i].h); P->down.tex("CC_Texture0", 0, i == 1 ? sceneTex : sb[i - 1].tex); gfx::quad();
            }
        }
        // white soften: share of near-white pixels per ~17 px cell (unsmoothed, so it follows the camera)
        static gfx::Tgt whiteT;
        bool whiteOk = V.wsoft > 0 && dofOk && gfx::ensureT(whiteT, 128, 80, true, oldFbo);
        if (whiteOk) {
            gfx::target(whiteT.fbo, 128, 80); P->lum.use(); ccGLBlendFunc(GL_ONE, GL_ZERO);
            P->lum.f("u_whiteMode", 1.f); P->lum.f("u_thresh", V.thresh / 100.f); P->lum.f2("u_cell", 1.f / 128.f, 1.f / 80.f); P->lum.tex("CC_Texture0", 0, sceneTex); gfx::quad();
            P->lum.f("u_whiteMode", 0.f);
        }
        // 2. bloom chain: prefilter (threshold first) -> 1/2 .. 1/64 -> back up to 1/4, each level added on
        bool chain = (V.halo + V.flare + V.dirt + V.star + V.film + V.streak) > 0 && fx > 0.f;
        if (chain) {
            bool ok = true;
            for (int i = 1; i <= 6 && ok; i++) ok = gfx::ensureT(mip[i], OW >> i, OH >> i, true, oldFbo);
            if (!ok) chain = false;
        }
        if (chain) {
            gfx::target(mip[1].fbo, mip[1].w, mip[1].h); P->pre.use();
            P->pre.f2("u_d", .5f / mip[1].w, .5f / mip[1].h); P->pre.f("u_thresh", V.thresh / 100.f); P->pre.f("u_focus", (float)V.focus);
            P->pre.tex("CC_Texture0", 0, sceneTex); P->pre.tex("u_lumTex", 1, lumT.tex);
            P->pre.tex("u_whiteTex", 2, whiteT.tex); P->pre.f("u_wsoft", whiteOk ? V.wsoft / 100.f : 0.f); gfx::quad();
            P->down.use();
            for (int i = 2; i <= 6; i++) {
                gfx::target(mip[i].fbo, mip[i].w, mip[i].h);
                P->down.f2("u_d", .5f / mip[i].w, .5f / mip[i].h); P->down.tex("CC_Texture0", 0, mip[i - 1].tex); gfx::quad();
            }
            P->up.use(); ccGLBlendFunc(GL_ONE, GL_ONE);
            for (int i = 5; i >= 2; i--) {
                gfx::target(mip[i].fbo, mip[i].w, mip[i].h);
                P->up.f2("u_d", 1.f / mip[i + 1].w, 1.f / mip[i + 1].h); P->up.f("u_w", 1.f); P->up.tex("CC_Texture0", 0, mip[i + 1].tex); gfx::quad();
            }
            ccGLBlendFunc(GL_ONE, GL_ZERO);
        }
        // 3. composite. Straight to the screen unless something needs the frame afterwards (blur, ghost, recording).
        bool blur = V.blur > 0 && !g_recOn ? true : (g_recOn && g_recN > 1);
        bool ghost = V.ghost > 0 && fx > 0.f;
        bool direct = !blur && !ghost && !g_recOn;
        static int cur = 0;
        if (!direct) { cur ^= 1; if (!gfx::ensureT(comp[0], OW, OH, false, oldFbo) || !gfx::ensureT(comp[1], OW, OH, false, oldFbo)) direct = true; }
        gfx::Prog& C = direct ? P->compFinal : P->comp;
        if (direct) { glBindFramebuffer(GL_FRAMEBUFFER, oldFbo); glViewport(vp[0], vp[1], vp[2], vp[3]); }
        else gfx::target(comp[cur].fbo, OW, OH);
        C.use();
        auto frame = CCSize((float)OW, (float)OH);
        float px = frame.width / win.width;
        CCPoint sc0 = CCPoint(win.width / 2, win.height / 2), pc = sc0;
        if (pl->m_player1 && pl->m_player1->getParent()) {
            pc = pl->m_player1->getParent()->convertToWorldSpace(pl->m_player1->getPosition());
            sc0 = pc; float ahead = Mod::get()->getSettingValue<int64_t>("spot-ahead") / 100.f * win.width * .5f;
            sc0.x += pl->m_player1->m_isGoingLeft ? -ahead : ahead;
        }
        C.tex("CC_Texture0", 0, sceneTex);
        C.tex("u_haloTex", 1, chain ? mip[2].tex : sceneTex); C.tex("u_flareTex", 2, chain ? mip[3].tex : sceneTex);
        C.tex("u_brightTex", 3, chain ? mip[1].tex : sceneTex); C.tex("u_dirtTex", 4, gfx::dirtTex());
        bool ghostOk = ghost && !comp[cur ^ 1].fresh;
        C.tex("u_histTex", 5, comp[cur ^ 1].tex ? comp[cur ^ 1].tex : sceneTex); C.tex("u_lumTex", 6, lumT.tex); C.tex("u_clarTex", 7, clarT.tex); C.f("u_clar", clarOk ? V.clar / 100.f : 0.f);
        C.tex("u_dofA", 8, sb[2].tex); C.tex("u_dofB", 9, sb[3].tex); C.f("u_dof", dofOk ? V.dof / 100.f : 0.f); C.f("u_areaOn", dofOk ? 1.f : 0.f);
        C.tex("u_whiteTex", 10, whiteT.tex); C.f2("u_whiteT", 1.f / 128.f, 1.f / 80.f); C.f("u_wsoft", whiteOk ? V.wsoft / 100.f : 0.f); C.f("u_dofBand", V.dofBand / 100.f); C.f("u_dofMode", (float)V.dofMode); C.f("u_dofX", V.dofX / 100.f);
        C.f2("u_dofTA", 1.f / std::max(1, sb[2].w), 1.f / std::max(1, sb[2].h)); C.f2("u_dofTB", 1.f / std::max(1, sb[3].w), 1.f / std::max(1, sb[3].h));
        C.f("u_tone", V.tone / 100.f); C.f("u_pop", V.pop / 100.f); C.f("u_popHue", kPopHue[std::clamp(V.popHue, 0, 7)]);
        C.f("u_chain", chain ? 1.f : 0.f);
        C.f2("u_texel", 1.f / SW, 1.f / SH); C.f2("u_btexel", chain ? 1.f / mip[1].w : 0.f, chain ? 1.f / mip[1].h : 0.f); C.f("u_aspect", (float)OW / OH);
        C.f("u_cap", cap ? Mod::get()->getSettingValue<int64_t>("white-cap-level") / 100.f : 1.f);
        C.f("u_spotOn", spot ? 1.f : 0.f); C.f2("u_spot", sc0.x * px, sc0.y * px);
        C.f("u_radius", Mod::get()->getSettingValue<int64_t>("spot-radius") / 100.f * frame.height * .5f);
        C.f("u_dark", Mod::get()->getSettingValue<int64_t>("spot-dark") / 100.f);
        float autoSharp = g_optScale < 100 && g_optActive ? (1.f - g_optScale / 100.f) * 1.2f : 0.f;   // FSR-style at low resolution
        C.f("u_sharp", std::max(V.sharp / 100.f, autoSharp)); C.f("u_vib", V.vib / 100.f);
        C.f("u_bloom", V.bloom / 100.f * fx); C.f("u_thresh", V.thresh / 100.f); C.f("u_focus", (float)V.focus);
        C.f("u_bloomR", 6.f * SW / OW);   // 6 output pixels at any resolution
        C.f("u_expo", std::exp2(V.expo / 10.f)); C.f("u_atmos", V.atmos / 100.f * fx);
        C.f("u_halo", V.halo / 100.f * fx); C.f("u_streak", V.streak / 100.f * fx); C.f("u_rays", V.rays / 100.f * fx);
        C.f2("u_rayC", pc.x / win.width, pc.y / win.height);
        // ghost decay is per second of game time, so the trail is the same length at 60 and at 900 fps
        C.f("u_ghost", ghostOk ? std::pow(V.ghost / 100.f * .9f, std::max(rdt, 1e-4f) * 60.f) : 0.f);
        C.f("u_flare", V.flare / 100.f * fx); C.f("u_dirt", V.dirt / 100.f * fx); C.f("u_star", V.star / 100.f * fx);
        C.f("u_film", V.film / 100.f * fx); C.f("u_roll", V.roll / 100.f); C.f("u_pulse", pulse); C.f("u_hk", kHaloGain);
        static double tAcc = 0; tAcc = g_recOn ? g_recTime : std::fmod(tAcc + rdt, 1000.0);
        auto outUniforms = [&](gfx::Prog& O) {
            O.f("u_vign", V.vign / 100.f); O.f("u_grain", V.grain / 100.f); O.f("u_dither", V.dither ? 1.f : 0.f);
            O.f("u_time", (float)tAcc); O.f("u_bars", V.bars / 100.f * .5f);
            O.f("u_split", V.split && !g_recOn ? vp[0] + OW * V.splitPos / 100.f : -1.f);
            O.f("u_ca", V.ca / 100.f * (1.f + (pulse - 1.f) * 4.f));
        };
        if (direct) outUniforms(C);
        gfx::quad();
        if (!direct) {
            comp[cur].fresh = false;
            GLuint src = comp[cur].tex;
            // 4. motion blur: live = blend each frame into a float history (fast frames blend more); recording = exact
            //    average of the sub-frames that make one video frame (shutter)
            if (blur && gfx::ensureT(accum, OW, OH, true, oldFbo)) {
                float w = g_recOn ? 1.f / (g_recIdx + 1) : 1.f - std::exp(-rdt / std::max(1e-4f, V.blur / 100.f * (1.f / 60.f) * .5f));
                if (accum.fresh) w = 1.f;
                gfx::target(accum.fbo, OW, OH); P->copy.use(); P->copy.tex("CC_Texture0", 0, src);
                glBlendColor(0.f, 0.f, 0.f, w); ccGLBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA); gfx::quad(); ccGLBlendFunc(GL_ONE, GL_ZERO);
                accum.fresh = false; src = accum.tex;
            }
            // 5. lens/output stage -> screen (and the recorder, once per finished video frame)
            bool capFrame = g_recOn && g_recIdx == g_recN - 1 && gfx::ensureT(capT, OW & ~1, OH & ~1, false, oldFbo);
            auto runOut = [&](GLuint fbo, int x, int y, int w, int h) {
                glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(x, y, w, h);
                P->out.use(); outUniforms(P->out); P->out.tex("CC_Texture0", 0, src); P->out.tex("u_plainTex", 1, sceneTex); gfx::quad();
            };
            if (capFrame) { runOut(capT.fbo, 0, 0, capT.w, capT.h); workshopRecCapture(capT.fbo, capT.w, capT.h); }
            runOut(oldFbo, vp[0], vp[1], vp[2], vp[3]);
        }
        // restore what cocos expects
        glBindFramebuffer(GL_FRAMEBUFFER, oldFbo); glViewport(vp[0], vp[1], vp[2], vp[3]);
        if (scissor) glEnable(GL_SCISSOR_TEST);
        ccGLBlendFunc(CC_BLEND_SRC, CC_BLEND_DST);
        gfx::unbindUnits();
        // HUD on top, crisp
        if (!hud.empty()) { kmGLPushMatrix(); this->transform(); for (auto n : hud) n->visit(); kmGLPopMatrix(); }
    }
};

// ---------- Graphics popup (Workshop "Visuals") ----------
class VisualsPopup : public WPopup {
    Vis m_v; int m_page = 0;
    static constexpr int kPages = 10;
    void change() { saveVis(m_v); g_vis = m_v; g_visLoaded = true; rebuild(); }
    void row(float y, const char* name, std::string val, SEL_MenuHandler down, SEL_MenuHandler up, const char* infoText) {
        text(name, {30.f, y}, .4f, "bigFont.fnt", 0.f);
        info(name, infoText, {200.f, y});
        btn("-", {245.f, y}, down, .6f); text(val, {295.f, y}, .4f); btn("+", {345.f, y}, up, .6f);
    }
    void rebuild() {
        clear();
        const float W = m_size.width, top = m_size.height - 48.f;
        int cur = -1;   // highlight the preset your settings match right now (was hard-wired to Cinematic)
        for (int i = 0; i < kPresets && cur < 0; i++) {
            Vis pv = presetVis(i); bool same = true;
#define X(f, d) if (#f != std::string_view("splitPos") && pv.f != m_v.f) same = false;
            VIS_FIELDS
#undef X
            if (same) cur = i;
        }
        for (int i = 0; i < kPresets; i++) {                      // two rows: 5 + 4
            int r = i < 5 ? 0 : 1, k = r ? i - 5 : i, n = r ? 4 : 5;
            btn(kPresetNames[i], {W / 2 - (n - 1) * 36.f + k * 72.f, top - r * 22.f}, menu_selector(VisualsPopup::onPreset), .38f, i, i == cur);
        }
        info("Presets", "<cy>Off</c>: no effects.\n<cy>Light</c>: 15% CAS sharpen + a little vibrance (almost free).\n<cg>Recommended</c>: light sharpen, soft glow on bright pixels, mild atmosphere, dynamic trail.\n<cy>Ultra</c>: all of that stronger.\n<cg>Cinematic</c>: a chosen mix: wide halo, a little lens flare, film look, highlight rolloff, beat pulse, vignette. 1.5x supersampling. Leaves out lens dirt, star glints, ghost trail, motion blur and grain on purpose.\n<cy>Vivid</c>: punchy colour, light glow. <cy>Neon</c>: strong glow, streaks and stars for dark neon levels. <cy>Dreamy</c>: soft haze + light motion blur. <cy>Film</c>: film colour, grain, halation, vignette.\nThese values are starting points, not tuned on your screen: after a preset, change anything below to taste.", {W - 16.f, top});
        float y0 = top - 52.f, dy = 34.f;
        if (m_page == 0) {
            row(y0, "Resolution", fmt::format("{:.2g}x", m_v.scale / 100.f), menu_selector(VisualsPopup::onScDown), menu_selector(VisualsPopup::onScUp),
                "<cy>0.8x-0.9x</c>: drawn at lower resolution and stretched = more FPS, softer.\n<cg>Above 1x (max 4x)</c>: supersampling = drawn bigger and filtered down, smoother edges. The GPU work grows with the square: 2x = 4x the pixels, 4x = 16x (for recording demons, not for playing at high FPS).\nIf the FPS Optimizer Autopilot is on, it controls this instead.");
            row(y0 - dy, "Sharpen (CAS)", fmt::format("{}%", m_v.sharp), menu_selector(VisualsPopup::onShDown), menu_selector(VisualsPopup::onShUp),
                "Contrast-adaptive sharpening: crisper edges and less blur, but it sharpens flat areas more than edges that are already sharp, so it doesn't look over-processed. 10-25% is a light pass.");
            row(y0 - 2 * dy, "Glow", fmt::format("{}%", m_v.bloom), menu_selector(VisualsPopup::onBlDown), menu_selector(VisualsPopup::onBlUp),
                "Bloom: the brightest pixels (orbs, pads, glow, the icon) bleed light around them.");
            row(y0 - 3 * dy, "Glow threshold", fmt::format("{}%", m_v.thresh), menu_selector(VisualsPopup::onThDown), menu_selector(VisualsPopup::onThUp),
                "How bright a pixel must be to glow. Higher = only the very brightest things glow.");
        } else if (m_page == 1) {
            row(y0, "Exposure", fmt::format("{:+.1f}", m_v.expo / 10.f), menu_selector(VisualsPopup::onExDown), menu_selector(VisualsPopup::onExUp),
                "Brightens or darkens the whole picture, in stops (+1 = twice as bright).");
            row(y0 - dy, "Vibrance", fmt::format("{}%", m_v.vib), menu_selector(VisualsPopup::onViDown), menu_selector(VisualsPopup::onViUp),
                "Makes dull colours more colourful while leaving already-strong colours alone.");
            row(y0 - 2 * dy, "Atmosphere", fmt::format("{}%", m_v.atmos), menu_selector(VisualsPopup::onAtDown), menu_selector(VisualsPopup::onAtUp),
                "Tints the whole frame toward the level's own average colour right now, so each section gets a mood that follows its colours.");
            row(y0 - 3 * dy, "Dynamic trail", fmt::format("{}%", m_v.trail), menu_selector(VisualsPopup::onTrDown), menu_selector(VisualsPopup::onTrUp),
                "Your trail gets longer, wider and glows more the faster you move.");
        } else if (m_page == 6) {
            row(y0, "Motion blur", fmt::format("{}%", m_v.blur), menu_selector(VisualsPopup::onMbDown), menu_selector(VisualsPopup::onMbUp),
                "Shutter blur. Live it blends frames, so it only shows at high FPS (at 60 FPS there is nothing between frames to blend). In recordings: up to 50% = 2 game ticks per video frame, above = 4. Fast spikes smear: optional, not in Cinematic.");
            row(y0 - dy, "Film look", fmt::format("{}%", m_v.film), menu_selector(VisualsPopup::onFiDown), menu_selector(VisualsPopup::onFiUp),
                "Gentle contrast curve, cool shadows / warm highlights, and halation (the warm red glow film shows around bright lights). Changes the creator's colours a little.");
            row(y0 - 2 * dy, "Highlight rolloff", fmt::format("{}%", m_v.roll), menu_selector(VisualsPopup::onRoDown), menu_selector(VisualsPopup::onRoUp),
                "Glow is always added into each pixel's remaining headroom, so it eases toward white instead of clipping flat. This value lets the overflow spill into the other colours, so very hot cores turn white like a camera (neon look).");
            row(y0 - 3 * dy, "Beat pulse", fmt::format("{}%", m_v.beat), menu_selector(VisualsPopup::onBpDown), menu_selector(VisualsPopup::onBpUp),
                "Glow swells with the music (GD's own music meter, read only). 100% = at most +15% glow. Off automatically with White Cap or Safe Mode.");
        } else if (m_page == 8) {
            row(y0, "Clarity", fmt::format("{}%", m_v.clar), menu_selector(VisualsPopup::onClDown), menu_selector(VisualsPopup::onClUp),
                "Local contrast on midtones: brings out surface texture (bark, rock, block bevels) without glow halos round bright things, and leaves whites/blacks and hues alone. Nearly free.");
            row(y0 - dy, "Split tone", fmt::format("{}%", m_v.tone), menu_selector(VisualsPopup::onToDown), menu_selector(VisualsPopup::onToUp),
                "Colours shadows and highlights separately like a film colourist: cool shadows, warm highlights. Brightness is kept and near-white pixels stay white, so text and white blocks stay clean.");
            row(y0 - 2 * dy, "Hue pop", fmt::format("{}%", m_v.pop), menu_selector(VisualsPopup::onPoDown), menu_selector(VisualsPopup::onPoUp),
                "More saturation for ONE colour family (pick it below), e.g. neon pinks or golds. Greys and whites are left alone.");
            row(y0 - 3 * dy, "Pop colour", kPopName[std::clamp(m_v.popHue, 0, 7)], menu_selector(VisualsPopup::onPhDown), menu_selector(VisualsPopup::onPhUp),
                "Which colour family Hue pop boosts.");
        } else if (m_page == 9) {
            row(y0, "Focus blur", fmt::format("{}%", m_v.dof), menu_selector(VisualsPopup::onDfDown), menu_selector(VisualsPopup::onDfUp),
                "Depth of field: one area stays at full detail and the rest fades through two layers of blur (camera look). Shape below: Lens = an oval around the player, slightly left of centre; Bands = top and bottom. Gameplay near the edges gets softer too. Off by default.");
            row(y0 - 3 * dy, "Focus shape", m_v.dofMode ? "Lens" : "Bands", menu_selector(VisualsPopup::onDmTog), menu_selector(VisualsPopup::onDmTog),
                "Lens: full detail in an oval around the player (42% across, where GD keeps the icon), softer toward every edge. Bands: sharp middle strip, soft top and bottom. 'Sharp band' sets how big the sharp area is.");
            row(y0 - dy, "Sharp band", fmt::format("{}%", m_v.dofBand), menu_selector(VisualsPopup::onDbDown), menu_selector(VisualsPopup::onDbUp),
                "How much of the screen height stays fully sharp in the middle (the blur ramps up outside it).");
            row(y0 - 2 * dy, "White soften", fmt::format("{}%", m_v.wsoft), menu_selector(VisualsPopup::onWsDown), menu_selector(VisualsPopup::onWsUp),
                "Where a lot of white sits together (big white blocks, white screens), it gets a little less bright and its edges fade softly. Small white things (text, orb cores, outlines) are left alone.");
        } else if (m_page == 7) {
            row(y0, "Lens flare", fmt::format("{}%", m_v.flare), menu_selector(VisualsPopup::onLfDown), menu_selector(VisualsPopup::onLfUp),
                "Faint coloured reflections of bright spots, mirrored through the screen centre, plus a halo ring. The HUD is drawn after effects, so the % text never makes flares.");
            row(y0 - dy, "Lens dirt", fmt::format("{}%", m_v.dirt), menu_selector(VisualsPopup::onLdDown), menu_selector(VisualsPopup::onLdUp),
                "Smudges on the 'lens' that only appear where bright light falls on them. Too much looks like a dirty screen.");
            row(y0 - 2 * dy, "Star glints", fmt::format("{}%", m_v.star), menu_selector(VisualsPopup::onSgDown), menu_selector(VisualsPopup::onSgUp),
                "6-ray stars, only from SMALL, nearly WHITE hot spots (a yellow orb is not white; a big bright area is not small), capped. Gaudy on orb spam, so not in Cinematic.");
            row(y0 - 3 * dy, "Letterbox", fmt::format("{}%", m_v.bars), menu_selector(VisualsPopup::onLbDown), menu_selector(VisualsPopup::onLbUp),
                "Black cinema bars, % of the screen height covered in total. Hides the top and bottom of the level, so it's off everywhere by default.");
        } else if (m_page == 4) {
            row(y0, "Wide halo", fmt::format("{}%", m_v.halo), menu_selector(VisualsPopup::onHaDown), menu_selector(VisualsPopup::onHaUp),
                "Second, much wider bloom: bright things cast a soft haze across the dark background, on top of the tight Glow.");
            row(y0 - dy, "Lens streaks", fmt::format("{}%", m_v.streak), menu_selector(VisualsPopup::onStDown), menu_selector(VisualsPopup::onStUp),
                "Anamorphic lens flare: only the very brightest pixels get a thin horizontal light streak, like a cinema lens.");
            row(y0 - 2 * dy, "God rays", fmt::format("{}%", m_v.rays), menu_selector(VisualsPopup::onRaDown), menu_selector(VisualsPopup::onRaUp),
                "Light shafts: bright pixels are blurred outward from your icon, so flashes and portals throw rays.");
            row(y0 - 3 * dy, "Ghost trail", fmt::format("{}%", m_v.ghost), menu_selector(VisualsPopup::onGhDown), menu_selector(VisualsPopup::onGhUp),
                "Bright moving things leave a short fading copy of themselves (motion trail). Same length at any FPS. Costs one extra full-screen pass.");
        } else if (m_page == 5) {
            row(y0, "Vignette", fmt::format("{}%", m_v.vign), menu_selector(VisualsPopup::onVgDown), menu_selector(VisualsPopup::onVgUp),
                "Darkens the screen edges smoothly so the eye goes to the middle.");
            row(y0 - dy, "Film grain", fmt::format("{}%", m_v.grain), menu_selector(VisualsPopup::onGrDown), menu_selector(VisualsPopup::onGrUp),
                "Very fine moving noise (1-2% is plenty). Helps video encoders keep dark neon scenes from turning blocky.");
            row(y0 - 2 * dy, "Chromatic edge", fmt::format("{}%", m_v.ca), menu_selector(VisualsPopup::onCaDown), menu_selector(VisualsPopup::onCaUp),
                "Red and blue split slightly apart toward the screen corners, like a real lens. Nothing changes in the middle.");
            text("Dithering", {30.f, y0 - 3 * dy}, .4f, "bigFont.fnt", 0.f);
            info("Dithering", "Adds an invisible 1/255 noise pattern that removes colour banding in dark gradients (also after YouTube compression). On by default whenever effects are active.", {200.f, y0 - 3 * dy});
            btn(m_v.dither ? "ON" : "OFF", {295.f, y0 - 3 * dy}, menu_selector(VisualsPopup::onDither), .55f, 0, m_v.dither);
        } else if (m_page == 3) {
            const char* fn[] = {"Even", "Highlights", "Centre"};
            text("Glow focus", {30.f, y0}, .4f, "bigFont.fnt", 0.f);
            info("Glow focus", "<cy>Even</c>: everything above the threshold glows.\n<cg>Highlights</c> (default): only things brighter than the rest of the screen glow (orbs, pads, the icon, light edges), so big bright areas stay calm.\n<cy>Centre</c>: glow is strongest in the middle and fades toward the screen edges.", {200.f, y0});
            btn(fn[std::clamp(m_v.focus, 0, 2)], {295.f, y0}, menu_selector(VisualsPopup::onFocus), .5f);
            text("Anti-flash is always on: when a big part of the screen is bright, glow", {W / 2, y0 - dy - 4.f}, .5f, "chatFont.fnt");
            text("drops to a quarter and only the very brightest pixels still glow.", {W / 2, y0 - dy - 20.f}, .5f, "chatFont.fnt");
        } else {
            text("Smooth upscale", {30.f, y0}, .4f, "bigFont.fnt", 0.f);
            info("Smooth upscale", "<cg>ON</c>: linear filtering when the picture is scaled (smooth).\n<cy>OFF</c>: nearest pixel (sharp, blocky at low resolution).", {200.f, y0});
            btn(m_v.smooth ? "ON" : "OFF", {295.f, y0}, menu_selector(VisualsPopup::onSmooth), .55f, 0, m_v.smooth);
            text("A/B split", {30.f, y0 - dy}, .4f, "bigFont.fnt", 0.f);
            info("A/B split", "Shows effects only LEFT of a line, so you can compare with and without while playing.", {200.f, y0 - dy});
            btn(m_v.split ? "ON" : "OFF", {245.f, y0 - dy}, menu_selector(VisualsPopup::onSplit), .5f, 0, m_v.split);
            if (m_v.split) row(y0 - 2 * dy, "Split position", fmt::format("{}%", m_v.splitPos), menu_selector(VisualsPopup::onSpDown), menu_selector(VisualsPopup::onSpUp), "Where the comparison line sits, from the left edge of the screen.");
            text("Better triggers", {30.f, y0 - 3 * dy + 0.f}, .4f, "bigFont.fnt", 0.f);
            info("Better triggers", "Purely visual, never gameplay:\n<cy>Color + Pulse triggers</c> blend through vivid in-between colours with a soft ease (plain RGB fades go grey or dark halfway, e.g. yellow to blue passes pure grey). Same start, end and timing.\n<cy>Lens Circle</c>: a slightly soft edge instead of a jagged ring.\nAnything it isn't sure about is left exactly as GD draws it.\n<cr>Opt-in</c>: it changes the in-between colours creators chose, so it is not part of any preset.", {200.f, y0 - 3 * dy});
            btn(m_v.trig ? "ON" : "OFF", {295.f, y0 - 3 * dy}, menu_selector(VisualsPopup::onTrig), .55f, 0, m_v.trig);
            text("White Cap + Spotlight are in the mod settings.", {W / 2, y0 - 3 * dy - 26.f}, .5f, "chatFont.fnt");
        }
        btn("<", {W / 2 - 60.f, 24.f}, menu_selector(VisualsPopup::onPrev), .5f);
        text(fmt::format("page {}/{}", m_page + 1, kPages), {W / 2, 24.f}, .35f);
        btn(">", {W / 2 + 60.f, 24.f}, menu_selector(VisualsPopup::onNext), .5f);
    }
    // 0.8x .. 4x: 10% steps below 1x, 25% up to 2x, 50% above
    static int stepScale(int s, int dir) {
        if (dir > 0) return std::min(400, s < 100 ? s + 10 : s < 200 ? s + 25 : s + 50);
        return std::max(80, s <= 100 ? s - 10 : s <= 200 ? s - 25 : s - 50);
    }
    void onPreset(CCObject* s) { auto split = m_v.split; auto pos = m_v.splitPos; m_v = presetVis(s->getTag()); m_v.split = split; m_v.splitPos = pos; change(); }
    void onScDown(CCObject*) { m_v.scale = stepScale(m_v.scale, -1); change(); }
    void onScUp(CCObject*) { m_v.scale = stepScale(m_v.scale, 1); change(); }
    void onShDown(CCObject*) { m_v.sharp = std::max(0, m_v.sharp - 5); change(); }
    void onShUp(CCObject*) { m_v.sharp = std::min(100, m_v.sharp + 5); change(); }
    void onBlDown(CCObject*) { m_v.bloom = std::max(0, m_v.bloom - 10); change(); }
    void onBlUp(CCObject*) { m_v.bloom = std::min(100, m_v.bloom + 10); change(); }
    void onThDown(CCObject*) { m_v.thresh = std::max(30, m_v.thresh - 5); change(); }
    void onThUp(CCObject*) { m_v.thresh = std::min(95, m_v.thresh + 5); change(); }
    void onExDown(CCObject*) { m_v.expo = std::max(-10, m_v.expo - 1); change(); }
    void onExUp(CCObject*) { m_v.expo = std::min(10, m_v.expo + 1); change(); }
    void onViDown(CCObject*) { m_v.vib = std::max(0, m_v.vib - 5); change(); }
    void onViUp(CCObject*) { m_v.vib = std::min(100, m_v.vib + 5); change(); }
    void onAtDown(CCObject*) { m_v.atmos = std::max(0, m_v.atmos - 5); change(); }
    void onAtUp(CCObject*) { m_v.atmos = std::min(100, m_v.atmos + 5); change(); }
    void onTrDown(CCObject*) { m_v.trail = std::max(0, m_v.trail - 10); change(); }
    void onTrUp(CCObject*) { m_v.trail = std::min(100, m_v.trail + 10); change(); }
    void onSmooth(CCObject*) { m_v.smooth = !m_v.smooth; change(); }
    void onHaDown(CCObject*) { m_v.halo = std::max(0, m_v.halo - 10); change(); }
    void onHaUp(CCObject*) { m_v.halo = std::min(100, m_v.halo + 10); change(); }
    void onStDown(CCObject*) { m_v.streak = std::max(0, m_v.streak - 10); change(); }
    void onStUp(CCObject*) { m_v.streak = std::min(100, m_v.streak + 10); change(); }
    void onRaDown(CCObject*) { m_v.rays = std::max(0, m_v.rays - 5); change(); }
    void onRaUp(CCObject*) { m_v.rays = std::min(100, m_v.rays + 5); change(); }
    void onGhDown(CCObject*) { m_v.ghost = std::max(0, m_v.ghost - 5); change(); }
    void onGhUp(CCObject*) { m_v.ghost = std::min(90, m_v.ghost + 5); change(); }
    void onVgDown(CCObject*) { m_v.vign = std::max(0, m_v.vign - 5); change(); }
    void onVgUp(CCObject*) { m_v.vign = std::min(80, m_v.vign + 5); change(); }
    void onGrDown(CCObject*) { m_v.grain = std::max(0, m_v.grain - 1); change(); }
    void onGrUp(CCObject*) { m_v.grain = std::min(10, m_v.grain + 1); change(); }
    void onCaDown(CCObject*) { m_v.ca = std::max(0, m_v.ca - 10); change(); }
    void onCaUp(CCObject*) { m_v.ca = std::min(100, m_v.ca + 10); change(); }
    void onDither(CCObject*) { m_v.dither = !m_v.dither; change(); }
    void onMbDown(CCObject*) { m_v.blur = std::max(0, m_v.blur - 10); change(); }
    void onMbUp(CCObject*) { m_v.blur = std::min(100, m_v.blur + 10); change(); }
    void onFiDown(CCObject*) { m_v.film = std::max(0, m_v.film - 10); change(); }
    void onFiUp(CCObject*) { m_v.film = std::min(100, m_v.film + 10); change(); }
    void onRoDown(CCObject*) { m_v.roll = std::max(0, m_v.roll - 10); change(); }
    void onRoUp(CCObject*) { m_v.roll = std::min(100, m_v.roll + 10); change(); }
    void onBpDown(CCObject*) { m_v.beat = std::max(0, m_v.beat - 10); change(); }
    void onBpUp(CCObject*) { m_v.beat = std::min(100, m_v.beat + 10); change(); }
    void onLfDown(CCObject*) { m_v.flare = std::max(0, m_v.flare - 4); change(); }
    void onLfUp(CCObject*) { m_v.flare = std::min(100, m_v.flare + 4); change(); }
    void onLdDown(CCObject*) { m_v.dirt = std::max(0, m_v.dirt - 4); change(); }
    void onLdUp(CCObject*) { m_v.dirt = std::min(100, m_v.dirt + 4); change(); }
    void onSgDown(CCObject*) { m_v.star = std::max(0, m_v.star - 5); change(); }
    void onSgUp(CCObject*) { m_v.star = std::min(100, m_v.star + 5); change(); }
    void onLbDown(CCObject*) { m_v.bars = std::max(0, m_v.bars - 4); change(); }
    void onLbUp(CCObject*) { m_v.bars = std::min(40, m_v.bars + 4); change(); }
    void onClDown(CCObject*) { m_v.clar = std::max(0, m_v.clar - 10); change(); }
    void onClUp(CCObject*) { m_v.clar = std::min(100, m_v.clar + 10); change(); }
    void onToDown(CCObject*) { m_v.tone = std::max(0, m_v.tone - 10); change(); }
    void onToUp(CCObject*) { m_v.tone = std::min(100, m_v.tone + 10); change(); }
    void onPoDown(CCObject*) { m_v.pop = std::max(0, m_v.pop - 10); change(); }
    void onPoUp(CCObject*) { m_v.pop = std::min(100, m_v.pop + 10); change(); }
    void onPhDown(CCObject*) { m_v.popHue = (m_v.popHue + 7) % 8; change(); }
    void onPhUp(CCObject*) { m_v.popHue = (m_v.popHue + 1) % 8; change(); }
    void onDfDown(CCObject*) { m_v.dof = std::max(0, m_v.dof - 10); change(); }
    void onDfUp(CCObject*) { m_v.dof = std::min(100, m_v.dof + 10); change(); }
    void onDbDown(CCObject*) { m_v.dofBand = std::max(20, m_v.dofBand - 10); change(); }
    void onWsDown(CCObject*) { m_v.wsoft = std::max(0, m_v.wsoft - 10); change(); }
    void onWsUp(CCObject*) { m_v.wsoft = std::min(100, m_v.wsoft + 10); change(); }
    void onDmTog(CCObject*) { m_v.dofMode = m_v.dofMode ? 0 : 1; change(); }
    void onDbUp(CCObject*) { m_v.dofBand = std::min(90, m_v.dofBand + 10); change(); }
    void onFocus(CCObject*) { m_v.focus = (m_v.focus + 1) % 3; change(); }
    void onTrig(CCObject*) { m_v.trig = !m_v.trig; change(); }
    void onSplit(CCObject*) { m_v.split = !m_v.split; change(); }
    void onSpDown(CCObject*) { m_v.splitPos = std::max(10, m_v.splitPos - 5); change(); }
    void onSpUp(CCObject*) { m_v.splitPos = std::min(90, m_v.splitPos + 5); change(); }
    void onPrev(CCObject*) { m_page = (m_page + kPages - 1) % kPages; rebuild(); }
    void onNext(CCObject*) { m_page = (m_page + 1) % kPages; rebuild(); }
    bool init() { if (!Popup::init(380.f, 260.f)) return false; setTitle("Graphics"); m_v = loadVis(); rebuild(); audit("Graphics"); return true; }
public:
    void auditPages() { auto keep = m_v; m_v.split = true; for (int p = 0; p < kPages; p++) { m_page = p; rebuild(); audit(fmt::format("Graphics page {}", p + 1)); } m_v = keep; m_page = 0; rebuild(); }
    static VisualsPopup* create() { auto r = new VisualsPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};
void workshopOpenVisuals() { if (auto p = VisualsPopup::create()) p->show(); }
void workshopAuditVisuals() { if (auto p = VisualsPopup::create()) p->auditPages(); }

// ---------- dynamic trail: longer, wider and brighter the faster the player moves ----------
#include <Geode/modify/PlayerObject.hpp>
class $modify(FxTrail, PlayerObject) {
    struct Fields { float baseFade = -1, baseStroke = 0; CCPoint last; float speed = 0; };
    void update(float dt) {
        PlayerObject::update(dt);
        auto pl = PlayLayer::get();
        if (!pl || !m_regularTrail || (this != pl->m_player1 && this != pl->m_player2)) return;
        auto f = m_fields.self(); auto st = m_regularTrail;
        if (f->baseFade < 0) { f->baseFade = st->m_fFadeDelta; f->baseStroke = st->m_fStroke; f->last = getPosition(); }
        int boost = safeMode() ? 0 : workshopTrailBoost();
        if (boost <= 0) { st->m_fFadeDelta = f->baseFade; st->m_fStroke = f->baseStroke; return; }
        if (dt > 0) { float v = (getPosition() - f->last).getLength() / dt; f->speed += (v - f->speed) * std::min(1.f, dt * 6.f); }
        f->last = getPosition();
        float k = boost / 100.f * std::clamp(f->speed / 600.f, 0.f, 2.f);   // ~1 at normal speed, 2 at 4x speed
        st->m_fFadeDelta = f->baseFade / (1.f + k * 1.5f);                 // lasts longer
        st->m_fStroke = f->baseStroke * (1.f + k * .5f);                   // wider
        st->setBlendFunc({GL_SRC_ALPHA, k > .05f ? (GLenum)GL_ONE : (GLenum)GL_ONE_MINUS_SRC_ALPHA});   // additive = glows
    }
};
