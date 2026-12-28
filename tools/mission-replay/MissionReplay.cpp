// MissionReplay: a ViceHook plugin that starts a finished mission again.
//
// A replay is a throwaway session: back up the saves, let the game's own flow jump (ViceHook `flow jump`) go back to
// the mission's story node, move the player near the start, play, then load the real save. The plugin never writes a
// manual save. After a story jump it changes the date in the autosave. It reads the story to see when the real save is loaded again, and then asks the game for one
// autosave, so that the autosave slot does not keep the story of the replay.
//
// The menu shows a main story mission only if its "complete" flag is set, so it spoils nothing. Side missions that were
// missed have their own tab, and only when their chapter is over.
// Build: see docs/DEVELOPER.md. Self-check: compile with /DMR_SELFTEST.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "flow_read.h"
#include "flow_rules.h"
#include "net_read.h"
#include "player_lists.h"
#include "saves_folder.h"
#include "more_ids.h"
#include "third_party/storylist.h"  // MIT, (c) 2026 Ethan Aldrich: node -> title, kind, chapter

// ---- Pure parts (also built by the self-check) ---------------------------------------------------

struct Vec { float x = 0, y = 0, z = 0, w = 0; };  // two native cells
enum Tab { T_STORY, T_SIDE, T_MISSED, T_FAVS, T_SETTINGS, T_ABOUT, T_COUNT };
struct Row { uint32_t node; std::string id, title; int chapter; Tab tab; bool hasStart; Vec start; };

// The list of ViceHook, and the encounters of the open world that it does not have. The roadside abduction has nine places,
// this is the one north of the motel. The dream and Non-Disclosure Agreement come after it.
static constexpr bool kEncounters = false;  // not ready: the abduction and the dream never started in the game yet
static const std::vector<StoryMission>& allMissions() {
    static const std::vector<StoryMission> all = [] {
        std::vector<StoryMission> out(std::begin(kStory), std::end(kStory));
        if (!kEncounters) return out;
        out.push_back({0xC6C1BE17, "Alien Abduction", "", "Character", 2, 105, false});
        for (StoryMission& m : out)
            for (const OwnTitle& t : kOwnTitles)
                if (t.node == m.node) m.title = t.title;
        return out;
    }();
    return all;
}
static std::string missionId(const StoryMission& m) {
    const MoreId* more = moreId(m.node);
    return more ? more->id : m.id;
}

// Side missions and strangers: the named missions that the Story Recap page does not list.
static bool isSide(const StoryMission& m) {
    const std::string id = missionId(m);
    // Without an id: all but Down to Earth and Here, Kitty Kitty, which the Story Recap page lists.
    if (id.empty() || id.rfind("0x", 0) == 0) return strcmp(m.kind, "Story") != 0 && m.node != 0x018E507B && m.node != 0xDC43C745;
    static const std::set<std::string> ids{"csc_trh_rival", "csc_srs_ropes", "com_sfh_fltpk", "csc_srs_bybst",
        "csc_stu_plane", "csc_stu_party", "csc_trh_plane", "csc_mlm_initi", "csc_mlm_wrhs", "csc_drt_mall",
        "csc_drt_prep", "csc_drt_final", "com_oldf_clot", "up_mlspm", "up_mlspm_confront"};
    return ids.count(id) || id.rfind("css_", 0) == 0;  // css_: strangers
}

// One line of starts.txt: "ID X Y Z".
static bool parseStart(const char* line, std::string& id, Vec& v) {
    char b[64];
    if (sscanf(line, "%63s %f %f %f", b, &v.x, &v.y, &v.z) != 4) return false;
    id = b;
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::fabs(v.x) < 20000 && std::fabs(v.y) < 20000;
}

// The missions to offer. Story and side missions: those that DONE accepts. Missed: side missions of a chapter that is
// over, which are not done or have no id to ask about. A node without a title does not show. Most side missions without
// an id have several nodes (Skunk Apeology 101 has six), so they get one row for each title: the node with an id, or the
// first one. Other titles with several nodes get part numbers.
template <typename Done> static std::vector<Row> buildRows(const std::map<std::string, Vec>& starts, Done done) {
    int chapterNow = 0;  // the latest chapter with a finished story mission
    for (const auto& m : allMissions())
        if (m.id[0] && strcmp(m.kind, "Story") == 0 && m.chapter > chapterNow && done(std::string(m.id))) chapterNow = m.chapter;
    std::vector<Row> rows;
    std::map<std::string, int> total, seen;
    std::set<std::string> known;  // titles that have their row: those with an id, then the first node of the others
    std::map<std::string, uint32_t> way;  // a mission with more than one way to start: the one that is done, else the first
    const auto wayOf = [](const StoryMission& m, const MoreId& more) { return std::string(isSide(m) ? m.title : more.parts); };
    for (const auto& m : allMissions()) {
        if (!missionId(m).empty()) known.insert(m.title);
        if (const MoreId* more = moreId(m.node)) {
            uint32_t& w = way[wayOf(m, *more)];
            if (!w || (!done(std::string(moreId(w)->id)) && done(std::string(more->id)))) w = m.node;
        }
    }
    for (const auto& m : allMissions()) {
        if (const MoreId* more = moreId(m.node); more && way[wayOf(m, *more)] != m.node) continue;
        if (!m.title[0] || strcmp(m.kind, "Task") == 0) continue;
        const std::string id = missionId(m);
        if (id.empty() && !known.insert(m.title).second) continue;
        const bool side = isSide(m), finished = !id.empty() && done(id);
        if (!finished && !(side && m.chapter < chapterNow)) continue;
        auto s = starts.find(id);
        if (s == starts.end()) s = starts.find(placeId(id));
        bool has = !id.empty() && s != starts.end();
        rows.push_back({m.node, id, m.title, m.chapter, !finished ? T_MISSED : side ? T_SIDE : T_STORY, has, has ? s->second : Vec{}});
        total[m.title]++;
    }
    for (Row& r : rows)
        if (total[r.title] > 1) {
            std::string base = r.title;
            r.title += " (part " + std::to_string(++seen[base]) + ")";
        }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.chapter < b.chapter; });
    return rows;
}

// The survey jumps to these nodes, one after the other: the missions of the chapters up to LAST, without tasks and
// without those that start by themselves, because a running mission must not get a jump.
static std::vector<StoryMission> surveyList(int last) {
    std::vector<StoryMission> out;
    for (const auto& m : kStory)
        if (m.chapter <= last && !m.selfStart && strcmp(m.kind, "Task") != 0) out.push_back(m);
    return out;
}

// The answer of `flow ctl` when no jump runs: "controller 0x...  busy 0  ...  IsRunning true".
static bool jumpOver(const std::string& ctl) {
    return ctl.find("  busy 0") != std::string::npos && ctl.find("IsRunning true") != std::string::npos;
}

// Landing places to try, all from the game's own road data: the side of the nearest road, a safe place for a person near
// it, the road itself, and last the mission start. Points around the start are not safe: the player
// gets stuck in walls and behind Raul's gate (Credit Check and Lab Fees). The safe place does not come first:
// it is on the pavement, right at a wall in Credit Check, and the partner comes out inside that wall.
enum LandingTry { LAND_ROADSIDE, LAND_SAFE, LAND_ROAD, LAND_START, kTries };
// The character that a mission wants, from the text of its rule: "play as Lucia, not grouped". Empty: no matter.
static std::string wantedCharacter(const std::string& needs) {
    if (needs.find(" or ") != std::string::npos) return "";  // "play as Jason or Lucia, grouped": both can start it
    return needs.find("play as Lucia") != std::string::npos ? "Lucia" : needs.find("play as Jason") != std::string::npos ? "Jason" : "";
}
// Missions that need the story of their time: Credit Check, because later Raul's gate is open and its intercom is blocked,
// and the preparation of the bank heist, a chain of missions that shares Raul's door.
static bool needsJump(const std::string& id) { return id == "rob_bank" || id.rfind("ban_", 0) == 0; }
// True when another mission starts at the same place. The story can have that one waiting there, and then it starts
// instead: in the quick replay of Safe Word, the intercom started Hidden Charges.
static bool sharedPlace(const std::string& id, const std::map<std::string, Vec>& starts) {
    auto me = starts.find(id);
    return me != starts.end() && std::any_of(starts.begin(), starts.end(), [&](const auto& o) {
        return o.first != id && std::hypot(o.second.x - me->second.x, o.second.y - me->second.y) < 40;
    });
}
// A road near the start, not on a bridge over it and not far away.
static bool nearStart(Vec start, Vec p) {
    return std::hypot(p.x - start.x, p.y - start.y) < 250 && std::fabs(p.z - start.z) < 15 && (p.x != 0 || p.y != 0);
}
// The game locks a mission ("leave the area", flag 12) when it comes on offer with the player already in its area. 16 m
// was too close (Day Release). All landings from 43 m to 75 m worked.
static constexpr float kMinLanding = 40;
static bool farEnough(Vec start, Vec p) { return std::hypot(p.x - start.x, p.y - start.y) >= kMinLanding; }
// The heading of the game from A to B, in radians: 0 is north, and it grows to the left.
static float headingTo(Vec a, Vec b) { return std::atan2(a.x - b.x, b.y - a.y); }
// The place D meters in front of A.
static Vec aheadOf(Vec a, float heading, float d) { return a.x -= std::sin(heading) * d, a.y += std::cos(heading) * d, a; }
// What the rule of a mission says about the partner: 1 needed, -1 not allowed, 0 no matter.
static int partnerRule(const std::string& needs) {
    // Two characters with two rules: only the mission itself knows (flag 14), so do not end a group.
    if (needs.find(" or ") != std::string::npos && needs.find(", grouped") != std::string::npos) return 1;
    if (needs.find("not grouped") != std::string::npos) return -1;
    return needs.find("grouped") != std::string::npos ? 1 : 0;
}

// The player went down through the ground: far below the landing place but still over it, or very far below.
static bool fellThrough(Vec landed, Vec p) {
    const float drop = landed.z - p.z;
    return drop > 100 || (drop > 10 && std::hypot(p.x - landed.x, p.y - landed.y) < 30);
}

// The real save is back when every node that was finished before the jump is finished again.
static bool restored(const std::set<uint32_t>& before, const std::set<uint32_t>& now) {
    return !before.empty() && std::includes(now.begin(), now.end(), before.begin(), before.end());
}

// The story changes for one to three minutes after a jump. It is calm when its active list did not change for a while.
static bool settled(unsigned long long sinceJump, unsigned long long sinceChange) {
    return (sinceJump > 50000 && sinceChange > 10000) || sinceJump > 180000;
}

// A quick replay that was not ended by a load of the real save leaves its mission switched on in the autosave. FINISHED
// is the number of finished nodes now, BEFORE the number at the start of that replay: an older save has fewer, and there
// the mission can be open for real.
static bool needsRepair(bool done, size_t finished, size_t before) { return !done && before > 0 && finished >= before; }

// A story jump was not ended by a load of the real save, and the game was closed. The game can open the autosave of that
// replay at its next start. FIRST: the story that the game opened by itself. A save that the player loaded by hand can be
// an early one, so there the mission of the replay (OFFERED) must tell. The real save has 2 to 4 finished nodes less after a
// load than before it, a replay has hundreds less.
static bool replayStory(bool first, bool offered, size_t finished, size_t before) { return finished < before && (offered || (first && finished + 20 < before)); }

// "LB+LS": the buttons of the controller to press together. 0: none, or a name that is not known.
static const struct { const char* name; unsigned bit; } kPadNames[] = {
    {"LB", 0x0100}, {"RB", 0x0200}, {"LS", 0x0040}, {"RS", 0x0080}, {"View", 0x0020}, {"Menu", 0x0010}, {"A", 0x1000}, {"B", 0x2000},
    {"X", 0x4000}, {"Y", 0x8000}, {"Up", 0x0001}, {"Down", 0x0002}, {"Left", 0x0004}, {"Right", 0x0008}};
static unsigned padOf(const std::string& text) {
    unsigned bits = 0;
    std::stringstream in(text);
    for (std::string part; std::getline(in, part, '+');) {
        unsigned bit = 0;
        part.erase(std::remove(part.begin(), part.end(), ' '), part.end());
        for (const auto& n : kPadNames)
            if (_stricmp(part.c_str(), n.name) == 0) bit = n.bit;
        if (!bit) return 0;
        bits |= bit;
    }
    return bits;
}
static std::string padName(unsigned bits) {
    std::string out;
    for (const auto& n : kPadNames)
        if (bits & n.bit) out += (out.empty() ? "" : " + ") + std::string(n.name);
    return out;
}

// October 29, 2002, 12:00 UTC: the day of the first Vice City. Autosaves of a story jump get this time.
constexpr uint64_t kViceCityDay = 1035892800ull;

// The header of a save: its time, and the checksums that hold it (public FORMAT.txt of the save editor by Ethan Aldrich;
// tools/copy-slot.ps1 uses the same). DATA is file 0 of a slot, INFO file 1.
static uint32_t jenkins(const std::string& b, size_t at, size_t n, uint32_t h) {
    for (size_t i = at; i < at + n; i++) h += static_cast<uint32_t>(static_cast<signed char>(b[i])), h += h << 10, h ^= h >> 6;
    h += h << 3, h ^= h >> 11, h += h << 15;
    return h;
}
static uint32_t get32(const std::string& b, size_t at) { uint32_t v; memcpy(&v, b.data() + at, 4); return v; }
static void putBytes(std::string& b, size_t at, const void* v, size_t n) { memcpy(&b[at], v, n); }
static uint32_t dataSum(const std::string& data) { return jenkins(data.substr(0, 0x160) + std::string(4, '\0') + data.substr(0x164, 0xC), 0, 0x170, 0x4BF672ED); }
static uint32_t infoSum(const std::string& info) {
    uint32_t h = jenkins(info, 0x24, 0x100, jenkins(info, 0x10, 8, 0));
    for (size_t at : {0x18, 0x1C, 0x20, 0x08}) h = jenkins(info, at, 4, h);
    return h;
}
static bool goodSave(const std::string& data, const std::string& info) {
    return data.size() > 0x170 && info.size() == 0x128 && data.compare(0, 4, "ASAV") == 0 && get32(data, 0x160) == dataSum(data) &&
           get32(info, 8) == jenkins(data, 0, data.size(), 0) && get32(info, 12) == infoSum(info);
}
static void stampSave(std::string& data, std::string& info, uint64_t time) {
    putBytes(data, 0x20, &time, 8), putBytes(info, 0x10, &time, 8);
    uint32_t v = dataSum(data);
    putBytes(data, 0x160, &v, 4);
    v = jenkins(data, 0, data.size(), 0);
    putBytes(info, 8, &v, 4);
    v = infoSum(info);
    putBytes(info, 12, &v, 4);
}

// The first visible row, so that SEL is on a page of PAGE rows.
static int scrollTop(int top, int sel, int page) { return sel < top ? sel : sel >= top + page ? sel - page + 1 : top; }

// One line of details.txt: "ID<TAB>TEXT".
static bool parseDetail(const std::string& line, std::string& id, std::string& text) {
    size_t tab = line.find('\t');
    if (tab == 0 || tab == std::string::npos) return false;
    id = line.substr(0, tab);
    text = line.substr(tab + 1);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    return !text.empty();
}

// One line of rules.txt: "ID<TAB>FROM<TAB>TO<TAB>CONTENT<TAB>TEXT". FROM -1: any hour. CONTENT: the 16-byte id of the
// world event that starts the mission, as two native cells.
struct Rule { int from = -1, to = -1; std::string text; uint64_t content[2] = {}; };
static bool parseRule(const std::string& line, std::string& id, Rule& r) {
    char b[64], hex[33];
    int at = 0;
    r = Rule{};
    if (sscanf(line.c_str(), "%63[^\t]\t%d\t%d\t%32[0-9a-f]%n", b, &r.from, &r.to, hex, &at) != 4 || strlen(hex) != 32) return false;
    if (r.from < -1 || r.from > 23 || r.to < -1 || r.to > 24) return false;
    if (static_cast<size_t>(at) >= line.size() || line[static_cast<size_t>(at)] != '\t') return false;
    for (int i = 0; i < 16; i++) {  // the bytes in file order
        unsigned v = 0;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1) return false;
        r.content[i / 8] |= static_cast<uint64_t>(v) << (8 * (i % 8));
    }
    id = b;
    r.text = line.substr(static_cast<size_t>(at) + 1);
    while (!r.text.empty() && (r.text.back() == '\n' || r.text.back() == '\r')) r.text.pop_back();
    return true;
}
// As the game checks it: FROM is in the window, TO is not. A window can go over midnight.
static bool hourOk(const Rule& r, int hour) {
    if (r.from < 0) return true;
    return r.from < r.to ? hour >= r.from && hour < r.to : hour >= r.from || hour < r.to;
}
// The last hour of the window. The hour does not matter for the mission: Day Release sets its own clock at each part.
static int goodHour(const Rule& r) { return (r.to + 23) % 24; }

// The row after STEP. A single press goes around the ends; a held key (WRAP false) stops there.
static int moveSel(int sel, int step, int count, bool wrap) {
    if (count <= 0) return 0;
    int to = sel + step;
    if (to >= 0 && to < count) return to;
    int end = to < 0 ? 0 : count - 1;
    return wrap && sel == end ? count - 1 - end : end;
}

// Milliseconds to the next repeat of a key that is held for HELD ms: slow first, then fast.
static int repeatDelay(unsigned long long held) { return held < 1500 ? 90 : 35; }

// The stages of one mission script, from stages.txt (tools/stages): "SCRIPT CLASS OFFSET MISSION HASH=name HASH=name ...".
struct Stage { uint32_t hash; std::string name; };
struct Stages { uint32_t script = 0, offset = 0, mission = 0; uint64_t cls = 0; std::vector<Stage> list; };
static bool parseStages(const std::string& line, Stages& s) {
    s = {};
    int at = 0;
    unsigned long long cls = 0;
    if (sscanf(line.c_str(), "%x %llx %x %x%n", &s.script, &cls, &s.offset, &s.mission, &at) != 4 || (s.offset != 0x70 && s.offset != 0x18)) return false;
    s.cls = cls;
    for (size_t p = at; (p = line.find_first_not_of(" \r\n", p)) != std::string::npos;) {
        const size_t end = std::min(line.find_first_of(" \r\n", p), line.size()), eq = line.find('=', p);
        if (eq == std::string::npos || eq > end) return false;
        std::string name = line.substr(eq + 1, end - eq - 1);
        std::replace(name.begin(), name.end(), '_', ' ');
        s.list.push_back({static_cast<uint32_t>(strtoul(line.substr(p, eq - p).c_str(), nullptr, 16)), name});
        p = end;
    }
    return s.list.size() >= 2;
}
static int stageIndex(const Stages& s, uint32_t hash) {
    for (size_t i = 0; i < s.list.size(); i++)
        if (s.list[i].hash == hash) return static_cast<int>(i);
    return -1;
}

// "drive to club" -> "Drive to club", "intro cs" -> "Intro cutscene", no name -> "Part 7".
static std::string stageLabel(const Stages& s, int i) {
    std::string n = s.list[i].name;
    if (n.empty()) return "Part " + std::to_string(i + 1);
    if (n == "introcs" || n == "outrocs") n.insert(5, " ");
    if (n.size() > 3 && n.compare(n.size() - 3, 3, " cs") == 0) n.replace(n.size() - 2, 2, "cutscene");
    n[0] = static_cast<char>(toupper(static_cast<unsigned char>(n[0])));
    return n;
}
// Later names win: first stages.txt, then the good names from all players, then the player's own names.
static void applyNames(Stages& s, const std::vector<SceneName>& names) {
    for (const SceneName& n : names)
        if (n.script == s.script)
            if (const int i = stageIndex(s, n.stage); i >= 0) s.list[i].name = n.name;
}
// The mission of a script, or null.
static const StoryMission* missionOf(const Stages& s) {
    for (const auto& m : kStory)
        if (const std::string id = missionId(m); s.mission && !id.empty() && idHash(partsId(id)) == s.mission) return &m;
    return nullptr;
}
static Submission submissionOf(const Stages& s, int i, const std::string& name) {
    const StoryMission* m = missionOf(s);
    return {s.script, s.list[i].hash, (m ? std::string(m->title) : "mission not known") + ", part " + std::to_string(i + 1), name, !m || m->chapter > 3};
}
static std::string clip(const std::string& s, size_t width) { return s.size() <= width ? s : s.substr(0, width - 3) + "..."; }
// How to ask a mission for the stage WANT: the stage to write to the mission, and the option of the pause menu. "Skip"
// goes to the stage after the written one, and the mission then repairs what the player missed, for example the clothes.
// "Retry" starts at the written stage itself, without repairs: for the first stage, and when the skip did not work.
struct Ask { uint32_t write; int option; };
constexpr int kRetry = 1, kSkip = 4;
static Ask askFor(const Stages& s, uint32_t want, int tries) {
    const int i = stageIndex(s, want);
    if (i > 0 && tries == 0) return {s.list[i - 1].hash, kSkip};
    return {want, kRetry};
}
// The only script that has all stages of SEEN, or null.
static const Stages* onlyScript(const std::vector<Stages>& all, const std::set<uint32_t>& seen) {
    const Stages* one = nullptr;
    for (const Stages& s : all)
        if (std::all_of(seen.begin(), seen.end(), [&](uint32_t h) { return stageIndex(s, h) >= 0; })) {
            if (one) return nullptr;
            one = &s;
        }
    return seen.empty() ? nullptr : one;
}

