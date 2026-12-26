// Texture packs: drop .zip files or folders into <save>/packs, order them, reload in game.
#include "ui.hpp"
#include <Geode/utils/file.hpp>

static std::filesystem::path packsDir() { auto d = saveDir() / "packs"; std::error_code ec; std::filesystem::create_directories(d, ec); return d; }
static std::vector<std::string> g_addedIds;

struct Pack { std::string name; bool on; };
static std::vector<Pack> packList() {
    std::vector<std::string> found; std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(packsDir(), ec)) {
        auto n = pstr(e.path().filename());
        if (n.starts_with(".")) continue;
        if (e.is_directory() || e.path().extension() == ".zip") found.push_back(n);
    }
    auto order = Mod::get()->getSavedValue<std::vector<std::string>>("pack-order", {});
    auto off = Mod::get()->getSavedValue<std::vector<std::string>>("pack-off", {});
    std::vector<Pack> r;
    for (auto& n : order) if (std::find(found.begin(), found.end(), n) != found.end()) r.push_back({n, std::find(off.begin(), off.end(), n) == off.end()});
    for (auto& n : found) if (std::none_of(r.begin(), r.end(), [&](Pack const& p) { return p.name == n; })) r.push_back({n, true});
    return r;
}
static void savePacks(std::vector<Pack> const& l) {
    std::vector<std::string> order, off;
    for (auto& p : l) { order.push_back(p.name); if (!p.on) off.push_back(p.name); }
    Mod::get()->setSavedValue("pack-order", order); Mod::get()->setSavedValue("pack-off", off); (void)Mod::get()->saveData();
}
// the folder whose files GD should see (skips a wrapping folder / "Resources")
static std::filesystem::path packRoot(std::string const& name) {
    std::error_code ec;
    auto src = packsDir() / u8path(name);
    std::filesystem::path root = src;
    if (src.extension() == ".zip") {
        root = packsDir() / ".unzipped" / u8path(src.stem().u8string().empty() ? name : pstr(src.stem()));
        auto stamp = root / ".stamp";
        auto mt = std::to_string(std::filesystem::last_write_time(src, ec).time_since_epoch().count());
        std::string old = readFile(stamp);
        if (old != mt) {
            std::filesystem::remove_all(root, ec);
            std::filesystem::create_directories(root, ec);
            auto r = file::Unzip::intoDir(asp::fs::Path(pstr(src)), asp::fs::Path(pstr(root)));
            if (!r) { log::warn("pack {}: unzip failed: {}", name, r.unwrapErr()); return {}; }
            writeFile(stamp, mt);
        }
    }
    for (int depth = 0; depth < 3; depth++) {
        if (std::filesystem::is_directory(root / "Resources", ec)) return root / "Resources";
        std::vector<std::filesystem::path> dirs; int files = 0;
        for (auto& e : std::filesystem::directory_iterator(root, ec)) {
            if (pstr(e.path().filename()).starts_with(".")) continue;
            if (e.is_directory()) dirs.push_back(e.path()); else files++;
        }
        if (files == 0 && dirs.size() == 1) root = dirs[0]; else break;
    }
    return root;
}
static int applyPacks() {
    auto fu = CCFileUtils::get();
    for (auto& id : g_addedIds) fu->removeTexturePack(id);
    g_addedIds.clear();
    auto l = packList();
    int n = 0;
    for (auto it = l.rbegin(); it != l.rend(); ++it) {     // last added = highest priority = top of the list
        if (!it->on) continue;
        auto root = packRoot(it->name);
        if (root.empty()) continue;
        std::string id = "workshop.pack." + it->name;
        fu->addTexturePack(CCTexturePack{id, {pstr(root) + "/"}});
        g_addedIds.push_back(id); n++;
    }
    log::info("texture packs applied: {} on", n);
    return n;
}
$on_mod(Loaded) { applyPacks(); }

class PacksPopup : public WPopup {
    int m_page = 0;
    std::vector<Pack> m_list;
    void rebuild() {
        clear();
        m_list = packList();
        btn("Open folder", {75.f, 205.f}, menu_selector(PacksPopup::onFolder), .6f);
        btn("Refresh", {190.f, 205.f}, menu_selector(PacksPopup::onRefresh), .6f);
        btn("Apply", {290.f, 205.f}, menu_selector(PacksPopup::onApply), .6f, 0, true);
        if (m_list.empty()) text("Drop .zip packs or pack folders\ninto the folder, then Refresh.", {170.f, 110.f}, .35f);
        int per = 4, pages = std::max(1, (int)(m_list.size() + per - 1) / per);
        m_page = std::clamp(m_page, 0, pages - 1);
        for (int i = 0; i < per; i++) {
            int idx = m_page * per + i; if (idx >= (int)m_list.size()) break;
            float y = 160.f - i * 34.f;
            btn(m_list[idx].on ? "ON" : "OFF", {38.f, y}, menu_selector(PacksPopup::onToggle), .55f, idx, m_list[idx].on);
            auto nm = m_list[idx].name; if (nm.size() > 16) nm = nm.substr(0, 15) + ".";
            text(fmt::format("{}. {}", idx + 1, nm), {70.f, y}, .35f, "bigFont.fnt", 0.f);
            btn("Up", {262.f, y}, menu_selector(PacksPopup::onUp), .55f, idx);
            btn("Down", {312.f, y}, menu_selector(PacksPopup::onDown), .55f, idx);
        }
        if (pages > 1) { btn("<", {18.f, 110.f}, menu_selector(PacksPopup::onPrev), .7f); btn(">", {322.f, 110.f}, menu_selector(PacksPopup::onNext), .7f); }
        text("Top of the list wins. Apply reloads textures in game.", {170.f, 18.f}, .5f, "chatFont.fnt");
    }
    void onFolder(CCObject*) { utils::file::openFolder(asp::fs::Path(pstr(packsDir()))); }
    void onRefresh(CCObject*) { rebuild(); }
    void onToggle(CCObject* s) { int i = s->getTag(); m_list[i].on = !m_list[i].on; savePacks(m_list); rebuild(); }
    void onUp(CCObject* s) { int i = s->getTag(); if (i > 0) std::swap(m_list[i], m_list[i - 1]); savePacks(m_list); rebuild(); }
    void onDown(CCObject* s) { int i = s->getTag(); if (i + 1 < (int)m_list.size()) std::swap(m_list[i], m_list[i + 1]); savePacks(m_list); rebuild(); }
    void onPrev(CCObject*) { m_page--; rebuild(); }
    void onNext(CCObject*) { m_page++; rebuild(); }
    void onApply(CCObject*) {
        savePacks(m_list);
        applyPacks();
        this->onClose(nullptr);
        GameManager::get()->reloadAll(false, false, true);   // same call Geode's texture loader uses
    }
    bool init() { if (!Popup::init(340.f, 255.f)) return false; setTitle("Texture Packs"); rebuild(); audit("Texture Packs"); return true; }
public:
    static PacksPopup* create() { auto r = new PacksPopup(); if (r->init()) { r->autorelease(); return r; } delete r; return nullptr; }
};
void workshopOpenPacks() { if (auto p = PacksPopup::create()) p->show(); }
std::vector<std::filesystem::path> workshopPackRoots() {
    std::vector<std::filesystem::path> r;
    for (auto& p : packList()) if (p.on) { auto root = packRoot(p.name); if (!root.empty()) r.push_back(root); }
    return r;
}
void workshopAuditPacks() { PacksPopup::create(); }
