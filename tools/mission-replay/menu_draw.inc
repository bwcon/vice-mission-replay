// The look of the menu: "Slipstream", the shape that all mods of bwcon share, in the colors of this mod. Everything leans to
// the right. ViceHook draws it, with the pictures and the letters of the folder ui (make_ui.py). An older ViceHook has no own
// fonts: then the letters are those of Windows. Places are on a screen of 1920 x 1080.

enum Ink { TITLE, BOLD, ITALIC, PLAIN, SYMBOL };
constexpr uint32_t kWhite = 0xFFFFFFFF, kPink = 0xFF3D8BFF, kAccent = 0x6FE0F7FF, kGlass = 0x161A3DF2, kDark = 0x0E1029F2, kAmber = 0xFFB020FF, kGold = 0xFFD34DFF;
constexpr uint32_t faint(float a) { return 0xFFFFFF00u | static_cast<uint32_t>(a * 255 + 0.5f); }
constexpr float kTop = 232, kHigh = 640, kTabX = 150, kLeftX = 372, kLeftW = 590, kPaneX = 974, kPaneW = 690, kTitleW = 926;
constexpr float kRowX = kLeftX + 26, kLean = 0.14f;
constexpr float slant(float x, float y) { return x + kLean * (960 - y); }  // where a place is after the lean

enum Pic { U_TITLE, U_LEFT, U_RIGHT, U_KEYS, U_TAB, U_TAB_ON, U_ROW, U_ROW_MORE, U_LOW, U_LOW_MORE, U_STEP, U_PILL, U_FIELD, U_BAR, U_ARROW, U_ARROW_BACK, U_ARROW_ON, U_ARROW_ON_BACK, PICS };
static struct { int font[4] = {-1, -1, -1, -1}, pic[PICS]; } g_ui;
static void loadUi() {
    const fs::path dir = g_dir / L"ui";
    static const wchar_t* const names[PICS] = {L"title", L"left", L"right", L"keys", L"tab", L"tab_on", L"row", L"row_more", L"low", L"low_more", L"step", L"pill", L"field", L"bar", L"arrow", L"arrow_back", L"arrow_on", L"arrow_on_back"};
    int loaded = 0;
    for (int i = 0; i < PICS; i++) {
        const fs::path file = dir / (std::wstring(names[i]) + L".png");
        std::error_code e;
        g_ui.pic[i] = fs::exists(file, e) ? vhTexture(file.u8string().c_str()) : -1;
        loaded += g_ui.pic[i] >= 0;
    }
    static const struct { const wchar_t* file; int weight; BOOL italic; } fonts[] = {{L"GoldmanSlanted-Bold.ttf", 700, FALSE}, {L"ChakraPetch-BoldItalic.ttf", 700, TRUE}, {L"ChakraPetch-MediumItalic.ttf", 500, TRUE}, {L"ChakraPetch-Medium.ttf", 500, FALSE}};
    for (int i = 0; i < 4; i++) {
        std::error_code e;
        g_ui.font[i] = vhFont && vhTextFont && vhWidthFont && fs::exists(dir / fonts[i].file, e) ? vhFont((dir / fonts[i].file).u8string().c_str(), fonts[i].weight, fonts[i].italic) : -1;
    }
    logf("menu: %d of %d pictures, fonts %d %d %d %d", loaded, static_cast<int>(PICS), g_ui.font[0], g_ui.font[1], g_ui.font[2], g_ui.font[3]);
}

// From the places above to parts of the window. Boxes go to whole pixels, so that their edges stay sharp.
static struct {
    float w = 1920, h = 1080, k = 1, ox = 0, oy = 0;  // the size of the window, the scale, and where the screen of 1920 x 1080 starts
    float fade = 1;                                    // 0 to 1, for all that is drawn
    void measure() {
        RECT c{};
        GetClientRect(GetForegroundWindow(), &c);
        const bool ok = c.right >= 320 && c.bottom >= 200;
        w = ok ? static_cast<float>(c.right) : 1920, h = ok ? static_cast<float>(c.bottom) : 1080;
        k = std::min(h / 1080, w / 1640);  // a screen narrower than 16:9 has less room at the sides. The menu goes from 180 to 1766
        ox = (w - 1920 * k) / 2, oy = (h - 1080 * k) / 2, fade = 1;
    }
    float px(float x) const { return ox + x * k; }
    float py(float y) const { return oy + y * k; }
} g_view;
static uint32_t faded(uint32_t color) { return (color & 0xFFFFFF00u) | static_cast<uint32_t>(static_cast<float>(color & 0xFF) * g_view.fade + 0.5f); }
static void uiBox(float x, float y, float w, float h, uint32_t color, int picture = -1) {
    const float l = std::round(g_view.px(x)), t = std::round(g_view.py(y)), r = std::max(l + 1, std::round(g_view.px(x + w))), b = std::max(t + 1, std::round(g_view.py(y + h)));
    if (picture >= 0) vhImage(picture, l / g_view.w, t / g_view.h, (r - l) / g_view.w, (b - t) / g_view.h, g_view.fade);
    else vhRect(l / g_view.w, t / g_view.h, (r - l) / g_view.w, (b - t) / g_view.h, faded(color));
}
// A leaning box. Without its picture it is a stack of flat boxes, each 7 high and 1 to the left of the one above it.
static void uiLean(float x, float y, float w, float h, uint32_t color, int picture = -1) {
    if (picture >= 0) return uiBox(slant(x, y + h), y, w + kLean * h, h, color, picture);
    for (float t = 0; t < h; t += 7) uiBox(slant(x, y + t + 3.5f), y + t, w, std::min(7.0f, h - t), color);
}
static void uiLine(float x, float y, float w, float a) { uiBox(slant(x, y), y, w, 1, faint(a)); }

