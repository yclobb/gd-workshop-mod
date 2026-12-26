// Image Icon v3 (local use only): an image is your icon COLOUR. Every colour layer = its grey texture x the image,
// outline (dark parts) recoloured with a chosen colour/opacity. Pick image -> crop square -> page 2 outline -> Use.
#include <Geode/Geode.hpp>
#include <Geode/modify/GJGarageLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/SimplePlayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/CharacterColorPage.hpp>
#include <Geode/utils/base64.hpp>
#include <Geode/ui/TextInput.hpp>
#include "ui.hpp"
#include <Geode/utils/file.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/ui/ColorPickPopup.hpp>
#include <fstream>
#include <filesystem>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <windows.h>
#include <wincodec.h>
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

using namespace geode::prelude;

static std::filesystem::path u8p(std::string const& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

// Decode any image Windows can read (png, jpg, webp, bmp, gif, tiff, ico; heic/avif with codecs) to straight RGBA.
static bool wicDecode(std::filesystem::path const& file, std::vector<unsigned char>& rgba, int& w, int& h) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    IWICImagingFactory* f = nullptr; IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICBitmapSource* conv = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
        SUCCEEDED(f->CreateDecoderFromFilename(file.wstring().c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(dec->GetFrame(0, &fr)) &&
        SUCCEEDED(WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, fr, &conv))) {
        UINT uw = 0, uh = 0; conv->GetSize(&uw, &uh);
        if (uw && uh && uw <= 8192 && uh <= 8192) {
            rgba.resize((size_t)uw * uh * 4);
            if (SUCCEEDED(conv->CopyPixels(nullptr, uw * 4, (UINT)rgba.size(), rgba.data()))) { w = (int)uw; h = (int)uh; ok = true; }
        }
    }
    if (conv) conv->Release(); if (fr) fr->Release(); if (dec) dec->Release(); if (f) f->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}


// ---------- the source image: straight RGBA pixels + a texture for the crop screen ----------
struct Img {
    std::vector<unsigned char> px; int w = 0, h = 0; CCTexture2D* tex = nullptr;
    ~Img() { if (tex) tex->release(); }
};

static std::shared_ptr<Img> loadImg(std::string const& path) {
    auto im = std::make_shared<Img>();
    if (!wicDecode(u8p(path), im->px, im->w, im->h)) {      // fallback: cocos' decoder
        auto bytes = file::readBinary(asp::fs::Path(path)).unwrapOrDefault();
        std::vector<unsigned char> data(bytes.begin(), bytes.end());
        auto ci = new CCImage();
        if (data.empty() || !ci->initWithImageData(data.data(), (int)data.size()) || ci->getBitsPerComponent() != 8) { ci->release(); return nullptr; }
        im->w = ci->getWidth(); im->h = ci->getHeight();
        auto d = ci->getData(); bool alpha = ci->hasAlpha();
        im->px.resize((size_t)im->w * im->h * 4);
        for (int i = 0; i < im->w * im->h; i++) {
            im->px[i * 4 + 0] = d[i * (alpha ? 4 : 3) + 0]; im->px[i * 4 + 1] = d[i * (alpha ? 4 : 3) + 1];
            im->px[i * 4 + 2] = d[i * (alpha ? 4 : 3) + 2]; im->px[i * 4 + 3] = alpha ? d[i * 4 + 3] : 255;
        }
        ci->release();
    }
    auto ci = new CCImage();
    bool ok = ci->initWithImageData(im->px.data(), (int)im->px.size(), CCImage::kFmtRawData, im->w, im->h, 8);
    if (ok) { im->tex = new CCTexture2D(); ok = im->tex->initWithImage(ci); }
    ci->release();
    if (!ok) return nullptr;
    im->tex->setAntiAliasTexParameters();
    return im;
}

// ---------- everything a fill needs ----------
struct Params {
    std::shared_ptr<Img> img;
    float cx = 0, cy = 0, cs = 0;      // crop square, image pixels, top-left origin
    ccColor3B oc = {0, 0, 0};          // outline colour
    float oo = 1.f;                    // outline opacity 0..1
    bool u1 = true, u2 = false, uG = false;   // which colour channels use the image
    bool t1 = false, t2 = false, tG = false;  // which colour channels are transparent (only the outline stays)
    int gen = 0;
};

static Params g_live;                  // the saved setup
static bool g_liveLoaded = false;
static int g_gen = 1;

static bool enabled() { return Mod::get()->getSettingValue<bool>("enabled"); }

static void loadLive() {
    if (g_liveLoaded) return;
    g_liveLoaded = true;
    auto m = Mod::get();
    auto p = m->getSavedValue<std::string>("path", "");
    if (!p.empty()) g_live.img = loadImg(p);
    if (!p.empty() && !g_live.img) log::warn("could not load saved image {}", p);
    g_live.cx = m->getSavedValue<int>("x", 0); g_live.cy = m->getSavedValue<int>("y", 0); g_live.cs = m->getSavedValue<int>("s", 0);
    g_live.oc = {(GLubyte)m->getSavedValue<int>("ocr", 0), (GLubyte)m->getSavedValue<int>("ocg", 0), (GLubyte)m->getSavedValue<int>("ocb", 0)};
    g_live.oo = m->getSavedValue<int>("oo", 100) / 100.f;
    g_live.u1 = m->getSavedValue<bool>("img1", true); g_live.u2 = m->getSavedValue<bool>("img2", false); g_live.uG = m->getSavedValue<bool>("imgG", false);
    g_live.t1 = m->getSavedValue<bool>("clr1", false); g_live.t2 = m->getSavedValue<bool>("clr2", false); g_live.tG = m->getSavedValue<bool>("clrG", false);
    g_live.gen = g_gen;
}

static Params const* live() {
    loadLive();
    if (!enabled()) return nullptr;
    bool anyImg = g_live.img && g_live.cs > 0 && (g_live.u1 || g_live.u2 || g_live.uG);
    if (!anyImg && !(g_live.t1 || g_live.t2 || g_live.tG)) return nullptr;
    return &g_live;
}

// ---------- which sprites are colour layers of YOUR icons ----------
struct FrameKey {
    CCTexture2D* tex; int x, y, w, h; bool rot;
    bool operator==(FrameKey const& o) const { return tex == o.tex && x == o.x && y == o.y && w == o.w && h == o.h && rot == o.rot; }
};
struct FrameKeyHash { size_t operator()(FrameKey const& k) const {
    return std::hash<void*>()(k.tex) ^ ((size_t)k.x * 73856093) ^ ((size_t)k.y * 19349663) ^ ((size_t)k.w * 83492791) ^ ((size_t)k.h * 2654435761u) ^ k.rot; } };
static FrameKey keyOf(CCTexture2D* t, CCRect r, bool rot) {
    return { t, (int)std::round(r.origin.x * 4), (int)std::round(r.origin.y * 4), (int)std::round(r.size.width * 4), (int)std::round(r.size.height * 4), rot };
}
static FrameKey keyOf(CCSprite* s) { return keyOf(s->getTexture(), s->getTextureRect(), s->isTextureRectRotated()); }

static std::unordered_map<FrameKey, std::string, FrameKeyHash> g_names;
static std::unordered_set<CCTexture2D*> g_scanned;
static std::string frameName(CCSprite* s) {
    auto k = keyOf(s);
    if (auto it = g_names.find(k); it != g_names.end()) return it->second;
    if (!g_scanned.contains(k.tex)) {
        g_scanned.insert(k.tex);
        for (auto [name, f] : CCDictionaryExt<std::string, CCSpriteFrame*>(CCSpriteFrameCache::sharedSpriteFrameCache()->m_pSpriteFrames)) {
            if (f->getTexture() == k.tex) g_names[keyOf(k.tex, f->getRect(), f->isRotated())] = name;
        }
        if (auto it = g_names.find(k); it != g_names.end()) return it->second;
    }
    return "";
}

static int selectedFor(std::string const& prefix) {
    auto gm = GameManager::get();
    if (prefix == "player_ball_") return gm->getPlayerBall();
    if (prefix == "player_") return gm->getPlayerFrame();
    if (prefix == "ship_") return gm->getPlayerShip();
    if (prefix == "bird_") return gm->getPlayerBird();
    if (prefix == "dart_") return gm->getPlayerDart();
    if (prefix == "robot_") return gm->getPlayerRobot();
    if (prefix == "spider_") return gm->getPlayerSpider();
    if (prefix == "swing_") return gm->getPlayerSwing();
    if (prefix == "jetpack_") return gm->getPlayerJetpack();
    return -1;
}

