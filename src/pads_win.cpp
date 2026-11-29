// Windows only: finds the pads pads.h knows and hands their reports over.
//
// Raw Input on a thread of its own. Windows delivers every HID report of the
// registered kinds of device to a hidden window, whichever program has the
// focus (needed for HOME while a game is in front), and announces devices as
// they come and go, so nothing is polled and nothing can stall the menu. The
// thread only parses; the menu reads the result once a frame (pads::Poll).
//
// Why not Windows.Gaming.Input or GameInput: the first hides HOME and capture
// and gives no report-level battery or identity (and needs WinRT activation
// from a plain Win32 program); the second is not part of Windows 10 19045
// without its redistributable.
//
// Devices are opened without read or write access, only to ask Windows for
// the serial number (Bluetooth: the pad's address, kept by Windows itself)
// or, on USB, for a Sony pad's address report. Nothing is written to a pad,
// with one exception that is from the documentation and has never met a real
// pad here: a Switch Pro Controller on USB sends no reports at all until it is
// told to (the two commands below). That is only done while the user has the
// console's "Conexión por cable del mando Pro" switched on (pads::ProWired);
// otherwise such a pad is left alone and not listed: it is read over Bluetooth.
//
// Every other joystick or game pad (not an XInput device: those are XInput's)
// is a generic pad: its reports are read with Windows' own parser of the
// pad's report description (HidP_*, hid.dll), and nothing is written to it.
#include "pads.h"
#include <windows.h>
#include <algorithm>
#include <mutex>
#include <thread>
extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}