// The place of the REPLAY MODE frame. The names and their order are the same as in HUD Meters.
enum Corner { TOP_LEFT, TOP_CENTER, TOP_RIGHT, BOTTOM_LEFT, BOTTOM_RIGHT, CORNERS };
static const char* const kCornerNames[CORNERS] = {"top left", "top center", "top right", "bottom left", "bottom right"};
static int cornerOf(const std::string& name) {
    for (int i = 0; i < CORNERS; i++)
        if (name == kCornerNames[i]) return i;
    return TOP_RIGHT;
}
// How clear the frame is. At 100% the frame is gone, but the text never is: it has the rule "Do not save".
constexpr int kClears = 5;
static const char* const kClearNames[kClears] = {"0%", "25%", "50%", "75%", "100%"};
static int clearOf(int percent) { return std::clamp((percent + 12) / 25, 0, kClears - 1); }
constexpr float frameAlpha(int clear) { return 1 - 0.25f * static_cast<float>(clear); }
constexpr float textAlpha(int clear) { return 1 - 0.1f * static_cast<float>(clear); }
// Where the frame starts, in points of a screen that is WIDE x HIGH. At the top right it is in the corner, in the black bar
// above the picture of a loading screen (about 100 points). The others stay clear of the bars, the compass and the map.
struct Place { float x, y; };
static Place blockAt(int corner, float width, float height, float wide, float high) {
    const bool right = corner == TOP_RIGHT || corner == BOTTOM_RIGHT, bottom = corner == BOTTOM_LEFT || corner == BOTTOM_RIGHT;
    return {corner == TOP_CENTER ? (wide - width) / 2 : right ? wide - 40 - width : 40,
            bottom ? high * 0.80f - height : corner == TOP_RIGHT ? 10 : corner == TOP_CENTER ? 84 : high * 0.104f};
}
// How high the black bar above the picture of a cutscene is, in the same points: the picture is 2:1. Measured at 16:9: 60 of 1080.
static float barHigh(float wide, float high) { return std::max(60.0f, (high - wide / 2) / 2); }

// The good names from all players. The workflow scene-names.yml puts each name there that the owner approved.
static const wchar_t* const kNamesHost = L"raw.githubusercontent.com";
static const wchar_t* const kNamesPath = L"/bwcon/vice-mission-replay/main/tools/stages/player_names.txt";
constexpr size_t kNamesBytes = 1 << 20;

// The addresses in this file are of build 1.0.2.1: its build time and size. A native runner can have the same code at the same
// places, with sections of its own behind it, so a larger image is fine. Size alone would let a later build in.
static bool rightBuild(const unsigned char* image) {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0xE00) return false;  // the headers are in the first page
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
    return nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.TimeDateStamp == 0x6AF783D4 && nt->OptionalHeader.SizeOfImage >= 0xB06D000;
}

#ifdef MR_SELFTEST
#undef NDEBUG
#include <cassert>
static std::string slurp(const std::string& path) {
    std::string out;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        char b[65536];
        for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0;) out.append(b, n);
        fclose(f);
    }
    return out;
}
int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "online")) {  // a check of the real download
        std::string text, none;
        const bool came = readWeb(kNamesHost, kNamesPath, kNamesBytes, text), wrong = readWeb(kNamesHost, L"/bwcon/vice-mission-replay/main/no-such-file", kNamesBytes, none);
        const bool big = readWeb(kNamesHost, kNamesPath, 100, none), host = readWeb(L"no-such-host.invalid", L"/", 100, none);
        printf("came %d, %zu names. Must be 0: missing file %d, too big %d, no host %d\n", came, parseSharedNames(text).size(), wrong, big, host);
        return came && !wrong && !big && !host && !parseSharedNames(text).empty() ? 0 : 1;
    }
    if (argc == 2) {  // a check with the folder of a real save (SARC...\v1): only reads
        std::string data = slurp(std::string(argv[1]) + "\\0"), info = slurp(std::string(argv[1]) + "\\1");
        const std::string old = data;
        bool good = goodSave(data, info);
        stampSave(data, info, kViceCityDay);
        printf("good %d, after the stamp %d, story the same %d\n", good, goodSave(data, info), old.substr(0x170) == data.substr(0x170));
        return 0;
    }
    {
        unsigned char page[0x1000] = {};
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(page);
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(page + 0x80);
        assert(!rightBuild(page));
        dos->e_magic = IMAGE_DOS_SIGNATURE, dos->e_lfanew = 0x80, nt->Signature = IMAGE_NT_SIGNATURE;
        auto fits = [&](DWORD time, DWORD size) { return nt->FileHeader.TimeDateStamp = time, nt->OptionalHeader.SizeOfImage = size, rightBuild(page); };
        assert(fits(0x6AF783D4, 0xB06D000) && fits(0x6AF783D4, 0xB073000));  // the game, and a native runner with two more sections
        assert(!fits(0x6AF783D4, 0xB06C000) && !fits(0x6AF783D5, 0xB06D000) && !fits(0x6AF783D5, 0xB073000));
        dos->e_lfanew = 0x7FFFFFFF;
        assert(!fits(0x6AF783D4, 0xB06D000));
    }
    std::string id;
    Vec v;
    assert(parseStart("ban_safe -100.5 200.5 2.5\n", id, v) && id == "ban_safe" && v.x < -100 && v.z > 2);
    assert(!parseStart("\n", id, v) && !parseStart("ban_safe 1 2\n", id, v) && !parseStart("a 1 99999 2\n", id, v));
    std::map<std::string, Vec> starts{{"ban_safe", {1, 2, 3, 0}}};
    auto all = buildRows(starts, [](const std::string&) { return true; });
    auto none = buildRows(starts, [](const std::string&) { return false; });
    assert(none.empty() && !all.empty());
    int safe = 0, parts = 0, side = 0, pipework = 0;
    for (size_t i = 0; i < all.size(); i++) {
        assert((!all[i].id.empty() || all[i].tab == T_MISSED) && (!i || all[i - 1].chapter <= all[i].chapter));
        if (all[i].id == "ban_safe") safe++, assert(all[i].node == 0x8A7DD197 && all[i].hasStart);
        if (all[i].id == "bil_wheel") assert(!all[i].hasStart && all[i].tab == T_STORY);
        if (all[i].title == "Pipework") pipework++, assert(all[i].id == "com_kbos_neighb" && all[i].tab == T_STORY);
        side += all[i].tab == T_SIDE;
        if (all[i].title.rfind("Dubious Provenance (part ", 0) == 0) parts++;
    }
    assert(safe == 1 && parts == 5 && pipework == 1 && side >= 15);
    // Only Safe Word is done: chapter 3 is open, so the side missions of chapters 1 and 2 are missed. No other main
    // mission and nothing from chapter 3 on shows.
    int missed = 0;
    for (const Row& r : buildRows(starts, [](const std::string& i) { return i == "ban_safe"; })) {
        if (r.id == "ban_safe") { assert(r.tab == T_STORY); continue; }
        assert(r.tab == T_MISSED && r.chapter < 3 && r.title != "Down to Earth" && r.title != "Coming Home");
        missed++;
        if (r.id == "css_farmtr") missed += 100;
        if (r.title == "Aerial Application" || r.title == "The Final Flush" || r.title == "Twin Flames") missed += 1000;
    }
    assert(missed > 3100 && missed < 3200);  // each of these has several nodes and one row
    // Skunk Apeology 101 has one node with an id and five without. When it is done, no node of it is "missed".
    int skunk = 0;
    for (const Row& r : buildRows(starts, [](const std::string& i) { return i == "ban_safe" || i == "css_mmgmp"; }))
        if (r.title.rfind("Skunk Apeology 101", 0) == 0) skunk++, assert(r.id == "css_mmgmp" && r.tab == T_SIDE);
    assert(skunk == 1 && std::size(kStory) == 266);
    for (const Row& r : all) assert(!r.title.empty());
    {  // the abduction and the dream: missed when chapter 2 is over, side missions when they are done
        for (const bool played : {false, true}) {
            int found = 0;
            for (const Row& r : buildRows({{"0x5B09A922", {1, 2, 3, 0}}}, [&](const std::string& i) { return i == "ban_safe" || (played && (i == "0x5B09A922" || i == "0x7884441A")); }))
                if (r.title == "Alien Abduction" || r.title == "Alien Dream") found++, assert(r.chapter == 2 && r.tab == (played ? T_SIDE : T_MISSED) && (r.title == "Alien Dream" || r.hasStart) && (!played || r.title != "Alien Dream" || r.id == "0x7884441A"));
            assert(found == (kEncounters ? 2 : 0));
        }
        assert(idHash("0x5B09A922") == 0x5B09A922 && idHash("ban_safe") == joaat("ban_safe") && partsId("0x7884441A") == "0xCCDD0C0A");
    }
    // Crosstown Traffic has two ways to start. The one that is done shows, with its own start place.
    {
        std::map<std::string, Vec> boats{{"rob_boat_j", {1, 2, 3, 0}}, {"rob_boat_l", {4, 5, 6, 0}}};
        for (const std::string way : {"rob_boat_j_jason", "rob_boat_l_lucia"}) {
            int seen = 0;
            for (const Row& r : buildRows(boats, [&](const std::string& i) { return i == "ban_safe" || i == way; }))
                if (r.title.rfind("Crosstown Traffic", 0) == 0) seen++, assert(r.title == "Crosstown Traffic" && r.id == way && r.tab == T_STORY && r.hasStart && r.start.x == (way == "rob_boat_l_lucia" ? 4.0f : 1.0f));
            assert(seen == 1);
        }
        assert(partsId("rob_boat_l_lucia") == "rob_boat" && recapId("rob_boat_l_lucia") == "rob_boat_j" && recapId("bil_motel_violent") == "bil_motel" && recapId("ant_recov") == "ant_intro" && partsId("ban_safe") == "ban_safe");
    }
    for (const auto& m : surveyList(2)) assert(m.chapter <= 2 && !m.selfStart);
    assert(surveyList(3).size() > surveyList(2).size() && surveyList(2).size() > 20 && surveyList(0).empty());
    assert(jumpOver("controller 0x263ED4B30  busy 0  +57 0  +58 1  IsRunning true  api 0x1"));
    assert(!jumpOver("controller 0x263ED4B30  busy 1  +57 0  +58 1  IsRunning false  api 0x1") && !jumpOver(""));
    Vec s{100, 200, 5, 0};
    assert(!farEnough({-2246.8f, -5273.6f, 4, 0}, {-2231.1f, -5271.0f, 2.6f, 0}) && farEnough({-359.3f, 1693.6f, 3.3f, 0}, {-395.8f, 1665.3f, 1.9f, 0}));  // Day Release, Credit Check
    assert(nearStart(s, {150, 250, 2, 0}) && !nearStart(s, {100, 500, 5, 0}) && !nearStart(s, {100, 200, 30, 0}) && !nearStart({1, 1, 0, 0}, {}));
    assert(std::fabs(headingTo({0, 0, 0, 0}, {0, 5, 0, 0})) < 0.01f && std::fabs(headingTo({0, 0, 0, 0}, {-5, 0, 0, 0}) - 1.5708f) < 0.01f && std::fabs(headingTo({0, 0, 0, 0}, {5, 0, 0, 0}) + 1.5708f) < 0.01f);
    assert(std::fabs(aheadOf({1, 1, 0, 0}, 1.5708f, 8).x + 7) < 0.01f && std::fabs(aheadOf({1, 1, 0, 0}, 0, 8).y - 9) < 0.01f);
    assert(partnerRule("play as Jason, not grouped; 7:00 to 17:00") == -1 && partnerRule("Jason and Lucia grouped") == 1 && partnerRule("play as Lucia, grouped with the other") == 1 && partnerRule("") == 0);
    assert(needsJump("rob_bank") && needsJump("ban_safe") && !needsJump("bil_fun"));
    std::map<std::string, Vec> places{{"a", {0, 0, 0, 0}}, {"b", {10, 10, 0, 0}}, {"c", {500, 0, 0, 0}}};
    assert(sharedPlace("a", places) && sharedPlace("b", places) && !sharedPlace("c", places) && !sharedPlace("x", places));
    assert(restored({1, 2}, {1, 2, 3}) && !restored({1, 2}, {1, 3}) && !restored({}, {1}));
    assert(fellThrough(s, {101, 201, -10, 0}) && fellThrough(s, {900, 200, -200, 0}));
    assert(!fellThrough(s, {101, 201, 1, 0}) && !fellThrough(s, {200, 200, -10, 0}) && !fellThrough(s, {100, 200, 60, 0}));
    assert(!settled(42000, 41000) && !settled(60000, 500) && settled(60000, 11000) && settled(181000, 0));
    std::string data(0x200, 'x'), info(0x128, '\x90');
    data.replace(0, 4, "ASAV");
    assert(!goodSave(data, info));
    stampSave(data, info, kViceCityDay);
    assert(goodSave(data, info) && get32(data, 0x20) == kViceCityDay && get32(info, 0x10) == kViceCityDay);
    data[0x1F0] = 'y';
    assert(!goodSave(data, info) && !goodSave("", ""));
    assert(replayStory(true, false, 1395, 1602) && replayStory(false, true, 1078, 1602) && !replayStory(false, false, 825, 1602) && !replayStory(true, true, 1602, 1602) && !replayStory(true, false, 1602, 1604));
    assert(padOf("LB+LS") == 0x0140 && padOf("rb + view") == 0x0220 && !padOf("none") && !padOf("") && !padOf("LB+what") && padName(0x0140) == "LB + LS");
    assert(needsRepair(false, 1603, 1602) && !needsRepair(true, 1603, 1602) && !needsRepair(false, 900, 1602) && !needsRepair(false, 5, 0));
    assert(scrollTop(0, 5, 3) == 3 && scrollTop(3, 2, 3) == 2 && scrollTop(1, 2, 3) == 1);
    assert(moveSel(0, -1, 5, true) == 4 && moveSel(4, 1, 5, true) == 0 && moveSel(2, 1, 5, true) == 3);
    assert(moveSel(0, -1, 5, false) == 0 && moveSel(4, 1, 5, false) == 4);  // held: stop at the ends
    assert(moveSel(1, -14, 5, true) == 0 && moveSel(3, 14, 5, true) == 4 && moveSel(4, 14, 5, true) == 0);
    assert(moveSel(0, 1, 0, true) == 0 && moveSel(0, 1, 1, true) == 0);
    assert(repeatDelay(400) > repeatDelay(2000));
    std::string text;
    assert(parseDetail("ban_safe\tA text here\r\n", id, text) && id == "ban_safe" && text == "A text here");
    assert(!parseDetail("no tab\n", id, text) && !parseDetail("\tx\n", id, text) && !parseDetail("a\t\n", id, text));
    Rule rule;
    const std::string content = "707a6fc69664aa46a67324ee6dc0c646";
    assert(parseRule("bil_fun\t7\t17\t" + content + "\tplay as Jason\r\n", id, rule) && id == "bil_fun" && rule.text == "play as Jason");
    assert(rule.content[0] == 0x46AA6496C66F7A70ull && rule.content[1] == 0x46C6C06DEE2473A6ull);
    assert(hourOk(rule, 7) && hourOk(rule, 16) && !hourOk(rule, 17) && !hourOk(rule, 3) && goodHour(rule) == 16 && hourOk(rule, goodHour(rule)));
    Rule night;
    night.from = 20, night.to = 5;
    assert(hourOk(night, 23) && hourOk(night, 2) && !hourOk(night, 5) && !hourOk(night, 12) && hourOk(night, goodHour(night)));
    assert(hourOk(Rule{}, 12) && !parseRule("x\t1\n", id, rule) && !parseRule("x\t99\t3\t" + content + "\ta\n", id, rule));
    assert(!parseRule("x\t1\t3\t707a\ta\n", id, rule) && parseRule("x\t-1\t-1\t" + content + "\t\n", id, rule) && rule.text.empty());
    Stages stages;
    assert(parseStages("7937EE84 15904341D72D8A53 70 A4F1724D 33824F3B=introcs F5C6C29F=drive_to_club FF44002E=\n", stages));
    assert(stages.script == 0x7937EE84 && stages.cls == 0x15904341D72D8A53ull && stages.mission == joaat("bil_fun") && stages.offset == 0x70 && stages.list.size() == 3);
    assert(stages.list[1].name == "drive to club" && stages.list[2].name.empty() && stageIndex(stages, 0xFF44002E) == 2 && stageIndex(stages, 0) == -1);
    assert(stageLabel(stages, 0) == "Intro cutscene" && stageLabel(stages, 1) == "Drive to club" && stageLabel(stages, 2) == "Part 3");
    assert(wantedCharacter("play as Lucia, not grouped") == "Lucia" && wantedCharacter("play as Jason") == "Jason" && wantedCharacter("Jason and Lucia grouped").empty() && wantedCharacter("play as Jason or Lucia, grouped").empty() && partnerRule("play as Jason, not grouped or Lucia, grouped") == 1 && partnerRule("play as Jason or Lucia, not grouped") == -1);
    {
        FlowRow r;
        std::vector<FlowRow> rows;
        for (const char* l : {"done 1 A1", "done 2 A1", "while 3 A2", "map 4 B1 C1 1", "map 5 B1 C2 0", "map 6 B2 C1 0"}) assert(parseFlowRow(l, r)), rows.push_back(r);
        assert(!parseFlowRow("map 4 B1 C1", r) && !parseFlowRow("x 4 B1", r) && !parseFlowRow("", r) && rows[3].now && !rows[4].now);
        auto any = [](uint32_t) { return true; };
        assert((leftFlags(rows, {3}, {2}, any).empty()) && (leftFlags(rows, {}, {}, any) == std::set<uint32_t>{0xA1, 0xA2}) && (leftFlags(rows, {1}, {3}, any).size() == 2));
        auto c1 = [](uint32_t) { return 0xC1u; };
        Offer o;
        std::vector<Offer> offers;
        for (const char* l : {"offer A 0100000000000000ff00000000000000", "offer B 0100000000000000ff00000000000000", "offer C 02000000000000000000000000000000"}) assert(parseOffer(l, o)), offers.push_back(o);
        assert(offers[0].content[0] == 1 && offers[0].content[1] == 0xFF && !parseOffer("offer A 01", o) && !parseOffer("map 4 B1 C1 1", o) && !parseFlowRow("offer A 0100000000000000ff00000000000000", r));
        assert(leftOffers(offers, {0xA, 0xC}, {0xB}).size() == 1 && leftOffers(offers, {0xA}, {}).size() == 1 && leftOffers(offers, {}, {0xA}).empty());
        assert(leftPlaces(rows, {}, c1).size() == 2 && leftPlaces(rows, {5}, c1).size() == 1 && leftPlaces(rows, {4, 6}, c1).empty() && leftPlaces(rows, {}, [](uint32_t) { return 7u; }).empty());
    }
    assert(cornerOf("bottom left") == BOTTOM_LEFT && cornerOf("") == TOP_RIGHT);
    assert(blockAt(TOP_RIGHT, 400, 84, 1920, 1080).x == 1480 && blockAt(TOP_RIGHT, 400, 84, 1920, 1080).y + 84 < 100);
    assert(blockAt(TOP_CENTER, 400, 84, 1920, 1080).x == 760 && blockAt(BOTTOM_LEFT, 400, 84, 1920, 1080).y + 84 < 865);
    assert(barHigh(1920, 1080) == 60 && barHigh(1728, 1080) == 108 && barHigh(3840, 1080) == 60);
    assert(clearOf(0) == 0 && clearOf(50) == 2 && clearOf(60) == 2 && clearOf(100) == 4 && clearOf(-5) == 0 && clearOf(999) == 4);
    assert(frameAlpha(4) == 0 && textAlpha(4) > 0.5f);
    assert(askFor(stages, 0xF5C6C29F, 0).write == 0x33824F3B && askFor(stages, 0xF5C6C29F, 0).option == kSkip);
    assert(askFor(stages, 0xF5C6C29F, 1).write == 0xF5C6C29F && askFor(stages, 0xF5C6C29F, 1).option == kRetry);
    assert(askFor(stages, 0x33824F3B, 0).write == 0x33824F3B && askFor(stages, 0x33824F3B, 0).option == kRetry);
    Stages other;
    assert(parseStages("11111111 2222222222222222 18 0 33824F3B=intro_cs 00000005=", other) && stageLabel(other, 0) == "Intro cutscene");
    assert(!onlyScript({stages, other}, {0x33824F3B}) && !onlyScript({stages, other}, {}) && !onlyScript({stages, other}, {7}));
    assert(onlyScript({stages, other}, {0x33824F3B, 0xF5C6C29F})->script == 0x7937EE84);
    Favorite fav;
    assert(parseFavorite("ban_safe 3766EB3E\r\n", fav) && fav.id == "ban_safe" && fav.stage == 0x3766EB3E && !parseFavorite("\n", fav));
    assert(favoriteIndex({{"a", 1}, {"ban_safe", 0x3766EB3E}}, fav.id, fav.stage) == 1 && favoriteIndex({{"a", 1}}, "a", 2) == -1);
    assert(cleanName("  Jet  ski|race=1 \n@you ") == "Jet skirace1 you" && cleanName(std::string(60, 'x')).size() == kNameMax && cleanName(" @ ").empty());
    SceneName own;
    assert(parseSceneName("7937EE84 FF44002E 0 The jet ski race\r\n", own) && own.script == stages.script && own.name == "The jet ski race" && !own.sent);
    assert(!parseSceneName("7937EE84 FF44002E 0 \n", own) && !parseSceneName("x", own));
    parseSceneName("7937EE84 FF44002E 1 The jet ski race", own);
    Stages named = stages;
    applyNames(named, {own, {1, 0xF5C6C29F, false, "Other script"}});
    assert(own.sent && stageLabel(named, 2) == "The jet ski race" && stageLabel(named, 1) == "Drive to club");
    const auto shared = parseSharedNames("7937EE84 FF44002E A_good_name\r\n7937EE84 F5C6C29F Club|_drive\nbad line\n7937EE84 FF44002E \n7937EE84-FF44002E No\n0x37EE84 FF44002E No\n");
    assert(shared.size() == 2 && shared[0].script == stages.script && shared[0].name == "A good name" && shared[1].stage == 0xF5C6C29F && shared[1].name == "Club drive");
    assert(parseSharedNames("<!DOCTYPE html>\n<html>\n").empty() && parseSharedNames("404: Not Found").empty() && parseSharedNames("").empty());
    assert(parseSharedNames("7937EE84 FF44002E A_good_name\n7937EE84 F5C6C29F Clu").empty());  // the end is missing
    Stages both = stages;
    applyNames(both, shared), applyNames(both, {own});
    assert(stageLabel(both, 2) == "The jet ski race" && stageLabel(both, 1) == "Club drive");
    const auto clash = clashesOf({own, {own.script, 0x33824F3B, false, "Mine only"}, {own.script, 0xF5C6C29F, false, "club Drive"}}, shared, {});
    assert(clash.size() == 1 && clash[0].own.name == "The jet ski race" && clash[0].shared == "A good name" && clashesOf({}, shared, {}).empty());
    const std::vector<SceneName> builtin{{own.script, 0x33824F3B, true, "Intro cutscene"}, {own.script, 0xFF44002E, true, "Built in"}};
    const auto test = clashesOf({{own.script, 0x33824F3B, false, "Test"}, own}, shared, builtin);
    assert(test.size() == 2 && test[0].shared == "Intro cutscene" && test[1].shared == "A good name");  // the shared name counts first
    assert(clashesOf({{own.script, 0x33824F3B, true, "Waits for review"}}, shared, builtin).empty() && clashesOf({{own.script, 0x33824F3B, false, "Intro Cutscene"}}, shared, builtin).empty());
    assert(sharedText(shared) == "7937EE84 FF44002E A_good_name\n7937EE84 F5C6C29F Club_drive\n" && parseSharedNames(sharedText(shared)).size() == 2);
    const Submission sub = submissionOf(named, 2, own.name);
    assert(submissionLine(sub) == "7937EE84-FF44002E | " + std::string(missionOf(named)->title) + ", part 3 | The jet ski race\n" && sub.late == (missionOf(named)->chapter > 3));
    std::vector<size_t> used;
    const std::string url = submissionUrl("https://x", "1.0", {{1, 2, "A & B, part 1", "Run!", false}, {1, 3, "C", "D", true}}, used);
    assert(url == "https://x/issues/new?template=scene-names.yml&version=1.0&title=%5BScene+names%5D+1+name&names=00000001-00000002+%7C+A+%26+B%2C+part+1+%7C+Run%21%0A" && used == std::vector<size_t>{0});
    assert(submissionUrl("https://x", "1.0", {{1, 3, "C", "D", true}}, used).find("SPOILERS") != std::string::npos && submissionUrl("", "", {}, used).empty());
    assert(submissionUrl("https://x", "1.0", std::vector<Submission>(500, {1, 2, "A mission, part 10", "A longer name of a scene", false}), used).size() <= kUrlMax && used.size() > 10 && used.size() < 500);
    assert(clip("abcdef", 6) == "abcdef" && clip("abcdefg", 6) == "abc...");
    assert(!parseStages("", stages) && !parseStages("7937EE84 15904341D72D8A53 71 0 1=a 2=b", stages) && !parseStages("7937EE84 15904341D72D8A53 70 0 1=a", stages));
    {  // the saves folder of the running game, in a test folder
        namespace fs = std::filesystem;
        const fs::path top = fs::temp_directory_path() / ("mr-saves-" + std::to_string(GetCurrentProcessId())), roaming = top / L"roaming", local = top / L"local";
        const auto start = fs::file_time_type::clock::now() - std::chrono::minutes(5);
        auto save = [&](const fs::path& data, const char* slot, int minutes) {  // before (-) or after the start of the game
            const fs::path f = data / "7952987A" / "saves" / "1" / slot / "v1" / "0";
            fs::create_directories(f.parent_path());
            std::ofstream(f) << "save";
            fs::last_write_time(f, start + std::chrono::minutes(minutes));
            return fs::canonical(data / "7952987A" / "saves");
        };
        auto find = [&](const fs::path& program, const std::vector<std::wstring>& variables = {}) { return writtenSince(savesPlaces(program, variables, {roaming, local}), start); };
        using Paths = std::vector<fs::path>;
        fs::create_directories(roaming);
        const fs::path old = save(local / "CNF-Larp-Community" / "data", "SARC0015", -60);
        assert(find(top / "any.exe").empty());                                             // only an old folder: not certain
        const fs::path known = save(roaming / "app.skuza.vodka" / "data", "SARC0001", -60);
        save(roaming / "app.skuza.vodka" / "data", "Player", 1);
        assert(find(top / "any.exe").empty());                                             // the profile is no proof
        save(roaming / "app.skuza.vodka" / "data", "SARC0002", 1);
        assert(find(top / "vodka.exe") == Paths{known});                                   // a known runner, beside the old one
        assert(newestSave(known, L"SARC0015") == fs::file_time_type::min() && newestSave(old, L"SARC0015") == start - std::chrono::minutes(60));
        fs::remove_all(roaming / "app.skuza.vodka");
        const fs::path beside = save(top / "portable" / "data", "SARC0015", 1);            // runners that nobody knows
        assert(find(top / "portable" / "new.exe") == Paths{beside} && find(top / "portable" / "bin" / "new.exe") == Paths{beside});
        assert(find(top / "x" / "y" / "new.exe", {L"x;y", L"", (top / "portable" / "data").wstring()}) == Paths{beside});
        assert(find(top / "x" / "y" / "new.exe", {(top / "portable").wstring()}) == Paths{beside} && find(top / "x" / "y" / "new.exe").empty());
        const fs::path renamed = save(local / "Renamed" / "data", "SARC0003", 1);
        assert(find(top / "x" / "y" / "new.exe") == Paths{renamed});
        assert(find(top / "portable" / "new.exe").size() == 2);                            // two in use: not certain
        assert(runnerName(renamed) == L"Renamed" && runnerName(L"D:\\data\\7952987A\\saves") == L"Game" && runnerName(L"D:\\My saves\\7952987A\\saves") == L"My saves");
        const std::wstring link = L"mklink /J \"" + (local / "Link").wstring() + L"\" \"" + (local / "Renamed").wstring() + L"\" >nul";
        assert(!_wsystem(link.c_str()) && find(top / "x" / "y" / "new.exe") == Paths{renamed});  // a link is not a second folder
        fs::remove(local / "Link");
        fs::remove_all(top);
    }
    puts("selftest ok");
}
#else

