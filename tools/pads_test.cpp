// Exercises src\pads.cpp (report layouts, SDL identifiers, player order, the
// menu's remapping, the readers the test pages use) and src\padcfg.cpp (moving
// the emulators' controller entries; their vibration, keyboard, mouse and
// dead-zone values) without any pad: reports are built here from the
// documented layouts, and the emulator files are copies.
//
//   pads_test.exe [data folder] [work folder]     the checks
//   pads_test.exe probe                           what is connected right now
//
// The data folder (default: data) is only read: the settings files of the six
// emulators under it are copied into the work folder (default
// build\pads_test) and changed there. Without it those checks are skipped;
// the ones on the pad in hand and on entries made for a pad the file does not
// know write their own files and always run.
// `probe` sends nothing to any device.
#include "../src/padcfg.h"
#include "../src/pads.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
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

bool Slurp(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
    out.clear();
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) out.append(buf, n);
    fclose(f);
    return true;
}

bool Exists(const std::wstring& p) {
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::vector<std::string> Lines(const std::string& t) {
    std::vector<std::string> out;
    for (size_t at = 0; at < t.size();) {
        size_t end = t.find('\n', at);
        if (end == std::string::npos) end = t.size() - 1;
        out.push_back(t.substr(at, end - at + 1));
        at = end + 1;
    }
    return out;
}

size_t BytesDiffering(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return static_cast<size_t>(-1);
    size_t n = 0;
    for (size_t i = 0; i < a.size(); i++) n += a[i] != b[i];
    return n;
}

struct Report {
    uint8_t b[78] = {};
    size_t n;
    Report(size_t size, uint8_t id) : n(size) { b[0] = id; }
};

bool Near(float a, float b) {
    return fabsf(a - b) < 0.05f;
}

// ---- report layouts -----------------------------------------------------------

void TestReports() {
    printf("report layouts\n");
    State s;
    {
        Report r(64, 0x01); // DualSense on USB
        r.b[1] = 0x00, r.b[2] = 0x80, r.b[8] = 0x08 | 0x20, r.b[9] = 0x03, r.b[10] = 0x01 | 0x04, r.b[53] = 0x18;
        Check(Parse(Kind::DualSense, Link::Usb, r.b, r.n, s), "DualSense USB report is read");
        Check(s.buttons == (kSouth | kL | kR | kHome | kCapture), "DualSense USB: cross, L1, R1, PS, microphone");
        Check(Near(s.lx, -1) && Near(s.ly, 0), "DualSense USB: stick fully left");
        Check(s.battery == 85 && s.charging, "DualSense USB: battery 85 %, charging");
    }
    {
        Report r(78, 0x31); // DualSense on Bluetooth, full report
        r.b[2] = 0x80, r.b[3] = 0x00, r.b[9] = 0x00 | 0x40, r.b[10] = 0x20, r.b[54] = 0x05;
        Check(Parse(Kind::DualSense, Link::Bluetooth, r.b, r.n, s), "DualSense Bluetooth full report is read");
        Check(s.buttons == (kUp | kEast | kPlus), "DualSense Bluetooth: up, circle, Options");
        Check(Near(s.ly, 1), "DualSense Bluetooth: stick fully up");
        Check(s.battery == 55 && !s.charging, "DualSense Bluetooth: battery 55 %");
        Check(!Parse(Kind::DualSense, Link::Usb, r.b, r.n, s), "a Bluetooth report is not taken for a USB one");
    }
    {
        Report r(78, 0x01); // DualSense on Bluetooth, the short report (padded by Windows to the longest)
        r.b[1] = 0x80, r.b[2] = 0x80, r.b[5] = 0x04 | 0x80, r.b[6] = 0x10, r.b[7] = 0x01 | 0xFC;
        Check(Parse(Kind::DualSense, Link::Bluetooth, r.b, r.n, s), "DualSense Bluetooth short report is read");
        Check(s.buttons == (kDown | kNorth | kMinus | kHome), "DualSense short: down, triangle, Create, PS (counter bits ignored)");
        Check(s.battery == -1, "DualSense short: no battery");
    }
    {
        Report r(64, 0x01); // DualShock 4 on USB
        r.b[1] = 0xFF, r.b[2] = 0x80, r.b[5] = 0x08 | 0x10, r.b[6] = 0x20, r.b[7] = 0x01, r.b[30] = 0x1B;
        Check(Parse(Kind::DualShock4, Link::Usb, r.b, r.n, s), "DualShock 4 USB report is read");
        Check(s.buttons == (kWest | kPlus | kHome), "DualShock 4 USB: square, Options, PS");
        Check(Near(s.lx, 1), "DualShock 4 USB: stick fully right");
        Check(s.battery == 100 && s.charging, "DualShock 4 USB: full, on the cable");
    }
    {
        Report r(78, 0x11); // DualShock 4 on Bluetooth, full report
        r.b[1] = 0xC0, r.b[3] = 0x80, r.b[4] = 0x80, r.b[7] = 0x06 | 0x20, r.b[8] = 0x01 | 0x02, r.b[32] = 0x05;
        Check(Parse(Kind::DualShock4, Link::Bluetooth, r.b, r.n, s), "DualShock 4 Bluetooth full report is read");
        Check(s.buttons == (kLeft | kSouth | kL | kR), "DualShock 4 Bluetooth: left, cross, L1, R1");
        Check(s.battery == 55 && !s.charging, "DualShock 4 Bluetooth: battery 55 %");
        Report q(78, 0x01); // and its short report
        q.b[1] = 0x80, q.b[2] = 0xFF, q.b[5] = 0x08 | 0x40, q.b[30] = 0x1B;
        Check(Parse(Kind::DualShock4, Link::Bluetooth, q.b, q.n, s), "DualShock 4 Bluetooth short report is read");
        Check(s.buttons == kEast && Near(s.ly, -1) && s.battery == -1, "DualShock 4 short: circle, stick down, no battery");
        Report bad(78, 0x05);
        Check(!Parse(Kind::DualShock4, Link::Bluetooth, bad.b, bad.n, s), "another report number is refused");
    }
    {
        Report r(12, 0x3F); // Switch Pro Controller, short report
        r.b[1] = 0x02 | 0x10 | 0x20, r.b[2] = 0x10 | 0x20, r.b[3] = 2;
        r.b[4] = 0x00, r.b[5] = 0x80, r.b[6] = 0x00, r.b[7] = 0x00;
        Check(Parse(Kind::SwitchPro, Link::Bluetooth, r.b, r.n, s), "Pro Controller short report is read");
        Check(s.buttons == (kEast | kL | kR | kHome | kCapture | kRight), "Pro short: A, L, R, HOME, capture, right");
        Check(Near(s.lx, 0) && Near(s.ly, 1), "Pro short: stick fully up");
    }
    {
        Report r(49, 0x30); // Switch Pro Controller, full report
        r.b[2] = 0x90, r.b[3] = 0x08 | 0x40, r.b[4] = 0x02 | 0x20, r.b[5] = 0x02 | 0x40;
        const int x = 2048, y = 3500;
        r.b[6] = x & 0xFF, r.b[7] = static_cast<uint8_t>((x >> 8) | ((y & 0x0F) << 4)), r.b[8] = static_cast<uint8_t>(y >> 4);
        Check(Parse(Kind::SwitchPro, Link::Usb, r.b, r.n, s), "Pro Controller full report is read");
        Check(s.buttons == (kEast | kR | kPlus | kCapture | kUp | kL), "Pro full: A, R, +, capture, up, L");
        Check(Near(s.lx, 0) && Near(s.ly, 1), "Pro full: stick fully up");
        Check(s.battery == 100 && s.charging, "Pro full: battery full, charging");
    }
    {
        Report r(12, 0x3F); // left Joy-Con, short report (laid out for the sideways hold)
        r.b[1] = 0x01, r.b[2] = 0x01, r.b[3] = 0;
        Check(Parse(Kind::JoyConL, Link::Bluetooth, r.b, r.n, s), "left Joy-Con short report is read");
        Check(s.buttons == (kLeft | kMinus) && Near(s.lx, 1) && Near(s.ly, 0), "left Joy-Con short, upright: left arrow, -, stick right");
        State side = Sideways(Kind::JoyConL, s);
        Check(side.buttons == (kSouth | kPlus) && Near(side.ly, 1), "left Joy-Con sideways: bottom button, +, stick up");
        r.b[1] = 0x10 | 0x20, r.b[2] = 0, r.b[3] = 8;
        Parse(Kind::JoyConL, Link::Bluetooth, r.b, r.n, s);
        Check(Sideways(Kind::JoyConL, s).buttons == (kL | kR), "left Joy-Con sideways: SL and SR are L and R");
    }
    {
        Report r(12, 0x3F); // right Joy-Con, short report
        r.b[1] = 0x01, r.b[2] = 0x10 | 0x40, r.b[3] = 2;
        Check(Parse(Kind::JoyConR, Link::Bluetooth, r.b, r.n, s), "right Joy-Con short report is read");
        Check(s.buttons == (kEast | kHome | kR) && Near(s.ly, 1), "right Joy-Con short, upright: A, HOME, R, stick up");
        State side = Sideways(Kind::JoyConR, s);
        Check(side.buttons == (kSouth | kHome) && Near(side.lx, 1), "right Joy-Con sideways: bottom button, HOME, stick right");
    }
    {
        Report r(49, 0x30); // Joy-Con, full report
        r.b[2] = 0x40, r.b[4] = 0x01, r.b[5] = 0x08 | 0x10 | 0x20 | 0x40;
        r.b[6] = 0x00, r.b[7] = 0x08, r.b[8] = 0x80; // x 2048, y 2048
        Check(Parse(Kind::JoyConL, Link::Bluetooth, r.b, r.n, s), "left Joy-Con full report is read");
        Check(s.buttons == (kLeft | kSL | kSR | kL | kMinus), "left Joy-Con full: left arrow, SL, SR, L, -");
        Check(s.battery == 50, "left Joy-Con full: battery half");
        Check(Sideways(Kind::JoyConL, s).buttons == (kSouth | kL | kR | kPlus), "left Joy-Con full, sideways");
        Report q(49, 0x30);
        q.b[3] = 0x08 | 0x80, q.b[4] = 0x02 | 0x10;
        const int x = 3500, y = 2048;
        q.b[9] = x & 0xFF, q.b[10] = static_cast<uint8_t>((x >> 8) | ((y & 0x0F) << 4)), q.b[11] = static_cast<uint8_t>(y >> 4);
        Check(Parse(Kind::JoyConR, Link::Bluetooth, q.b, q.n, s), "right Joy-Con full report is read");
        Check(s.buttons == (kEast | kZR | kPlus | kHome) && Near(s.lx, 1), "right Joy-Con full: A, ZR, +, HOME, its stick right");
    }
    // Right stick, triggers and stick clicks (what the test and calibration pages show).
    {
        Report r(64, 0x01); // DualSense on USB: x, y, x, y, L2, R2, counter, buttons
        r.b[1] = r.b[2] = 0x80, r.b[3] = 0xFF, r.b[4] = 0x00, r.b[5] = 0xFF, r.b[6] = 0x40, r.b[8] = 0x08, r.b[9] = 0x04 | 0x40 | 0x80;
        Parse(Kind::DualSense, Link::Usb, r.b, r.n, s);
        Check(s.right && Near(s.rx, 1) && Near(s.ry, 1), "DualSense USB: right stick fully right and up");
        Check(s.analog && Near(s.lt, 1) && Near(s.rt, 0.25f), "DualSense USB: L2 fully in, R2 a quarter");
        Check(s.buttons == (kZL | kLS | kRS), "DualSense USB: L2 as a button, both sticks pressed in");
        Report q(78, 0x01); // its short Bluetooth report: x, y, x, y, three button bytes, L2, R2
        q.b[1] = q.b[2] = 0x80, q.b[3] = 0x00, q.b[4] = 0x80, q.b[5] = 0x08, q.b[6] = 0x80, q.b[8] = 0x80, q.b[9] = 0xFF;
        Parse(Kind::DualSense, Link::Bluetooth, q.b, q.n, s);
        Check(Near(s.rx, -1) && Near(s.ry, 0) && Near(s.lt, 0.5f) && Near(s.rt, 1) && s.buttons == kRS,
              "DualSense short: right stick left, L2 half, R2 full, R3");
    }
    {
        Report r(64, 0x01); // DualShock 4 on USB: x, y, x, y, three button bytes, L2, R2
        r.b[1] = r.b[2] = 0x80, r.b[3] = 0x80, r.b[4] = 0xFF, r.b[5] = 0x08, r.b[6] = 0x40, r.b[8] = 0x33, r.b[9] = 0xCC;
        Parse(Kind::DualShock4, Link::Usb, r.b, r.n, s);
        Check(s.right && Near(s.rx, 0) && Near(s.ry, -1) && Near(s.lt, 0.2f) && Near(s.rt, 0.8f) && s.buttons == kLS,
              "DualShock 4 USB: right stick down, L2 a fifth, R2 four fifths, L3");
        Report q(78, 0x11); // Bluetooth, full report (two bytes more in front)
        q.b[1] = 0xC0, q.b[3] = q.b[4] = 0x80, q.b[5] = 0xFF, q.b[6] = 0x80, q.b[7] = 0x08, q.b[10] = 0xFF;
        Parse(Kind::DualShock4, Link::Bluetooth, q.b, q.n, s);
        Check(Near(s.rx, 1) && Near(s.lt, 1) && Near(s.rt, 0), "DualShock 4 Bluetooth: right stick right, L2 full");
    }
    {
        Report r(49, 0x30); // Switch Pro Controller, full report: left stick in bytes 6-8, right in 9-11
        const int lx = 2048, ly = 2048, rx = 600, ry = 2048;
        r.b[4] = 0x04 | 0x08;
        r.b[6] = lx & 0xFF, r.b[7] = static_cast<uint8_t>((lx >> 8) | ((ly & 0x0F) << 4)), r.b[8] = static_cast<uint8_t>(ly >> 4);
        r.b[9] = rx & 0xFF, r.b[10] = static_cast<uint8_t>((rx >> 8) | ((ry & 0x0F) << 4)), r.b[11] = static_cast<uint8_t>(ry >> 4);
        Parse(Kind::SwitchPro, Link::Usb, r.b, r.n, s);
        Check(s.right && Near(s.lx, 0) && Near(s.rx, -1) && Near(s.ry, 0), "Pro full: right stick fully left, left one at rest");
        Check(s.buttons == (kLS | kRS) && !s.analog, "Pro full: both sticks pressed in; its ZL and ZR are plain buttons");
        Report q(12, 0x3F); // short report: four 16-bit numbers after the hat
        q.b[2] = 0x04 | 0x08, q.b[3] = 8, q.b[5] = q.b[7] = 0x80, q.b[8] = 0xFF, q.b[9] = 0xFF, q.b[11] = 0x80;
        Parse(Kind::SwitchPro, Link::Bluetooth, q.b, q.n, s);
        Check(s.right && Near(s.rx, 1) && Near(s.ry, 0) && s.buttons == (kLS | kRS), "Pro short: right stick right, both sticks pressed in");
        Report j(49, 0x30); // right Joy-Con: its stick pressed in
        j.b[4] = 0x04, j.b[9] = 0x00, j.b[10] = 0x08, j.b[11] = 0x80;
        Parse(Kind::JoyConR, Link::Bluetooth, j.b, j.n, s);
        Check(s.buttons == kRS && !s.right, "right Joy-Con full: stick pressed in (one stick only)");
        Check(Sideways(Kind::JoyConR, s).buttons == kLS, "right Joy-Con sideways: that stick is the pad's only one");
    }
    Kind k;
    Check(Known(0x054C, 0x0CE6, k) && k == Kind::DualSense && Known(0x057E, 0x2009, k) && k == Kind::SwitchPro,
          "vendor and product numbers are recognised");
    Check(!Known(0x3434, 0x0100, k) && !Known(0x045E, 0x028E, k), "other HID joysticks are not");
}

// ---- SDL identifiers ----------------------------------------------------------

void TestIds(const std::wstring& data) {
    printf("SDL identifiers\n");
    Check(SdlCrc16("DualSense Wireless Controller") == 0x5657, "CRC of the DualSense's SDL name is 5657");
    uint8_t usb[16], other[16];
    SdlGuid(0x054C, 0x0CE6, 0x0100, SdlName(Kind::DualSense, 0x0CE6), usb);
    SdlGuid(0x054C, 0x0CE6, 0x0000, SdlName(Kind::DualSense, 0x0CE6), other);
    std::string ryu, ini;
    if (!Exists(data)) return; // (said once, further down)
    if (Slurp(data + L"\\ryujinx\\Config.json", ryu)) {
        // The owner's own entry: the id of the first SDL pad in input_config.
        size_t at = ryu.find("\"backend\": \"GamepadSDL2\"");
        at = at == std::string::npos ? at : ryu.find("\"id\": \"", at);
        std::string id = at == std::string::npos ? "" : ryu.substr(at + 7, ryu.find('"', at + 7) - at - 7);
        printf("  Ryujinx file has   %s\n  derived (version 0100) %s\n", id.c_str(), RyujinxId(usb, 0).c_str());
        Check(!id.empty() && id == RyujinxId(usb, 0), "derivation reproduces the id in the owner's Ryujinx settings");
    } else {
        Check(false, "data\\ryujinx\\Config.json could not be read");
    }
    if (Slurp(data + L"\\citron\\config\\qt-config.ini", ini)) {
        Check(ini.find("player_1_button_a=\"engine:sdl,port:0,guid:" + YuzuGuid(usb) + ",") != std::string::npos,
              "derivation (version 0100) reproduces Citron's player 2 identifier");
        Check(ini.find("player_0_button_a=\"engine:sdl,port:0,guid:" + YuzuGuid(other) + ",") != std::string::npos,
              "derivation (version 0000) reproduces Citron's player 1 identifier");
    } else {
        Check(false, "data\\citron\\config\\qt-config.ini could not be read");
    }
}

// ---- connected pads, order, merging ---------------------------------------------

void Press(uint64_t handle, Kind kind, uint32_t buttons) {
    // Reports that Parse turns into exactly these buttons.
    if (kind == Kind::DualSense) {
        Report r(64, 0x01);
        r.b[1] = r.b[2] = 0x80;
        r.b[8] = 0x08 | ((buttons & kSouth) ? 0x20 : 0) | ((buttons & kEast) ? 0x40 : 0) | ((buttons & kNorth) ? 0x80 : 0) |
                 ((buttons & kWest) ? 0x10 : 0);
        r.b[9] = ((buttons & kL) ? 0x01 : 0) | ((buttons & kR) ? 0x02 : 0) | ((buttons & kZL) ? 0x04 : 0);
        r.b[10] = ((buttons & kHome) ? 0x01 : 0) | ((buttons & kCapture) ? 0x04 : 0);
        Feed(handle, r.b, r.n);
    } else {
        Report r(12, 0x3F);
        r.b[5] = r.b[7] = 0x80;
        r.b[3] = 8;
        if (kind == Kind::SwitchPro) {
            r.b[1] = ((buttons & kEast) ? 0x02 : 0) | ((buttons & kSouth) ? 0x01 : 0) | ((buttons & kL) ? 0x10 : 0) | ((buttons & kR) ? 0x20 : 0);
        } else {
            r.b[1] = ((buttons & kSL) ? 0x10 : 0) | ((buttons & kSR) ? 0x20 : 0);
            r.b[2] = (buttons & (kL | kR)) ? 0x40 : 0;
        }
        Feed(handle, r.b, r.n);
    }
}

void TestOrder() {
    printf("connected pads and their order\n");
    DeviceInfo ds, pro, jl, jr;
    ds.kind = Kind::DualSense, ds.link = Link::Usb, ds.vendor = 0x054C, ds.product = 0x0CE6, ds.version = 0x0100, ds.id = "mac:aa";
    pro.kind = Kind::SwitchPro, pro.link = Link::Bluetooth, pro.vendor = 0x057E, pro.product = 0x2009, pro.id = "mac:bb";
    jl.kind = Kind::JoyConL, jl.link = Link::Bluetooth, jl.vendor = 0x057E, jl.product = 0x2006, jl.id = "mac:cc";
    jr.kind = Kind::JoyConR, jr.link = Link::Bluetooth, jr.vendor = 0x057E, jr.product = 0x2007, jr.id = "mac:dd";

    std::vector<Pad> l = List();
    Check(l.size() == 1 && l[0].kind == Kind::Keyboard && l[0].player == 1, "no pad: the keyboard is player 1");
    Arrive(1, ds);
    Arrive(2, pro);
    l = List();
    Check(l.size() == 3 && l[0].id == "mac:aa" && l[0].player == 1 && l[1].id == "mac:bb" && l[1].player == 2 && l[2].player == 0,
          "pads are numbered as they connect; the keyboard then has no number");
    SetOrder({"mac:bb", "keyboard"});
    l = List();
    Check(l[0].id == "mac:bb" && l[0].player == 1 && l[1].id == "mac:aa" && l[1].player == 3 && l[2].player == 2,
          "a remembered order wins: Pro 1, keyboard 2, the DualSense after them");
    Remove(2);
    l = List();
    Check(l.size() == 2 && l[0].id == "mac:aa" && l[0].player == 2 && l[1].player == 1, "with the Pro gone the keyboard is 1, DualSense 2");
    Arrive(2, pro);
    Check(List()[0].id == "mac:bb", "the same pad coming back gets its place back");
    Check(SplitOrder(JoinOrder({"a", "pair:b+c"})) == std::vector<std::string>({"a", "pair:b+c"}), "the order survives being stored as text");

    // L+R on the order screen.
    std::string id;
    Listen(true);
    Press(1, Kind::DualSense, kL);
    Check(!TakeChord(id), "L alone is not a choice");
    Press(1, Kind::DualSense, kL | kR);
    Check(TakeChord(id) && id == "mac:aa", "L+R on the DualSense picks it");
    Press(1, Kind::DualSense, kL | kR);
    Check(!TakeChord(id), "holding L+R picks it once");
    Check(HoldingShoulder(), "a pad holding L or R is noticed");
    Press(1, Kind::DualSense, 0);
    SetXInput(0, true, 0, 0, 0);
    SetXInput(0, true, 0x0300, 0, 0);
    Check(TakeChord(id) && id == "xinput:0", "L+R on an XInput pad picks it");
    SetXInput(0, false, 0, 0, 0);

    // Joy-Con: together by default, apart or together as the players press.
    Arrive(3, jl);
    Arrive(4, jr);
    SetOrder({});
    l = List();
    Check(l.size() == 4 && l[2].kind == Kind::JoyConPair && l[2].id == "pair:mac:cc+mac:dd", "a left and a right Joy-Con are one pad");
    Press(3, Kind::JoyConL, kSL | kSR);
    Check(TakeChord(id) && id == "mac:cc", "SL+SR on the left Joy-Con picks it alone");
    l = List();
    Check(l.size() == 5 && l[2].kind == Kind::JoyConL && l[3].kind == Kind::JoyConR, "then the two are separate pads");
    Press(3, Kind::JoyConL, kL);
    Press(4, Kind::JoyConR, kR);
    Check(TakeChord(id) && id == "pair:mac:cc+mac:dd", "L on the left and R on the right picks them as a pair");
    Check(List().size() == 4, "and they are one pad again");
    Press(3, Kind::JoyConL, 0);
    Press(4, Kind::JoyConR, 0);
    Listen(false);
    Remove(3);
    Remove(4);

    // Merging for the menu.
    Poll(false);
    Press(2, Kind::SwitchPro, kEast);
    Menu m = Poll(false);
    Check(m.buttons == 0x1000, "Nintendo pad: its A (right-hand button) is the app's A");
    Press(2, Kind::SwitchPro, 0);
    Poll(true);
    Press(2, Kind::SwitchPro, kEast);
    m = Poll(true);
    Check(m.buttons == 0x2000, "with A/B swapped, a Nintendo pad's A is still the app's A (sent as XInput B, which the app turns back)");
    Press(2, Kind::SwitchPro, 0);
    Press(1, Kind::DualSense, kSouth);
    Check(Poll(false).buttons == 0x1000, "DualSense: cross is XInput A, left to the swap setting like an Xbox pad");
    // The same press arriving again through an XInput wrapper.
    SetXInput(0, true, 0x1000, 0, 0);
    m = Poll(false);
    Check(m.buttons == 0x1000, "wrapped pad: still one A");
    Press(1, Kind::DualSense, 0);
    m = Poll(false);
    Check(m.buttons == 0, "wrapped pad: the wrapper's copy of the press never counts, even after the pad let go");
    SetXInput(0, true, 0, 0, 0);
    Poll(false);
    SetXInput(0, true, 0x0001, 0, 0);
    Check(Poll(false).buttons == 0x0001, "directions from the wrapper pass (held from both is one direction)");
    SetXInput(0, false, 0, 0, 0);
    Sleep(150);
    SetXInput(1, true, 0x2000, 0, 0);
    Check(Poll(false).buttons == 0x2000, "an XInput pad pressed on its own acts");
    SetXInput(1, false, 0, 0, 0);
    // A press shorter than a frame, and HOME / capture.
    Poll(false);
    Press(1, Kind::DualSense, kHome | kCapture);
    Press(1, Kind::DualSense, 0);
    m = Poll(false);
    Check((m.buttons & 0x0400) && m.capture, "a press and release between two frames is still seen (HOME, capture)");
    m = Poll(false);
    Check(m.buttons == 0 && !m.capture, "and only once");
    Remove(1);
    Remove(2);
}

// ---- remapping, and pages that read the pads themselves ---------------------------

void TestRemap() {
    printf("remapping the menu's buttons\n");
    DeviceInfo ds, pro;
    ds.kind = Kind::DualSense, ds.link = Link::Usb, ds.vendor = 0x054C, ds.product = 0x0CE6, ds.version = 0x0100, ds.id = "mac:aa";
    pro.kind = Kind::SwitchPro, pro.link = Link::Bluetooth, pro.vendor = 0x057E, pro.product = 0x2009, pro.id = "mac:bb";
    Arrive(1, ds);
    Arrive(2, pro);
    const uint16_t xA = 0x1000, xB = 0x2000, xX = 0x4000, xL = 0x0100;
    const int bA = 4, bX = 6, bY = 7, bL = 10, bHome = 12, bCapture = 13, bZL = 14;
    const int aX = 6, aY = 7, aL = 10, aCapture = 13;
    int map[kActions], stock[kActions];
    GetRemap(stock);
    Check(RemapValid(stock) && RemapText(stock) == "0,1,2,3,4,5,6,7,8,9,10,11,12,13", "the stock mapping: each action on its own button");

    // The rules.
    std::copy(stock, stock + kActions, map);
    Check(RemapAssign(map, kConfirm, bX) && map[kConfirm] == bX && map[aX] == bA, "confirm moved to X: X's action takes A (a swap)");
    Check(RemapValid(map), "... and the result is a valid mapping");
    Check(!RemapAssign(map, kConfirm, bZL) && map[kConfirm] == bX, "confirm on ZL (not on every pad) is refused, nothing changes");
    Check(!RemapAssign(map, kBack, bHome) && !RemapAssign(map, kBack, bCapture), "back on HOME or on capture is refused");
    Check(RemapAssign(map, aL, bZL) && map[aL] == bZL, "another action may go to ZL");
    Check(!RemapAssign(map, aL, map[kBack]) && map[aL] == bZL, "... but may not push back onto ZL by taking its button");
    Check(RemapAssign(map, kBack, bL), "back can take the button L left free");
    int twice[kActions];
    std::copy(stock, stock + kActions, twice);
    twice[aY] = bX;
    Check(!RemapValid(twice), "two actions on one button are not a valid mapping");
    int parsed[kActions];
    Check(RemapParse(RemapText(map), parsed) && std::equal(map, map + kActions, parsed), "a mapping survives being stored as text");
    Check(!RemapParse("4,4,4", parsed) && !RemapParse("0,1,2,3,14,5,6,7,8,9,10,11,12,13", parsed) && !RemapParse("", parsed),
          "text that is not a valid mapping is refused (short, confirm on ZL, empty)");

    // What Poll hands the menu. map: confirm on X, X's action on A, back on L, L's action on ZL.
    SetRemap(map);
    Poll(false);
    Sleep(150); // (clear of the rule that drops an XInput copy of a press made just before)
    Press(1, Kind::DualSense, kWest); // square = X on a DualSense
    Check(Poll(false).buttons == xA, "remapped: X confirms (DualSense square)");
    Press(1, Kind::DualSense, kSouth);
    Check(Poll(false).buttons == xX, "remapped: A does what X did");
    Press(1, Kind::DualSense, kL);
    Check(Poll(false).buttons == xB, "remapped: L goes back");
    Press(1, Kind::DualSense, kZL);
    Check(Poll(false).buttons == xL, "remapped: ZL turns the page as L did");
    Press(1, Kind::DualSense, 0);
    Poll(false);
    Sleep(150);
    SetXInput(0, true, 0x4000, 0, 0); // an Xbox pad's X
    Check(Poll(false).buttons == xA, "remapped: an XInput pad's X confirms too");
    SetXInput(0, true, 0, 0, 0);
    SetXInputMore(0, 0, 0, 1.0f, 0);
    Check(Poll(false).buttons == xL, "remapped: an XInput pad's left trigger is ZL");
    SetXInput(0, false, 0, 0, 0);
    Poll(false);
    // "Intercambiar A y B" keeps its meaning: it decides which button is called A.
    Press(1, Kind::DualSense, kNorth); // triangle: X once A and B (and X and Y) are the console's way round
    Check(Poll(true).buttons == xB, "with A/B swapped, the button now called X confirms (sent as XInput B, which the app turns back)");
    Press(1, Kind::DualSense, 0);
    Poll(true);
    // Capture and HOME as actions.
    std::copy(stock, stock + kActions, map);
    Check(RemapAssign(map, aCapture, bY), "capture moved to Y");
    SetRemap(map);
    Press(1, Kind::DualSense, kNorth);
    Menu m = Poll(false);
    Check(m.capture && m.buttons == 0, "remapped: Y takes the picture and does nothing else");
    m = Poll(false);
    Check(!m.capture, "... once per press");
    Press(1, Kind::DualSense, 0);
    Poll(false);
    int bad[kActions] = {0, 1, 2, 3, 14, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    SetRemap(bad);
    GetRemap(parsed);
    Check(std::equal(map, map + kActions, parsed), "an invalid mapping handed to the pads is ignored");
    SetRemap(stock);

    // A page that reads the pads itself.
    Press(2, Kind::SwitchPro, kEast | kL);
    std::vector<Live> live = Snapshot(false);
    Check(live.size() == 2 && live[1].pad.id == "mac:bb" && live[1].st.buttons == (kEast | kL) && live[1].menu == (mA | mL),
          "snapshot: the Pro Controller holds A and L, under the menu's names too");
    Check(live[0].pad.player == 1 && live[1].pad.player == 2, "snapshot: pads carry their player numbers");
    Press(2, Kind::SwitchPro, 0);
    Poll(false);
    Press(1, Kind::DualSense, kSouth);
    Press(1, Kind::DualSense, 0);
    live = Snapshot(false);
    Check(live[0].st.buttons == kSouth && live[0].menu == mA, "snapshot: a press and release between two frames is still shown");
    Check(Snapshot(false)[0].st.buttons == 0, "... once");
    Check(Snapshot(true)[0].menu == 0 && Poll(false).buttons == xA, "the menu still gets that press: the two readers do not take from each other");
    Poll(false);
    Hush();
    Press(1, Kind::DualSense, kEast);
    Check(Poll(false).buttons == 0, "hushed: the menu gets nothing while a page has every button under test");
    Check(Snapshot(false)[0].st.buttons == kEast, "... and the page sees the button");
    Sleep(300);
    Check(Poll(false).buttons == 0, "after the hush a button still held from the page does not act");
    Press(1, Kind::DualSense, 0);
    Poll(false);
    Press(1, Kind::DualSense, kEast);
    Check(Poll(false).buttons == xB, "once let go and pressed again it does");
    Press(1, Kind::DualSense, 0);
    Poll(false);

    // HOME held.
    Press(1, Kind::DualSense, kHome);
    Check((Poll(false).buttons & 0x0400) && !TakeHomeHold(), "HOME pressed: acts at once, not yet a hold");
    Sleep(1050);
    Poll(false);
    Check(TakeHomeHold(), "HOME kept down for a second is a hold");
    Poll(false);
    Check(!TakeHomeHold(), "... reported once");
    Press(1, Kind::DualSense, 0);
    Poll(false);

    Check(!ProWired(), "the wake-up for a Pro Controller on a cable is off unless asked for (the console's default)");
    Remove(1);
    Remove(2);
}

// ---- the emulators' files -------------------------------------------------------

padcfg::Want Sdl(int player, uint16_t version, bool bluetooth = false, uint16_t product = 0x0CE6, uint16_t vendor = 0x054C) {
    padcfg::Want w;
    w.player = player;
    w.what = padcfg::Want::What::Sdl;
    SdlGuid(vendor, product, version, vendor == 0x054C ? "DualSense Wireless Controller" : nullptr, w.guid);
    w.crcKnown = vendor == 0x054C;
    w.bluetooth = bluetooth;
    return w;
}

padcfg::Want Keyboard(int player) {
    padcfg::Want w;
    w.player = player;
    w.what = padcfg::Want::What::Keyboard;
    return w;
}

void TestRyujinx(const std::wstring& src, const std::wstring& work) {
    printf("Ryujinx family (Config.json)\n");
    const std::wstring file = work + L"\\Config.json", backup = file + L".dockside-backup";
    DeleteFileW(backup.c_str());
    std::string original, now;
    if (!CopyFileW(src.c_str(), file.c_str(), FALSE) || !Slurp(file, original)) return Check(false, "copying Config.json");

    // The owner's file: keyboard player 1, DualSense (USB identifier) player 2.
    padcfg::Result r = padcfg::ApplyRyujinx(file, {Sdl(1, 0x0001, false, 0x2009, 0x057E)});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1} && now == original && !Exists(backup),
          "a pad the file has no entry for, and none to copy (a Pro Controller): reported, file and folder untouched");
    r = padcfg::ApplyRyujinx(file, {Sdl(1, 0x0100)}, true);
    Slurp(file, now);
    Check(r.ok && r.changed && now == original && !Exists(backup), "checking only writes nothing");

    r = padcfg::ApplyRyujinx(file, {Sdl(1, 0x0100)});
    Slurp(file, now);
    Check(r.ok && r.changed && r.missing.empty(), "DualSense as player 1: written");
    Check(BytesDiffering(original, now) == 2, "exactly two bytes differ (the digits of two player_index values)");
    Check(now.find("\"id\": \"0-56570003-054c-0000-e60c-000000016800\",\r\n      \"controller_type\": \"ProController\",\r\n      \"player_index\": \"Player1\"") != std::string::npos ||
          now.find("\"id\": \"0-56570003-054c-0000-e60c-000000016800\",\n      \"controller_type\": \"ProController\",\n      \"player_index\": \"Player1\"") != std::string::npos,
          "the DualSense entry now says Player1");
    Check(now.find("\"id\": \"0\",") != std::string::npos && now.find("\"player_index\": \"Player2\"") != std::string::npos, "the keyboard entry took Player2");
    std::string kept;
    Check(Slurp(backup, kept) && kept == original, "the backup holds the file as it was");
    r = padcfg::ApplyRyujinx(file, {Sdl(1, 0x0100)});
    Check(r.ok && !r.changed, "asking for what is already there writes nothing");

    r = padcfg::ApplyRyujinx(file, {Keyboard(1)}); // the pad was switched off: keyboard is player 1 again
    Slurp(file, now);
    Check(r.ok && r.changed && now == original, "the opposite change gives the original file back, byte for byte");
    r = padcfg::ApplyRyujinx(file, {Keyboard(1), Sdl(2, 0x0100)});
    Check(r.ok && !r.changed, "keyboard 1 + DualSense 2 is what the file says: nothing to do");

    // A Ryubing-style id (name CRC cleared) is the same pad; an SDL 3 entry
    // with the USB bus is not a Bluetooth pad.
    std::string edited = original;
    const size_t at = edited.find("0-56570003");
    if (at != std::string::npos) edited.replace(at, 10, "0-00000003");
    FILE* f = nullptr;
    if (!_wfopen_s(&f, file.c_str(), L"wb") && f) fwrite(edited.data(), 1, edited.size(), f), fclose(f);
    r = padcfg::ApplyRyujinx(file, {Sdl(1, 0x0100)}, true);
    Check(r.ok && r.changed && r.missing.empty(), "an id with the name part cleared (Ryubing) is recognised");
    const size_t be = edited.find("GamepadSDL2");
    if (be != std::string::npos) edited.replace(be, 11, "GamepadSDL3");
    if (!_wfopen_s(&f, file.c_str(), L"wb") && f) fwrite(edited.data(), 1, edited.size(), f), fclose(f);
    r = padcfg::ApplyRyujinx(file, {Sdl(1, 0x0100, true)}, true);
    Check(r.ok && r.changed && r.made == 1 && r.missing.empty(), "SDL 3 entry made over USB, pad now on Bluetooth: not taken for it, a copy would be made");
    r = padcfg::ApplyRyujinx(file, {Sdl(1, 0x0100, false)}, true);
    Check(r.ok && r.changed, "SDL 3 entry made over USB, pad on USB: recognised");
}