namespace pads {

namespace {

std::thread worker;
HWND window = nullptr;

std::wstring DeviceName(HANDLE dev) {
    UINT len = 0;
    GetRawInputDeviceInfoW(dev, RIDI_DEVICENAME, nullptr, &len);
    std::wstring name(len, L'\0');
    if (!len || GetRawInputDeviceInfoW(dev, RIDI_DEVICENAME, name.data(), &len) == static_cast<UINT>(-1)) return {};
    name.resize(wcslen(name.c_str()));
    return name;
}

bool Contains(std::wstring hay, const wchar_t* needle) {
    std::transform(hay.begin(), hay.end(), hay.begin(), towupper);
    return hay.find(needle) != std::wstring::npos;
}

std::string HexOnly(const std::wstring& s) {
    std::string out;
    for (wchar_t c : s)
        if (iswxdigit(c)) out += static_cast<char>(towlower(c));
    return out;
}

// The pad's Bluetooth address when it can be had (the same over USB and
// Bluetooth for a Sony pad), else the place it is plugged into.
std::string Identity(const std::wstring& name, Kind kind, Link link) {
    std::string id;
    HANDLE h = CreateFileW(name.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        if (link == Link::Bluetooth) {
            wchar_t serial[128] = {};
            if (HidD_GetSerialNumberString(h, serial, sizeof serial)) id = HexOnly(serial);
        } else if (kind == Kind::DualSense || kind == Kind::DualShock4) {
            // Feature report 0x09 (DualSense) / 0x12 (DualShock 4): the pad's
            // address in bytes 1 to 6, last byte first.
            uint8_t buf[64] = {};
            buf[0] = kind == Kind::DualSense ? 0x09 : 0x12;
            if (HidD_GetFeature(h, buf, kind == Kind::DualSense ? 20 : 16)) {
                char hex[16];
                snprintf(hex, sizeof hex, "%02x%02x%02x%02x%02x%02x", buf[6], buf[5], buf[4], buf[3], buf[2], buf[1]);
                id = hex;
            }
        }
        CloseHandle(h);
    }
    if (id.size() == 12 && id != "000000000000") return "mac:" + id;
    // The device path names the port (USB) or the paired pad (Bluetooth).
    uint32_t hash = 2166136261u;
    for (wchar_t c : name) hash = (hash ^ static_cast<uint32_t>(towupper(c))) * 16777619u;
    char text[32];
    snprintf(text, sizeof text, "port:%08x", hash);
    return text;
}

// A Switch Pro Controller on USB stays silent until asked: "handshake" (80 02)
// and "talk HID over USB" (80 04), each a 64-byte output report. Given up on
// after 200 ms so that a pad that does not answer cannot hold the thread.
void WakeSwitchUsb(const std::wstring& name) {
    HANDLE h = CreateFileW(name.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    for (uint8_t command : {uint8_t(0x02), uint8_t(0x04)}) {
        uint8_t report[64] = {0x80, command};
        OVERLAPPED ov = {};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD put = 0;
        if (!WriteFile(h, report, sizeof report, &put, &ov) && GetLastError() == ERROR_IO_PENDING &&
            WaitForSingleObject(ov.hEvent, 200) != WAIT_OBJECT_0)
            CancelIo(h);
        CloseHandle(ov.hEvent);
    }
    CloseHandle(h);
}

bool Describe(HANDLE dev, DeviceInfo& info, std::wstring& name) {
    RID_DEVICE_INFO di = {};
    di.cbSize = sizeof di;
    UINT size = sizeof di;
    if (GetRawInputDeviceInfoW(dev, RIDI_DEVICEINFO, &di, &size) == static_cast<UINT>(-1) || di.dwType != RIM_TYPEHID) return false;
    if (di.hid.usUsagePage != 1 || (di.hid.usUsage != 4 && di.hid.usUsage != 5)) return false;
    info.vendor = static_cast<uint16_t>(di.hid.dwVendorId);
    info.product = static_cast<uint16_t>(di.hid.dwProductId);
    // The number SDL puts in its identifier (hidapi reads the same attribute).
    info.version = static_cast<uint16_t>(di.hid.dwVersionNumber);
    name = DeviceName(dev);
    // Windows lists Bluetooth pads under its Bluetooth enumerator, whose
    // device paths carry the HID service's number.
    info.link = Contains(name, L"BTHENUM") || Contains(name, L"00001124-0000-1000-8000-00805F9B34FB") ||
                Contains(name, L"BTHLE") ? Link::Bluetooth : Link::Usb;
    return true;
}

// ---- generic pads ----

// One value a generic pad reports, as its report description gives it.
struct Value {
    USAGE page = 0, usage = 0;
    LONG min = 0, max = 0;
    USHORT bits = 0;
};

struct GenDev {
    uint64_t handle = 0;
    std::vector<uint8_t> parsed; // the preparsed report description
    std::vector<Value> values;   // as GenericCaps::values, in the same order
    Value hat;
    bool hasHat = false;
    int buttons = 0;
    GenericInput last;
};
std::mutex genLock;
std::vector<GenDev> gens;

PHIDP_PREPARSED_DATA Parsed(GenDev& g) {
    return reinterpret_cast<PHIDP_PREPARSED_DATA>(g.parsed.data());
}

// What the pad has, from its report description. False when it cannot be read.
bool ReadCaps(HANDLE dev, GenDev& g, GenericCaps& caps) {
    UINT size = 0;
    if (GetRawInputDeviceInfoW(dev, RIDI_PREPARSEDDATA, nullptr, &size) != 0 || !size) return false;
    g.parsed.resize(size);
    if (GetRawInputDeviceInfoW(dev, RIDI_PREPARSEDDATA, g.parsed.data(), &size) == static_cast<UINT>(-1)) return false;
    HIDP_CAPS hc = {};
    if (HidP_GetCaps(Parsed(g), &hc) != HIDP_STATUS_SUCCESS) return false;
    if (hc.NumberInputButtonCaps) {
        std::vector<HIDP_BUTTON_CAPS> bc(hc.NumberInputButtonCaps);
        USHORT n = hc.NumberInputButtonCaps;
        if (HidP_GetButtonCaps(HidP_Input, bc.data(), &n, Parsed(g)) == HIDP_STATUS_SUCCESS)
            for (USHORT i = 0; i < n; i++) {
                if (bc[i].UsagePage != 9) continue;
                const int top = bc[i].IsRange ? bc[i].Range.UsageMax : bc[i].NotRange.Usage;
                g.buttons = (std::max)(g.buttons, (std::min)(top, kMaxButtons));
            }
    }
    if (hc.NumberInputValueCaps) {
        std::vector<HIDP_VALUE_CAPS> vc(hc.NumberInputValueCaps);
        USHORT n = hc.NumberInputValueCaps;
        if (HidP_GetValueCaps(HidP_Input, vc.data(), &n, Parsed(g)) == HIDP_STATUS_SUCCESS)
            for (USHORT i = 0; i < n; i++) {
                const HIDP_VALUE_CAPS& c = vc[i];
                const USAGE first = c.IsRange ? c.Range.UsageMin : c.NotRange.Usage;
                const USAGE last = c.IsRange ? c.Range.UsageMax : c.NotRange.Usage;
                for (USAGE u = first; u <= last && u >= first; u++) {
                    Value v;
                    v.page = c.UsagePage, v.usage = u;
                    v.min = c.LogicalMin, v.max = c.LogicalMax;
                    v.bits = c.BitSize;
                    // A logical maximum written as an unsigned number of BitSize bits.
                    if (v.max < v.min && v.bits < 32) v.max = static_cast<LONG>((1ul << v.bits) - 1);
                    const bool desktop = c.UsagePage == 1 && u >= uX && u <= uHat;
                    const bool sim = c.UsagePage == 2 && (u == 0xC4 || u == 0xC5);
                    if (!desktop && !sim) continue;
                    if (desktop && u == uHat) {
                        if (!g.hasHat) g.hat = v, g.hasHat = true;
                        continue;
                    }
                    bool dup = false;
                    for (const auto& x : g.values) dup = dup || (x.page == v.page && x.usage == v.usage);
                    if (!dup) g.values.push_back(v);
                }
            }
    }
    const auto codeOf = [](const Value& v) { return static_cast<uint16_t>(v.page == 2 ? (0x200 | v.usage) : v.usage); };
    std::sort(g.values.begin(), g.values.end(), [&](const Value& a, const Value& b) { return codeOf(a) < codeOf(b); });
    if (g.values.size() > static_cast<size_t>(kMaxValues)) g.values.resize(kMaxValues);
    caps.buttons = g.buttons;
    caps.hat = g.hasHat;
    caps.values.clear();
    for (const auto& v : g.values) caps.values.push_back(codeOf(v));
    return true;
}

// A value as the report has it, with the sign the logical range asks for.
bool ReadValue(GenDev& g, const Value& v, const uint8_t* report, ULONG size, LONG& out) {
    ULONG raw = 0;
    if (HidP_GetUsageValue(HidP_Input, v.page, 0, v.usage, &raw, Parsed(g), reinterpret_cast<PCHAR>(const_cast<uint8_t*>(report)), size) !=
        HIDP_STATUS_SUCCESS)
        return false; // (also when the value is in another of the pad's reports)
    LONG x = static_cast<LONG>(raw);
    if (v.min < 0 && v.bits > 0 && v.bits < 32 && (raw & (1ul << (v.bits - 1)))) x = static_cast<LONG>(raw | ~((1ul << v.bits) - 1));
    out = x;
    return true;
}

void ParseGeneric(GenDev& g, const uint8_t* report, ULONG size, GenericInput& in) {
    in = g.last;
    USAGE usages[kMaxButtons * 2];
    ULONG n = kMaxButtons * 2;
    if (g.buttons && HidP_GetUsages(HidP_Input, 9, 0, usages, &n, Parsed(g), reinterpret_cast<PCHAR>(const_cast<uint8_t*>(report)), size) ==
                         HIDP_STATUS_SUCCESS) {
        in.buttons = 0;
        for (ULONG i = 0; i < n; i++)
            if (usages[i] >= 1 && usages[i] <= kMaxButtons) in.buttons |= 1u << (usages[i] - 1);
    }
    for (size_t i = 0; i < g.values.size(); i++) {
        LONG x;
        if (!ReadValue(g, g.values[i], report, size, x)) continue;
        const Value& v = g.values[i];
        const double span = static_cast<double>(v.max) - v.min;
        in.values[i] = span > 0 ? static_cast<float>((std::max)(-1.0, (std::min)(1.0, (x - v.min) / span * 2 - 1))) : 0.0f;
    }
    if (g.hasHat) {
        LONG x;
        if (ReadValue(g, g.hat, report, size, x)) {
            // Out of range is the hat's "null" state: centred. A hat of four
            // positions (0..3) counts in quarters.
            const LONG count = g.hat.max - g.hat.min + 1;
            if (x < g.hat.min || x > g.hat.max || count <= 0) in.hat = -1;
            else in.hat = static_cast<int>((x - g.hat.min) * 8 / (count >= 8 ? 8 : count) % 8);
        }
    }
    g.last = in;
}

// Fed if `handle` is a generic pad; false otherwise.
bool FeedIfGeneric(uint64_t handle, const uint8_t* report, ULONG size) {
    GenericInput in;
    {
        std::lock_guard<std::mutex> lock(genLock);
        auto it = std::find_if(gens.begin(), gens.end(), [&](const GenDev& g) { return g.handle == handle; });
        if (it == gens.end()) return false;
        ParseGeneric(*it, report, size, in);
    }
    FeedGeneric(handle, in);
    return true;
}

std::string ProductName(const std::wstring& path) {
    std::string out;
    HANDLE h = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return out;
    wchar_t text[128] = {};
    if (HidD_GetProductString(h, text, sizeof text - sizeof text[0])) {
        const int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (n > 1) {
            out.resize(n - 1);
            WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), n, nullptr, nullptr);
        }
    }
    CloseHandle(h);
    while (!out.empty() && (out.back() == ' ' || out.back() == '\0')) out.pop_back();
    return out;
}

// Whether a keyboard or a mouse with this vendor and product is attached: the
// game pad collection of such a device (a keyboard's receiver, e.g. the
// Keychron Link's 3434:d030) is no pad, even should a bit of it go down.
bool SharesKeyboard(uint16_t vendor, uint16_t product) {
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || !count) return false;
    std::vector<RAWINPUTDEVICELIST> list(count);
    if (GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST)) == static_cast<UINT>(-1)) return false;
    for (UINT i = 0; i < count; i++) {
        if (list[i].dwType != RIM_TYPEKEYBOARD && list[i].dwType != RIM_TYPEMOUSE) continue;
        uint16_t v = 0, p = 0;
        if (PathVidPid(DeviceName(list[i].hDevice), v, p) && v == vendor && p == product) return true;
    }
    return false;
}

