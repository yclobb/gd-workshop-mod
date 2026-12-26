#include <Geode/Geode.hpp>
#include <Geode/modify/AppDelegate.hpp>

using namespace geode::prelude;

// GD's cocos layer turns "window minimised" into applicationDidEnterBackground
// (pauses the level and stops the director). Skip it, and skip the matching
// foreground call so nothing gets "resumed" twice.
static bool s_skipped = false;

class $modify(AppDelegate) {
    void applicationDidEnterBackground() {
        if (Mod::get()->getSettingValue<bool>("keep-running") && !Mod::get()->getSettingValue<bool>("safe-mode")) {
            s_skipped = true;
            log::info("minimised: background pause skipped");
            return;
        }
        AppDelegate::applicationDidEnterBackground();
    }
    void applicationWillEnterForeground() {
        if (s_skipped) {
            s_skipped = false;
            log::info("restored: foreground resume skipped");
            return;
        }
        AppDelegate::applicationWillEnterForeground();
    }
    void applicationWillResignActive() {
        log::info("focus lost (resignActive) - passing through");
        AppDelegate::applicationWillResignActive();
    }
};

// GLFW's iconify callback is a second path: with only the AppDelegate hooks the main loop still went idle when
// minimised (bench 2026-12-26: 0.06 s CPU in 5 s, log silent). Swallow the iconify/restore pair too.
#include <Geode/modify/CCEGLView.hpp>
static bool s_iconSwallowed = false;
class $modify(RMEGLView, CCEGLView) {
    void onGLFWWindowIconifyFunCallback(GLFWwindow* w, int iconified) {
        bool keep = Mod::get()->getSettingValue<bool>("keep-running") && !Mod::get()->getSettingValue<bool>("safe-mode");
        if (iconified && keep) { s_iconSwallowed = true; log::info("minimised: GLFW iconify swallowed (game keeps running)"); return; }
        if (!iconified && s_iconSwallowed) { s_iconSwallowed = false; log::info("restored: GLFW restore swallowed"); return; }
        CCEGLView::onGLFWWindowIconifyFunCallback(w, iconified);
    }
};

// ---- v1.1: mute while minimised (main game and any hidden extra game copies, which may start minimised,
// so we poll the window state instead of relying on the minimise event) ----
#include <Geode/modify/CCScheduler.hpp>
#include <windows.h>

static HWND s_hwnd = nullptr;
static BOOL CALLBACK findOwnWindow(HWND h, LPARAM) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    char cls[32] = {};
    GetClassNameA(h, cls, sizeof(cls));
    if (pid == GetCurrentProcessId() && strncmp(cls, "GLFW", 4) == 0) { s_hwnd = h; return FALSE; }
    return TRUE;
}
HWND workshopHwnd() { if (!s_hwnd || !IsWindow(s_hwnd)) { s_hwnd = nullptr; EnumWindows(findOwnWindow, 0); } return s_hwnd; }
// true while our game window is minimised and the player wants the game to keep running (used by drawScene)
bool workshopRunHidden() {
    if (!Mod::get()->getSettingValue<bool>("keep-running") || Mod::get()->getSettingValue<bool>("safe-mode")) return false;
    static int tick = 0; static bool last = false;
    (void)tick;   // every frame: one stale answer = a swap on a minimised window, which can block forever
    if (!s_hwnd || !IsWindow(s_hwnd)) { s_hwnd = nullptr; EnumWindows(findOwnWindow, 0); }
    bool now = s_hwnd && IsIconic(s_hwnd);
    if (now != last) log::info("{}", now ? "minimised: rendering paused, game logic keeps running" : "restored: rendering resumed");
    return last = now;
}

class $modify(CCScheduler) {
    void update(float dt) {
        CCScheduler::update(dt);
        static float acc = 0.f; static int muted = -1;
        acc += dt;
        if (acc < 0.25f) return;
        acc = 0.f;
        if (!s_hwnd || !IsWindow(s_hwnd)) { s_hwnd = nullptr; EnumWindows(findOwnWindow, 0); if (!s_hwnd) return; }
        bool want = Mod::get()->getSettingValue<bool>("mute-when-minimised") && (IsIconic(s_hwnd) || !IsWindowVisible(s_hwnd));
        if ((int)want == muted) return;
        auto eng = FMODAudioEngine::sharedEngine();
        if (!eng || !eng->m_system) return;
        FMOD::ChannelGroup* master = nullptr;
        if (eng->m_system->getMasterChannelGroup(&master) == FMOD_OK && master) {
            master->setMute(want);
            muted = want;
            log::info("{}", want ? "minimised: audio muted" : "audio unmuted");
        }
    }
};


