// Exercises the generic pads of src\pads.cpp (pads.h, "other pads"; issue #18)
// without any device: made-up pads are announced and fed through the same
// calls the device layer uses (ArriveGeneric, FeedGeneric, Remove), so real
// pads plugged into this PC are neither read nor written, and no emulator's
// files are touched. Built and run by tools\anypad_test.sh.
//
//   anypad_test.exe
#include "../src/pads.h"
#include <cmath>
#include <chrono>
#include <cstdio>
#include <thread>
#include <string>
#include <vector>

using namespace pads;

namespace {

int passed = 0, failed = 0;

void Check(bool ok, const std::string& what) {
    if (ok) passed++;
    else {
        failed++;
        printf("  FAIL  %s\n", what.c_str());
    }
}

bool Near(float a, float b) {
    return fabsf(a - b) < 0.02f;
}

GenericCaps Caps(int buttons, std::vector<uint16_t> values, bool hat) {
    GenericCaps c;
    c.buttons = buttons, c.values = values, c.hat = hat;
    return c;
}

DeviceInfo Info(uint16_t vendor, uint16_t product, const std::string& id) {
    DeviceInfo i;
    i.vendor = vendor, i.product = product, i.version = 0x0100;
    i.link = Link::Usb;
    i.id = id;
    return i;
}

GenericInput Press(uint32_t buttons, int hat = -1) {
    GenericInput in;
    in.buttons = buttons, in.hat = hat;
    return in;
}

// The connected pads, the keyboard left out.
std::vector<Pad> Pads() {
    std::vector<Pad> out;
    for (const auto& p : List())
        if (p.kind != Kind::Keyboard) out.push_back(p);
    return out;
}

const Live* Find(const std::vector<Live>& all, const std::string& id) {
    for (const auto& l : all)
        if (l.pad.id == id) return &l;
    return nullptr;
}

void Clear(std::initializer_list<uint64_t> handles) {
    for (uint64_t h : handles) Remove(h);
    for (int i = 0; i < 4; i++) SetXInput(i, false, 0, 0, 0);
    Poll(false), Poll(false);
}

const GenericCaps kHori = Caps(14, {uX, uY, uZ, uRz}, true);

// A pad is listed from the first press on it (that press is not the menu's).
void Wake(uint64_t handle) {
    FeedGeneric(handle, Press(0));
    FeedGeneric(handle, Press(1u << 4));
    FeedGeneric(handle, Press(0));
    Poll(false);
}

} // namespace