// A device that is none of the known pads. Kept only when it looks like a pad.
void AddGeneric(HANDLE dev, DeviceInfo info, const std::wstring& name) {
    if (IsXInputPath(name)) return; // XInput's
    if (!GenericAllowed(info.vendor, info.product) || SharesKeyboard(info.vendor, info.product)) return;
    const uint64_t handle = reinterpret_cast<uint64_t>(dev);
    {
        std::lock_guard<std::mutex> lock(genLock);
        for (const auto& g : gens)
            if (g.handle == handle) return;
    }
    GenDev g;
    g.handle = handle;
    GenericCaps caps;
    if (!ReadCaps(dev, g, caps) || !LooksLikePad(caps)) return;
    info.kind = Kind::Generic;
    info.id = Identity(name, info.kind, info.link);
    {
        std::lock_guard<std::mutex> lock(genLock);
        gens.push_back(std::move(g));
    }
    if (!ArriveGeneric(handle, info, caps, ProductName(name))) {
        std::lock_guard<std::mutex> lock(genLock);
        gens.erase(std::remove_if(gens.begin(), gens.end(), [&](const GenDev& x) { return x.handle == handle; }), gens.end());
    }
}

// Pro Controllers on a cable, told to talk or not (the device thread adds and
// removes them, the menu's thread flips the switch).
struct Cabled {
    uint64_t handle = 0;
    std::wstring name;
    DeviceInfo info;
    bool talking = false;
};
std::mutex cabledLock;
std::vector<Cabled> cabled;