// Every line that differs between a and b belongs to "player_<n>_" of the given players.
bool OnlyPlayers(const std::string& a, const std::string& b, const char* digits, int& lines) {
    const std::vector<std::string> x = Lines(a), y = Lines(b);
    lines = 0;
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); i++) {
        if (x[i] == y[i]) continue;
        lines++;
        for (const std::string* s : {&x[i], &y[i]})
            if (s->compare(0, 7, "player_") != 0 || !strchr(digits, (*s)[7]) || (*s)[8] != '_') return false;
    }
    return true;
}

void TestYuzu(const std::wstring& citron, const std::wstring& eden, const std::wstring& work) {
    printf("yuzu family (qt-config.ini)\n");
    const std::wstring file = work + L"\\qt-config.ini", backup = file + L".dockside-backup";
    DeleteFileW(backup.c_str());
    std::string original, now, swapped;
    if (!CopyFileW(citron.c_str(), file.c_str(), FALSE) || !Slurp(file, original)) return Check(false, "copying Citron's qt-config.ini");

    // Citron's file: player 1 = DualSense (version 0000), player 2 = DualSense
    // (version 0100), both connected.
    padcfg::Result r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0000), Sdl(2, 0x0100)});
    Check(r.ok && !r.changed && !Exists(backup), "the order the file already has: nothing written");
    r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0000, false, 0x2009, 0x057E)});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1}, "a Pro Controller the file has no entry for is reported");
    int lines = 0;
    Check(now == original && !Exists(backup), "... and with no pad that has an entry, the file is left as it is");
    CopyFileW(citron.c_str(), file.c_str(), FALSE);
    DeleteFileW(backup.c_str());

    r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0100), Sdl(2, 0x0000)});
    Slurp(file, swapped);
    Check(r.ok && r.changed && r.missing.empty(), "the two DualSense entries swapped: written");
    Check(swapped.size() == original.size() && OnlyPlayers(original, swapped, "01", lines), "only player_0_ and player_1_ lines differ");
    printf("  %d lines changed\n", lines);
    Check(swapped.find("player_0_button_a=\"engine:sdl,port:0,guid:030000004c050000e60c000000016800,button:1\"") != std::string::npos &&
          swapped.find("player_1_button_a=\"engine:sdl,port:0,guid:030000004c050000e60c000000006800,button:1\"") != std::string::npos,
          "each mapping moved whole, identifiers untouched");
    {
        // The same lines, renumbered back, are the original ones (nothing inside a mapping changed).
        std::vector<std::string> x = Lines(original), y = Lines(swapped);
        bool same = true;
        for (size_t i = 0; i < x.size() && i < y.size(); i++) {
            if (x[i] == y[i]) continue;
            std::string back = y[i];
            back[7] = back[7] == '0' ? '1' : '0';
            same = same && back == x[i];
        }
        Check(same, "each changed line differs in its player digit only");
    }
    Check(swapped.find("player_0_connected\\default=true") != std::string::npos && swapped.find("player_1_connected\\default=false") != std::string::npos,
          "the connected lines stayed with their players");
    std::string kept;
    Check(Slurp(backup, kept) && kept == original, "the backup holds the file as it was");
    r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0000), Sdl(2, 0x0100)});
    Slurp(file, now);
    Check(r.ok && r.changed && now == original, "the opposite change gives the original file back, byte for byte");

    r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0100)}); // only one pad: player 2 has none
    Slurp(file, now);
    Check(r.ok && r.changed && OnlyPlayers(original, now, "01", lines) && now.find("player_1_connected=false") != std::string::npos,
          "one pad as player 1: entries swapped and player 2 marked not connected");
    r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0000), Sdl(2, 0x0100)});
    Slurp(file, now);
    Check(r.ok && now == original, "... and undone exactly");

    r = padcfg::ApplyYuzu(file, {Keyboard(1)}); // no pad at all
    Slurp(file, now);
    Check(r.ok && r.changed && now.find("player_0_button_a=\"engine:keyboard") != std::string::npos &&
          now.find("player_1_connected=false") != std::string::npos && now.find("guid:030000004c050000e60c000000006800") != std::string::npos,
          "keyboard as player 1: a keyboard entry moved to player 1, the pad's entry kept elsewhere, player 2 not connected");
    r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0000), Sdl(2, 0x0100)});
    Slurp(file, now);
    Check(r.ok && now.find("player_0_button_a=\"engine:sdl,port:0,guid:030000004c050000e60c000000006800") != std::string::npos &&
          now.find("player_1_button_a=\"engine:sdl,port:0,guid:030000004c050000e60c000000016800") != std::string::npos &&
          now.find("player_1_connected=true") != std::string::npos,
          "the pads back as players 1 and 2: both entries found again and connected");

    // Eden's file: keyboard only.
    DeleteFileW(backup.c_str());
    if (!CopyFileW(eden.c_str(), file.c_str(), FALSE) || !Slurp(file, original)) return Check(false, "copying Eden's qt-config.ini");
    r = padcfg::ApplyYuzu(file, {Sdl(1, 0x0100)});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1} && now == original && !Exists(backup),
          "Eden, which has never seen the pad: reported, file and folder untouched");
    r = padcfg::ApplyYuzu(file, {Keyboard(1)});
    Slurp(file, now);
    Check(r.ok && !r.changed && now == original, "Eden with the keyboard as player 1: already so, untouched");
}

