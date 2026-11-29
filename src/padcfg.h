// Telling an emulator who is player 1, 2, 3, 4.
//
// Both families keep one controller entry per player in their settings file,
// with the pad named by SDL's identifier and a whole button mapping attached.
// This module never writes a mapping of its own making: it MOVES entries that
// are already in the file (set up once by the user in the emulator) to the
// player numbers NSW-Home gives their pads, and, for a pad the file does not
// know, it can COPY one of those entries under that pad's identifier (below).
// No entry of the user's is ever changed inside or removed.
//
//   Ryujinx family, Config.json: each object of "input_config" has "backend",
//   "id" and "player_index". Only the text of "player_index" values changes.
//   An entry whose pad is not connected does nothing in the emulator, so there
//   is no "not connected" to write.
//
//   yuzu family, qt-config.ini, [Controls]: every line "player_N_..." (with its
//   "\default" companion) except "player_N_connected" belongs to the entry of
//   player N; moving an entry renames that N on its lines, in place. Then
//   "player_N_connected" is made true for players that have a pad and false
//   for the rest (the pair "\default=false" + value, and only where the value
//   in effect differs: its built-in default is true for player 0 only).
//
// The pads that have an entry take the players from 1 up, in NSW-Home's
// order; a pad without one never leaves a player empty in front of them.
// Entries nobody asked for keep their player number, or take the lowest free
// one when theirs was given away. When none of the pads has an entry, a
// yuzu-family file is not written at all.
//
// A copy is made for a DualSense, DualShock 4 or Switch Pro Controller (the
// pads whose identifier can be worked out; an XInput pad has none and a
// Joy-Con is named by each emulator's own driver) in these cases only. A pad
// that gets none is left for the user to set up in the emulator and is
// reported in `missing`.
//
//   Ryujinx family. The entry copied is one of SDL's whose letters sit the
//   same way: a Sony or Xbox-type entry for a Sony pad, a Nintendo one for a
//   Pro Controller (buttons are named as SDL's game controller interface
//   names them, which is by position except on Nintendo pads; entries of
//   other makers' pads are not used). The same model is preferred, then the
//   entry of a pad that is not connected. The copy is the entry's own text,
//   so mapping, motion, vibration, dead zones, controller type and "name"
//   are the user's; only two values differ: "id" (the index among identical
//   pads, then SDL's GUID with the bus the entry's backend writes, GamepadSDL3
//   5 for Bluetooth, and the name part cleared or kept as every id of the
//   file has it; kept, only Sony pads can be written) and "player_index". It
//   is added after the last entry of "input_config", separated as the file
//   separates its entries. Nothing is copied when the ids of the file
//   disagree about the name part.
//   Where Ryubing's "dynamic input swap" is on for any player
//   ("enable_dynamic_input_swap" / "enable_dynamic_gamepad_swap": true), the
//   emulator itself follows the device in use and the file is left alone.
//
//   yuzu family. Bindings there are button numbers of one device, so only an
//   entry of the same vendor and product is copied: the same pad on the other
//   link, or a second identical pad. The copy goes to the highest player (never
//   the first) that is not connected and whose every line says "built-in
//   value": each of its lines takes the value and flag of the same line of the
//   copied player, with "guid:" (bus and version number replaced) and "port:"
//   (the index among identical pads) changed in the bindings that named that
//   pad. A pad on Bluetooth is bus 3 to SDL 2 and bus 5 to SDL 3; unless an
//   identifier in the file shows the emulator has SDL 3, none is written for
//   it.
//
// Sources read for this (2026-11-28): Ryubing master, Ryujinx.Input.SDL3/
// SDL3GamepadDriver.cs (GenerateGamepadId), Ryujinx.Input/HLE/NpadManager.cs
// and NpadController.cs (an entry whose pad is not there is dropped; without
// dynamic swap the device opened is the entry's "id"), Ryujinx.Common/
// Configuration/Hid/JsonInputConfigConverter.cs; Kenji-NX master, the same
// files; Eden master, input_common/drivers/sdl_driver.cpp (GetGUID, the port)
// and frontend_common/config.cpp (ReadPlayerValues); SDL release-2.26.x,
// release-2.30.x and main, joystick/hidapi/SDL_hidapi_switch.c.
//
// The guarantees are ryucfg's: every other byte of the file stays as it was;
// writes go through a temporary file; the first write keeps
// "<file>.dockside-backup"; never call this while the emulator runs.
#pragma once
#include "pads.h"
#include <string>
#include <vector>