// Caller holds cabledLock.
void Follow(Cabled& c) {
    if (ProWired() && !c.talking) {
        WakeSwitchUsb(c.name);
        Arrive(c.handle, c.info);
        c.talking = true;
    } else if (!ProWired() && c.talking) {
        // (The pad itself goes on talking over the cable until it is unplugged;
        // there is no need to write to it again to stop listening.)
        Remove(c.handle);
        c.talking = false;
    }
}

void Add(HANDLE dev) {
    DeviceInfo info;
    std::wstring name;
    if (!Describe(dev, info, name)) return;
    if (!Known(info.vendor, info.product, info.kind)) {
        AddGeneric(dev, info, name);
        return;
    }
    info.id = Identity(name, info.kind, info.link);
    if (info.kind == Kind::SwitchPro && info.link == Link::Usb) {
        std::lock_guard<std::mutex> lock(cabledLock);
        for (const auto& c : cabled)
            if (c.handle == reinterpret_cast<uint64_t>(dev)) return;
        cabled.push_back({reinterpret_cast<uint64_t>(dev), name, info, false});
        Follow(cabled.back());
        return;
    }
    Arrive(reinterpret_cast<uint64_t>(dev), info);
}

void Gone(uint64_t handle) {
    {
        std::lock_guard<std::mutex> lock(cabledLock);
        cabled.erase(std::remove_if(cabled.begin(), cabled.end(), [&](const Cabled& c) { return c.handle == handle; }), cabled.end());
    }
    {
        std::lock_guard<std::mutex> lock(genLock);
        gens.erase(std::remove_if(gens.begin(), gens.end(), [&](const GenDev& g) { return g.handle == handle; }), gens.end());
    }
    Remove(handle);
}

LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INPUT) {
        // Reports are at most a few hundred bytes; the header says how many came together.
        alignas(8) static uint8_t buf[4096];
        UINT size = sizeof buf;
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) != static_cast<UINT>(-1)) {
            const RAWINPUT* in = reinterpret_cast<const RAWINPUT*>(buf);
            if (in->header.dwType == RIM_TYPEHID)
                for (DWORD i = 0; i < in->data.hid.dwCount; i++)
                    if (!FeedIfGeneric(reinterpret_cast<uint64_t>(in->header.hDevice), in->data.hid.bRawData + i * in->data.hid.dwSizeHid,
                                       in->data.hid.dwSizeHid))
                        Feed(reinterpret_cast<uint64_t>(in->header.hDevice), in->data.hid.bRawData + i * in->data.hid.dwSizeHid,
                             in->data.hid.dwSizeHid);
        }
    } else if (msg == WM_INPUT_DEVICE_CHANGE) {
        if (wp == GIDC_ARRIVAL) Add(reinterpret_cast<HANDLE>(lp));
        else if (wp == GIDC_REMOVAL) Gone(static_cast<uint64_t>(lp));
        return 0;
    } else if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void Run() {
    WNDCLASSEXW wc = {sizeof wc};
    wc.lpfnWndProc = Proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"NSWHomePads";
    RegisterClassExW(&wc);
    window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (!window) return;
    // Joysticks and game pads (generic desktop page, usages 4 and 5), also
    // while another program has the focus, with arrival and removal notices
    // (which are also sent for the devices that are there already).
    RAWINPUTDEVICE want[2] = {{1, 4, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window}, {1, 5, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, window}};
    RegisterRawInputDevices(want, 2, sizeof want[0]);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
    window = nullptr;
}

} // namespace

