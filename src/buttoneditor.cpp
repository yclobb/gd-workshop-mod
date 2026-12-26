// Button editor: move / resize / hide / recolour / fade any menu button on any screen; saved per screen and button,
// reapplied every time that screen opens. In-level touch buttons use GD's own editor (UIPOptionsLayer).
#include <Geode/Geode.hpp>
#include <Geode/modify/CCLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <windows.h>
using namespace geode::prelude;

static const char* kOverlayId = "button-editor-overlay"_spr;
static constexpr float kBar = 70.f;   // top bar: title row, info row, button row
// screens you can step through with the arrows / Left-Right keys
struct Page { const char* cls; const char* label; };
static const Page kPages[] = {{"MenuLayer", "Main menu"}, {"CreatorLayer", "Create menu"}, {"LevelSearchLayer", "Search menu"}};
static constexpr int kNumPages = 3;
static std::string g_reopenOn;            // class name of the screen to reopen the editor on once it appears
static int pageIndex(std::string const& cls) { for (int i = 0; i < kNumPages; i++) if (cls == kPages[i].cls) return i; return -1; }
static CCScene* pageScene(int i) {
    switch (i) { case 0: return MenuLayer::scene(false); case 1: return CreatorLayer::scene(); default: return LevelSearchLayer::scene(0); }
}
void workshopStartButtonEditor(CCNode* root);

// ---------- paths: "<ScreenClass>|id/id/#3" ----------
static std::string screenName(CCNode* root) { return std::string(getObjectName(root)); }
static std::string pathOf(CCNode* n, CCNode* root) {
    std::vector<std::string> seg;
    while (n && n != root) {
        auto p = n->getParent();
        if (!p) return "";
        auto id = n->getID();
        if (!id.empty()) seg.push_back(std::string(id));
        else seg.push_back("#" + std::to_string(p->getChildren() ? p->getChildren()->indexOfObject(n) : 0));
        n = p;
    }
    if (n != root) return "";
    std::string s;
    for (auto it = seg.rbegin(); it != seg.rend(); ++it) { if (!s.empty()) s += "/"; s += *it; }
    return s;
}
static CCNode* findPath(CCNode* root, std::string const& path) {
    CCNode* n = root; size_t i = 0;
    while (n && i <= path.size()) {
        size_t j = path.find('/', i); if (j == std::string::npos) j = path.size();
        auto seg = path.substr(i, j - i);
        CCNode* next = nullptr;
        if (seg.starts_with("#")) {
            int idx = utils::numFromString<int>(seg.substr(1)).unwrapOr(-1);
            if (n->getChildren() && idx >= 0 && idx < (int)n->getChildrenCount()) next = static_cast<CCNode*>(n->getChildren()->objectAtIndex(idx));
        } else next = n->getChildByID(seg);
        n = next; i = j + 1;
        if (j == path.size()) break;
    }
    return n;
}

// ---------- saved layout ----------
struct Entry { float x = 0, y = 0, scale = 1, ox = 0, oy = 0, os = 1; bool hidden = false; int r = 255, g = 255, b = 255, op = 255; };
static matjson::Value loadAll() { return Mod::get()->getSavedValue<matjson::Value>("layout", matjson::Value::object()); }
static void saveAll(matjson::Value const& v) { Mod::get()->setSavedValue("layout", v); (void)Mod::get()->saveData(); }
static Entry fromJson(matjson::Value const& v) {
    Entry e; auto F = [&](const char* k, float d) { return (float)v[k].asDouble().unwrapOr(d); };
    e.x = F("x", 0); e.y = F("y", 0); e.scale = F("scale", 1); e.ox = F("ox", 0); e.oy = F("oy", 0); e.os = F("os", 1);
    e.hidden = v["hidden"].asBool().unwrapOr(false);
    e.r = (int)v["r"].asInt().unwrapOr(255); e.g = (int)v["g"].asInt().unwrapOr(255); e.b = (int)v["b"].asInt().unwrapOr(255); e.op = (int)v["op"].asInt().unwrapOr(255);
    return e;
}
static matjson::Value toJson(Entry const& e) {
    matjson::Value v = matjson::Value::object();
    v["x"] = e.x; v["y"] = e.y; v["scale"] = e.scale; v["ox"] = e.ox; v["oy"] = e.oy; v["os"] = e.os; v["hidden"] = e.hidden;
    v["r"] = e.r; v["g"] = e.g; v["b"] = e.b; v["op"] = e.op;
    return v;
}

