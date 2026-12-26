// Menu background: image / solid colour / multi-stop gradient for the main menu (and optionally other menus),
// plus dim, scroll speed and hide-ground / hide-icon.
#include "gradedit.hpp"
#include <Geode/modify/MenuGameLayer.hpp>
#include <Geode/modify/CCLayer.hpp>
#include <Geode/ui/ColorPickPopup.hpp>

CCTexture2D* workshopLoadTexture(std::string const& path);

using Stop = GradStop;
struct BgCfg {
    int mode = 0;               // 0 default, 1 image, 2 colour, 3 gradient
    std::string image;
    ccColor3B col = {40, 40, 90};
    std::vector<Stop> stops = {{0.f, {20, 10, 60}}, {1.f, {0, 170, 255}}};
    int angle = 0;              // 0 bottom->top, 1 left->right, 2 diagonal
    float speed = 1.f;          // menu scroll speed
    int dim = 0;                // 0..90 %
    bool hideGround = false, hideIcon = false, subMenus = true;
};
static BgCfg load() {
    BgCfg c; auto m = Mod::get();
    auto v = m->getSavedValue<matjson::Value>("menubg", matjson::Value::object());
    c.mode = (int)v["mode"].asInt().unwrapOr(0); c.image = v["image"].asString().unwrapOr("");
    c.col = {(GLubyte)v["r"].asInt().unwrapOr(40), (GLubyte)v["g"].asInt().unwrapOr(40), (GLubyte)v["b"].asInt().unwrapOr(90)};
    if (v["stops"].isArray() && v["stops"].size() >= 2) {
        c.stops.clear();
        for (auto& s : v["stops"]) c.stops.push_back({(float)s["p"].asDouble().unwrapOr(0), {(GLubyte)s["r"].asInt().unwrapOr(0), (GLubyte)s["g"].asInt().unwrapOr(0), (GLubyte)s["b"].asInt().unwrapOr(0)}});
    }
    c.angle = (int)v["angle"].asInt().unwrapOr(0); c.speed = (float)v["speed"].asDouble().unwrapOr(1); c.dim = (int)v["dim"].asInt().unwrapOr(0);
    c.hideGround = v["hideGround"].asBool().unwrapOr(false); c.hideIcon = v["hideIcon"].asBool().unwrapOr(false); c.subMenus = v["subMenus"].asBool().unwrapOr(true);
    return c;
}
static void save(BgCfg const& c) {
    matjson::Value v = matjson::Value::object();
    v["mode"] = c.mode; v["image"] = c.image; v["r"] = c.col.r; v["g"] = c.col.g; v["b"] = c.col.b;
    auto arr = matjson::Value::array();
    for (auto& s : c.stops) { matjson::Value o = matjson::Value::object(); o["p"] = s.pos; o["r"] = s.c.r; o["g"] = s.c.g; o["b"] = s.c.b; arr.push(o); }
    v["stops"] = arr; v["angle"] = c.angle; v["speed"] = c.speed; v["dim"] = c.dim;
    v["hideGround"] = c.hideGround; v["hideIcon"] = c.hideIcon; v["subMenus"] = c.subMenus;
    Mod::get()->setSavedValue("menubg", v); (void)Mod::get()->saveData();
}

static ccColor3B sample(std::vector<Stop> const& st, float t) { return sampleStops(st, t); }
static CCTexture2D* gradientTex(BgCfg const& c, int W, int H) {
    std::vector<unsigned char> px((size_t)W * H * 4);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float u = x / (float)(W - 1), v = 1.f - y / (float)(H - 1);   // image rows go top->bottom
        float t = c.angle == 0 ? v : c.angle == 1 ? u : (u + v) / 2.f;
        auto col = sample(c.stops, t); auto o = px.data() + ((size_t)y * W + x) * 4;
        o[0] = col.r; o[1] = col.g; o[2] = col.b; o[3] = 255;
    }
    auto ci = new CCImage(); ci->initWithImageData(px.data(), (int)px.size(), CCImage::kFmtRawData, W, H, 8);
    auto t = new CCTexture2D(); t->initWithImage(ci); ci->release(); t->setAntiAliasTexParameters();
    t->autorelease(); return t;
}