// ---- ViceHook exports, found at run time ----------------------------------------------------------

struct VhPad { WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
using KeyHandler = void (*)(DWORD, WORD, BYTE, BOOL, BOOL, BOOL, BOOL);
static HMODULE g_vh;
static void (*vhRegister)(HMODULE, void (*)());
static void (*vhUnregister)(HMODULE);
static void (*vhWait)(DWORD);
static void (*vhInit)(uint64_t);
static void (*vhPush)(uint64_t);
static uint64_t* (*vhCall)();
static void (*vhKeyReg)(KeyHandler);
static void (*vhKeyUnreg)(KeyHandler);
static int (*vhFlowRun)(const char*, char*, int);
static BOOL (*vhPad)(VhPad*);
static void* (*vhGameBase)();
static void (*vhBlock)(uint32_t);
static void (*vhRect)(float, float, float, float, uint32_t);
static void (*vhText)(const char*, float, float, float, uint32_t, int);
static int (*vhTexture)(const char*);
static void (*vhImage)(int, float, float, float, float, float);
static float (*vhWidth)(const char*, float);                                                  // since ViceHook 0.10.0
static void (*vhTextFont)(const char*, float, float, float, uint32_t, int, int);             // since 0.11.0
static int (*vhFont)(const char*, int, BOOL);                                                 // since 0.15.0, and the next one
static float (*vhWidthFont)(const char*, float, int);
template <typename T> static bool bind(T& f, const char* name) {
    f = reinterpret_cast<T>(GetProcAddress(g_vh, name));
    return f != nullptr;
}

// ---- Log -----------------------------------------------------------------------------------------

namespace fs = std::filesystem;
static fs::path g_dir;  // <mods>\MissionReplay

// What "Get lists.cmd" makes from the player's own game. The download has nothing of it.
static fs::path gameDir() { return g_dir / L"game"; }
static void logf(const char* fmt, ...) {
    FILE* f = _wfopen((g_dir / L"replay.log").c_str(), L"a");
    if (!f) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d  ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    va_list a;
    va_start(a, fmt);
    vfprintf(f, fmt, a);
    va_end(a);
    fputc('\n', f);
    fclose(f);
}
// Messages to the player: cards in the look of the menu, drawn by drawMessages. A long text stays longer.
enum Tone { INFO, WARN, GOOD };  // the color of the bar: pink to cyan, amber, teal
struct Message { std::string text; ULONGLONG shown; Tone tone; ULONGLONG since = 0, until = 0; int place = -1; float y = -1; };  // until 0: not on the screen yet
static std::vector<Message> g_messages;
// Several mods show such cards at the top right, so they share a list of places in the memory of the game. Each card stands
// below the older ones, from whichever mod. All zero at the start. HUD Meters has the same list.
struct CardPlace {
    volatile LONG64 until;  // GetTickCount64 when the card goes away. A place in the past is free.
    volatile LONG64 since;  // when it came: the older card is higher
    float height;           // with the gap below it, in lines of a 1080 screen
    float spare;
};
constexpr int kPlaces = 16;
static CardPlace g_noPlaces[kPlaces];
static CardPlace* g_places = g_noPlaces;
static void loadPlaces() {  // the memory stays until the game ends
    const std::wstring name = L"Local\\ViceCityModCards." + std::to_wstring(GetCurrentProcessId());
    const HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(CardPlace) * kPlaces, name.c_str());
    if (void* p = map ? MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(CardPlace) * kPlaces) : nullptr) g_places = static_cast<CardPlace*>(p);
}
// The REPLAY MODE frame at the top right takes the first place, so the cards of all mods stand below it. 0: not there.
static void keepTop(float height) {
    static int mine = -1;
    static LONG64 wrote;
    const LONG64 now = static_cast<LONG64>(GetTickCount64());
    if (mine >= 0 && g_places[mine].until != wrote) mine = -1;  // a long pause: another card has the place now
    if (height <= 0) {
        if (mine >= 0) g_places[mine].until = 0, mine = -1;
        return;
    }
    for (int i = 0; i < kPlaces && mine < 0; i++)
        if (const LONG64 old = g_places[i].until; old <= now && InterlockedCompareExchange64(&g_places[i].until, now + 1000, old) == old) mine = i;
    if (mine < 0) return;
    g_places[mine].since = 1, g_places[mine].height = height, g_places[mine].until = wrote = now + 1000;
}
static void freePlace(int place) { if (place >= 0) g_places[place].until = 0; }
static void say(std::string s, ULONGLONG shown = 0, Tone tone = INFO) {
    logf("%s", s.c_str());
    if (!s.empty()) s[0] = static_cast<char>(toupper(static_cast<unsigned char>(s[0])));
    if (g_messages.size() >= 3) freePlace(g_messages[0].place), g_messages.erase(g_messages.begin());
    g_messages.push_back({s, shown ? shown : 4000 + 60 * s.size(), tone});
}
static void sayWarn(const std::string& s, ULONGLONG shown = 0) { say(s, shown, WARN); }
static void sayGood(const std::string& s, ULONGLONG shown = 0) { say(s, shown, GOOD); }

// ---- Natives -------------------------------------------------------------------------------------

struct Args {
    uint64_t c[12];
    int n = 0;
    Args& cell(uint64_t v) { c[n++] = v; return *this; }
    Args& num(float f) { uint64_t v = 0; memcpy(&v, &f, 4); return cell(v); }
    // A vector that the native writes. Natives write it with an aligned instruction, so a Vec that is not at a multiple of
    // 16 is a fault inside the game. The game then keeps a lock for good and crashes (Credit Check).
    // Declare it as "alignas(16) Vec". A wrong one is refused in callNative.
    bool aligned = true;
    Args& out(Vec& p) { aligned = aligned && reinterpret_cast<uint64_t>(&p) % 16 == 0; return cell(reinterpret_cast<uint64_t>(&p)); }
    Args& vec(const Vec& p) { memcpy(c + n, &p, 16); n += 2; return *this; }
};