static void applyLooks(CCNode* item, Entry const& e, bool editing) {
    item->setPosition({e.x, e.y});
    item->setScale(e.os * e.scale);
    item->setVisible(editing || !e.hidden);
    CCNode* img = item;
    if (auto ms = typeinfo_cast<CCMenuItemSprite*>(item); ms && ms->getNormalImage()) img = ms->getNormalImage();
    if (auto rgba = typeinfo_cast<CCNodeRGBA*>(img)) { rgba->setCascadeColorEnabled(true); rgba->setCascadeOpacityEnabled(true); }
    if (auto rgba = typeinfo_cast<CCRGBAProtocol*>(img)) {
        ccColor3B col{(GLubyte)e.r, (GLubyte)e.g, (GLubyte)e.b};
        rgba->setColor(col);
        rgba->setOpacity((GLubyte)((editing && e.hidden) ? 70 : e.op));
    }
}

static void applyLayout(CCNode* root) {
    auto all = loadAll();
    auto prefix = screenName(root) + "|";
    for (auto& [k, v] : all) {
        if (!k.starts_with(prefix)) continue;
        if (auto n = findPath(root, k.substr(prefix.size()))) applyLooks(n, fromJson(v), false);
    }
}

// ---------- the edit overlay ----------
class EditOverlay : public CCLayer {
    CCNode* m_root = nullptr;
    std::vector<CCNode*> m_items;
    std::map<std::string, Entry> m_edits;
    CCNode* m_sel = nullptr;
    CCDrawNode* m_draw = nullptr;
    CCLabelBMFont* m_info = nullptr;
    struct Btn { CCRect rect; int action; };
    std::vector<Btn> m_btns;
    bool m_drag = false; CCPoint m_touch0, m_world0;