static const char* kBgId = "menu-bg"_spr;
// a full-screen node for the configured background (nullptr = default)
static CCNode* makeBg(BgCfg const& c) {
    if (c.mode == 0) return nullptr;
    auto win = CCDirector::get()->getWinSize();
    auto root = CCNode::create(); root->setID(kBgId); root->setContentSize(win);
    if (c.mode == 1) {
        static std::string cachedPath; static Ref<CCTexture2D> cached;
        if (cachedPath != c.image || !cached) { auto t = c.image.empty() ? nullptr : workshopLoadTexture(c.image); cached = t; if (t) t->release(); cachedPath = c.image; }
        if (!cached) return nullptr;
        auto s = CCSprite::createWithTexture(cached);
        auto sz = s->getContentSize();
        s->setScale(std::max(win.width / sz.width, win.height / sz.height));   // cover
        s->setPosition(win / 2); root->addChild(s);
    } else if (c.mode == 2) {
        root->addChild(CCLayerColor::create({c.col.r, c.col.g, c.col.b, 255}, win.width, win.height));
    } else {
        auto s = CCSprite::createWithTexture(gradientTex(c, 256, 256));
        s->setScaleX(win.width / 256.f); s->setScaleY(win.height / 256.f); s->setPosition(win / 2); root->addChild(s);
    }
    if (c.dim > 0) root->addChild(CCLayerColor::create({0, 0, 0, (GLubyte)(c.dim * 2.55f)}, win.width, win.height));
    return root;
}

static void applyToMenuGame(MenuGameLayer* g) {
    auto c = load();
    if (auto old = g->getChildByID(kBgId)) old->removeFromParent();
    if (g->m_backgroundSprite) g->m_backgroundSprite->setVisible(c.mode == 0);
    if (g->m_groundLayer) g->m_groundLayer->setVisible(!c.hideGround);
    if (auto bg = makeBg(c)) g->addChild(bg, -10);
}
// other menus use GJ_gradientBG.png as a direct child sprite
static void applyToSubMenu(CCLayer* l) {
    auto c = load();
    if (auto old = l->getChildByID(kBgId)) old->removeFromParent();
    auto grad = CCTextureCache::get()->textureForKey(CCFileUtils::get()->fullPathForFilename("GJ_gradientBG.png", false).c_str());
    if (!grad || !l->getChildren()) return;
    for (auto ch : CCArrayExt<CCNode*>(l->getChildren())) {
        auto s = typeinfo_cast<CCSprite*>(ch);
        if (!s || s->getTexture() != grad) continue;
        bool custom = c.mode != 0 && c.subMenus;
        s->setVisible(!custom);
        if (custom) if (auto bg = makeBg(c)) l->addChild(bg, s->getZOrder());
        return;
    }
}

class $modify(BgMenuGame, MenuGameLayer) {
    bool init() { if (!MenuGameLayer::init()) return false; applyToMenuGame(this); return true; }
    void update(float dt) {
        static float speed = 1.f; static bool hideIcon = false; static int tick = 0;
        if (tick++ % 30 == 0) { auto c = load(); speed = c.speed; hideIcon = c.hideIcon; }   // not every frame: load() parses JSON
        MenuGameLayer::update(dt * speed);
        if (m_playerObject) m_playerObject->setVisible(!hideIcon);
    }
};
class $modify(BgSubMenu, CCLayer) {
    void onEnter() {
        CCLayer::onEnter();
        if (typeinfo_cast<CCScene*>(this->getParent()) && !typeinfo_cast<MenuLayer*>(this)) applyToSubMenu(this);
    }
};

