# The files of tools/padgame_test.sh: made-up emulator settings, NSW-Home's
# configuration, and the questions the test asks about what was written.
#
#   padgame_files.py <work folder> ryu <Config.json> <id>=<PlayerN> ...     ("keyboard" as id: a keyboard entry)
#   padgame_files.py <work folder> yuzu <qt-config.ini> <guid> ...          (player 1, 2, ...)
#   padgame_files.py <work folder> config <default emulator> [<console key>=<value> ...]
#   padgame_files.py <work folder> eval "<expression>"                      prints its value
#
# Each settings file is also kept as "<file>.seed", which is what the
# questions compare with.
import io
import json
import os
import sys

work = sys.argv[1]


def read(path):
    with io.open(path, "r", encoding="utf-8", newline="") as f:
        return f.read()


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    for p in (path, path + ".seed"):
        with io.open(p, "w", encoding="utf-8", newline="") as f:
            f.write(text)
    if os.path.exists(path + ".dockside-backup"):
        os.remove(path + ".dockside-backup")


# ---- Ryujinx family -------------------------------------------------------------

def ryu_entry(pid, player, n):
    if pid == "keyboard":
        return {"left_joycon": {"button_minus": "Minus", "dpad_up": "Up"}, "right_joycon": {"button_a": "Z", "button_b": "X"},
                "version": 1, "backend": "WindowKeyboard", "id": "0", "controller_type": "ProController", "player_index": player}
    return {"left_joycon_stick": {"joystick": "Left", "invert_stick_x": False, "invert_stick_y": bool(n % 2), "stick_button": "LeftStick"},
            "right_joycon_stick": {"joystick": "Right", "invert_stick_x": False, "invert_stick_y": False, "stick_button": "RightStick"},
            "deadzone_left": 0.25, "deadzone_right": 0.1 + n / 100.0, "range_left": 1, "range_right": 1, "trigger_threshold": 0.5,
            "motion": {"motion_backend": "GamepadDriver", "sensitivity": 85 + n, "gyro_deadzone": 1, "enable_motion": True},
            "rumble": {"strong_rumble": 2, "weak_rumble": 1, "enable_rumble": True},
            "left_joycon": {"button_minus": "Minus", "button_l": "LeftShoulder", "button_zl": "LeftTrigger", "dpad_up": "DpadUp"},
            "right_joycon": {"button_plus": "Plus", "button_r": "RightShoulder", "button_x": "Y", "button_b": "A", "button_y": "X", "button_a": "B"},
            "version": 1, "backend": "GamepadSDL2", "id": pid, "controller_type": "ProController", "player_index": player}


def make_ryu(path, pairs):
    entries = [ryu_entry(p.split("=")[0], p.split("=")[1], n) for n, p in enumerate(pairs)]
    doc = {"version": 70, "enable_file_log": True, "game_dirs": [], "show_console": False, "check_updates_on_start": False,
           "enable_keyboard": False, "enable_mouse": False, "input_config": entries, "graphics_backend": "Vulkan"}
    write(path, json.dumps(doc, indent=2) + "\n")


def pads_of(path):
    return [e for e in json.loads(read(path))["input_config"] if e["backend"] != "WindowKeyboard"]


def ryu(path):
    return {e["id"]: e["player_index"] for e in pads_of(path)}


def same(path, a, b):
    by = {e["id"]: e for e in pads_of(path)}
    x, y = dict(by[a]), dict(by[b])
    for d in (x, y):
        del d["id"], d["player_index"]
    return x == y


def rest(path):
    a, b = json.loads(read(path)), json.loads(read(path + ".seed"))
    del a["input_config"], b["input_config"]
    return a == b and list(a) == list(b)


def kept(path):
    return os.path.exists(path + ".dockside-backup") and read(path + ".dockside-backup") == read(path + ".seed")


def asseed(path):
    return read(path) == read(path + ".seed")


def untouched(path):
    return read(path) == read(path + ".seed") and not os.path.exists(path + ".dockside-backup")


def diffbytes(path):
    a, b = read(path), read(path + ".seed")
    return -1 if len(a) != len(b) else sum(1 for x, y in zip(a, b) if x != y)


# ---- yuzu family ----------------------------------------------------------------

