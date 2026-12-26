// Gradients for trails and bars: icon trail, ship fire, wave trail, level progress bar, level-page progress bars.
// Trails: real per-vertex colours along the trail (head -> tail), optionally scrolling over time.
#include "gradedit.hpp"
#include <Geode/modify/CCMotionStreak.hpp>
#include <Geode/modify/HardStreak.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/ui/ColorPickPopup.hpp>

using GStop = GradStop;
struct Grad { bool on = false; std::vector<GStop> stops = {{0.f, {255, 0, 128}}, {.5f, {255, 220, 0}}, {1.f, {0, 200, 255}}}; bool scroll = false; float speed = .5f; };
enum Target { TTrail, TShip, TWave, TBar, TPageBars, NTargets };
static const char* kTName[] = {"Trail", "Ship fire", "Wave", "Bar", "Page bars"};
static const char* kTKey[] = {"trail", "ship", "wave", "bar", "pagebars"};

static Grad g_g[NTargets]; static bool g_loaded = false; static int g_gen = 1;
static void loadG() {
    if (g_loaded) return; g_loaded = true;
    auto v = Mod::get()->getSavedValue<matjson::Value>("gradients", matjson::Value::object());
    for (int t = 0; t < NTargets; t++) {
        auto o = v[kTKey[t]];
        if (!o.isObject()) continue;
        auto& g = g_g[t];
        g.on = o["on"].asBool().unwrapOr(false); g.scroll = o["scroll"].asBool().unwrapOr(false); g.speed = (float)o["speed"].asDouble().unwrapOr(.5);
        if (o["stops"].isArray() && o["stops"].size() >= 2) {
            g.stops.clear();
            for (auto& s : o["stops"]) g.stops.push_back({(float)s["p"].asDouble().unwrapOr(0), {(GLubyte)s["r"].asInt().unwrapOr(0), (GLubyte)s["g"].asInt().unwrapOr(0), (GLubyte)s["b"].asInt().unwrapOr(0)}});
        }
    }
}
static void saveG() {
    matjson::Value v = matjson::Value::object();
    for (int t = 0; t < NTargets; t++) {
        auto& g = g_g[t]; matjson::Value o = matjson::Value::object();
        o["on"] = g.on; o["scroll"] = g.scroll; o["speed"] = g.speed;
        auto a = matjson::Value::array();
        for (auto& s : g.stops) { matjson::Value x = matjson::Value::object(); x["p"] = s.pos; x["r"] = s.c.r; x["g"] = s.c.g; x["b"] = s.c.b; a.push(x); }
        o["stops"] = a; v[kTKey[t]] = o;
    }
    Mod::get()->setSavedValue("gradients", v); (void)Mod::get()->saveData(); g_gen++;
}
static ccColor3B sampleG(Grad const& g, float t) { return sampleStops(g.stops, t - std::floor(t)); }   // wraps for scrolling
static float g_time = 0;
static float offsetFor(Grad const& g) { return g.scroll ? g_time * g.speed : 0.f; }

// ---------- trails ----------
static std::unordered_map<CCMotionStreak*, int> g_streakTarget;   // player streaks only
class $modify(GPlayer, PlayerObject) {
    void update(float dt) {
        PlayerObject::update(dt);
        if (!PlayLayer::get()) return;
        loadG();
        if (m_regularTrail) g_streakTarget[m_regularTrail] = TTrail;
        if (m_shipStreak) g_streakTarget[m_shipStreak] = TShip;
    }
};
class $modify(GStreak, CCMotionStreak) {
    void update(float dt) {
        CCMotionStreak::update(dt);
        auto it = g_streakTarget.find(this);
        if (it == g_streakTarget.end() || safeMode()) return;
        auto& g = g_g[it->second];
        if (!g.on || m_uNuPoints < 2 || !m_pColorPointer) return;
        float off = offsetFor(g);
        for (unsigned i = 0; i < m_uNuPoints; i++) {
            float t = 1.f - (float)i / (m_uNuPoints - 1) + off;   // newest point (end of the array) = start of the gradient
            auto c = sampleG(g, t);
            for (int k = 0; k < 2; k++) { auto p = m_pColorPointer + (i * 2 + k) * 4; p[0] = c.r; p[1] = c.g; p[2] = c.b; }
        }
    }
};
class $modify(GWave, HardStreak) {
    void updateStroke(float dt) {
        HardStreak::updateStroke(dt);
        if (!PlayLayer::get() || safeMode()) return;
        loadG(); auto& g = g_g[TWave];
        if (!g.on || m_nBufferCount <= 0 || !m_pBuffer) return;
        float mn = 1e9f, mx = -1e9f;
        for (int i = 0; i < m_nBufferCount; i++) { mn = std::min(mn, m_pBuffer[i].vertices.x); mx = std::max(mx, m_pBuffer[i].vertices.x); }
        float span = std::max(1.f, mx - mn), off = offsetFor(g);
        for (int i = 0; i < m_nBufferCount; i++) {
            auto c = sampleG(g, (mx - m_pBuffer[i].vertices.x) / span + off);   // head (front) -> tail
            m_pBuffer[i].colors.r = c.r; m_pBuffer[i].colors.g = c.g; m_pBuffer[i].colors.b = c.b;
        }
        m_bDirty = true;
    }
};