namespace padcfg {

// One of NSW-Home's players.
struct Want {
    int player = 0; // 1..8
    enum class What { Keyboard, Xbox, Sdl, Unknown } what = What::Unknown;
    // What::Sdl: SDL's GUID as derived by pads::SdlGuid.
    uint8_t guid[16] = {};
    bool crcKnown = false;  // the name part of the GUID could be derived
    bool bluetooth = false; // (SDL 3 puts the bus in the GUID; SDL 2 does not)
    int index = 0;          // which of several pads with that GUID
    // A pad read through the generic HID path (pads::Kind::Generic): the
    // emulators' ids for it are not known, so its player number and whatever
    // entry the file has there are left exactly as they are.
    bool generic = false;
};

// From pads::List(): one Want per pad that has a player number. Joy-Con come
// out as Unknown: each emulator names them through a driver of its own.
std::vector<Want> WantsFrom(const std::vector<pads::Pad>& pads);

struct Result {
    bool ok = false;      // the file was read and understood
    bool changed = false; // something was (or, checking only, would be) written
    std::vector<int> missing; // players (as numbered in `wants`) whose pad has no entry in the file
    int made = 0;         // entries copied for pads the file did not know
};

// `checkOnly`: work everything out but write nothing.
Result ApplyRyujinx(const std::wstring& configJson, const std::vector<Want>& wants, bool checkOnly = false);
Result ApplyYuzu(const std::wstring& qtConfigIni, const std::vector<Want>& wants, bool checkOnly = false);

// ---- single values of the same files ---------------------------------------------
//
// The same rules: only the text of the value in question changes, the first
// write keeps the backup, never while the emulator runs. Nothing is ever
// added: where the file has no such value (the emulator never wrote it) the
// getters say so and the setters fail without touching the file. Setting what
// is already there succeeds without a write.
//
// Where each name comes from (the owner's own files in <data>, and the
// emulators' sources):
//   Ryujinx family, Config.json
//     input_config[].rumble.enable_rumble      RumbleConfigController.EnableRumble; NpadController.UpdateRumble
//     input_config[].deadzone_left / _right    GenericControllerInputConfig.DeadzoneLeft / DeadzoneRight, 0..1
//     enable_keyboard, enable_mouse            ConfigurationFileFormat.EnableKeyboard / EnableMouse ("direct access")
//   yuzu family, qt-config.ini, [Controls] (pairs "name\default" + "name",
//   written as the emulator writes them: the flag says "this is the built-in value")
//     vibration_enabled                        common/settings.h, built-in true; checked before every vibration
//                                              in hid_core/frontend/emulated_controller.cpp
//     keyboard_enabled, mouse_enabled          common/settings.h, built-in false (the emulated USB keyboard / mouse)
//     mouse_panning_x_sensitivity, _y_         common/settings.h, 1..100, built-in 50; input_common/drivers/mouse.cpp
//     player_N_lstick / _rstick "...,deadzone:0.150000"   input_common/input_poller.cpp, 0..1
enum class Family { Ryujinx, Yuzu };

// Vibration. Ryujinx keeps a switch in each pad entry (a keyboard entry has
// none): `entries` of them, `on` of which are on; Set gives all of them the
// same state. The yuzu family has one switch for all pads, which is what is
// read and written there (entries = 1); its per-player switches are left as
// the user set them in the emulator.
struct Rumble {
    bool ok = false; // the file was read and understood
    int entries = 0, on = 0;
};
Rumble RumbleGet(const std::wstring& file, Family family);
bool RumbleSet(const std::wstring& file, Family family, bool on);

// Whether games are handed the PC's keyboard / mouse as a USB one.
enum class Switch { Keyboard, Mouse };
int SwitchGet(const std::wstring& file, Family family, Switch which); // 1, 0, or -1: not in the file
bool SwitchSet(const std::wstring& file, Family family, Switch which, bool on);

// How fast the mouse moves a stick it stands in for, 1..100. Only the yuzu
// family has such a number: -1 / false for Ryujinx.
int MouseSpeedGet(const std::wstring& file, Family family);
bool MouseSpeedSet(const std::wstring& file, Family family, int value);

// The dead zones (0..1) of the entry the file has for this pad. `found`: there
// is such an entry; a stick whose number the file does not hold stays at -1
// and cannot be set.
struct Zones {
    bool found = false;
    double left = -1, right = -1;
};
Zones ZonesGet(const std::wstring& file, Family family, const Want& pad);
bool ZoneSet(const std::wstring& file, Family family, const Want& pad, bool rightStick, double value);

} // namespace padcfg