// ---- single values: vibration, keyboard, mouse, dead zones --------------------------

// The lines of `b` that differ from `a`'s (same number of lines expected), joined.
std::string ChangedLines(const std::string& a, const std::string& b, int& count) {
    const std::vector<std::string> x = Lines(a), y = Lines(b);
    std::string out;
    count = x.size() == y.size() ? 0 : -1;
    for (size_t i = 0; count >= 0 && i < x.size(); i++)
        if (x[i] != y[i]) count++, out += y[i];
    return out;
}

void TestValues(const std::wstring& data, const std::wstring& work) {
    using padcfg::Family;
    using padcfg::Switch;
    std::string original, now, kept;
    int lines = 0;

    printf("single values, Ryujinx family\n");
    {
        const std::wstring file = work + L"\\Config.json", backup = file + L".dockside-backup";
        DeleteFileW(backup.c_str());
        if (!CopyFileW((data + L"\\ryujinx\\Config.json").c_str(), file.c_str(), FALSE) || !Slurp(file, original))
            return Check(false, "copying Ryujinx's Config.json");
        padcfg::Rumble r = padcfg::RumbleGet(file, Family::Ryujinx);
        Check(r.ok && r.entries == 1 && r.on == 0, "vibration: one pad entry has the switch (the keyboard's has none), and it is off");
        Check(padcfg::RumbleSet(file, Family::Ryujinx, false) && !Exists(backup), "vibration off when it is off: nothing written, no backup made");
        Check(padcfg::RumbleSet(file, Family::Ryujinx, true) && Slurp(file, now), "vibration on: written");
        std::string line = ChangedLines(original, now, lines);
        Check(lines == 1 && line.find("\"enable_rumble\": true") != std::string::npos && now.size() + 1 == original.size(),
              "... one line differs, the entry's \"enable_rumble\": true (the file is one byte shorter)");
        Check(Slurp(backup, kept) && kept == original, "... the backup holds the file as it was");
        r = padcfg::RumbleGet(file, Family::Ryujinx);
        Check(r.on == 1, "... and reads back as on");
        Check(padcfg::RumbleSet(file, Family::Ryujinx, false) && Slurp(file, now) && now == original, "vibration off again: the original file, byte for byte");

        Check(padcfg::SwitchGet(file, Family::Ryujinx, Switch::Keyboard) == 0 && padcfg::SwitchGet(file, Family::Ryujinx, Switch::Mouse) == 0,
              "keyboard and mouse are not handed to games in the owner's file");
        Check(padcfg::SwitchSet(file, Family::Ryujinx, Switch::Keyboard, true) && Slurp(file, now), "keyboard on: written");
        line = ChangedLines(original, now, lines);
        Check(lines == 1 && line.find("\"enable_keyboard\": true") == 2, "... one line differs: the top-level \"enable_keyboard\": true");
        Check(padcfg::SwitchSet(file, Family::Ryujinx, Switch::Mouse, true) && Slurp(file, now) &&
              ChangedLines(original, now, lines).find("\"enable_mouse\": true") != std::string::npos && lines == 2, "mouse on: its line too");
        Check(padcfg::SwitchSet(file, Family::Ryujinx, Switch::Keyboard, false) && padcfg::SwitchSet(file, Family::Ryujinx, Switch::Mouse, false) &&
              Slurp(file, now) && now == original, "both off again: the original file, byte for byte");
        Check(padcfg::MouseSpeedGet(file, Family::Ryujinx) == -1 && !padcfg::MouseSpeedSet(file, Family::Ryujinx, 60) && Slurp(file, now) && now == original,
              "Ryujinx has no mouse speed: reported, a write is refused");

        padcfg::Zones z = padcfg::ZonesGet(file, Family::Ryujinx, Sdl(2, 0x0100));
        Check(z.found && Near(static_cast<float>(z.left), 0.1f) && Near(static_cast<float>(z.right), 0.1f), "dead zones of the DualSense's entry: 0.1 and 0.1");
        Check(padcfg::ZoneSet(file, Family::Ryujinx, Sdl(2, 0x0100), false, 0.15) && Slurp(file, now), "left dead zone 0.15: written");
        line = ChangedLines(original, now, lines);
        Check(lines == 1 && line.find("\"deadzone_left\": 0.15,") != std::string::npos, "... one line differs: \"deadzone_left\": 0.15");
        Check(padcfg::ZoneSet(file, Family::Ryujinx, Sdl(2, 0x0100), true, 0.3) && Slurp(file, now) &&
              ChangedLines(original, now, lines).find("\"deadzone_right\": 0.3,") != std::string::npos && lines == 2, "right dead zone 0.3: its line too");
        z = padcfg::ZonesGet(file, Family::Ryujinx, Sdl(2, 0x0100));
        Check(Near(static_cast<float>(z.left), 0.15f) && Near(static_cast<float>(z.right), 0.3f), "... and they read back");
        Check(padcfg::ZoneSet(file, Family::Ryujinx, Sdl(2, 0x0100), false, 0.1) && padcfg::ZoneSet(file, Family::Ryujinx, Sdl(2, 0x0100), true, 0.1) &&
              Slurp(file, now) && now == original, "both back to 0.1: the original file, byte for byte");
        z = padcfg::ZonesGet(file, Family::Ryujinx, Sdl(1, 0x0000));
        Check(!z.found && !padcfg::ZoneSet(file, Family::Ryujinx, Sdl(1, 0x0000), false, 0.2) && Slurp(file, now) && now == original,
              "a pad the file has no entry for: no dead zone to show, a write is refused");
        Check(!padcfg::ZonesGet(file, Family::Ryujinx, Keyboard(1)).found, "the keyboard's entry has no sticks to speak of");
        Check(!padcfg::ZoneSet(file, Family::Ryujinx, Sdl(2, 0x0100), false, 1.5) && Slurp(file, now) && now == original, "a dead zone outside 0..0.9 is refused");

        for (const wchar_t* other : {L"ryubing", L"kenjinx"}) {
            DeleteFileW(backup.c_str());
            if (!CopyFileW((data + L"\\" + other + L"\\Config.json").c_str(), file.c_str(), FALSE) || !Slurp(file, original)) {
                Check(false, "copying a fork's Config.json");
                continue;
            }
            r = padcfg::RumbleGet(file, Family::Ryujinx);
            Check(r.ok && r.entries == 0 && !padcfg::RumbleSet(file, Family::Ryujinx, true) && Slurp(file, now) && now == original && !Exists(backup),
                  "a fork with only a keyboard entry: no vibration switch to set, nothing is added, file untouched");
            Check(padcfg::SwitchSet(file, Family::Ryujinx, Switch::Keyboard, true) && padcfg::SwitchSet(file, Family::Ryujinx, Switch::Keyboard, false) &&
                  Slurp(file, now) && now == original, "... its keyboard switch on and off again gives the original file");
        }
    }

    printf("single values, yuzu family\n");
    for (const wchar_t* emu : {L"citron", L"eden", L"suyu"}) {
        const std::wstring file = work + L"\\qt-config.ini", backup = file + L".dockside-backup";
        DeleteFileW(backup.c_str());
        if (!CopyFileW((data + L"\\" + emu + L"\\config\\qt-config.ini").c_str(), file.c_str(), FALSE) || !Slurp(file, original)) {
            Check(false, "copying a qt-config.ini");
            continue;
        }
        printf("  %ls\n", emu);
        padcfg::Rumble r = padcfg::RumbleGet(file, Family::Yuzu);
        Check(r.ok && r.entries == 1 && r.on == 1, "vibration is on (the built-in value, flagged as such)");
        Check(padcfg::RumbleSet(file, Family::Yuzu, true) && !Exists(backup), "vibration on when it is on: nothing written");
        Check(padcfg::RumbleSet(file, Family::Yuzu, false) && Slurp(file, now), "vibration off: written");
        std::string line = ChangedLines(original, now, lines);
        Check(lines == 2 && line.find("vibration_enabled\\default=false") == 0 && line.find("\nvibration_enabled=false") != std::string::npos,
              "... two lines differ: vibration_enabled\\default=false and vibration_enabled=false");
        Check(now.find("player_0_vibration_enabled=true") != std::string::npos, "... the players' own switches are left alone");
        Check(Slurp(backup, kept) && kept == original, "... the backup holds the file as it was");
        Check(padcfg::RumbleGet(file, Family::Yuzu).on == 0, "... and reads back as off");
        Check(padcfg::RumbleSet(file, Family::Yuzu, true) && Slurp(file, now) && now == original, "vibration on again: the original file, byte for byte");

        Check(padcfg::SwitchGet(file, Family::Yuzu, Switch::Keyboard) == 0 && padcfg::SwitchGet(file, Family::Yuzu, Switch::Mouse) == 0,
              "the emulated keyboard and mouse are off");
        Check(padcfg::SwitchSet(file, Family::Yuzu, Switch::Keyboard, true) && padcfg::SwitchSet(file, Family::Yuzu, Switch::Mouse, true) && Slurp(file, now),
              "keyboard and mouse on: written");
        line = ChangedLines(original, now, lines);
        Check(lines == 4 && line.find("keyboard_enabled\\default=false") != std::string::npos && line.find("\nkeyboard_enabled=true") != std::string::npos &&
              line.find("mouse_enabled\\default=false") != std::string::npos && line.find("\nmouse_enabled=true") != std::string::npos,
              "... four lines differ: the two pairs");
        Check(padcfg::SwitchGet(file, Family::Yuzu, Switch::Keyboard) == 1 && padcfg::SwitchGet(file, Family::Yuzu, Switch::Mouse) == 1, "... and read back as on");
        Check(padcfg::SwitchSet(file, Family::Yuzu, Switch::Keyboard, false) && padcfg::SwitchSet(file, Family::Yuzu, Switch::Mouse, false) &&
              Slurp(file, now) && now == original, "both off again: the original file, byte for byte");

        Check(padcfg::MouseSpeedGet(file, Family::Yuzu) == 50, "mouse speed is the built-in 50");
        Check(padcfg::MouseSpeedSet(file, Family::Yuzu, 75) && Slurp(file, now), "mouse speed 75: written");
        line = ChangedLines(original, now, lines);
        Check(lines == 4 && line.find("mouse_panning_x_sensitivity=75") != std::string::npos && line.find("mouse_panning_y_sensitivity=75") != std::string::npos &&
              now.find("mouse_panning_sensitivity=50") != std::string::npos, "... four lines differ: the x and y pairs (the older single number is left alone)");
        Check(padcfg::MouseSpeedGet(file, Family::Yuzu) == 75 && !padcfg::MouseSpeedSet(file, Family::Yuzu, 0) && !padcfg::MouseSpeedSet(file, Family::Yuzu, 101),
              "... reads back; 0 and 101 are refused");
        Check(padcfg::MouseSpeedSet(file, Family::Yuzu, 50) && Slurp(file, now) && now == original, "mouse speed 50 again: the original file, byte for byte");

        if (!wcscmp(emu, L"citron")) {
            // Player 1 is a DualSense (version 0000) whose sticks carry a dead zone;
            // player 2 (version 0100) has a left stick the emulator never wrote one for.
            padcfg::Zones z = padcfg::ZonesGet(file, Family::Yuzu, Sdl(1, 0x0000));
            Check(z.found && Near(static_cast<float>(z.left), 0.15f) && Near(static_cast<float>(z.right), 0.15f), "dead zones of player 1's pad: 0.15 and 0.15");
            Check(padcfg::ZoneSet(file, Family::Yuzu, Sdl(1, 0x0000), false, 0.2) && Slurp(file, now), "left dead zone 0.2: written");
            line = ChangedLines(original, now, lines);
            Check(lines == 1 && line.find("player_0_lstick=") == 0 && line.find(",deadzone:0.200000\"") != std::string::npos && now.size() == original.size(),
                  "... one line differs, player_0_lstick, in its deadzone number only");
            Check(padcfg::ZoneSet(file, Family::Yuzu, Sdl(1, 0x0000), false, 0.15) && Slurp(file, now) && now == original,
                  "back to 0.15: the original file, byte for byte");
            z = padcfg::ZonesGet(file, Family::Yuzu, Sdl(2, 0x0100));
            Check(z.found && z.left < 0, "player 2's left stick has no dead zone written in the file: said so");
            Check(!padcfg::ZoneSet(file, Family::Yuzu, Sdl(2, 0x0100), false, 0.2) && Slurp(file, now) && now == original, "... and none is invented: the write is refused");
        } else {
            Check(!padcfg::ZonesGet(file, Family::Yuzu, Sdl(1, 0x0100)).found && !padcfg::ZonesGet(file, Family::Yuzu, Keyboard(1)).found,
                  "no pad entry here (keyboard only): no dead zone to show");
        }
    }
}