// 1 = colour-1 layer, 2 = colour-2 layer, 0 = leave alone (glow, dome/extra, other people's icons, not an icon)
static int layerOf(std::string const& n) {
    static const char* prefixes[] = {"player_ball_", "player_", "ship_", "bird_", "dart_", "robot_", "spider_", "swing_", "jetpack_"};
    for (auto p : prefixes) {
        if (!n.starts_with(p)) continue;
        size_t i = strlen(p); int id = 0; bool any = false;
        while (i < n.size() && isdigit((unsigned char)n[i])) { id = id * 10 + (n[i] - '0'); i++; any = true; }
        if (!any || id != selectedFor(p)) return 0;
        if (n.find("glow") != std::string::npos) return 3;
        if (n.find("extra") != std::string::npos || n.find("_3_00") != std::string::npos) return 0;
        if (n.find("_2_00") != std::string::npos) return 2;
        return n.ends_with("_001.png") ? 1 : 0;
    }
    return 0;
}
static bool clearOf(Params const& p, int layer) { return (layer == 1 && p.t1) || (layer == 2 && p.t2) || (layer == 3 && p.tG); }
static bool fills(Params const& p, int layer) {
    return clearOf(p, layer) || (p.img && p.cs > 0 && ((layer == 1 && p.u1) || (layer == 2 && p.u2) || (layer == 3 && p.uG)));
}

// ---------- baking ----------
struct Baked { CCSpriteFrame* orig; CCSpriteFrame* baked; int gen; };
static std::unordered_map<CCTexture2D*, Baked*> g_bakedByTex;        // baked texture -> entry (all bakes, live or preview)
struct BakeKey { FrameKey f; int ox, oy, rw, rh; bool operator==(BakeKey const& o) const { return f == o.f && ox == o.ox && oy == o.oy && rw == o.rw && rh == o.rh; } };
struct BakeKeyHash { size_t operator()(BakeKey const& k) const { return FrameKeyHash()(k.f) ^ ((size_t)k.ox * 2246822519u) ^ ((size_t)k.oy * 3266489917u) ^ ((size_t)k.rw * 668265263u) ^ ((size_t)k.rh * 374761393u); } };
static std::unordered_map<BakeKey, Baked*, BakeKeyHash> g_cache;     // live bakes only

static bool isFilledSprite(CCSprite* s) { return s && g_bakedByTex.contains(s->getTexture()); }

// the original (unbaked) frame currently represented by s
static CCSpriteFrame* origFrame(CCSprite* s) {
    if (auto it = g_bakedByTex.find(s->getTexture()); it != g_bakedByTex.end()) return it->second->orig;
    return s->displayFrame();
}

// mapping: which part of the image this layer shows. A filled layer whose PARENT is also filled (secondary on primary)
// takes its piece from the same image placed over the parent, so both colours read as one picture.
struct Map { CCPoint origin; CCSize ref; };
static Map mapFor(CCSprite* s, CCSize own) {
    auto par = typeinfo_cast<CCSprite*>(s->getParent());
    if (par && isFilledSprite(par) && std::abs(s->getScaleX() - 1.f) < .01f && std::abs(s->getScaleY() - 1.f) < .01f && std::abs(s->getRotation()) < .01f) {
        auto ap = s->getAnchorPoint(); auto pos = s->getPosition();
        return { ccp(pos.x - ap.x * own.width, pos.y - ap.y * own.height), par->getContentSize() };
    }
    return { ccp(0, 0), own };
}

static CCSpriteFrame* bakeFrame(CCSpriteFrame* f, Map const& m, Params const& p, bool clear) {
    float csf = CC_CONTENT_SCALE_FACTOR();
    auto sz = f->getOriginalSize();
    int pw = std::max(1, (int)std::ceil(sz.width)), ph = std::max(1, (int)std::ceil(sz.height));
    auto rt = CCRenderTexture::create(pw, ph);
    if (!rt) return nullptr;
    auto layer = CCSprite::createWithSpriteFrame(f);
    layer->setPosition({pw / 2.f, ph / 2.f});
    rt->beginWithClear(0, 0, 0, 0);
    layer->visit();
    rt->end();
    auto im = rt->newCCImage(true);                         // premultiplied, top row first
    int iw = im->getWidth(), ih = im->getHeight();
    auto d = im->getData();
    std::vector<unsigned char> out((size_t)iw * ih * 4);
    static Img none; none.w = none.h = 1; if (none.px.empty()) none.px.assign(4, 0);
    auto& src = clear ? none : *p.img;
    float side = std::max(m.ref.width, m.ref.height);
    float ox = m.origin.x - (m.ref.width - side) / 2.f, oy = m.origin.y - (m.ref.height - side) / 2.f;
    float ocr = p.oc.r / 255.f, ocg = p.oc.g / 255.f, ocb = p.oc.b / 255.f;
    for (int y = 0; y < ih; y++) {
        float Py = oy + (ih - y - .5f) / csf;               // point y (up) in the reference square
        float v = 1.f - Py / side;
        int sy = clear ? 0 : std::clamp((int)(p.cy + v * p.cs), 0, src.h - 1);
        for (int x = 0; x < iw; x++) {
            auto q = d + ((size_t)y * iw + x) * 4;
            float A = q[3] / 255.f;
            auto o = out.data() + ((size_t)y * iw + x) * 4;
            if (A <= 0.f) { o[0] = o[1] = o[2] = o[3] = 0; continue; }
            float L = std::min(1.f, std::max({q[0], q[1], q[2]}) / 255.f / A);   // grey level of the layer (1 = fill, 0 = outline)
            float Px = ox + (x + .5f) / csf;
            int sx = clear ? 0 : std::clamp((int)(p.cx + Px / side * p.cs), 0, src.w - 1);
            auto c = src.px.data() + ((size_t)sy * src.w + sx) * 4;
            float ia = c[3] / 255.f;
            float keep = L + (1.f - L) * (1.f - p.oo);     // how much image shows
            float ol = (1.f - L) * p.oo;                   // how much outline colour
            float r = c[0] / 255.f * keep + ocr * ol, g = c[1] / 255.f * keep + ocg * ol, b = c[2] / 255.f * keep + ocb * ol;
            float a = A * (ia * keep + ol);                // see-through image areas stay see-through, outline stays
            if (a > 1.f) a = 1.f;
            o[0] = (unsigned char)std::round(std::min(1.f, r) * a * 255.f); o[1] = (unsigned char)std::round(std::min(1.f, g) * a * 255.f);
            o[2] = (unsigned char)std::round(std::min(1.f, b) * a * 255.f); o[3] = (unsigned char)std::round(a * 255.f);
        }
    }
    im->release();
    auto ci = new CCImage();
    bool ok = ci->initWithImageData(out.data(), (int)out.size(), CCImage::kFmtRawData, iw, ih, 8);
    auto bt = new CCTexture2D();
    ok = ok && bt->initWithImage(ci);
    ci->release();
    if (!ok) { bt->release(); return nullptr; }
    bt->setAntiAliasTexParameters();
    auto bf = CCSpriteFrame::createWithTexture(bt, CCRect(0, 0, bt->getContentSize().width, bt->getContentSize().height));  // getContentSize is already in points
    bt->release();
    return bf;
}

static const ccBlendFunc kPremult = {GL_ONE, GL_ONE_MINUS_SRC_ALPHA};

// p == nullptr: undo any fill. useCache: live sprites (cached per frame+mapping); preview bakes are throwaway.
static void fillSprite(CCSprite* s, Params const* p, bool useCache) {
    if (auto it = g_bakedByTex.find(s->getTexture()); it != g_bakedByTex.end()) {
        if (p && it->second->gen == p->gen) {
            auto c = s->getColor();
            if (c.r != 255 || c.g != 255 || c.b != 255) s->setColor({255, 255, 255});
            if (s->getBlendFunc().src != GL_ONE) s->setBlendFunc(kPremult);
            return;
        }
        s->setDisplayFrame(it->second->orig);
        s->setBlendFunc(kPremult);
    }
    if (!p) return;
    int layer = layerOf(frameName(s));
    if (!layer || !fills(*p, layer)) return;
    auto f = s->displayFrame();
    if (!f) return;
    auto m = mapFor(s, f->getOriginalSize());
    BakeKey bk{ keyOf(s), (int)std::round(m.origin.x * 4), (int)std::round(m.origin.y * 4), (int)std::round(m.ref.width * 4), (int)std::round(m.ref.height * 4) };
    Baked* e = nullptr;
    if (useCache) if (auto it = g_cache.find(bk); it != g_cache.end() && it->second->gen == p->gen) e = it->second;
    if (!e) {
        auto t0 = std::chrono::steady_clock::now();
        auto bf = bakeFrame(f, m, *p, clearOf(*p, layer));
        float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
        log::info("[bake] {} took {:.1f} ms{}", frameName(s), ms, PlayLayer::get() ? " (in a level)" : "");
        // a bake stalls this frame; don't let the stall become one huge physics step (icon jumps / spawns off)
        if (useCache && PlayLayer::get() && setting("join-fix")) CCDirector::get()->setNextDeltaTimeZero(true);
        if (!bf) return;
        e = new Baked{ f, bf, p->gen };
        f->retain(); bf->retain();
        g_bakedByTex[bf->getTexture()] = e;
        if (useCache) g_cache[bk] = e;                      // (old entries stay alive while sprites may use them)
    }
    s->setDisplayFrame(e->baked);
    s->setBlendFunc(kPremult);
    s->setColor({255, 255, 255});
}

