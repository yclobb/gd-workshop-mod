// Chance events: rules "WHEN <trigger>, <chance>% -> <action>, then wait <cooldown>s", presets, in levels only.
#include "ui.hpp"
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/ui/TextInput.hpp>

CCTexture2D* workshopLoadTexture(std::string const& path);

struct Rule { bool on = true; int trig = 0; double chance = 5; int act = 0; float cd = 10.f; std::string img; };   // chance: any % from 0 to 100, decimals allowed
static const char* kTrig[] = {"Every second", "On jump", "On death", "On attempt start"};
static const char* kAct[] = {"Flashbang", "Jumpscare", "Screen shake", "Earthquake", "Blackout"};
static constexpr int NT = 4, NA = 5;

static std::vector<Rule> loadRules() {
    std::vector<Rule> r;
    auto v = Mod::get()->getSavedValue<matjson::Value>("rules", matjson::Value::array());
    if (v.isArray()) for (auto& o : v) r.push_back({o["on"].asBool().unwrapOr(true), (int)o["trig"].asInt().unwrapOr(0), o["chance"].asDouble().unwrapOr(5),
        (int)o["act"].asInt().unwrapOr(0), (float)o["cd"].asDouble().unwrapOr(10), o["img"].asString().unwrapOr("")});
    return r;
}
static void saveRules(std::vector<Rule> const& r) {
    auto a = matjson::Value::array();
    for (auto& x : r) { matjson::Value o = matjson::Value::object(); o["on"] = x.on; o["trig"] = x.trig; o["chance"] = x.chance; o["act"] = x.act; o["cd"] = x.cd; o["img"] = x.img; a.push(o); }
    Mod::get()->setSavedValue("rules", a); (void)Mod::get()->saveData();
}

// ---------- actions ----------
class ShakeNode : public CCNode {
public:
    Ref<CCNode> target; CCPoint home; float t = 0, dur = .4f, amp = 6.f;
    static ShakeNode* create(CCNode* tg, float dur, float amp) { auto n = new ShakeNode(); n->init(); n->autorelease(); n->target = tg; n->home = tg->getPosition(); n->dur = dur; n->amp = amp; n->scheduleUpdate(); return n; }
    void update(float dt) override {
        t += dt;
        if (t >= dur || !target) { if (target) target->setPosition(home); removeFromParent(); return; }
        float k = amp * (1.f - t / dur);
        target->setPosition(home + ccp(utils::random::generate(-1.f, 1.f) * k, utils::random::generate(-1.f, 1.f) * k));
    }
};
static std::map<std::string, Ref<CCTexture2D>> g_texCache;
static void runEvent(Rule const& r) {
    auto scene = CCDirector::get()->getRunningScene(); if (!scene) return;
    auto win = CCDirector::get()->getWinSize();
    log::info("chance event: {}", kAct[r.act]);
    switch (r.act) {
    case 0: case 4: {   // flashbang (white, slow fade) / blackout (black)
        auto l = CCLayerColor::create(r.act == 0 ? ccColor4B{255, 255, 255, 255} : ccColor4B{0, 0, 0, 255}, win.width, win.height);
        scene->addChild(l, 9000);
        l->runAction(CCSequence::create(CCDelayTime::create(r.act == 0 ? .25f : .8f), CCFadeOut::create(r.act == 0 ? 1.8f : .6f), CCRemoveSelf::create(), nullptr));
        break; }
    case 1: {           // jumpscare
        CCTexture2D* tex = nullptr;
        if (!r.img.empty()) {
            auto& c = g_texCache[r.img];
            if (!c) { auto t = workshopLoadTexture(r.img); c = t; if (t) t->release(); }
            tex = c;
        }
        CCNode* n;
        if (tex) { auto s = CCSprite::createWithTexture(tex); auto sz = s->getContentSize(); s->setScale(std::max(win.width / sz.width, win.height / sz.height) * .9f); n = s; }
        else { auto l = CCLabelBMFont::create("BOO", "bigFont.fnt"); l->setScale(3.f); l->setColor({255, 30, 30}); n = l; }
        n->setPosition(win / 2); scene->addChild(n, 9001);
        float s0 = n->getScale();
        n->setScale(s0 * .6f);
        n->runAction(CCSequence::create(CCEaseOut::create(CCScaleTo::create(.08f, s0), 2.f), CCDelayTime::create(.55f), CCFadeOut::create(.2f), CCRemoveSelf::create(), nullptr));
        FMODAudioEngine::get()->playEffect("explode_11.ogg");
        scene->addChild(ShakeNode::create(scene, .35f, 10.f), 0);
        break; }
    case 2: if (auto pl = PlayLayer::get()) scene->addChild(ShakeNode::create(pl, .4f, 6.f)); break;
    case 3: if (auto pl = PlayLayer::get()) scene->addChild(ShakeNode::create(pl, 1.6f, 14.f)); break;
    }
}

