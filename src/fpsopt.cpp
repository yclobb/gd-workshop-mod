// FPS Optimizer: manual knobs + "Autopilot", a closed loop that measures real FPS each second in a level and
// steps a ladder of optimisations up/down to hold your target. Ideas taken from existing mods: Draw Divide
// (render only every Nth frame while the game keeps updating), cheaper effects (particles off), lower render
// resolution (our Visuals pass). New: the governor picks the smallest step that holds the target, and logs it.
#include "ui.hpp"
#include <Geode/ui/TextInput.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/CCParticleSystemQuad.hpp>
#include <Geode/modify/CCParticleSystem.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/ShaderLayer.hpp>

int g_optScale = 100;                 // read by postfx.cpp: render scale forced by the optimizer
struct Opt { bool autopilot = false; int target = 60; bool particlesOff = false; int drawEvery = 1; bool ldm = false; bool shadersOff = false; bool superSample = false; };
static Opt loadOpt() {
    auto v = Mod::get()->getSavedValue<matjson::Value>("fpsopt", matjson::Value::object()); Opt o;
    o.autopilot = v["auto"].asBool().unwrapOr(false); o.target = std::clamp((int)v["target"].asInt().unwrapOr(60), 30, 9600);   // never below 30
    o.superSample = v["super"].asBool().unwrapOr(false); o.ldm = v["ldm"].asBool().unwrapOr(false); o.shadersOff = v["shaders"].asBool().unwrapOr(false);
    o.particlesOff = v["particles"].asBool().unwrapOr(false); o.drawEvery = (int)v["drawEvery"].asInt().unwrapOr(1);
    return o;
}
static void saveOpt(Opt const& o) {
    matjson::Value v = matjson::Value::object(); v["auto"] = o.autopilot; v["target"] = o.target; v["particles"] = o.particlesOff; v["drawEvery"] = o.drawEvery; v["ldm"] = o.ldm; v["super"] = o.superSample; v["shaders"] = o.shadersOff;
    Mod::get()->setSavedValue("fpsopt", v); (void)Mod::get()->saveData();
}
static Opt g_opt = loadOpt();

// the ladder the autopilot climbs (0 = nothing changed)
struct Step { const char* name; bool particlesOff; int scale; int drawEvery; };
static const Step kLadder[] = {      // CPU-side extras the autopilot adds only once resolution is at its 50% floor
    {"none", false, 100, 1}, {"particles off", true, 100, 1},
};   // draw-divide is NOT in the autopilot: bench 20:20 showed worst frame 15-22 ms vs 9 ms baseline (uneven pacing)
static constexpr int kSteps = sizeof(kLadder) / sizeof(kLadder[0]);
static int g_level = 0; static float g_lastFps = 0;
static unsigned g_draws = 0;
static float g_drs = 100.f, g_lastLogged = 100.f;   // dynamic resolution (autopilot)                 // frames actually rendered (benchmark)
static float g_before[16] = {}, g_after[16] = {};   // fps measured just before / after each autopilot step (learned cost)

static bool inLevel() { return PlayLayer::get() != nullptr; }
extern bool g_recOn;   // recorder: full detail while recording, whatever the optimizer is set to
static bool particlesOff() { return inLevel() && !g_recOn && (g_opt.particlesOff || (g_opt.autopilot && kLadder[g_level].particlesOff)); }
static int drawEvery() { if (!inLevel() || g_recOn) return 1; return std::max(g_opt.drawEvery, g_opt.autopilot ? kLadder[g_level].drawEvery : 1); }

class $modify(OptParticleQuad, CCParticleSystemQuad) {
    void draw() { if (particlesOff()) return; CCParticleSystemQuad::draw(); }
};
class $modify(OptParticle, CCParticleSystem) {
    void update(float dt) { if (particlesOff()) return; CCParticleSystem::update(dt); }   // no simulation cost either
};