static void refreshMenus() {
    auto sc = CCDirector::get()->getRunningScene(); if (!sc) return;
    std::function<void(CCNode*)> walk = [&](CCNode* n) {
        if (auto g = typeinfo_cast<MenuGameLayer*>(n)) { applyToMenuGame(g); return; }
        if (n->getChildren()) for (auto c : CCArrayExt<CCNode*>(n->getChildren())) walk(c);
    };
    walk(sc);
    for (auto c : CCArrayExt<CCNode*>(sc->getChildren())) if (auto l = typeinfo_cast<CCLayer*>(c); l && !typeinfo_cast<MenuLayer*>(l)) applyToSubMenu(l);
}

class BgPopup : public WPopup {
    BgCfg m_c;
    GradientEditor* m_ed = nullptr;
    void change() { save(m_c); refreshMenus(); rebuild(); }
    void rebuild() {
        clear();
        if (m_ed && m_c.mode != 3) { m_ed->removeFromParent(); m_ed = nullptr; }
        const float W = m_size.width, top = m_size.height - 48.f;
        const char* modes[] = {"Default", "Image", "Colour", "Gradient"};
        for (int i = 0; i < 4; i++) btn(modes[i], {W / 2 - 129.f + i * 86.f, top}, menu_selector(BgPopup::onMode), .5f, i, m_c.mode == i);
        float y = top - 52.f;
        if (m_c.mode == 0) text("GD's own background.", {W / 2, y}, .6f, "chatFont.fnt");
        else if (m_c.mode == 1) {
            auto nm = m_c.image.empty() ? std::string("no image yet") : pstr(u8path(m_c.image).filename());
            if (nm.size() > 24) nm = nm.substr(0, 23) + ".";
            text(nm, {W / 2, y + 14.f}, .6f, "chatFont.fnt");
            btn("Pick image", {W / 2, y - 12.f}, menu_selector(BgPopup::onPickImage), .6f);
        } else if (m_c.mode == 2) {
            swatch(m_c.col, {W / 2 - 50.f, y}, 26.f);
            btn("Pick colour", {W / 2 + 35.f, y}, menu_selector(BgPopup::onPickCol), .6f);
        } else {
            if (!m_ed) {                                 // kept alive across rebuilds: never destroyed mid-drag
                m_ed = GradientEditor::create(&m_c.stops, 290.f, [this](bool final) { m_sel = m_ed->selected(); if (final) { save(m_c); refreshMenus(); } rebuild(); });
                m_ed->setPosition({W / 2, y + 14.f}); m_mainLayer->addChild(m_ed, 4); m_ed->select(m_sel);
            } else m_ed->redraw();
            info("Gradient bar", "<cg>Drag</c> a square to move a colour stop.\n<cg>Tap the bar</c> to add a stop there (up to 8).\nStacked stops step downwards: tap the pile again to pick the next one.", {W - 22.f, y + 36.f});
            float by = y - 40.f;
            int sel = m_ed->selected(); m_sel = sel;
            swatch(m_c.stops[sel].c, {W / 2 - 128.f, by}, 20.f);
            btn("Colour", {W / 2 - 80.f, by}, menu_selector(BgPopup::onStopCol), .5f);
            btn("Delete", {W / 2 - 10.f, by}, menu_selector(BgPopup::onDelStop), .5f);
            const char* ang[] = {"Vertical", "Horizontal", "Diagonal"};
            btn(ang[m_c.angle], {W / 2 + 85.f, by}, menu_selector(BgPopup::onAngle), .5f);
            text("drag stops  |  tap the bar to add one", {W / 2, by - 22.f}, .5f, "chatFont.fnt");
        }
        // extras, always at the bottom
        float ey = 62.f;
        btn("-", {40.f, ey}, menu_selector(BgPopup::onDimDown), .5f); text(fmt::format("Dim {}%", m_c.dim), {88.f, ey}, .32f); btn("+", {136.f, ey}, menu_selector(BgPopup::onDimUp), .5f);
        btn("-", {W - 136.f, ey}, menu_selector(BgPopup::onSpdDown), .5f); text(fmt::format("Speed {:.2g}x", m_c.speed), {W - 88.f, ey}, .32f); btn("+", {W - 40.f, ey}, menu_selector(BgPopup::onSpdUp), .5f);
        btn(m_c.hideGround ? "Ground off" : "Ground on", {W / 2 - 115.f, 25.f}, menu_selector(BgPopup::onGround), .45f, 0, !m_c.hideGround);
        btn(m_c.hideIcon ? "Icon off" : "Icon on", {W / 2, 25.f}, menu_selector(BgPopup::onIcon), .45f, 0, !m_c.hideIcon);
        btn(m_c.subMenus ? "All menus" : "Main only", {W / 2 + 115.f, 25.f}, menu_selector(BgPopup::onSub), .45f, 0, m_c.subMenus);
        info("Extras", "<cy>Dim</c>: darkens the background so buttons stay readable.\n<cy>Speed</c>: how fast the menu's ground and icon move (0 = frozen).\n<cy>Ground / Icon</c>: hide the moving ground or the running icon.\n<cy>All menus</c>: also use this background on the other menus, not only the main menu.", {W / 2, 44.f});
    }
    int m_sel = 0;
    void onMode(CCObject* s) { m_c.mode = s->getTag(); change(); }
    void onPickImage(CCObject*) {
        Ref<BgPopup> self = this;
        file::FilePickOptions o; o.filters.push_back({ .description = "Images", .files = { "*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp", "*.gif" } });
        async::spawn(file::pick(file::PickMode::OpenFile, o), [self](file::PickResult r) {
            if (!r.isOk() || !r.unwrap().has_value()) return;
            self->m_c.image = std::move(r).unwrap().value().string(); self->change();
        });
    }
    void pickColour(ccColor3B start, std::function<void(ccColor3B)> f) {
        auto pop = ColorPickPopup::create(start);
        Ref<BgPopup> self = this;
        pop->setCallback([self, f](ccColor4B const& c) { f({c.r, c.g, c.b}); self->change(); });
        pop->show();
    }
    void onPickCol(CCObject*) { pickColour(m_c.col, [this](ccColor3B c) { m_c.col = c; }); }
    void onStopCol(CCObject*) { int i = m_sel; pickColour(m_c.stops[i].c, [this, i](ccColor3B c) { if (i < (int)m_c.stops.size()) m_c.stops[i].c = c; }); }
    void onDelStop(CCObject*) { if (m_c.stops.size() > 2) { m_c.stops.erase(m_c.stops.begin() + m_sel); m_sel = 0; change(); } }
    void onAngle(CCObject*) { m_c.angle = (m_c.angle + 1) % 3; change(); }
    void onDimDown(CCObject*) { m_c.dim = std::max(0, m_c.dim - 10); change(); }
    void onDimUp(CCObject*) { m_c.dim = std::min(90, m_c.dim + 10); change(); }
    void onSpdDown(CCObject*) { m_c.speed = std::max(0.f, std::round(m_c.speed * 4 - 1) / 4.f); change(); }
    void onSpdUp(CCObject*) { m_c.speed = std::min(4.f, std::round(m_c.speed * 4 + 1) / 4.f); change(); }
    void onGround(CCObject*) { m_c.hideGround = !m_c.hideGround; change(); }
    void onIcon(CCObject*) { m_c.hideIcon = !m_c.hideIcon; change(); }
    void onSub(CCObject*) { m_c.subMenus = !m_c.subMenus; change(); }
    void auditModes() { auto keep = m_c.mode; for (int i = 0; i < 4; i++) { m_c.mode = i; rebuild(); audit(fmt::format("Menu Background mode {}", i)); } m_c.mode = keep; rebuild(); }
    GRADEDIT_TOUCH_FORWARD(WPopup)
    bool init() { if (!Popup::init(360.f, 260.f)) return false; setTitle("Menu Background"); m_c = load(); rebuild(); audit("Menu Background"); return true; }
public:
    void auditModesPublic() { auditModes(); }
    static BgPopup* create() { auto r = new BgPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};
void workshopOpenMenuBg() { if (auto p = BgPopup::create()) p->show(); }
void workshopAuditMenuBg() { if (auto p = BgPopup::create()) p->auditModesPublic(); }
