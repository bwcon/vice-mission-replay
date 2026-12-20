// A page in VISE Menu, if that menu is there: Extensions & Custom Menus, Mission & Moments Replay. VISE Menu calls back on its own
// thread, so a callback only puts the press in a list for the script thread. Our own menu opens after VISE Menu closes,
// because both use the same keys.

// The table of vise-menu.asi (menu extension ABI 1.2), as docs and SDK of github.com/letilav0/VISE (MIT) describe it.
using VmHandle = uint64_t;
struct VmExt {
    uint32_t size;
    uint16_t major, minor;
    int (*registerSubmenu)(const char* page, const char* title, const char* about, VmHandle*);
    int (*unregisterSubmenu)(VmHandle);
    int (*registerAction)(const char* page, const char* label, const char* about, void (*)(void*), void*, VmHandle*);
    void* registerToggle;
    int (*unregisterItem)(VmHandle);
    void* setToggle;
    int32_t (*isOpen)();
    void* registerInt;
    void* registerFloat;
    int (*registerList)(const char* page, const char* label, const char* about, const char* const* names, uint32_t count, int32_t index,
                        void (*)(void*, int32_t), void*, VmHandle*);
    int (*registerHeader)(const char* page, const char* label, VmHandle*);
    void* setInt;
    void* setFloat;
    int (*setList)(VmHandle, int32_t);
    int (*registerInfo)(const char* page, const char* label, const char* text, VmHandle*);
    int (*setInfo)(VmHandle, const char* text);
};

enum VmRow { V_FAVORITE, V_OPEN, V_MARK, V_MENU, V_SEND, V_UPDATE, V_CORNER, V_CLEAR };
static const VmExt* g_vm;  // the menu that has our page now
static VmHandle g_vmPage, g_vmInfoRow, g_vmCorner, g_vmClear;
static std::string g_vmInfo;
static std::vector<std::string> g_vmNames;  // the favorites on the page, in the order of g_favRows
static int g_vmPick, g_vmCornerShown, g_vmClearShown;
static int g_vmLater = -1;                   // V_OPEN or V_MENU: to do when VISE Menu closes
struct VmPress { int row; int32_t value; };
static SRWLOCK g_vmLock = SRWLOCK_INIT;
static std::vector<VmPress> g_vmPresses;

static void vmPress(void* row, int32_t value) {
    AcquireSRWLockExclusive(&g_vmLock);
    if (g_vmPresses.size() < 256) g_vmPresses.push_back({static_cast<int>(reinterpret_cast<intptr_t>(row)), value});
    ReleaseSRWLockExclusive(&g_vmLock);
}
static void vmAction(void* row) { vmPress(row, 1); }

static const VmExt* findViseMenu() {
    const HMODULE menu = GetModuleHandleW(L"vise-menu.asi");
    const auto get = menu ? reinterpret_cast<const VmExt* (*)()>(GetProcAddress(menu, "vise_menu_get_ext_v1")) : nullptr;
    const VmExt* e = get ? get() : nullptr;
    return e && e->size >= sizeof(VmExt) && e->major == 1 ? e : nullptr;  // an older menu has no info rows: no page
}
static void vmRemove() {
    if (g_vm && findViseMenu() == g_vm) g_vm->unregisterSubmenu(g_vmPage);  // with all its rows
    g_vm = nullptr;
}
static std::vector<std::string> vmFavorites() {
    std::vector<std::string> names;
    for (size_t i = 0; i < g_favRows.size() && i < 64; i++) names.push_back(g_favRows[i].label);  // VISE Menu takes 64
    return names;
}
static bool vmAdd(const VmExt* e) {
    static const char* const page = "mission_replay";
    auto user = [](int row) { return reinterpret_cast<void*>(static_cast<intptr_t>(row)); };
    if (e->registerSubmenu(page, "Mission & Moments Replay", "Play finished missions again, from any part.", &g_vmPage)) return false;
    g_vm = e;
    g_vmNames = vmFavorites();
    g_vmPick = 0;
    g_vmCornerShown = g_corner, g_vmClearShown = g_clear;
    std::vector<const char*> names;
    for (const std::string& n : g_vmNames) names.push_back(n.c_str());
    if (names.empty()) names.push_back("None yet");
    VmHandle h = 0;
    bool ok = !e->registerInfo(page, "Mission & Moments Replay", g_vmInfo.c_str(), &g_vmInfoRow);
    ok &= !e->registerHeader(page, "Favorite moments", &h);
    ok &= !e->registerList(page, "Favorite", "Your favorite moments from missions that are finished in this save.", names.data(), static_cast<uint32_t>(names.size()), 0, vmPress, user(V_FAVORITE), &h);
    ok &= !e->registerAction(page, "Play this favorite", "Shows its start page when you close this menu.", vmAction, user(V_OPEN), &h);
    ok &= !e->registerAction(page, "Mark the current moment", "During a replay: adds the part that you play now to your favorites.", vmAction, user(V_MARK), &h);
    ok &= !e->registerHeader(page, "Menu and settings", &h);
    ok &= !e->registerAction(page, "Open the Mission & Moments Replay menu", "All missions and parts. It opens when you close this menu.", vmAction, user(V_MENU), &h);
    ok &= !e->registerAction(page, "Send scene names", "Opens a form in your browser with the names that you gave to parts.", vmAction, user(V_SEND), &h);
    ok &= !e->registerAction(page, "Update scene names", "Gets the newest names for parts from GitHub. The names that you typed stay.", vmAction, user(V_UPDATE), &h);
    ok &= !e->registerList(page, "Replay text", "The place of the REPLAY MODE frame.", kCornerNames, CORNERS, g_corner, vmPress, user(V_CORNER), &g_vmCorner);
    ok &= !e->registerList(page, "Transparency", "How clear the REPLAY MODE frame is. The text always stays.", kClearNames, kClears, g_clear, vmPress, user(V_CLEAR), &g_vmClear);
    if (!ok) vmRemove();
    return ok;
}
static void vmSay(const std::string& text) {
    g_vmInfo = text.substr(0, 119);
    if (g_vm && g_vm->setInfo(g_vmInfoRow, g_vmInfo.c_str())) vmRemove();
}
// VISE Menu hides the controller from everybody while it is open. The B that closes it is still down after that, looks like
// a new press, and closed our menu at once. So wait until all buttons are up.
static bool padFree() {
    static ULONGLONG since = 0;
    VhPad p{};
    const ULONGLONG now = GetTickCount64();
    if (g_vm && g_vm->isOpen()) return since = now, false;
    if (vhPad && vhPad(&p) && p.buttons) since = now;
    return now - since > 200;
}
static bool menuAllowed() { return g_phase != LANDING && g_phase != SURVEY && (g_phase != JUMPING || g_warned); }
static bool missionPlays() { return g_phase == REPLAY && g_playing && !g_finished; }