    std::string keyOf(CCNode* n) { auto p = pathOf(n, m_root); return p.empty() ? "" : screenName(m_root) + "|" + p; }
    Entry& entryFor(CCNode* n) {
        auto k = keyOf(n);
        auto it = m_edits.find(k);
        if (it != m_edits.end()) return it->second;
        Entry e; e.x = e.ox = n->getPositionX(); e.y = e.oy = n->getPositionY(); e.os = n->getScale();
        return m_edits[k] = e;
    }
    void collect(CCNode* n) {
        if (!n || n == this) return;
        if (auto mi = typeinfo_cast<CCMenuItem*>(n)) {
            if (!keyOf(n).empty() && n->getContentSize().width > 1) m_items.push_back(n);
            return;
        }
        if (auto ch = n->getChildren()) for (auto c : CCArrayExt<CCNode*>(ch)) collect(c);
    }
    CCRect worldBox(CCNode* n) {
        auto sz = n->getContentSize();
        auto a = n->convertToWorldSpace({0, 0}), b = n->convertToWorldSpace({sz.width, sz.height});
        return CCRect(std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y));
    }
    void addBtn(const char* t, float x, float y, int action, float sc = .38f) {
        auto l = CCLabelBMFont::create(t, "bigFont.fnt"); l->setScale(sc);
        auto sz = l->getScaledContentSize();
        auto bg = CCLayerColor::create({40, 120, 60, 230}, sz.width + 12.f, 22.f);
        bg->setPosition({x - (sz.width + 12.f) / 2.f, y - 11.f});
        l->setPosition({x, y});
        this->addChild(bg, 20); this->addChild(l, 21);
        m_btns.push_back({CCRect(x - (sz.width + 12.f) / 2.f, y - 11.f, sz.width + 12.f, 22.f), action});
    }
    void redraw() {
        m_draw->clear();
        for (auto n : m_items) {
            auto r = worldBox(n);
            auto k = keyOf(n);
            bool hidden = m_edits.contains(k) ? m_edits[k].hidden : false;
            ccColor4F c = n == m_sel ? ccColor4F{.2f, 1.f, .3f, 1.f} : hidden ? ccColor4F{1.f, .3f, .3f, .9f} : ccColor4F{1.f, 1.f, 1.f, .45f};
            CCPoint v[4] = {{r.getMinX(), r.getMinY()}, {r.getMaxX(), r.getMinY()}, {r.getMaxX(), r.getMaxY()}, {r.getMinX(), r.getMaxY()}};
            m_draw->drawPolygon(v, 4, {0, 0, 0, 0}, n == m_sel ? 1.5f : .7f, c);
        }
        if (m_sel) {
            auto& e = entryFor(m_sel);
            m_info->setString(fmt::format("{}   size {}%   {}   opacity {}%", std::string(m_sel->getID()).empty() ? "button" : std::string(m_sel->getID()),
                (int)std::round(e.scale * 100), e.hidden ? "HIDDEN" : "shown", (int)std::round(e.op / 2.55f)).c_str());
        } else m_info->setString("Click a button to select it, drag to move it. Green = selected, red = hidden.");
    }
    void act(int a) {
        static const ccColor3B tints[] = {{255,255,255},{255,90,90},{255,170,60},{255,240,80},{110,255,110},{90,230,255},{110,140,255},{200,120,255},{255,130,220},{90,90,90}};
        if (a == 20) { switchPage(-1); return; }
        if (a == 21) { switchPage(1); return; }
        if (a == 9) { finish(true); return; }
        if (a == 10) { finish(false); return; }
        if (a == 8) {   // reset whole screen
            auto all = loadAll(); auto prefix = screenName(m_root) + "|";
            std::vector<std::string> del; for (auto& [k, v] : all) if (k.starts_with(prefix)) del.push_back(k);
            for (auto& k : del) { if (auto n = findPath(m_root, k.substr(prefix.size()))) { auto e = fromJson(all[k]); Entry o; o.x = e.ox; o.y = e.oy; o.os = e.os; applyLooks(n, o, true); } all.erase(k); }
            for (auto& [k, e] : m_edits) if (auto n = findPath(m_root, k.substr(prefix.size()))) { Entry o; o.x = e.ox; o.y = e.oy; o.os = e.os; applyLooks(n, o, true); }
            m_edits.clear(); saveAll(all); redraw(); return;
        }
        if (!m_sel) return;
        auto& e = entryFor(m_sel);
        if (a == 1) e.scale = std::max(.2f, e.scale - .1f);
        if (a == 2) e.scale = std::min(4.f, e.scale + .1f);
        if (a == 3) e.hidden = !e.hidden;
        if (a == 4) { int i = 0; for (; i < 10; i++) if (tints[i].r == e.r && tints[i].g == e.g && tints[i].b == e.b) break; auto t = tints[(i + 1) % 10]; e.r = t.r; e.g = t.g; e.b = t.b; }
        if (a == 5) e.op = e.op > 200 ? 190 : e.op > 150 ? 128 : e.op > 100 ? 64 : 255;
        if (a == 6) { Entry o; o.x = o.ox = e.ox; o.y = o.oy = e.oy; o.os = e.os; e = o; }
        applyLooks(m_sel, e, true);
        redraw();
    }
    void finish(bool save) {
        if (save) {
            auto all = loadAll();
            for (auto& [k, e] : m_edits) all[k] = toJson(e);
            saveAll(all);
        }
        auto root = m_root;
        // put every item back to its real (non-edit) state
        for (auto& [k, e] : m_edits) {
            auto prefix = screenName(root) + "|";
            if (auto n = findPath(root, k.substr(prefix.size()))) {
                if (save) applyLooks(n, e, false);
                else { Entry o; o.x = e.ox; o.y = e.oy; o.os = e.os; applyLooks(n, o, false); }
            }
        }
        if (!save) applyLayout(root);
        CCTouchDispatcher::get()->removeDelegate(this);
        this->removeFromParent();
    }