// False when the native faulted.
static bool callNative(uint64_t id, const Args& a, uint64_t (&out)[2]) {
    if (!a.aligned) return logf("native %016llX not called: a vector is not aligned", id), false;
    __try {
        vhInit(id);
        for (int i = 0; i < a.n; i++) vhPush(a.c[i]);
        uint64_t* r = vhCall();
        out[0] = r[0], out[1] = r[1];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
static bool askBool(uint64_t id, const Args& a) {
    uint64_t r[2] = {};
    return callNative(id, a, r) && (r[0] & 0xFF);
}

// A gun or a throwable in the hand: then the game shows the ammo at the top right. Asked 4 times a second.
static bool armed() {
    static ULONGLONG next = 0;
    static bool last = false;
    if (GetTickCount64() < next) return last;
    next = GetTickCount64() + 250;
    uint64_t ped[2] = {};
    return last = callNative(0x6471F11FF69D8A77ull, Args{}, ped) && (ped[0] || ped[1]) &&
                  askBool(0xF5C1568E3496F097ull, Args{}.cell(ped[0]).cell(ped[1]).cell(6));  // IS_PED_ARMED: 2 explosives, 4 guns
}
static bool inVehicle() {
    uint64_t ped[2] = {}, car[2] = {};
    return callNative(0x6471F11FF69D8A77ull, Args{}, ped) && (ped[0] || ped[1]) &&
           callNative(0xE5D157829F6B52FEull, Args{}.cell(ped[0]).cell(ped[1]).cell(0), car) && (car[0] || car[1]);
}

// What moves when the player moves: the vehicle when driving, else the player.
static bool mover(Args& e) {
    uint64_t ped[2] = {}, car[2] = {};
    if (!callNative(0x6471F11FF69D8A77ull, Args{}, ped) || (!ped[0] && !ped[1])) return false;  // PLAYER_PED_ID
    callNative(0xE5D157829F6B52FEull, Args{}.cell(ped[0]).cell(ped[1]).cell(0), car);  // GET_VEHICLE_PED_IS_USING
    bool driving = car[0] || car[1];
    e = Args{}.cell(driving ? car[0] : ped[0]).cell(driving ? car[1] : ped[1]);
    return true;
}
static void place(const Args& e, const Vec& p) {  // SET_ENTITY_COORDS
    uint64_t r[2];
    Args a = e;
    callNative(0xF9F5FD94F97BC258ull, a.vec(p).cell(0).cell(0).cell(0).cell(0).num(-1.0f), r);
    a = e;
    callNative(0x91692E90E3664484ull, a.vec(Vec{}), r);  // SET_ENTITY_VELOCITY: no speed from the hold or from a fall
}

// A frozen player does not fall. Without this, the player falls through the air while the ground loads: the game opens a
// parachute, and the player lands flat.
static void freeze(const Args& e, bool on) {  // FREEZE_ENTITY_POSITION
    uint64_t r[2];
    Args a = e;
    callNative(0x294E68AB82610485ull, a.cell(on ? 1 : 0), r);
}

// Flag 7 of a mission id means "complete".
constexpr uint64_t kClockHours = 0x3D4E6E6637D30DF7ull;
constexpr uint32_t kDone = 7;
static bool missionFlag(const std::string& id, uint32_t flag) { return askBool(0x1F246A04BDDA99AEull, Args{}.cell(idHash(id)).cell(flag)); }
static bool missionDone(const std::string& id) { return missionFlag(id, kDone); }
// The pair that sets and clears a flag. In the game code both find the same record, change one bit and send the same event.
static void setMissionDone(const std::string& id, bool on) {
    uint64_t r[2];
    if (!callNative(on ? 0xF7049FB4CE6EA969ull : 0xC663AE0D5D968A80ull, Args{}.cell(idHash(id)).cell(kDone), r)) logf("flag 7 of %s: the call faulted", id.c_str());
}
static bool playerAt(Vec& p) {
    uint64_t ped[2] = {}, at[2] = {};
    if (!callNative(0x6471F11FF69D8A77ull, Args{}, ped) || (!ped[0] && !ped[1])) return false;          // PLAYER_PED_ID
    if (!callNative(0x6C660BB25792A0F9ull, Args{}.cell(ped[0]).cell(ped[1]).cell(1), at)) return false;  // GET_ENTITY_COORDS
    memcpy(&p, at, 16);
    return true;
}

static std::string playedCharacter() {
    uint64_t index[2] = {}, who[2] = {};
    callNative(0x26A8372BB81C7A4Full, Args{}, index);               // GET_PLAYER_INDEX
    callNative(0x6BB683FC651CCE47ull, Args{}.cell(index[0]), who);  // _GET_PLAYER_CHARACTER_HASH
    return static_cast<uint32_t>(who[0]) == joaat("player_jason") ? "Jason" : static_cast<uint32_t>(who[0]) == joaat("player_lucia") ? "Lucia" : "";
}

// For tests: writes to content.log which parts of the game world and which story conditions are on, as changes since the
// last look. Only when the file content.txt is there, with lines of "PACK ITEM" and "condition NAME". The question is what
// a story jump leaves behind: the motel of Breakfast Run stayed closed.
static void logContent(const char* when) {
    static std::set<std::string> last;
    std::ifstream in(g_dir / L"content.txt");
    if (!in) return;
    std::set<std::string> on;
    std::string pack, item;
    while (in >> pack >> item)
        if (pack == "place") {  // PLACE as a number: with its state
            uint64_t r[2] = {};
            char state[16];
            callNative(0xD27A19DCD53DA5DBull, Args{}.cell(strtoul(item.c_str(), nullptr, 16)), r);  // _GET_ACTIVE_MAP_STATE
            snprintf(state, sizeof(state), " %08X", static_cast<uint32_t>(r[0]));
            on.insert("place " + item + state);
        } else if (pack == "condition" ? askBool(0xD0D3FDB70A5FEE95ull, Args{}.cell(joaat(item)))
                                : askBool(0x7A6B9C85D0AEC247ull, Args{}.cell(joaat(pack)).cell(joaat(item)).cell(0)))  // _IS_GAMEMODE_CONTENT_ACTIVE
            on.insert(pack + " " + item);
    std::ofstream out(g_dir / L"content.log", std::ios::app);
    out << "== " << when << ": " << on.size() << " on\n";
    for (const std::string& s : on) if (!last.count(s)) out << "+ " << s << '\n';
    for (const std::string& s : last) if (!on.count(s)) out << "- " << s << '\n';
    last = on;
}

// ---- Story flow ----------------------------------------------------------------------------------

static uint64_t g_runner;  // the story's runner object; its state pointer is at +8 and can move
static std::string g_out;

static bool flowRun(const std::string& line) {
    static std::vector<char> buf(1 << 20);
    buf[0] = 0;
    int ok = vhFlowRun(line.c_str(), buf.data(), static_cast<int>(buf.size()));
    g_out = buf.data();
    return ok != 0;
}

// Both lists, without a heap scan. False when the runner is gone, for example during a load.
static bool readFlow(std::set<uint32_t>& active, std::set<uint32_t>& finished) {
    uint64_t state = g_runner ? q64(g_runner + 8) : 0;
    return state && readDict(q64(state + kActiveOff), active) && readDict(q64(state + kFinishedOff), finished) &&
           !active.empty();
}
static bool findRunner() {  // a heap scan: 150 to 300 ms
    bool ok = flowRun("active 50000");  // the full list: ViceHook reports a cut list as an error
    FlowRead r = parseList(g_out, ok);
    g_runner = r.ok ? strtoull(r.runner.c_str(), nullptr, 16) : 0;
    return g_runner != 0;
}
static bool missionRunning() {  // the game holds the runner (+0x20 = 0) while a mission is in progress
    uint8_t ticking = 1;
    return rawRead(g_runner + 0x20, &ticking, 1) && !ticking;
}

// ---- Save backup ---------------------------------------------------------------------------------

static std::wstring iniPath() { return (g_dir / L"MissionReplay.ini").wstring(); }

// The saves folder of this game (saves_folder.h), or empty while it is not certain. Then g_savesWhy tells the player what to do.
// After the first find it stays the same: a running game does not change its folder.
static fs::path g_saves;
static std::string g_savesWhy;
static ULONGLONG g_savesNext;            // when to search all places again
static fs::file_time_type g_savesSince;  // only a save after this time counts: the start of the game
static const fs::path& savesFolder() {
    if (!g_saves.empty()) return g_saves;
    wchar_t w[1024] = L"";
    GetPrivateProfileStringW(L"MissionReplay", L"saves", L"", w, 1024, iniPath().c_str());
    static std::vector<fs::path> places;
    if (*w) {
        fs::path own = w;
        if (!own.has_filename()) own = own.parent_path();
        std::error_code e;
        if (_wcsicmp(own.filename().c_str(), L"saves") || !fs::is_directory(own, e)) {
            g_savesWhy = "nothing was started. The path after \"saves=\" in MissionReplay.ini is not a saves folder. Correct it, then try again";
            return g_saves;
        }
        places = {own}, g_savesNext = 0;
    } else if (GetTickCount64() >= g_savesNext) {  // the search of all places takes some milliseconds, so not each time
        g_savesNext = GetTickCount64() + 30000;
        std::vector<std::wstring> variables;
        if (wchar_t* all = GetEnvironmentStringsW()) {
            for (const wchar_t* v = all; *v; v += wcslen(v) + 1)
                if (const wchar_t* value = wcschr(v + 1, L'=')) variables.push_back(value + 1);
            FreeEnvironmentStringsW(all);
        }
        std::vector<fs::path> roots;
        for (const wchar_t* name : {L"APPDATA", L"LOCALAPPDATA"})
            if (const wchar_t* v = _wgetenv(name); v && *v) roots.push_back(v);
        wchar_t program[1024] = L"";
        GetModuleFileNameW(nullptr, program, 1024);
        places = savesPlaces(program, variables, roots);
    }
    if (g_savesSince == fs::file_time_type()) {
        FILETIME t[4] = {};
        GetProcessTimes(GetCurrentProcess(), &t[0], &t[1], &t[2], &t[3]);
        g_savesSince = fs::file_time_type(fs::file_time_type::duration(static_cast<int64_t>(t[0].dwHighDateTime) << 32 | t[0].dwLowDateTime));
    }
    const auto found = writtenSince(places, g_savesSince);
    if (found.size() == 1) {
        g_saves = found[0];
        logf("saves folder found: %s, 1 of %zu places", fs::path(runnerName(g_saves)).u8string().c_str(), places.size());
    } else if (found.empty()) {
        g_savesWhy = "nothing was started. Save the game by hand in a new slot first, then start the replay again. If you see this again, read \"Your saves\" in the README";
    } else {
        g_savesWhy = "nothing was started. More than one saves folder is in use. Write the path of yours after \"saves=\" in MissionReplay.ini. See \"Your saves\" in the README";
    }
    return g_saves;
}
// The newest write in the autosave slot, or the smallest time when there is none.
static fs::file_time_type autosaveTime(const fs::path& saves = savesFolder()) { return newestSave(saves, L"SARC0015"); }
// The time that a new autosave must be after. While the folder is not certain, its old autosave is not known, so: now.
static fs::file_time_type autosaveBase() {
    return savesFolder().empty() ? fs::file_time_type::clock::now() : std::max(autosaveTime(), fs::file_time_type::min() + fs::file_time_type::duration(1));
}
// The game opens the save with the newest time at its start. An autosave of a story jump must not be that save, so it gets
// the date of the first Vice City. It still loads from the menu. SEEN: the slot time before the replay, and then after each change here.
static fs::file_time_type g_autosaveSeen;
static void defuseAutosave(const fs::path& saves = savesFolder()) {
    const auto at = autosaveTime(saves);
    if (at <= g_autosaveSeen || fs::file_time_type::clock::now() - at < std::chrono::seconds(5)) return;  // the game can still write
    auto read = [](const fs::path& p) {
        std::string out;
        if (FILE* f = _wfopen(p.c_str(), L"rb")) {
            char b[65536];
            for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0;) out.append(b, n);
            fclose(f);
        }
        return out;
    };
    auto write = [](const fs::path& p, const std::string& b) {
        FILE* f = _wfopen(p.c_str(), L"r+b");  // the size stays the same
        const bool ok = f && fwrite(b.data(), 1, b.size(), f) == b.size();
        if (f) fclose(f);
        return ok;
    };
    fs::path newest;
    int version = -1;
    std::error_code e;
    for (fs::recursive_directory_iterator i(saves, e), end; !e && i != end; i.increment(e)) {
        const std::wstring parent = i->path().parent_path().filename().wstring(), name = i->path().filename().wstring();
        if (parent.rfind(L"SARC0015", 0) != 0 || name.size() < 2 || name[0] != L'v') continue;
        if (int v = _wtoi(name.c_str() + 1); v > version) version = v, newest = i->path();
    }
    g_autosaveSeen = at;
    if (version < 0) return;
    std::string data = read(newest / L"0"), info = read(newest / L"1");
    if (!goodSave(data, info)) return logf("autosave of the replay: the checksums do not match, not changed");
    stampSave(data, info, kViceCityDay);
    const bool ok = write(newest / L"0", data) && write(newest / L"1", info);
    g_autosaveSeen = autosaveTime(saves);
    logf("autosave of the replay v%d: time set to 2002-10-29, %s", version, ok ? "ok" : "FAILED");
}

// Copies the saves folder to backups\<time>\<runner>\saves, the layout that restore-saves.ps1 reads. from.txt has the path of
// the folder. When it returns false, the player knows why, and nothing can start.
// ponytail: keeps every backup (about 8 MB each); delete old ones by hand, add a limit if the folder grows too big.
static bool backupSaves(std::string& name) {
    g_savesNext = 0;
    const fs::path from = savesFolder();
    if (from.empty()) return sayWarn(g_savesWhy, 20000), false;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char stamp[32];
    snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    name = stamp;
    try {
        const fs::path to = g_dir / L"backups" / stamp / runnerName(from) / L"saves";
        fs::create_directories(to.parent_path());
        std::ofstream(to.parent_path() / L"from.txt", std::ios::binary) << from.u8string() << '\n';
        fs::copy(from, to, fs::copy_options::recursive);
        size_t files = 0;
        bool same = true;
        for (const auto& e : fs::recursive_directory_iterator(from))
            if (e.is_regular_file()) files++, same &= fs::file_size(to / fs::relative(e.path(), from)) == e.file_size();
        if (same && files) return true;
        logf("backup: %zu files, the copy is %s", files, same ? "the same" : "different");
    } catch (const std::exception& e) {
        logf("backup: %s", e.what());
    }
    return sayWarn("the save backup failed, so nothing was started"), false;
}

// ---- Replay --------------------------------------------------------------------------------------

static const char* const kVersion = "1.8.1";
enum Phase { IDLE, JUMPING, LANDING, REPLAY, SAVING, SURVEY };
static Phase g_phase = IDLE;
static Row g_now;
static std::set<uint32_t> g_before;  // finished nodes of the real save
static ULONGLONG g_since, g_nextPoll;
static uint64_t g_firstThread;  // the script thread at the start of the game: the save that the game opened by itself
static uint64_t g_thread;  // the game script thread of the replay; a save load starts a new one
static bool g_warned;
static uint32_t g_startStage;    // the part chosen in the menu before the replay, 0: the beginning
static std::string g_startName;  // its name
static bool g_quick;     // this replay switches the mission on without a story jump
static ULONGLONG g_loadedAt;  // a save was loaded during a quick replay: look at the mission after a moment
static bool g_played;    // the mission of a quick replay ran
static bool g_finished;  // the replayed mission is over
static int g_try;
static ULONGLONG g_jumped, g_changed;      // when the jump was done, and the last change of the active list
static std::set<uint32_t> g_activeBefore;  // the active list at the last poll
static bool g_ready, g_playing;            // the player can go to the start; the game runs a mission
static bool g_iconRoute;                   // the GPS follows the icon of the mission
static bool g_marker;                      // the start is the place of the game's own marker
constexpr ULONGLONG kWorldReady = 12000;   // after the landing: the world is there by then
static const char* const kWait = ". Wait until this message is gone, then go to the start";
static bool g_calm;                        // the story does not change any more
static uint64_t g_oldState;                // the story state before the jump; a jump makes a new one
static Vec g_road;                         // the road next to the landing place
static bool g_gps;                         // the GPS goes to the mission start
static bool g_inviting;                    // the game was asked to bring the partner, or it brings the partner now
static ULONGLONG g_arrived;                // since when the player is at the start, 0: not there
static bool g_stuckLogged;
static bool g_reloaded;                   // the replay goes on from its own autosave
static bool g_needPartner;                // the mission waits until Jason and Lucia are grouped
static ULONGLONG g_saveAsked;             // when the autosave of the replay was asked for, 0: not waiting
static Vec g_landed;                       // where the plugin put the player down
static ULONGLONG g_awayUntil;              // the player is held away from the start until this time, 0: no
static int g_bounces;                      // how often that was done in this replay
static int g_falls;                        // how often the player fell through the ground after that
static fs::file_time_type g_autosave;  // the autosave slot before the new autosave; min() until it is asked for

static uint64_t scriptThread() {  // GET_ID_OF_THIS_THREAD
    uint64_t r[2] = {};
    return callNative(0x9410969FAAADA3CBull, Args{}, r) ? static_cast<uint32_t>(r[0]) : 0;
}

// The jump takes back the story, but no "complete" flag. Clears the flag of the replayed mission, of the missions that
// are on offer again, and of those after it in the list, so that the flags fit the story. A save load brings all back.
static void clearDone(const std::set<uint32_t>& active) {
    bool after = false;
    int n = 0;
    for (const auto& m : kStory) {
        after |= m.node == g_now.node;
        const std::string id = missionId(m);
        if (id.empty() || !(after || active.count(m.node)) || !missionDone(id)) continue;
        setMissionDone(id, false);
        n++;
    }
    logf("complete flags cleared: %d", n);
}

// The game image, from ViceHook. 0: another build. A search for a module of that size does not find the loaded scripts.
static uint64_t gameImage() {
    static uint64_t base = 0;
    if (base || !vhGameBase) return base;
    const auto* image = static_cast<const unsigned char*>(vhGameBase());
    if (image && rightBuild(image)) base = reinterpret_cast<uint64_t>(image);
    return base;
}

// The places that are locked because of a disturbance: a set of 8-byte keys (namespace << 32 | place) in the game image.
// The address is from the code of that start rule, build 1.0.2.1. Only for the log. -1: not readable.
static int disturbances() {
    const uint64_t base = gameImage();
    if (!base) return -1;
    uint32_t groups = 0;
    uint64_t at = 0;
    if (!rawRead(base + 0xA922EB8, &groups, 4) || !rawRead(base + 0xA922EC0, &at, 8) || groups > 4096) return -1;
    int n = 0;
    for (uint32_t g = 0; at && g < groups; g++) {
        unsigned char row[16 + 16 * 8];
        if (!rawRead(at + g * sizeof(row), row, sizeof(row))) return -1;
        for (int i = 0; i < 16; i++) {
            uint32_t space = 0;
            memcpy(&space, row + 16 + i * 8 + 4, 4);
            n += !(row[i] & 0x80) && space == 0xDFCCDF1B;
        }
    }
    return n;
}

// Flags 0 to 31 of the mission, the state number of the game, and the hour. The engine works out flags 8 to 17 again and
// again, so a lock can show there. The numbers of the flags that are set, for example "0 8 13 | state 0 | hour 10".
static std::string missionState(const std::string& id) {
    std::string out;
    for (uint32_t i = 0; i < 32; i++)
        if (missionFlag(id, i)) out += std::to_string(i) + " ";
    uint64_t state[2] = {}, hour[2] = {};
    callNative(0xAD99F2BEBF0B1BA8ull, Args{}.cell(idHash(id)), state);
    callNative(kClockHours, Args{}, hour);
    return out + "| disturbances " + std::to_string(disturbances()) + " | state " + std::to_string(state[0] & 0xFF) + " | hour " + std::to_string(static_cast<int>(hour[0]));
}
static std::map<std::string, Rule> g_rules;  // start rules by mission id, from rules.txt (tools/story-order/rules.py)
static const Rule& ruleOf(const std::string& id) {
    static const Rule none;
    auto r = g_rules.find(id);
    return r == g_rules.end() ? none : r->second;
}
// Moves the clock into the hours of the mission, only if it is outside. A move of 8 hours cost 5 relationship points two
// times, so no move without need. The load of the real save brings the old time back.
static void fixClock() {
    uint64_t hour[2] = {}, r[2];
    const Rule& rule = ruleOf(g_now.id);
    if (rule.from < 0 || !callNative(kClockHours, Args{}, hour)) return;
    const int now = static_cast<int>(hour[0]);
    if (hourOk(rule, now)) return;
    callNative(0x04D21127C5AD3A60ull, Args{}.cell(static_cast<uint64_t>(goodHour(rule))).cell(0).cell(0).cell(0), r);  // SET_CLOCK_TIME
    logf("clock: %d:00 -> %d:00", static_cast<int>(hour[0]), goodHour(rule));
}

// The hours of the game during a mission, to see if the mission sets the clock or if it just runs.
static void logClock() {
    static int last = -1;
    uint64_t hour[2] = {}, minute[2] = {};
    if (!callNative(kClockHours, Args{}, hour) || static_cast<int>(hour[0]) == last) return;
    callNative(0x47DC2440B1E9DDCEull, Args{}, minute);  // GET_CLOCK_MINUTES
    last = static_cast<int>(hour[0]);
    logf("in the mission: clock %02d:%02d", last, static_cast<int>(minute[0]));
}

// Logs the state when it changes: of the replayed mission, and of the other missions on offer as a comparison.
static void logStates(const std::set<uint32_t>& active) {
    static std::map<std::string, std::string> last;
    for (const auto& m : kStory) {
        const std::string id = missionId(m);
        if (id.empty() || !(active.count(m.node) || m.node == g_now.node || id == "ban_pkbmb")) continue;  // ban_pkbmb: on offer in a real save
        std::string now = missionState(id);
        if (last[id] == now) continue;
        last[id] = now;
        logf("state %s: %s", m.node == g_now.node ? (id + " (replay)").c_str() : id.c_str(), now.c_str());
    }
}

// After a story jump, the missions that the real save offered are still switched on: the intercom at Raul's door started
// Hidden Charges. Switches off those that the new story does not offer. A save load brings them back.
static std::set<uint32_t> g_offered;  // the active nodes of the real save
static void switchOffLeftovers(const std::set<uint32_t>& active) {
    for (const auto& m : kStory) {
        const std::string id = missionId(m);
        if (id.empty() || !g_offered.count(m.node) || active.count(m.node) || id == g_now.id) continue;
        const Rule& rule = ruleOf(id);
        uint64_t r[2];
        if (!rule.content[0] && !rule.content[1]) continue;
        callNative(0x7467DC6EF5A16C74ull, Args{}.cell(rule.content[0]).cell(rule.content[1]).cell(0), r);
        callNative(0x480014E54CD33903ull, Args{}.cell(idHash(id)).cell(0), r);
        logf("leftover of the real save switched off: %s", id.c_str());
    }
}

// What the game says about the replayed mission: its flags 0 to 9, its map marker, and its story node (a heap scan).
static void logMission(const char* when) {
    std::string flags;
    for (uint32_t i = 0; i < 10; i++) flags += missionFlag(g_now.id, i) ? '1' : '0';
    uint64_t marker[2] = {};
    callNative(0x8292BC7DDD7DFB5Cull, Args{}.cell(idHash(g_now.id)).cell(static_cast<uint32_t>(-1)), marker);
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "guid %08X", g_now.node);
    flowRun(cmd);
    logf("%s: flags %s marker %llX\n%s", when, flags.c_str(), static_cast<unsigned long long>(marker[0]), g_out.substr(0, 1500).c_str());
}

// The mission of a quick replay that was started and not ended, kept in MissionReplay.ini over a restart of the game.
static std::string g_pending;
static size_t g_pendingBefore;
static void setPending(const std::string& id, size_t finished) {
    g_pending = id;
    g_pendingBefore = finished;
    WritePrivateProfileStringA("Replay", "pending", id.c_str(), (g_dir / L"MissionReplay.ini").string().c_str());
    WritePrivateProfileStringA("Replay", "finished", std::to_string(finished).c_str(), (g_dir / L"MissionReplay.ini").string().c_str());
}
static void loadPending() {
    char id[64] = {};
    const std::string ini = (g_dir / L"MissionReplay.ini").string();
    GetPrivateProfileStringA("Replay", "pending", "", id, sizeof(id), ini.c_str());
    g_pending = id;
    g_pendingBefore = GetPrivateProfileIntA("Replay", "finished", 0, ini.c_str());
}

// A story jump that did not end with an autosave of the real story, kept in MissionReplay.ini over a restart of the game.
// Without it, the game can open a replay at its next start, and nothing tells the player.
static uint32_t g_openNode;
static size_t g_openBefore;  // finished nodes of the real save, 0: no open replay
static bool g_leaked;        // the story in the game now is from that replay
static void setOpen(uint32_t node, size_t finished) {
    const std::string ini = (g_dir / L"MissionReplay.ini").string();
    auto put = [&](const char* key, const std::string& v) { WritePrivateProfileStringA("Replay", key, v.c_str(), ini.c_str()); };
    if (!g_openBefore) put("slot", std::to_string(autosaveTime().time_since_epoch().count()));  // the oldest one counts
    if (finished) WritePrivateProfileStringW(L"Replay", L"folder", savesFolder().c_str(), iniPath().c_str());
    g_openNode = node, g_openBefore = finished;
    put("node", std::to_string(node)), put("before", std::to_string(finished));
}
// At the start of the game: the autosave of an open replay gets its old date, if the game was closed before that.
static void loadOpen() {
    const std::string ini = (g_dir / L"MissionReplay.ini").string();
    char b[32] = {};
    auto get = [&](const char* key) { return GetPrivateProfileStringA("Replay", key, "0", b, sizeof(b), ini.c_str()), _strtoui64(b, nullptr, 10); };
    g_openNode = static_cast<uint32_t>(get("node"));
    g_openBefore = static_cast<size_t>(get("before"));
    if (!g_openBefore) return;
    GetPrivateProfileStringA("Replay", "slot", "0", b, sizeof(b), ini.c_str());
    g_autosaveSeen = fs::file_time_type(fs::file_time_type::duration(_strtoi64(b, nullptr, 10)));
    logf("the last replay was not ended by a load of the real save");
    wchar_t folder[1024] = L"";  // where that replay was. This game can have another one, so it is not proof for savesFolder
    GetPrivateProfileStringW(L"Replay", L"folder", L"", folder, 1024, iniPath().c_str());
    if (!*folder) return logf("its saves folder is not known, so its autosave keeps its date");
    defuseAutosave(folder);
    g_savesSince = fs::file_time_type::clock::now();  // the write of the line before is not from the game
}

static bool canQuick(const Row& row) {
    const Rule& r = ruleOf(row.id);
    return !row.id.empty() && (r.content[0] || r.content[1]) && (row.tab == T_MISSED || missionDone(row.id));  // not for one from a later save
}

static std::vector<FlowRow> g_flowRows;                        // flow.txt
static std::vector<Offer> g_offers;
static std::set<uint32_t> g_usualFlags, g_usualPlaces;         // not explained by the steps in the real save too: leave them alone
static std::set<uint32_t> g_triedPlaces;
static bool flagOn(uint32_t flag) { return askBool(0xD0D3FDB70A5FEE95ull, Args{}.cell(flag)); }
static uint32_t placeState(uint32_t place) {  // _GET_ACTIVE_MAP_STATE
    uint64_t r[2] = {};
    return callNative(0xD27A19DCD53DA5DBull, Args{}.cell(place), r) ? static_cast<uint32_t>(r[0]) : 0;
}
static void loadFlowRows() {
    g_flowRows.clear(), g_offers.clear();
    std::ifstream f(gameDir() / L"flow.txt");
    FlowRow r;
    Offer o;
    for (std::string line; std::getline(f, line);)
        if (parseFlowRow(line.c_str(), r)) g_flowRows.push_back(r);
        else if (parseOffer(line.c_str(), o)) g_offers.push_back(o);
}
// In the real save, before the jump.
static void learnWorld(const std::set<uint32_t>& active, const std::set<uint32_t>& finished) {
    loadFlowRows();
    g_triedPlaces.clear(), g_usualPlaces.clear();
    g_usualFlags = leftFlags(g_flowRows, active, finished, flagOn);
    for (const FlowRow& r : leftPlaces(g_flowRows, active, placeState)) g_usualPlaces.insert(r.a);
    logf("flow.txt: %zu rows. Not explained in the real save: %zu flags, %zu places", g_flowRows.size(), g_usualFlags.size(), g_usualPlaces.size());
}
// After a story jump: switches off the flags of later steps, and gives places back their state, as the steps of the story
// do when they end (gamemodes 1160 32). A load of the real save brings all of it back.
static void repairWorld(const char* when, const std::set<uint32_t>& active, const std::set<uint32_t>& finished) {
    if (g_quick || g_flowRows.empty()) return;
    uint64_t r[2];
    std::set<uint32_t> later;  // flags that are too late for sure: of missions that are not done now, and the ends of this chapter and the next ones
    for (const FlowRow& f : g_flowRows)
        if (f.kind == 'd')
            for (const auto& m : kStory)
                if (m.node == f.node && !missionId(m).empty() && !missionDone(missionId(m))) later.insert(f.a);
    bool from = false;
    for (int c = 1; c <= 5; c++)
        if (from = from || flagOn(joaat("flowchapter" + std::to_string(c))); from) later.insert(joaat("flowchapter" + std::to_string(c) + "complete"));
    int flags = 0, places = 0;
    for (const uint32_t flag : leftFlags(g_flowRows, active, finished, flagOn)) {
        if (g_usualFlags.count(flag) && !later.count(flag)) continue;
        callNative(0x622C67FF3C2BDB16ull, Args{}.cell(flag), r);  // the twin of the native that switches a flag on
        flags++;
        logf("flag %08X switched off%s", flag, flagOn(flag) ? ", but it is still on" : "");
    }
    const uint32_t flow = joaat("Flow");  // the name that the story uses for its own requests
    for (const FlowRow& p : leftPlaces(g_flowRows, active, placeState)) {
        if (g_usualPlaces.count(p.a)) continue;
        callNative(0xE52EA7D1124F58AFull, Args{}.cell(flow).cell(p.a).cell(p.now), r);  // _REMOVE_MAP_STATE_REQUEST
        // Still there at the second look: ask for the opposite, as the script of Checking Out does for the motel.
        const bool again = !g_triedPlaces.insert(p.a).second && p.b == joaat("active");
        if (again) callNative(0xEB259A73699446F5ull, Args{}.cell(flow).cell(p.a).cell(joaat("inactive")).cell(0).cell(1).cell(0).num(0.0f).cell(0), r);  // _ADD_MAP_STATE_REQUEST
        places++;
        logf("place %08X: state %08X taken back%s", p.a, p.b, again ? ", asked for inactive" : "");
    }
    int offers = 0;
    for (const Offer& o : leftOffers(g_offers, g_offered, active))  // a later mission must not start at the same place
        callNative(0x7467DC6EF5A16C74ull, Args{}.cell(o.content[0]).cell(o.content[1]).cell(0), r), offers++;
    // A later step can block content. The replayed mission must not stay blocked.
    if (const Rule& rule = ruleOf(g_now.id); rule.content[0] || rule.content[1])
        callNative(0xC5C952003FAF24C7ull, Args{}.cell(rule.content[0]).cell(rule.content[1]).cell(0), r);  // _SET_BLOCKED_BY_GUID
    if (places) callNative(0xB893D960C3B34F20ull, Args{}, r), callNative(0xB3F14DF572966FCAull, Args{}, r);  // flush, and change now
    logf("%s: %d flags, %d places and %d offers of the later story taken back", when, flags, places, offers);
}

// The missions that were finished in any save of the player. A start from an early save then still offers all of them.
static std::set<std::string> g_known;
static void learnMissions() {
    static bool loaded = false;
    const fs::path path = g_dir / L"finished.txt";
    if (!loaded) {
        std::ifstream f(path);
        for (std::string id; f >> id;) g_known.insert(id);
        loaded = true;
    }
    const size_t before = g_known.size();
    std::set<uint32_t> active, finished;
    int chapterNow = 0;
    if (!g_leaked && findRunner()) readFlow(active, finished);
    for (const auto& m : kStory)
        if (m.id[0] && strcmp(m.kind, "Story") == 0 && m.chapter > chapterNow && missionDone(m.id)) chapterNow = m.chapter;
    for (const auto& m : allMissions())
        if (const std::string id = missionId(m); !id.empty() && !g_known.count(id)) {
            // The steps of the story tell it too, for the ids of more_ids.h: nobody saw their flags in a save yet.
            const bool flag = missionDone(id), step = moreId(m.node) && finished.count(m.node);
            if (step && m.chapter > chapterNow) continue;
            if (flag || step) g_known.insert(id), logf("finished: %s, flag %d, step %d", id.c_str(), flag, step);
        }
    if (g_known.size() == before) return;
    std::ofstream f(path, std::ios::trunc);
    for (const std::string& id : g_known) f << id << '\n';
    logf("finished missions of all saves: %zu", g_known.size());
}
static bool everDone(const std::string& id) { return g_known.count(id) || missionDone(id); }
// Switches the world event of a mission on again, as the game does for a mission on offer: the content, then the node of
// the mission, then the flags that hide it. The story does not change. The way is known from the PS5 mod
// PhialsBasement/gta6-mission-replay (docs/HOW_IT_WORKS.md); the code here is our own.
static void quickOn(const Row& row) {
    const Rule& rule = ruleOf(row.id);
    const uint64_t key = idHash(row.id);
    uint64_t r[2];
    bool ok = callNative(0x7467DC6EF5A16C74ull, Args{}.cell(rule.content[0]).cell(rule.content[1]).cell(1), r);
    ok = ok && callNative(0x480014E54CD33903ull, Args{}.cell(key).cell(1), r);
    for (uint32_t flag : {kDone, 10u})
        if (missionFlag(row.id, flag)) ok = ok && callNative(0xC663AE0D5D968A80ull, Args{}.cell(key).cell(flag), r);
    logf("quick replay: the calls %s", ok ? "ran" : "faulted");
}

