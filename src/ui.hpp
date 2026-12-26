#pragma once
#include <Geode/Geode.hpp>
using namespace geode::prelude;
inline int auditLayout(std::string const& name, CCNode* main, CCNode* menu, CCSize board);

// shared helpers for Workshop popups: everything positioned in m_mainLayer coordinates, rebuilt via clear()
class WPopup : public Popup {
protected:
    void audit(std::string const& n) { auditLayout(n, m_mainLayer, m_buttonMenu, m_size); }
    std::vector<CCNode*> m_dyn;
    CCPoint at(CCPoint p) { return m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace(p)); }
    void clear() { for (auto n : m_dyn) n->removeFromParent(); m_dyn.clear(); }
    // small "i" button that opens an explanation
    void info(std::string const& title, std::string const& desc, CCPoint pos) {
        auto b = InfoAlertButton::create(title, desc, .55f);
        b->setPosition(at(pos)); m_buttonMenu->addChild(b); m_dyn.push_back(b);
    }
    CCMenuItemSpriteExtra* btn(std::string const& t, CCPoint pos, SEL_MenuHandler sel, float sc = .6f, int tag = 0, bool green = false) {
        auto spr = green ? ButtonSprite::create(t.c_str(), "goldFont.fnt", "GJ_button_02.png", .8f) : ButtonSprite::create(t.c_str());
        spr->setScale(sc);
        auto b = CCMenuItemSpriteExtra::create(spr, this, sel);
        b->setPosition(at(pos)); b->setTag(tag);
        m_buttonMenu->addChild(b); m_dyn.push_back(b); return b;
    }
    CCLabelBMFont* text(std::string const& t, CCPoint pos, float sc = .4f, const char* font = "bigFont.fnt", float ax = .5f) {
        auto l = CCLabelBMFont::create(t.c_str(), font); l->setScale(sc); l->setAnchorPoint({ax, .5f}); l->setPosition(pos);
        m_mainLayer->addChild(l, 3); m_dyn.push_back(l); return l;
    }
    CCLayerColor* swatch(ccColor3B c, CCPoint pos, float s = 22.f) {
        auto l = CCLayerColor::create({c.r, c.g, c.b, 255}, s, s); l->setPosition(pos - ccp(s / 2, s / 2));
        m_mainLayer->addChild(l, 3); m_dyn.push_back(l); return l;
    }
};
inline std::filesystem::path u8path(std::string const& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
inline std::string pstr(std::filesystem::path const& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }
// Geode file IO on std::filesystem paths (unicode-safe through the u8 string)
inline asp::fs::Path apath(std::filesystem::path const& p) { return asp::fs::Path(pstr(p)); }
inline std::string readFile(std::filesystem::path const& p) { return file::readString(apath(p)).unwrapOr(""); }
inline bool writeFile(std::filesystem::path const& p, std::string_view d) { return file::writeString(apath(p), d).isOk(); }
inline int toInt(std::string_view s, int fallback = 0) { return utils::numFromString<int>(s).unwrapOr(fallback); }
inline std::filesystem::path saveDir() { return u8path(Mod::get()->getSaveDir().string()); }
inline bool setting(const char* k) { return Mod::get()->getSettingValue<bool>(k); }
inline bool safeMode() { return setting("safe-mode"); }

// Layout audit: world boxes of every button and label in a popup; logs any two that overlap or poke outside the board.
inline std::string nodeName(CCNode* n) {
    if (auto mi = typeinfo_cast<CCMenuItemSprite*>(n)) if (auto bs = typeinfo_cast<ButtonSprite*>(mi->getNormalImage())) if (bs->m_label) return std::string("button '") + bs->m_label->getString() + "'";
    if (auto l = typeinfo_cast<CCLabelBMFont*>(n)) return std::string("label '") + l->getString() + "'";
    if (n->getID() == "title-label") return "title";
    return std::string(getObjectName(n));
}
inline CCRect worldRect(CCNode* n) {
    auto b = n->boundingBox(); auto p = n->getParent();
    auto a = p->convertToWorldSpace(b.origin), c = p->convertToWorldSpace(b.origin + ccp(b.size.width, b.size.height));
    return CCRect(std::min(a.x, c.x), std::min(a.y, c.y), std::abs(c.x - a.x), std::abs(c.y - a.y));
}
inline int auditLayout(std::string const& name, CCNode* main, CCNode* menu, CCSize board) {
    std::vector<CCNode*> ns;
    if (menu && menu->getChildren()) for (auto c : CCArrayExt<CCNode*>(menu->getChildren())) if (c->isVisible() && typeinfo_cast<CCMenuItem*>(c)) ns.push_back(c);
    if (main && main->getChildren()) for (auto c : CCArrayExt<CCNode*>(main->getChildren()))
        if (c->isVisible() && (typeinfo_cast<CCLabelBMFont*>(c) || c->getID() == "title-label")) ns.push_back(c);
    auto o = main->convertToWorldSpace({0, 0});
    CCRect bd(o.x, o.y, board.width, board.height);
    int bad = 0;
    for (size_t i = 0; i < ns.size(); i++) {
        auto a = worldRect(ns[i]);
        if (a.getMinX() < bd.getMinX() - 1 || a.getMaxX() > bd.getMaxX() + 1 || a.getMinY() < bd.getMinY() - 1 || a.getMaxY() > bd.getMaxY() + 1) {
            log::warn("[layout] {}: {} sticks out of the board", name, nodeName(ns[i])); bad++;
        }
        for (size_t j = i + 1; j < ns.size(); j++) {
            auto b = worldRect(ns[j]);
            float w = std::min(a.getMaxX(), b.getMaxX()) - std::max(a.getMinX(), b.getMinX());
            float h = std::min(a.getMaxY(), b.getMaxY()) - std::max(a.getMinY(), b.getMinY());
            if (w > 1.5f && h > 1.5f) { log::warn("[layout] {}: {} overlaps {} ({:.0f}x{:.0f})", name, nodeName(ns[i]), nodeName(ns[j]), w, h); bad++; }
        }
    }
    log::info("[layout] {}: {} items, {} problems", name, ns.size(), bad);
    return bad;
}