public:
    // save, go to the next/previous screen, reopen the editor there
    void switchPage(int dir) {
        int cur = pageIndex(screenName(m_root));
        int next = ((cur < 0 ? 0 : cur) + dir + kNumPages) % kNumPages;
        finish(true);
        g_reopenOn = kPages[next].cls;
        log::info("button editor: switching to {}", kPages[next].label);
        CCDirector::get()->replaceScene(CCTransitionFade::create(.25f, pageScene(next)));
    }
private:

public:
    static EditOverlay* create(CCNode* root) { auto r = new EditOverlay(); if (r->init(root)) { r->autorelease(); return r; } delete r; return nullptr; }
    bool init(CCNode* root) {
        if (!CCLayer::init()) return false;
        m_root = root;
        this->setID(kOverlayId);
        collect(root);
        // show hidden ones ghosted so they can be unhidden
        auto all = loadAll(); auto prefix = screenName(root) + "|";
        for (auto n : m_items) { auto k = keyOf(n); if (all.contains(k)) { m_edits[k] = fromJson(all[k]); applyLooks(n, m_edits[k], true); } }
        auto win = CCDirector::get()->getWinSize();
        auto bar = CCLayerColor::create({0, 0, 0, 190}, win.width, kBar);
        bar->setPosition({0, win.height - kBar});
        this->addChild(bar, 10);
        auto title = CCLabelBMFont::create("Button editor", "goldFont.fnt");
        title->setScale(.45f); title->setAnchorPoint({0, .5f}); title->setPosition({8.f, win.height - 12.f});
        this->addChild(title, 21);
        {
            int cur = pageIndex(screenName(root));
            auto pg = CCLabelBMFont::create(cur >= 0 ? kPages[cur].label : "other screen", "bigFont.fnt");
            pg->setScale(.38f); pg->setPosition({win.width - 82.f, win.height - 14.f}); this->addChild(pg, 21);
            addBtn("<", win.width - 150.f, win.height - 14.f, 20, .45f);
            addBtn(">", win.width - 14.f, win.height - 14.f, 21, .45f);
        }
        m_info = CCLabelBMFont::create("", "chatFont.fnt"); m_info->setScale(.6f); m_info->setAnchorPoint({0, .5f});
        m_info->setPosition({8.f, win.height - 32.f});                // own row under the title, never beside it
        this->addChild(m_info, 21);
        // measured row: real label widths, shrunk until the whole row fits the screen width
        const char* names[] = {"Smaller", "Bigger", "Hide/Show", "Colour", "Fade", "Reset btn", "Reset all", "Save", "Cancel"};
        int acts[] = {1, 2, 3, 4, 5, 6, 8, 9, 10};
        const float pad = 12.f, gap = 6.f, saveGap = 16.f, avail = win.width - 16.f;
        auto rowWidth = [&](float sc, std::vector<float>& w) {
            w.clear(); float t = 0;
            for (int i = 0; i < 9; i++) { auto l = CCLabelBMFont::create(names[i], "bigFont.fnt"); l->setScale(sc); w.push_back(l->getScaledContentSize().width + pad); t += w.back(); }
            return t + gap * 8 + saveGap;
        };
        std::vector<float> w; float sc = .38f;
        for (int k = 0; k < 6 && rowWidth(sc, w) > avail; k++) sc *= (avail - 8 * gap - saveGap - 9 * pad) / (rowWidth(sc, w) - 8 * gap - saveGap - 9 * pad);
        float total = rowWidth(sc, w), x = (win.width - total) / 2.f, y = win.height - 54.f;
        for (int i = 0; i < 9; i++) { if (i == 7) x += saveGap; addBtn(names[i], x + w[i] / 2.f, y, acts[i], sc); x += w[i] + gap; }
        log::info("[layout] editor bar: width {:.0f} of {:.0f}, text scale {:.2f}", total, avail, sc);
        m_draw = CCDrawNode::create();
        this->addChild(m_draw, 5);
        CCTouchDispatcher::get()->addTargetedDelegate(this, -1000, true);
        redraw();
        log::info("button editor opened on {} with {} buttons", screenName(root), m_items.size());
        return true;
    }
    bool ccTouchBegan(CCTouch* t, CCEvent*) override {
        auto p = t->getLocation();
        for (auto& b : m_btns) if (b.rect.containsPoint(p)) { act(b.action); return true; }
        if (p.y > CCDirector::get()->getWinSize().height - kBar) return true;
        m_sel = nullptr;
        for (auto it = m_items.rbegin(); it != m_items.rend(); ++it) if (worldBox(*it).containsPoint(p)) { m_sel = *it; break; }
        if (m_sel) { entryFor(m_sel); m_drag = true; m_touch0 = p; m_world0 = m_sel->getParent()->convertToWorldSpace(m_sel->getPosition()); }
        redraw();
        return true;
    }
    void ccTouchMoved(CCTouch* t, CCEvent*) override {
        if (!m_drag || !m_sel) return;
        auto w = m_world0 + (t->getLocation() - m_touch0);
        auto lp = m_sel->getParent()->convertToNodeSpace(w);
        auto& e = entryFor(m_sel); e.x = lp.x; e.y = lp.y;
        applyLooks(m_sel, e, true);
        redraw();
    }
    void ccTouchEnded(CCTouch*, CCEvent*) override { m_drag = false; }
    void ccTouchCancelled(CCTouch*, CCEvent*) override { m_drag = false; }
};