// Shaders off: draw the game straight to the screen instead of through ShaderLayer's render texture + effect pass
class $modify(OptShader, ShaderLayer) {
    void visit() { if (inLevel() && g_opt.shadersOff && !g_recOn) { CCNode::visit(); return; } ShaderLayer::visit(); }
};
// Force low detail: the level is built as if you had ticked its "Low Detail Mode" box (high-detail decoration objects
// are never created). Only for this load: your saved LDM choice is put back right after.
class $modify(OptLdm, PlayLayer) {
    bool init(GJGameLevel* level, bool noObjects) {
        if (!g_opt.ldm || !level || g_recOn) return PlayLayer::init(level, noObjects);
        bool had = level->m_lowDetailMode, tog = level->m_lowDetailModeToggled;
        level->m_lowDetailMode = true; level->m_lowDetailModeToggled = true;
        bool ok = PlayLayer::init(level, noObjects);
        level->m_lowDetailMode = had; level->m_lowDetailModeToggled = tog;
        log::info("[fps-opt] built level with low detail forced");
        return ok;
    }
};

// Draw Divide: on skipped frames run the game update but don't render or swap
bool workshopRunHidden();   // system.cpp
bool workshopRecActive(); int workshopRecBeginFrame(); void workshopRecEndFrame();   // recorder.cpp
extern bool g_inDraw;
class $modify(OptDirector, CCDirector) {
    void drawScene() {
        // recorder (recorder.cpp): fixed 1/240 s ticks; draws only the ticks a video frame needs, offscreen when minimised
        if (workshopRecActive()) {
            struct G { G() { g_inDraw = true; } ~G() { g_inDraw = false; } } guard;
            int mode = workshopRecBeginFrame();
            if (mode != 0) {
                if (mode == 1) { g_draws++; CCDirector::drawScene(); }
                else {
                    this->calculateDeltaTime();
                    if (!this->isPaused()) this->getScheduler()->update(this->getDeltaTime());   // dt forced to 1/240 while recording
                    if (mode == 2) if (auto s = this->getRunningScene()) { kmGLPushMatrix(); s->visit(); kmGLPopMatrix(); }
                    if (this->getNextScene()) this->setNextScene();
                }
                workshopRecEndFrame();
                return;
            }
        }
        static unsigned frame = 0;
        int n = drawEvery();
        // minimised: a hidden fullscreen window blocks in the buffer swap (bench: 0 CPU, log silent) -> update only
        if (workshopRunHidden() || (n > 1 && (++frame % n) != 0)) {
            this->calculateDeltaTime();
            if (!this->isPaused()) this->getScheduler()->update(this->getDeltaTime());
            if (this->getNextScene()) this->setNextScene();
            return;
        }
        g_draws++;
        CCDirector::drawScene();
    }
};

