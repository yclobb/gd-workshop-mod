// Per-gamemode colours + level P1/P2 colour spoof (with portal sync).
#include "ui.hpp"
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/PlayLayer.hpp>

static const char* kModes[] = {"cube", "ship", "ball", "ufo", "wave", "robot", "spider", "swing"};
static int modeOf(PlayerObject* p) {
    if (p->m_isShip) return 1; if (p->m_isBall) return 2; if (p->m_isBird) return 3; if (p->m_isDart) return 4;
    if (p->m_isRobot) return 5; if (p->m_isSpider) return 6; if (p->m_isSwing) return 7; return 0;
}
static ccColor3B col(std::string const& k) { return Mod::get()->getSettingValue<ccColor3B>(k); }
static ccColor3B pm(int mode, char which) { return col(fmt::format("pm-{}-{}", kModes[mode], which)); }

static void applySpoof(PlayLayer* pl, int mode) {
    if (!pl || !pl->m_effectManager || !setting("spoof") || safeMode()) return;
    ccColor3B a, b;
    if (Mod::get()->getSettingValue<std::string>("spoof-source") == "Custom") { a = col("spoof-p1"); b = col("spoof-p2"); }
    else { a = pm(mode, '1'); b = pm(mode, '2'); }
    pl->m_effectManager->updateColors(a, b);       // the level's player-colour channels read these
}

void workshopPmApply(PlayerObject* p) {          // called at level load (join fix): colours before the first frame
    auto pl = PlayLayer::get();
    if (!pl || !p || !setting("pm-colors")) return;
    int mode = modeOf(p); bool p2 = p == pl->m_player2;
    auto c1 = pm(mode, '1'), c2 = pm(mode, '2');
    p->setColor(p2 ? c2 : c1); p->setSecondColor(p2 ? c1 : c2);
    p->m_glowColor = pm(mode, 'g'); p->updateGlowColor();
}
class $modify(PMPlayer, PlayerObject) {
    struct Fields { int lastMode = -1; float t = 0; };
    void update(float dt) {
        PlayerObject::update(dt);
        auto pl = PlayLayer::get();
        if (!pl || (this != pl->m_player1 && this != pl->m_player2)) return;
        int mode = modeOf(this);
        auto f = m_fields.self();
        f->t += dt;
        bool changed = mode != f->lastMode;
        if (!changed && f->t < .5f) return;            // re-assert twice a second in case the game re-colours
        f->t = 0;
        if (changed) log::debug("gamemode {} -> {}", f->lastMode, kModes[mode]);
        f->lastMode = mode;
        if (setting("pm-colors")) {
            bool p2 = this == pl->m_player2;           // GD swaps colours for player 2
            auto c1 = pm(mode, '1'), c2 = pm(mode, '2');
            this->setColor(p2 ? c2 : c1);
            this->setSecondColor(p2 ? c1 : c2);
            m_glowColor = pm(mode, 'g');
            this->updateGlowColor();
        }
        if (this == pl->m_player1) applySpoof(pl, mode);
    }
};