static void checkSettings() {
    static std::string last;
    auto sig = fmt::format("{}", enabled());
    if (sig != last) { if (!last.empty()) { g_gen++; g_live.gen = g_gen; } last = sig; }
}

static void fillTree(CCNode* n, Params const* p, bool useCache, std::unordered_set<CCNode*> const& skip = {}) {
    if (!n || skip.contains(n)) return;
    if (auto s = typeinfo_cast<CCSprite*>(n)) fillSprite(s, p, useCache);      // parents first: children map onto them
    if (auto ch = n->getChildren()) for (auto c : CCArrayExt<CCNode*>(ch)) fillTree(c, p, useCache, skip);
}
static void fillLive(CCNode* n, std::unordered_set<CCNode*> const& skip = {}) { checkSettings(); fillTree(n, live(), true, skip); }

// The image IS the colour: a filled sprite must never be tinted, whether GD calls setColor on it or a parent's
// colour cascades down. (Resetting once per update fought GD's own per-frame colouring -> flashing tint.)
#include <Geode/modify/CCSprite.hpp>
class $modify(PINoTint, CCSprite) {
    void setColor(ccColor3B const& c) {
        if (g_bakedByTex.contains(this->getTexture())) { CCSprite::setColor({255, 255, 255}); return; }
        CCSprite::setColor(c);
    }
    void updateDisplayedColor(ccColor3B const& parent) {
        if (g_bakedByTex.contains(this->getTexture())) { CCSprite::updateDisplayedColor({255, 255, 255}); return; }
        CCSprite::updateDisplayedColor(parent);
    }
};

// ---------- in levels (every frame, all gamemodes) ----------
void workshopPmApply(PlayerObject* p);   // colors.cpp
// Level-join fix: fill + colour both players while the level is still loading, so the first drawn frame already
// has the image and the custom colours, and the bake never lands inside the first physics step.
static void prefillPlayers(PlayLayer* pl, const char* why) {
    if (!setting("join-fix")) return;
    auto t0 = std::chrono::steady_clock::now();
    for (auto p : {pl->m_player1, pl->m_player2}) if (p) {
        workshopPmApply(p);
        fillLive(p, {p->m_iconSpriteWhitener, p->m_vehicleSpriteWhitener});
    }
    CCDirector::get()->setNextDeltaTimeZero(true);
    log::info("[join-fix] {}: players filled before the first frame in {:.1f} ms", why,
        std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count());
}
#include <Geode/modify/PlayLayer.hpp>
class $modify(PIJoin, PlayLayer) {
    void setupHasCompleted() { PlayLayer::setupHasCompleted(); prefillPlayers(this, "level loaded"); }
    void resetLevel() { PlayLayer::resetLevel(); prefillPlayers(this, "respawn"); }
};
// Robot and spider parts are drawn by a CCSpriteBatchNode in levels. A batch node draws every child from ITS OWN
// texture, so a part switched to a baked image texture shows the wrong piece of the icon sheet (user report: "only renders
// outline", robot/spider only). While the image is on, move the robot/spider sprite out of the batch node into a
// plain node that copies the batch node's transform and visibility every frame.
// GD (2.2091, open-source-gd-project PlayerObject.cpp): createRobot() makes the batch node from the icon's texture;
// toggleRobotMode adds it to m_mainLayer on entering robot mode and REMOVES it on leaving; a new icon = a new batch node.
// So: the holder lives in m_mainLayer, is shown only while the batch node is attached, and drops any sprite GD replaced.
static void unbatch(PlayerObject* pl, CCSpriteBatchNode* bn, CCSprite* spr, const char* id, bool move) {
    auto ml = pl->m_mainLayer;
    if (!ml) return;
    auto holder = ml->getChildByID(id);
    if (holder) {
        std::vector<CCNode*> stale;
        for (auto c : CCArrayExt<CCNode*>(holder->getChildren())) if (c != spr) stale.push_back(c);
        for (auto c : stale) c->removeFromParentAndCleanup(true);       // GD rebuilt the robot: no ghost copy
    }
    bool active = bn && bn->getParent() == ml;                          // in robot/spider mode right now
    if (!active) { if (holder) holder->setVisible(false); return; }
    if (move && spr && spr->getParent() == bn) {
        if (!holder) { holder = CCNode::create(); holder->setID(id); ml->addChild(holder, bn->getZOrder()); }
        spr->retain(); bn->removeChild(spr, false); holder->addChild(spr); spr->release();   // removeChild clears the batch link
        log::info("[img] {} moved out of its batch node", id);
    }
    if (holder) {
        holder->setPosition(bn->getPosition()); holder->setScaleX(bn->getScaleX()); holder->setScaleY(bn->getScaleY());
        holder->setRotation(bn->getRotation()); holder->setVisible(bn->isVisible()); holder->setAnchorPoint(bn->getAnchorPoint());
        if (holder->getZOrder() != bn->getZOrder()) ml->reorderChild(holder, bn->getZOrder());
    }
}
class $modify(PIPlayer, PlayerObject) {
    void update(float dt) {
        PlayerObject::update(dt);
        bool on = live() != nullptr;   // move only while the image is on; once moved, keep following GD's mode switches
        unbatch(this, m_robotBatchNode, m_robotSprite, "ws-robot", on);
        unbatch(this, m_spiderBatchNode, m_spiderSprite, "ws-spider", on);
        fillLive(this, {m_iconSpriteWhitener, m_vehicleSpriteWhitener});
    }
};

// ---------- menus / icon kit ----------
static bool g_inPreview = false;
class $modify(PISimple, SimplePlayer) {
    void updatePlayerFrame(int id, IconType type) { SimplePlayer::updatePlayerFrame(id, type); if (!g_inPreview) fillLive(this); }
    void setColor(ccColor3B const& c) { SimplePlayer::setColor(c); if (!g_inPreview) fillLive(this); }
    void updateColors() { SimplePlayer::updateColors(); if (!g_inPreview) fillLive(this); }
};

static void refreshEverywhere() {
    auto scene = CCDirector::get()->getRunningScene();
    if (!scene) return;
    std::function<void(CCNode*)> walk = [&](CCNode* n) {
        if (auto sp = typeinfo_cast<SimplePlayer*>(n)) { sp->updateColors(); return; }
        if (auto ch = n->getChildren()) for (auto c : CCArrayExt<CCNode*>(ch)) walk(c);
    };
    walk(scene);
}

static void refreshColorPage();
// ---------- crop + outline popup ----------
class IconPopup : public Popup {
protected:
    Params m_p;
    float m_d = 1; CCPoint m_tl;
    CCDrawNode* m_draw = nullptr;
    CCLabelBMFont* m_info = nullptr; CCLabelBMFont* m_ooLabel = nullptr;
    CCNode* m_previewHolder = nullptr;
    CCLayerColor* m_ocSwatch = nullptr;
    std::vector<CCNode*> m_page1, m_page2;
    int m_mode = 0; CCPoint m_last; double m_lastPreview = 0; int m_page = 1;