// the screen to edit: the top-most layer of the running scene that isn't ours
static CCNode* topScreen() {
    auto scene = CCDirector::get()->getRunningScene();
    if (!scene || !scene->getChildren()) return nullptr;
    auto ch = scene->getChildren();
    for (int i = (int)ch->count() - 1; i >= 0; i--) {
        auto n = static_cast<CCNode*>(ch->objectAtIndex(i));
        if (n->getID() == kOverlayId) return nullptr;      // already editing
        if (typeinfo_cast<CCLayer*>(n) && n->isVisible()) return n;
    }
    return nullptr;
}

void workshopStartButtonEditor(CCNode* root) {
    if (!root) root = topScreen();
    if (!root) return;
    auto scene = CCDirector::get()->getRunningScene();
    if (scene->getChildByID(kOverlayId)) return;
    if (auto o = EditOverlay::create(root)) scene->addChild(o, 10000);
}

// reapply saved layouts whenever a screen (a layer directly on the scene) appears
class $modify(BELayer, CCLayer) {
    void onEnter() {
        CCLayer::onEnter();
        if (typeinfo_cast<CCScene*>(this->getParent()) && this->getID() != kOverlayId) {
            Ref<CCLayer> self = this;
            Loader::get()->queueInMainThread([self] {
                applyLayout(self);                                            // after other mods (node-ids) finish
                if (!g_reopenOn.empty() && screenName(self) == g_reopenOn) { g_reopenOn.clear(); workshopStartButtonEditor(self); }
            });
        }
    }
};

// Ctrl+Shift+E: edit the buttons of whatever screen is open (polled; GD window must be in front)
class $modify(BESched, CCScheduler) {
    void update(float dt) {
        CCScheduler::update(dt);
        static bool was = false;
        bool now = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000) && (GetAsyncKeyState('E') & 0x8000);
        if (now && !was) {
            DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            if (pid == GetCurrentProcessId()) workshopStartButtonEditor(nullptr);
        }
        was = now;
        static bool wasL = false, wasR = false;
        bool L = GetAsyncKeyState(VK_LEFT) & 0x8000, R = GetAsyncKeyState(VK_RIGHT) & 0x8000;
        if ((L && !wasL) || (R && !wasR)) {
            DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
            auto sc = CCDirector::get()->getRunningScene();
            if (pid == GetCurrentProcessId() && sc) if (auto o = typeinfo_cast<EditOverlay*>(sc->getChildByID(kOverlayId))) o->switchPage(L ? -1 : 1);
        }
        wasL = L; wasR = R;
    }
};