// ---- the pad in hand, and entries made for it -------------------------------------
//
// These write their own files (nothing of the data folder is needed).

bool Spit(const std::wstring& path, const std::string& text) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") || !f) return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    return ok;
}

size_t Count(const std::string& text, const std::string& what) {
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) n++;
    return n;
}

std::string Swap(std::string text, const std::string& from, const std::string& to) {
    for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
    return text;
}

void TestInHand() {
    printf("the pad in hand\n");
    SetOrder({});
    DebugFake("ds5 pro xbox");
    State a, none;
    a.buttons = kSouth;
    const auto ids = [](const std::vector<Pad>& l) {
        std::string s;
        for (const auto& p : l) s += p.id + "=" + std::to_string(p.player) + " ";
        return s;
    };
    const std::string plain = ids(List());
    Check(plain == "fake:0=1 fake:1=2 xinput:0=3 keyboard=0 ", "three pads in the order they came (" + plain + ")");
    Check(Active().empty() && ids(ListForGame()) == plain, "nothing pressed yet: a game gets the same players");
    DebugHold(1, a);
    Poll(false);
    DebugHold(1, none);
    Poll(false);
    Check(Active() == "fake:1", "a button on the Pro Controller: it is the pad in hand");
    Check(ids(ListForGame()) == "fake:1=1 fake:0=2 xinput:0=3 keyboard=0 ", "... and player 1 of a game, the others behind it in their order (" + ids(ListForGame()) + ")");
    Check(ids(List()) == plain, "... while the menu's own order is what it was");
    State stick;
    stick.lx = 1.0f;
    DebugHold(0, stick);
    Poll(false);
    DebugHold(0, none);
    Check(Active() == "fake:1", "a stick moved on another pad does not take over");
    Sleep(150); // (an XInput press right after another pad's counts as that pad's echo)
    DebugHold(2, a);
    Poll(false);
    DebugHold(2, none);
    Poll(false);
    Check(Active() == "xinput:0" && ids(ListForGame()) == "xinput:0=1 fake:0=2 fake:1=3 keyboard=0 ", "a button on the XInput pad: it comes first");
    KeyboardUsed();
    Check(Active().empty() && ids(ListForGame()) == plain, "a key pressed after that: no pad is in hand, the menu's order stands");

    SetOrder({"fake:1", "keyboard"});
    Check(ids(List()) == "fake:1=1 fake:0=3 xinput:0=4 keyboard=2 ", "a remembered order with the keyboard second");
    DebugHold(0, a);
    Poll(false);
    DebugHold(0, none);
    Poll(false);
    Check(ids(ListForGame()) == "fake:0=1 fake:1=2 xinput:0=4 keyboard=3 ", "the DualSense in hand: first, then the remembered order, keyboard included (" + ids(ListForGame()) + ")");
    Check(JoinOrder(Order()) == "fake:1|keyboard", "... and the remembered order is not rewritten");
    DebugHold(1, a);
    Poll(false);
    DebugHold(1, none);
    Poll(false);
    Check(ids(ListForGame()) == ids(List()), "the pad that already is player 1 in hand: nothing changes");

    SetOrder({});
    DebugFake("ds5 jc");
    Check(Active().empty(), "other pads: nobody in hand");
    DebugHold(2, a); // the right Joy-Con of the pair
    Poll(false);
    DebugHold(2, none);
    Poll(false);
    Check(Active() == "pair:fake:1+fake:2" && ids(ListForGame()) == "pair:fake:1+fake:2=1 fake:0=2 keyboard=0 ",
          "a button on one Joy-Con of a pair: the pair is the pad in hand (" + ids(ListForGame()) + ")");
    DebugFake("ds5");
    Check(Active().empty() && ids(ListForGame()) == "fake:0=1 keyboard=0 ", "the pad in hand gone: the menu's order");
    DebugFake("");
    Check(ids(ListForGame()) == "keyboard=1 ", "no pad at all: the keyboard");
}

