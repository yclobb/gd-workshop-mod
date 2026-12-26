# Renders the mod's REAL Graphics pipeline (shader text pulled from src/postfx.cpp, same pass order as FxLayer::visit)
# on real GD frames in a hidden GL context (never shows a window). Usage:
#   python tools/fx-render.py <out_dir> frame0.png [frame1.png ...]
# Writes fx_compare.png (rows = frames, columns = presets), fx_crop.png, and prints GPU ms per preset + measurements.
import os, re, sys, time, glfw, numpy as np
from OpenGL.GL import *
from PIL import Image

SRC = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "postfx.cpp"), encoding="utf8").read()
grab = lambda n: re.search(r'static const char\* ' + n + r' = R"\((.*?)\)";', SRC, re.S).group(1)
PREFIX = "uniform mat4 CC_PMatrix;\nuniform mat4 CC_MVMatrix;\nuniform mat4 CC_MVPMatrix;\nuniform vec4 CC_Time;\nuniform vec4 CC_SinTime;\nuniform vec4 CC_CosTime;\nuniform vec4 CC_Random01;\n//CC INCLUDES END\n\n"

def preset_values():
    body = re.search(r'static Vis presetVis\(int i\) \{(.*?)return v;', SRC, re.S).group(1)
    names = re.search(r'kPresetNames\[kPresets\] = \{(.*?)\};', SRC).group(1).replace('"', '').split(', ')
    out = {}
    for i, n in enumerate(names):
        v = dict(scale=100, sharp=0, vib=0, bloom=0, thresh=75, expo=0, atmos=0, focus=1, halo=0, streak=0, rays=0, ghost=0, vign=0, grain=0, ca=0,
                 blur=0, film=0, roll=0, beat=0, flare=0, dirt=0, star=0, bars=0, dither=1)
        m = re.search(r'if \(i == %d\) \{(.*?)\}' % i, body, re.S)
        if m:
            for k, val in re.findall(r'v\.(\w+) = (-?\d+);', m.group(1)): v[k] = int(val)
        out[n] = v
    return out

