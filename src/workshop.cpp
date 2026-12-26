// Workshop: a main-menu tab for tools that don't fit GD's own menus.
#include <Geode/Geode.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include "ui.hpp"
using namespace geode::prelude;

void workshopOpenImageMenu();
void workshopOpenPacks();
void workshopOpenMenuBg();
void workshopOpenEvents();
void workshopOpenVisuals();
void workshopOpenGradients();
void workshopOpenFpsOpt();
void workshopStartButtonEditor(CCNode* root);

// three clearly separated button tools
class ButtonToolsPopup : public Popup {
    CCPoint at(CCPoint p) { return m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace(p)); }
    void choice(float y, const char* title, const char* sub, SEL_MenuHandler sel, bool green) {
        auto spr = ButtonSprite::create(title, 200, true, "bigFont.fnt", green ? "GJ_button_01.png" : "GJ_button_02.png", 36.f, .7f);
        auto b = CCMenuItemSpriteExtra::create(spr, this, sel); b->setPosition(at({150.f, y})); m_buttonMenu->addChild(b);
        auto l = CCLabelBMFont::create(sub, "chatFont.fnt"); l->setScale(.6f); l->setPosition({150.f, y - 27.f}); l->setColor({200, 200, 200});
        m_mainLayer->addChild(l, 3);
    }
    bool init() {
        if (!Popup::init(300.f, 220.f)) return false;
        this->setTitle("Button Editor");
        choice(158.f, "Edit menus", "move, resize, hide, tint, fade", menu_selector(ButtonToolsPopup::onLayout), true);
        choice(88.f, "In-level buttons", "on-screen jump / left / right", menu_selector(ButtonToolsPopup::onInLevel), false);
        auto tip = CCLabelBMFont::create("Ctrl+Shift+E: any screen    Left/Right: next page", "chatFont.fnt");
        tip->setScale(.5f); tip->setPosition({150.f, 22.f}); tip->setColor({150, 150, 150}); m_mainLayer->addChild(tip, 3);
        auditLayout("Button Editor menu", m_mainLayer, m_buttonMenu, m_size);
        return true;
    }
    void onLayout(CCObject*) {
        CCNode* menuLayer = nullptr;
        if (auto sc = CCDirector::get()->getRunningScene()) menuLayer = sc->getChildByType<MenuLayer>(0);
        // close every popup we opened, then edit the main menu itself
        if (auto sc = CCDirector::get()->getRunningScene()) for (auto c : CCArrayExt<CCNode*>(sc->getChildren())) if (auto p = typeinfo_cast<Popup*>(c)) p->onClose(nullptr);
        workshopStartButtonEditor(menuLayer);
    }
    void onInLevel(CCObject*) { if (auto l = UIPOptionsLayer::create()) l->show(); }
public:
    static ButtonToolsPopup* create() { auto r = new ButtonToolsPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};