    CCPoint at(CCPoint popupPt) { return m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace(popupPt)); }
    CCMenuItemSpriteExtra* addBtn(const char* text, CCPoint pos, SEL_MenuHandler sel, float scale, std::vector<CCNode*>* page) {
        auto spr = ButtonSprite::create(text);
        spr->setScale(scale);
        auto b = CCMenuItemSpriteExtra::create(spr, this, sel);
        b->setPosition(at(pos));
        m_buttonMenu->addChild(b);
        if (page) page->push_back(b);
        return b;
    }
    template <class T> T* add(T* n, CCPoint pos, std::vector<CCNode*>* page, int z = 2) {
        n->setPosition(pos); m_mainLayer->addChild(n, z); if (page) page->push_back(n); return n;
    }

    int m_channel = -1;
    bool init(std::string path, std::shared_ptr<Img> img, int channel) {
        m_channel = channel;
        if (!Popup::init(420.f, 280.f)) return false;
        this->setTitle("Image Icon");
        m_p.img = img;
        auto m = Mod::get();
        bool same = m->getSavedValue<std::string>("path", "") == path && m->getSavedValue<int>("s", 0) > 0;
        if (same) { m_p.cx = m->getSavedValue<int>("x", 0); m_p.cy = m->getSavedValue<int>("y", 0); m_p.cs = m->getSavedValue<int>("s", 0); }
        else { m_p.cs = (float)std::min(img->w, img->h); m_p.cx = (img->w - m_p.cs) / 2.f; m_p.cy = (img->h - m_p.cs) / 2.f; }
        m_p.oc = {(GLubyte)m->getSavedValue<int>("ocr", 0), (GLubyte)m->getSavedValue<int>("ocg", 0), (GLubyte)m->getSavedValue<int>("ocb", 0)};
        m_p.oo = m->getSavedValue<int>("oo", 100) / 100.f;
        loadLive();
        m_p.u1 = g_live.u1; m_p.u2 = g_live.u2; m_p.uG = g_live.uG;
        if (m_channel == 0) m_p.u1 = true; else if (m_channel == 1) m_p.u2 = true; else if (m_channel == 2) m_p.uG = true;
        if (!(m_p.u1 || m_p.u2 || m_p.uG)) m_p.u1 = true;
        m_p.gen = -1;
        m_path = path;

        // page 1: crop
        float csf = CC_CONTENT_SCALE_FACTOR();
        CCPoint c = {140.f, 130.f}; CCSize area = {240.f, 190.f};
        auto spr = CCSprite::createWithTexture(img->tex);
        auto cs = spr->getContentSize();
        float k = std::min(area.width / cs.width, area.height / cs.height);
        spr->setScale(k);
        add(spr, c, &m_page1, 1);
        m_d = k * cs.width / img->w;                        // display units per image pixel
        m_tl = ccp(c.x - img->w * m_d / 2.f, c.y + img->h * m_d / 2.f);
        (void)csf;
        m_draw = add(CCDrawNode::create(), ccp(0, 0), &m_page1, 5);
        auto hint = CCLabelBMFont::create("drag inside = move    green corner = resize", "chatFont.fnt");
        hint->setScale(.5f);
        add(hint, ccp(140.f, 22.f), &m_page1);
        m_info = CCLabelBMFont::create("", "bigFont.fnt"); m_info->setScale(.28f);
        add(m_info, ccp(340.f, 120.f), &m_page1);
        addBtn("-", {310.f, 92.f}, menu_selector(IconPopup::onSmaller), .65f, &m_page1);
        addBtn("+", {370.f, 92.f}, menu_selector(IconPopup::onBigger), .65f, &m_page1);
        addBtn("Outline >", {340.f, 58.f}, menu_selector(IconPopup::onPage2), .5f, &m_page1);

        // page 2: outline
        auto t2 = CCLabelBMFont::create("Outline colour", "goldFont.fnt"); t2->setScale(.6f);
        add(t2, ccp(140.f, 225.f), &m_page2);
        ccColor3B sw[] = {{0,0,0},{255,255,255},{255,40,40},{255,150,0},{255,230,0},{60,220,60},{0,220,255},{40,90,255},{160,60,255},{255,90,200}};
        for (int i = 0; i < 10; i++) {
            auto lc = CCLayerColor::create({sw[i].r, sw[i].g, sw[i].b, 255}, 26.f, 26.f);
            auto holder = CCNode::create(); holder->setContentSize({26.f, 26.f}); holder->addChild(lc);
            auto b = CCMenuItemSpriteExtra::create(holder, this, menu_selector(IconPopup::onSwatch));
            b->setTag(i);
            b->setPosition(at(ccp(48.f + (i % 5) * 46.f, 185.f - (i / 5) * 40.f)));
            m_buttonMenu->addChild(b); m_page2.push_back(b);
            m_sw[i] = sw[i];
        }
        addBtn("Custom...", {140.f, 108.f}, menu_selector(IconPopup::onCustom), .5f, &m_page2);
        m_ocSwatch = CCLayerColor::create({0, 0, 0, 255}, 18.f, 18.f);
        add(m_ocSwatch, ccp(196.f, 99.f), &m_page2);
        m_ooLabel = CCLabelBMFont::create("", "bigFont.fnt"); m_ooLabel->setScale(.35f);
        add(m_ooLabel, ccp(140.f, 70.f), &m_page2);
        addBtn("-", {70.f, 42.f}, menu_selector(IconPopup::onOoDown), .6f, &m_page2);
        addBtn("+", {210.f, 42.f}, menu_selector(IconPopup::onOoUp), .6f, &m_page2);
        addBtn("< Crop", {340.f, 58.f}, menu_selector(IconPopup::onPage1), .5f, &m_page2);

        // both pages
        auto pl = CCLabelBMFont::create("your icon", "chatFont.fnt"); pl->setScale(.55f);
        add(pl, ccp(340.f, 240.f), nullptr);
        m_previewHolder = add(CCNode::create(), ccp(340.f, 185.f), nullptr);
        addBtn("Use", {340.f, 25.f}, menu_selector(IconPopup::onSave), .6f, nullptr);

        setPage(1);
        redraw(); refreshPreview();
        return true;
    }
    ccColor3B m_sw[10];
    std::string m_path;

    void setPage(int pg) {
        m_page = pg;
        for (auto n : m_page1) n->setVisible(pg == 1);
        for (auto n : m_page2) n->setVisible(pg == 2);
        updateOutlineUi();
    }
    void onPage1(CCObject*) { setPage(1); }
    void onPage2(CCObject*) { setPage(2); }

    void updateOutlineUi() {
        m_ocSwatch->setColor(m_p.oc);
        m_ooLabel->setString(fmt::format("Opacity {}%", (int)std::round(m_p.oo * 100)).c_str());
    }

    void clampSq() {
        float mx = (float)std::min(m_p.img->w, m_p.img->h);
        m_p.cs = std::clamp(m_p.cs, std::min(8.f, mx), mx);
        m_p.cx = std::clamp(m_p.cx, 0.f, m_p.img->w - m_p.cs);
        m_p.cy = std::clamp(m_p.cy, 0.f, m_p.img->h - m_p.cs);
    }

    void redraw() {
        clampSq();
        float d = m_d; int W = m_p.img->w, H = m_p.img->h;
        CCPoint a = {m_tl.x + m_p.cx * d, m_tl.y - m_p.cy * d};
        CCPoint b = {a.x + m_p.cs * d, a.y - m_p.cs * d};
        CCPoint iTL = m_tl, iBR = {m_tl.x + W * d, m_tl.y - H * d};
        m_draw->clear();
        ccColor4F shade = {0, 0, 0, .55f}, none = {0, 0, 0, 0}, green = {.2f, 1.f, .3f, 1.f};
        auto rect = [&](CCPoint p, CCPoint q, ccColor4F fill, float bw, ccColor4F bc) {
            if (std::abs(q.x - p.x) < .5f || std::abs(q.y - p.y) < .5f) return;
            CCPoint v[4] = {{p.x, p.y}, {q.x, p.y}, {q.x, q.y}, {p.x, q.y}};
            m_draw->drawPolygon(v, 4, fill, bw, bc);
        };
        rect(iTL, {iBR.x, a.y}, shade, 0, none);
        rect({iTL.x, b.y}, iBR, shade, 0, none);
        rect({iTL.x, a.y}, {a.x, b.y}, shade, 0, none);
        rect({b.x, a.y}, {iBR.x, b.y}, shade, 0, none);
        rect(a, b, none, .8f, green);
        m_draw->drawDot(b, 5.f, green);
        m_info->setString(fmt::format("{} x {} px", (int)m_p.cs, (int)m_p.cs).c_str());
    }

    // the preview is a real icon kit cube (your selected one), filled with the settings on screen right now
    void refreshPreview() {
        m_previewHolder->removeAllChildren();
        auto gm = GameManager::get();
        g_inPreview = true;
        auto sp = SimplePlayer::create(gm->getPlayerFrame());
        sp->updatePlayerFrame(gm->getPlayerFrame(), IconType::Cube);
        sp->setColor(gm->colorForIdx(gm->getPlayerColor()));
        sp->setSecondColor(gm->colorForIdx(gm->getPlayerColor2()));
        g_inPreview = false;
        clampSq();
        m_p.gen = -(++m_previewGen);
        fillTree(sp, &m_p, false);
        sp->setScale(1.6f);
        m_previewHolder->addChild(sp);
        m_lastPreview = (double)clock() / CLOCKS_PER_SEC;
    }
    int m_previewGen = 0;

    bool ccTouchBegan(CCTouch* t, CCEvent* e) override {
        if (m_page != 1) return Popup::ccTouchBegan(t, e);
        auto p = m_mainLayer->convertToNodeSpace(t->getLocation());
        float d = m_d; int W = m_p.img->w, H = m_p.img->h;
        bool inImg = p.x >= m_tl.x && p.x <= m_tl.x + W * d && p.y <= m_tl.y && p.y >= m_tl.y - H * d;
        CCPoint b = {m_tl.x + (m_p.cx + m_p.cs) * d, m_tl.y - (m_p.cy + m_p.cs) * d};
        if (ccpDistance(p, b) < 14.f) { m_mode = 2; m_last = p; return true; }
        if (inImg) {
            float px = (p.x - m_tl.x) / d, py = (m_tl.y - p.y) / d;
            if (!(px >= m_p.cx && px <= m_p.cx + m_p.cs && py >= m_p.cy && py <= m_p.cy + m_p.cs)) { m_p.cx = px - m_p.cs / 2; m_p.cy = py - m_p.cs / 2; redraw(); }
            m_mode = 1; m_last = p; return true;
        }
        return Popup::ccTouchBegan(t, e);
    }
    void ccTouchMoved(CCTouch* t, CCEvent* e) override {
        if (!m_mode) { Popup::ccTouchMoved(t, e); return; }
        auto p = m_mainLayer->convertToNodeSpace(t->getLocation());
        float dx = (p.x - m_last.x) / m_d, dy = (m_last.y - p.y) / m_d;
        m_last = p;
        if (m_mode == 1) { m_p.cx += dx; m_p.cy += dy; } else { m_p.cs += (dx + dy) / 2.f; }
        redraw();
        if ((double)clock() / CLOCKS_PER_SEC - m_lastPreview > .12) refreshPreview();
    }
    void ccTouchEnded(CCTouch* t, CCEvent* e) override {
        if (!m_mode) { Popup::ccTouchEnded(t, e); return; }
        m_mode = 0; refreshPreview();
    }
    void ccTouchCancelled(CCTouch* t, CCEvent* e) override {
        if (!m_mode) { Popup::ccTouchCancelled(t, e); return; }
        m_mode = 0; refreshPreview();
    }

    void resizeBy(float f) {
        float cx = m_p.cx + m_p.cs / 2, cy = m_p.cy + m_p.cs / 2;
        m_p.cs *= f; clampSq(); m_p.cx = cx - m_p.cs / 2; m_p.cy = cy - m_p.cs / 2; redraw(); refreshPreview();
    }
    void onSmaller(CCObject*) { resizeBy(.9f); }
    void onBigger(CCObject*) { resizeBy(1.f / .9f); }
    void onSwatch(CCObject* s) { m_p.oc = m_sw[static_cast<CCNode*>(s)->getTag()]; updateOutlineUi(); refreshPreview(); }
    void onOoDown(CCObject*) { m_p.oo = std::max(0.f, std::round(m_p.oo * 10 - 1) / 10.f); updateOutlineUi(); refreshPreview(); }
    void onOoUp(CCObject*) { m_p.oo = std::min(1.f, std::round(m_p.oo * 10 + 1) / 10.f); updateOutlineUi(); refreshPreview(); }
    void onCustom(CCObject*) {
        auto pop = ColorPickPopup::create(m_p.oc);
        Ref<IconPopup> self = this;
        pop->setCallback([self](ccColor4B const& c) { self->m_p.oc = {c.r, c.g, c.b}; self->updateOutlineUi(); self->refreshPreview(); });
        pop->show();
    }

    void onSave(CCObject*) {
        clampSq();
        auto m = Mod::get();
        m->setSavedValue<std::string>("path", m_path);
        m->setSavedValue<int>("x", (int)std::round(m_p.cx)); m->setSavedValue<int>("y", (int)std::round(m_p.cy)); m->setSavedValue<int>("s", (int)std::round(m_p.cs));
        m->setSavedValue<int>("ocr", m_p.oc.r); m->setSavedValue<int>("ocg", m_p.oc.g); m->setSavedValue<int>("ocb", m_p.oc.b);
        m->setSavedValue<int>("oo", (int)std::round(m_p.oo * 100));
        m->setSavedValue<bool>("img1", m_p.u1); m->setSavedValue<bool>("img2", m_p.u2); m->setSavedValue<bool>("imgG", m_p.uG);
        g_live.u1 = m_p.u1; g_live.u2 = m_p.u2; g_live.uG = m_p.uG;
        m->setSettingValue<bool>("enabled", true);
        (void)m->saveData();                                // write now, not only when GD exits
        g_live.img = m_p.img; g_live.cx = std::round(m_p.cx); g_live.cy = std::round(m_p.cy); g_live.cs = std::round(m_p.cs);
        g_live.oc = m_p.oc; g_live.oo = m_p.oo; g_liveLoaded = true;
        g_gen++; g_live.gen = g_gen;
        log::info("image icon set: {} crop {},{} size {} outline {},{},{} {}%", m_path, (int)m_p.cx, (int)m_p.cy, (int)m_p.cs, m_p.oc.r, m_p.oc.g, m_p.oc.b, (int)(m_p.oo * 100));
        refreshEverywhere();
        refreshColorPage();
        this->onClose(nullptr);
    }
    void onOff(CCObject*) {
        Mod::get()->setSettingValue<bool>("enabled", false);
        g_gen++; g_live.gen = g_gen;
        refreshEverywhere();
        this->onClose(nullptr);
    }