// A Config.json shaped like Ryujinx's own, with these controller entries.
struct RyuPad {
    const char* backend;
    std::string id;
    const char* player;
    const char* a = "B"; // what "button_a" is mapped to (a way to tell mappings apart)
};

std::string RyuObject(const RyuPad& p, const std::string& in, const std::string& eol) {
    const std::string i2 = in + in, i3 = i2 + in, i4 = i3 + in;
    std::string s = i2 + "{" + eol;
    s += i3 + "\"left_joycon_stick\": {" + eol + i4 + "\"joystick\": \"Left\"," + eol + i4 + "\"invert_stick_x\": false," + eol + i4 + "\"stick_button\": \"LeftStick\"" + eol + i3 + "}," + eol;
    s += i3 + "\"deadzone_left\": 0.25," + eol + i3 + "\"deadzone_right\": 0.1," + eol + i3 + "\"trigger_threshold\": 0.5," + eol;
    s += i3 + "\"motion\": {" + eol + i4 + "\"motion_backend\": \"GamepadDriver\"," + eol + i4 + "\"sensitivity\": 85," + eol + i4 + "\"enable_motion\": true" + eol + i3 + "}," + eol;
    s += i3 + "\"rumble\": {" + eol + i4 + "\"strong_rumble\": 2," + eol + i4 + "\"weak_rumble\": 1," + eol + i4 + "\"enable_rumble\": true" + eol + i3 + "}," + eol;
    s += i3 + "\"right_joycon\": {" + eol + i4 + "\"button_plus\": \"Plus\"," + eol + i4 + "\"button_x\": \"Y\"," + eol + i4 + "\"button_a\": \"" + p.a + "\"" + eol + i3 + "}," + eol;
    s += i3 + "\"version\": 1," + eol + i3 + "\"backend\": \"" + p.backend + "\"," + eol + i3 + "\"id\": \"" + p.id + "\"," + eol;
    s += i3 + "\"name\": \"a pad {with} [brackets], \\\"quotes\\\"\"," + eol;
    s += i3 + "\"controller_type\": \"ProController\"," + eol + i3 + "\"player_index\": \"" + p.player + "\"" + eol + i2 + "}";
    return s;
}

