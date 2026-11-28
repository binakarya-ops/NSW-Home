#!/usr/bin/env python3
"""Checks, without a sound device and without a window, that every press on the
friend-code pad makes its sound and that quick presses overlap instead of
cutting each other:

    python -I tools/sound_test.py [exe]        (default build\\dev2.exe)

Each case runs `<exe> --shotsound <screen> <out.wav> <script>` (main.cpp,
RunShotSound), which renders what the mixer would hand to the speakers into a
WAV and lists the sounds asked for in <out.wav>.txt. NSW-Home's data and the
emulators' data are fresh empty folders in the temp directory, so the built-in
sounds are used and nothing of the owner's is read or written.

Per case:
  - the list holds the expected sounds at the expected times;
  - the WAV equals, sample for sample (+-2), the sum of those sounds each taken
    from a run where it plays alone, shifted to its time, turned down as the
    mixer does only where the sum is above full scale: every click is whole,
    none is cut, and overlapping clicks add;
  - so there is silence wherever no sound is due.
Also: a sound as loud as 16 bits allow comes out untouched when it plays alone,
and a key held down thuds once when it can do no more.
Exit code 1 on any failure.
"""
import array
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.join(HERE, "build", "dev2.exe")
RATE = 48000
FRAME = RATE // 60  # samples per step of a script
ROOT = tempfile.mkdtemp(prefix="nswhome_sound_")
PAD = "friends-pad-empty"
# Key centres, in layout units (ui_friends.inc, DrawFriendPad).
KEY = {str(d): (480 + 160 * ((d - 1) % 3), 341 + 68 * ((d - 1) // 3)) for d in range(1, 10)}
KEY.update({"0": (640, 545), "erase": (480, 545), "accept": (800, 545)})

fails = 0
runs = 0


def run(screen, script, gain=0):
    """-> (left, right, [(seconds, name, replaced)])"""
    global runs
    runs += 1
    d = os.path.join(ROOT, "run%03d" % runs)
    os.makedirs(os.path.join(d, "data"))
    os.makedirs(os.path.join(d, "appdata"))
    env = dict(os.environ, NSWHOME_DATA=os.path.join(d, "data"), NSWHOME_EMUDATA=os.path.join(d, "appdata"))
    env.pop("NSWHOME_LIVE", None)
    env.pop("NSWHOME_TESTGAIN", None)
    if gain:
        env["NSWHOME_TESTGAIN"] = str(gain)
    wav = os.path.join(d, "out.wav")
    rc = subprocess.run([EXE, "--shotsound", screen, wav, script], env=env).returncode
    if rc:
        raise SystemExit("%s --shotsound %s: exit code %d" % (EXE, screen, rc))
    raw = open(wav, "rb").read()
    assert raw[:4] == b"RIFF" and struct.unpack_from("<HHI", raw, 20) == (1, 2, RATE), "not a 48 kHz stereo WAV"
    pcm = array.array("h")
    pcm.frombytes(raw[44:])
    log = []
    for line in open(wav + ".txt"):
        p = line.split()
        log.append((float(p[0]), p[1], len(p) > 2))
    return pcm[0::2], pcm[1::2], log


def limit(sums):
    """What the mixer makes of a run of sums (main.cpp, MixInto): untouched within
    full scale, turned down just enough above it, back to normal over 0.2 s."""
    f32 = lambda x: struct.unpack("f", struct.pack("f", x))[0]  # the mixer counts in 32-bit floats
    level, back, out = 1.0, f32(1.0 / f32(f32(0.2) * RATE)), []
    for v in sums:
        a = abs(v)
        if f32(a * level) > 32767.0:
            level = f32(32767.0 / a)
        r = int(math.floor(f32(a * level) + 0.5))
        out.append(max(-32767, min(32767, r if v >= 0 else -r)))
        level = min(1.0, f32(level + back))
    return out


def ok(cond, text):
    global fails
    print("  %s  %s" % ("ok  " if cond else "FAIL", text))
    if not cond:
        fails += 1
    return cond


# ---- every sound by itself ----------------------------------------------------
refs = {}


def alone(name, script, index, at_frame):
    left, right, log = run(PAD, script)
    assert log[index][1] == name and abs(log[index][0] - at_frame / 60) < 1e-3, (name, log)
    start = at_frame * FRAME
    clip = list(left[start:])
    while clip and clip[-1] == 0:
        clip.pop()
    assert clip and list(left[start:start + len(clip)]) == list(right[start:start + len(clip)])
    refs[name] = clip
    print("  %-5s alone: %.1f ms, peak %d" % (name, len(clip) * 1000 / RATE, max(abs(s) for s in clip)))


print("the sounds, each alone")
alone("Ok", "CHAR:1@0", 0, 0)
alone("Bump", "BKSP@0", 0, 0)
alone("Back", "CHAR:1@0,BKSP@90", 1, 90)
alone("Move", "RIGHT@0", 0, 0)


def check(title, screen, script, want, mono=False, gain=0):
    """`want`: [(frame, name)] of the sounds that must be heard, in order.
    `gain`: the sounds that many times as loud, held at full scale."""
    print(title)
    left, right, log = run(screen, script, gain)
    heard = [(round(t * 60), n) for t, n, replaced in log if not replaced]
    ok(heard == want, "sounds asked for: %d, as expected %d%s" % (len(heard), len(want), "" if heard == want else "  got %r" % (heard,)))
    ok(all(abs(t * 60 - round(t * 60)) < 0.01 for t, _, _ in log), "each starts on its press's frame")
    expected = [0.0] * len(left)
    for f, n in heard:
        clip = refs.get(n)
        if clip is None:
            ok(False, "no reference for %s" % n)
            continue
        at = f * FRAME
        for i, s in enumerate(clip):
            if at + i < len(expected):
                expected[at + i] += max(-32767, min(32767, s * gain)) if gain else s
    over = sum(1 for e in expected if abs(e) > 32767)
    worst = max(abs(e - l) for e, l in zip(limit(expected), left))
    ok(worst <= 2, "the WAV is the sum of whole sounds at those times (largest difference %d of 32767; %d samples above full scale turned down)"
       % (worst, over))
    ok(list(left) == list(right), "left and right channels equal" if mono else "both channels carry the sound")
    return heard


def typing(step):
    return ",".join("CHAR:%s@%d" % ("123456789012"[i], i * step) for i in range(12))


digits = "123456789012"
for step in (4, 3, 2):
    check("keyboard: 12 digits, one every %d frames (%.1f ms)" % (step, step * 1000 / 60), PAD, typing(step),
          [(i * step, "Ok") for i in range(12)])

check("mouse: 12 digits clicked, one every 4 frames", PAD,
      ",".join("MCLICK:%d:%d@%d" % (KEY[digits[i]][0], KEY[digits[i]][1], i * 4) for i in range(12)),
      [(i * 4, "Ok") for i in range(12)])
check("mouse: a double click on one key (3 frames apart)", PAD,
      "MCLICK:%d:%d@0,MCLICK:%d:%d@3" % (KEY["5"] + KEY["5"]), [(0, "Ok"), (3, "Ok")])
check("pad: A pressed 12 times, one every 4 frames", PAD, ",".join("A@%d" % (i * 4) for i in range(12)),
      [(i * 4, "Ok") for i in range(12)])
check("two keys in the same frame both sound", PAD, "CHAR:1@0,CHAR:2@0", [(0, "Ok"), (0, "Ok")])
check("a 13th digit: the thud, no click", PAD, typing(4) + ",CHAR:7@120",
      [(i * 4, "Ok") for i in range(12)] + [(120, "Bump")])
check("the 13th by mouse and by pad: one thud each, not a click and a thud", PAD,
      typing(4) + ",MCLICK:%d:%d@120,A@180" % KEY["7"], [(i * 4, "Ok") for i in range(12)] + [(120, "Bump"), (180, "Bump")])
check("Enter with 5 digits: the thud only", PAD, ",".join("CHAR:%d@%d" % (i + 1, i * 4) for i in range(5)) + ",ENTER@90",
      [(i * 4, "Ok") for i in range(5)] + [(90, "Bump")])
# Accept with the pad full asks for the click and then for the box's own sound:
# one press, so only the later one is heard, as it always was. (The test's
# search then answers after a second, with a click.)
refs["Dialog"] = refs["Ok"]  # the same built-in sound
check("Enter with 12 digits: the box's sound takes the click's place", PAD, typing(4) + ",ENTER@120",
      [(i * 4, "Ok") for i in range(12)] + [(120, "Dialog"), (179, "Ok")])
check("erase: the way-back sound; erase on an empty pad: the thud", PAD, "CHAR:1@0,BKSP@60,BKSP@120",
      [(0, "Ok"), (60, "Back"), (120, "Bump")])
check("erase by mouse and by B", PAD, "CHAR:1@0,CHAR:2@4,MCLICK:%d:%d@60,B@120" % KEY["erase"],
      [(0, "Ok"), (4, "Ok"), (60, "Back"), (120, "Back")])
check("moving the cursor and pressing: both whole", PAD, "RIGHT@0,A@2,DOWN@4,A@6",
      [(0, "Move"), (2, "Ok"), (4, "Move"), (6, "Ok")])
check("mono sound on: 12 digits every 3 frames", "a11y:mono=on:" + PAD, typing(3), [(i * 3, "Ok") for i in range(12)], mono=True)

# A key held down: the keyboard sends it again some 30 times a second.
check("a digit held on a full pad: one thud, then silence", PAD,
      typing(4) + "," + ",".join("REPEAT:7@%d" % (120 + 2 * i) for i in range(20)),
      [(i * 4, "Ok") for i in range(12)] + [(120, "Bump")])
check("erase held: every digit's way-back sound, one thud on the empty pad, then silence", PAD,
      "CHAR:1@0,CHAR:2@4,CHAR:3@8,BKSP@60," + ",".join("REPEAT:<@%d" % (62 + 2 * i) for i in range(20)),
      [(0, "Ok"), (4, "Ok"), (8, "Ok"), (60, "Back"), (62, "Back"), (64, "Back"), (66, "Bump")])
check("after a held key, a new press thuds again", PAD, "BKSP@0,REPEAT:<@30,REPEAT:<@32,BKSP@90",
      [(0, "Bump"), (90, "Bump")])
check("a digit held on a pad with room types on", PAD, "CHAR:1@0,REPEAT:1@4,REPEAT:1@8", [(0, "Ok"), (4, "Ok"), (8, "Ok")])

# Sounds as loud as 16 bits allow (the console's own can be): one alone is not
# touched, several together never go past full scale.
peak = max(abs(s) for s in refs["Ok"])
GAIN = 32767 // peak + 2
print("loud sounds: every sound %d times as loud, held at full scale" % GAIN)
left, right, log = run(PAD, "CHAR:1@0", GAIN)
loud = [max(-32767, min(32767, s * GAIN)) for s in refs["Ok"]]
ok(max(abs(s) for s in loud) == 32767, "the reference click reaches full scale")
ok(list(left[:len(loud)]) == loud and not any(left[len(loud):]), "a full-scale click alone comes out sample for sample")
check("loud: 12 digits, one every 4 frames (no overlap)", PAD, typing(4), [(i * 4, "Ok") for i in range(12)], gain=GAIN)     if len(refs["Ok"]) <= 4 * FRAME else None
check("loud: 12 digits, one every 2 frames (overlapping)", PAD, typing(2), [(i * 2, "Ok") for i in range(12)], gain=GAIN)

shutil.rmtree(ROOT, ignore_errors=True)
print("FAILED: %d check(s)" % fails if fails else "all checks passed")
sys.exit(1 if fails else 0)