// Switches the mission off again and marks it as complete, as it was before the replay.
static void quickOff(const std::string& id) {
    const Rule& rule = ruleOf(id);
    uint64_t r[2];
    if (rule.content[0] || rule.content[1]) callNative(0x7467DC6EF5A16C74ull, Args{}.cell(rule.content[0]).cell(rule.content[1]).cell(0), r);
    callNative(0xC663AE0D5D968A80ull, Args{}.cell(idHash(id)).cell(2), r);  // flag 2 came on with "content off" (22:58:46)
    setMissionDone(id, true);
}
// Outside a replay: when a save was loaded that still holds a replay, puts its mission back to complete.
static ULONGLONG g_repairedAt;  // also a message at the top: another mod covered the first one
static void tickPending() {
    static uint64_t thread = 0;
    static ULONGLONG since = 0, next = 0;
    const ULONGLONG now = GetTickCount64();
    if (g_pending.empty() || now < next) return;
    next = now + 2000;
    const uint64_t t = scriptThread();
    if (t != thread) thread = t, since = now;
    if (!since || now - since < 10000) return;
    since = 0;  // one look for each load
    std::set<uint32_t> active, finished;
    if (!findRunner() || !readFlow(active, finished) || missionRunning()) return void(since = now);
    const bool done = missionDone(g_pending);
    logf("pending replay %s: done %d, finished %zu, before %zu", g_pending.c_str(), done, finished.size(), g_pendingBefore);
    if (!needsRepair(done, finished.size(), g_pendingBefore)) return;
    quickOff(g_pending);
    logf("repaired: done %d", missionDone(g_pending));
    g_repairedAt = now;
    sayGood("this save was from a replay. Its mission is marked as complete again");
}

static int g_carTries;  // how often the player's car was brought in this replay
static void startReplay(const Row& row, bool quick) {
    if (g_leaked) return sayWarn("this story is from a replay. Load your manual save first");
    if (g_phase != IDLE && g_phase != SAVING) return sayWarn("load your real save first, then start the next replay");
    std::set<uint32_t> active, finished;
    if (!findRunner() || !readFlow(active, finished)) {
        logf("runner 0x%llX, flow: %s", static_cast<unsigned long long>(g_runner), g_out.substr(0, 600).c_str());
        return sayWarn("the story is not readable yet. Try again in a moment");
    }
    if (missionRunning()) return sayWarn("a mission is in progress. Finish it first");
    static std::string toldCharacter;
    const std::string wanted = wantedCharacter(ruleOf(row.id).text), played = playedCharacter();
    if (!wanted.empty() && !played.empty() && wanted != played && toldCharacter != row.id) {  // a second start goes on
        toldCharacter = row.id;
        return sayWarn(row.title + " starts only with " + wanted + ". Switch to " + wanted + ", then start the replay again");
    }
    if (row.hasStart && inVehicle()) return sayWarn("get out of the car first, then start the replay");  // the game put the player back on exit
    // Only for a missed mission. The node of a finished one can stay active in a real save: Credit Check, with its "complete"
    // flag on and no marker on the map.
    if (!(row.id.size() && missionDone(row.id)) && active.count(row.node)) return say(row.title + " is still on offer in your story. You can play it there");
    // A story jump from the save that the game opens at its start can get stuck. After a save loaded by hand,
    // it did not. So the message for a stuck jump asks for a load of the manual save.
    if (!quick) logf("the story in the game: %s", scriptThread() == g_firstThread ? "opened by the game" : "loaded by hand");
    std::string backup;
    if (!backupSaves(backup)) return;
    logf("backup %s", backup.c_str());
    logContent(("before the replay of " + row.title).c_str());
    if (quick) {
        logf("quick replay %08X (%s), active %zu finished %zu", row.node, row.id.c_str(), active.size(), finished.size());
        g_now = row;
        g_before = finished;
        g_thread = scriptThread();
        g_since = g_jumped = g_changed = GetTickCount64();
        g_activeBefore = active;
        g_falls = g_bounces = 0;
        g_awayUntil = 0;
        g_try = LAND_ROADSIDE;
        g_arrived = g_saveAsked = 0;
        g_warned = g_finished = g_ready = g_calm = g_playing = g_stuckLogged = g_reloaded = g_played = false;
        g_loadedAt = 0;
        g_quick = true;
        logMission("before");
        if (row.tab != T_MISSED) setPending(row.id, finished.size());
        fixClock();
        quickOn(row);
        logMission("after");
        g_phase = row.hasStart ? LANDING : REPLAY;
        return say(row.title + ": quick replay, without a story jump");
    }
    g_quick = g_played = false;
    learnWorld(active, finished);
    g_carTries = 0;
    g_oldState = q64(g_runner + 8);
    setOpen(row.node, finished.size());  // before the jump: the game can close at any time
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "jump %08X", row.node);
    bool ok = flowRun(cmd);
    logf("%s (%s), active %zu finished %zu\n%s", cmd, row.id.c_str(), active.size(), finished.size(), g_out.c_str());
    if (!ok || g_out.find("still being watched") != std::string::npos)
        return sayWarn("the jump was refused. Load your real save, then try again");
    g_now = row;
    g_before = finished;
    g_offered = active;
    g_autosaveSeen = autosaveTime();
    g_thread = scriptThread();
    g_phase = JUMPING;
    g_since = GetTickCount64();
    g_warned = g_finished = false;
    say("going back to " + row.title + ". Do not pause");
}

static void gpsOff();
static void endReplay() {
    gpsOff();
    if (!g_quick && !g_now.title.empty()) defuseAutosave();
    sayWarn("manual save loaded. The replay is over. Please wait until confirmation that the autosave is restored before quitting the game");
    g_before.clear();
    g_phase = SAVING;
    g_since = GetTickCount64();
    g_autosave = fs::file_time_type::min();
}

// 15 s after the load, asks the game for one autosave, and looks at the slot to see that it was written.
static void tickSaving() {
    ULONGLONG now = GetTickCount64();
    if (now < g_nextPoll) return;
    g_nextPoll = now + 1000;
    const ULONGLONG waited = now - g_since;
    if (g_autosave == fs::file_time_type::min()) {
        if (waited < 15000) return;
        std::set<uint32_t> active, finished;
        const bool busy = !readFlow(active, finished) || missionRunning() || askBool(0xF5B05E48C919637Eull, Args{});  // _IS_SAVE_IN_PROGRESS
        if (busy && waited < 120000) return;
        if (busy) {
            g_phase = IDLE;
            return sayWarn("no autosave was made: the game was busy. Your autosave slot can still hold the replay");
        }
        logContent("15 s after the load of the real save");
        if (!g_now.id.empty()) logf("flag 7 of %s after the load: %d", g_now.id.c_str(), missionDone(g_now.id));
        logStates(active);
        if (!g_pending.empty() && g_now.id == g_pending && missionDone(g_pending)) setPending("", 0);
        g_autosave = autosaveBase();
        const bool queued = askBool(0x25B9A814D864F969ull, Args{}.cell(0));  // queue an autosave (ViceHook tested 0)
        logf("autosave asked for: %s", queued ? "queued" : "not queued");
        g_since = now;
    } else if (autosaveTime() > g_autosave) {
        g_phase = IDLE;
        setOpen(0, 0);
        sayGood("the autosave is your real story again. You can quit the game now", 10000);
    } else if (waited > 180000) {  // the game can need more than 30 s
        g_phase = IDLE;
        sayWarn("the game wrote no autosave. Your autosave slot can still hold the replay");
    }
}

// Outside a replay, while one is still open: looks at each story that was loaded. One of the replay gets a warning. With any
// other, the game makes an autosave, and that ends it.
static void tickOpen() {
    static uint64_t thread = 0;
    static ULONGLONG since = 0, next = 0;
    static auto slot = fs::file_time_type::max();  // the autosave slot when the real story was seen
    const ULONGLONG now = GetTickCount64();
    if (!g_openBefore || now < next) return;
    next = now + 2000;
    const uint64_t t = scriptThread();
    if (t != thread) thread = t, since = now, g_leaked = false, slot = fs::file_time_type::max();
    if (!since) {
        if (autosaveTime() > slot) setOpen(0, 0), logf("an autosave of the real story is there");
        return;
    }
    if (!t || now - since < 10000) return;
    std::set<uint32_t> active, finished;
    if (!findRunner() || !readFlow(active, finished) || finished.empty()) return;
    since = 0;
    g_leaked = replayStory(t == g_firstThread, active.count(g_openNode) != 0, finished.size(), g_openBefore);
    logf("open replay %08X: finished %zu, before %zu, this story is %s", g_openNode, finished.size(), g_openBefore, g_leaked ? "from the replay" : "not from it");
    if (g_leaked) return sayWarn("this story is from a replay. Do not save. Load your manual save", 15000);
    slot = autosaveBase();
    g_now = Row{};
    g_phase = SAVING;
    g_since = now;
    g_autosave = fs::file_time_type::min();
}

// After a save load: ends the replay when the story of the real save is back. True when a load was seen.
static bool tickLoad() {
    uint64_t thread = scriptThread();
    if (!thread || thread == g_thread) return false;
    std::set<uint32_t> active, finished;
    if (!findRunner() || !readFlow(active, finished)) return true;  // still loading: look again at the next poll
    g_thread = thread;
    logf("save loaded: thread %llu, active %zu finished %zu", static_cast<unsigned long long>(thread), active.size(), finished.size());
    if (g_quick && restored(g_before, finished)) {  // the real save, or an autosave of the replay: the story is the same
        g_loadedAt = GetTickCount64();
        g_activeBefore = active;
        g_playing = g_played = g_finished = false;
        g_phase = REPLAY;
        return true;
    }
    // After a jump forward, from an early save, the replay also has all steps of the real save. Then only the node tells.
    if ((!restored(g_before, finished) || !g_offered.count(g_now.node)) && active.count(g_now.node)) {  // a save of the replay: go on from there
        g_phase = REPLAY;
        g_jumped = g_changed = GetTickCount64();
        g_activeBefore = active;
        g_ready = g_calm = g_playing = g_stuckLogged = g_finished = false;
        g_arrived = g_saveAsked = 0;
        g_falls = 3;  // the player is not at the landing place, so do not look for a fall
        g_reloaded = true;
        g_carTries = 0;
        repairWorld("save of the replay loaded", active, finished);
        say(std::string("the replay goes on from this save") + kWait, kWorldReady);
    } else endReplay();
    return true;
}

static void tickJump() {
    ULONGLONG now = GetTickCount64();
    if (now < g_nextPoll) return;
    g_nextPoll = now + 500;
    if (tickLoad()) return;
    std::set<uint32_t> active, finished;
    // The node was not active before the jump. It is now, so the jump is done. If it was active before, the jump is done
    // when the story has a new state and the game says that no jump runs, as in the survey.
    const uint64_t state = q64(g_runner + 8);
    const bool over = !g_offered.count(g_now.node) || (state && state != g_oldState && !missionRunning() && flowRun("ctl") && jumpOver(g_out));
    if (over && readFlow(active, finished) && active.count(g_now.node)) {
        logf("jump done after %.1f s, active %zu finished %zu", (now - g_since) / 1000.0, active.size(), finished.size());
        g_since = g_jumped = g_changed = now;
        g_try = LAND_ROADSIDE;
        g_ready = g_calm = g_playing = g_stuckLogged = g_reloaded = false;
        g_arrived = g_saveAsked = 0;
        g_falls = g_bounces = 0;
        g_awayUntil = 0;
        g_activeBefore = active;
        clearDone(active);
        switchOffLeftovers(active);
        repairWorld("after the jump", active, finished);
        fixClock();
        logMission("after the jump");
        g_phase = g_now.hasStart ? LANDING : REPLAY;
        if (!g_now.hasStart) say(g_now.title + " is ready. Its start place is not known, so go there yourself");
    } else if (!g_warned && now - g_since > 30000) {
        g_warned = true;
        sayWarn("the jump got stuck. This happens sometimes. Load your manual save, then start the replay again");
    }
}

// Holds the player frozen at a landing place until its ground is loaded, then puts the player down. A place on a roof,
// on a slope or in water is skipped. As ViceMenu's waypoint teleport: the ground is only asked once it is loaded.
static ULONGLONG g_landedAt;  // when the player was put down
static ULONGLONG g_chosenAt;  // when the landing place was chosen
// The closest road to START. One question at the start itself can give nothing (Credit Check, behind
// Raul's gate), so this also asks from points 60 m and 120 m around it, and takes the road that is closest to the start.
static bool closestRoad(Vec start, Vec& out, float& heading) {
    float best = 1e9f, nearBest = 1e9f, nearHeading = 0;
    int answers = 0;
    Vec any, nearRoad;  // a road that is too close, only used when there is no other
    for (int i = 0; i < 17 && (i == 0 || best == 1e9f || i % 8 != 1); i++) {  // the start, then one ring at a time
        const float ring = i == 0 ? 0.0f : i < 9 ? 60.0f : 120.0f, a = static_cast<float>(i) * 0.78539816f;
        for (int type : {0, 1}) {  // 0: open roads, 1: private and small ones too
            alignas(16) Vec node;
            const Vec from{start.x + ring * std::cos(a), start.y + ring * std::sin(a), start.z, 0};
            alignas(16) float turn[4] = {};  // radians
            if (!askBool(0x34DBCCABDC3002B3ull, Args{}.vec(from).out(node).cell(reinterpret_cast<uint64_t>(turn)).cell(type).num(3.0f).cell(0))) continue;  // GET_CLOSEST_VEHICLE_NODE_WITH_HEADING
            answers++, any = node;
            const float d = std::hypot(node.x - start.x, node.y - start.y);
            if (!farEnough(start, node)) {
                if (nearStart(start, node) && d < nearBest) nearBest = d, nearRoad = node, nearHeading = turn[0] * 57.29578f;
                continue;
            }
            if (nearStart(start, node) && d < best) best = d, out = node, heading = turn[0] * 57.29578f;
            if (d < 250) break;  // an open road is better than a private one
        }
    }
    if (best < 1e9f) return true;
    if (nearBest < 1e9f) return out = nearRoad, heading = nearHeading, true;
    static ULONGLONG logged = 0;
    if (GetTickCount64() - logged > 2000) logged = GetTickCount64(), logf("no road: %d answers, the last at %.1f %.1f %.1f", answers, any.x, any.y, any.z);
    return false;
}
// GET_SAFE_COORD_FOR_PED: a place where a person can walk, at most 40 m from FROM and at its height.
static bool safePlace(Vec from, bool pavement, Vec& out) {
    alignas(16) Vec safe;
    if (!askBool(0x75BE663549E37178ull, Args{}.vec(from).cell(pavement).out(safe).cell(pavement ? 1 : 2))) return false;
    if (std::hypot(safe.x - from.x, safe.y - from.y) > 40 || std::fabs(safe.z - from.z) > 4) return false;
    out = safe;
    return true;
}
// Asks the game for the landing place of try WHICH. False when the roads are not loaded yet or too far away.
static bool landingPlace(int which, Vec& out) {
    if (which == LAND_START) return out = g_now.start, true;
    float heading = 0;
    if (!closestRoad(g_now.start, out, heading)) return false;
    g_road = out;
    if (which == LAND_ROAD) return true;
    alignas(16) Vec side;
    alignas(16) float turned[4] = {};  // _GET_POSITION_BY_SIDE_OF_ROAD_USING_HEADING, degrees
    if (askBool(0xDDEDEFC91E014B73ull, Args{}.vec(out).num(heading).out(side).cell(reinterpret_cast<uint64_t>(turned))) && nearStart(g_now.start, side)) out = side;
    if (Vec safe; which == LAND_SAFE && safePlace(out, true, safe) && (farEnough(g_now.start, safe) || !farEnough(g_now.start, out))) out = safe;
    return true;
}

// The GPS of the player goes to the mission start. Off again when the mission starts or the replay ends, but only if it
// still goes there: the player can choose another place.
static void gpsOff();
static void gpsOn() {
    uint64_t r[2];
    const Vec& s = g_now.start;
    // _SET_NEW_WAYPOINT_AT_COORD takes three single numbers, not a vector
    g_gps = callNative(0x43D5F41AED047FF0ull, Args{}.num(s.x).num(s.y).num(s.z).cell(0), r);
    logf("GPS to the start: %s", g_gps ? "asked for" : "the call faulted");
}
// The GPS follows the icon of the mission on the map, as if the player had chosen it. The game's script for a meeting with
// the partner does the same two calls. False when the game shows no icon yet.
static bool gpsToIcon() {
    uint64_t icon[2] = {}, r[2];
    callNative(0x8292BC7DDD7DFB5Cull, Args{}.cell(idHash(g_now.id)).cell(static_cast<uint32_t>(-1)), icon);
    if (static_cast<int32_t>(icon[0]) <= 0) return false;
    gpsOff();
    g_gps = callNative(0x0CC0B6F6B3F609C7ull, Args{}.cell(0).cell(icon[0]), r);
    logf("GPS to the icon %X: %s", static_cast<uint32_t>(icon[0]), g_gps ? "asked for" : "the call faulted");
    return true;
}
// The game puts its own marker on the map when the mission can start with this character. From then on, that is the start.
static void useMarker() {
    uint64_t r[2] = {};
    Vec at;
    if (!g_played && g_now.hasStart && !g_iconRoute) {
        g_iconRoute = gpsToIcon();
        if (!g_iconRoute && !g_gps && GetTickCount64() - g_landedAt > 15000) gpsOn();  // no icon: our own marker
    }
    if (g_marker || g_played || !g_now.hasStart || !callNative(0x47BC079321F54746ull, Args{}.cell(idHash(g_now.id)).cell(0), r)) return;  // _GET_LOCATION_BLIP_COORDS
    memcpy(&at, r, 16);
    const float d = std::hypot(at.x - g_now.start.x, at.y - g_now.start.y);
    if (!std::isfinite(d) || d > 150 || (at.x == 0 && at.y == 0)) return;
    g_marker = true;
    logf("marker at %.1f %.1f %.1f, %.1f m from the start of the list", at.x, at.y, at.z, d);
    if (d < 1) return;
    g_now.start = {at.x, at.y, at.z, 0};
}
static void gpsOff() {
    if (!g_gps) return;
    g_gps = false;
    uint64_t r[2] = {};
    Vec at;
    if (!askBool(0x3954A11BDFD4E440ull, Args{}) || !callNative(0x3C0878C4D64CF2F8ull, Args{}, r)) return;  // IS_WAYPOINT_ACTIVE, _GET_WAYPOINT_COORDS
    memcpy(&at, r, 16);
    if (std::hypot(at.x - g_now.start.x, at.y - g_now.start.y) < 30) callNative(0xFDF2CBC60573BE17ull, Args{}, r);  // SET_WAYPOINT_OFF
}

static void tickLanding() {
    Args e;
    if (tickLoad() || !mover(e)) return;
    // The game must see the mission while the player is outside its area. If not, it can keep the mission locked with
    // "leave the area" (flag 12; Day Release and Safe Word).
    if (g_quick && GetTickCount64() - g_jumped < 5000) return void(g_since = GetTickCount64());
    if (g_awayUntil) {
        Vec away = g_now.start;
        away.x += 200, away.z += 80;
        freeze(e, true);
        place(e, away);
        if (GetTickCount64() < g_awayUntil) return;
        g_awayUntil = 0;
        g_since = GetTickCount64();
        g_try = LAND_ROADSIDE;
    }
    static Vec target;       // the chosen landing place
    static bool chosen = false;
    static int chosenTry = -1;
    const ULONGLONG waited = GetTickCount64() - g_since;
    if (waited < 100 || chosenTry != g_try) chosen = false, chosenTry = g_try, g_road = g_now.start;
    uint64_t r[2];
    if (!chosen) {  // wait above the start, so that the game loads its roads
        Vec above = g_now.start;
        above.z += 40;
        freeze(e, true);
        place(e, above);
        callNative(0x9D5FCC36F5C8DF0Eull, Args{}.vec(g_now.start), r);  // REQUEST_COLLISION_AT_COORD
        if (waited < 1500) return;
        chosen = landingPlace(g_try, target);
        if (!chosen && waited < 8000 && g_try != LAND_START) return;
        if (!chosen) {  // no road: a place to walk near the start, then the start itself
            chosen = true;
            if (!safePlace(g_now.start, true, target) && !safePlace(g_now.start, false, target)) g_try = chosenTry = LAND_START, target = g_now.start;
        }
        logf("landing %d: %.1f %.1f %.1f, %.0f m from the start, road at %.1f %.1f", g_try, target.x, target.y, target.z, std::hypot(target.x - g_now.start.x, target.y - g_now.start.y), g_road.x, g_road.y);
        g_chosenAt = GetTickCount64();
    }
    Vec at = target;
    at.z += 1.0f;  // the middle of the player
    freeze(e, true);
    place(e, at);
    callNative(0x9D5FCC36F5C8DF0Eull, Args{}.vec(at), r);
    const ULONGLONG there = GetTickCount64() - g_chosenAt;
    if (there < 1500 || (!askBool(0xAD4630A3414E9FF6ull, e) && there < 15000)) return;  // HAS_COLLISION_LOADED_AROUND_ENTITY
    float ground = 0;
    alignas(16) Vec normal;
    Vec top = at;
    top.z += 1.5f;
    const bool found = askBool(0x9CE61954D5D63565ull, Args{}.vec(top).cell(reinterpret_cast<uint64_t>(&ground)).out(normal)) &&
                       std::fabs(ground - target.z) < 3;  // GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD
    if (!found && there < 5000) return;
    if (found) at.z = ground + 1.0f;
    logf("landing %d: ground %s %.1f", g_try, found ? "at" : "not found", ground);
    chosen = g_marker = g_iconRoute = false;
    place(e, at);
    callNative(0xBA3B9AE430D463F9ull, Args(e).num(headingTo(at, g_now.start)), r);  // SET_ENTITY_HEADING
    freeze(e, false);
    g_landed = at;
    g_landedAt = GetTickCount64();
    g_phase = REPLAY;
    g_gps = false;
    say(g_now.title + (g_try == LAND_START ? ": you are at the start" : ": the start is close, and your GPS shows the way") + kWait, kWorldReady);
}