static void vmApply(const VmPress& p) {
    switch (p.row) {
        case V_FAVORITE: g_vmPick = p.value; break;
        case V_CORNER: setCorner(g_vmCornerShown = p.value); break;
        case V_CLEAR: setClear(g_vmClearShown = p.value); break;
        case V_SEND: sendNames(), vmSay(g_names.empty() ? "No scene names yet: press R on a part in the F5 menu" : "Your browser has the form. Read it and press Create"); break;
        case V_UPDATE: updateNames(), vmSay(g_updateSay); break;
        case V_MARK:
            if (!missionPlays() || stageIndex(g_moments, g_stageNow) < 0 || g_now.id.empty()) vmSay("This works while you play a mission in a replay");
            else {
                if (favoriteIndex(g_favorites, g_now.id, g_stageNow) < 0) toggleFavorite(g_now.id, g_stageNow);
                vmSay("Marked: " + g_now.title + ", " + stageLabel(g_moments, stageIndex(g_moments, g_stageNow)));
            }
            break;
        case V_OPEN:
            if (g_favRows.empty()) vmSay("No favorites yet. Press Left or Right on a part in the F5 menu");
            else if (missionPlays()) vmSay("Finish this replay first, and load your manual save");
            else g_vmLater = V_OPEN, vmSay("Close this menu, then the start page opens");
            break;
        case V_MENU: g_vmLater = V_MENU, vmSay("Close this menu, then the Mission & Moments Replay menu opens"); break;
    }
}
// Each frame: the presses, and what waits for VISE Menu to close. When VISE Menu opens: the favorites of this save.
static void visePage() {
    std::vector<VmPress> presses;
    AcquireSRWLockExclusive(&g_vmLock);
    presses.swap(g_vmPresses);
    ReleaseSRWLockExclusive(&g_vmLock);
    for (const VmPress& p : presses) vmApply(p);

    static ULONGLONG next = 0;
    if (GetTickCount64() >= next) {
        next = GetTickCount64() + 1000;
        const VmExt* e = findViseMenu();
        if (g_vm != e) {
            g_vm = nullptr;  // the menu is gone, or it is a new one
            static ULONGLONG retry = 0;
            if (e && GetTickCount64() >= retry) {
                retry = GetTickCount64() + 5000;
                g_vmInfo = "Replays of your finished missions";
                logf(vmAdd(e) ? "page added to VISE Menu" : "VISE Menu did not take the page");
            }
        }
    }
    static bool wasOpen = false;
    const bool open = g_vm && g_vm->isOpen();
    if (open && !wasOpen) {
        g_open = false;  // one menu at a time
        g_vmLater = -1;
        g_vmInfo = "Replays of your finished missions";
        refreshLists();
        buildFavorites();
        if (vmFavorites() != g_vmNames) vmRemove(), vmAdd(findViseMenu());
        else vmSay(g_vmInfo);
        if (g_vm && g_corner != g_vmCornerShown) g_vm->setList(g_vmCorner, g_vmCornerShown = g_corner);
        if (g_vm && g_clear != g_vmClearShown) g_vm->setList(g_vmClear, g_vmClearShown = g_clear);
    } else if (padFree() && !open && g_vmLater >= 0 && menuAllowed()) {
        const int what = g_vmLater;
        g_vmLater = -1;
        logf("VISE Menu closed: opens %s", what == V_MENU ? "our menu" : "a favorite");
        if (what == V_MENU) openMenu();
        else if (g_vmPick < static_cast<int>(g_favRows.size())) openFavorite(g_favRows[g_vmPick]), g_tab = T_FAVS, g_open = true;
    }
    wasOpen = g_vm && open;
}