int main() {
    // ---- the mapping's text --------------------------------------------------
    printf("mapping text\n");
    {
        int from = 0;
        const PadMap m = DefaultMap(0x0F0D, 0x00C1, kHori, from);
        PadMap back;
        Check(MapParse(MapText(m), back) && MapText(back) == MapText(m), "a mapping comes back from its text unchanged: " + MapText(m));
        PadMap dup = m;
        dup.button[5] = dup.button[4]; // E on S's button
        Check(!MapValid(dup), "a button used twice is refused");
        PadMap noA = m;
        noA.button[5] = -1;
        Check(!MapValid(noA), "a mapping without A (East) is refused");
        PadMap axes = m;
        axes.axis[aRX] = axes.axis[aLX];
        Check(!MapValid(axes), "an axis used twice is refused");
        PadMap tmp;
        Check(!MapParse("junk", tmp) && !MapParse("", tmp), "junk is refused");
        Check(!MapParse("v2" + MapText(m).substr(2), tmp), "another version is refused");
        Check(!MapParse("v1;s=b1;;hat=1;dz=12;n=1", tmp), "a text without East is refused");
        Check(!MapParse("v1;e=b0,s=b1,zz=b2;;hat=1;dz=12;n=1", tmp), "an unknown name is refused");
        Check(!MapParse("v1;e=b0,s=b1;;hat=1;dz=99;n=1", tmp), "a dead zone over 40 is refused");
        Check(MapParse("v1;e=b0,s=b1;lx=a0,ly=a1~;hat=0;dz=20;n=0", tmp) && tmp.invert[aLY] && !tmp.hatDpad && tmp.deadzone == 20,
              "inversion, hat and dead zone are read");
        const GenericCaps small = Caps(4, {uX, uY}, true);
        Check(MapValid(m, &kHori) && !MapValid(m, &small), "a mapping naming buttons the pad does not have is not valid for it");
    }

    // ---- what is a pad ------------------------------------------------------------
    printf("what is a pad\n");
    {
        Check(!ArriveGeneric(90, Info(0x1111, 0x2222, "port:phantom"), Caps(2, {}, false), "Keyboard"),
              "a keyboard's two-button joystick part is not a pad");
        Check(!ArriveGeneric(91, Info(0x1111, 0x2223, "port:phantom2"), Caps(8, {}, false), "Mouse"), "buttons without axes or hat: not a pad");
        Check(Pads().empty(), "neither is listed");
        // A keyboard receiver that calls part of itself a 16-button, 6-axis game pad (as a
        // Keychron Link does) and only ever sends reports at rest.
        Check(ArriveGeneric(92, Info(0x3434, 0xD030, "port:receiver"), Caps(16, {uX, uY, uZ, uRx, uRy, uRz}, false), "Keychron Link"),
              "a receiver's game-pad part has the caps of a pad");
        for (int i = 0; i < 5; i++) FeedGeneric(92, Press(0));
        Check(Pads().empty() && Poll(false).buttons == 0, "but is not listed while nothing is pressed on it");
        Check(RawSnapshot().size() == 1 && !RawSnapshot()[0].active, "the configuration page sees it, not in use (and can ignore it)");
        Remove(92);
        Check(IsXInputPath(L"\\\\?\\HID#VID_045E&PID_02FF&IG_00#7&1a2b3c&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}"),
              "an XInput device's path is told apart");
        Check(!IsXInputPath(L"\\\\?\\HID#VID_0F0D&PID_00C1#7&2a2b3c&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}"),
              "the HORIPAD's path is not an XInput one");
        Check(!GenericAllowed(0x057E, 0x200E) && !GenericAllowed(0x057E, 0x2017) && !GenericAllowed(0x057E, 0x2069),
              "Nintendo's other devices (charging grip, NSO pads, newer Pro) are not read as generic pads");
        Check(!GenericAllowed(0x045E, 0x0B13) && !GenericAllowed(0x045E, 0x02E0), "Xbox pads on Bluetooth (xinputhid) are left to XInput");
        Check(GenericAllowed(0x0F0D, 0x00C1) && GenericAllowed(0x20D6, 0xA711) && GenericAllowed(0x054C, 0x0268),
              "the HORIPAD, PowerA and other makers' pads may be generic");
        uint16_t pv = 0, pp = 0;
        Check(PathVidPid(L"\\\\?\\HID#VID_3434&PID_D030&MI_02&Col01#8&1&0&0000#{884b96c3-56ef-11d1-bc8c-00a0c91405dd}", pv, pp) && pv == 0x3434 &&
                  pp == 0xD030,
              "a keyboard receiver's vendor and product are read from its path (its pad collection is then left out)");
        Check(PathVidPid(L"\\\\?\\hid#vid_0f0d&pid_00c1#7&2a", pv, pp) && pv == 0x0F0D && pp == 0x00C1, "... in lower case too");
        Check(!PathVidPid(L"\\\\?\\ACPI#PNP0303#4&1", pv, pp) && !PathVidPid(L"VID_12G4&PID_0001", pv, pp), "no or a broken VID/PID: none");
        Kind k;
        Check(Known(0x057E, 0x2009, k) && k == Kind::SwitchPro && Known(0x054C, 0x0CE6, k),
              "the pads read by their own parser stay known (never generic)");
        Check(!Known(0x0F0D, 0x00C1, k), "the HORIPAD is not one of them");
    }

    // ---- a HORIPAD for Nintendo Switch ----------------------------------------------
    printf("HORIPAD for Nintendo Switch (0f0d:00c1)\n");
    {
        Check(ArriveGeneric(1, Info(0x0F0D, 0x00C1, "port:hori"), kHori, "HORIPAD S"), "it is a pad");
        FeedGeneric(1, Press(0));
        Check(Pads().empty(), "not listed before a button goes down on it");
        FeedGeneric(1, Press(1u << 2));
        Check((Poll(false).buttons & 0x1000) != 0, "the first press makes it a pad, and already counts in the menu (A)");
        FeedGeneric(1, Press(0));
        Poll(false);
        std::vector<Pad> p = Pads();
        Check(p.size() == 1 && p[0].kind == Kind::Generic && p[0].player == 1 && p[0].name == "HORIPAD S", "listed as player 1, by its name");
        Check(p.size() == 1 && p[0].mapFrom == kMapBuiltIn, "with its built-in mapping");
        Check(p.size() == 1 && p[0].mapKey == ModelKey(0x0F0D, 0x00C1, 0x0100, kHori), "under its model's key");
        FeedGeneric(1, Press(0)); // the first report: nothing held
        GenericInput in = Press(1u << 2); // button 3: A
        FeedGeneric(1, in);
        std::vector<Live> s = Snapshot(false);
        const Live* l = Find(s, "port:hori");
        Check(l && (l->st.buttons & kEast) && !(l->st.buttons & kSouth), "button 3 is A (the right-hand one)");
        Check(l && (l->menu & mA), "and confirms in the menu (Nintendo letters), whatever swapAB says");
        Check(Active() == "port:hori", "it is the pad in hand");
        Menu m = Poll(false);
        Check((m.buttons & 0x1000) != 0, "the menu gets A");
        FeedGeneric(1, Press(1u << 1));
        m = Poll(false);
        Check((m.buttons & 0x2000) != 0 && !(m.buttons & 0x1000), "button 2 is B");
        FeedGeneric(1, Press(1u << 12));
        Check((Poll(false).buttons & 0x0400) != 0, "button 13 is HOME");
        FeedGeneric(1, Press(1u << 13));
        Check(Poll(false).capture, "button 14 is capture");
        FeedGeneric(1, Press(0, 0));
        s = Snapshot(false);
        l = Find(s, "port:hori");
        Check(l && (l->st.buttons & kUp), "hat 0 is up");
        FeedGeneric(1, Press(0, 3));
        l = Find(s = Snapshot(false), "port:hori");
        Check(l && (l->st.buttons & kRight) && (l->st.buttons & kDown), "hat 3 is down-right");
        in = Press(0);
        in.values[0] = 1.0f, in.values[1] = -1.0f, in.values[2] = -1.0f, in.values[3] = 1.0f; // raw 255, 0, 0, 255
        FeedGeneric(1, in);
        l = Find(s = Snapshot(false), "port:hori");
        Check(l && Near(l->st.lx, 1) && Near(l->st.ly, 1), "the left stick: X right, Y up is positive");
        Check(l && l->st.right && Near(l->st.rx, -1) && Near(l->st.ry, -1), "the right stick is on Z and Rz");
        Clear({1});
        Check(Pads().empty(), "unplugged: gone");
    }

    // ---- an unknown pad: the guess ---------------------------------------------
    printf("unknown 12-button pad with two sticks\n");
    {
        const GenericCaps caps = Caps(12, {uX, uY, uZ, uRz}, false);
        Check(ArriveGeneric(2, Info(0x1234, 0x5678, "port:gen"), caps, "USB Gamepad"), "it is a pad");
        Wake(2);
        std::vector<Pad> p = Pads();
        Check(p.size() == 1 && p[0].mapFrom == kMapGuess, "with a guessed mapping (the page offers to configure it)");
        FeedGeneric(2, Press(0));
        FeedGeneric(2, Press(1u << 0));
        Check((Poll(false).buttons & 0x1000) != 0, "button 1 (the bottom one) confirms");
        FeedGeneric(2, Press(1u << 1));
        Check((Poll(false).buttons & 0x2000) != 0, "button 2 goes back");
        FeedGeneric(2, Press(1u << 9));
        Check((Poll(false).buttons & 0x0010) != 0, "button 10 is +");
        GenericInput in = Press(0);
        in.values[0] = 0.10f; // inside the dead zone (12 %)
        in.values[1] = -0.56f;
        FeedGeneric(2, in);
        const Live* l = Find(Snapshot(false), "port:gen");
        Check(l && Near(l->st.lx, 0) && Near(l->st.ly, 0.5f), "dead zone: 0.10 is nothing, 0.56 up is half way");
        // The user's own mapping for the model: inverted X, a wider dead zone, A on button 4.
        int from;
        PadMap m = DefaultMap(0x1234, 0x5678, caps, from);
        m.invert[aLX] = true;
        m.deadzone = 30;
        m.button[5] = 3, m.button[7] = 1; // East <- button 4, North <- button 2 (swapped)
        m.nintendo = true;                // and East confirms
        SetMap(p[0].mapKey, m);
        in.values[0] = 0.65f, in.values[1] = 0;
        FeedGeneric(2, in);
        l = Find(Snapshot(false), "port:gen");
        Check(l && Near(l->st.lx, -0.5f), "inverted, with the wider dead zone");
        p = Pads();
        Check(p.size() == 1 && p[0].mapFrom == kMapSaved, "the pad now goes by the user's mapping");
        // Unplugged during a press, then plugged in again under another handle.
        FeedGeneric(2, Press(1u << 3));
        Remove(2);
        Check(Poll(false).buttons == 0 && Pads().empty(), "unplugged while held: nothing stays down");
        Check(ArriveGeneric(3, Info(0x1234, 0x5678, "port:gen"), caps, "USB Gamepad"), "plugged in again");
        // A button held when it comes in counts only once let go.
        FeedGeneric(3, Press(1u << 3));
        Check(Poll(false).buttons == 0 && Pads().empty(), "a button held when the pad came does not count (nor make it a pad)");
        FeedGeneric(3, Press(0));
        FeedGeneric(3, Press(1u << 3));
        Check((Poll(false).buttons & 0x1000) != 0, "pressed again: now a pad, and the press counts");
        p = Pads();
        Check(p.size() == 1 && p[0].mapFrom == kMapSaved && p[0].mapKey == ModelKey(0x1234, 0x5678, 0x0100, caps),
              "same model key: the user's mapping applies again");
        FeedGeneric(3, Press(0));
        Poll(false);
        FeedGeneric(3, Press(1u << 3));
        Check((Poll(false).buttons & 0x1000) != 0, "the next press counts (A, by the user's mapping)");
        ResetMap(p[0].mapKey);
        p = Pads();
        Check(p.size() == 1 && p[0].mapFrom == kMapGuess, "restored: the guess again");
        Check(MapKeys().empty(), "and no mapping of the user's is left");
        Clear({3});
    }

    // ---- a stick resting off centre when the pad comes ----------------------------
    printf("phantom axis\n");
    {
        Check(ArriveGeneric(4, Info(0x3333, 0x0001, "port:drift"), Caps(6, {uX, uY}, false), "Drifty"), "a pad");
        GenericInput in = Press(0);
        in.values[0] = -1.0f; // stuck at one end
        FeedGeneric(4, in);
        in.buttons = 1; // a button, so that it is listed
        FeedGeneric(4, in);
        in.buttons = 0;
        FeedGeneric(4, in);
        Check(Pads().size() == 1 && Poll(false).lx == 0, "an axis off centre at arrival does not drive the menu");
        in.values[0] = 0;
        FeedGeneric(4, in);
        in.values[0] = -1.0f;
        FeedGeneric(4, in);
        Check(Poll(false).lx < -0.9f, "after it came back once, it does");
        Clear({4});
    }

    // ---- a pad with a hat ----------------------------------------------------------
    printf("8-button pad with a hat and one stick\n");
    {
        Check(ArriveGeneric(5, Info(0x2345, 0x0001, "port:hat"), Caps(8, {uX, uY}, true), "Twin USB Joystick"), "it is a pad");
        Wake(5);
        FeedGeneric(5, Press(0));
        FeedGeneric(5, Press(0, 6));
        const Live* l = Find(Snapshot(false), "port:hat");
        Check(l && (l->st.buttons & kLeft) && !l->st.right, "hat 6 is left; no right stick");
        Check((Poll(false).buttons & 0x0004) != 0, "the menu goes left");
        Clear({5});
    }

    // ---- two identical pads ---------------------------------------------------------
    printf("two identical pads\n");
    {
        ArriveGeneric(6, Info(0x0F0D, 0x00C1, "port:a"), kHori, "HORIPAD S");
        ArriveGeneric(7, Info(0x0F0D, 0x00C1, "port:b"), kHori, "HORIPAD S");
        Wake(6), Wake(7);
        std::vector<Pad> p = Pads();
        Check(p.size() == 2 && p[0].id == "port:a" && p[1].id == "port:b" && p[0].player == 1 && p[1].player == 2, "both, players 1 and 2");
        Check(p.size() == 2 && p[0].sameIndex == 0 && p[1].sameIndex == 1 && p[0].mapKey == p[1].mapKey, "one model, told apart");
        FeedGeneric(6, Press(0));
        FeedGeneric(7, Press(0));
        FeedGeneric(7, Press(1u << 2));
        Check(Active() == "port:b", "the second is in hand after pressing on it");
        std::vector<Pad> game = ListForGame();
        Check(!game.empty() && game[0].id == "port:b" && game[0].player == 1, "and is player 1 of the game started with it");
        SetOrder({"port:b", "port:a"});
        p = Pads();
        Check(p.size() == 2 && p[0].id == "port:b", "the remembered order names generic pads too");
        SetOrder({});
        SetIgnored({p[0].mapKey});
        Check(Pads().empty(), "ignored model: neither is listed");
        std::vector<RawPad> raw = RawSnapshot();
        Check(raw.size() == 2 && raw[0].ignored, "the configuration page still sees them, as ignored");
        SetIgnored({});
        Check(Pads().size() == 2, "no longer ignored: back");
        Clear({6, 7});
    }

    // ---- beside an XInput pad (issue #18 again) ------------------------------------
    // An Xbox pad on XInput is player 1; a HORIPAD that sends nothing until it is pressed
    // (Windows gives no report at arrival) is pressed once: that press acts in the menu
    // at once, and the pad is player 2, without the order screen.
    printf("a generic pad beside an XInput pad\n");
    {
        SetXInput(0, true, 0, 0, 0);
        Poll(false);
        ArriveGeneric(10, Info(0x0F0D, 0x00C1, "port:hori3"), kHori, "HORIPAD S");
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        FeedGeneric(10, Press(1u << 2)); // its first report: A going down
        Poll(false);
        FeedGeneric(10, Press(0)); // let go: the press counts (a bit that never clears would not)
        const Menu a = Poll(false);
        Check((a.buttons & 0x1000) != 0, "its very first press confirms in the menu");
        std::vector<Pad> p = Pads();
        Check(p.size() == 2 && p[0].id == "xinput:0" && p[0].player == 1 && p[1].id == "port:hori3" && p[1].player == 2,
              "listed as player 2, after the XInput pad");
        Check(Active() == "port:hori3", "and is the pad in hand");
        Check(!(Poll(false).buttons & 0x1000), "once: A is not held after that");
        FeedGeneric(10, Press(0, 4)); // the hat: down
        Check((Poll(false).buttons & 0x0002) != 0, "its arrows move the menu");
        FeedGeneric(10, Press(0));
        // (Not within a tenth of a second of the HORIPAD's press: that would be taken for its echo.)
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        SetXInput(0, true, 0x1000, 0, 0); // the Xbox pad's own press (no HID press before it)
        Check((Poll(false).buttons & 0x1000) != 0, "the Xbox pad still drives the menu too");
        SetXInput(0, true, 0, 0, 0);
        Poll(false);
        p = Pads();
        Check(p.size() == 2, "and stays a pad of its own (not taken for an echo)");
        Clear({10});
    }

    // ---- late first reports that are not presses (review of #18) ----------------------
    printf("late first reports: phantoms, sticks, shadows\n");
    {
        // A receiver whose first report comes late with a bit that never clears.
        ArriveGeneric(20, Info(0x3434, 0xD031, "port:stuck"), Caps(16, {uX, uY, uZ, uRx, uRy, uRz}, false), "Keychron Link");
        // A pad whose stick rests off centre, first heard from late.
        ArriveGeneric(21, Info(0x3333, 0x0002, "port:drift2"), Caps(6, {uX, uY}, false), "Drifty");
        // A pad first used by its stick.
        ArriveGeneric(22, Info(0x2345, 0x0002, "port:stick"), Caps(8, {uX, uY}, true), "Twin USB Joystick");
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        int any = 0;
        for (int i = 0; i < 5; i++) {
            FeedGeneric(20, Press(1u << 5));
            any |= Poll(false).buttons;
        }
        GenericInput d = Press(0);
        d.values[0] = -1.0f;
        for (int i = 0; i < 5; i++) {
            FeedGeneric(21, d);
            const Menu m = Poll(false);
            any |= m.buttons | (m.lx != 0);
        }
        Check(any == 0, "a late stuck bit or resting stick sends nothing to the menu");
        Check(Pads().empty() && Active() != "port:stuck" && Active() != "port:drift2", "nor lists the device");
        GenericInput st = Press(0);
        st.values[0] = -1.0f; // its first report: the stick pushed left
        FeedGeneric(22, st);
        Poll(false);
        st.values[0] = 0;
        FeedGeneric(22, st);
        Check((Poll(false).buttons & 0x0004) != 0, "a first stick push moves the menu (left)");
        std::vector<Pad> p = Pads();
        Check(p.size() == 1 && p[0].id == "port:stick" && Active() == "port:stick", "and lists the pad, in hand");
        st.values[0] = -1.0f;
        FeedGeneric(22, st);
        Check(Poll(false).lx < -0.9f, "the next push drives the menu at once");
        Clear({20, 21, 22});

        // An Xbox pad's HID side, first heard from just after the XInput press, then
        // held longer than the echo window: one press, not two.
        SetXInput(0, true, 0, 0, 0);
        Poll(false);
        ArriveGeneric(23, Info(0x045E, 0x0B12, "port:shadow"), Caps(16, {uX, uY, uRx, uRy}, true), "Controller");
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        int edges = 0;
        bool was = false;
        const auto count = [&](const Menu& m) {
            const bool a = (m.buttons & 0x1000) != 0;
            edges += a && !was;
            was = a;
        };
        for (int round = 0; round < 2; round++) {
            SetXInput(0, true, 0x1000, 0, 0); // A on the slot first...
            count(Poll(false));
            FeedGeneric(23, Press(1u << 0)); // ... its HID side a frame later
            count(Poll(false));
            SetXInput(0, true, 0, 0, 0); // the slot lets go first
            count(Poll(false));
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            FeedGeneric(23, Press(0));
            count(Poll(false));
            count(Poll(false));
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
        Check(edges == 2, "XInput first, its HID side later: each A press confirms once (" + std::to_string(edges) + ")");
        Clear({23});
    }

    // ---- wrapped as an XInput pad by another program ---------------------------------
    printf("a generic pad that also shows up as an XInput slot\n");
    {
        ArriveGeneric(8, Info(0x1234, 0x5678, "port:wrapped"), Caps(12, {uX, uY, uZ, uRz}, false), "USB Gamepad");
        Wake(8);
        SetXInput(0, true, 0, 0, 0);
        FeedGeneric(8, Press(0));
        Poll(false);
        int presses = 0;
        for (int round = 0; round < 3; round++) {
            FeedGeneric(8, Press(1u << 0)); // A on the pad...
            const Menu a = Poll(false);
            SetXInput(0, true, 0x1000, 0, 0); // ... and its echo on the slot
            const Menu b = Poll(false);
            presses += (a.buttons & 0x1000) != 0;
            FeedGeneric(8, Press(0));
            SetXInput(0, true, 0, 0, 0);
            const Menu c = Poll(false);
            Check(!(c.buttons & 0x1000), "let go on both: nothing held");
            (void)b;
        }
        Check(presses == 3, "each press counts");
        std::vector<Pad> p = Pads();
        Check(p.size() == 1 && p[0].id == "port:wrapped", "the slot is the pad's shadow: one pad, not two");
        Clear({8});
    }

    // ---- the menu's remapping on top ---------------------------------------------------
    printf("the menu's remapping applies on top\n");
    {
        ArriveGeneric(9, Info(0x0F0D, 0x00C1, "port:hori2"), kHori, "HORIPAD S");
        Wake(9);
        FeedGeneric(9, Press(0));
        int map[kActions];
        GetRemap(map);
        const int stock[kActions] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
        Check(RemapAssign(map, kConfirm, 6), "confirm put on X");
        SetRemap(map);
        FeedGeneric(9, Press(1u << 3)); // button 4: X
        Check((Poll(false).buttons & 0x1000) != 0, "X on the HORIPAD confirms");
        SetRemap(stock);
        Clear({9});
    }

    printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