// the governor: once a second in a level
bool g_optActive = false; float g_fxBudget = 1.f;   // read by postfx.cpp (eased toward g_fxTarget every frame)
float g_fxTarget = 1.f;                              // what the autopilot wants; effects fade, never pop
static bool g_benchScale = false;                    // benchmark forces a fixed scale
static bool g_resUseless = false;                    // learned per level: resolution changes don't move FPS (CPU-bound)
static void apLog(float fps, float target, const char* what) {
    log::info("[fps-opt] {:.0f} fps vs target {:.0f} -> {} | resolution {:.0f}% effects {:.0f}%{}", fps, target, what, g_drs, g_fxTarget * 100.f,
        g_level ? fmt::format(" + {}", kLadder[g_level].name) : "");
}
class $modify(OptPlay, PlayLayer) {
    struct Fields { float acc = 0; int frames = 0; int good = 0; bool pending = false; float before = 0; int useless = 0; };
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        // effects fade over ~0.5 s instead of jumping (a popping glow mid-level would cost more than the FPS it saves)
        float rd = CCDirector::get()->getActualDeltaTime();
        g_fxBudget += (g_fxTarget - g_fxBudget) * std::min(1.f, rd * 4.f);
        auto f = m_fields.self();
        f->acc += CCDirector::get()->getActualDeltaTime(); f->frames++;
        if (f->acc < 1.f) return;
        float fps = f->frames / f->acc;                  // game loop rate over the last second
        g_lastFps = fps; f->acc = 0; f->frames = 0;
        if (!g_opt.autopilot) { if (!g_benchScale) { g_optActive = false; g_fxBudget = g_fxTarget = 1.f; g_drs = 100.f; g_optScale = 100; } return; }
        g_optActive = true;
        float cap = 1.f / std::max(1e-4, CCDirector::get()->getAnimationInterval());
        float target = std::min<float>(g_opt.target, cap * .98f);   // never chase more than GD is allowed to draw
        // did the last resolution drop actually buy FPS? (if not, the game is CPU-bound here: blur for nothing)
        if (f->pending) {
            f->pending = false;
            if (fps < f->before * 1.03f) {
                if (++f->useless >= 2) { g_resUseless = true; g_drs = 100.f; apLog(fps, target, "lower resolution did NOT raise FPS twice (CPU-bound here): back to 100%"); }
            } else f->useless = 0;
        }
        bool low = fps < target * .95f, high = fps > target * 1.15f;
        if (low) {
            f->good = 0;
            // shed in this order: supersampling, effects, resolution below 100%, particles
            if (g_drs > 100.f) { g_drs = std::max(100.f, g_drs - 25.f); apLog(fps, target, "less supersampling"); }
            else if (g_fxTarget > 0.f) { g_fxTarget = std::max(0.f, g_fxTarget - .5f); apLog(fps, target, "fewer effects"); }
            else if (!g_resUseless && g_drs > 50.f) {
                float want = g_drs * std::sqrt(fps / (target * 1.03f));      // GPU cost ~ pixels ~ scale^2
                f->before = fps; f->pending = true;
                g_drs = std::clamp(std::round(want / 5.f) * 5.f, std::max(50.f, g_drs - 25.f), g_drs - 5.f);
                apLog(fps, target, "lower resolution");
            }
            else if (g_level < kSteps - 1) { g_level++; apLog(fps, target, "particles off"); }
        } else if (high) {
            if (++f->good >= 3) {                          // 3 s of headroom before giving anything back
                f->good = 0;
                if (g_level > 0) { g_level--; apLog(fps, target, "particles back"); }
                else if (g_drs < 100.f) { g_drs = std::min(100.f, g_drs + 10.f); apLog(fps, target, "higher resolution"); }
                else if (g_fxTarget < 1.f) { g_fxTarget = std::min(1.f, g_fxTarget + .5f); apLog(fps, target, "effects back"); }
                else if (g_opt.superSample && g_drs < 200.f) { g_drs = std::min(200.f, g_drs + 25.f); apLog(fps, target, "supersampling up"); }
            }
        } else f->good = 0;
        g_optScale = (int)g_drs;
    }
    void onQuit() { g_level = 0; g_optScale = 100; g_drs = 100.f; g_fxBudget = g_fxTarget = 1.f; g_resUseless = false; g_optActive = false; PlayLayer::onQuit(); }
};