constexpr float systemSize(Ink ink) { return ink == TITLE ? 0.82f : 0.9f; }  // the letters of Windows beside our own
static float uiWide(Ink ink, float size, const std::string& t) {
    if (t.empty()) return 0;
    const int font = ink == SYMBOL ? -1 : g_ui.font[ink];
    const float part = size * g_view.k / g_view.h;
    static std::unordered_map<std::string, float> known;  // ViceHook makes a new layout for each question
    if (known.size() > 3000) known.clear();
    const std::string key = std::to_string(ink) + ' ' + std::to_string(part) + ' ' + std::to_string(g_view.w) + ' ' + t;
    if (const auto f = known.find(key); f != known.end()) return f->second;
    const float w = font >= 0 ? vhWidthFont(t.c_str(), part, font) : vhWidth ? vhWidth(t.c_str(), part * systemSize(ink)) : 0;
    if (w <= 0) return static_cast<float>(t.size()) * size * 0.5f;  // an estimate. Not kept: ViceHook can answer later
    return known[key] = w * g_view.w / g_view.k;
}
// Y is the line that the letters stand on. Text wider than MOST gets smaller, then shorter. Returns its width.
static float uiText(Ink ink, float x, float y, float size, int align, uint32_t color, std::string t, float most = 0) {
    float w = uiWide(ink, size, t);
    for (const float least = size * 0.75f; most > 0 && w > most && size > least; w = uiWide(ink, size, t)) size = std::max(least, size - 1);
    if (most > 0 && w > most) {
        while (t.size() > 1 && uiWide(ink, size, t + "...") > most) t.pop_back();
        while (!t.empty() && t.back() == ' ') t.pop_back();
        t += "...", w = uiWide(ink, size, t);
    }
    if (t.empty()) return 0;
    const int font = ink == SYMBOL ? -1 : g_ui.font[ink];
    const float real = font >= 0 ? size : size * systemSize(ink), top = y - real * (font < 0 ? 1.079f : ink == TITLE ? 0.9f : 0.992f);  // from the top of the line to the foot of the letters
    const float px = g_view.px(x) / g_view.w, py = g_view.py(top) / g_view.h, part = real * g_view.k / g_view.h;
    if (font >= 0) vhTextFont(t.c_str(), px, py, part, faded(color), align, font);
    else vhText(t.c_str(), px, py, part, faded(color), align);
    return w;
}
static float leanText(Ink ink, float x, float y, float size, int align, uint32_t color, const std::string& t, float most = 0) { return uiText(ink, slant(x, y), y, size, align, color, t, most); }
static std::string upper(std::string t) {
    for (char& c : t)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
    return t;
}
static std::string capital(std::string t) { return t.empty() ? t : upper(t.substr(0, 1)) + t.substr(1); }
static std::vector<std::string> uiWrap(Ink ink, float size, float most, const std::string& t) {
    std::vector<std::string> lines;
    std::string line;
    for (size_t at = 0; at < t.size();) {
        const size_t end = std::min(t.find(' ', at), t.size());
        const std::string word = t.substr(at, end - at);
        at = end + 1;
        if (word.empty()) continue;
        if (!line.empty() && uiWide(ink, size, line + " " + word) > most) lines.push_back(line), line.clear();
        line += (line.empty() ? "" : " ") + word;
    }
    if (!line.empty()) lines.push_back(line);
    return lines;
}

// What a page shows. buildPage() fills it from the state of the menu, and drawMenu() draws it.
struct MenuRow {
    enum Kind { ACTION, OPENS, CHOICE, SLIDER } kind;
    std::string label, value;
    bool star = false;
    float part = 0;  // of a slider: 0 to 1
};
struct MenuPage {
    std::string heading, about, note;       // about: at the bottom left. note: in place of rows
    bool warn = false, edit = false;
    std::vector<MenuRow> rows;
    int sel = -1, top = 0, count = 0;       // sel counts from the first row on the page
    std::string title, sub, by, text;       // the right side
    int picture = -1;
    std::vector<std::pair<std::string, std::string>> facts;
    std::vector<std::string> steps;
    std::vector<std::pair<std::string, std::string>> hints;  // the key and what it does. "< >" is drawn as two triangles
};

static const char* const kTabNames[T_COUNT] = {"Story", "Side", "Missed", "Favorites", "Settings", "About"};
static const std::vector<std::string> kSaveRules = {"Save by hand first, in a new slot. A replay uses your autosave slot.",
    "Never save by hand during a replay. That save gets the old story of the replay, and the mod cannot repair it.",
    "Load your manual save when you are done. Only this brings your real story back."};