// While the story changes, the ground can go away under the player. Puts the player back down, at the next place.
static bool tickFall() {
    Vec p;
    if (!g_now.hasStart || g_playing || g_played || g_falls >= 3 || scriptThread() != g_thread || GetTickCount64() - g_jumped > 240000 || !playerAt(p) || !fellThrough(g_landed, p)) return false;
    g_falls++;
    logf("fall %d: player at %.1f %.1f %.1f, landed at %.1f %.1f %.1f", g_falls, p.x, p.y, p.z, g_landed.x, g_landed.y, g_landed.z);
    if (g_try < kTries - 1) g_try++;
    g_since = GetTickCount64();
    g_phase = LANDING;
    sayWarn("the ground was not there. You are put back");
    return true;
}

// ---- Moments: start the running mission again at another stage ------------------------------------
//
// A mission object keeps its current stage, and the game's own "Retry Checkpoint" starts the mission again at that stage
// (docs/DEVELOPER.md). So this writes one number, and the player uses Retry Checkpoint. The objects can move in memory:
// every use looks for them again.

static std::vector<Stages> g_stages;
static Stages g_moments;      // of the running mission
static uint32_t g_stageNow;

static std::vector<SceneName> g_names;  // what the player typed
static std::vector<Favorite> g_favorites;

static void saveNames() {
    std::ofstream f(g_dir / L"names.txt", std::ios::trunc);
    char b[32];
    for (const SceneName& n : g_names) snprintf(b, sizeof(b), "%08X %08X %d ", n.script, n.stage, n.sent), f << b << n.name << '\n';
}
static void saveFavorites() {
    std::ofstream f(g_dir / L"favorites.txt", std::ios::trunc);
    char b[16];
    for (const Favorite& v : g_favorites) snprintf(b, sizeof(b), " %08X", v.stage), f << v.id << b << '\n';
}
static void loadPlayerLists() {
    g_names.clear(), g_favorites.clear();
    std::string line;
    SceneName n;
    Favorite v;
    for (std::ifstream f(g_dir / L"names.txt"); std::getline(f, line);)
        if (parseSceneName(line, n)) g_names.push_back(n);
    for (std::ifstream f(g_dir / L"favorites.txt"); std::getline(f, line);)
        if (parseFavorite(line, v) && favoriteIndex(g_favorites, v.id, v.stage) < 0) g_favorites.push_back(v);
}
// Adds or removes a favorite. A mission without an id cannot be one.
static void toggleFavorite(const std::string& id, uint32_t stage) {
    if (id.empty()) return sayWarn("this mission cannot be a favorite, because it has no id");
    const int i = favoriteIndex(g_favorites, id, stage);
    if (i >= 0) g_favorites.erase(g_favorites.begin() + i);
    else g_favorites.push_back({id, stage});
    saveFavorites();
}

// The good names from all players. "Update scene names" and "Get lists.cmd" write this file.
static fs::path sharedFile() { return gameDir() / L"shared-names.txt"; }
static std::vector<SceneName> g_builtin;  // the names in stages.txt, as the menu shows them
static void loadStages() {
    g_builtin.clear();
    g_stages.clear();
    std::ifstream in(sharedFile(), std::ios::binary);
    const std::vector<SceneName> shared = parseSharedNames({std::istreambuf_iterator<char>(in), {}});
    std::ifstream f(g_dir / L"stages.txt");
    std::string line;
    Stages s;
    while (std::getline(f, line))
        if (parseStages(line, s)) {
            // A name that is in stages.txt now is done: the review took it.
            const size_t before = g_names.size();
            g_names.erase(std::remove_if(g_names.begin(), g_names.end(), [&](const SceneName& n) {
                const int i = n.script == s.script ? stageIndex(s, n.stage) : -1;
                return i >= 0 && s.list[i].name == n.name;
            }), g_names.end());
            if (g_names.size() != before) saveNames();
            for (size_t i = 0; i < s.list.size(); i++)
                if (!s.list[i].name.empty()) g_builtin.push_back({s.script, s.list[i].hash, true, stageLabel(s, static_cast<int>(i))});
            applyNames(s, shared);
            applyNames(s, g_names);
            g_stages.push_back(s);
        }
}
static const Stages* scriptOf(uint32_t script) {
    for (const Stages& s : g_stages)
        if (s.script == script) return &s;
    return nullptr;
}

static uint32_t g_oldStage;       // reported before the mission started: ignored for 10 seconds
static ULONGLONG g_missionAt;     // when the mission started or started again
static uint32_t g_want;           // the stage to start again at, 0: none
static uint32_t g_hold;           // the stage that is kept in the mission object until then
static ULONGLONG g_wantAt;        // when the last try was made, 0: not yet
static int g_wantTries;
static uint64_t g_object;         // the mission object and its type record, from the last search
static uint64_t g_record;
static std::set<uint32_t> g_seen;  // the stages that the running mission reported

// The stage that the mission reported to the game last: 0x2976017DD7C00020 keeps it here (build 1.0.2.1).
static uint32_t reportedStage() {
    const uint64_t image = gameImage(), at = image ? q64(image + 0x9E24D98) : 0;
    return at ? q32(at + 0x1AC) : 0;
}

static void logOutfits();
static void tickStage() {
    const uint32_t stage = reportedStage();
    if (!stage || stage == g_stageNow || (stage == g_oldStage && GetTickCount64() - g_missionAt < 10000)) return;
    g_stageNow = stage;
    g_seen.insert(stage);
    if (!g_moments.script || stageIndex(g_moments, stage) < 0) {
        const Stages* one = onlyScript(g_stages, {stage});
        if (!one) one = onlyScript(g_stages, g_seen);
        g_moments = one ? *one : Stages{};
    }
    logf("stage %08X, script %08X, part %d of %zu", stage, g_moments.script, stageIndex(g_moments, stage) + 1, g_moments.list.size());
    logOutfits();
}

// "Drive to club" or "Part 7" of the running mission, empty when not known.
static std::string stageText() {
    if (!g_playing || !g_stageNow) return "";
    if (const int i = stageIndex(g_moments, g_stageNow); i >= 0) return stageLabel(g_moments, i);
    std::string text;  // not sure which script: only a text that fits all of them
    for (const Stages& s : g_stages)
        if (const int i = stageIndex(s, g_stageNow); i >= 0) {
            if (!text.empty() && text != stageLabel(s, i)) return "";
            text = stageLabel(s, i);
        }
    return text;
}

static void missionStarted(bool first) {
    g_missionAt = GetTickCount64();
    g_oldStage = first ? reportedStage() : 0;
    if (!first) return;  // Retry Checkpoint: the same mission again
    g_moments = {};
    g_stageNow = 0;
    g_seen.clear();
    loadStages();
    g_want = g_startStage;
    g_wantAt = 0;
    g_wantTries = 0;
}

// The memory of the two script heaps. The places are from ViceHook (MIT, (c) 2026 Ethan Aldrich), build 1.0.2.1.
struct Region { uint64_t at, size; };
struct Heaps {
    std::vector<Region> regions;
    uint64_t lo[2] = {}, hi[2] = {};
    bool has(uint64_t p) const { return (p >= lo[0] && p < hi[0]) || (p >= lo[1] && p < hi[1]); }
    Heaps() {
        const uint64_t image = gameImage();
        for (int k = 0; image && k < 2; k++) {  // young, then old: the old object counts
            const uint64_t space = q64(image + (k ? 0xABCE1E8 : 0xABCE178));
            MEMORY_BASIC_INFORMATION mi{};
            if (!space || !VirtualQuery(reinterpret_cast<void*>(space), &mi, sizeof(mi))) continue;
            void* const all = mi.AllocationBase;
            if (k && lo[0] == reinterpret_cast<uint64_t>(all)) continue;  // both heaps are in one block
            lo[k] = hi[k] = reinterpret_cast<uint64_t>(all);
            for (; VirtualQuery(reinterpret_cast<void*>(hi[k]), &mi, sizeof(mi)) && mi.AllocationBase == all; hi[k] += mi.RegionSize)
                if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && mi.RegionSize <= (1ull << 30)) regions.push_back({hi[k], mi.RegionSize});
        }
    }
};
// All objects of the class CLS of SCRIPT. An object starts with the address of its type record.
static std::vector<uint64_t> findObjects(uint64_t cls, uint32_t script) {
    const Heaps heaps;
    std::unordered_map<uint64_t, bool> records;
    std::vector<uint64_t> buf, out;
    for (const Region& region : heaps.regions) {
        buf.resize(region.size / 8);
        if (!rawRead(region.at, buf.data(), buf.size() * 8)) continue;
        for (size_t i = 0; i < buf.size(); i++) {
            const uint64_t rec = buf[i] & kHeaderMask;
            if (rec < 0x10000 || rec > 0x7FFFFFFFFFFF || rec % 8 || heaps.has(rec)) continue;
            auto known = records.find(rec);
            if (known == records.end()) known = records.emplace(rec, q64(rec + 0x10) == cls && q32(q64(rec + kRecProgram) + 0x10) == script).first;
            if (known->second) out.push_back(region.at + i * 8);
        }
    }
    return out;
}

// Finds the running mission in the two script heaps. With WANT, also writes that stage to it. The number of objects, 0:
// none. An object starts with the address of its type record, which has the hash of the class at +0x10. The places of the
// heaps are from ViceHook (MIT, (c) 2026 Ethan Aldrich), build 1.0.2.1.
static int findMission(uint32_t want = 0) {
    const ULONGLONG t0 = GetTickCount64();
    const uint64_t image = gameImage();
    const Heaps heaps;
    const std::vector<Region>& regions = heaps.regions;
    std::map<uint64_t, const Stages*> classes;
    for (const Stages& s : g_stages) classes[s.cls] = &s;
    std::unordered_map<uint64_t, const Stages*> records;  // type record -> its mission class, or null
    std::vector<uint64_t> buf;
    int found = 0, written = 0;
    for (const Region& region : regions) {
        buf.resize(region.size / 8);
        if (!rawRead(region.at, buf.data(), buf.size() * 8)) continue;
        for (size_t i = 0; i < buf.size(); i++) {
            const uint64_t rec = buf[i] & kHeaderMask;
            if (rec < 0x10000 || rec > 0x7FFFFFFFFFFF || rec % 8 || heaps.has(rec)) continue;
            auto known = records.find(rec);
            if (known == records.end()) {
                auto c = classes.find(q64(rec + 0x10));
                const bool ok = c != classes.end() && q32(q64(rec + kRecProgram) + 0x10) == c->second->script;
                known = records.emplace(rec, ok ? c->second : nullptr).first;
            }
            if (!known->second) continue;
            const Stages& s = *known->second;
            const uint64_t field = region.at + i * 8 + s.offset;
            const uint32_t stage = q32(field);
            if (stageIndex(s, stage) < 0) continue;  // not started, or not an object
            g_moments = s;
            g_stageNow = stage;
            g_object = field - s.offset;
            g_record = rec;
            found++;
            logf("moment: object %llX of script %08X, stage %08X", field - s.offset, s.script, stage);
            if (want && stageIndex(s, want) >= 0) {
                const bool ok = WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(field), &want, 4, nullptr) && q32(field) == want;
                written += ok;
                logf("moment: stage %08X -> %08X %s", stage, want, ok ? "written" : "NOT written");
            }
        }
    }
    logf("moment: %d objects, %zu heap regions, %zu records, image %llX, %llu ms", found, regions.size(), records.size(), image, GetTickCount64() - t0);
    return want ? written : found;
}

// Asks the running mission for an option of the pause menu: 1 retry, 2 restart, 3 quit, 4 skip. The menu submits the same
// event: gamemodes 06B154, the options "restartstageforinstancedmission" and "skipstageforinstancedmission". The native reads only the number of the event type (+0x18) and its size (+0x70) from
// a type record, so the record here has only these two.
static bool submitOption(int number) {
    static uint64_t record[0x88 / 8], type[4];
    const uint32_t id = 0xD0BD8EBC;
    const uint16_t size = 4;
    memcpy(reinterpret_cast<char*>(record) + 0x18, &id, 4);
    memcpy(reinterpret_cast<char*>(record) + 0x70, &size, 2);
    type[2] = reinterpret_cast<uint64_t>(record);
    uint64_t option[2] = {static_cast<uint64_t>(number)}, players[2] = {1}, out[2];
    return callNative(0xE220C2324E227F3Cull, Args{}.cell(reinterpret_cast<uint64_t>(option)).cell(reinterpret_cast<uint64_t>(type)).cell(reinterpret_cast<uint64_t>(players)), out);
}

// Every frame: keeps the wanted stage in the mission object until the mission reports that stage. Without
// this, the mission writes its own stage back.
static void tickMoment() {
    if (!g_want) return;
    const ULONGLONG now = GetTickCount64();
    if (!g_playing && g_wantTries == 0) return;  // the mission did not start yet
    const uint32_t reported = reportedStage();
    if (g_wantTries && now - g_wantAt > 1500 && reported == g_want) {
        logf("moment: %08X reached after %d tries", g_want, g_wantTries);
        g_want = 0;
        return;
    }
    if (g_wantTries && g_object && (q64(g_object) & kHeaderMask) == g_record) {
        const uint64_t field = g_object + g_moments.offset;
        const uint32_t stage = q32(field);
        if (stage != g_hold && stageIndex(g_moments, stage) >= 0) WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(field), &g_hold, 4, nullptr);
    }
    if (!g_playing || now - g_wantAt < 20000) return;
    if (!g_wantTries && (now - g_missionAt < 5000 || !reported || (reported == g_oldStage && now - g_missionAt < 10000))) return;
    if (g_wantTries >= 3) {
        logf("moment: %08X not reached", g_want);
        g_want = 0;
        return sayWarn("the part did not start. Choose it again, or use Retry Checkpoint in the pause menu");
    }
    g_wantAt = now;
    if (!findMission() || stageIndex(g_moments, g_want) < 0) {
        if (now - g_missionAt > 60000) g_want = 0, sayWarn("the mission was not found. It plays from the beginning");
        return;
    }
    const Ask ask = askFor(g_moments, g_want, g_wantTries++);
    g_hold = ask.write;
    const bool written = findMission(g_hold) > 0, sent = written && submitOption(ask.option);
    logf("moment: try %d for %08X with %s from %08X: %s", g_wantTries, g_want, ask.option == kSkip ? "skip" : "retry", g_hold, sent ? "sent" : "failed");
}

// For the log: the outfits at each part, to learn how a mission changes clothes (Safe Word, part 5 to 6).
static void logOutfits() {
    uint64_t v[4][2] = {};
    int i = 0;
    for (const char* who : {"player_jason", "player_lucia"})
        for (int set : {0, 1}) callNative(0x191BF9A5317725A0ull, Args{}.cell(joaat(who)).cell(set), v[i++]);  // _GET_ACTIVE_PERSCHAR_OUTFIT_HASH
    logf("outfits: Jason %08X (set %08X), Lucia %08X (set %08X)", static_cast<uint32_t>(v[0][0]), static_cast<uint32_t>(v[1][0]), static_cast<uint32_t>(v[2][0]), static_cast<uint32_t>(v[3][0]));
}

// ---- Survey --------------------------------------------------------------------------------------

// Jumps to each mission and writes the story lists after each jump to survey.log. If all finished nodes of mission A are
// also finished at mission B, A comes before B (tools/story-order/order.py). It starts when the menu opens and the file
// survey.on is there. It stops at the last chapter with a finished story mission, so it shows nothing new.
static std::vector<StoryMission> g_survey;
static size_t g_at;
static bool g_asked;           // the jump to g_survey[g_at] is running
static int g_stuck;
static ULONGLONG g_held;      // since when the story is paused between two jumps, 0: it runs

static void writeLists(const StoryMission& m, const std::set<uint32_t>& active, const std::set<uint32_t>& finished) {
    FILE* f = _wfopen((g_dir / L"survey.log").c_str(), L"a");
    if (!f) return;
    fprintf(f, "MISSION %08X\t%d\t%s\t%s\t%s\nACTIVE", m.node, m.chapter, m.kind, missionId(m).c_str(), m.title);
    for (uint32_t n : active) fprintf(f, " %08X", n);
    fprintf(f, "\nFINISHED");
    for (uint32_t n : finished) fprintf(f, " %08X", n);
    fprintf(f, "\n");
    fclose(f);
}
static void startSurvey() {
    if (g_phase != IDLE) return sayWarn("load your real save first, then start the survey");
    std::set<uint32_t> active, finished;
    if (!findRunner() || !readFlow(active, finished)) return sayWarn("the story is not readable yet. Try again in a moment");
    if (missionRunning()) return sayWarn("a mission is in progress. Finish it first");
    std::string backup;
    if (!backupSaves(backup)) return;
    int chapter = 0;
    for (const auto& m : kStory)
        if (m.id[0] && strcmp(m.kind, "Story") == 0 && m.chapter > chapter && missionDone(std::string(m.id))) chapter = m.chapter;
    g_survey = surveyList(chapter);
    // Of the open chapter, only finished missions: a jump past the player's story can show messages of missions not played yet.
    g_survey.erase(std::remove_if(g_survey.begin(), g_survey.end(), [&](const StoryMission& m) {
        const std::string id = missionId(m);
        return m.chapter == chapter && (id.empty() || !missionDone(id));
    }), g_survey.end());
    std::error_code e;
    fs::rename(g_dir / L"survey.on", g_dir / L"survey.done", e);
    fs::remove(g_dir / L"survey.log", e);
    logf("survey: %zu missions, backup %s", g_survey.size(), backup.c_str());
    g_before = finished;
    g_thread = scriptThread();
    g_at = 0, g_stuck = 0, g_held = 0, g_asked = false;
    g_phase = SURVEY;
    say("survey of " + std::to_string(g_survey.size()) + " missions. Do not touch the game");
}
static void endSurvey(const char* text) {
    g_now = Row{};  // no mission: the next load of any save ends it
    g_finished = true;
    g_phase = REPLAY;
    say(text);
}
static void tickSurvey() {
    const ULONGLONG now = GetTickCount64();
    if (now < g_nextPoll) return;
    g_nextPoll = now + 500;
    if (scriptThread() != g_thread) {
        endSurvey("the survey stopped, because a save was loaded");
        return void(tickLoad());
    }
    if (g_at >= g_survey.size()) return endSurvey("the survey is done. Load your manual save now");
    const StoryMission& m = g_survey[g_at];
    if (!g_asked) {
        // The story is also paused for a moment around a jump. Only a long pause is a mission.
        if (missionRunning()) {
            if (!g_held) g_held = now;
            if (now - g_held > 20000) endSurvey("a mission started, so the survey stopped. Load your manual save");
            return;
        }
        g_held = 0;
        g_oldState = q64(g_runner + 8);
        char cmd[32];
        snprintf(cmd, sizeof(cmd), "jump %08X", m.node);
        if (!flowRun(cmd) || g_out.find("still being watched") != std::string::npos) {
            if (++g_stuck < 20) return;  // the last jump is not over yet: ask again
            logf("survey %08X refused: %s", m.node, g_out.substr(0, 600).c_str());
            return endSurvey("the game refused the jump, so the survey stopped. Load your manual save");
        }
        g_asked = true, g_stuck = 0, g_since = now;
        return;
    }
    std::set<uint32_t> active, finished;
    const uint64_t state = q64(g_runner + 8);
    // The state changes before the jump is over, and the node can be active from the jump before. So also ask the game.
    if (state && state != g_oldState && !missionRunning() && flowRun("ctl") && jumpOver(g_out) && readFlow(active, finished) &&
        active.count(m.node)) {
        writeLists(m, active, finished);
        logf("survey %zu of %zu: %08X %.1f s, active %zu finished %zu", g_at + 1, g_survey.size(), m.node, (now - g_since) / 1000.0, active.size(), finished.size());
        g_asked = false;
        g_at++;
    } else if (now - g_since > 90000) {
        logf("survey %08X: stuck", m.node);
        endSurvey("a jump is stuck, so the survey stopped. Load your manual save");
    }
}

// Ends the group of Jason and Lucia when the mission does not allow it. These are the calls of the game's own script for a
// partner in the open world (gamemodes.story000, 1E093F).
static void endGroup() {
    static ULONGLONG next = 0;
    static int tries = 0;
    static std::string last;
    const int rule = partnerRule(ruleOf(g_now.id).text);
    const std::string key = g_now.id + std::to_string(g_jumped);
    if (key != last) last = key, tries = 0, next = 0;
    if (g_played || rule >= 0 || tries >= 8 || GetTickCount64() < next || GetTickCount64() - g_landedAt < 8000) return;
    uint64_t player[2] = {}, index[2] = {}, who[2] = {}, other[2] = {}, ped[2] = {}, r[2];
    callNative(0x6471F11FF69D8A77ull, Args{}, player);                   // PLAYER_PED_ID
    callNative(0x26A8372BB81C7A4Full, Args{}, index);                    // GET_PLAYER_INDEX
    callNative(0x6BB683FC651CCE47ull, Args{}.cell(index[0]), who);       // _GET_PLAYER_CHARACTER_HASH
    const char* name = static_cast<uint32_t>(who[0]) == joaat("player_jason") ? "player_lucia" : "player_jason";
    callNative(0xCFF4391AEED220A9ull, Args{}.cell(joaat(name)), other);  // _QUERY_PERSCHAR_INDEX_FROM_HASH
    callNative(0x9351E011CE38F58Eull, Args{}.cell(other[0]).cell(other[1]), ped);  // _GET_PERSCHAR_PED_INDEX
    const bool there = (ped[0] || ped[1]) && askBool(0xD1F0E9882BD42914ull, Args{}.cell(ped[0]).cell(ped[1]));  // DOES_ENTITY_EXIST
    const bool grouped = there && askBool(0xAB7822DC01A10F2Dull, Args{}.cell(player[0]).cell(player[1]).cell(ped[0]).cell(ped[1]));
    if (!grouped) return;
    next = GetTickCount64() + 5000;
    tries++;
    logf("partner %s: grouped, but the mission starts without a partner, try %d", name, tries);
    const Args both = Args{}.cell(player[0]).cell(player[1]).cell(ped[0]).cell(ped[1]);
    callNative(0xF3043095112DFF9Full, Args(both).cell(1).cell(1), r);        // stop to follow
    callNative(0x04EB943D128BFF80ull, Args{}.cell(ped[0]).cell(ped[1]), r);  // REMOVE_PED_FROM_GROUP
}