// ---------- bars: replace the fill texture with gradient x the original's shape ----------
static CCTexture2D* gradientFill(CCTexture2D* orig, CCRect rect, Grad const& g) {
    // rect: the part of orig the fill shows when full (points)
    auto spr = CCSprite::createWithTexture(orig, rect);
    int w = std::max(1, (int)std::ceil(rect.size.width)), h = std::max(1, (int)std::ceil(rect.size.height));
    auto rt = CCRenderTexture::create(w, h);
    if (!rt) return nullptr;
    spr->setPosition({w / 2.f, h / 2.f});
    rt->beginWithClear(0, 0, 0, 0); spr->visit(); rt->end();
    auto im = rt->newCCImage(true);
    int iw = im->getWidth(), ih = im->getHeight(); auto d = im->getData();
    std::vector<unsigned char> out((size_t)iw * ih * 4);
    for (int y = 0; y < ih; y++) for (int x = 0; x < iw; x++) {
        auto q = d + ((size_t)y * iw + x) * 4; auto o = out.data() + ((size_t)y * iw + x) * 4;
        float a = q[3] / 255.f; if (a <= 0) { o[0] = o[1] = o[2] = o[3] = 0; continue; }
        float L = std::max({q[0], q[1], q[2]}) / 255.f / a;              // keep the bar's own shading
        auto c = sampleG(g, (x + .5f) / iw);
        o[0] = (unsigned char)(c.r * L * a); o[1] = (unsigned char)(c.g * L * a); o[2] = (unsigned char)(c.b * L * a); o[3] = q[3];
    }
    im->release();
    auto ci = new CCImage(); ci->initWithImageData(out.data(), (int)out.size(), CCImage::kFmtRawData, iw, ih, 8);
    auto t = new CCTexture2D(); t->initWithImage(ci); ci->release(); t->setAntiAliasTexParameters(); t->autorelease();
    return t;
}
// put a gradient into a fill sprite while keeping GD's own "how full" texture rect
static void gradientize(CCSprite* fill, Grad const& g) {
    if (!fill || !fill->getTexture()) return;
    auto tex = fill->getTexture();
    CCRect full(0, 0, tex->getContentSize().width, tex->getContentSize().height);
    auto nt = gradientFill(tex, full, g);
    if (!nt) return;
    auto r = fill->getTextureRect();
    fill->setTexture(nt);
    fill->setTextureRect(r);
    fill->setColor({255, 255, 255});
    fill->setBlendFunc({GL_ONE, GL_ONE_MINUS_SRC_ALPHA});
}
class $modify(GPlay, PlayLayer) {
    struct Fields { int gen = 0; };
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        g_time += dt; loadG();
        if (safeMode() || !g_g[TBar].on || !m_progressFill) return;
        if (m_fields->gen != g_gen) { m_fields->gen = g_gen; gradientize(m_progressFill, g_g[TBar]); log::info("gradient: progress bar applied"); }
        if (m_progressFill->getColor().r != 255 || m_progressFill->getColor().g != 255 || m_progressFill->getColor().b != 255) m_progressFill->setColor({255, 255, 255});
    }
};
class $modify(GInfo, LevelInfoLayer) {
    CCSprite* addProgressBar(CCPoint pos, int pct, ccColor3B col, char const* a, char const* b) {
        auto r = LevelInfoLayer::addProgressBar(pos, pct, col, a, b);
        loadG();
        if (!r || safeMode() || !g_g[TPageBars].on) return r;
        // the coloured sprite is the fill: the returned sprite or one of its children
        std::function<CCSprite*(CCNode*)> find = [&](CCNode* n) -> CCSprite* {
            if (auto s = typeinfo_cast<CCSprite*>(n); s && s->getColor().r == col.r && s->getColor().g == col.g && s->getColor().b == col.b && !(col.r == 255 && col.g == 255 && col.b == 255)) return s;
            if (n->getChildren()) for (auto c : CCArrayExt<CCNode*>(n->getChildren())) if (auto f = find(c)) return f;
            return nullptr;
        };
        if (auto f = find(r)) { gradientize(f, g_g[TPageBars]); log::info("gradient: level page bar applied"); }
        else log::warn("gradient: level page bar fill not found");
        return r;
    }
};