static std::string some(size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

// The recap and the picture. Only for a finished mission, so it spoils nothing.
static void addRecap(MenuPage& p, const Row& r) {
    if (r.tab == T_MISSED) return void(p.text = "You did not finish this mission yet, so its recap stays hidden.");
    const std::string id = recapId(r.id);
    p.picture = tileOf(id);
    const auto d = g_details.find(id);
    p.text = d != g_details.end() ? d->second : "No recap for this mission.";
}
static std::string partOf(const Stages& s, int i) { return ", part " + std::to_string(i + 1) + " of " + std::to_string(s.list.size()); }

static MenuPage buildPage() {
    MenuPage p;
    const std::string ok = g_padUsed ? "A" : "ENTER", back = g_padUsed ? "B" : "BACKSPACE  ESC", tabs = g_padUsed ? "LB  RB" : "Q  E";
    const auto isFav = [](const std::string& id, uint32_t stage) { return favoriteIndex(g_favorites, id, stage) >= 0; };
    const auto window = [&](int sel, int top, int count, int page) { p.sel = sel - top, p.top = top, p.count = count; return std::min(top + page, count); };
    switch (g_level) {
        case L_CHAPTERS: {
            const int count = static_cast<int>(g_chapters.size());
            if (!count) {
                p.note = g_tab == T_MISSED ? "No missed side mission from a chapter that is over." : g_tab == T_SIDE ? "No finished side mission found in this save." : "No finished mission found in this save.";
                p.hints = {{tabs, "Tabs"}, {back, "Close"}};
                break;
            }
            const int end = window(g_chapterSel, scrollTop(0, g_chapterSel, kPage), count, kPage);
            for (int i = p.top; i < end; i++) p.rows.push_back({MenuRow::OPENS, "Chapter " + std::to_string(g_chapters[i]), some(countRows(g_chapters[i]), "mission")});
            const int chapter = g_chapters[g_chapterSel], n = countRows(chapter);
            p.title = "Chapter " + std::to_string(chapter);
            p.sub = some(n, g_tab == T_MISSED ? "missed side mission" : g_tab == T_SIDE ? "finished side mission" : "finished mission");
            int shown = 0;
            for (const Row& r : g_all)
                if (r.tab == g_tab && r.chapter == chapter && (n <= 8 || shown < 7)) shown++, p.facts.push_back({std::to_string(shown), r.title});
            if (n > shown) p.facts.push_back({"", "and " + std::to_string(n - shown) + " more"});
            p.about = g_tab == T_MISSED ? "Side missions from chapters that are over." : "Finished missions only. The mod copies your saves before each replay.";
            p.hints = {{ok, "Open"}, {tabs, "Tabs"}, {back, "Close"}};
            break;
        }
        case L_MISSIONS: {
            const int count = static_cast<int>(g_rows.size()), end = window(g_sel, g_top, count, kSubPage);
            for (int i = g_top; i < end; i++) p.rows.push_back({MenuRow::OPENS, g_rows[i].title, i == g_sel ? std::to_string(i + 1) + " of " + std::to_string(count) : ""});
            const Row& r = g_rows[g_sel];
            p.heading = p.sub = "Chapter " + std::to_string(r.chapter);
            p.title = r.title;
            addRecap(p, r);
            p.about = r.tab == T_MISSED ? "It does not count as finished in your real save." : "Play it from the beginning or from a part.";
            p.hints = {{ok, "Select"}, {tabs, "Tabs"}, {back, "Chapters"}};
            break;
        }
        case L_PARTS: {
            const Row& r = g_rows[g_sel];
            const int count = static_cast<int>(g_parts.list.size()) + 1, end = window(g_partSel, g_partTop, count, kSubPage);
            for (int i = g_partTop; i < end; i++)
                p.rows.push_back({MenuRow::OPENS, i ? std::to_string(i) + ". " + stageLabel(g_parts, i - 1) : "From the beginning", "", isFav(r.id, i ? g_parts.list[i - 1].hash : 0)});
            p.heading = r.title;
            p.title = g_partSel ? stageLabel(g_parts, g_partSel - 1) : "From the beginning";
            p.sub = r.title + (g_partSel ? partOf(g_parts, g_partSel - 1) : ", " + some(g_parts.list.size(), "part"));
            p.picture = tileOf(recapId(r.id));
            p.facts = {{"Favorite", p.rows[p.sel].star ? "Yes" : "No"}};
            p.text = g_partSel ? "The mission starts as usual. Then it jumps to this part." : "The whole mission.";
            p.about = g_partSel && !g_padUsed ? "Left or Right: add it to your favorites, or remove it. R: give it your own name." : "Left or Right: add it to your favorites, or remove it.";
            p.hints = {{ok, "Select"}, {"< >", "Favorite"}};
            if (g_partSel && !g_padUsed) p.hints.push_back({"R", "Name"});
            p.hints.push_back({back, "Back"});
            break;
        }
        case L_MOMENTS: {
            const int count = static_cast<int>(g_moments.list.size());
            if (g_sel >= count) break;
            const int end = window(g_sel, g_top, count, kSubPage);
            for (int i = g_top; i < end; i++) p.rows.push_back({MenuRow::ACTION, std::to_string(i + 1) + ". " + stageLabel(g_moments, i), g_moments.list[i].hash == g_stageNow ? "Now" : "", isFav(g_now.id, g_moments.list[i].hash)});
            p.heading = g_now.title;
            p.title = stageLabel(g_moments, g_sel);
            p.sub = g_now.title + partOf(g_moments, g_sel);
            if (const std::string now = stageText(); !now.empty()) p.facts = {{"You play now", now}};
            p.steps = {"Never save by hand during the replay.", "Load your manual save when you are done."};
            p.about = "A wrong car or wrong clothes? One part earlier is often right.";
            p.hints = {{ok, "Go here"}, {"< >", "Favorite"}};
            if (!g_padUsed) p.hints.push_back({"R", "Name"});
            p.hints.push_back({back, "Close"});
            break;
        }
        case L_FAVS: {
            const int count = static_cast<int>(g_favRows.size());
            if (!count) {
                p.note = g_favorites.empty() ? "No favorite moments yet. Open a mission, select a part, and press Left or Right." : "Your favorites are from missions that are not finished in this save.";
                p.hints = {{tabs, "Tabs"}, {back, "Close"}};
                break;
            }
            const int end = window(g_favSel, g_favTop, count, kPage);
            for (int i = g_favTop; i < end; i++) p.rows.push_back({g_favAsk && i == g_favSel ? MenuRow::ACTION : MenuRow::OPENS, g_favRows[i].label, g_favAsk && i == g_favSel ? "Remove it?" : "", true});
            const FavRow& f = g_favRows[g_favSel];
            const Stages* s = f.stage ? stagesWith(f.row.id, f.stage) : nullptr;
            const int i = s ? stageIndex(*s, f.stage) : -1;
            p.title = i >= 0 ? stageLabel(*s, i) : f.row.title;
            p.sub = f.row.title + (i >= 0 ? partOf(*s, i) : "") + ", chapter " + std::to_string(f.row.chapter);
            addRecap(p, f.row);
            p.warn = g_favAsk;
            p.about = g_favAsk ? "Remove this favorite?" : "Left or Right: take it off the list. The menu asks you first.";
            if (g_favAsk) p.hints = {{ok, "Yes, remove it"}, {back, "No, keep it"}};
            else p.hints = {{ok, "Open"}, {"< >", "Remove"}, {tabs, "Tabs"}, {back, "Close"}};
            break;
        }
        case L_SETTINGS: {
            p.rows.push_back({MenuRow::CHOICE, "Replay text", kCornerNames[g_corner]});
            p.rows.push_back({MenuRow::SLIDER, "Transparency", kClearNames[g_clear], false, 0.25f * static_cast<float>(g_clear)});
            if (!g_names.empty()) p.rows.push_back({MenuRow::ACTION, "Send scene names", unsentNames() ? std::to_string(unsentNames()) + " new" : "all sent"});
            p.rows.push_back({MenuRow::ACTION, "Update scene names", g_updateRow});
            p.sel = std::min(g_setSel, updateRow()), p.count = settingRows();
            p.title = p.rows[p.sel].label;
            p.hints = {{ok, "Select"}, {tabs, "Tabs"}, {back, "Close"}};
            if (p.sel < 2) {
                p.sub = "During a replay";
                p.text = "The small REPLAY MODE frame shows the mission, the part and the rules for your saves. Choose its place. You see an example on the screen now.";
                if (p.sel) p.text = "How clear the REPLAY MODE frame is. At 100% only the text stays. The text never goes away, because it has the rules for your saves.";
                p.hints.insert(p.hints.begin() + 1, {"< >", "Change"});
            } else {
                const bool update = p.sel == updateRow();
                p.facts = {{"Your own names", std::to_string(g_names.size())}, {"Not sent yet", std::to_string(unsentNames())}};
                p.sub = update ? "From all players" : "For all players";
                p.text = update ? "Gets the newest names for parts from GitHub. If one of your own names would change, you see both and choose."
                                : "Opens a form in your browser with the names that you gave to parts. You read it there, and then you press Create. The mod sends nothing by itself.";
            }
            break;
        }
        case L_ABOUT:
            p.rows = {{MenuRow::ACTION, "Protect your saves", ""}, {MenuRow::OPENS, "Videos and help", ""}, {MenuRow::ACTION, "Credits and licenses", ""}};
            p.sel = g_aboutSel, p.count = kAboutRows;
            p.title = p.rows[g_aboutSel].label;
            p.about = "F5" + (g_padBits ? " or " + g_padText : "") + ": open and close this menu.";
            if (g_aboutSel == 0) p.sub = "Read this before your first replay", p.steps = kSaveRules;
            else if (g_aboutSel == 1) p.sub = "On the internet", p.text = "Opens the page of this mod in your browser. It has the manual, the videos and the place to report a problem.", p.hints = {{ok, "Open"}};
            else {
                p.title = "Mission & Moments Replay", p.sub = "GPL-3.0, free and open source", p.by = "By: Wozman (bwcon)";
                p.facts = {{"Original menu design", "DeraFPV, LeonidaFPV"}, {"Letters", "Goldman, Chakra Petch"}, {"ViceHook, mission list", "Ethan Aldrich"}};
                p.text = "The original menu of this mod had the design of DeraFPV, the creator of LeonidaFPV. Thank you for the start! The full list of credits is in THIRD_PARTY.md.";
            }
            p.hints.push_back({tabs, "Tabs"}), p.hints.push_back({back, "Close"});
            break;
        case L_CLASH: {
            const int count = static_cast<int>(g_clashes.size());
            const auto unsent = std::count_if(g_clashes.begin(), g_clashes.end(), [](const NameClash& c) { return !c.own.sent; });
            p.heading = "New scene names";
            p.rows = {{MenuRow::ACTION, "Keep my names, add the others", ""}, {MenuRow::ACTION, "Use all new names", "replaces " + std::to_string(count) + " of yours"}, {MenuRow::ACTION, "Only name parts without a name", ""}};
            p.sel = g_clashSel, p.count = TAKES;
            p.title = "Your name / new name";
            for (int i = g_clashTop; i < std::min(g_clashTop + kClashRows, count); i++) p.facts.push_back({g_clashes[i].own.name + (g_clashes[i].own.sent ? "" : " *"), g_clashes[i].shared});
            p.sub = count > kClashRows ? std::to_string(g_clashTop + 1) + " to " + std::to_string(std::min(g_clashTop + kClashRows, count)) + " of " + std::to_string(count) : some(count, "name");
            if (unsent) p.text = std::to_string(unsent) + (unsent == 1 ? " is" : " are") + " not sent yet (*). To share, go back and send first.";
            p.about = count == 1 ? "1 of your names is different in the new list." : std::to_string(count) + " of your names are different in the new list.";
            p.hints = {{ok, "Choose"}, {back, "Change nothing"}};
            if (count > kClashRows) p.hints.insert(p.hints.begin() + 1, {"< >", "More names"});
            break;
        }
        case L_NAME: {
            const Stages* s = scriptOf(g_edit.script);
            const int i = s ? stageIndex(*s, g_edit.stage) : -1;
            const StoryMission* m = s ? missionOf(*s) : nullptr;
            p.heading = "Name", p.edit = true;
            p.title = "A name for this part";
            p.sub = (m ? std::string(m->title) + ", part " : "Part ") + std::to_string(i + 1) + (i >= 0 && stageLabel(*s, i).rfind("Part ", 0) ? ": " + stageLabel(*s, i) : "");
            p.text = "Type a short name in your own words, for example \"Jet ski race\". Please do not copy text of the game. You see the name at once. To share it, choose \"Send scene names\" in the Settings tab.";
            p.about = "Empty: the old name.";
            p.hints = {{ok, "Save"}, {g_padUsed ? "B" : "ESC", "Cancel"}};
            break;
        }
        case L_CONFIRM: {
            const Row& r = g_rows[g_sel];
            const std::string part = g_partSel ? stageLabel(g_parts, g_partSel - 1) : "";
            const auto rows = startRows();
            for (const StartRow s : rows) {
                if (s == S_START) p.rows.push_back({MenuRow::ACTION, "Start the replay", ""});
                if (s == S_METHOD) p.rows.push_back({canQuick(r) ? MenuRow::CHOICE : MenuRow::ACTION, "Method", g_useJump ? "Story jump" : "Quick"});
                if (s == S_PART) p.rows.push_back({MenuRow::OPENS, "Starts at", g_partSel ? part : "The beginning"});
                if (s == S_FAVORITE) {
                    const bool on = isFav(r.id, g_partSel ? g_parts.list[g_partSel - 1].hash : 0);
                    p.rows.push_back({MenuRow::CHOICE, "Favorite", on ? "Yes" : "No", on});
                }
            }
            p.sel = g_startSel, p.count = static_cast<int>(p.rows.size());
            p.heading = r.title;
            p.title = "Before you start";
            p.sub = r.title + (g_partSel ? ": " + part : "");
            p.steps = {"Your saves are backed up first.", "Save by hand before this: a replay uses the autosave slot.",
                       r.hasStart ? g_partSel ? "Start the mission as usual. Then it jumps to the part." : "You land near the mission start." : "Start place not known: you go there yourself.",
                       !g_useJump ? "Method: quick, without a story jump." :
                       r.tab != T_MISSED ? "Method: story jump. The story of this session changes." : "It does not count as finished in your real save.",
                       "Never save by hand during the replay.", "Load your manual save when you are done."};
            if (const std::string& needs = ruleOf(r.id).text; !needs.empty()) p.about = "Needs: " + needs, p.warn = true;
            const StartRow on = rows[g_startSel];
            p.hints = {{ok, on == S_START ? "Start the replay" : on == S_PART ? "Parts" : "Change"}};
            if (on == S_FAVORITE) p.hints.push_back({"< >", "Favorite"});
            else if (canQuick(r)) p.hints.push_back({"< >", "Method"});
            p.hints.push_back({back, "Back"});
        }
    }
    return p;
}

// A small triangle that points to the right or, with BACK, to the left. X is its tip on that side. Returns its width.
static float drawArrow(float x, float mid, bool back, bool on) {
    const int picture = g_ui.pic[on ? back ? U_ARROW_ON_BACK : U_ARROW_ON : back ? U_ARROW_BACK : U_ARROW];
    const float at = slant(x, mid);
    if (picture >= 0) uiBox(back ? at : at - 10, mid - 8, 10, 16, 0, picture);
    else uiText(BOLD, at, mid + 9, 27, back ? 0 : 2, on ? kWhite : kAccent, back ? "\xE2\x80\xB9" : "\xE2\x80\xBA");
    return 10;
}

static void drawRow(const MenuRow& r, float y, float high, float wide, float size, bool on) {
    const float mid = y + high / 2, base = mid + size * 0.36f;
    const uint32_t color = on ? kWhite : kAccent;
    float right = kRowX + wide - 6;
    if (r.kind == MenuRow::SLIDER) {  // 12 leaning bars, and the number at the right
        leanText(ITALIC, right, base, size - 1, 2, color, r.value);
        right -= 72 + 12 * 13;
        for (int i = 0; i < 12; i++) uiLean(right + 13 * static_cast<float>(i), mid - 11, 8, 22, static_cast<float>(i) < r.part * 12 ? color : faint(0.25f));
        return void(leanText(BOLD, kRowX + 12, base, size, 0, kWhite, r.label, right - 20 - (kRowX + 12)));
    }
    if (r.kind != MenuRow::ACTION) right -= drawArrow(right, mid, false, on) + 12;
    if (!r.value.empty()) right -= leanText(ITALIC, right, base, size - 1, 2, color, capital(r.value), 270) + 12;
    if (r.star) right -= leanText(SYMBOL, right, base, size - 1, 2, kGold, "\xE2\x98\x85") + 12;
    if (r.kind == MenuRow::CHOICE) right -= drawArrow(right - 10, mid, true, on) + 12;
    leanText(BOLD, kRowX + 12, base, size, 0, kWhite, r.label, right - 8 - (kRowX + 12));
}

static void drawLeft(const MenuPage& p) {
    const bool low = !p.heading.empty();  // a heading takes the place of one row
    const float first = low ? 308.0f : 256.0f, step = low ? 59.0f : 64.0f, high = step - 6, size = low ? 26.0f : 27.0f;
    if (low) leanText(TITLE, kRowX + 12, kTop + 52, 31, 0, kWhite, upper(p.heading), kLeftW - 76);
    if (p.edit) {
        uiLean(kRowX, first, 538, 58, 0x00000080, g_ui.pic[U_FIELD]);
        // A long name gets smaller. If that is not enough, its end stays in sight, because the player types there.
        std::string t = g_edit.text;
        const float all = uiWide(BOLD, 27, t), letters = all > 490 ? std::max(19.0f, std::floor(27 * 490 / all)) : 27;
        while (t.size() > 1 && uiWide(BOLD, letters, t) > 490) t.erase(0, 1);
        const float w = leanText(BOLD, kRowX + 18, first + 39, letters, 0, kWhite, t);
        if (GetTickCount64() % 1000 < 500) uiLean(kRowX + 21 + w, first + 15, 2, 28, kWhite);
    }
    const auto note = uiWrap(PLAIN, 25, kLeftW - 76, p.note);
    for (size_t i = 0; i < note.size(); i++) leanText(PLAIN, kRowX + 12, first + 34 + 34 * static_cast<float>(i), 25, 0, faint(0.87f), note[i]);

    const int n = static_cast<int>(p.rows.size());
    const bool more = p.count > n && n;  // there are more rows: the scroll bar needs room
    const float wide = more ? 522.0f : 538.0f;
    for (int i = 0; i < n - 1; i++)
        if (i != p.sel && i != p.sel - 1) uiLine(kRowX, first + static_cast<float>(i + 1) * step - 3, wide, 0.16f);
    if (p.sel >= 0 && p.sel < n) {
        // The bright row glides to its new place in about 130 ms. On another page or after a scroll it is there at once.
        static float at = 0;
        static ULONGLONG before = 0;
        static std::string page;
        const ULONGLONG now = GetTickCount64();
        const std::string here = std::to_string(g_level) + ' ' + std::to_string(g_tab) + ' ' + std::to_string(p.top) + ' ' + p.heading;
        const float to = static_cast<float>(p.sel);
        if (here != page || now - before > 200) at = to;
        at += (to - at) * (1 - std::exp(-static_cast<float>(now - before) * 0.022f));
        if (std::fabs(to - at) < 0.01f) at = to;
        before = now, page = here;
        uiLean(kRowX - 14, first + at * step, wide + 28, high, kPink, g_ui.pic[low ? more ? U_LOW_MORE : U_LOW : more ? U_ROW_MORE : U_ROW]);
    }
    for (int i = 0; i < n; i++) drawRow(p.rows[i], first + static_cast<float>(i) * step, high, wide, size, i == p.sel);
    if (more) {
        const float all = static_cast<float>(n) * step - 8, part = all * static_cast<float>(n) / static_cast<float>(p.count);
        uiLean(kLeftX + kLeftW - 22, first, 6, all, faint(0.18f));
        uiLean(kLeftX + kLeftW - 22, first + (all - part) * static_cast<float>(p.top) / static_cast<float>(p.count - n), 6, part, kAccent);
    }
    // The help at the bottom: 2 lines, or 3 for a warning. A longer text gets smaller letters and is never cut.
    float letters = 22;
    auto about = uiWrap(PLAIN, letters, kLeftW - 76, p.about);
    for (; about.size() > (p.warn ? 3u : 2u) && letters > 16; about = uiWrap(PLAIN, letters, kLeftW - 76, p.about)) letters -= 1;
    for (size_t i = 0; i < about.size(); i++)
        leanText(PLAIN, kRowX + 12, kTop + kHigh - 22 - 29 * static_cast<float>(about.size() - 1 - i), letters, 0, p.warn ? kAmber : faint(0.87f), about[i]);
}

static void drawPane(const MenuPage& p) {
    constexpr float x = kPaneX + 36, w = kPaneW - 72, bottom = kTop + kHigh - 22;
    const std::string title = upper(p.title);
    // A long title goes on two smaller lines, for example the name that a player gave to a part.
    if (uiWide(TITLE, 27, title) > w) {
        const auto lines = uiWrap(TITLE, 25, w, title);
        for (size_t i = 0; i < std::min<size_t>(lines.size(), 2); i++) leanText(TITLE, x, kTop + 37 + 29 * static_cast<float>(i), 25, 0, kWhite, lines[i], w);
    } else leanText(TITLE, x, kTop + 62, 36, 0, kWhite, title, w);
    leanText(ITALIC, x, kTop + 96, 24, 0, kAccent, capital(p.sub), w);
    float y = kTop + 124;
    if (!p.by.empty()) leanText(BOLD, x, y + 10, 24, 0, kPink, p.by, w), y += 30;

    const float facts = static_cast<float>(p.facts.size());
    float letters = 23, line = 30;
    auto text = uiWrap(PLAIN, letters, w, p.text);
    if (text.size() > 8) letters = 21, line = 27, text = uiWrap(PLAIN, letters, w, p.text);
    const float textHigh = line * static_cast<float>(text.size());
    if (p.picture >= 0) {  // it takes the room that is left. The pictures are 2:1, and they do not lean
        const float room = bottom - y - 14 - 52 * facts - textHigh, h = std::min(294.0f, room);
        if (h > 60) {
            const float l = slant(x + w / 2, y + h / 2) - h;
            uiBox(l - 2, y - 2, 2 * h + 4, h + 4, (kAccent & 0xFFFFFF00u) | 0x80), uiBox(l, y, 2 * h, h, 0, p.picture), y += h + 12;
        }
    }
    const float step = facts ? std::min(p.picture >= 0 ? 52.0f : 58.0f, (bottom - y - textHigh - 8) / facts) : 0;
    for (const auto& f : p.facts) {
        const float base = y + step / 2 + 8;
        const float free = w - 28 - uiWide(BOLD, 25, f.first);  // two long names share the line
        const float v = leanText(ITALIC, x + w - 4, base, 26, 2, kWhite, capital(f.second), std::max(free, w / 2));
        leanText(BOLD, x + 4, base, 25, 0, faint(0.8f), f.first, w - v - 28);
        uiLine(x, y + step - 2, w, 0.16f);
        y += step;
    }
    if (facts) y += 8;

    std::vector<std::vector<std::string>> steps;
    float lines = 0;
    for (const std::string& s : p.steps) steps.push_back(uiWrap(ITALIC, 25, w - 64, s)), lines += static_cast<float>(steps.back().size());
    if (!steps.empty() && y < kTop + 130) y += 8;
    // The rules for the saves must all be there, so the room between them gets smaller first.
    const float gap = steps.empty() ? 0 : std::clamp((bottom - y - textHigh - 31 * lines) / static_cast<float>(steps.size()), 5.0f, 24.0f);
    for (size_t i = 0; i < steps.size(); i++) {
        uiLean(x, y, 42, 36, kPink, g_ui.pic[U_STEP]);
        leanText(BOLD, x + 21, y + 26, 22, 1, kWhite, std::to_string(i + 1));
        for (const std::string& l : steps[i]) leanText(ITALIC, x + 60, y + 26, 25, 0, kWhite, l), y += 31;
        y += gap;
    }
    for (const std::string& l : text) leanText(PLAIN, x, y + letters, letters, 0, faint(0.87f), l), y += line;
}

static void drawMenu() {
    vhRect(0, 0, 1, 1, 0x00000061);
    const auto& pic = g_ui.pic;
    if (pic[U_TITLE] >= 0) uiBox(slant(kTabX, 200), 118, kTitleW + kLean * 82 + 10, 92, 0, pic[U_TITLE]);  // the card and its shadow
    else uiLean(kTabX + 10, 128, kTitleW, 82, 0x0E1029BF), uiLean(kTabX, 118, kTitleW, 82, kPink);
    uiText(TITLE, slant(kTabX, 200) + 46, 178, 48, 0, kWhite, "MISSION & MOMENTS REPLAY", kTitleW - 60);
    const std::string version = "REPLAY MOD  \xC2\xB7  VERSION " + std::string(kVersion);
    for (const bool front : {false, true}) uiText(BOLD, slant(kTabX + kTitleW + 26, 192) + (front ? 0 : 2), front ? 192.0f : 194.0f, 21, 0, front ? kWhite : 0x000000C0, version);

    uiLean(kLeftX, kTop, kLeftW, kHigh, kGlass, pic[U_LEFT]);
    uiLean(kPaneX, kTop, kPaneW, kHigh, kGlass, pic[U_RIGHT]);
    const bool moments = g_level == L_MOMENTS || (g_level == L_NAME && g_edit.back == L_MOMENTS);  // a running replay has no other pages
    for (int i = 0; i < (moments ? 1 : T_COUNT); i++) {
        const bool on = moments || i == g_tab;
        const float y = kTop + 68 * static_cast<float>(i);
        if (on) uiLean(kTabX - 16, y, 230, 56, kAccent, pic[U_TAB_ON]);
        else uiLean(kTabX, y, 210, 56, kGlass, pic[U_TAB]);
        leanText(BOLD, kTabX + (on ? 10 : 22), y + 38, 27, 0, on ? kDark | 0xFF : kWhite, moments ? "Go to a part" : kTabNames[i], on ? 190.0f : 176.0f);
    }
    const MenuPage p = buildPage();
    drawLeft(p);
    drawPane(p);

    constexpr float keys = 886;
    uiLean(kLeftX, keys, 1292, 48, kGlass, pic[U_KEYS]);
    float x = kLeftX + 36;
    for (const auto& h : p.hints) {
        if (h.first == "< >" && pic[U_ARROW] >= 0) drawArrow(x, keys + 25, true, false), drawArrow(x + 28, keys + 25, false, false), x += 42;
        else x += leanText(BOLD, x, keys + 33, 21, 0, kAccent, h.first) + 14;
        x += leanText(ITALIC, x, keys + 33, 21, 0, kWhite, h.second) + 50;
    }
}

// A card for a message, as in all mods of bwcon: dark glass, a bar in the color of its tone, and the text. Returns its height.
constexpr float kCardW = 520;
constexpr uint32_t kTeal = 0x4FD1C5FF;
static float cardHigh(size_t lines) { return 28 + 32 * static_cast<float>(lines); }
static void drawCard(float x, float y, const std::vector<std::string>& lines, Tone tone, bool title = false) {
    const float h = cardHigh(lines.size());
    uiBox(x, y, kCardW, h, kDark);
    uiBox(x, y, 6, h, tone == WARN ? kAmber : tone == GOOD ? kTeal : kPink, tone == INFO ? g_ui.pic[U_BAR] : -1);
    for (size_t i = 0; i < lines.size(); i++)
        uiText(title && !i ? BOLD : PLAIN, x + 28, y + 39 + 32 * static_cast<float>(i), title && !i ? 27.0f : 24.0f, 0, kWhite, lines[i], kCardW - 44);
}
// The 3D mod lays the interface of the game over the picture, and with it the black bars of a cutscene. What ViceHook drew in
// a bar is then hidden, so the corner starts below the bar. Without that mod the frame is on the bar, where it covers nothing.
// Two signs of a cutscene, because neither is proven alone: a native that ViceHook uses for it, and a picture that does not come
// from the camera of play (two pointers, build 1.0.2.1).
static bool underBar() {
    static ULONGLONG next = 0;
    static int last = 0;
    if (GetTickCount64() < next) return last > 0;
    next = GetTickCount64() + 100;
    int now = 0;
    if (GetModuleHandleW(L"vice_city_3d.dll")) {
        const uint64_t image = gameImage(), play = image ? q64(image + 0x99FECE8) : 0, shown = image ? q64(image + 0x98C14E8) : 0;
        now = (askBool(0x5729033625EDA6F2ull, Args{}) ? 1 : 0) | (play && shown && play != shown ? 2 : 0);
    }
    if (now != last) logf("cutscene in 3D: native %d, other camera %d", now & 1, now >> 1);
    return (last = now) > 0;
}
static float g_drop;  // how much lower the top right corner is now
static void moveCorner() {
    static ULONGLONG before = 0;
    const ULONGLONG now = GetTickCount64();
    const float to = underBar() ? barHigh(g_view.w / g_view.k, g_view.h / g_view.k) : 0;
    g_drop += (to - g_drop) * (1 - std::exp(-static_cast<float>(std::min<ULONGLONG>(now - before, 100)) * 0.02f));
    before = now;
}
static bool g_frameTop;  // the REPLAY MODE frame is in that corner, and the cards stand below it

// The height of all cards above MINE, of all mods. In lines of a 1080 screen.
static float cardsAbove(ULONGLONG now, const Message& mine) {
    float sum = 0;
    for (int i = 0; i < kPlaces; i++) {
        const LONG64 since = g_places[i].since, my = static_cast<LONG64>(mine.since);
        if (g_places[i].until > static_cast<LONG64>(now) && i != mine.place && (since < my || (since == my && i < mine.place))) sum += g_places[i].height;
    }
    return sum;
}
// At the top right, the older ones higher. A card slides in from the right, moves up when one above it goes, and fades out.
static void drawMessages() {
    const ULONGLONG now = GetTickCount64();
    static ULONGLONG before = 0;
    const float step = 1 - std::exp(-static_cast<float>(std::min<ULONGLONG>(now - before, 100)) * 0.022f);
    before = now;
    g_messages.erase(std::remove_if(g_messages.begin(), g_messages.end(), [&](const Message& m) { return m.until && now >= m.until; }), g_messages.end());
    if (g_messages.empty() || (vhWidth && vhWidth("A", 0.02f) <= 0)) return;  // no window of the game yet: the time of a card does not run
    const float oldX = g_view.ox, oldY = g_view.oy, line = g_view.k * 1080 / g_view.h;  // a line of this menu, in lines of a 1080 screen
    g_view.ox = g_view.w - 1920 * g_view.k, g_view.oy = 0;
    for (Message& m : g_messages) {
        const auto lines = uiWrap(PLAIN, 24, kCardW - 44, m.text);
        if (!m.until) {
            m.since = now, m.until = now + m.shown;
            for (int i = 0; i < kPlaces && m.place < 0; i++) {
                const LONG64 old = g_places[i].until;
                if (old > static_cast<LONG64>(now) || InterlockedCompareExchange64(&g_places[i].until, static_cast<LONG64>(m.until), old) != old) continue;
                g_places[i].since = static_cast<LONG64>(now), g_places[i].height = (cardHigh(lines.size()) + 12) * line, m.place = i;
            }
        }
        const float to = 40 + cardsAbove(now, m) / line + (g_frameTop ? 0 : g_drop);
        m.y = m.y < 0 ? to : m.y + (to - m.y) * step;
        const float rest = 1 - std::min(1.0f, static_cast<float>(now - m.since) / 250);
        g_view.fade = std::min(1 - rest, std::min(1.0f, static_cast<float>(m.until - now) / 300));
        drawCard(1920 - 40 - kCardW + rest * rest * rest * 36, m.y, lines, m.tone);
    }
    g_view.ox = oldX, g_view.oy = oldY, g_view.fade = 1;
}
// Stays as long as its reason: at the top in the middle, below the compass. With the open menu: above its title.
static float g_statusEnd;  // where the REPLAY MODE frame ends, if it is at the top in the middle too
static void drawBanner(const std::string& title, const std::string& text, Tone tone) { drawCard(g_open ? slant(kTabX, 200) : 960 - kCardW / 2, g_open ? 14.0f : std::max(84.0f, g_statusEnd), {title, text}, tone, true); }

// In a replay: a small frame with the mission, the part and the rules for the saves, where the player chose.
static void drawStatus(bool example) {
    struct Line { std::string text; Ink ink; float size; uint32_t color; };
    std::string title = "The mission: the part", start;
    std::vector<Line> lines;
    if (!example) {
        const std::string stage = g_want ? "going to " + (stageIndex(g_moments, g_want) >= 0 ? stageLabel(g_moments, stageIndex(g_moments, g_want)) : std::string("the part")) : stageText();
        title = g_now.title + (stage.empty() ? "" : ": " + stage), start = capital(startText());
        // Without this line, it is not clear that the mission must start first.
        if (g_startStage && !g_played && !g_playing) lines.push_back({"Start it, then it jumps to " + g_startName, BOLD, 19, kPink});
    }
    const bool over = g_finished && !example;
    lines.push_back({(over ? "Finished: load your manual save" : "Do not save. Load your manual save after") + (start.empty() ? "" : "  \xC2\xB7  " + start), PLAIN, 18, over ? kAmber : faint(0.85f)});
    constexpr float step = 23, head = 152, most = 560;  // HEAD: the words REPLAY MODE and the red dot
    float width = head + std::min(most, uiWide(BOLD, 20, title));
    for (const Line& l : lines) width = std::max(width, std::min(head + most, uiWide(l.ink, l.size, l.text)));
    const float boxWide = width + 32, boxHigh = 40 + step * static_cast<float>(lines.size());
    const float oldX = g_view.ox, oldY = g_view.oy;
    g_view.ox = g_view.oy = 0;
    Place at = blockAt(g_corner, boxWide, boxHigh, g_view.w / g_view.k, g_view.h / g_view.k);
    // The ammo of a gun stands in the corner, below the money: then the frame moves to the left of it, in about 150 ms.
    static float aside = 0;
    static ULONGLONG before = 0;
    const ULONGLONG now = GetTickCount64();
    const float to = g_corner == TOP_RIGHT && !example && armed() ? 100.0f : 0.0f;
    aside += (to - aside) * (1 - std::exp(-static_cast<float>(std::min<ULONGLONG>(now - before, 100)) * 0.02f));
    before = now, at.x -= aside;
    g_frameTop = g_corner == TOP_RIGHT;
    if (g_frameTop) at.y += g_drop;
    const float x = at.x + 18;
    g_statusEnd = g_corner == TOP_CENTER ? at.y + boxHigh + 12 : 0;
    keepTop(g_corner == TOP_RIGHT ? (at.y + boxHigh + 12 - 40) * g_view.k * 1080 / g_view.h : 0);  // the first card starts at 40
    if (g_clear < kClears - 1) {
        g_view.fade = frameAlpha(g_clear);
        uiBox(at.x, at.y, boxWide, boxHigh, kGlass);
        uiBox(at.x, at.y, 4, boxHigh, kPink, g_ui.pic[U_BAR]);
    }
    g_view.fade = textAlpha(g_clear);
    uiBox(x, at.y + 8, 113, 24, kPink, g_ui.pic[U_PILL]);
    uiText(BOLD, x + 56, at.y + 26, 16, 1, kWhite, "REPLAY MODE", 98);
    if (GetTickCount64() % 1000 < 500) uiText(SYMBOL, x + 123, at.y + 26, 18, 0, 0xFF3030FF, "\xE2\x97\x8F");  // blinks like a recorder
    uiText(BOLD, x + head, at.y + 27, 20, 0, kWhite, title, most);
    float y = at.y + 52;
    for (const Line& l : lines) uiText(l.ink, x, y, l.size, 0, l.color, l.text, head + most), y += step;
    g_view.ox = oldX, g_view.oy = oldY, g_view.fade = 1;
}