def main():
    outdir, frames = sys.argv[1], sys.argv[2:]
    W, H = 1493, 933
    glfw.init(); glfw.window_hint(glfw.VISIBLE, glfw.FALSE)
    win = glfw.create_window(64, 64, "fx", None, None); glfw.make_context_current(win)
    vs = grab('kVsh'); common = grab('kCommon'); outops = grab('kOutputOps')
    def prog(body, out=False, defs=""):
        p = glCreateProgram()
        for kind, s in [(GL_VERTEX_SHADER, vs), (GL_FRAGMENT_SHADER, defs + common + (outops if out else "") + body)]:
            sh = glCreateShader(kind); glShaderSource(sh, PREFIX + s); glCompileShader(sh)
            assert glGetShaderiv(sh, GL_COMPILE_STATUS), glGetShaderInfoLog(sh)
            glAttachShader(p, sh)
        glBindAttribLocation(p, 0, "a_position"); glBindAttribLocation(p, 2, "a_texCoord")
        glLinkProgram(p); assert glGetProgramiv(p, GL_LINK_STATUS), glGetProgramInfoLog(p)
        return p
    P = dict(pre=prog(grab('kFshPre')), down=prog(grab('kFshDown')), up=prog(grab('kFshUp')), copy=prog(grab('kFshCopy')),
             out=prog(grab('kFshOut'), True), lum=prog(grab('kFshLum')), comp=prog(grab('kFshComp')), final=prog(grab('kFshComp'), True, "#define FINAL\n"))
    def tex(w, h, data=None, flt=False):
        t = glGenTextures(1); glBindTexture(GL_TEXTURE_2D, t)
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F if flt else GL_RGBA8, w, h, 0, GL_RGBA, GL_FLOAT if flt else GL_UNSIGNED_BYTE, data)
        for q in (GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER): glTexParameteri(GL_TEXTURE_2D, q, GL_LINEAR)
        for q in (GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T): glTexParameteri(GL_TEXTURE_2D, q, GL_CLAMP_TO_EDGE)
        return t
    def tgt(w, h, flt=False):
        t = tex(w, h, None, flt); f = glGenFramebuffers(1); glBindFramebuffer(GL_FRAMEBUFFER, f)
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0); return dict(f=f, t=t, w=w, h=h)
    mips = {i: tgt(W >> i, H >> i, True) for i in range(1, 7)}
    comp = tgt(W, H); final = tgt(W, H)
    lumT = tgt(64, 40, True); clarT = tgt(128, 80, True); whiteT = tgt(128, 80, True); sbt = {i: tgt(W >> i, H >> i) for i in range(1, 4)}
    pos = np.array([-1, -1, 1, -1, -1, 1, 1, 1], np.float32); uv = np.array([0, 0, 1, 0, 0, 1, 1, 1], np.float32)
    glEnableVertexAttribArray(0); glVertexAttribPointer(0, 2, GL_FLOAT, False, 0, pos)
    glEnableVertexAttribArray(2); glVertexAttribPointer(2, 2, GL_FLOAT, False, 0, uv)
    def draw(p, t, w, h, uni, texs):
        glBindFramebuffer(GL_FRAMEBUFFER, t); glViewport(0, 0, w, h); glUseProgram(p)
        for k, v in uni.items():
            loc = glGetUniformLocation(p, k)
            if isinstance(v, tuple): glUniform2f(loc, *v)
            elif isinstance(v, str): glUniform1i(loc, int(v))
            else: glUniform1f(loc, v)
        for unit, (name, tx) in enumerate(texs):
            glActiveTexture(GL_TEXTURE0 + unit); glBindTexture(GL_TEXTURE_2D, tx); glUniform1i(glGetUniformLocation(p, name), unit)
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4)
    dirt = Image.new('L', (320, 200), 0)   # same idea as the C++ dirt (not byte-identical): smudges
    rng = np.random.default_rng(7); da = np.zeros((200, 320), np.float32); yy, xx = np.mgrid[0:200, 0:320]
    for _ in range(55):
        cx, cy, r = rng.random() * 320, rng.random() * 200, 4 + rng.random() * 26
        d = np.sqrt((xx - cx) ** 2 + (yy - cy) ** 2) / r; da += np.clip(1 - d * d, 0, 1) ** 1.5 * (.12 + rng.random() * .4)
    dtex = tex(320, 200, np.repeat(np.clip(da * 255, 0, 255).astype(np.uint8)[..., None], 4, 2))
    presets = preset_values()
    import os, json
    for k, extra in json.loads(os.environ.get("FX_EXTRA", "{}")).items():
        v = dict(presets["Off"]); v.update(extra); presets[k] = v
    show = os.environ.get("FX_SHOW", "Off,Light,Ultra,Cinematic,Neon,Dreamy,Film,Vivid").split(",")
    rows, timing, meas = [], {}, {}
    for fi, fpath in enumerate(frames):
        img = Image.open(fpath).convert('RGBA').resize((W, H), Image.BILINEAR)
        scene = tex(W, H, np.asarray(img.transpose(Image.FLIP_TOP_BOTTOM), np.uint8))
        row = []
        for name in show:
            v = presets[name]
            def run():
                glDisable(GL_BLEND)
                g = lambda k, d=0: v.get(k, d)
                draw(P['lum'], lumT['f'], 64, 40, dict(u_thresh=v['thresh'] / 100, u_cell=(1 / 64, 1 / 40), u_whiteMode=0.0), [("CC_Texture0", scene)])
                if g('clar'): draw(P['lum'], clarT['f'], 128, 80, dict(u_thresh=v['thresh'] / 100, u_cell=(1 / 128, 1 / 80), u_whiteMode=0.0), [("CC_Texture0", scene)])
                dof = g('dof') > 0 or g('wsoft') > 0 or sum(v[k] for k in ('bloom','halo','streak','rays','flare','star','film','dirt')) > 0
                if dof:
                    for i in range(1, 4): draw(P['down'], sbt[i]['f'], sbt[i]['w'], sbt[i]['h'], dict(u_d=(.5 / sbt[i]['w'], .5 / sbt[i]['h'])), [("CC_Texture0", scene if i == 1 else sbt[i - 1]['t'])])
                if g('wsoft'): draw(P['lum'], whiteT['f'], 128, 80, dict(u_thresh=v['thresh'] / 100, u_cell=(1 / 128, 1 / 80), u_whiteMode=1.0), [("CC_Texture0", scene)])
                chain = (v['halo'] + v['flare'] + v['dirt'] + v['star'] + v['film'] + v['streak']) > 0
                if chain:
                    draw(P['pre'], mips[1]['f'], mips[1]['w'], mips[1]['h'], dict(u_d=(.5 / mips[1]['w'], .5 / mips[1]['h']), u_thresh=v['thresh'] / 100, u_focus=v['focus'], u_wsoft=g('wsoft') / 100), [("CC_Texture0", scene), ("u_lumTex", lumT['t']), ("u_whiteTex", whiteT['t'])])
                    for i in range(2, 7):
                        draw(P['down'], mips[i]['f'], mips[i]['w'], mips[i]['h'], dict(u_d=(.5 / mips[i]['w'], .5 / mips[i]['h'])), [("CC_Texture0", mips[i - 1]['t'])])
                    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE)
                    for i in range(5, 1, -1):
                        draw(P['up'], mips[i]['f'], mips[i]['w'], mips[i]['h'], dict(u_d=(1 / mips[i + 1]['w'], 1 / mips[i + 1]['h']), u_w=1.0), [("CC_Texture0", mips[i + 1]['t'])])
                    glDisable(GL_BLEND)
                uni = dict(u_chain=1.0 if chain else 0.0, u_texel=(1 / W, 1 / H), u_btexel=(1 / mips[1]['w'], 1 / mips[1]['h']), u_aspect=W / H,
                           u_cap=1.0, u_spotOn=0.0, u_spot=(0, 0), u_radius=1.0, u_dark=0.0, u_sharp=v['sharp'] / 100, u_vib=v['vib'] / 100,
                           u_bloom=v['bloom'] / 100, u_thresh=v['thresh'] / 100, u_focus=v['focus'], u_bloomR=6.0, u_expo=2 ** (v['expo'] / 10),
                           u_atmos=v['atmos'] / 100, u_halo=v['halo'] / 100, u_streak=v['streak'] / 100, u_rays=v['rays'] / 100, u_rayC=(.22, .5),
                           u_ghost=0.0, u_flare=v['flare'] / 100, u_dirt=v['dirt'] / 100, u_star=v['star'] / 100, u_film=v['film'] / 100,
                           u_roll=v['roll'] / 100, u_pulse=1.0, u_clar=g('clar') / 100, u_dof=g('dof') / 100, u_dofBand=g('dofBand', 60) / 100,
                           u_dofTA=(1 / sbt[2]['w'], 1 / sbt[2]['h']), u_dofTB=(1 / sbt[3]['w'], 1 / sbt[3]['h']), u_tone=g('tone') / 100, u_pop=g('pop') / 100,
                           u_popHue=[0.92, 0.12, 0.51, 0.33, 0.76, 0.0, 0.07, 0.62][g('popHue')], u_whiteT=(1 / 128, 1 / 80), u_wsoft=g('wsoft') / 100, u_areaOn=1.0 if dof else 0.0, u_dofMode=float(g('dofMode')), u_dofX=g('dofX', 42) / 100, u_hk=float(os.environ.get('FX_HK', re.search(r'kHaloGain = ([0-9.]+)f', SRC).group(1))))
                texs = [("CC_Texture0", scene), ("u_haloTex", mips[2]['t']), ("u_flareTex", mips[3]['t']), ("u_brightTex", mips[1]['t']), ("u_dirtTex", dtex), ("u_histTex", scene), ("u_lumTex", lumT['t']), ("u_clarTex", clarT['t']), ("u_dofA", sbt[2]['t']), ("u_dofB", sbt[3]['t']), ("u_whiteTex", whiteT['t'])]
                draw(P['comp'], comp['f'], W, H, uni, texs)
                draw(P['out'], final['f'], W, H, dict(u_vign=v['vign'] / 100, u_grain=v['grain'] / 100, u_dither=float(v['dither']), u_time=1.0,
                                                      u_bars=v['bars'] / 200, u_split=-1.0, u_ca=v['ca'] / 100), [("CC_Texture0", comp['t']), ("u_plainTex", scene)])
            if name == "Off": row.append(img.convert('RGB')); continue
            run(); glFinish(); t0 = time.perf_counter()
            for _ in range(0 if os.environ.get('FX_NOTIME') else 40): run()
            glFinish(); timing.setdefault(name, []).append((time.perf_counter() - t0) / 40 * 1000)
            glBindFramebuffer(GL_FRAMEBUFFER, final['f'])
            px = glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE)
            row.append(Image.frombytes('RGBA', (W, H), px).transpose(Image.FLIP_TOP_BOTTOM).convert('RGB'))
        rows.append(row)
        if os.environ.get('FX_SAVE'):
            for name, im in zip(show, row): im.save(f'{outdir}/full_{fi}_{name}.png')
        base = np.asarray(row[0], np.float32) / 255
        def sobel(a):
            g = a.mean(2); gx = np.abs(np.diff(g, axis=1))[:-1]; gy = np.abs(np.diff(g, axis=0))[:, :-1]; return gx + gy
        sb = sobel(base); edge = sb > np.percentile(sb, 97)   # the strongest 3% edges of the original = outlines/spikes
        for name, im in zip(show, row):
            a = np.asarray(im, np.float32) / 255
            ring = os.environ.get("FX_RING")
            if ring:
                cx, cy, r1, r2 = map(float, ring.split(",")); yy, xx = np.mgrid[0:H, 0:W]; dd = np.hypot(xx - cx, yy - cy); m = (dd > r1) & (dd < r2)
                print(f"  ring[{name}] frame{fi}: added light {(a[m].mean() - base[m].mean()) * 255:.2f}/255")
            meas.setdefault(name, []).append((a.mean() / base.mean(), sobel(a)[edge].mean() / sb[edge].mean(), (a.max(2) >= 254 / 255).mean() * 100))
    for n in show:
        if n in timing: print(f"{n:10s} GPU {np.mean(timing[n]):.2f} ms", end=" | ")
        else: print(f"{n:10s} GPU   -     ", end=" | ")
        print("  ".join(f"frame{i}: brightness x{m[0]:.2f}, outline contrast x{m[1]:.2f}, clipped {m[2]:.1f}%" for i, m in enumerate(meas[n])))
    tw = 470; th = int(tw * H / W)
    sheet = Image.new('RGB', (tw * len(show) + 8 * (len(show) - 1), th * len(rows) + 8 * (len(rows) - 1)), (20, 20, 20))
    for r, row in enumerate(rows):
        for c, im in enumerate(row): sheet.paste(im.resize((tw, th), Image.LANCZOS), (c * (tw + 8), r * (th + 8)))
    sheet.save(outdir + "/fx_compare.png")
    glfw.terminate()

main()