std::string RyuFile(const std::vector<RyuPad>& pads, const std::string& in = "  ", const std::string& eol = "\n", const char* extra = "") {
    std::string s = "{" + eol + in + "\"version\": 70," + eol + in + "\"enable_keyboard\": false," + eol + extra + in + "\"input_config\": [" + eol;
    for (size_t i = 0; i < pads.size(); i++) s += RyuObject(pads[i], in, eol) + (i + 1 < pads.size() ? "," : "") + eol;
    return s + in + "]," + eol + in + "\"enable_mouse\": false" + eol + "}" + eol;
}

padcfg::Want PadWant(int player, Kind kind, Link link, uint16_t product, uint16_t version, int index = 0) {
    pads::Pad p;
    p.kind = kind, p.link = link, p.player = player;
    p.vendor = kind == Kind::SwitchPro ? 0x057E : 0x054C, p.product = product, p.version = version, p.sameIndex = index;
    return padcfg::WantsFrom({p})[0];
}

padcfg::Want Anonymous(int player, Kind kind) {
    pads::Pad p;
    p.kind = kind, p.player = player, p.link = kind == Kind::Xbox ? Link::XInput : Link::Bluetooth;
    return padcfg::WantsFrom({p})[0];
}

// The owner's own pad as his emulators wrote it: Ryujinx's id and the yuzu
// family's identifier of a DualSense on a cable (version 0100), and the same
// pad on Bluetooth (version 0000) as SDL 2 names it.
const char* const kDsUsb = "0-56570003-054c-0000-e60c-000000016800";
const char* const kDsBt = "0-56570003-054c-0000-e60c-000000006800";

// A pad read by the generic path (#18): the emulators' ids for it are not
// known, so its player number and the entry there are left as they are.
void TestRyuGeneric(const std::wstring& work) {
    printf("Ryujinx family: a generic pad holds its seat\n");
    const std::wstring file = work + L"\\generic.json", backup = file + L".dockside-backup";
    const char* const hori = "0-00000003-0f0d-0000-c100-000000000000";
    pads::Pad g;
    g.kind = Kind::Generic, g.link = Link::Usb, g.player = 1, g.vendor = 0x0F0D, g.product = 0x00C1;
    const padcfg::Want gen1 = padcfg::WantsFrom({g})[0];
    Check(gen1.generic && gen1.what == padcfg::Want::What::Unknown, "a generic pad is wanted as one the files cannot name");
    const padcfg::Want ds2 = PadWant(2, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100);
    const std::string original = RyuFile({{"GamepadSDL2", hori, "Player1"}, {"GamepadSDL2", kDsUsb, "Player2"}});
    DeleteFileW(backup.c_str());
    Spit(file, original);
    std::string now;
    padcfg::Result r = padcfg::ApplyRyujinx(file, {gen1, ds2});
    Slurp(file, now);
    Check(r.ok && !r.changed && now == original && !Exists(backup) && r.missing == std::vector<int>{1},
          "generic pad player 1, DualSense player 2, as the file has them: nothing written, the generic pad reported");
    g.player = 1;
    const padcfg::Want ds1 = PadWant(1, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100);
    g.player = 2;
    const padcfg::Want gen2 = padcfg::WantsFrom({g})[0];
    const std::string swapped = RyuFile({{"GamepadSDL2", kDsUsb, "Player1"}, {"GamepadSDL2", hori, "Player2"}});
    Spit(file, swapped);
    r = padcfg::ApplyRyujinx(file, {ds1, gen2});
    Slurp(file, now);
    Check(r.ok && !r.changed && now == swapped && !Exists(backup), "DualSense 1, generic pad 2: the generic pad's entry is not pushed away");
    // The reviewer's case: the DualSense would have been moved onto the generic pad's number.
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {gen1, ds2}, true);
    Check(r.ok && !r.changed, "checking only agrees");
    DeleteFileW(file.c_str());
    DeleteFileW(backup.c_str());
}