// ---------- runtime ----------
static std::vector<Rule> g_rules; static std::vector<double> g_ready; static double g_clock = 0; static float g_secAcc = 0;
static void reloadRuntime() { g_rules = loadRules(); g_ready.assign(g_rules.size(), 0); }
static void fire(int trig) {
    if (!PlayLayer::get() || safeMode()) return;
    for (size_t i = 0; i < g_rules.size(); i++) {
        auto& r = g_rules[i];
        if (!r.on || r.trig != trig || g_clock < g_ready[i]) continue;
        if (utils::random::generate(0.0, 100.0) < r.chance) { g_ready[i] = g_clock + r.cd; runEvent(r); }
    }
}
class $modify(EvPlay, PlayLayer) {
    bool init(GJGameLevel* l, bool noObjects) { reloadRuntime(); g_clock = 0; return PlayLayer::init(l, noObjects); }
    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        g_clock += dt; g_secAcc += dt;
        while (g_secAcc >= 1.f) { g_secAcc -= 1.f; fire(0); }
    }
    void destroyPlayer(PlayerObject* p, GameObject* o) {
        bool was = p && p->m_isDead;
        PlayLayer::destroyPlayer(p, o);
        if (p && p->m_isDead && !was) fire(2);
    }
    void resetLevel() { PlayLayer::resetLevel(); fire(3); }
};
class $modify(EvPlayer, PlayerObject) {
    bool pushButton(PlayerButton b) { bool r = PlayerObject::pushButton(b); if (b == PlayerButton::Jump && PlayLayer::get() && this == PlayLayer::get()->m_player1) fire(1); return r; }
};

// ---------- UI ----------
static std::string fmtChance(double c) { auto s = fmt::format("{:.4f}", c); while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); return s; }
// type an exact chance, e.g. 0.05
class ChancePopup : public Popup {
    TextInput* m_in = nullptr; std::function<void(double)> m_cb;
    bool init(double cur, std::function<void(double)> cb) {
        if (!Popup::init(240.f, 140.f)) return false;
        setTitle("Chance (0-100 %)"); m_cb = std::move(cb);
        m_in = TextInput::create(150.f, "e.g. 0.05"); m_in->setCommonFilter(CommonFilter::Float); m_in->setString(fmtChance(cur));
        m_in->setPosition({120.f, 75.f}); m_mainLayer->addChild(m_in);
        auto spr = ButtonSprite::create("OK"); spr->setScale(.7f);
        auto b = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ChancePopup::onOk));
        b->setPosition(m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace({120.f, 30.f}))); m_buttonMenu->addChild(b);
        return true;
    }
    void onOk(CCObject*) {
        double v = std::clamp(utils::numFromString<double>(m_in->getString()).unwrapOr(0.0), 0.0, 100.0);
        auto cb = m_cb; onClose(nullptr); if (cb) cb(v);
    }
public:
    static ChancePopup* create(double cur, std::function<void(double)> cb) { auto r = new ChancePopup(); if (r->init(cur, std::move(cb))) { r->autorelease(); return r; } delete r; return nullptr; }
};