def make_yuzu(path, guids):
    s = "[Core]\nuse_multi_core\\default=true\nuse_multi_core=true\n\n[Controls]\nvibration_enabled\\default=true\nvibration_enabled=true\n"
    for n in range(8):
        g = guids[n] if n < len(guids) else ""
        pre = "player_%d_" % n
        dev = "engine:sdl,port:0,guid:" + g

        def pair(name, builtin, own):
            use = bool(g) and own != ""
            return pre + name + "\\default=" + ("false" if use else "true") + "\n" + pre + name + "=" + (own if use else builtin) + "\n"

        s += pair("type", "0", "")
        s += pre + "connected\\default=" + ("true" if n == 0 or not g else "false") + "\n" + pre + "connected=" + ("true" if n == 0 or g else "false") + "\n"
        s += pair("vibration_strength", "100", str(60 + n))
        s += pair("profile_name", "", "pad%d" % n)
        s += pair("button_a", '"engine:keyboard,code:67,toggle:0"', '"' + dev + ',button:1"')
        s += pair("button_b", '"engine:keyboard,code:88,toggle:0"', '"button:0,' + dev + '"')
        s += pair("button_zl", '"engine:keyboard,code:81,toggle:0"', '"' + dev + ',axis:4,threshold:0.500000"')
        s += pair("lstick", '"engine:analog_from_button,up:engine$0keyboard$1code$087$1toggle$00"', '"' + dev + ',axis_x:0,axis_y:1,deadzone:0.1%d0000"' % n)
        s += pair("rstick", '"engine:analog_from_button,up:engine$0keyboard$1code$073$1toggle$00"', '"' + dev + ',axis_x:2,axis_y:3,deadzone:0.150000"')
        s += pair("motionleft", '"engine:keyboard,code:86,toggle:0"', '"' + dev + ',motion:0"')
    s += "mouse_enabled\\default=true\nmouse_enabled=false\n\n[UI]\nfullscreen\\default=true\nfullscreen=false\n"
    write(path, s)


def controls(path):
    t = read(path)
    a = t.index("[Controls]")
    return t[a:t.index("\n[", a)]


def player(path, n):
    """The lines of player n, without the player number and without "connected"."""
    pre = "player_%d_" % n
    return [l[len(pre):] for l in controls(path).split("\n") if l.startswith(pre) and not l.startswith(pre + "connected")]


def value(path, key):
    lines = dict(l.split("=", 1) for l in controls(path).split("\n") if "=" in l)
    return None if lines.get(key + "\\default") == "true" else lines.get(key)


def yuzu(path):
    out = []
    for n in range(8):
        v = value(path, "player_%d_button_a" % n) or ""
        out.append(v.split("guid:")[1].split(",")[0] if "guid:" in v else "")
    return out


def moved(path, where):
    return all(player(path, new) == player(path + ".seed", old) for new, old in where.items())


def copied(path, new, old, guid, newguid):
    return player(path, new) == [l.replace("guid:" + guid, "guid:" + newguid) for l in player(path + ".seed", old)]


def connected(path):
    out = []
    for n in range(8):
        v = value(path, "player_%d_connected" % n)
        if (n == 0) if v is None else v == "true":
            out.append(n)
    return out


# ---- NSW-Home's configuration ---------------------------------------------------

def make_config(default, extra):
    u1 = "00000000000000010000000000000000"
    emu = os.path.join(work, "emu")
    console = {"system.language": "en"}
    for kv in extra:
        console[kv.split("=", 1)[0]] = kv.split("=", 1)[1]
    c = {"dark": False, "clock24": True, "sounds": True, "swapAB": False, "fullscreen": True, "identical": True,
         "setupDone": True, "friendsAsked": True, "monitor": -1, "captureKey": "PrintScreen", "emuIdent": 1, "menuStyle": 1,
         "defaultEmu": default, "currentUser": 0, "users": [{"id": u1, "name": "Ana"}],
         "title": "", "ownFirmware": "", "ownKeys": "", "pcGames": [], "gameDirs": [],
         "emulators": {"eden": os.path.join(emu, "Eden", "eden.exe"), "ryujinx": os.path.join(emu, "Ryujinx", "Ryujinx.exe")},
         "emuInstalls": [{"id": "eden.2", "base": "eden", "name": "Eden (nightly)", "exe": os.path.join(emu, "Eden-nightly", "eden.exe")},
                         {"id": "custom.1", "base": "ryujinx", "custom": True, "name": "RyuFork", "exe": os.path.join(emu, "RyuFork", "ryufork.exe"),
                          "dir": "RyuFork", "data": os.path.join(work, "forkdata")}],
         "perGame": {}, "console": console, "played": {}}
    path = os.path.join(work, "data", "config.json")
    with io.open(path, "w", encoding="utf-8") as f:
        json.dump(c, f, ensure_ascii=False, indent=1)


what = sys.argv[2]
if what == "ryu":
    make_ryu(sys.argv[3], sys.argv[4:])
elif what == "yuzu":
    make_yuzu(sys.argv[3], sys.argv[4:])
elif what == "config":
    make_config(sys.argv[3], sys.argv[4:])
elif what == "eval":
    print(eval(sys.argv[3]))
