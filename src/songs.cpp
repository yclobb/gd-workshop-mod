// Batch song pre-downloader: IDs typed in settings, plus songs.json files inside enabled texture packs.
#include "ui.hpp"

std::vector<std::filesystem::path> workshopPackRoots();

static int queueSongs(std::vector<int> const& ids, const char* from) {
    auto m = MusicDownloadManager::sharedState();
    int n = 0;
    for (int id : ids) if (id > 0 && !m->isSongDownloaded(id)) { m->downloadSong(id); n++; }
    log::info("song pre-download ({}): {} of {} queued (rest already downloaded)", from, n, ids.size());
    return n;
}
static std::vector<int> parseIds(std::string const& s) {
    std::vector<int> r; std::string cur;
    for (char c : s + " ") {                        // every run of digits is one ID
        if (c >= '0' && c <= '9') { cur += c; continue; }
        if (!cur.empty()) { if (auto v = utils::numFromString<int>(cur)) r.push_back(v.unwrap()); cur.clear(); }
    }
    return r;
}
$on_game(Loaded) {
    auto ids = parseIds(Mod::get()->getSettingValue<std::string>("song-ids"));
    if (!ids.empty()) queueSongs(ids, "settings");
    if (setting("songs-from-packs")) {
        std::vector<int> all;
        for (auto& root : workshopPackRoots()) {
            for (auto cand : {root / "songs.json", root.parent_path() / "songs.json"}) {
                auto txt = readFile(cand); if (txt.empty()) continue;
                auto v = parseIds(txt); all.insert(all.end(), v.begin(), v.end()); break;
            }
        }
        if (!all.empty()) queueSongs(all, "texture packs");
    }
    listenForSettingChanges<std::string>("song-ids", [](std::string v) {
        auto ids = parseIds(v);
        int n = queueSongs(ids, "settings");
        Notification::create(fmt::format("Downloading {} song{}", n, n == 1 ? "" : "s"), NotificationIcon::Loading)->show();
    });
}