void TestRyuMade(const std::wstring& work) {
    printf("Ryujinx family: a pad the file does not know\n");
    const std::wstring file = work + L"\\made.json", backup = file + L".dockside-backup";
    const padcfg::Want usb1 = PadWant(1, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100), bt1 = PadWant(1, Kind::DualSense, Link::Bluetooth, 0x0CE6, 0x0000);
    const padcfg::Want usb2 = PadWant(2, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100);
    std::string now;
    padcfg::Result r;

    for (const char* eol : {"\n", "\r\n"})
        for (const char* in : {"  ", "    "}) {
            const std::string e = eol, tag = std::string(e == "\n" ? "LF" : "CRLF") + ", " + std::to_string(strlen(in)) + " spaces: ";
            const std::string original = RyuFile({{"GamepadSDL2", kDsUsb, "Player1"}}, in, e);
            DeleteFileW(backup.c_str());
            Spit(file, original);
            r = padcfg::ApplyRyujinx(file, {usb1});
            Check(r.ok && !r.changed && r.made == 0 && !Exists(backup), tag + "the pad the file is set up for: nothing written");
            r = padcfg::ApplyRyujinx(file, {bt1}, true);
            Slurp(file, now);
            Check(r.ok && r.changed && r.made == 1 && r.missing.empty() && now == original && !Exists(backup),
                  tag + "the same DualSense on Bluetooth, checking only: an entry would be made, nothing written, no backup");
            r = padcfg::ApplyRyujinx(file, {bt1});
            Slurp(file, now);
            Check(r.ok && r.changed && r.made == 1 && r.missing.empty(), tag + "... for real: written");
            // What the file must be now: the old entry with Player2, and after
            // it a copy of it with the other id and Player1.
            const std::string entry = RyuObject({"GamepadSDL2", kDsUsb, "Player1"}, in, e);
            const std::string moved = RyuObject({"GamepadSDL2", kDsUsb, "Player2"}, in, e), made = RyuObject({"GamepadSDL2", kDsBt, "Player1"}, in, e);
            const size_t at = original.find(entry);
            std::string expect = original;
            if (at != std::string::npos) expect.replace(at, entry.size(), moved + "," + e + made);
            Check(at != std::string::npos && now == expect,
                  tag + "the file is the old one with one more entry: a copy of the user's (mapping, motion, vibration, dead zones), id " + kDsBt + ", Player1; the old entry says Player2");
            Check(e == "\n" ? now.find('\r') == std::string::npos : Count(now, "\r\n") == Count(now, "\n"), tag + "line endings are the file's own");
            std::string kept;
            Check(Slurp(backup, kept) && kept == original, tag + "the backup holds the file as it was");
            r = padcfg::ApplyRyujinx(file, {bt1});
            Check(r.ok && !r.changed && r.made == 0, tag + "asked again: read back, nothing more to write");
            r = padcfg::ApplyRyujinx(file, {usb1});
            Slurp(file, now);
            expect = original;
            if (at != std::string::npos) expect.replace(at, entry.size(), entry + "," + e + RyuObject({"GamepadSDL2", kDsBt, "Player2"}, in, e));
            Check(r.ok && r.changed && r.made == 0 && now == expect, tag + "the old pad in hand again: it is Player1 as before, the added entry stays as Player2");
            r = padcfg::ApplyRyujinx(file, {bt1, usb2});
            Slurp(file, now);
            Check(r.ok && r.changed && Count(now, "\"Player1\"") == 1 && Count(now, "\"Player2\"") == 1 &&
                  now.find(std::string(kDsBt) + "\"," + e) < now.find("\"Player1\"") && now.find("\"Player1\"") > now.find("\"Player2\""),
                  tag + "both connected, the Bluetooth one first: players 1 and 2, in that order");
        }

    // Both pads there, the new one first and without an entry: never an empty player 1.
    DeleteFileW(backup.c_str());
    std::string original = RyuFile({{"GamepadSDL2", kDsUsb, "Player1"}});
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {bt1, usb2});
    Slurp(file, now);
    Check(r.ok && r.made == 1 && Count(now, "\"Player1\"") == 1 && Count(now, "\"Player2\"") == 1 && now.find(kDsUsb) < now.find("\"Player2\"") &&
          now.find("\"Player2\"") < now.find(kDsBt), "the new pad first and the configured one second: an entry made, players 1 and 2");

    // Pads no entry can be made for.
    const padcfg::Want pro1 = PadWant(1, Kind::SwitchPro, Link::Bluetooth, 0x2009, 0x0001);
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {pro1});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.made == 0 && r.missing == std::vector<int>{1} && now == original,
          "a Pro Controller where only a Sony pad is set up (letters sit differently): reported, file untouched");
    r = padcfg::ApplyRyujinx(file, {pro1, usb2});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1} && now == original,
          "... with the configured pad second: that one stays Player1 (no empty player 1), file untouched");
    r = padcfg::ApplyRyujinx(file, {Anonymous(1, Kind::Xbox), usb2});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1} && now == original, "an XInput pad first, the configured pad second: the same");
    r = padcfg::ApplyRyujinx(file, {Anonymous(1, Kind::JoyConPair), usb2});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1} && now == original, "Joy-Con first, the configured pad second: the same");
    // Joy-Con the user set up in the emulator (an id this module cannot read) keep their player.
    original = RyuFile({{"GamepadSDL2", "0-00000005-057e-0000-0620-000001006801_0-00000005-057e-0000-0720-000001006802", "Player1"}, {"GamepadSDL2", kDsUsb, "Player2"}});
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {Anonymous(1, Kind::JoyConPair), usb2});
    Slurp(file, now);
    Check(r.ok && !r.changed && now == original, "Joy-Con with an entry of their own at Player1, a pad at Player2: both stay");
    r = padcfg::ApplyRyujinx(file, {usb1, Anonymous(2, Kind::JoyConPair)});
    Slurp(file, now);
    Check(r.ok && r.changed && now.find(kDsUsb) < now.find("\"Player1\"") && Count(now, "\"Player2\"") == 1, "the pad in hand instead: it is Player1, the Joy-Con entry Player2");
    // The same when the entry is one of SDL's own for a Joy-Con (a single one, or the pair SDL joins into one pad).
    for (const char* id : {"0-00000003-057e-0000-0620-000000006801", "0-00000003-057e-0000-0820-000000006801"}) {
        original = RyuFile({{"GamepadSDL2", id, "Player1"}, {"GamepadSDL2", kDsUsb, "Player2"}});
        Spit(file, original);
        r = padcfg::ApplyRyujinx(file, {Anonymous(1, Kind::JoyConPair), usb2});
        Slurp(file, now);
        Check(r.ok && !r.changed && now == original, std::string("Joy-Con with an entry of SDL's (") + id + ") at Player1, a pad at Player2: both stay");
        r = padcfg::ApplyRyujinx(file, {usb1, Anonymous(2, Kind::JoyConPair)});
        Slurp(file, now);
        Check(r.ok && r.changed && now.find(kDsUsb) < now.find("\"Player1\"") && Count(now, "\"Player2\"") == 1, "... the pad in hand instead: it is Player1, the Joy-Con entry Player2");
    }
    // A Pro Controller's entry is not a Joy-Con's: with that pad away, Player1 is not kept for the Joy-Con.
    original = RyuFile({{"GamepadSDL2", "0-00000003-057e-0000-0920-000000006803", "Player1"}, {"GamepadSDL2", kDsUsb, "Player2"}});
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {Anonymous(1, Kind::JoyConPair), usb2});
    Slurp(file, now);
    Check(r.ok && r.changed && now.find(kDsUsb) < now.find("\"Player1\"") && Count(now, "\"Player2\"") == 1,
          "Joy-Con without an entry, an absent Pro Controller's at Player1: the configured pad takes Player1");

    // A DualShock 4 takes the DualSense's entry (same sort of pad); its id is
    // SDL's for it, name part included.
    original = RyuFile({{"GamepadSDL2", kDsUsb, "Player1", "A"}});
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {PadWant(1, Kind::DualShock4, Link::Usb, 0x09CC, 0x0100)});
    Slurp(file, now);
    uint8_t g[16];
    SdlGuid(0x054C, 0x09CC, 0x0100, "PS4 Controller", g);
    Check(r.ok && r.made == 1 && now.find("\"id\": \"" + RyujinxId(g, 0) + "\"") != std::string::npos && Count(now, "\"button_a\": \"A\"") == 2,
          "a DUALSHOCK 4 where a DualSense is set up: a copy of that entry under " + RyujinxId(g, 0));
    // The second of two identical pads.
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {usb1, PadWant(2, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100, 1)});
    Slurp(file, now);
    Check(r.ok && r.made == 1 && now.find("\"id\": \"1-56570003-054c-0000-e60c-000000016800\"") != std::string::npos && now.find(kDsUsb) < now.find("\"Player1\""),
          "a second identical DualSense: a copy with index 1, as Player2");

    // The forks clear the name part; SDL 3 says Bluetooth in the bus.
    uint8_t p[16];
    SdlGuid(0x057E, 0x2009, 0x0001, nullptr, p);
    p[0] = 5, p[15] = 3;
    const std::string proBt = RyujinxId(p, 0);
    Check(proBt == "0-00000005-057e-0000-0920-000001006803", "a Pro Controller on Bluetooth as Ryubing (SDL 3) names it: " + proBt);
    original = RyuFile({{"GamepadSDL3", proBt, "Player1"}, {"GamepadSDL3", "0-00000003-054c-0000-e60c-000000016800", "Player2", "A"}});
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {pro1});
    Check(r.ok && !r.changed && r.made == 0 && r.missing.empty(), "... its entry is recognised (the kind of pad SDL ends the identifier with)");
    r = padcfg::ApplyRyujinx(file, {PadWant(1, Kind::SwitchPro, Link::Usb, 0x2009, 0x0210)});
    Slurp(file, now);
    Check(r.ok && r.made == 1 && now.find("\"id\": \"0-00000003-057e-0000-0920-000010026803\"") != std::string::npos && Count(now, "\"button_a\": \"B\"") == 2,
          "the same Pro Controller on a cable: a copy of the Nintendo entry (not of the Sony one), name part cleared, bus 3");
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {bt1});
    Slurp(file, now);
    Check(r.ok && r.made == 1 && now.find("\"id\": \"0-00000005-054c-0000-e60c-000000006800\"") != std::string::npos && Count(now, "\"button_a\": \"A\"") == 2,
          "a DualSense on Bluetooth there: a copy of the Sony entry with bus 5");
    // Ids that disagree about the name part: no copy.
    original = RyuFile({{"GamepadSDL2", kDsUsb, "Player1"}, {"GamepadSDL2", "0-00000003-054c-0000-cc09-000000016800", "Player2"}});
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {bt1});
    Slurp(file, now);
    Check(r.ok && r.made == 0 && r.missing == std::vector<int>{1} && now == original, "ids that disagree about the name part: nothing is made");
    // Eight players taken: no room for a copy.
    std::vector<RyuPad> full;
    std::vector<std::string> names;
    for (int i = 0; i < 8; i++) names.push_back("Player" + std::to_string(i + 1));
    for (int i = 0; i < 8; i++) full.push_back({"GamepadSDL2", std::to_string(i) + "-56570003-054c-0000-e60c-000000016800", names[i].c_str()});
    original = RyuFile(full);
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {bt1});
    Slurp(file, now);
    Check(r.ok && r.made == 0 && now == original, "all eight players taken: nothing is made");
    // Ryubing's own following of the device in use.
    original = RyuFile({{"GamepadSDL3", "0-00000003-054c-0000-e60c-000000016800", "Player2"}}, "  ", "\n",
                       "  \"player_input_assignments\": [{\"player_index\": \"Player1\", \"enable_dynamic_input_swap\": true, \"devices\": []}],\n");
    Spit(file, original);
    DeleteFileW(backup.c_str());
    r = padcfg::ApplyRyujinx(file, {usb1});
    Slurp(file, now);
    Check(r.ok && !r.changed && now == original && !Exists(backup), "\"dynamic input swap\" on: the file is the emulator's business, untouched");
    original = Swap(original, "\"enable_dynamic_input_swap\": true", "\"enable_dynamic_input_swap\": false");
    Spit(file, original);
    r = padcfg::ApplyRyujinx(file, {usb1});
    Check(r.ok && r.changed, "... off: the entry is moved as usual");
    DeleteFileW(file.c_str());
    DeleteFileW(backup.c_str());
}

// A qt-config.ini shaped like the yuzu family's: [Controls] with eight
// players, each line with its "\default" flag. `guids[n]`: the pad player n
// is bound to ("" = built-in values, which are the keyboard's).
std::string YuzuFile(const std::vector<std::string>& guids, const std::string& eol = "\n") {
    std::string s = "[Core]" + eol + "use_multi_core\\default=true" + eol + "use_multi_core=true" + eol + eol + "[Controls]" + eol;
    s += "vibration_enabled\\default=true" + eol + "vibration_enabled=true" + eol;
    for (int n = 0; n < 8; n++) {
        const std::string g = n < static_cast<int>(guids.size()) ? guids[n] : "", pre = "player_" + std::to_string(n) + "_";
        const auto pair = [&](const std::string& name, const std::string& builtin, const std::string& own) {
            s += pre + name + "\\default=" + (g.empty() || own.empty() ? "true" : "false") + eol + pre + name + "=" + (g.empty() || own.empty() ? builtin : own) + eol;
        };
        const std::string dev = "engine:sdl,port:0,guid:" + g;
        pair("type", "0", "");
        s += pre + "connected\\default=" + (n == 0 || g.empty() ? "true" : "false") + eol + pre + "connected=" + (n == 0 || !g.empty() ? "true" : "false") + eol;
        pair("vibration_strength", "100", "70");
        pair("profile_name", "", "mine");
        pair("button_a", "\"engine:keyboard,code:67,toggle:0\"", "\"" + dev + ",button:1\"");
        pair("button_b", "\"engine:keyboard,code:88,toggle:0\"", "\"button:0," + dev + "\"");
        pair("button_screenshot", "[empty]", "");
        pair("lstick", "\"engine:analog_from_button,up:engine$0keyboard$1code$087$1toggle$00\"", "\"" + dev + ",axis_x:0,axis_y:1,deadzone:0.150000,range:0.950000\"");
        pair("rstick", "\"engine:analog_from_button,up:engine$0keyboard$1code$073$1toggle$00\"", "\"" + dev + ",axis_x:2,axis_y:3,deadzone:0.150000\"");
        pair("motionleft", "\"engine:keyboard,code:86,toggle:0\"", "\"" + dev + ",motion:0\"");
    }
    return s + "mouse_enabled\\default=true" + eol + "mouse_enabled=false" + eol + eol + "[UI]" + eol + "fullscreen\\default=true" + eol + "fullscreen=false" + eol;
}