public:
    static IconPopup* create(std::string path, std::shared_ptr<Img> img, int channel = -1) {
        auto ret = new IconPopup();
        if (ret->init(path, img, channel)) { ret->autorelease(); return ret; }
        delete ret;
        return nullptr;
    }
};

// ===================== presets =====================
static std::string sanitize(std::string n) {
    std::string o; for (unsigned char c : n) o += (isalnum(c) || c == ' ' || c == '-' || c == '_') ? (char)c : '_';
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o.empty() ? "preset" : o.substr(0, 40);
}
static std::filesystem::path presetDir(const char* kind) {
    auto d = u8p((Mod::get()->getSaveDir() / "presets" / kind).string());
    std::error_code ec; std::filesystem::create_directories(d, ec); return d;
}
static std::string pathStr(std::filesystem::path const& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }
static std::string readAll(std::filesystem::path const& p) { return readFile(p); }
static bool writeAll(std::filesystem::path const& p, std::string const& d) { return writeFile(p, d); }

static void reloadLive() { auto keep = g_live; g_live = Params{}; g_liveLoaded = false; loadLive(); g_gen++; g_live.gen = g_gen; (void)keep; }

// current image colour -> json (image file embedded)
static std::optional<matjson::Value> currentImgcol(std::string const& name) {
    auto m = Mod::get();
    auto path = m->getSavedValue<std::string>("path", "");
    if (path.empty()) return std::nullopt;
    auto bytes = readAll(u8p(path));
    if (bytes.empty()) return std::nullopt;
    matjson::Value v = matjson::Value::object();
    v["type"] = "imgcol"; v["name"] = name;
    v["x"] = m->getSavedValue<int>("x", 0); v["y"] = m->getSavedValue<int>("y", 0); v["s"] = m->getSavedValue<int>("s", 0);
    v["ocr"] = m->getSavedValue<int>("ocr", 0); v["ocg"] = m->getSavedValue<int>("ocg", 0); v["ocb"] = m->getSavedValue<int>("ocb", 0);
    v["oo"] = m->getSavedValue<int>("oo", 100);
    auto ext = u8p(path).extension().string(); v["ext"] = ext.empty() ? ".png" : ext;
    v["image"] = utils::base64::encode(std::string_view(bytes));
    return v;
}
static bool applyImgcol(matjson::Value const& v) {
    auto img64 = v["image"].asString().unwrapOr("");
    auto bytes = utils::base64::decodeString(img64);
    if (img64.empty() || !bytes) return false;
    auto dir = u8p((Mod::get()->getSaveDir() / "images").string());
    std::error_code ec; std::filesystem::create_directories(dir, ec);
    auto file = dir / u8p(sanitize(v["name"].asString().unwrapOr("img")) + "_" + std::to_string(time(nullptr)) + v["ext"].asString().unwrapOr(".png"));
    if (!writeAll(file, bytes.unwrap())) return false;
    auto m = Mod::get();
    m->setSavedValue<std::string>("path", pathStr(file));
    for (auto k : {"x", "y", "s", "ocr", "ocg", "ocb", "oo"}) m->setSavedValue<int>(k, (int)v[k].asInt().unwrapOr(k == std::string("oo") ? 100 : 0));
    (void)m->saveData();
    reloadLive();
    return g_live.img != nullptr;
}
static matjson::Value currentSet(std::string const& name) {
    auto gm = GameManager::get();
    matjson::Value v = matjson::Value::object();
    v["type"] = "iconset"; v["name"] = name;
    v["cube"] = gm->getPlayerFrame(); v["ship"] = gm->getPlayerShip(); v["ball"] = gm->getPlayerBall(); v["ufo"] = gm->getPlayerBird();
    v["wave"] = gm->getPlayerDart(); v["robot"] = gm->getPlayerRobot(); v["spider"] = gm->getPlayerSpider(); v["swing"] = gm->getPlayerSwing();
    v["jetpack"] = gm->getPlayerJetpack();
    v["col1"] = gm->getPlayerColor(); v["col2"] = gm->getPlayerColor2(); v["glowcol"] = gm->getPlayerGlowColor(); v["glow"] = gm->getPlayerGlow();
    loadLive();
    v["clr1"] = g_live.t1; v["clr2"] = g_live.t2; v["clrG"] = g_live.tG;
    v["img1"] = g_live.u1 && g_live.img != nullptr; v["img2"] = g_live.u2 && g_live.img != nullptr; v["imgG"] = g_live.uG && g_live.img != nullptr;
    if (auto ic = currentImgcol(name)) v["imgcol"] = *ic;
    return v;
}
static void applySet(matjson::Value const& v) {
    auto gm = GameManager::get();
    auto I = [&](const char* k, int d) { return (int)v[k].asInt().unwrapOr(d); };
    gm->setPlayerFrame(I("cube", gm->getPlayerFrame())); gm->setPlayerShip(I("ship", gm->getPlayerShip()));
    gm->setPlayerBall(I("ball", gm->getPlayerBall())); gm->setPlayerBird(I("ufo", gm->getPlayerBird()));
    gm->setPlayerDart(I("wave", gm->getPlayerDart())); gm->setPlayerRobot(I("robot", gm->getPlayerRobot()));
    gm->setPlayerSpider(I("spider", gm->getPlayerSpider())); gm->setPlayerSwing(I("swing", gm->getPlayerSwing()));
    gm->setPlayerJetpack(I("jetpack", gm->getPlayerJetpack()));
    gm->setPlayerColor(I("col1", gm->getPlayerColor())); gm->setPlayerColor2(I("col2", gm->getPlayerColor2()));
    gm->m_playerGlowColor = I("glowcol", gm->getPlayerGlowColor());
    gm->setPlayerGlow(v["glow"].asBool().unwrapOr(gm->getPlayerGlow()));
    if (v.contains("imgcol")) applyImgcol(v["imgcol"]);
    auto m = Mod::get();
    m->setSavedValue<bool>("img1", v["img1"].asBool().unwrapOr(false));
    m->setSavedValue<bool>("img2", v["img2"].asBool().unwrapOr(false));
    m->setSavedValue<bool>("imgG", v["imgG"].asBool().unwrapOr(false));
    for (auto k : {"clr1", "clr2", "clrG"}) m->setSavedValue<bool>(k, v[k].asBool().unwrapOr(false));
    (void)m->saveData();
    reloadLive();
}
static std::vector<std::filesystem::path> listPresets(const char* kind) {
    std::vector<std::filesystem::path> r; std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(presetDir(kind), ec)) if (e.is_regular_file()) r.push_back(e.path());
    std::sort(r.begin(), r.end());
    return r;
}
static std::filesystem::path freeName(const char* kind, std::string const& name, const char* ext) {
    auto base = sanitize(name); auto p = presetDir(kind) / u8p(base + ext);
    for (int i = 2; std::filesystem::exists(p); i++) p = presetDir(kind) / u8p(base + " " + std::to_string(i) + ext);
    return p;
}