#include "replay_car.inc"
#include "replay_partner.inc"

static void tickReplay() {
    if (tickFall()) return;
    tickMoment();
    if (GetTickCount64() < g_nextPoll) return;
    g_nextPoll = GetTickCount64() + 1000;
    if (!g_quick && !g_now.title.empty()) defuseAutosave();
    if (tickLoad()) return;
    const ULONGLONG now = GetTickCount64();
    if (g_loadedAt) {
        if (now - g_loadedAt < 5000) return;
        g_loadedAt = 0;
        logContent("after a load");
        if (missionDone(g_now.id)) return endReplay();
        g_jumped = g_changed = now;
        g_ready = g_calm = g_stuckLogged = false;
        g_arrived = g_saveAsked = 0;
        g_falls = 3;  // the player is not at the landing place
        g_reloaded = true;
        logMission("the replay goes on after a load");
        return say(g_now.title + ": the replay goes on from this save. Go to the start");
    }
    if (g_finished) return;
    std::set<uint32_t> active, finished;
    if (!readFlow(active, finished)) return;
    if (active != g_activeBefore) g_activeBefore = active, g_changed = now;
    const bool playing = missionRunning();
    if (playing != g_playing) logf("a mission %s", playing ? "started" : "stopped");
    if (playing && !g_playing) gpsOff(), missionStarted(!g_played);
    g_playing = playing;
    g_played |= playing;
    // The mission's node leaves the active list when the mission is over. Scenes can still follow. A quick replay has no
    // node in the list: there, the game sets the "complete" flag again.
    if (g_quick ? g_played && !playing && missionDone(g_now.id) : !active.count(g_now.node)) {
        g_finished = true;
        return sayGood(g_now.title + " is finished. Load your manual save when you are ready");
    }
    static ULONGLONG playedAt = 0;
    if (playing) return playedAt = now, tickStage(), logClock(), tickCar();
    useMarker();
    if (playedAt && now - playedAt < 30000) return;  // Retry Checkpoint stops and starts the mission: no teleport, no clock
    g_needPartner = missionFlag(g_now.id, 14);  // went off when Lucia joined in Credit Check
    endGroup();
    callPartner();
    // Locked: take the player out of the area and back, as if the player left and came again.
    static ULONGLONG lockedSince = 0;
    if (!g_calm || !g_now.hasStart || g_reloaded || !missionFlag(g_now.id, 12)) lockedSince = 0;
    else if (!lockedSince) lockedSince = now;
    else if (g_bounces < 2 && now - lockedSince > 3000 && !inVehicle()) {
        lockedSince = 0;
        g_bounces++;
        logf("locked (flag 12), disturbances %d: away and back, try %d", disturbances(), g_bounces);
        g_awayUntil = now + 6000;
        g_phase = LANDING;
        return say(g_now.title + " is locked. You leave the area for a moment");
    }
    if (g_ready) fixClock();  // the player can need longer than the hours of the mission last
    logStates(active);
    tickCar();
    if (g_played) g_ready = g_calm = true;  // the mission ran: no "needs" message and no autosave at its end
    if (!g_ready && now - std::max(g_landedAt, g_jumped) > kWorldReady) {
        g_ready = true;
        const std::string& needs = ruleOf(g_now.id).text;
        logf("%s is ready. Needs: %s", g_now.title.c_str(), needs.c_str());
        if (const std::string who = wantedCharacter(needs); !who.empty() && playedCharacter() != who) sayWarn(g_now.title + " starts only with " + who);
        else if (!needs.empty() && !partnerRule(needs)) sayWarn(g_now.title + " needs: " + needs);
        repairWorld("ready", active, finished);
        if (g_quick) g_calm = true, logMission("quick replay ready");
    }
    // The rest of the story can change for minutes more (Meet the Heders, 2 minutes 20). The mission itself is
    // on offer long before, so the player does not wait for this.
    if (!g_calm && settled(now - g_jumped, now - g_changed)) {
        g_calm = true;
        clearDone(active);
        logMission("story calm");
        repairWorld("story calm", active, finished);
        logContent("story calm");
        fixClock();
        // A load of an autosave with the replay story builds the world again, without the leftovers of the real save.
        if (!g_reloaded) {
            g_autosave = autosaveBase();
            g_saveAsked = now;
            logf("autosave of the replay asked for: %s", askBool(0x25B9A814D864F969ull, Args{}.cell(0)) ? "queued" : "not queued");
        }
    }
    if (g_saveAsked && autosaveTime() > g_autosave) {
        g_saveAsked = 0;
        say("the autosave now has the replay. If the mission does not start, load the autosave");
    } else if (g_saveAsked && now - g_saveAsked > 180000) {
        g_saveAsked = 0;
        logf("no autosave of the replay after 3 minutes");
    }
    // For the log: the player waits at the start and nothing happens.
    Vec p;
    const bool there = g_ready && g_now.hasStart && playerAt(p) &&
                       std::hypot(p.x - g_now.start.x, p.y - g_now.start.y) < 5 && std::fabs(p.z - g_now.start.z) < 4;
    if (!there) g_arrived = 0;
    else if (!g_arrived) g_arrived = now, logf("player at the start");
    else if (!g_stuckLogged && now - g_arrived > 10000) g_stuckLogged = true, logMission("10 s at the start, no mission");
}

// ---- Menu ----------------------------------------------------------------------------------------

enum Key { K_NONE, K_TOGGLE, K_UP, K_DOWN, K_PAGEUP, K_PAGEDOWN, K_LEFT, K_RIGHT, K_TABLEFT, K_TABRIGHT, K_OK, K_BACK, K_FAVORITE, K_RENAME, K_ESCAPE, K_CHAR };
enum Level { L_CHAPTERS, L_MISSIONS, L_CONFIRM, L_MOMENTS, L_PARTS, L_FAVS, L_NAME, L_CLASH, L_SETTINGS, L_ABOUT };
constexpr int kPage = 8, kSubPage = 7;  // the rows that fit, without and with a heading
struct Press { Key key; bool held; char c = 0; };
static std::vector<Row> g_all, g_rows;  // every mission on offer, and those of the open tab and chapter
static std::vector<int> g_chapters;     // the chapters of the open tab
static Tab g_tab = T_STORY;
static Level g_level = L_CHAPTERS;
static int g_chapterSel, g_sel, g_top, g_setSel, g_aboutSel, g_startSel;
constexpr int kAboutRows = 3;
static bool g_padUsed;  // the last button was on the controller: the hints show its buttons
static bool g_open;
static std::map<std::string, Vec> g_starts;
static bool g_useJump;  // the method chosen on the confirm page: false: quick
static std::vector<Press> g_keys;  // script thread only: ViceHook calls the handler there
static Key g_heldKey = K_NONE;     // the list key that is down, with its first press and its next repeat
static ULONGLONG g_heldSince, g_repeatAt;

static bool isListKey(Key k) { return k == K_UP || k == K_DOWN || k == K_PAGEUP || k == K_PAGEDOWN; }
static void keyDown(Key k) {
    if (k == K_NONE || (k != K_TOGGLE && !g_open)) return;
    g_keys.push_back({k, false});
    if (!isListKey(k)) return;
    g_heldKey = k;
    g_heldSince = GetTickCount64();
    g_repeatAt = g_heldSince + 350;
}
static void keyUp(Key k) {
    if (k == g_heldKey) g_heldKey = K_NONE;
}

// The character of a key, with the keyboard layout of the player. ViceHook keeps the keys from the game, and also from
// GetAsyncKeyState, so the state of Shift and AltGr comes from the handler.
static BYTE g_down[256];
static char charOf(DWORD key, BYTE scan) {
    wchar_t w[8];
    const int n = ToUnicode(key, scan, g_down, w, 8, 4);  // 4: leave the dead keys alone
    return n == 1 && w[0] < 128 && nameChar(static_cast<char>(w[0])) ? static_cast<char>(w[0]) : 0;
}

static void keyHandler(DWORD key, WORD, BYTE scan, BOOL, BOOL, BOOL wasDown, BOOL isUp) {
    if (key < 256) g_down[key] = isUp ? 0 : 0x80;
    if (!isUp) g_padUsed = false;
    if (g_open && g_level == L_NAME && key != VK_F5) {
        if (isUp || wasDown) return;
        if (key == VK_RETURN) g_keys.push_back({K_OK, false});
        else if (key == VK_BACK) g_keys.push_back({K_BACK, false});
        else if (key == VK_ESCAPE) g_keys.push_back({K_ESCAPE, false});
        else if (const char c = charOf(key, scan)) g_keys.push_back({K_CHAR, false, c});
        return;
    }
    Key k = key == VK_F5 ? K_TOGGLE : key == VK_UP ? K_UP : key == VK_DOWN ? K_DOWN : key == VK_PRIOR ? K_PAGEUP
          : key == VK_NEXT ? K_PAGEDOWN : key == VK_LEFT ? K_LEFT : key == VK_RIGHT ? K_RIGHT : key == VK_RETURN ? K_OK
          : key == VK_BACK || key == VK_ESCAPE ? K_BACK : key == 'F' ? K_FAVORITE : key == 'R' ? K_RENAME
          : key == 'Q' ? K_TABLEFT : key == 'E' ? K_TABRIGHT : K_NONE;
    if (isUp) keyUp(k);
    else if (!wasDown) keyDown(k);
}
static unsigned g_padBits = 0x0140;  // "pad=LB+LS" in MissionReplay.ini. RB + View, the first one, also opened the map
static std::string g_padText = "LB + LS";
static void loadPad() {
    char b[64] = {};
    GetPrivateProfileStringA("MissionReplay", "pad", "LB+LS", b, sizeof(b), (g_dir / L"MissionReplay.ini").string().c_str());
    g_padBits = padOf(b), g_padText = padName(g_padBits);  // "none": no buttons
    logf("controller: %s", g_padBits ? g_padText.c_str() : "no buttons");
}
static void readPad() {  // these buttons together open and close; d-pad, A, B, LB and RB work in the open menu
    static const struct { unsigned bit; Key key; } map[] = {{0x0001, K_UP}, {0x0002, K_DOWN}, {0x0004, K_LEFT},
                                                            {0x0008, K_RIGHT}, {0x1000, K_OK}, {0x2000, K_BACK}};
    static const struct { unsigned bit; Key key; } tabs[] = {{0x0100, K_TABLEFT}, {0x0200, K_TABRIGHT}};
    static unsigned prev = 0;
    static unsigned alone = 0;  // LB or RB is down, and no other button was pressed with it
    VhPad p{};
    if (!vhPad || !vhPad(&p)) return;
    const unsigned cur = p.buttons, down = cur & ~prev, up = prev & ~cur;
    prev = cur;
    if (down) g_padUsed = true;
    // LB and RB are also in LB + LS (this menu) and RB + D-pad right (ViceMenu). So they count when they go up, and only
    // alone. The d-pad does nothing while one of them is down. These rules are the same in all our mods.
    for (const auto& m : tabs) {
        if (down & m.bit) alone |= m.bit;
        if (cur & ~m.bit) alone &= ~m.bit;
    }
    if (g_padBits && (cur & g_padBits) == g_padBits && (down & g_padBits)) alone = 0, keyDown(K_TOGGLE);
    for (const auto& m : tabs)
        if (up & alone & m.bit) {
            alone &= ~m.bit;
            if (g_level != L_NAME) keyDown(m.key);
        }
    for (const auto& m : map) {
        const bool shut = (m.bit & 0x000F) && (cur & 0x0300);
        if ((down & m.bit) && !shut) keyDown(g_level == L_NAME && m.key == K_BACK ? K_ESCAPE : m.key);
        if ((up & m.bit) || shut) keyUp(m.key);
    }
}
static void repeatKey() {
    ULONGLONG now = GetTickCount64();
    if (!g_open) g_heldKey = K_NONE;
    if (g_heldKey == K_NONE || now < g_repeatAt) return;
    g_keys.push_back({g_heldKey, true});
    g_repeatAt = now + repeatDelay(now - g_heldSince);
}

// The favorites of missions that are finished in this save.
struct FavRow { Row row; uint32_t stage; std::string label; };
static std::vector<FavRow> g_favRows;
static int g_favSel, g_favTop;
static bool g_favAsk;  // the Favorites tab asks if the selected one must go
static bool g_fromFavs;  // the confirm page goes back to the favorites
static const Stages* stagesWith(const std::string& id, uint32_t stage) {
    for (const Stages& s : g_stages)
        if (s.mission == idHash(partsId(id)) && stageIndex(s, stage) >= 0) return &s;
    return nullptr;
}
static void buildFavorites() {
    g_favRows.clear();
    g_favAsk = false;
    for (const Favorite& f : g_favorites)
        for (const Row& r : g_all) {
            if (r.id != f.id || r.tab == T_MISSED) continue;
            const Stages* s = f.stage ? stagesWith(f.id, f.stage) : nullptr;
            if (f.stage && !s) break;
            g_favRows.push_back({r, f.stage, clip(r.title + (s ? ": " + stageLabel(*s, stageIndex(*s, f.stage)) : ""), 46)});
            break;
        }
    g_favSel = std::min(g_favSel, std::max(0, static_cast<int>(g_favRows.size()) - 1));
    g_favTop = scrollTop(std::min(g_favTop, g_favSel), g_favSel, kPage);
}

static void showChapters(int tab) {
    g_tab = static_cast<Tab>((tab + T_COUNT) % T_COUNT);
    g_fromFavs = false;
    if (g_tab == T_FAVS) return buildFavorites(), void(g_level = L_FAVS);
    if (g_tab == T_SETTINGS) return void((g_level = L_SETTINGS, g_setSel = 0));
    if (g_tab == T_ABOUT) return void((g_level = L_ABOUT, g_aboutSel = 0));
    g_level = L_CHAPTERS;
    g_chapters.clear();
    for (const Row& r : g_all)  // sorted by chapter
        if (r.tab == g_tab && (g_chapters.empty() || g_chapters.back() != r.chapter)) g_chapters.push_back(r.chapter);
    g_chapterSel = 0;
}
static int countRows(int chapter) {
    return static_cast<int>(std::count_if(g_all.begin(), g_all.end(),
                                          [&](const Row& r) { return r.tab == g_tab && r.chapter == chapter; }));
}
static void showMissions() {
    g_rows.clear();
    for (const Row& r : g_all)
        if (r.tab == g_tab && r.chapter == g_chapters[g_chapterSel]) g_rows.push_back(r);
    g_sel = g_top = 0;
    g_level = L_MISSIONS;
}

// The Story Recap text and picture of the selected mission, from details.txt and tiles\\<id>.png.
static std::map<std::string, std::string> g_details;
static std::map<std::string, int> g_tiles;  // mission id -> texture, loaded when first shown; -1: no picture
static void loadDetails() {
    g_details.clear();
    if (FILE* f = _wfopen((gameDir() / L"details.txt").c_str(), L"r")) {
        static char line[4096];
        std::string id, text;
        while (fgets(line, sizeof(line), f))
            if (parseDetail(line, id, text)) g_details[id] = text;
        fclose(f);
    }
}
static int tileOf(const std::string& id) {
    auto t = g_tiles.find(id);
    if (t != g_tiles.end()) return t->second;
    fs::path file = gameDir() / L"tiles" / (id + ".png");
    std::error_code e;
    return g_tiles[id] = !id.empty() && fs::exists(file, e) ? vhTexture(file.u8string().c_str()) : -1;
}

static void loadRules() {
    g_rules.clear();
    if (FILE* f = _wfopen((gameDir() / L"rules.txt").c_str(), L"r")) {
        char line[256];
        std::string id;
        Rule rule;
        while (fgets(line, sizeof(line), f))
            if (parseRule(line, id, rule)) g_rules[id] = rule;
        fclose(f);
    }
}

// "Update scene names", see updateNames.
enum Update { U_NONE, U_BUSY, U_CAME, U_FAILED };
static std::atomic<int> g_update{U_NONE};
static std::string g_updateText;                // of the thread while U_BUSY
static std::string g_updateRow, g_updateSay;    // the result, in the menu

// In a running replay, F5 shows the parts of the mission, never the list of missions.
static void openMoments() {
    if (g_stages.empty()) return sayWarn("stages.txt is missing: see the README");
    if (!findMission()) return say(g_want || GetTickCount64() - g_missionAt < 15000 ? "the part is still loading. Try again in a moment" : "the parts of this mission are not known");
    g_level = L_MOMENTS;
    g_sel = std::max(0, stageIndex(g_moments, g_stageNow));
    g_top = scrollTop(0, g_sel, kSubPage);
    g_open = true;
}

// Reads the lists, and asks the game which missions are finished.
static void refreshLists() {
    std::map<std::string, Vec> starts;
    if (FILE* f = _wfopen((gameDir() / L"starts.txt").c_str(), L"r")) {
        char line[128];
        std::string id;
        Vec v;
        while (fgets(line, sizeof(line), f))
            if (parseStart(line, id, v)) starts[id] = v;
        fclose(f);
    }
    g_starts = starts;
    if (g_phase == IDLE) learnMissions();
    g_all = buildRows(starts, everDone);
    loadRules();
    loadStages();
    loadDetails();
    std::string ids;
    for (const Row& r : g_all)
        if (r.tab != T_MISSED) ids += " " + r.id;
    logf("menu: %zu missions, %zu start places:%s", g_all.size(), starts.size(), ids.c_str());
}
static void openMenu() {
    if (g_phase == REPLAY && g_playing && !g_finished) return openMoments();
    std::error_code survey;
    if (fs::exists(g_dir / L"survey.on", survey)) return startSurvey();
    if (g_update == U_NONE) g_updateRow.clear();
    refreshLists();
    if (std::error_code none; g_starts.empty() || g_rules.empty() || !fs::exists(gameDir() / L"flow.txt", none))
        sayWarn("The mission data is missing. Close the game and run \"Get lists.cmd\" in the folder mods\\MissionReplay");
    showChapters(T_STORY);  // not the last tab: that looked as if missions were gone
    g_open = true;
}

// The method that the confirm page shows first.
// Story missions use the jump: their places can be closed later in the story.
static bool defaultJump(const Row& row) { return row.tab == T_STORY || !canQuick(row) || needsJump(row.id) || sharedPlace(row.id, g_starts); }

// The rows of the start page. Start is always the first one.
enum StartRow { S_START, S_METHOD, S_PART, S_FAVORITE };

// The parts of the selected mission, when its script is known. The first row is the beginning. A missed mission was not
// played yet, so its parts stay hidden.
static Stages g_parts;
static int g_partSel, g_partTop;
static std::vector<StartRow> startRows() {
    std::vector<StartRow> rows{S_START, S_METHOD};
    if (g_parts.script) rows.push_back(S_PART);
    if (g_rows[g_sel].tab != T_MISSED) rows.push_back(S_FAVORITE);
    return rows;
}
static void openStart() { g_level = L_CONFIRM, g_startSel = 0; }
static void showParts() {
    const Row& row = g_rows[g_sel];
    g_parts = {};
    g_partSel = g_partTop = 0;
    for (const Stages& s : g_stages)
        if (row.tab != T_MISSED && !row.id.empty() && s.mission == idHash(partsId(row.id)) && s.list.size() > g_parts.list.size()) g_parts = s;
    g_useJump = defaultJump(row);
    if (g_parts.script) g_level = L_PARTS;
    else openStart();
}

// The confirm page of a favorite, without the lists before it.
static void openFavorite(const FavRow& f) {
    const uint32_t stage = f.stage;
    g_rows = {f.row};
    g_sel = g_top = 0;
    showParts();
    if (stage) {
        if (const Stages* s = stageIndex(g_parts, stage) >= 0 ? &g_parts : stagesWith(g_rows[0].id, stage); s && s != &g_parts) g_parts = *s;
        g_partSel = stageIndex(g_parts, stage) + 1;
        g_partTop = scrollTop(0, g_partSel, kSubPage);
    }
    g_fromFavs = true;
    openStart();
}

// Typing a name for a part.
static struct { uint32_t script, stage; std::string text; Level back; } g_edit;
static void startName(const Stages& s, int i, Level back) {
    const bool own = std::any_of(g_names.begin(), g_names.end(), [&](const SceneName& n) { return n.script == s.script && n.stage == s.list[i].hash; });
    g_edit = {s.script, s.list[i].hash, own ? s.list[i].name : "", back};
    g_level = L_NAME;
}
// After a change of names: the lists again, and the parts on the screen.
static void reloadNames() {
    loadStages();
    for (Stages* s : {&g_parts, &g_moments})
        if (const Stages* now = scriptOf(s->script); s->script && now) *s = *now;
}
static void saveName() {
    const std::string name = cleanName(g_edit.text);
    g_names.erase(std::remove_if(g_names.begin(), g_names.end(), [](const SceneName& n) { return n.script == g_edit.script && n.stage == g_edit.stage; }), g_names.end());
    if (!name.empty()) g_names.push_back({g_edit.script, g_edit.stage, false, name});
    saveNames();
    reloadNames();
    g_level = g_edit.back;
}