// The lines of player `n` with the player number taken out, joined.
std::string PlayerLines(const std::string& text, int n) {
    const std::string pre = "player_" + std::to_string(n) + "_";
    std::string out;
    for (const std::string& l : Lines(text))
        if (l.compare(0, pre.size(), pre) == 0 && l.compare(pre.size(), 9, "connected") != 0) out += l.substr(pre.size());
    return out;
}

void TestYuzuMade(const std::wstring& work) {
    printf("yuzu family: a pad the file does not know\n");
    const std::wstring file = work + L"\\made.ini", backup = file + L".dockside-backup";
    // The owner's DualSense as Citron wrote it: on a cable, and on Bluetooth (SDL 2).
    const std::string usb = "030000004c050000e60c000000016800", bt2 = "030000004c050000e60c000000006800", bt3 = "050000004c050000e60c000000006800";
    const padcfg::Want usb1 = PadWant(1, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100), bt1 = PadWant(1, Kind::DualSense, Link::Bluetooth, 0x0CE6, 0x0000);
    const padcfg::Want usb2 = PadWant(2, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100), btp2 = PadWant(2, Kind::DualSense, Link::Bluetooth, 0x0CE6, 0x0000);
    std::string now, kept;
    padcfg::Result r;
    int lines = 0;

    for (const char* eol : {"\n", "\r\n"}) {
        const std::string e = eol, tag = e == "\n" ? "LF: " : "CRLF: ";
        // Set up over Bluetooth by an emulator with SDL 3; the pad is now on a cable.
        const std::string original = YuzuFile({bt3}, e);
        DeleteFileW(backup.c_str());
        Spit(file, original);
        r = padcfg::ApplyYuzu(file, {bt1});
        Check(r.ok && !r.changed && r.made == 0 && r.missing.empty() && !Exists(backup), tag + "the pad the file is set up for: nothing written");
        r = padcfg::ApplyYuzu(file, {usb1}, true);
        Slurp(file, now);
        Check(r.ok && r.changed && r.made == 1 && r.missing.empty() && now == original && !Exists(backup),
              tag + "the same pad on a cable, checking only: an entry would be made, nothing written, no backup");
        r = padcfg::ApplyYuzu(file, {usb1});
        Slurp(file, now);
        Check(r.ok && r.changed && r.made == 1 && r.missing.empty(), tag + "... for real: written");
        Check(OnlyPlayers(original, now, "07", lines), tag + "only lines of players 1 and 8 differ, and no line is added or removed");
        Check(PlayerLines(now, 7) == PlayerLines(original, 0), tag + "the user's entry is whole, now as player 8 (the free player took its place)");
        Check(PlayerLines(now, 0) == Swap(PlayerLines(original, 0), "guid:" + bt3, "guid:" + usb),
              tag + "player 1 is a copy of it (mapping, sticks, motion, vibration strength) in which only the identifier differs: " + usb);
        Check(now.find("player_0_connected\\default=true" + e + "player_0_connected=true" + e) != std::string::npos &&
              now.find("player_7_connected\\default=true" + e + "player_7_connected=false" + e) != std::string::npos,
              tag + "player 1 is connected, player 8 is not");
        Check(e == "\n" ? now.find('\r') == std::string::npos : Count(now, "\r\n") == Count(now, "\n"), tag + "line endings are the file's own");
        Check(Slurp(backup, kept) && kept == original, tag + "the backup holds the file as it was");
        r = padcfg::ApplyYuzu(file, {usb1});
        Check(r.ok && !r.changed && r.made == 0, tag + "asked again: read back, nothing more to write");
        const std::string first = now;
        r = padcfg::ApplyYuzu(file, {bt1});
        Slurp(file, now);
        Check(r.ok && r.changed && r.made == 0 && PlayerLines(now, 0) == PlayerLines(original, 0) && PlayerLines(now, 7) == PlayerLines(first, 0) &&
              OnlyPlayers(original, now, "7", lines),
              tag + "the pad on Bluetooth again: its entry is player 1 as before; the copy stays, as player 8, not connected");
        r = padcfg::ApplyYuzu(file, {usb1, btp2});
        Slurp(file, now);
        Check(r.ok && r.changed && PlayerLines(now, 0) == PlayerLines(first, 0) && PlayerLines(now, 1) == PlayerLines(original, 0) &&
              now.find("player_1_connected\\default=false" + e + "player_1_connected=true" + e) != std::string::npos,
              tag + "both there, the cable one first: players 1 and 2 in that order, both connected");
    }

    // SDL 3 known from another identifier: a Bluetooth copy can be written.
    std::string original = YuzuFile({usb, "", "050000007e0500000920000001006803"});
    Spit(file, original);
    r = padcfg::ApplyYuzu(file, {bt1});
    Slurp(file, now);
    Check(r.ok && r.made == 1 && PlayerLines(now, 0) == Swap(PlayerLines(original, 0), "guid:" + usb, "guid:" + bt3),
          "set up on a cable, now on Bluetooth, the file showing SDL 3: a copy with bus 5 and the other version number");
    // Not known: nothing is guessed, and with nobody served the file stays.
    original = YuzuFile({usb});
    Spit(file, original);
    DeleteFileW(backup.c_str());
    r = padcfg::ApplyYuzu(file, {bt1});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.made == 0 && r.missing == std::vector<int>{1} && now == original && !Exists(backup),
          "set up on a cable, now on Bluetooth, SDL 2 or 3 unknown: reported, file untouched");
    r = padcfg::ApplyYuzu(file, {bt1, usb2});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1} && now == original, "... with the configured pad second: that one stays player 1, file untouched");
    // Another model: button numbers are the device's own, nothing is copied.
    r = padcfg::ApplyYuzu(file, {PadWant(1, Kind::DualShock4, Link::Usb, 0x09CC, 0x0100)});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.made == 0 && r.missing == std::vector<int>{1} && now == original, "a DUALSHOCK 4 where a DualSense is set up: reported, file untouched");
    r = padcfg::ApplyYuzu(file, {Anonymous(1, Kind::Xbox), usb2});
    Slurp(file, now);
    Check(r.ok && !r.changed && r.missing == std::vector<int>{1} && now == original, "an XInput pad first, the configured pad second: the configured one stays player 1");
    // A second identical pad on a cable: the same identifier, port 1.
    r = padcfg::ApplyYuzu(file, {usb1, PadWant(2, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100, 1)});
    Slurp(file, now);
    Check(r.ok && r.made == 1 && PlayerLines(now, 0) == PlayerLines(original, 0) && PlayerLines(now, 1) == Swap(PlayerLines(original, 0), "port:0", "port:1") &&
          now.find("player_1_connected=true") != std::string::npos,
          "a second identical DualSense: player 2 is a copy bound to port 1");
    // Two pads that both have entries keep the order asked for.
    original = YuzuFile({bt2, usb});
    Spit(file, original);
    r = padcfg::ApplyYuzu(file, {PadWant(1, Kind::DualSense, Link::Bluetooth, 0x0CE6, 0x0000), usb2});
    Check(r.ok && !r.changed, "two pads set up as players 1 and 2 (SDL 2 identifiers), asked for in that order: nothing written");
    r = padcfg::ApplyYuzu(file, {usb1, btp2});
    Slurp(file, now);
    Check(r.ok && r.changed && r.made == 0 && PlayerLines(now, 0) == PlayerLines(original, 1) && PlayerLines(now, 1) == PlayerLines(original, 0),
          "... in the other order: the two entries change places");
    // No player without settings of its own: no room for a copy.
    original = YuzuFile({bt3, usb, usb, usb, usb, usb, usb, usb});
    Spit(file, original);
    r = padcfg::ApplyYuzu(file, {PadWant(1, Kind::DualSense, Link::Usb, 0x0CE6, 0x0100, 5)});
    Slurp(file, now);
    Check(r.ok && r.made == 0 && now == original, "every player has settings of its own: nothing is made");
    DeleteFileW(file.c_str());
    DeleteFileW(backup.c_str());
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && !wcscmp(argv[1], L"probe")) {
        const std::vector<std::string> found = Probe();
        printf("HID joysticks and game pads Windows lists: %zu\n", found.size());
        for (const auto& line : found) printf("  %s\n", line.c_str());
        using Fn = DWORD(WINAPI*)(DWORD, void*);
        HMODULE lib = LoadLibraryW(L"xinput1_4.dll");
        Fn get = lib ? reinterpret_cast<Fn>(GetProcAddress(lib, "XInputGetState")) : nullptr;
        for (DWORD i = 0; get && i < 4; i++) {
            uint8_t state[32] = {};
            printf("  XInput slot %lu: %s\n", i, get(i, state) == ERROR_SUCCESS ? "connected" : "empty");
        }
        // Generic pads (pads.h, "other pads"): two seconds of what they send, as
        // read (press buttons and move the sticks meanwhile). Only read: the
        // device thread writes to nothing but a Pro Controller on a cable with
        // that switch on, which it is not here.
        Start();
        for (int tick = 0; tick < 8; tick++) {
            Sleep(250);
            for (const auto& r : RawSnapshot()) {
                printf("  %s  buttons", r.name.empty() ? r.key.c_str() : r.name.c_str());
                for (int k = 0; k < r.caps.buttons; k++)
                    if (r.in.buttons & (1u << k)) printf(" %d", k + 1);
                printf("  hat %d  values", r.in.hat);
                for (size_t v = 0; v < r.caps.values.size(); v++) printf(" %x=%+.2f", r.caps.values[v], r.in.values[v]);
                printf("%s\n", r.active ? "" : "  (not listed until a button is pressed on it)");
            }
        }
        Stop();
        return 0;
    }
    const std::wstring data = argc > 1 ? argv[1] : L"data", work = argc > 2 ? argv[2] : L"build\\pads_test";
    CreateDirectoryW(work.c_str(), nullptr);
    TestReports();
    TestIds(data);
    TestOrder();
    TestRemap();
    if (Exists(data)) {
        TestValues(data, work);
        TestRyujinx(data + L"\\ryujinx\\Config.json", work);
        TestYuzu(data + L"\\citron\\config\\qt-config.ini", data + L"\\eden\\config\\qt-config.ini", work);
    } else {
        printf("no data folder (%ls): the checks on the owner's emulator files are skipped\n", data.c_str());
    }
    TestRyuMade(work);
    TestRyuGeneric(work);
    TestYuzuMade(work);
    TestInHand(); // last: from here on the pads are made-up ones
    printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
