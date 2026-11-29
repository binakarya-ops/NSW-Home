// See padcfg.h.
#include "padcfg.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

namespace padcfg {

namespace {

// ---- files ------------------------------------------------------------------

bool ReadText(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
    out.clear();
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    const bool ok = !ferror(f);
    fclose(f);
    return ok;
}

// The first write keeps the file as the emulator left it; the new text goes
// to a temporary file that then replaces the original in one step.
bool WriteText(const std::wstring& path, const std::string& text) {
    const std::wstring backup = path + L".dockside-backup", tmp = path + L".dockside-tmp";
    const bool copied = CopyFileW(path.c_str(), backup.c_str(), TRUE) != 0; // fails when it exists already: that is the point
#ifdef _WIN32
    // (A copy takes the original's attributes there: this one is not left read-only.)
    const DWORD attrs = copied ? GetFileAttributesW(backup.c_str()) : INVALID_FILE_ATTRIBUTES;
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY))
        SetFileAttributesW(backup.c_str(), attrs & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
#else
    (void)copied;
#endif
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") || !f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fclose(f) == 0 && ok;
    ok = ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    // The file could not be replaced (read-only, in use): nothing of ours stays beside it.
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}

// ---- who goes where ---------------------------------------------------------

struct Entry {
    int slot = 0; // player number now, 1..8
    Want::What what = Want::What::Unknown;
    uint8_t guid[16] = {};
    bool sdl3 = false;
    int index = 0;
};

int Hex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

// 32 hex digits -> 16 bytes.
bool HexBytes(const std::string& hex, uint8_t out[16]) {
    if (hex.size() != 32) return false;
    for (int i = 0; i < 16; i++) {
        const int a = Hex(hex[i * 2]), b = Hex(hex[i * 2 + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = static_cast<uint8_t>(a * 16 + b);
    }
    return true;
}

// The drivers SDL uses for Xbox-type pads on Windows sign their GUIDs with
// 'x' (XInput), 'r' (raw input) or 'w' (Windows.Gaming.Input).
bool XboxGuid(const uint8_t g[16]) {
    return g[14] == 'x' || g[14] == 'r' || g[14] == 'w';
}

// An entry of SDL's for a Joy-Con: the left one, the right one, or the pair
// SDL joins into one pad (Nintendo, products 2006, 2007 and 2008). The Ryujinx
// family keeps Joy-Con as such entries.
bool JoyConGuid(const Entry& e) {
    return e.what == Want::What::Sdl && e.guid[4] == 0x7e && e.guid[5] == 0x05 && e.guid[9] == 0x20 && e.guid[8] >= 0x06 && e.guid[8] <= 0x08;
}

bool Matches(const Want& w, const Entry& e) {
    if (w.what != e.what) return false;
    if (w.what == Want::What::Keyboard || w.what == Want::What::Xbox) return true;
    if (w.what != Want::What::Sdl) return false;
    if (memcmp(w.guid + 4, e.guid + 4, 11) != 0 || w.index != e.index) return false;
    // The last byte is the driver's own: SDL's Switch driver has written the
    // kind of pad there since 2.26 (older ones left it 0).
    if (e.guid[15] != w.guid[15] && e.guid[15] != 0) return false;
    // Bus: SDL 2 writes 3 whatever the link; SDL 3 writes 5 for Bluetooth.
    const int bus = e.guid[0] | (e.guid[1] << 8);
    if (e.sdl3 ? bus != (w.bluetooth ? 5 : 3) : !(bus == 3 || (bus == 5 && w.bluetooth))) return false;
    // Name CRC: cleared by the yuzu family and by Ryubing, kept by the first Ryujinx.
    const bool fileHasCrc = e.guid[2] || e.guid[3];
    return !fileHasCrc || !w.crcKnown || (e.guid[2] == w.guid[2] && e.guid[3] == w.guid[3]);
}

struct Seats {
    std::vector<int> target; // target[i] = the player number entry i ends up with
    std::vector<int> served; // the numbers that now belong to one of the wanted pads
    std::vector<int> kept;   // the numbers left exactly as the file has them (see Plan)
};

// Who ends up where. False when the wanted order cannot be had (then nothing
// may be written).
//
// The pads that have an entry take the numbers from 1 up, in their order: a
// pad the file does not know never leaves a number empty in front of them.
// The exception is a pad that cannot be told apart from its entry (a Joy-Con,
// which each emulator names its own way; an XInput pad among several) while
// an entry of that sort nobody else claimed sits at its number (for a
// Joy-Con, also one of SDL's Joy-Con entries, as the Ryujinx family has
// them): that number is kept for it as it is.
bool Plan(const std::vector<Entry>& entries, std::vector<Want> wants, int slots, Seats& s, std::vector<int>& missing) {
    std::sort(wants.begin(), wants.end(), [](const Want& a, const Want& b) { return a.player < b.player; });
    std::vector<int>& target = s.target;
    target.assign(entries.size(), 0);
    // XInput gives pads no identity: only one such pad and one such entry can
    // be told to be each other.
    int xboxEntries = 0, xboxWants = 0;
    for (const auto& e : entries) xboxEntries += e.what == Want::What::Xbox;
    for (const auto& w : wants) xboxWants += w.what == Want::What::Xbox;
    std::vector<int> found(wants.size(), -1);
    std::vector<bool> claimed(entries.size(), false);
    std::set<int> asked, taken;
    for (size_t k = 0; k < wants.size(); k++) {
        const Want& w = wants[k];
        if (w.player < 1 || w.player > slots || !asked.insert(w.player).second) return false;
        if (w.what == Want::What::Xbox && !(xboxEntries == 1 && xboxWants == 1)) continue;
        for (size_t i = 0; i < entries.size(); i++) {
            if (claimed[i] || !Matches(w, entries[i])) continue;
            // The one already in place first, so that nothing moves needlessly.
            if (found[k] < 0 || entries[i].slot == w.player) found[k] = static_cast<int>(i);
            if (entries[i].slot == w.player) break;
        }
        if (found[k] >= 0) claimed[found[k]] = true;
    }
    for (size_t k = 0; k < wants.size(); k++) {
        const Want& w = wants[k];
        if (found[k] >= 0) continue;
        missing.push_back(w.player);
        if (w.generic) {
            // Whatever the file has at that number may well be this pad: it
            // stays, and no other pad is moved onto it.
            for (size_t i = 0; i < entries.size(); i++)
                if (!claimed[i] && entries[i].slot == w.player) {
                    claimed[i] = true;
                    target[i] = w.player;
                    break;
                }
            taken.insert(w.player);
            s.kept.push_back(w.player);
            continue;
        }
        if (w.what != Want::What::Unknown && w.what != Want::What::Xbox) continue;
        for (size_t i = 0; i < entries.size(); i++)
            if (!claimed[i] && entries[i].slot == w.player && (entries[i].what == w.what || (w.what == Want::What::Unknown && JoyConGuid(entries[i])))) {
                claimed[i] = true;
                target[i] = w.player;
                taken.insert(w.player);
                s.kept.push_back(w.player);
                break;
            }
    }
    int next = 1;
    for (size_t k = 0; k < wants.size(); k++) {
        if (found[k] < 0) continue;
        while (taken.count(next)) next++;
        if (next > slots) return false;
        target[found[k]] = next;
        taken.insert(next);
        s.served.push_back(next);
    }
    // The rest stay where they are when they can.
    for (size_t i = 0; i < entries.size(); i++)
        if (!target[i] && !taken.count(entries[i].slot)) {
            target[i] = entries[i].slot;
            taken.insert(entries[i].slot);
        }
    for (size_t i = 0; i < entries.size(); i++) {
        if (target[i]) continue;
        int free = 1;
        while (free <= slots && taken.count(free)) free++;
        if (free > slots) return false;
        target[i] = free;
        taken.insert(free);
    }
    return true;
}

// ---- Ryujinx: a little JSON reading -----------------------------------------------

size_t SkipSpace(const std::string& t, size_t i) {
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n' || t[i] == ',')) i++;
    return i;
}

// `i` on the opening quote; returns the position after the closing one.
size_t SkipString(const std::string& t, size_t i) {
    for (i++; i < t.size() && t[i] != '"'; i++)
        if (t[i] == '\\') i++;
    return i < t.size() ? i + 1 : std::string::npos;
}

size_t SkipValue(const std::string& t, size_t i) {
    if (i >= t.size()) return std::string::npos;
    if (t[i] == '"') return SkipString(t, i);
    if (t[i] == '{' || t[i] == '[') {
        int depth = 0;
        while (i < t.size()) {
            if (t[i] == '"') {
                i = SkipString(t, i);
                if (i == std::string::npos) return i;
                continue;
            }
            if (t[i] == '{' || t[i] == '[') depth++;
            if (t[i] == '}' || t[i] == ']') {
                if (--depth == 0) return i + 1;
            }
            i++;
        }
        return std::string::npos;
    }
    while (i < t.size() && t[i] != ',' && t[i] != '}' && t[i] != ']' && t[i] != ' ' && t[i] != '\r' && t[i] != '\n') i++;
    return i;
}

struct Member {
    std::string key;
    size_t from = 0, to = 0; // the value's text
};

// The members of the object that opens at `i`. False on anything unexpected.
bool Members(const std::string& t, size_t i, std::vector<Member>& out) {
    if (i >= t.size() || t[i] != '{') return false;
    for (i = SkipSpace(t, i + 1); i < t.size() && t[i] != '}'; i = SkipSpace(t, i)) {
        if (t[i] != '"') return false;
        const size_t keyEnd = SkipString(t, i);
        if (keyEnd == std::string::npos) return false;
        Member m;
        m.key = t.substr(i + 1, keyEnd - i - 2);
        i = SkipSpace(t, keyEnd);
        if (i >= t.size() || t[i] != ':') return false;
        m.from = SkipSpace(t, i + 1);
        m.to = SkipValue(t, m.from);
        if (m.to == std::string::npos) return false;
        out.push_back(m);
        i = m.to;
    }
    return i < t.size();
}

struct Span {
    size_t from = 0, to = 0; // a value's text; nothing when the file has no such value
    bool has() const { return to > from; }
};

struct RyuEntry {
    Entry e;
    bool movable = false;
    size_t from = 0, to = 0; // the "player_index" value, quotes included
    Span zoneL, zoneR, rumble; // "deadzone_left", "deadzone_right", "rumble"."enable_rumble"
    Span object, id;           // the whole entry, braces included; its "id" value, quotes included
    bool pad = false;          // one of SDL's (backend GamepadSDL2 / GamepadSDL3)
};

// "0-56570003-054c-0000-e60c-000000016800": index, then a GUID as .NET prints
// one (the first three groups are numbers, so their bytes come out reversed).
bool ParseRyuId(const std::string& id, int& index, uint8_t g[16]) {
    const size_t dash = id.find('-');
    if (dash == std::string::npos || dash == 0 || id.size() != dash + 37) return false;
    for (size_t i = 0; i < dash; i++)
        if (id[i] < '0' || id[i] > '9') return false;
    index = atoi(id.c_str());
    std::string hex;
    for (size_t i = dash + 1; i < id.size(); i++)
        if (id[i] != '-') hex += id[i];
    uint8_t p[16];
    if (!HexBytes(hex, p)) return false;
    const int from[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int i = 0; i < 16; i++) g[i] = p[from[i]];
    return true;
}

// `array`: where the "[" of "input_config" is.
bool ReadRyujinx(const std::string& text, std::vector<RyuEntry>& out, size_t* array = nullptr) {
    std::vector<Member> top;
    if (!Members(text, text.find('{'), top)) return false;
    for (const auto& m : top) {
        if (m.key != "input_config") continue;
        if (text[m.from] != '[') return false;
        if (array) *array = m.from;
        for (size_t i = SkipSpace(text, m.from + 1); i < m.to && text[i] != ']'; i = SkipSpace(text, i)) {
            std::vector<Member> fields;
            if (!Members(text, i, fields)) return false;
            RyuEntry r;
            std::string backend, id, player;
            for (const auto& f : fields) {
                if (f.key == "deadzone_left") r.zoneL = {f.from, f.to};
                else if (f.key == "deadzone_right") r.zoneR = {f.from, f.to};
                else if (f.key == "rumble" && text[f.from] == '{') {
                    std::vector<Member> inner;
                    if (!Members(text, f.from, inner)) return false;
                    for (const auto& in : inner)
                        if (in.key == "enable_rumble") r.rumble = {in.from, in.to};
                }
                if (text[f.from] != '"') continue;
                const std::string v = text.substr(f.from + 1, f.to - f.from - 2);
                if (f.key == "backend") backend = v;
                else if (f.key == "id") id = v, r.id = {f.from, f.to};
                else if (f.key == "player_index") player = v, r.from = f.from, r.to = f.to;
            }
            r.pad = backend == "GamepadSDL2" || backend == "GamepadSDL3";
            if (player.size() == 7 && player.compare(0, 6, "Player") == 0 && player[6] >= '1' && player[6] <= '8') {
                r.movable = true;
                r.e.slot = player[6] - '0';
            }
            if (backend == "WindowKeyboard") {
                r.e.what = Want::What::Keyboard;
            } else if ((backend == "GamepadSDL2" || backend == "GamepadSDL3") && ParseRyuId(id, r.e.index, r.e.guid)) {
                r.e.what = XboxGuid(r.e.guid) ? Want::What::Xbox : Want::What::Sdl;
                r.e.sdl3 = backend == "GamepadSDL3";
            }
            r.object.from = i;
            i = SkipValue(text, i);
            if (i == std::string::npos) return false;
            r.object.to = i;
            out.push_back(r);
        }
        return true;
    }
    return false;
}

// ---- yuzu family: the [Controls] lines -------------------------------------------

struct Line {
    size_t from = 0, to = 0; // without the line ending
    int player = -1;         // N of "player_N_", -1 for other lines
    std::string name;        // after "player_N_", up to "\default" or "="
    bool isDefault = false;  // the "\default" companion
    std::string value;       // after "="
    size_t digits = 0, digitsLen = 0; // where N is written
    std::string key;         // everything before "=", for the lines that are not a player's
};

std::string Unquoted(const std::string& v) {
    return v.size() >= 2 && v.front() == '"' && v.back() == '"' ? v.substr(1, v.size() - 2) : v;
}

std::string Param(const std::string& binding, const char* key) {
    const std::string k = std::string(key) + ":";
    size_t at = 0;
    while (at < binding.size()) {
        size_t end = binding.find(',', at);
        if (end == std::string::npos) end = binding.size();
        if (binding.compare(at, k.size(), k) == 0) return binding.substr(at + k.size(), end - at - k.size());
        at = end + 1;
    }
    return {};
}

// What each player's entry of [Controls] is bound to.
struct Group {
    bool any = false, pad = false, mixed = false, keyboard = false, handheld = false;
    std::string guid, port;
    int connectedLine = -1, connectedDefault = -1;
};

struct YuzuFile {
    std::vector<Line> lines; // of [Controls]
    Group groups[8];
    std::vector<Entry> entries; // one per player that has lines, in player order
};

void ReadYuzu(const std::string& text, YuzuFile& y) {
    std::vector<Line>& lines = y.lines;
    Group* groups = y.groups;
    bool inside = false;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        const size_t next = end == std::string::npos ? text.size() : end + 1;
        if (end == std::string::npos) end = text.size();
        if (end > at && text[end - 1] == '\r') end--;
        const std::string s = text.substr(at, end - at);
        if (!s.empty() && s[0] == '[') {
            inside = s == "[Controls]";
        } else if (inside) {
            Line l;
            l.from = at, l.to = end;
            const size_t eq = s.find('=');
            if (eq != std::string::npos) l.key = s.substr(0, eq);
            if (eq != std::string::npos && s.compare(0, 7, "player_") == 0) {
                size_t d = 7;
                while (d < eq && s[d] >= '0' && s[d] <= '9') d++;
                if (d > 7 && d < eq && s[d] == '_') {
                    l.player = atoi(s.c_str() + 7);
                    l.digits = at + 7, l.digitsLen = d - 7;
                    l.name = s.substr(d + 1, eq - d - 1);
                    const std::string mark = "\\default";
                    if (l.name.size() > mark.size() && l.name.compare(l.name.size() - mark.size(), mark.size(), mark) == 0) {
                        l.isDefault = true;
                        l.name.resize(l.name.size() - mark.size());
                    }
                    l.value = s.substr(eq + 1);
                }
            }
            lines.push_back(l);
        }
        at = next;
    }

    // A value only counts when its "\default" line says false; otherwise the
    // emulator uses its built-in mapping, which is the keyboard's for every
    // player.
    const auto usesDefault = [&](const Line& l) {
        for (const auto& d : lines)
            if (d.isDefault && d.player == l.player && d.name == l.name) return d.value == "true";
        return true; // no companion line: the emulator ignores the value
    };
    for (size_t i = 0; i < lines.size(); i++) {
        const Line& l = lines[i];
        if (l.player < 0 || l.player > 7) continue;
        Group& g = groups[l.player];
        g.any = true;
        if (l.name == "connected") {
            (l.isDefault ? g.connectedDefault : g.connectedLine) = static_cast<int>(i);
            continue;
        }
        if (l.isDefault) continue;
        if (l.name == "type" && !usesDefault(l) && l.value == "4") g.handheld = true;
        const bool binding = l.name.compare(0, 7, "button_") == 0 || l.name == "lstick" || l.name == "rstick";
        if (!binding) continue;
        const std::string v = usesDefault(l) ? "engine:keyboard" : Unquoted(l.value);
        const std::string engine = Param(v, "engine");
        if (engine == "sdl") {
            const std::string guid = Param(v, "guid"), port = Param(v, "port");
            if (g.pad && (guid != g.guid || port != g.port)) g.mixed = true;
            g.pad = true, g.guid = guid, g.port = port;
        } else if (engine == "keyboard" || engine == "analog_from_button") {
            g.keyboard = true;
        } else if (!engine.empty()) {
            g.mixed = true; // some other driver (the emulator's own Joy-Con one, a mouse...)
        }
    }
    for (int n = 0; n < 8; n++) {
        const Group& g = groups[n];
        if (!g.any) continue;
        Entry e;
        e.slot = n + 1;
        if (g.pad && !g.mixed && HexBytes(g.guid, e.guid)) {
            e.what = XboxGuid(e.guid) ? Want::What::Xbox : Want::What::Sdl;
            e.index = atoi(g.port.c_str());
        } else if (g.keyboard && !g.pad && !g.mixed) {
            e.what = Want::What::Keyboard;
        }
        y.entries.push_back(e);
    }
}

} // namespace

std::vector<Want> WantsFrom(const std::vector<pads::Pad>& all) {
    std::vector<Want> out;
    for (const auto& p : all) {
        if (p.player < 1) continue;
        Want w;
        w.player = p.player;
        switch (p.kind) {
        case pads::Kind::Keyboard: w.what = Want::What::Keyboard; break;
        case pads::Kind::Xbox: w.what = Want::What::Xbox; break;
        case pads::Kind::DualSense:
        case pads::Kind::DualShock4:
        case pads::Kind::SwitchPro: {
            w.what = Want::What::Sdl;
            const char* name = pads::SdlName(p.kind, p.product);
            pads::SdlGuid(p.vendor, p.product, p.version, name, w.guid);
            w.crcKnown = name != nullptr;
            w.bluetooth = p.link == pads::Link::Bluetooth;
            w.index = p.sameIndex;
            // SDL's Switch driver ends the GUID with the kind of pad
            // (SDL_hidapi_switch.c, UpdateDeviceIdentity; 3 is the Pro
            // Controller in SDL_hidapi_nintendo.h).
            if (p.kind == pads::Kind::SwitchPro) w.guid[15] = 3;
            break;
        }
        case pads::Kind::Generic: w.generic = true; break; // Unknown, its seat held
        default: break; // Joy-Con: Unknown
        }
        out.push_back(w);
    }
    return out;
}

// ---- an entry for a pad the file does not know ------------------------------------

namespace {

uint16_t Word(const uint8_t g[16], int at) {
    return static_cast<uint16_t>(g[at] | (g[at + 1] << 8));
}

// Whether "key": true stands anywhere in the text.
bool JsonTrue(const std::string& t, const char* key) {
    const std::string k = std::string("\"") + key + "\"";
    const auto space = [&](size_t i) {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n')) i++;
        return i;
    };
    for (size_t at = t.find(k); at != std::string::npos; at = t.find(k, at + 1)) {
        size_t i = space(at + k.size());
        if (i >= t.size() || t[i] != ':') continue;
        i = space(i + 1);
        if (t.compare(i, 4, "true") == 0) return true;
    }
    return false;
}

// Where SDL puts a pad's letters. Ryujinx names buttons the way SDL's game
// controller interface does, and SDL 2 hands a Nintendo pad's out by what is
// printed on them, everybody else's by where they sit: a mapping only carries
// over between pads of one sort. Pads of other makers are not judged.
enum class Style { None, Nintendo, Other };

Style StyleOf(Want::What what, const uint8_t guid[16]) {
    if (what == Want::What::Xbox) return Style::Other;
    if (what != Want::What::Sdl) return Style::None;
    const uint16_t vendor = Word(guid, 4);
    return vendor == 0x057E ? Style::Nintendo : vendor == 0x054C ? Style::Other : Style::None;
}

// Gives each wanted pad the file has no entry for a copy of one of the user's
// own entries (padcfg.h says which, and what changes in the copy). Returns
// the text with those entries added; `made` counts them.
std::string MakeRyujinx(std::string text, const std::vector<Want>& wants, int& made) {
    for (const Want& w : wants) {
        if (w.what != Want::What::Sdl) continue;
        std::vector<RyuEntry> all;
        size_t array = 0;
        if (!ReadRyujinx(text, all, &array) || all.empty()) return text;
        bool known = false, sdl3 = false;
        for (const auto& r : all) known = known || Matches(w, r.e), sdl3 = sdl3 || (r.pad && r.e.sdl3);
        if (known) continue;
        // The entries a copy can be taken from: SDL pads of the newest
        // backend the file uses, whose letters sit like this pad's.
        const Style style = StyleOf(w.what, w.guid);
        int from = -1, rank = 0, kept = 0, cleared = 0;
        std::set<int> used;
        for (size_t i = 0; i < all.size(); i++) {
            const RyuEntry& r = all[i];
            if (r.movable) used.insert(r.e.slot);
            if (!r.pad || r.e.sdl3 != sdl3 || (r.e.what != Want::What::Sdl && r.e.what != Want::What::Xbox)) continue;
            // The name part of the ids: kept by the first Ryujinx, cleared by its forks.
            (r.e.guid[2] || r.e.guid[3] ? kept : cleared)++;
            if (style == Style::None || StyleOf(r.e.what, r.e.guid) != style || !r.id.has() || r.to <= r.from) continue;
            // The same model first; then the pad that is not here now (the
            // one this pad takes over from); then any.
            bool here = false;
            for (const Want& o : wants) here = here || Matches(o, r.e);
            const bool model = r.e.what == Want::What::Sdl && Word(r.e.guid, 4) == Word(w.guid, 4) && Word(r.e.guid, 8) == Word(w.guid, 8);
            const int score = model ? 3 : here ? 1 : 2;
            if (score > rank) rank = score, from = static_cast<int>(i);
        }
        if (from < 0 || (kept && cleared) || (kept && !w.crcKnown)) continue;
        const RyuEntry& t = all[from];
        uint8_t g[16];
        memcpy(g, w.guid, 16);
        g[0] = t.e.sdl3 && w.bluetooth ? 5 : 3; // the bus: SDL 2 says USB whatever the link
        g[1] = 0;
        if (cleared) g[2] = g[3] = 0;
        const std::string id = "\"" + pads::RyujinxId(g, w.index) + "\"";
        bool twice = false;
        for (const auto& r : all) twice = twice || (r.id.has() && text.compare(r.id.from, r.id.to - r.id.from, id) == 0);
        int player = 1;
        while (player <= 8 && used.count(player)) player++;
        if (twice || player > 8) continue;
        // The copy: the template's own text with its "id" and "player_index"
        // values replaced (the later one first, so positions stay valid).
        std::string copy = text.substr(t.object.from, t.object.to - t.object.from);
        const std::string seat = "\"Player" + std::to_string(player) + "\"";
        const size_t idAt = t.id.from - t.object.from, idLen = t.id.to - t.id.from;
        const size_t seatAt = t.from - t.object.from, seatLen = t.to - t.from;
        if (idAt > seatAt) copy.replace(idAt, idLen, id), copy.replace(seatAt, seatLen, seat);
        else copy.replace(seatAt, seatLen, seat), copy.replace(idAt, idLen, id);
        // After the last entry, separated the way the file separates the
        // first one from the "[".
        const std::string gap = text.substr(array + 1, all[0].object.from - array - 1);
        text.insert(all.back().object.to, "," + gap + copy);
        made++;
    }
    return text;
}

// The value of one line of [Controls] with the pad it names replaced; other
// bindings (and anything that is not a binding) come back as they are.
std::string Rebind(const std::string& value, const std::string& guid, const std::string& port, const std::string& newGuid,
                   const std::string& newPort) {
    if (value.size() < 2 || value.front() != '"' || value.back() != '"') return value;
    const std::string v = value.substr(1, value.size() - 2);
    if (Param(v, "engine") != "sdl" || Param(v, "guid") != guid || Param(v, "port") != port) return value;
    std::string out = "\"";
    for (size_t at = 0; at <= v.size();) {
        size_t end = v.find(',', at);
        if (end == std::string::npos) end = v.size();
        const std::string part = v.substr(at, end - at);
        if (at) out += ',';
        out += part.compare(0, 5, "guid:") == 0 ? "guid:" + newGuid : part.compare(0, 5, "port:") == 0 ? "port:" + newPort : part;
        at = end + 1;
    }
    return out + "\"";
}

// The same for the yuzu family (padcfg.h): a player whose every value is the
// built-in one takes a copy of the lines of the same pad on another link.
std::string MakeYuzu(std::string text, const std::vector<Want>& wants, int& made) {
    for (const Want& w : wants) {
        if (w.what != Want::What::Sdl) continue;
        YuzuFile y;
        ReadYuzu(text, y);
        bool known = false;
        for (const auto& e : y.entries) known = known || Matches(w, e);
        if (known) continue;
        // The entry to copy: bound to one SDL pad of this vendor, product and
        // driver. Whether the emulator has SDL 3 shows in a Bluetooth
        // identifier of its making (bus 5; SDL 2 writes 3 for every link).
        int from = -1;
        uint8_t g[16] = {};
        bool sdl3 = false;
        for (int n = 0; n < 8; n++) {
            const Group& grp = y.groups[n];
            uint8_t b[16];
            if (!grp.pad || grp.mixed || !HexBytes(grp.guid, b) || XboxGuid(b)) continue;
            sdl3 = sdl3 || (b[0] == 5 && b[1] == 0);
            if (from < 0 && memcmp(b + 4, w.guid + 4, 8) == 0 && b[14] == w.guid[14]) from = n, memcpy(g, b, 16);
        }
        // A pad on Bluetooth is bus 3 to SDL 2 and bus 5 to SDL 3: without a
        // sign of which one the emulator has, no identifier is written.
        if (from < 0 || (w.bluetooth && !sdl3)) continue;
        g[0] = w.bluetooth ? 5 : 3, g[1] = 0;
        g[12] = w.guid[12], g[13] = w.guid[13]; // the version number, which is what differs between links
        std::string guid;
        for (int i = 0; i < 16; i++) {
            char hex[4];
            snprintf(hex, sizeof hex, "%02x", g[i]);
            guid += hex;
        }
        const std::string port = std::to_string(w.index);
        const Group& tg = y.groups[from];
        if (guid == tg.guid && port == tg.port) continue;
        // The player that takes it: the highest one (never the first) that is
        // not connected and has nothing but built-in values.
        const auto line = [&](int player, const std::string& name, bool isDefault) -> const Line* {
            for (const auto& l : y.lines)
                if (l.player == player && l.name == name && l.isDefault == isDefault) return &l;
            return nullptr;
        };
        int to = -1;
        for (int n = 7; n > 0 && to < 0; n--) {
            if (n == from || !y.groups[n].any) continue;
            bool free = true;
            for (const auto& l : y.lines) {
                if (l.player != n || l.isDefault) continue;
                const Line* flag = line(n, l.name, true);
                if (l.name == "connected") free = free && (!flag || flag->value == "true" || l.value != "true");
                else free = free && flag && flag->value == "true";
            }
            if (free) to = n;
        }
        if (to < 0) continue;
        struct Put {
            size_t at, len;
            std::string text;
        };
        std::vector<Put> puts;
        bool whole = true;
        for (const auto& l : y.lines) {
            if (l.player != from || l.name == "connected") continue;
            const Line* dest = line(to, l.name, l.isDefault);
            if (!dest) {
                whole = false;
                break;
            }
            const size_t at = dest->from + dest->key.size() + 1;
            puts.push_back({at, dest->to - at, l.isDefault ? l.value : Rebind(l.value, tg.guid, tg.port, guid, port)});
        }
        if (!whole || puts.empty()) continue;
        std::sort(puts.begin(), puts.end(), [](const Put& a, const Put& b) { return a.at > b.at; });
        for (const auto& p : puts) text.replace(p.at, p.len, p.text);
        made++;
    }
    return text;
}

} // namespace

Result ApplyRyujinx(const std::wstring& path, const std::vector<Want>& wants, bool checkOnly) {
    Result res;
    std::string text;
    std::vector<RyuEntry> all;
    if (!ReadText(path, text) || !ReadRyujinx(text, all)) return res;
    // Ryubing can be told to follow by itself whichever of a player's devices
    // is being used: where that is on, the players are its business.
    if (JsonTrue(text, "enable_dynamic_input_swap") || JsonTrue(text, "enable_dynamic_gamepad_swap")) {
        res.ok = true;
        return res;
    }
    const std::string with = MakeRyujinx(text, wants, res.made);
    all.clear();
    if (!ReadRyujinx(with, all)) return Result();
    std::vector<Entry> entries;
    std::vector<size_t> which;
    for (size_t i = 0; i < all.size(); i++)
        if (all[i].movable) entries.push_back(all[i].e), which.push_back(i);
    Seats seats;
    if (!Plan(entries, wants, 8, seats, res.missing)) return Result();
    const std::vector<int>& target = seats.target;
    res.ok = true;
    // From the end of the file backwards, so earlier positions stay valid.
    std::string out = with;
    for (size_t k = entries.size(); k-- > 0;) {
        if (target[k] == entries[k].slot) continue;
        const RyuEntry& r = all[which[k]];
        out.replace(r.from, r.to - r.from, "\"Player" + std::to_string(target[k]) + "\"");
    }
    res.changed = out != text;
    if (res.changed && !checkOnly && !WriteText(path, out)) res.ok = res.changed = false;
    return res;
}

Result ApplyYuzu(const std::wstring& path, const std::vector<Want>& wants, bool checkOnly) {
    Result res;
    std::string text;
    if (!ReadText(path, text)) return res;
    const std::string with = MakeYuzu(text, wants, res.made);
    YuzuFile y;
    ReadYuzu(with, y);
    const std::vector<Line>& lines = y.lines;
    const Group* groups = y.groups;
    const std::vector<Entry>& entries = y.entries;
    Seats seats;
    if (entries.empty() || !Plan(entries, wants, 8, seats, res.missing)) return Result();
    const std::vector<int>& target = seats.target;
    // "Handheld" only exists for player 1: such an entry is never moved.
    for (size_t k = 0; k < entries.size(); k++)
        if (target[k] != entries[k].slot && groups[entries[k].slot - 1].handheld) return Result();
    res.ok = true;
    // None of the pads has an entry: the file stays as the user left it.
    if (seats.served.empty()) return res;

    int moveTo[8]; // player N's lines become player moveTo[N]'s
    bool connected[8], decided[8];
    for (int n = 0; n < 8; n++) moveTo[n] = n, connected[n] = false, decided[n] = true;
    for (size_t k = 0; k < entries.size(); k++) moveTo[entries[k].slot - 1] = target[k] - 1;
    for (int p : seats.served) connected[p - 1] = true;
    // A player kept for a pad that cannot be told apart keeps whatever the file says now.
    for (int p : seats.kept) decided[p - 1] = false;

    // Rebuild the text line by line (from the end, positions stay valid).
    std::string out = with;
    for (size_t i = lines.size(); i-- > 0;) {
        const Line& l = lines[i];
        if (l.player < 0 || l.player > 7) continue;
        if (l.name == "connected") {
            const Group& g = groups[l.player];
            if (!decided[l.player] || g.connectedLine < 0 || g.connectedDefault < 0) continue;
            const bool now = lines[g.connectedDefault].value == "true" ? l.player == 0 : lines[g.connectedLine].value == "true";
            if (now == connected[l.player]) continue;
            const size_t eq = out.find('=', l.from);
            out.replace(eq + 1, l.to - eq - 1, l.isDefault ? "false" : connected[l.player] ? "true" : "false");
        } else if (moveTo[l.player] != l.player) {
            out.replace(l.digits, l.digitsLen, std::to_string(moveTo[l.player]));
        }
    }
    res.changed = out != text;
    if (res.changed && !checkOnly && !WriteText(path, out)) res.ok = res.changed = false;
    return res;
}

// ---- single values of the controller settings -------------------------------------

namespace {

std::string Cut(const std::string& text, const Span& s) {
    return text.substr(s.from, s.to - s.from);
}

bool IsBool(const std::string& v) {
    return v == "true" || v == "false";
}

bool IsNumber(const std::string& v) {
    if (v.empty()) return false;
    for (char c : v)
        if (!((c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E')) return false;
    return true;
}

struct Change {
    Span at;
    std::string text;
};

// Puts the new texts in place (whatever order they come in) and writes the
// file when that made a difference.
bool Rewrite(const std::wstring& path, const std::string& text, std::vector<Change> changes) {
    std::sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) { return a.at.from > b.at.from; });
    std::string out = text;
    for (const auto& c : changes) out.replace(c.at.from, c.at.to - c.at.from, c.text);
    return out == text || WriteText(path, out);
}

// A top-level value of Config.json.
bool RyuTop(const std::string& text, const char* key, Span& out) {
    std::vector<Member> top;
    if (!Members(text, text.find('{'), top)) return false;
    for (const auto& m : top)
        if (m.key == key) {
            out = {m.from, m.to};
            return true;
        }
    return false;
}

// One setting of [Controls]: where its value and its "\default" flag are written.
struct Pair {
    Span value, flag;
    bool has() const { return value.has() && flag.has(); }
};

Pair YuzuPair(const YuzuFile& y, const std::string& name) {
    Pair p;
    for (const auto& l : y.lines) {
        const size_t eq = l.key.size(); // the "=" follows the key
        if (l.key == name) p.value = {l.from + eq + 1, l.to};
        else if (l.key == name + "\\default") p.flag = {l.from + eq + 1, l.to};
    }
    return p;
}

// What the emulator will use: the value, unless its flag says "default".
bool YuzuEffective(const std::string& text, const YuzuFile& y, const std::string& name, const char* builtin, std::string& out) {
    const Pair p = YuzuPair(y, name);
    if (!p.has()) return false;
    out = Cut(text, p.flag) == "true" ? builtin : Cut(text, p.value);
    return true;
}

// The pair as the emulator itself writes it (Eden, frontend_common/config.cpp,
// WriteSettingGeneric): the flag says whether the value is the built-in one.
// Nothing is added when the file has no such lines.
bool YuzuPut(const YuzuFile& y, const std::string& name, const std::string& value, const char* builtin, std::vector<Change>& changes) {
    const Pair p = YuzuPair(y, name);
    if (!p.has()) return false;
    changes.push_back({p.value, value});
    changes.push_back({p.flag, value == builtin ? "true" : "false"});
    return true;
}

// Which of the file's entries is this pad's; -1 when none (or when it cannot
// be told: XInput gives pads no identity, so only a lone such entry counts).
int EntryOf(const std::vector<Entry>& entries, const Want& w) {
    int found = -1, same = 0;
    for (size_t i = 0; i < entries.size(); i++) {
        if (!Matches(w, entries[i])) continue;
        same++;
        if (found < 0 || entries[i].slot == w.player) found = static_cast<int>(i);
    }
    return w.what == Want::What::Xbox && same != 1 ? -1 : found;
}

// The number after "deadzone:" inside a stick's binding.
Span ZoneParam(const std::string& text, const Line& l) {
    const std::string mark = "deadzone:";
    for (size_t at = text.find(mark, l.from); at != std::string::npos && at < l.to; at = text.find(mark, at + 1)) {
        if (text[at - 1] != ',' && text[at - 1] != '"') continue;
        size_t end = at + mark.size();
        while (end < l.to && text[end] != ',' && text[end] != '"') end++;
        return {at + mark.size(), end};
    }
    return {};
}

// The two sticks of the entry `pad` has in a yuzu-family file.
bool YuzuZones(const std::string& text, const YuzuFile& y, const Want& pad, Span& left, Span& right) {
    const int at = EntryOf(y.entries, pad);
    if (at < 0 || y.entries[at].what == Want::What::Keyboard) return false;
    const int player = y.entries[at].slot - 1;
    for (const auto& l : y.lines) {
        if (l.player != player || l.isDefault || (l.name != "lstick" && l.name != "rstick")) continue;
        bool own = false; // the binding is in use (its flag says so) and is the pad's
        for (const auto& d : y.lines)
            if (d.isDefault && d.player == player && d.name == l.name) own = d.value == "false";
        if (!own || Param(Unquoted(l.value), "engine") != "sdl") continue;
        (l.name == "lstick" ? left : right) = ZoneParam(text, l);
    }
    return true;
}

std::string Shortest(double v) {
    // As the emulator's own writer prints such numbers: 0.1, 0.15, 0.
    char buf[32];
    snprintf(buf, sizeof buf, "%.2f", v);
    std::string s = buf;
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

} // namespace

Rumble RumbleGet(const std::wstring& file, Family family) {
    Rumble r;
    std::string text;
    if (!ReadText(file, text)) return r;
    if (family == Family::Ryujinx) {
        std::vector<RyuEntry> all;
        if (!ReadRyujinx(text, all)) return r;
        r.ok = true;
        for (const auto& e : all) {
            if (!e.rumble.has() || !IsBool(Cut(text, e.rumble))) continue;
            r.entries++;
            r.on += Cut(text, e.rumble) == "true";
        }
    } else {
        YuzuFile y;
        ReadYuzu(text, y);
        std::string v;
        if (!YuzuEffective(text, y, "vibration_enabled", "true", v)) return r;
        r.ok = true;
        r.entries = 1;
        r.on = v == "true";
    }
    return r;
}

bool RumbleSet(const std::wstring& file, Family family, bool on) {
    std::string text;
    if (!ReadText(file, text)) return false;
    std::vector<Change> changes;
    if (family == Family::Ryujinx) {
        std::vector<RyuEntry> all;
        if (!ReadRyujinx(text, all)) return false;
        for (const auto& e : all)
            if (e.rumble.has() && IsBool(Cut(text, e.rumble))) changes.push_back({e.rumble, on ? "true" : "false"});
        if (changes.empty()) return false;
    } else {
        YuzuFile y;
        ReadYuzu(text, y);
        std::string v;
        if (!YuzuEffective(text, y, "vibration_enabled", "true", v)) return false;
        if ((v == "true") == on) return true;
        YuzuPut(y, "vibration_enabled", on ? "true" : "false", "true", changes);
    }
    return Rewrite(file, text, changes);
}

int SwitchGet(const std::wstring& file, Family family, Switch which) {
    std::string text, v;
    if (!ReadText(file, text)) return -1;
    if (family == Family::Ryujinx) {
        Span s;
        if (!RyuTop(text, which == Switch::Keyboard ? "enable_keyboard" : "enable_mouse", s)) return -1;
        v = Cut(text, s);
    } else {
        YuzuFile y;
        ReadYuzu(text, y);
        if (!YuzuEffective(text, y, which == Switch::Keyboard ? "keyboard_enabled" : "mouse_enabled", "false", v)) return -1;
    }
    return IsBool(v) ? v == "true" : -1;
}

bool SwitchSet(const std::wstring& file, Family family, Switch which, bool on) {
    const int now = SwitchGet(file, family, which);
    if (now < 0) return false;
    if ((now == 1) == on) return true;
    std::string text;
    if (!ReadText(file, text)) return false;
    std::vector<Change> changes;
    if (family == Family::Ryujinx) {
        Span s;
        if (!RyuTop(text, which == Switch::Keyboard ? "enable_keyboard" : "enable_mouse", s)) return false;
        changes.push_back({s, on ? "true" : "false"});
    } else {
        YuzuFile y;
        ReadYuzu(text, y);
        if (!YuzuPut(y, which == Switch::Keyboard ? "keyboard_enabled" : "mouse_enabled", on ? "true" : "false", "false", changes))
            return false;
    }
    return Rewrite(file, text, changes);
}

int MouseSpeedGet(const std::wstring& file, Family family) {
    std::string text, v;
    if (family != Family::Yuzu || !ReadText(file, text)) return -1;
    YuzuFile y;
    ReadYuzu(text, y);
    if (!YuzuEffective(text, y, "mouse_panning_x_sensitivity", "50", v) || !IsNumber(v)) return -1;
    return atoi(v.c_str());
}

bool MouseSpeedSet(const std::wstring& file, Family family, int value) {
    const int now = MouseSpeedGet(file, family);
    if (now < 0 || value < 1 || value > 100) return false;
    std::string text;
    if (!ReadText(file, text)) return false;
    YuzuFile y;
    ReadYuzu(text, y);
    std::vector<Change> changes;
    const std::string v = std::to_string(value);
    // Across and up-down are two numbers there; the console has one.
    if (!YuzuPut(y, "mouse_panning_x_sensitivity", v, "50", changes)) return false;
    YuzuPut(y, "mouse_panning_y_sensitivity", v, "50", changes);
    return Rewrite(file, text, changes);
}

Zones ZonesGet(const std::wstring& file, Family family, const Want& pad) {
    Zones z;
    std::string text;
    if (!ReadText(file, text)) return z;
    Span left, right;
    if (family == Family::Ryujinx) {
        std::vector<RyuEntry> all;
        if (!ReadRyujinx(text, all)) return z;
        std::vector<Entry> entries;
        for (const auto& e : all) entries.push_back(e.e);
        const int at = EntryOf(entries, pad);
        if (at < 0 || entries[at].what == Want::What::Keyboard) return z;
        left = all[at].zoneL, right = all[at].zoneR;
    } else {
        YuzuFile y;
        ReadYuzu(text, y);
        if (!YuzuZones(text, y, pad, left, right)) return z;
    }
    z.found = true;
    if (left.has() && IsNumber(Cut(text, left))) z.left = atof(Cut(text, left).c_str());
    if (right.has() && IsNumber(Cut(text, right))) z.right = atof(Cut(text, right).c_str());
    return z;
}

bool ZoneSet(const std::wstring& file, Family family, const Want& pad, bool rightStick, double value) {
    if (value < 0 || value > 0.9) return false;
    std::string text;
    if (!ReadText(file, text)) return false;
    Span left, right;
    char number[32];
    if (family == Family::Ryujinx) {
        std::vector<RyuEntry> all;
        if (!ReadRyujinx(text, all)) return false;
        std::vector<Entry> entries;
        for (const auto& e : all) entries.push_back(e.e);
        const int at = EntryOf(entries, pad);
        if (at < 0) return false;
        left = all[at].zoneL, right = all[at].zoneR;
        snprintf(number, sizeof number, "%s", Shortest(value).c_str());
    } else {
        YuzuFile y;
        ReadYuzu(text, y);
        if (!YuzuZones(text, y, pad, left, right)) return false;
        snprintf(number, sizeof number, "%.6f", value); // as Qt's front end prints a float parameter
    }
    const Span at = rightStick ? right : left;
    if (!at.has() || !IsNumber(Cut(text, at))) return false;
    return Rewrite(file, text, {{at, number}});
}

} // namespace padcfg