class WorkshopPopup : public Popup {
    std::vector<CCNode*> m_dyn;
    CCPoint at(CCPoint p) { return m_buttonMenu->convertToNodeSpace(m_mainLayer->convertToWorldSpace(p)); }
    void row(float y, std::string title, std::string desc, std::string btnText, SEL_MenuHandler sel, int tag = 0) {
        auto t = CCLabelBMFont::create(title.c_str(), "bigFont.fnt"); t->setScale(.4f); t->setAnchorPoint({0, .5f}); t->setPosition({25.f, y + 7.f});
        auto d = CCLabelBMFont::create(desc.c_str(), "chatFont.fnt"); d->setScale(.55f); d->setAnchorPoint({0, .5f}); d->setPosition({25.f, y - 9.f});
        d->setColor({200, 200, 200});
        m_mainLayer->addChild(t, 3); m_mainLayer->addChild(d, 3); m_dyn.push_back(t); m_dyn.push_back(d);
        auto spr = ButtonSprite::create(btnText.c_str()); spr->setScale(.5f);
        auto b = CCMenuItemSpriteExtra::create(spr, this, sel); b->setTag(tag);
        b->setPosition(at({330.f, y})); m_buttonMenu->addChild(b); m_dyn.push_back(b);
    }
    static const char* key(int i) { static const char* k[] = {"keep-running", "mute-when-minimised"}; return k[i]; }
    void tile(int i, const char* name, SEL_MenuHandler sel) {
        auto spr = ButtonSprite::create(name, 120, true, "bigFont.fnt", "GJ_button_01.png", 32.f, .6f);
        auto b = CCMenuItemSpriteExtra::create(spr, this, sel);
        b->setPosition(at({105.f + (i % 2) * 180.f, 205.f - (i / 2) * 42.f}));
        m_buttonMenu->addChild(b); m_dyn.push_back(b);
    }
    void rebuild() {
        for (auto n : m_dyn) n->removeFromParent();
        m_dyn.clear();
        auto m = Mod::get();
        if (m_page == 0) {
            tile(0, "Image Colour", menu_selector(WorkshopPopup::onImage));
            tile(1, "Button Editor", menu_selector(WorkshopPopup::onButtons));
            tile(2, "Texture Packs", menu_selector(WorkshopPopup::onPacks));
            tile(3, "Menu Background", menu_selector(WorkshopPopup::onBg));
            tile(4, "Chance Events", menu_selector(WorkshopPopup::onEvents));
            tile(5, "Graphics", menu_selector(WorkshopPopup::onVisuals));
        } else {
            tile(0, "Gradients", menu_selector(WorkshopPopup::onGradients));
            tile(1, "FPS Optimizer", menu_selector(WorkshopPopup::onFpsOpt));
        }
        {
            auto pl = CCLabelBMFont::create(fmt::format("page {}/2", m_page + 1).c_str(), "goldFont.fnt"); pl->setScale(.4f); pl->setPosition({195.f, 94.f});
            m_mainLayer->addChild(pl, 3); m_dyn.push_back(pl);
            for (int d = 0; d < 2; d++) {
                auto spr = CCSprite::createWithSpriteFrameName("GJ_arrow_03_001.png"); spr->setScale(.5f); if (d) spr->setFlipX(true);
                auto b = CCMenuItemSpriteExtra::create(spr, this, menu_selector(WorkshopPopup::onPage)); b->setTag(d ? 1 : -1);
                b->setPosition(at({d ? 370.f : 20.f, 160.f})); m_buttonMenu->addChild(b); m_dyn.push_back(b);
            }
        }
        const char* names[] = {"Keep running", "Mute minimised"};
        for (int i = 0; i < 2; i++) {
            bool on = m->getSettingValue<bool>(key(i));
            auto spr = ButtonSprite::create(fmt::format("{}: {}", names[i], on ? "ON" : "OFF").c_str(), "bigFont.fnt", on ? "GJ_button_02.png" : "GJ_button_04.png", .8f);
            spr->setScale(.38f);
            auto b = CCMenuItemSpriteExtra::create(spr, this, menu_selector(WorkshopPopup::onToggle)); b->setTag(i);
            b->setPosition(at({120.f + i * 150.f, 55.f})); m_buttonMenu->addChild(b); m_dyn.push_back(b);
        }
        auto t = CCLabelBMFont::create("When minimised:", "chatFont.fnt"); t->setScale(.55f); t->setPosition({195.f, 78.f});
        t->setColor({200, 200, 200}); m_mainLayer->addChild(t, 3); m_dyn.push_back(t);
    }
    void onPacks(CCObject*) { workshopOpenPacks(); }
    void onBg(CCObject*) { workshopOpenMenuBg(); }
    void onEvents(CCObject*) { workshopOpenEvents(); }
    int m_page = 0;
    void onPage(CCObject* s) { m_page = (m_page + s->getTag() + 2) % 2; rebuild(); }
    void onVisuals(CCObject*) { workshopOpenVisuals(); }
    void onGradients(CCObject*) { workshopOpenGradients(); }
    void onFpsOpt(CCObject*) { workshopOpenFpsOpt(); }
public:
    void auditPages() { for (int p = 0; p < 2; p++) { m_page = p; rebuild(); auditLayout(fmt::format("Workshop page {}", p + 1), m_mainLayer, m_buttonMenu, m_size); } m_page = 0; rebuild(); }
private:
    void onImage(CCObject*) { workshopOpenImageMenu(); }
    void onButtons(CCObject*) { if (auto p = ButtonToolsPopup::create()) p->show(); }
    void onToggle(CCObject* s) {
        int i = static_cast<CCNode*>(s)->getTag();
        Mod::get()->setSettingValue<bool>(key(i), !Mod::get()->getSettingValue<bool>(key(i)));
        rebuild();
    }
    bool init() {
        if (!Popup::init(390.f, 260.f)) return false;
        this->setTitle("Workshop");
        rebuild();
        auditLayout("Workshop", m_mainLayer, m_buttonMenu, m_size);
        return true;
    }
public:
    static WorkshopPopup* create() { auto r = new WorkshopPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};

class $modify(WorkshopMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        auto win = CCDirector::get()->getWinSize();
        auto spr = ButtonSprite::create("Workshop", "bigFont.fnt", "GJ_button_02.png", .8f);
        spr->setScale(.55f);
        auto b = CCMenuItemSpriteExtra::create(spr, this, menu_selector(WorkshopMenu::onWorkshop));
        auto menu = CCMenu::create();
        menu->addChild(b);
        menu->setPosition({48.f, win.height * .5f});
        menu->setID("workshop-menu"_spr);
        this->addChild(menu, 10);
        return true;
    }
    void onWorkshop(CCObject*) { if (auto p = WorkshopPopup::create()) p->show(); }
};

void workshopAuditPacks(); void workshopAuditMenuBg(); void workshopAuditEvents(); void workshopAuditImageMenu();
void workshopAuditAll() {
    if (auto w = WorkshopPopup::create()) w->auditPages();
    ButtonToolsPopup::create();
    void workshopAuditVisuals(); void workshopAuditGradients(); void workshopAuditFpsOpt(); workshopAuditVisuals(); workshopAuditGradients(); workshopAuditFpsOpt();
    workshopAuditImageMenu(); workshopAuditPacks(); workshopAuditMenuBg(); workshopAuditEvents();
}