// Opens the form on GitHub with the names that were not sent yet. The player reads it there and sends it, or not. The mod
// itself sends nothing.
static const char* const kRepo = "https://github.com/bwcon/vice-mission-replay";
static void openBrowser([[maybe_unused]] const std::string& url) {
#ifndef MR_NOBROWSER
    std::thread([w = std::wstring(url.begin(), url.end())] { ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }).detach();
#endif
}
static size_t unsentNames() { return static_cast<size_t>(std::count_if(g_names.begin(), g_names.end(), [](const SceneName& n) { return !n.sent; })); }
static void sendNames() {
    if (g_names.empty()) return say("you have no scene names yet. Choose a part in the list and press R");
    if (!unsentNames())
        for (SceneName& n : g_names) n.sent = false;  // once more, for a player who closed the form
    std::vector<Submission> all;
    std::vector<size_t> from, used;
    for (size_t i = 0; i < g_names.size(); i++)
        if (const Stages* s = g_names[i].sent ? nullptr : scriptOf(g_names[i].script))
            if (const int k = stageIndex(*s, g_names[i].stage); k >= 0) all.push_back(submissionOf(*s, k, g_names[i].name)), from.push_back(i);
    const std::string url = submissionUrl(kRepo, kVersion, all, used);
    if (url.empty()) return sayWarn("these names do not fit the parts list of this version");
    for (size_t i : used) g_names[from[i]].sent = true;
    saveNames();
    std::ofstream(g_dir / L"send-names.url", std::ios::trunc) << "[InternetShortcut]\nURL=" << url << '\n';  // if the browser does not open
    openBrowser(url);
    logf("form opened with %zu names, %zu left", used.size(), unsentNames());
    say("your browser has a form with " + std::to_string(used.size()) + (used.size() == 1 ? " name" : " names") + ". Read it and press Create" +
        (unsentNames() ? ". Then send again for the other " + std::to_string(unsentNames()) : ""));
}

// "Update scene names": gets the good names from all players. A thread reads the file, so the game never waits for it, and the
// script thread takes the text. The names that the player typed are in another file, and they win. If the new list has
// other names for the same parts, the player chooses first.
enum Take { TAKE_KEEP, TAKE_ALL, TAKE_UNNAMED, TAKES };
static std::vector<SceneName> g_fresh;     // the new list, while the player chooses
static std::vector<NameClash> g_clashes;
static int g_clashSel, g_clashTop;
constexpr int kClashRows = 7;      // the names that fit on the page
static bool readShared() {
#ifdef MR_NOBROWSER  // the test has no internet: a file in place of it
    std::ifstream f(g_dir / L"test-online.txt", std::ios::binary);
    g_updateText.assign(std::istreambuf_iterator<char>(f), {});
    return f.is_open();
#else
    return readWeb(kNamesHost, kNamesPath, kNamesBytes, g_updateText);
#endif
}
static DWORD WINAPI updateThread(void* self) {
    g_update = readShared() ? U_CAME : U_FAILED;
    FreeLibraryAndExitThread(static_cast<HMODULE>(self), 0);
}
static void updateNames() {
    if (g_update != U_NONE) return;
    HMODULE self = nullptr;  // the plugin cannot unload while the thread runs
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&updateThread), &self)) return;
    g_update = U_BUSY;
    g_updateRow = "looking...", g_updateSay = "Looking for new scene names";
    if (const HANDLE t = CreateThread(nullptr, 0, updateThread, self, 0, nullptr)) CloseHandle(t);
    else FreeLibrary(self), g_update = U_FAILED;
}
static bool writeShared(const std::vector<SceneName>& names) {  // first a new file, then its name: an error never leaves half a list
    std::error_code e;
    fs::create_directories(gameDir(), e);
    const fs::path fresh = gameDir() / L"shared-names.new";
    std::ofstream f(fresh, std::ios::binary | std::ios::trunc);
    f << sharedText(names);
    f.close();
    return f && MoveFileExW(fresh.c_str(), sharedFile().c_str(), MOVEFILE_REPLACE_EXISTING);
}
static void updateFailed() {
    g_updateRow = "did not work", g_updateSay = "The list of scene names did not come. The names that you have stay";
}
// TAKE_KEEP: the whole list, but the player's own names stay on top. TAKE_ALL: the own names with another shared name go to
// names-old.txt. TAKE_UNNAMED: only names for parts that show "Part 7" now, so no name on the screen changes.
static void takeNames(Take how) {
    loadStages();
    const std::vector<Stages> before = g_stages;
    std::vector<SceneName> list = g_fresh;
    if (how == TAKE_UNNAMED) {
        std::ifstream in(sharedFile(), std::ios::binary);
        list = parseSharedNames({std::istreambuf_iterator<char>(in), {}});
        for (const SceneName& n : g_fresh)
            if (const Stages* s = scriptOf(n.script))
                if (const int i = stageIndex(*s, n.stage); i >= 0 && s->list[i].name.empty()) list.push_back(n);
    }
    if (!list.empty() && !writeShared(list)) return updateFailed();
    if (how == TAKE_ALL && !g_clashes.empty()) {
        std::ofstream old(g_dir / L"names-old.txt", std::ios::app);
        for (const NameClash& c : g_clashes) old << sharedText({c.own});
        old.close();
        if (!old) return updateFailed();
        g_names.erase(std::remove_if(g_names.begin(), g_names.end(), [](const SceneName& n) {
            return std::any_of(g_clashes.begin(), g_clashes.end(), [&](const NameClash& c) { return c.own.script == n.script && c.own.stage == n.stage; });
        }), g_names.end());
        saveNames();
    }
    reloadNames();
    size_t changed = 0;
    for (size_t i = 0; i < g_stages.size() && i < before.size(); i++)
        for (size_t k = 0; k < g_stages[i].list.size() && k < before[i].list.size(); k++) changed += g_stages[i].list[k].name != before[i].list[k].name;
    g_updateRow = changed ? std::to_string(changed) + " new" : "up to date";
    g_updateSay = changed ? std::to_string(changed) + (changed == 1 ? " new scene name" : " new scene names") : "The scene names are up to date";
    logf("scene names: choice %d, %zu in the list, %zu new, %zu own names are different", how, g_fresh.size(), changed, g_clashes.size());
}
// The Settings tab: replay text, send names if there are some, update names.
static int settingRows() { return 3 + !g_names.empty(); }  // place, transparency, (send,) update
static int updateRow() { return settingRows() - 1; }
static void showUpdateRow() { showChapters(T_SETTINGS), g_setSel = updateRow(); }
static void chooseNames(Take how) {  // from the page
    takeNames(how);
    say(g_updateSay);
    showUpdateRow();
}
// Each frame. True: there is a result in g_updateSay.
static bool tickUpdate() {
    const int state = g_update;
    if (state != U_CAME && state != U_FAILED) return false;
    loadStages();
    g_fresh = state == U_CAME ? parseSharedNames(g_updateText) : std::vector<SceneName>{};
    g_clashes = clashesOf(g_names, g_fresh, g_builtin);
    g_clashes.erase(std::remove_if(g_clashes.begin(), g_clashes.end(), [](const NameClash& c) {  // only parts that this version has
        const Stages* s = scriptOf(c.own.script);
        return !s || stageIndex(*s, c.own.stage) < 0;
    }), g_clashes.end());
    g_update = U_NONE;
    if (g_fresh.empty()) {
        updateFailed();
        logf("scene names: %s, %zu bytes", state == U_CAME ? "not a good list" : "no connection", g_updateText.size());
    } else if (!g_clashes.empty() && g_open && g_level == L_SETTINGS) {
        g_updateRow.clear();
        g_clashSel = g_clashTop = 0;
        g_level = L_CLASH;
        return false;
    } else {  // nothing to choose, or the player is on another page: the own names stay
        takeNames(TAKE_KEEP);
        if (!g_clashes.empty()) g_updateSay += ". Your own names stay. To change that, update in the F5 menu";
    }
    if (g_open) say(g_updateSay);
    if (g_open && g_level == L_FAVS && !g_favAsk) buildFavorites();
    return true;
}

static int g_corner, g_clear;
static void loadCorner() {
    wchar_t w[32];
    GetPrivateProfileStringW(L"MissionReplay", L"corner", L"top right", w, 32, iniPath().c_str());
    std::string name;
    for (const wchar_t* c = w; *c; c++) name += static_cast<char>(*c);
    g_corner = cornerOf(name);
    g_clear = clearOf(GetPrivateProfileIntW(L"MissionReplay", L"transparency", 75, iniPath().c_str()));
}
static void setClear(int clear) {
    g_clear = std::clamp(clear, 0, kClears - 1);
    WritePrivateProfileStringW(L"MissionReplay", L"transparency", std::to_wstring(g_clear * 25).c_str(), iniPath().c_str());
}
static void setCorner(int corner) {
    g_corner = std::min<int>(CORNERS - 1, std::max(0, corner));
    const std::string name = kCornerNames[g_corner];
    WritePrivateProfileStringW(L"MissionReplay", L"corner", std::wstring(name.begin(), name.end()).c_str(), iniPath().c_str());
}

static void menuKey(const Press& press) {
    const Key k = press.key;
    if (k == K_TOGGLE) {
        if (g_open) g_open = false;
        else if (g_phase == JUMPING && !g_warned) say("a jump is running. Wait for it");
        else if (g_phase != LANDING && g_phase != SURVEY) openMenu();
        return;
    }
    if (!g_open) return;
    if (k == K_TABLEFT || k == K_TABRIGHT) {
        if (g_level != L_MOMENTS && g_level != L_NAME) showChapters(g_tab + (k == K_TABRIGHT ? 1 : -1));
        return;
    }
    const int page = g_level == L_CHAPTERS || g_level == L_FAVS ? kPage : kSubPage;
    const int step = k == K_UP ? -1 : k == K_DOWN ? 1 : k == K_PAGEUP ? -page : k == K_PAGEDOWN ? page : 0;
    if (g_level == L_CHAPTERS) {
        if (k == K_BACK) g_open = false;
        else if (k == K_OK && !g_chapters.empty()) showMissions();
        else if (step) g_chapterSel = moveSel(g_chapterSel, step, static_cast<int>(g_chapters.size()), !press.held);
    } else if (g_level == L_SETTINGS) {
        g_setSel = std::min(g_setSel, updateRow());  // the last own name can go while the page is open
        if (k == K_BACK) g_open = false;
        else if (!g_setSel && (k == K_OK || k == K_RIGHT)) setCorner((g_corner + 1) % CORNERS);
        else if (!g_setSel && k == K_LEFT) setCorner((g_corner + CORNERS - 1) % CORNERS);
        else if (g_setSel == 1 && k == K_OK) setClear((g_clear + 1) % kClears);
        else if (g_setSel == 1 && (k == K_LEFT || k == K_RIGHT)) setClear(g_clear + (k == K_RIGHT ? 1 : -1));
        else if (k == K_OK && g_setSel == updateRow()) updateNames();
        else if (k == K_OK) sendNames();
        else if (step) g_setSel = moveSel(g_setSel, step, settingRows(), !press.held);
    } else if (g_level == L_ABOUT) {
        if (k == K_BACK) g_open = false;
        else if (k == K_OK && g_aboutSel == 1) openBrowser(kRepo), say("your browser has the page of this mod");
        else if (step) g_aboutSel = moveSel(g_aboutSel, step, kAboutRows, !press.held);
    } else if (g_level == L_FAVS) {
        const int count = static_cast<int>(g_favRows.size());
        if (g_favAsk) {  // only OK removes it, any other key keeps it
            if (press.held) return;
            g_favAsk = false;
            if (k == K_OK) toggleFavorite(g_favRows[g_favSel].row.id, g_favRows[g_favSel].stage), buildFavorites();
        } else if (k == K_BACK) g_open = false;
        else if (k == K_OK && count) openFavorite(g_favRows[g_favSel]);
        else if ((k == K_FAVORITE || k == K_LEFT || k == K_RIGHT) && count) g_favAsk = true;
        else if (step) {
            g_favSel = moveSel(g_favSel, step, count, !press.held);
            g_favTop = scrollTop(g_favTop, g_favSel, kPage);
        }
    } else if (g_level == L_CLASH) {
        const int count = static_cast<int>(g_clashes.size());
        if (press.held && !step) return;
        if (k == K_BACK) showUpdateRow(), g_updateRow = "not changed";
        else if (k == K_OK) chooseNames(static_cast<Take>(g_clashSel));
        else if (k == K_RIGHT && g_clashTop + kClashRows < count) g_clashTop += kClashRows;
        else if (k == K_LEFT) g_clashTop = std::max(0, g_clashTop - kClashRows);
        else if (step) g_clashSel = moveSel(g_clashSel, step, TAKES, !press.held);
    } else if (g_level == L_NAME) {
        if (k == K_CHAR && g_edit.text.size() < kNameMax) g_edit.text += press.c;
        else if (k == K_BACK && !g_edit.text.empty()) g_edit.text.pop_back();
        else if (k == K_ESCAPE) g_level = g_edit.back;
        else if (k == K_OK) saveName();
    } else if (g_level == L_MISSIONS) {
        if (k == K_BACK) g_level = L_CHAPTERS;
        else if (k == K_OK) showParts();
        else if (step) {
            g_sel = moveSel(g_sel, step, static_cast<int>(g_rows.size()), !press.held);
            g_top = scrollTop(g_top, g_sel, kSubPage);
        }
    } else if (g_level == L_MOMENTS) {
        if (k == K_BACK) g_open = false;
        else if (step) {
            g_sel = moveSel(g_sel, step, static_cast<int>(g_moments.list.size()), !press.held);
            g_top = scrollTop(g_top, g_sel, kSubPage);
        } else if (k == K_OK) {
            g_open = false;
            const uint32_t want = g_moments.list[g_sel].hash;
            g_want = want;
            g_wantAt = 0;
            g_wantTries = 0;
            say("going to " + stageLabel(g_moments, g_sel));
        } else if (k == K_FAVORITE || k == K_LEFT || k == K_RIGHT) {
            toggleFavorite(g_now.id, g_moments.list[g_sel].hash);
        } else if (k == K_RENAME) {
            startName(g_moments, g_sel, L_MOMENTS);
        }
    } else if (g_level == L_PARTS) {
        if (k == K_BACK) g_level = L_MISSIONS;
        else if (k == K_OK) openStart();
        else if (k == K_FAVORITE || k == K_LEFT || k == K_RIGHT) toggleFavorite(g_rows[g_sel].id, g_partSel ? g_parts.list[g_partSel - 1].hash : 0);
        else if (k == K_RENAME && g_partSel) startName(g_parts, g_partSel - 1, L_PARTS);
        else if (step) {
            g_partSel = moveSel(g_partSel, step, static_cast<int>(g_parts.list.size()) + 1, !press.held);
            g_partTop = scrollTop(g_partTop, g_partSel, kSubPage);
        }
    } else if (k == K_BACK) {
        if (g_fromFavs) showChapters(T_FAVS);
        else g_level = g_parts.script ? L_PARTS : L_MISSIONS;
    } else if (step) {
        g_startSel = moveSel(g_startSel, step, static_cast<int>(startRows().size()), !press.held);
    } else if (const StartRow on = startRows()[g_startSel]; k == K_FAVORITE ? g_rows[g_sel].tab != T_MISSED : on == S_FAVORITE && (k == K_LEFT || k == K_RIGHT || k == K_OK)) {
        if (!press.held) toggleFavorite(g_rows[g_sel].id, g_partSel ? g_parts.list[g_partSel - 1].hash : 0);
    } else if (k == K_LEFT || k == K_RIGHT || (k == K_OK && on == S_METHOD)) {
        if (canQuick(g_rows[g_sel]) && !press.held) g_useJump = !g_useJump;
    } else if (k == K_OK && on == S_PART) {
        g_level = L_PARTS;
    } else if (k == K_OK) {
        g_open = false;
        g_startStage = g_partSel ? g_parts.list[g_partSel - 1].hash : 0;
        g_startName = g_partSel ? stageLabel(g_parts, g_partSel - 1) : "";
        startReplay(g_rows[g_sel], !g_useJump);
    }
}

static std::string startText() {
    Vec p;
    if (!g_now.hasStart || g_playing || g_finished || !playerAt(p)) return "";
    char text[64];
    snprintf(text, sizeof(text), "start: %.0f m%s", std::hypot(p.x - g_now.start.x, p.y - g_now.start.y), g_needPartner ? (g_inviting ? ", partner is coming..." : ", invite your partner") : !g_ready ? ", not ready yet" : "");
    return text;
}

#include "menu_draw.inc"

// A dot at the mission start, because the map can have no marker for it.
static void drawDot(Vec at, uint32_t color) {
    at.z += 1.0f;
    uint64_t sx = 0, sy = 0;
    if (!askBool(0x3374F13934AF2850ull, Args{}.vec(at).cell(reinterpret_cast<uint64_t>(&sx)).cell(reinterpret_cast<uint64_t>(&sy)))) return;
    float x = 0, y = 0;  // GET_SCREEN_COORD_FROM_WORLD_COORD: 0..1
    memcpy(&x, &sx, 4), memcpy(&y, &sy, 4);
    if (x > 0 && x < 1 && y > 0 && y < 1) vhText("\xE2\x97\x8F", x, y - 0.012f, 0.024f, color, 1);
}
static void drawStart() {
    Vec p;
    if (!playerAt(p) || g_finished) return;
    if (g_now.hasStart && !g_playing) drawDot(g_now.start, g_ready ? 0xFF3C96E0 : 0xC8C8D2A0);
    if (!g_quick && g_carTries && !g_carDriven && entityThere(g_carNow) && std::hypot(p.x - g_carAt.x, p.y - g_carAt.y) < 200) drawDot(g_carAt, 0x3C96FFE0);
}

static void draw() {
    g_view.measure();
    moveCorner(), g_frameTop = false;
    const bool example = g_open && g_phase != REPLAY && g_level == L_SETTINGS && g_setSel < 2;  // the settings of the frame show it
    if (g_phase == REPLAY) drawStatus(false), drawStart();
    if (g_open) drawMenu();
    if (example) drawStatus(true);
    else if (g_phase != REPLAY) keepTop(0), g_statusEnd = 0;
    drawMessages();
    if (g_leaked && g_phase == IDLE) drawBanner("This story is from a replay", "Do not save. Load your manual save.", WARN);
    // A player quit the game before the new autosave was there, so this stays until the confirmation.
    else if (g_phase == SAVING) drawBanner("Restoring the autosave", "Please do not quit the game yet.", WARN);
    else if (g_repairedAt && GetTickCount64() - g_repairedAt < 20000) drawBanner("Save repaired", "The mission is marked as complete again.", GOOD);
    if (g_phase == SURVEY) drawBanner("Survey", std::to_string(std::min(g_at + 1, g_survey.size())) + " of " + std::to_string(g_survey.size()), INFO);
}

#include "vise_page.inc"

static void scriptMain() {
    vhKeyReg(keyHandler);
    loadPad();
    loadUi();
    loadPlaces();
    sayGood("Mission & Moments Replay on: F5" + (g_padBits ? " or " + g_padText : ""), 10000);
    logf("loaded, version %s", kVersion);
    g_firstThread = scriptThread();
    loadPending();
    loadPlayerLists();
    loadRules();
    loadCorner();
    loadCarSetting();
    for (;;) {
        vhWait(0);
        visePage();
        if (tickUpdate()) vmSay(g_updateSay);
        readPad();
        repeatKey();
        std::vector<Press> keys;
        keys.swap(g_keys);
        for (const Press& k : keys) menuKey(k);
        static ULONGLONG shut = 0;  // and 300 ms longer, so that the Esc or B that closes the menu does nothing in the game
        if (g_open) shut = GetTickCount64() + 300;
        if (GetTickCount64() < shut) {
            vhBlock(7);  // keyboard, the pad's d-pad, A and B, and the mouse buttons
            // And what LB and RB do in the game. DISABLE_CONTROL_ACTION for group 0 alone did not stop the cover.
            uint64_t r[2];
            for (const char* c : {"INPUT_FRONTEND_LB", "INPUT_FRONTEND_RB"}) callNative(0x11D6124E121B891Aull, Args{}.cell(0).cell(joaat(c)), r);  // SET_INPUT_EXCLUSIVE
            for (const char* c : {"INPUT_OPEN_WHEEL_MENU", "INPUT_COVER", "INPUT_COVER_TRANSITION", "INPUT_VEH_HANDBRAKE", "INPUT_VEH_HANDBRAKE_ALT"})
                for (int group : {0, 1, 2}) callNative(0xF863094301664992ull, Args{}.cell(group).cell(joaat(c)).cell(1), r);
        }
        if (g_phase == JUMPING) tickJump();
        else if (g_phase == LANDING) tickLanding();
        else if (g_phase == REPLAY) tickReplay();
        else if (g_phase == SAVING) tickSaving();
        else if (g_phase == SURVEY) tickSurvey();
        else tickPending(), tickOpen();
        draw();
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_vh = GetModuleHandleW(L"ViceHook.dll");
        if (!g_vh) return TRUE;
        bool ok = bind(vhRegister, "scriptRegister") & bind(vhUnregister, "scriptUnregister") & bind(vhWait, "scriptWait") &
                  bind(vhInit, "nativeInit") & bind(vhPush, "nativePush64") & bind(vhCall, "nativeCall") &
                  bind(vhKeyReg, "keyboardHandlerRegister") & bind(vhKeyUnreg, "keyboardHandlerUnregister") &
                  bind(vhBlock, "blockGameInput") & bind(vhRect, "drawRect") &
                  bind(vhText, "drawText") & bind(vhTexture, "createTexture") & bind(vhImage, "drawImage") &
                  bind(vhFlowRun, "flowRun");
        bind(vhPad, "getPadState");
        bind(vhWidth, "getTextWidth"), bind(vhTextFont, "drawTextFont"), bind(vhFont, "createFont"), bind(vhWidthFont, "getTextWidthFont");
        bind(vhGameBase, "getGameBase");
        wchar_t path[MAX_PATH];
        GetModuleFileNameW(g_vh, path, MAX_PATH);  // the plugin itself runs from a copy in %TEMP%
        g_dir = fs::path(path).parent_path() / L"MissionReplay";
        CreateDirectoryW(g_dir.c_str(), nullptr);
        if (!ok) {
            logf("ViceHook 0.6.0 or later is needed");
            return TRUE;
        }
        loadOpen();
        vhRegister(module, scriptMain);
    } else if (reason == DLL_PROCESS_DETACH && vhUnregister) {
        if (vhKeyUnreg) vhKeyUnreg(keyHandler);
        vhUnregister(module);
    }
    return TRUE;
}
#endif