// ---------- editor ----------
class GradPopup : public WPopup {
    int m_t = 0, m_sel = 0;
    GradientEditor* m_ed = nullptr;
    void change() { saveG(); rebuild(); }
    void rebuild() {
        clear(); loadG();
        const float W = m_size.width, top = m_size.height - 48.f;
        for (int t = 0; t < NTargets; t++) btn(kTName[t], {W / 2 - 144.f + t * 72.f, top}, menu_selector(GradPopup::onTarget), .36f, t, t == m_t);
        auto& g = g_g[m_t];
        btn(g.on ? "ON" : "OFF", {48.f, top - 38.f}, menu_selector(GradPopup::onToggle), .55f, 0, g.on);
        text(m_t == TBar ? "Level progress bar" : m_t == TPageBars ? "Level page bars" : m_t == TWave ? "Wave trail" : kTName[m_t], {W / 2 + 20.f, top - 38.f}, .45f, "goldFont.fnt");
        float y = top - 82.f;
        if (!m_ed || m_ed->stops() != &g.stops) {      // only recreate when switching target: never mid-drag
            if (m_ed) m_ed->removeFromParent();
            m_ed = GradientEditor::create(&g.stops, 290.f, [this](bool final) { if (final) saveG(); m_sel = m_ed->selected(); rebuild(); });
            m_ed->setPosition({W / 2, y}); m_mainLayer->addChild(m_ed, 4); m_ed->select(m_sel);
        } else m_ed->redraw();
        m_sel = m_ed->selected();
        info("Gradient bar", "<cg>Drag</c> a square to move a colour stop.\n<cg>Tap the bar</c> to add a stop there (up to 8).\nStops on the same spot stack downwards: tap the pile again to pick the next one.\n<cy>Colour</c> recolours the selected stop, <cy>Delete</c> removes it (minimum 2).", {W - 22.f, y + 22.f});
        float by = y - 52.f;
        swatch(g.stops[m_sel].c, {W / 2 - 95.f, by}, 20.f);
        btn("Colour", {W / 2 - 45.f, by}, menu_selector(GradPopup::onCol), .5f);
        btn("Delete", {W / 2 + 30.f, by}, menu_selector(GradPopup::onDel), .5f);
        text("drag stops  |  tap the bar to add one", {W / 2, by - 22.f}, .5f, "chatFont.fnt");
        if (m_t == TTrail || m_t == TShip || m_t == TWave) {
            float sy = 30.f;
            btn(g.scroll ? "Scrolling" : "Still", {W / 2 - 100.f, sy}, menu_selector(GradPopup::onScroll), .5f, 0, g.scroll);
            info("Still / Scrolling", "<cy>Still</c>: the gradient is painted along the trail once, from the icon (first colour) to the tail (last colour).\n<cg>Scrolling</c>: the colours flow along the trail over time, like a moving rainbow. <cy>speed</c> = how fast they flow.", {W / 2 - 165.f, sy});
            if (g.scroll) { btn("-", {W / 2 + 10.f, sy}, menu_selector(GradPopup::onSpdDown), .5f); text(fmt::format("speed {:.2g}", g.speed), {W / 2 + 65.f, sy}, .32f); btn("+", {W / 2 + 120.f, sy}, menu_selector(GradPopup::onSpdUp), .5f); }
        }
    }
    Grad& G() { return g_g[m_t]; }
    void onTarget(CCObject* s) { m_t = s->getTag(); m_sel = 0; rebuild(); }
    void onToggle(CCObject*) { G().on = !G().on; change(); }
    void onDel(CCObject*) { if (G().stops.size() > 2) { G().stops.erase(G().stops.begin() + m_sel); m_sel = 0; change(); } }
    void onScroll(CCObject*) { G().scroll = !G().scroll; change(); }
    void onSpdDown(CCObject*) { G().speed = std::max(.05f, G().speed - .1f); change(); }
    void onSpdUp(CCObject*) { G().speed = std::min(3.f, G().speed + .1f); change(); }
    void onCol(CCObject*) {
        int t = m_t, i = m_sel; Ref<GradPopup> self = this;
        auto pop = ColorPickPopup::create(G().stops[i].c);
        pop->setCallback([self, t, i](ccColor4B const& c) { if (i < (int)g_g[t].stops.size()) g_g[t].stops[i].c = {c.r, c.g, c.b}; self->change(); });
        pop->show();
    }
    GRADEDIT_TOUCH_FORWARD(WPopup)
    bool init() { if (!Popup::init(380.f, 255.f)) return false; setTitle("Gradients"); rebuild(); audit("Gradients"); return true; }
public:
    void auditAll() { for (int t = 0; t < NTargets; t++) { m_t = t; rebuild(); audit(fmt::format("Gradients: {}", kTName[t])); } m_t = 0; rebuild(); }
    static GradPopup* create() { auto r = new GradPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};
void workshopOpenGradients() { if (auto p = GradPopup::create()) p->show(); }
void workshopAuditGradients() { if (auto p = GradPopup::create()) p->auditAll(); }