static void refreshColorPage();

// ---------- tiny name prompt ----------
class NamePopup : public Popup {
    TextInput* m_input = nullptr;
    std::function<void(std::string)> m_cb;
    bool init(std::string title, std::string def, std::function<void(std::string)> cb) {
        if (!Popup::init(260.f, 140.f)) return false;
        this->setTitle(title);
        m_cb = std::move(cb);
        m_input = TextInput::create(200.f, "name");
        m_input->setString(def);
        m_input->setPosition({130.f, 75.f});
        m_mainLayer->addChild(m_input);
        auto spr = ButtonSprite::create("Save"); spr->setScale(.7f);
        auto b = CCMenuItemSpriteExtra::create(spr, this, menu_selector(NamePopup::onOk));
        b->setPosition(m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace({130.f, 30.f})));
        m_buttonMenu->addChild(b);
        return true;
    }
    void onOk(CCObject*) { auto n = m_input->getString(); auto cb = m_cb; this->onClose(nullptr); if (cb) cb(n.empty() ? "preset" : n); }
public:
    static NamePopup* create(std::string title, std::string def, std::function<void(std::string)> cb) {
        auto r = new NamePopup(); if (r->init(title, def, std::move(cb))) { r->autorelease(); return r; } delete r; return nullptr;
    }
};

static void pickImageThenCrop(int channel) {
    file::FilePickOptions opts;
    opts.filters.push_back({ .description = "Images", .files = { "*.png", "*.jpg", "*.jpeg", "*.webp", "*.bmp", "*.gif", "*.tif", "*.tiff", "*.ico", "*.heic", "*.avif", "*.jfif" } });
    opts.filters.push_back({ .description = "All files", .files = { "*.*" } });
    async::spawn(file::pick(file::PickMode::OpenFile, opts), [channel](file::PickResult r) {
        if (!r.isOk()) { FLAlertLayer::create("Image Colour", r.unwrapErr(), "OK")->show(); return; }
        auto v = std::move(r).unwrap();
        if (!v.has_value()) return;
        std::string path = v.value().string();
        auto img = loadImg(path);
        if (!img) { FLAlertLayer::create("Image Colour", "Couldn't read that image format.", "OK")->show(); return; }
        if (auto p = IconPopup::create(path, img, channel)) p->show();
    });
}

// ---------- the image menu: page 1 image colours, page 2 icon sets ----------
class ImageMenu : public Popup {
    int m_channel = 0, m_tab = 0, m_page = 0;
    std::vector<CCNode*> m_dyn;
    std::vector<std::filesystem::path> m_list;

