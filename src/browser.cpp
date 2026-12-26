// Level search: random page that never repeats this session, and one-click level roulette.
#include "ui.hpp"
#include <Geode/modify/LevelBrowserLayer.hpp>

static std::map<std::string, std::set<int>> g_seen;   // per search, pages already visited this session
static std::map<std::string, int> g_perPage;           // per search, the largest page size seen (a short last page must not shrink it)
static std::map<std::string, int> g_pageSize;          // per search, page size the server reported
static std::map<std::string, int> g_cap;               // per search, first page index known to be empty (total was wrong)

class $modify(RandBrowser, LevelBrowserLayer) {
    struct Fields { bool roulette = false; int randomPick = -1; int lastGood = 0; };
    bool init(GJSearchObject* o) {
        if (!LevelBrowserLayer::init(o)) return false;
        bool rp = setting("random-page"), rl = setting("roulette");
        if (!rp && !rl) return true;
        auto win = CCDirector::get()->getWinSize();
        auto menu = CCMenu::create(); menu->setPosition({0, 0}); menu->setID("random-menu"_spr);
        this->addChild(menu, 20);
        float y = win.height / 2 - 70.f;
        if (rp) {
            auto s = ButtonSprite::create("Random\npage", 60, true, "bigFont.fnt", "GJ_button_01.png", 36.f, .45f);
            auto b = CCMenuItemSpriteExtra::create(s, this, menu_selector(RandBrowser::onRandomPage));
            b->setPosition({win.width - 30.f, y}); menu->addChild(b); y -= 42.f;
        }
        if (rl) {
            auto s = ButtonSprite::create("Roulette", 60, true, "bigFont.fnt", "GJ_button_02.png", 36.f, .45f);
            auto b = CCMenuItemSpriteExtra::create(s, this, menu_selector(RandBrowser::onRoulette));
            b->setPosition({win.width - 30.f, y}); menu->addChild(b);
        }
        return true;
    }
    std::string searchKey() {
        auto o = m_searchObject;
        return fmt::format("{}|{}", (int)o->m_searchType, o->m_searchQuery);
    }
    bool goRandom() {
        auto key = searchKey();
        int here = m_pageEndIdx - m_pageStartIdx + 1;
        int& per = g_perPage[key];
        if (g_pageSize.contains(key)) per = g_pageSize[key];   // the server said so
        else per = std::max({per, here, 10});                   // no page info (local lists): largest page seen, at least 10
        log::info("random page: {} items, {} per page ({})", m_itemCount, per, g_pageSize.contains(key) ? "server" : "largest seen");
        int pages = m_itemCount > 0 ? (m_itemCount + per - 1) / per : 0;
        if (g_cap.contains(key)) pages = std::min(pages, g_cap[key]);
        if (pages <= 1) { Notification::create("Not enough pages to pick from yet", NotificationIcon::Info)->show(); return false; }
        auto& seen = g_seen[searchKey()];
        seen.insert(m_searchObject->m_page);
        if ((int)seen.size() >= pages) { seen.clear(); seen.insert(m_searchObject->m_page); Notification::create("Seen every page: starting over", NotificationIcon::Info)->show(); }
        std::vector<int> left; for (int i = 0; i < pages; i++) if (!seen.contains(i)) left.push_back(i);
        int pick = left[utils::random::generate<int>(0, (int)left.size())];
        seen.insert(pick);
        log::info("random page {} of {} ({} unseen left)", pick + 1, pages, left.size() - 1);
        m_searchObject->m_page = pick;
        m_fields->randomPick = pick;
        this->loadPage(m_searchObject);
        return true;
    }
    // a random page came back empty: the search's total was too high. Remember where it ends and pick again below that.
    void pageWasEmpty() {
        auto key = searchKey();
        int bad = m_fields->randomPick;
        m_fields->randomPick = -1;
        g_cap[key] = g_cap.contains(key) ? std::min(g_cap[key], bad) : bad;
        log::info("random page {} was empty: this search ends before it, retrying", bad + 1);
        if (g_cap[key] <= 1) { m_searchObject->m_page = 0; this->loadPage(m_searchObject); return; }
        m_searchObject->m_page = m_fields->lastGood;      // so goRandom's 'current page' is a real one
        bool r = m_fields->roulette;
        if (!goRandom()) { m_searchObject->m_page = m_fields->lastGood; this->loadPage(m_searchObject); }
        m_fields->roulette = r;
    }
    void loadLevelsFailed(char const* key, int type) {
        LevelBrowserLayer::loadLevelsFailed(key, type);
        if (m_fields->randomPick >= 0) pageWasEmpty();
    }
    // GD's page info string is "total:offset:amount": amount is the real page size for this search
    void setupPageInfo(std::string info, char const* key) {
        LevelBrowserLayer::setupPageInfo(info, key);
        auto parts = utils::string::split(info, ":");
        if (parts.size() >= 3) {
            int amount = toInt(parts[2]);
            if (amount > 0) { g_pageSize[searchKey()] = amount; log::debug("page info '{}': page size {}", info, amount); }
        }
    }
    void onRandomPage(CCObject*) { m_fields->roulette = false; goRandom(); }
    void onRoulette(CCObject*) { m_fields->roulette = goRandom(); }
    void loadLevelsFinished(CCArray* levels, char const* key, int type) {
        LevelBrowserLayer::loadLevelsFinished(levels, key, type);
        int n = levels ? (int)levels->count() : 0;
        if (n > 0) m_fields->lastGood = m_searchObject->m_page;
        if (m_fields->randomPick >= 0 && n == 0) { pageWasEmpty(); return; }
        m_fields->randomPick = -1;
        if (!m_fields->roulette) return;
        m_fields->roulette = false;
        std::vector<GJGameLevel*> ls;
        if (levels) for (auto o : CCArrayExt<CCObject*>(levels)) if (auto l = typeinfo_cast<GJGameLevel*>(o)) ls.push_back(l);
        if (ls.empty()) return;
        auto l = ls[utils::random::generate<int>(0, (int)ls.size())];
        log::info("roulette: level {}", l->m_levelID.value());
        CCDirector::get()->pushScene(CCTransitionFade::create(.5f, LevelInfoLayer::scene(l, false)));
    }
};