void WiredChanged() {
    std::lock_guard<std::mutex> lock(cabledLock);
    for (auto& c : cabled) Follow(c);
}

bool Reads() {
    return true;
}

void Start() {
    if (worker.joinable() || DebugFaking()) return;
    worker = std::thread(Run);
}

void Stop() {
    if (!worker.joinable()) return;
    // The window may not exist yet (or any more); the thread's queue always does.
    for (int i = 0; i < 100 && !window; i++) Sleep(10);
    if (window) PostMessageW(window, WM_CLOSE, 0, 0);
    worker.join();
}

std::vector<std::string> Probe() {
    std::vector<std::string> out;
    UINT count = 0;
    GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> list(count);
    if (!count || GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST)) == static_cast<UINT>(-1)) return out;
    for (UINT i = 0; i < count; i++) {
        DeviceInfo info;
        std::wstring name;
        if (list[i].dwType != RIM_TYPEHID || !Describe(list[i].hDevice, info, name)) continue;
        const bool known = Known(info.vendor, info.product, info.kind);
        static const char* const kinds[] = {"Xbox", "DualSense", "DualShock 4", "Switch Pro", "Joy-Con (L)", "Joy-Con (R)", "", "", ""};
        const bool xinput = !known && IsXInputPath(name);
        GenDev g;
        GenericCaps caps;
        const bool allowed = known || xinput || GenericAllowed(info.vendor, info.product);
        const bool board = !known && !xinput && allowed && SharesKeyboard(info.vendor, info.product);
        const bool generic = !known && !xinput && allowed && !board && ReadCaps(list[i].hDevice, g, caps);
        const char* what = known ? kinds[static_cast<int>(info.kind)] : xinput ? "(XInput device, read through XInput)"
                           : !allowed ? "(ignored: a Nintendo or Microsoft device that is not one of the known pads)"
                           : board ? "(ignored: part of a keyboard or mouse with the same vendor and product)"
                           : !generic ? "(ignored: its report description could not be read)"
                           : LooksLikePad(caps) ? "generic pad" : "(ignored: not a pad, too few buttons or axes)";
        char line[512];
        snprintf(line, sizeof line, "%04x:%04x version %04x %s  %s", info.vendor, info.product, info.version,
                 info.link == Link::Bluetooth ? "Bluetooth" : "USB", what);
        std::string text = line;
        if (generic) {
            int from = 0;
            DefaultMap(info.vendor, info.product, caps, from);
            char more[256];
            snprintf(more, sizeof more, "  \"%s\"  %d buttons%s  values", ProductName(name).c_str(), caps.buttons, caps.hat ? " + hat" : "");
            text += more;
            for (size_t k = 0; k < g.values.size(); k++) {
                snprintf(more, sizeof more, " %x:%x[%ld..%ld/%u]", g.values[k].page, g.values[k].usage, g.values[k].min, g.values[k].max,
                         g.values[k].bits);
                text += more;
            }
            if (g.hasHat) {
                snprintf(more, sizeof more, "  hat[%ld..%ld]", g.hat.min, g.hat.max);
                text += more;
            }
            text += "  key " + ModelKey(info.vendor, info.product, info.version, caps) +
                    (from == kMapBuiltIn ? "  map built in" : "  map guessed");
        }
        if (known) {
            uint8_t guid[16];
            SdlGuid(info.vendor, info.product, info.version, SdlName(info.kind, info.product), guid);
            text += "  id " + Identity(name, info.kind, info.link) + "  ryujinx " + RyujinxId(guid, 0) + "  yuzu " + YuzuGuid(guid);
        }
        out.push_back(text);
    }
    return out;
}

} // namespace pads