    CCPoint at(CCPoint p) { return m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace(p)); }
    CCMenuItemSpriteExtra* btn(const char* text, CCPoint pos, SEL_MenuHandler sel, float sc, int tag = 0) {
        auto spr = ButtonSprite::create(text); spr->setScale(sc);
        auto b = CCMenuItemSpriteExtra::create(spr, this, sel);
        b->setPosition(at(pos)); b->setTag(tag);
        m_buttonMenu->addChild(b); m_dyn.push_back(b); return b;
    }
    void label(std::string t, CCPoint pos, float sc, const char* font = "bigFont.fnt") {
        auto l = CCLabelBMFont::create(t.c_str(), font); l->setScale(sc); l->setPosition(pos);
        m_mainLayer->addChild(l, 3); m_dyn.push_back(l);
    }
    const char* kind() { return m_tab == 0 ? "images" : "sets"; }
    const char* ext() { return m_tab == 0 ? ".imgcol" : ".iconset"; }

    void rebuild() {
        for (auto n : m_dyn) n->removeFromParent();
        m_dyn.clear();
        btn(m_tab == 0 ? "> Images <" : "Images", {95.f, 214.f}, menu_selector(ImageMenu::onTab0), .6f);
        btn(m_tab == 1 ? "> Icon sets <" : "Icon sets", {245.f, 214.f}, menu_selector(ImageMenu::onTab1), .6f);
        if (m_tab == 0) {
            btn("New", {58.f, 178.f}, menu_selector(ImageMenu::onNew), .65f);
            btn("Edit", {138.f, 178.f}, menu_selector(ImageMenu::onEdit), .65f);
            btn("Save", {218.f, 178.f}, menu_selector(ImageMenu::onMake), .65f);
            btn("Import", {300.f, 178.f}, menu_selector(ImageMenu::onImport), .65f);
        } else {
            btn("Save current", {115.f, 178.f}, menu_selector(ImageMenu::onMake), .65f);
            btn("Import", {265.f, 178.f}, menu_selector(ImageMenu::onImport), .65f);
        }
        m_list = listPresets(kind());
        int per = 4, pages = std::max(1, (int)(m_list.size() + per - 1) / per);
        m_page = std::clamp(m_page, 0, pages - 1);
        if (m_list.empty()) label(m_tab == 0 ? "no image presets yet" : "no icon sets yet", {170.f, 95.f}, .4f);
        for (int i = 0; i < per; i++) {
            int idx = m_page * per + i;
            if (idx >= (int)m_list.size()) break;
            float y = 140.f - i * 32.f;
            auto nm = m_list[idx].stem().u8string();
            std::string name(nm.begin(), nm.end()); if (name.size() > 12) name = name.substr(0, 11) + ".";
            label(name, {82.f, y}, .4f);
            btn("Use", {190.f, y}, menu_selector(ImageMenu::onUse), .6f, idx);
            btn("Export", {252.f, y}, menu_selector(ImageMenu::onExport), .6f, idx);
            btn("X", {312.f, y}, menu_selector(ImageMenu::onDelete), .6f, idx);
        }
        if (pages > 1) {
            btn("<", {22.f, 92.f}, menu_selector(ImageMenu::onPrev), .7f);
            btn(">", {318.f, 92.f}, menu_selector(ImageMenu::onNext), .7f);
            label(fmt::format("{}/{}", m_page + 1, pages), {170.f, 14.f}, .35f);
        }
    }
    void onTab0(CCObject*) { m_tab = 0; m_page = 0; rebuild(); }
    void onTab1(CCObject*) { m_tab = 1; m_page = 0; rebuild(); }
    void onPrev(CCObject*) { m_page--; rebuild(); }
    void onNext(CCObject*) { m_page++; rebuild(); }
    void onNew(CCObject*) { int ch = m_channel; this->onClose(nullptr); pickImageThenCrop(ch); }
    void onEdit(CCObject*) {
        auto path = Mod::get()->getSavedValue<std::string>("path", "");
        auto img = path.empty() ? nullptr : loadImg(path);
        if (!img) { pickImageThenCrop(m_channel); this->onClose(nullptr); return; }
        int ch = m_channel; this->onClose(nullptr);
        if (auto p = IconPopup::create(path, img, ch)) p->show();
    }
    void onMake(CCObject*) {
        Ref<ImageMenu> self = this;
        int tab = m_tab;
        NamePopup::create(tab == 0 ? "Image preset name" : "Icon set name", tab == 0 ? "my image" : "my set", [self, tab](std::string n) {
            matjson::Value v;
            if (tab == 0) {
                auto ic = currentImgcol(n);
                if (!ic) { FLAlertLayer::create("Image Colour", "Set up an image first (New image).", "OK")->show(); return; }
                v = *ic;
            } else v = currentSet(n);
            writeAll(freeName(tab == 0 ? "images" : "sets", n, tab == 0 ? ".imgcol" : ".iconset"), v.dump());
            self->rebuild();
        })->show();
    }
    void onImport(CCObject*) {
        Ref<ImageMenu> self = this;
        file::FilePickOptions opts;
        opts.filters.push_back({ .description = "Image Colour presets", .files = { "*.imgcol", "*.iconset" } });
        async::spawn(file::pick(file::PickMode::OpenFile, opts), [self](file::PickResult r) {
            if (!r.isOk() || !r.unwrap().has_value()) return;
            auto src = u8p(std::move(r).unwrap().value().string());
            auto v = matjson::parse(readAll(src));
            if (!v) { FLAlertLayer::create("Image Colour", "That file isn't a preset.", "OK")->show(); return; }
            auto t = v.unwrap()["type"].asString().unwrapOr("");
            if (t != "imgcol" && t != "iconset") { FLAlertLayer::create("Image Colour", "That file isn't a preset.", "OK")->show(); return; }
            bool img = t == "imgcol";
            auto stem = src.stem().u8string();
            writeAll(freeName(img ? "images" : "sets", v.unwrap()["name"].asString().unwrapOr(std::string(stem.begin(), stem.end())), img ? ".imgcol" : ".iconset"), v.unwrap().dump());
            self->m_tab = img ? 0 : 1; self->rebuild();
        });
    }
    void onUse(CCObject* s) {
        int idx = static_cast<CCNode*>(s)->getTag();
        if (idx >= (int)m_list.size()) return;
        auto v = matjson::parse(readAll(m_list[idx]));
        if (!v) return;
        if (m_tab == 0) {
            if (!applyImgcol(v.unwrap())) { FLAlertLayer::create("Image Colour", "Couldn't load that preset's image.", "OK")->show(); return; }
            auto m = Mod::get();                                    // using an image preset puts it on the channel you're editing
            const char* k = m_channel == 1 ? "img2" : m_channel == 2 ? "imgG" : "img1";
            m->setSavedValue<bool>(k, true); (void)m->saveData(); reloadLive();
        } else applySet(v.unwrap());
        refreshColorPage();
        refreshEverywhere();
    }
    void onExport(CCObject* s) {
        int idx = static_cast<CCNode*>(s)->getTag();
        if (idx >= (int)m_list.size()) return;
        auto src = m_list[idx];
        file::FilePickOptions opts;
        opts.defaultPath = asp::fs::Path(pathStr(src.filename()));
        opts.filters.push_back({ .description = "Preset", .files = { std::string("*") + src.extension().string() } });
        async::spawn(file::pick(file::PickMode::SaveFile, opts), [src](file::PickResult r) {
            if (!r.isOk() || !r.unwrap().has_value()) return;
            auto dst = u8p(std::move(r).unwrap().value().string());
            if (dst.extension() != src.extension()) dst += src.extension();
            bool ok = writeAll(dst, readAll(src));
            FLAlertLayer::create("Image Colour", ok ? "Exported." : "Couldn't write that file.", "OK")->show();
        });
    }
    void onDelete(CCObject* s) {
        int idx = static_cast<CCNode*>(s)->getTag();
        if (idx >= (int)m_list.size()) return;
        auto p = m_list[idx];
        Ref<ImageMenu> self = this;
        auto nm = p.stem().u8string();
        createQuickPopup("Delete preset", fmt::format("Delete <cy>{}</c>?", std::string(nm.begin(), nm.end())), "Cancel", "Delete", [self, p](FLAlertLayer*, bool yes) {
            if (!yes) return; std::error_code ec; std::filesystem::remove(p, ec); self->rebuild();
        });
    }
    bool init(int channel) {
        m_channel = channel;
        if (!Popup::init(340.f, 262.f)) return false;
        this->setTitle(channel == 1 ? "Image Colour (Col 2)" : channel == 2 ? "Image Colour (Glow)" : "Image Colour (Col 1)");
        rebuild();
        auditLayout(fmt::format("Image menu tab {}", m_tab), m_mainLayer, m_buttonMenu, m_size);
        return true;
    }
public:
    void auditTabs() { for (int t = 0; t < 2; t++) { m_tab = t; rebuild(); auditLayout(fmt::format("Image menu tab {}", t), m_mainLayer, m_buttonMenu, m_size); } m_tab = 0; rebuild(); }
    static ImageMenu* create(int channel) { auto r = new ImageMenu(); if (r->init(channel)) { r->autorelease(); return r; } delete r; return nullptr; }
};

// ---------- the swatch on GD's colour page ----------
static CharacterColorPage* g_colorPage = nullptr;
static bool chanOn(int mode) { loadLive(); return mode == 1 ? g_live.u2 : mode == 2 ? g_live.uG : g_live.u1; }
static bool clearOn(int mode) { loadLive(); return mode == 1 ? g_live.t2 : mode == 2 ? g_live.tG : g_live.t1; }
// what = 0 colour, 1 image, 2 transparent
static void setChanState(int mode, int what) {
    loadLive();
    (mode == 1 ? g_live.u2 : mode == 2 ? g_live.uG : g_live.u1) = what == 1;
    (mode == 1 ? g_live.t2 : mode == 2 ? g_live.tG : g_live.t1) = what == 2;
    auto m = Mod::get();
    m->setSavedValue<bool>(mode == 1 ? "img2" : mode == 2 ? "imgG" : "img1", what == 1);
    m->setSavedValue<bool>(mode == 1 ? "clr2" : mode == 2 ? "clrG" : "clr1", what == 2);
    if (what) m->setSettingValue<bool>("enabled", true);
    (void)m->saveData();
    g_gen++; g_live.gen = g_gen;
    log::info("channel {} -> {}", mode, what == 0 ? "colour" : what == 1 ? "image" : "transparent");
}
static void setChan(int mode, bool on) { setChanState(mode, on ? 1 : 0); }

class $modify(PIColorPage, CharacterColorPage) {
    struct Fields { CCNode* holder = nullptr; CCDrawNode* sel = nullptr; CCDrawNode* selClr = nullptr; CCPoint pos; };