class EventsPopup : public WPopup {
    std::vector<Rule> m_r; int m_page = 0;
    void change() { saveRules(m_r); reloadRuntime(); rebuild(); }
    void rebuild() {
        clear();
        text("Presets:", {40.f, 232.f}, .35f);
        const char* pre[] = {"Flashbang", "Jumpscare", "Shaky jumps", "Quake"};
        for (int i = 0; i < 4; i++) btn(pre[i], {120.f + i * 92.f, 232.f}, menu_selector(EventsPopup::onPreset), .5f, i);
        btn("+ Empty rule", {75.f, 200.f}, menu_selector(EventsPopup::onAdd), .5f);
        int per = 3, pages = std::max(1, (int)(m_r.size() + per - 1) / per);
        m_page = std::clamp(m_page, 0, pages - 1);
        if (m_r.empty()) text("No rules yet: tap a preset.", {220.f, 110.f}, .4f);
        for (int i = 0; i < per; i++) {
            int idx = m_page * per + i; if (idx >= (int)m_r.size()) break;
            auto& r = m_r[idx]; float y = 160.f - i * 52.f;
            btn(r.on ? "ON" : "OFF", {30.f, y}, menu_selector(EventsPopup::onToggle), .5f, idx, r.on);
            btn(kTrig[r.trig], {120.f, y + 10.f}, menu_selector(EventsPopup::onTrig), .45f, idx);
            btn(kAct[r.act], {255.f, y + 10.f}, menu_selector(EventsPopup::onAct), .45f, idx);
            btn("Test", {345.f, y + 10.f}, menu_selector(EventsPopup::onTest), .45f, idx);
            btn("X", {400.f, y + 10.f}, menu_selector(EventsPopup::onDel), .5f, idx);
            btn("-", {75.f, y - 13.f}, menu_selector(EventsPopup::onChDown), .45f, idx);
            btn(fmt::format("{}%", fmtChance(r.chance)), {125.f, y - 13.f}, menu_selector(EventsPopup::onChType), .42f, idx);
            btn("+", {175.f, y - 13.f}, menu_selector(EventsPopup::onChUp), .45f, idx);
            btn("-", {215.f, y - 13.f}, menu_selector(EventsPopup::onCdDown), .45f, idx);
            text(fmt::format("wait {}s", (int)r.cd), {262.f, y - 13.f}, .3f);
            btn("+", {308.f, y - 13.f}, menu_selector(EventsPopup::onCdUp), .45f, idx);
            if (r.act == 1) btn(r.img.empty() ? "Image..." : "Image ok", {370.f, y - 13.f}, menu_selector(EventsPopup::onImg), .4f, idx, !r.img.empty());
        }
        if (pages > 1) { btn("<", {20.f, 60.f}, menu_selector(EventsPopup::onPrev), .6f); btn(">", {410.f, 60.f}, menu_selector(EventsPopup::onNext), .6f);
            text(fmt::format("{}/{}", m_page + 1, pages), {215.f, 14.f}, .3f); }
        text("Runs only while playing a level. 'wait' = cooldown after it fires.", {215.f, 28.f}, .5f, "chatFont.fnt");
    }
    void onPreset(CCObject* s) {
        Rule r;
        switch (s->getTag()) { case 0: r = {true, 0, 2, 0, 20.f}; break; case 1: r = {true, 2, 15, 1, 5.f}; break; case 2: r = {true, 1, 10, 2, 1.f}; break; default: r = {true, 0, 1, 3, 30.f}; }
        m_r.push_back(r); m_page = 999; change();
    }
    void onAdd(CCObject*) { m_r.push_back(Rule{}); m_page = 999; change(); }
    Rule& R(CCObject* s) { return m_r[s->getTag()]; }
    void onToggle(CCObject* s) { R(s).on = !R(s).on; change(); }
    void onTrig(CCObject* s) { R(s).trig = (R(s).trig + 1) % NT; change(); }
    void onAct(CCObject* s) { R(s).act = (R(s).act + 1) % NA; change(); }
    void onTest(CCObject* s) { runEvent(R(s)); }
    void onDel(CCObject* s) { m_r.erase(m_r.begin() + s->getTag()); change(); }
    static double step(double c, bool up) { return up ? (c >= 10 ? 5 : c >= 1 ? 1 : c >= .1 ? .1 : .01) : (c > 10 ? 5 : c > 1 ? 1 : c > .1 ? .1 : .01); }
    void onChDown(CCObject* s) { auto& c = R(s).chance; c = std::max(0.0, std::round((c - step(c, false)) * 1e4) / 1e4); change(); }
    void onChUp(CCObject* s) { auto& c = R(s).chance; c = std::min(100.0, std::round((c + step(c, true)) * 1e4) / 1e4); change(); }
    void onChType(CCObject* s) {
        int i = s->getTag(); Ref<EventsPopup> self = this;
        ChancePopup::create(m_r[i].chance, [self, i](double v) { if (i < (int)self->m_r.size()) { self->m_r[i].chance = v; self->change(); } })->show();
    }
    void onCdDown(CCObject* s) { auto& c = R(s).cd; c = std::max(0.f, c > 10 ? c - 5 : c - 1); change(); }
    void onCdUp(CCObject* s) { auto& c = R(s).cd; c = std::min(300.f, c >= 10 ? c + 5 : c + 1); change(); }
    void onPrev(CCObject*) { m_page--; rebuild(); }
    void onNext(CCObject*) { m_page++; rebuild(); }
    void onImg(CCObject* s) {
        int i = s->getTag(); Ref<EventsPopup> self = this;
        file::FilePickOptions o; o.filters.push_back({ .description = "Images", .files = { "*.png", "*.jpg", "*.jpeg", "*.webp", "*.gif", "*.bmp" } });
        async::spawn(file::pick(file::PickMode::OpenFile, o), [self, i](file::PickResult r) {
            if (!r.isOk() || !r.unwrap().has_value() || i >= (int)self->m_r.size()) return;
            self->m_r[i].img = std::move(r).unwrap().value().string(); self->change();
        });
    }
    bool init() { if (!Popup::init(430.f, 280.f)) return false; setTitle("Chance Events"); m_r = loadRules(); rebuild(); audit("Chance Events"); return true; }
public:
    void auditFull() { auto keep = m_r; m_r = {Rule{true, 3, 100, 1, 300.f}, Rule{true, 1, 5, 2, 1.f}, Rule{true, 2, 15, 1, 5.f, "x"}, Rule{}}; rebuild(); audit("Chance Events (4 rules)"); m_r = keep; rebuild(); }
public:
    static EventsPopup* create() { auto r = new EventsPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};
void workshopOpenEvents() { if (auto p = EventsPopup::create()) p->show(); }
void workshopAuditEvents() { if (auto p = EventsPopup::create()) p->auditFull(); }