class OptPopup : public WPopup {
    void change() { saveOpt(g_opt); if (!g_opt.autopilot) { g_level = 0; g_optScale = 100; g_drs = 100.f; g_fxBudget = g_fxTarget = 1.f; g_optActive = false; } rebuild(); }
    void rebuild() {
        clear();
        text("Autopilot", {30.f, 200.f}, .45f, "bigFont.fnt", 0.f);
        btn(g_opt.autopilot ? "ON" : "OFF", {175.f, 200.f}, menu_selector(OptPopup::onAuto), .6f, 0, g_opt.autopilot);
        btn("Up to 200%", {265.f, 200.f}, menu_selector(OptPopup::onSuper), .45f, 0, g_opt.superSample);
        info("Up to 200%", "For strong GPUs: when your FPS is comfortably above the target, the Autopilot raises the render resolution ABOVE 100% (supersampling, max 200%) for smoother edges, and drops it again the moment FPS gets close to the target.", {318.f, 200.f});
        text("Target FPS", {30.f, 165.f}, .4f, "bigFont.fnt", 0.f);
        btn("-", {170.f, 165.f}, menu_selector(OptPopup::onTDown), .6f);
        if (!m_in) {
            m_in = TextInput::create(70.f, "fps"); m_in->setCommonFilter(CommonFilter::Uint); m_in->setMaxCharCount(4);
            m_in->setPosition({235.f, 165.f}); m_mainLayer->addChild(m_in, 4);
            m_in->setCallback([this](std::string const& s) {
                if (auto v = utils::numFromString<int>(s)) { g_opt.target = std::clamp(v.unwrap(), 30, 9600); saveOpt(g_opt); }
            });
        }
        m_in->setString(std::to_string(g_opt.target));
        btn("+", {300.f, 165.f}, menu_selector(OptPopup::onTUp), .6f);
        info("Autopilot", "Every second in a level it measures your real FPS against the target.\\n<cy>Too slow</c>: it first drops supersampling, then fades the Graphics effects, then lowers resolution, then turns particles off.\\n<cg>Headroom for 3 s</c>: it gives them back in reverse order (and supersamples if <cy>Up to 200%</c> is on).\\nIf lowering resolution does not raise FPS (CPU-bound level), it notices and goes back to 100% instead of blurring for nothing.", {120.f, 200.f});
        // three switches in one row: green = saving is on
        btn("No particles", {70.f, 125.f}, menu_selector(OptPopup::onPart), .45f, 0, g_opt.particlesOff);
        btn("Low detail", {170.f, 125.f}, menu_selector(OptPopup::onLdm), .45f, 0, g_opt.ldm);
        btn("No shaders", {265.f, 125.f}, menu_selector(OptPopup::onShader), .45f, 0, g_opt.shadersOff);
        info("Switches", "<cg>Green</c> = on.\n<cy>No particles</c>: particle effects are not simulated or drawn.\n<cy>Low detail</c>: every level is built as if its Low Detail Mode box were ticked (applies when the level loads; your saved choice is untouched).\n<cy>No shaders</c>: skips shader-trigger effects (blur, glitch, shockwaves...) and their extra full-screen pass.", {318.f, 125.f});
        text("Draw every Nth frame", {30.f, 90.f}, .4f, "bigFont.fnt", 0.f);
        info("Draw every Nth frame", "The game still updates every frame (inputs and physics unchanged), but only every Nth frame is drawn. <cy>2</c> = half the drawing work.\nIdea from the Draw Divide mod.\\n<cr>Measured here (3 runs): 2 made things WORSE</c> (drawn frames got twice as slow, stutters up to 109 ms); 3 raises the loop rate but drawn frames stutter (worst 14 ms vs 8 ms). Prefer the Autopilot.", {205.f, 108.f});
        btn("-", {225.f, 90.f}, menu_selector(OptPopup::onDDown), .6f); text(std::to_string(g_opt.drawEvery), {265.f, 90.f}, .45f); btn("+", {305.f, 90.f}, menu_selector(OptPopup::onDUp), .6f);
        text(g_lastFps > 0 ? fmt::format("last level: {:.0f} fps, resolution {:.0f}%, effects {:.0f}%", g_lastFps, g_drs, g_fxBudget * 100.f) : std::string("play a level: fps and steps are logged"), {170.f, 52.f}, .55f, "chatFont.fnt");
        text("Autopilot: supersampling > effects > resolution > particles", {170.f, 30.f}, .5f, "chatFont.fnt");
    }
    void onAuto(CCObject*) { g_opt.autopilot = !g_opt.autopilot; change(); }
    TextInput* m_in = nullptr;
    static int tstep(int t) { return t >= 240 ? 60 : 10; }
    void onTDown(CCObject*) { g_opt.target = std::max(30, g_opt.target - tstep(g_opt.target - 1)); change(); }
    void onTUp(CCObject*) { g_opt.target = std::min(9600, g_opt.target + tstep(g_opt.target)); change(); }
    void onPart(CCObject*) { g_opt.particlesOff = !g_opt.particlesOff; change(); }
    void onSuper(CCObject*) { g_opt.superSample = !g_opt.superSample; change(); }
    void onLdm(CCObject*) { g_opt.ldm = !g_opt.ldm; change(); }
    void onShader(CCObject*) { g_opt.shadersOff = !g_opt.shadersOff; change(); }
    void onDDown(CCObject*) { g_opt.drawEvery = std::max(1, g_opt.drawEvery - 1); change(); }
    void onDUp(CCObject*) { g_opt.drawEvery = std::min(4, g_opt.drawEvery + 1); change(); }
    bool init() { if (!Popup::init(340.f, 245.f)) return false; setTitle("FPS Optimizer"); rebuild(); audit("FPS Optimizer"); return true; }
public:
    static OptPopup* create() { auto r = new OptPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};
void workshopOpenFpsOpt() { if (auto p = OptPopup::create()) p->show(); }
void workshopAuditFpsOpt() { OptPopup::create(); }

// ---------------- self-driving benchmark ----------------
// <config>/fpsbench.txt present at startup -> plays main levels with noclip under each optimizer setting, logs
// [bench] lines + writes fpsbench-results.txt, deletes the trigger and exits WITHOUT saving (attempt counters etc.).
#include <Geode/modify/MenuLayer.hpp>
bool workshopRunHidden();
static bool g_benchOn = false;
// During the benchmark only: a fullscreen GLFW window minimises itself when it loses focus, and a minimised window
// renders nothing, so every number after that would be fake. Swallow focus-loss messages while the bench runs.
#include <windows.h>
HWND workshopHwnd();   // system.cpp
static WNDPROC g_oldProc = nullptr;
static LRESULT CALLBACK benchProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_benchOn && (m == WM_KILLFOCUS || (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) || (m == WM_ACTIVATEAPP && !w))) return 0;
    return CallWindowProcW(g_oldProc, h, m, w, l);
}
static void benchHookWindow(bool on) {
    HWND h = workshopHwnd(); if (!h) return;
    if (on && !g_oldProc) g_oldProc = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)benchProc);
    else if (!on && g_oldProc) { SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)g_oldProc); g_oldProc = nullptr; }
}
class $modify(BenchNoclip, PlayLayer) {
    void destroyPlayer(PlayerObject* p, GameObject* o) { if (g_benchOn) return; PlayLayer::destroyPlayer(p, o); }
};
struct BenchCfg { const char* name; bool particles; int drawEvery; int scale; bool autopilot; int target; bool ldm = false; bool shaders = false; };
static const BenchCfg kBench[] = {
    {"baseline", false, 1, 100, false, 0}, {"particles off", true, 1, 100, false, 0}, {"render 75%", false, 1, 75, false, 0},
    {"render 50%", false, 1, 50, false, 0}, {"draw every 2nd", false, 2, 100, false, 0}, {"draw every 3rd", false, 3, 100, false, 0},
    {"low detail", false, 1, 100, false, 0, true, false}, {"no shaders", false, 1, 100, false, 0, false, true},
    {"autopilot target 900", false, 1, 100, true, 900},
};
class BenchRunner : public CCObject {
public:
    std::vector<int> levels{1, 20};
    int li = 0, ci = -1, round = 0; static constexpr int kRounds = 3; float t = 0; double animBefore = 0; Opt optBefore;
    std::map<std::string, std::vector<std::string>> rows; std::map<std::string, std::vector<float>> loopsBy, p99By;
    std::vector<float> dts; unsigned draws0 = 0; std::string out;
    static constexpr float kWarm = 3.f, kMeasure = 10.f;
    void startCase() {
        auto& c = kBench[ci];
        g_opt = Opt{}; g_opt.particlesOff = c.particles; g_opt.drawEvery = c.drawEvery; g_opt.autopilot = c.autopilot; if (c.target) g_opt.target = c.target; g_opt.ldm = c.ldm; g_opt.shadersOff = c.shaders;
        g_level = 0; g_drs = 100.f; g_lastLogged = 100.f; std::fill(std::begin(g_before), std::end(g_before), 0.f); std::fill(std::begin(g_after), std::end(g_after), 0.f);
        g_optScale = c.scale; g_benchScale = !c.autopilot; g_optActive = !c.autopilot;
        auto lvl = GameLevelManager::get()->getMainLevel(levels[li], false);
        CCDirector::get()->replaceScene(PlayLayer::scene(lvl, false));
        t = 0; dts.clear();
    }
    void next() {
        if (++ci >= (int)std::size(kBench)) { ci = 0; if (++round >= kRounds) { round = 0; li++; } }   // interleaved rounds: drift hits every case equally
        if (li >= (int)levels.size()) return finish();
        startCase();
    }
    void finish() {
        // medians per case (noise between runs was ~15%: single runs can't separate small effects)
        out += "\nMEDIANS of " + std::to_string(kRounds) + " interleaved rounds (loop fps, p99 ms):\n";
        for (auto& [k, v] : loopsBy) {
            auto a = v; std::sort(a.begin(), a.end()); auto b = p99By[k]; std::sort(b.begin(), b.end());
            auto line = fmt::format("{:<34} median {:>6.0f}/s (min {:.0f}, max {:.0f}) | p99 {:.2f} ms", k, a[a.size() / 2], a.front(), a.back(), b[b.size() / 2]);
            out += line + "\n"; log::info("[bench] MEDIAN {}", line);
        }
        benchHookWindow(false);
        g_benchOn = false; g_benchScale = false; g_optActive = false; g_opt = optBefore; g_optScale = 100;
        CCDirector::get()->setAnimationInterval(animBefore);
        auto dir = Mod::get()->getConfigDir();
        (void)file::writeString(dir / "fpsbench-results.txt", out);
        std::error_code ec; std::filesystem::remove(u8path((dir / "fpsbench.txt").string()), ec);
        log::info("[bench] done, results in fpsbench-results.txt; exiting without saving");
        CCDirector::get()->getScheduler()->unscheduleAllForTarget(this);
        utils::game::exit(false);
    }
    void tick(float) {
        float dt = CCDirector::get()->getActualDeltaTime();
        if (ci < 0) { if ((t += dt) > 3.f) next(); return; }
        if (!PlayLayer::get()) return;                    // scene still switching
        if (workshopRunHidden()) { t = 0; dts.clear(); return; }   // minimised anyway: nothing rendered, don't measure
        t += dt;
        if (t < kWarm) { draws0 = g_draws; return; }
        if (g_opt.autopilot && g_optScale != kLadder[g_level].scale) {}   // (autopilot drives g_optScale itself)
        else if (!g_opt.autopilot) g_optScale = kBench[ci].scale;
        dts.push_back(dt);
        if (t < kWarm + kMeasure) return;
        auto v = dts; std::sort(v.begin(), v.end());
        double sum = 0; for (float x : v) sum += x;
        float loops = v.size() / (float)sum, drawn = (g_draws - draws0) / (float)sum;
        float p99 = v[(size_t)(v.size() * .99)] * 1000.f, worst = v.back() * 1000.f;
        auto line = fmt::format("level {:>2} | {:<22} | loop {:>6.0f}/s | drawn {:>6.0f}/s | p99 frame {:>5.2f} ms | worst {:>6.2f} ms{}",
            levels[li], kBench[ci].name, loops, drawn, p99, worst, g_opt.autopilot ? fmt::format(" | ended on step {} ({})", g_level, kLadder[g_level].name) : "");
        log::info("[bench] {}", line); out += line + "\n";
        auto key = fmt::format("level {} {}", levels[li], kBench[ci].name); loopsBy[key].push_back(loops); p99By[key].push_back(p99);
        next();
    }
    void begin() {
        if (auto s = file::readString(Mod::get()->getConfigDir() / "fpsbench.txt")) {
            std::vector<int> ids; std::string cur;
            for (char c : s.unwrap() + " ") { if (c >= '0' && c <= '9') { cur += c; continue; } if (!cur.empty()) { if (auto v = utils::numFromString<int>(cur)) ids.push_back(v.unwrap()); cur.clear(); } }
            if (!ids.empty()) levels = ids;
        }
        g_benchOn = true; optBefore = g_opt; benchHookWindow(true);
        animBefore = CCDirector::get()->getAnimationInterval();
        CCDirector::get()->setAnimationInterval(1.0 / 2000.0);   // uncapped-ish: measure headroom, not the cap
        out = fmt::format("FPS benchmark, uncapped (1/2000), {} s per case after {} s warm-up, noclip\n", kMeasure, kWarm);
        log::info("[bench] starting on levels {}", fmt::join(levels, ","));
        this->retain();
        CCDirector::get()->getScheduler()->scheduleSelector(schedule_selector(BenchRunner::tick), this, 0.f, false);
    }
};
class $modify(BenchMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        static bool started = false;
        if (!started && file::readString(Mod::get()->getConfigDir() / "fpsbench.txt")) { started = true; (new BenchRunner())->begin(); }
        return true;
    }
};