    CCMenu* menuForButtons() {
        if (m_buttonMenu) return m_buttonMenu;
        for (auto c : CCArrayExt<CCNode*>(m_mainLayer->getChildren())) if (auto m = typeinfo_cast<CCMenu*>(c)) return m;
        return nullptr;
    }
    void rebuildThumb() {
        auto h = m_fields->holder;
        if (!h) return;
        h->removeAllChildren();
        auto bg = CCLayerColor::create({20, 20, 30, 255}, 30.f, 30.f);
        h->addChild(bg);
        loadLive();
        if (g_live.img && g_live.cs > 0) {
            float csf = CC_CONTENT_SCALE_FACTOR();
            auto t = CCSprite::createWithTexture(g_live.img->tex);
            t->setTextureRect({g_live.cx / csf, g_live.cy / csf, g_live.cs / csf, g_live.cs / csf});
            t->setScale(26.f / (g_live.cs / csf));
            t->setPosition({15.f, 15.f});
            h->addChild(t);
        } else {
            auto l = CCLabelBMFont::create("IMG", "bigFont.fnt"); l->setScale(.35f); l->setPosition({15.f, 15.f}); h->addChild(l);
        }
    }
    void updateSel() {
        if (m_fields->sel) m_fields->sel->setVisible(chanOn(m_colorMode) && g_live.img && !clearOn(m_colorMode));
        if (m_fields->selClr) m_fields->selClr->setVisible(clearOn(m_colorMode));
    }
    bool init() {
        if (!CharacterColorPage::init()) return false;
        g_colorPage = this;
        auto menu = menuForButtons();
        if (!menu) { log::warn("colour page: no menu found"); return true; }
        auto win = CCDirector::get()->getWinSize();
        CCPoint world = {win.width / 2.f - m_width / 2.f + 34.f, win.height / 2.f - m_height / 2.f + 34.f};
        auto holder = CCNode::create(); holder->setContentSize({30.f, 30.f});
        m_fields->holder = holder;
        rebuildThumb();
        auto b = CCMenuItemSpriteExtra::create(holder, this, menu_selector(PIColorPage::onImageColour));
        b->setPosition(menu->convertToNodeSpace(world));
        b->setID("image-colour"_spr);
        menu->addChild(b);
        auto lp = m_mainLayer->convertToNodeSpace(world);
        auto l = CCLabelBMFont::create("Image", "bigFont.fnt"); l->setScale(.3f); l->setPosition(lp + ccp(0, -24.f));
        m_mainLayer->addChild(l, 5);
        auto sel = CCDrawNode::create();
        CCPoint v[4] = {lp + ccp(-18, -18), lp + ccp(18, -18), lp + ccp(18, 18), lp + ccp(-18, 18)};
        sel->drawPolygon(v, 4, {0, 0, 0, 0}, 1.2f, {.2f, 1.f, .3f, 1.f});
        m_mainLayer->addChild(sel, 6);
        m_fields->sel = sel;
        // transparent swatch, right of Image: checkerboard
        CCPoint cw = world + ccp(44.f, 0);
        auto ch = CCNode::create(); ch->setContentSize({30.f, 30.f});
        for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) {
            auto q = CCLayerColor::create((i + j) % 2 ? ccColor4B{200, 200, 200, 255} : ccColor4B{120, 120, 120, 255}, 6.f, 6.f);
            q->setPosition({i * 6.f, j * 6.f}); ch->addChild(q);
        }
        auto cb = CCMenuItemSpriteExtra::create(ch, this, menu_selector(PIColorPage::onClearColour));
        cb->setPosition(menu->convertToNodeSpace(cw)); cb->setID("transparent-colour"_spr);
        menu->addChild(cb);
        auto clp = m_mainLayer->convertToNodeSpace(cw);
        auto cl = CCLabelBMFont::create("Clear", "bigFont.fnt"); cl->setScale(.3f); cl->setPosition(clp + ccp(0, -24.f));
        m_mainLayer->addChild(cl, 5);
        auto sc = CCDrawNode::create();
        CCPoint v2[4] = {clp + ccp(-18, -18), clp + ccp(18, -18), clp + ccp(18, 18), clp + ccp(-18, 18)};
        sc->drawPolygon(v2, 4, {0, 0, 0, 0}, 1.2f, {.2f, 1.f, .3f, 1.f});
        m_mainLayer->addChild(sc, 6);
        m_fields->selClr = sc;
        updateSel();
        return true;
    }
    void onImageColour(CCObject*) {
        int mode = m_colorMode;
        log::info("image colour pressed, colour mode {}", mode);
        loadLive();
        if (!g_live.img || (chanOn(mode) && !clearOn(mode))) { if (auto p = ImageMenu::create(mode)) p->show(); return; }
        setChan(mode, true);
        refreshColorPage();
        refreshEverywhere();
    }
    void onPlayerColor(CCObject* sender) {
        CharacterColorPage::onPlayerColor(sender);
        if (chanOn(m_colorMode) || clearOn(m_colorMode)) { setChanState(m_colorMode, 0); refreshColorPage(); refreshEverywhere(); }
    }
    void onClearColour(CCObject*) {
        int mode = m_colorMode;
        setChanState(mode, clearOn(mode) ? 0 : 2);   // tap again = back to the normal colour
        refreshColorPage();
        refreshEverywhere();
    }
    void updateColorMode(int mode) {
        CharacterColorPage::updateColorMode(mode);
        updateSel();
    }
    void onClose(CCObject* s) {
        if (g_colorPage == this) g_colorPage = nullptr;
        CharacterColorPage::onClose(s);
    }
};

static void refreshColorPage() {
    if (!g_colorPage) return;
    auto pg = static_cast<PIColorPage*>(g_colorPage);
    pg->rebuildThumb();
    pg->updateSel();
    g_colorPage->updateIconColors();
}

// ---------- self-test: <config>/selftest.txt present -> render YOUR icon of every mode with test/rainbow.png ----------
static void selfTest() {
    auto dir = Mod::get()->getConfigDir();
    if (!file::readString(dir / "selftest.txt")) return;
    auto img = loadImg((dir / "test" / "rainbow.png").string());
    if (!img) { log::info("[selftest] no rainbow.png"); return; }
    struct M { const char* name; IconType type; int id; };
    auto gm = GameManager::get();
    M modes[] = {{"cube", IconType::Cube, gm->getPlayerFrame()}, {"ship", IconType::Ship, gm->getPlayerShip()},
                 {"ball", IconType::Ball, gm->getPlayerBall()}, {"ufo", IconType::Ufo, gm->getPlayerBird()},
                 {"wave", IconType::Wave, gm->getPlayerDart()}, {"robot", IconType::Robot, gm->getPlayerRobot()},
                 {"spider", IconType::Spider, gm->getPlayerSpider()}, {"swing", IconType::Swing, gm->getPlayerSwing()}};
    auto save = [&](CCNode* p, std::string const& file) {
        auto rt = CCRenderTexture::create(70, 70);
        p->setPosition({35, 35});
        rt->beginWithClear(0.5f, 0.5f, 0.5f, 1);
        p->visit();
        rt->end();
        auto im = rt->newCCImage(true);
        bool ok = im->saveToFile((dir / "test" / file).string().c_str(), false);
        im->release();
        return ok;
    };
    struct V { const char* tag; bool u1, u2, uG; ccColor3B oc; float oo; bool t1 = false; };
    V variants[] = {{"c1", true, false, false, {0, 0, 0}, 1.f}, {"c2", false, true, false, {0, 0, 0}, 1.f}, {"both_white50", true, true, false, {255, 255, 255}, .5f}, {"clear1", false, false, false, {0, 0, 0}, 1.f, true}};
    int n = 0;
    for (auto& m : modes) {
        g_inPreview = true;
        auto sp = SimplePlayer::create(m.id);
        sp->updatePlayerFrame(m.id, m.type);
        sp->setColor({0, 200, 255}); sp->setSecondColor({255, 120, 0});
        g_inPreview = false;
        save(sp, fmt::format("plain_{}.png", m.name));
        for (auto& v : variants) {
            Params p; p.img = img; p.cs = (float)std::min(img->w, img->h); p.u1 = v.u1; p.u2 = v.u2; p.uG = v.uG; p.t1 = v.t1; p.oc = v.oc; p.oo = v.oo; p.gen = -1000 - (n++);
            fillTree(sp, &p, false);
            int baked = 0;
            std::function<void(CCNode*)> cnt = [&](CCNode* x) { if (auto s = typeinfo_cast<CCSprite*>(x)) if (isFilledSprite(s)) baked++;
                if (x->getChildren()) for (auto c : CCArrayExt<CCNode*>(x->getChildren())) cnt(c); };
            cnt(sp);
            bool ok = save(sp, fmt::format("out_{}_{}.png", v.tag, m.name));
            log::info("[selftest] {} id {} {}: baked {}, saved {}", m.name, m.id, v.tag, baked, ok);
        }
        fillTree(sp, nullptr, false);
    }
    // presets: image bytes -> base64 -> json text -> parse -> decode == original; icon-set json has every field
    auto raw = readAll(u8p((dir / "test" / "rainbow.png").string()));
    matjson::Value v = matjson::Value::object();
    v["type"] = "imgcol"; v["image"] = utils::base64::encode(std::string_view(raw)); v["x"] = 3;
    auto back = matjson::parse(v.dump());
    bool imgOk = back && back.unwrap()["image"].asString().isOk() && utils::base64::decodeString(back.unwrap()["image"].asString().unwrap()).unwrapOr("") == raw
                 && back.unwrap()["x"].asInt().unwrapOr(0) == 3;
    auto set = matjson::parse(currentSet("selftest").dump());
    bool setOk = set.isOk();
    std::string missing;
    if (setOk) for (auto k : {"cube", "ship", "ball", "ufo", "wave", "robot", "spider", "swing", "jetpack", "col1", "col2", "glowcol", "glow", "img1", "img2", "imgG"})
        if (!set.unwrap().contains(k)) missing += std::string(k) + " ";
    { void workshopAuditAll(); workshopAuditAll(); }
    log::info("[selftest] preset roundtrip: image {} ({} bytes), set parse {}, missing fields [{}]", imgOk, raw.size(), setOk, missing);
}

class $modify(PIMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        static bool done = false;
        if (!done) { done = true; selfTest(); }
        return true;
    }
};

// used by the Workshop panel (workshop.cpp)
void workshopOpenImageMenu() { if (auto p = ImageMenu::create(0)) p->show(); }
// for other Workshop tools: decode any image format into a texture (+1 retained; caller releases)
CCTexture2D* workshopLoadTexture(std::string const& path) {
    auto im = loadImg(path);
    if (!im || !im->tex) return nullptr;
    im->tex->retain();
    return im->tex;
}
void workshopAuditImageMenu() { if (auto m = ImageMenu::create(0)) m->auditTabs(); }
