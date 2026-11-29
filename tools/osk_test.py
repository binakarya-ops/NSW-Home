"""Steps for --shotseq that type a text on the text entry's on-screen keyboard with the pad alone
(ui.cpp, "the on-screen keyboard"), and checks on what was saved. Used by tools/osk_test.sh.

    python tools/osk_test.py plan "<text>" <first frame> [accept: A|PLUS|B]
        prints the script: the buttons that type <text> from where the keyboard opens (on
        "Aceptar", small letters, the letters' set), one every 4 frames, then the accept
        (A: walk to "Aceptar" and press it; PLUS: press +; B, or Bn: press B once or n times,
        each erasing a letter typed, the one after them backing out; B+: B, then +)
    python tools/osk_test.py name <config.json>
        prints the first user's nickname
"""
import json, sys

# The keyboard as OskLayout lays it out: three sets of four rows of 11 keys, small and capital
# (\1 erase, \2 case), and a bottom row of the set key (2 wide), space (4), Cancelar (2.5),
# Aceptar (2.5).
KEYS = [
    [("1234567890\1", "1234567890\1"), ("qwertyuiop-", "QWERTYUIOP-"), ("asdfghjklñ'", "ASDFGHJKLÑ'"),
     ("\2zxcvbnm,._", "\2ZXCVBNM,._")],
    [("1234567890\1", "1234567890\1"), ("áéíóúüñç¿¡-", "ÁÉÍÓÚÜÑÇ¿¡-"), ("àèìòùâêîôû'", "ÀÈÌÒÙÂÊÎÔÛ'"),
     ("\2äëïöãõåøœß", "\2ÄËÏÖÃÕÅØŒß")],
    [("1234567890\1", "1234567890\1"), ("!?#$%&*()/-", "!?#$%&*()/-"), ("@\":;+=[]{}'", "@\":;+=[]{}'"),
     ("\2<>|\\^~`€£_", "\2<>|\\^~`€£_")],
]
BOTTOM = [2.0, 4.0, 2.5, 2.5]


def widths(row):
    return [1.0] * 11 if row < 4 else BOTTOM


def mid(row, col):
    w = widths(row)
    return sum(w[:col]) + w[col] / 2


class Pad:
    def __init__(self):
        self.row, self.col, self.x = 4, 3, -1.0
        self.page, self.shift = 0, 0
        self.steps = []

    def press(self, b):
        self.steps.append(b)

    def move(self, b):
        """As OskMove."""
        self.press(b)
        n = len(widths(self.row))
        if b in ("LEFT", "RIGHT"):
            self.col = (self.col + (1 if b == "RIGHT" else n - 1)) % n
            self.x = mid(self.row, self.col)
            return
        to = self.row + (1 if b == "DOWN" else -1)
        if to < 0 or to > 4:
            return
        want = self.x if self.x >= 0 else mid(self.row, self.col)
        x, col = 0.0, len(widths(to)) - 1
        for i, w in enumerate(widths(to)):
            if want < x + w:
                col = i
                break
            x += w
        self.row, self.col, self.x = to, col, want

    def go(self, row, col):
        while self.row != row:
            self.move("DOWN" if row > self.row else "UP")
        n = len(widths(row))
        right = (col - self.col) % n
        for _ in range(right if right <= n - right else n - right):
            self.move("RIGHT" if right <= n - right else "LEFT")

    def type(self, ch):
        if ch == " ":
            self.press("X")
            return
        for page in [self.page] + [p for p in range(3) if p != self.page]:
            for r in range(4):
                lo, up = KEYS[page][r]
                for c in range(11):
                    if ch not in (lo[c], up[c]) or lo[c] in "\1\2":
                        continue
                    while self.page != page:
                        self.press("R")
                        self.page = (self.page + 1) % 3
                    if lo[c] != up[c]:
                        want_cap = ch == up[c]
                        while (self.shift != 0) != want_cap:
                            self.press("L")
                            self.shift = (self.shift + 1) % 3
                    self.go(r, c)
                    self.press("A")
                    if self.shift == 1:
                        self.shift = 0
                    return
        raise SystemExit("no key types %r" % ch)


def plan(text, first, accept):
    p = Pad()
    for ch in text:
        p.type(ch)
    if accept == "A":
        p.go(4, 3)
        p.press("A")
    elif accept == "PLUS":
        p.press("PLUS")
    elif accept.startswith("B"):  # B, Bn (n presses of B), B+ (B, then +)
        if accept == "B+":
            p.press("B")
            p.press("PLUS")
        else:
            for _ in range(int(accept[1:] or 1)):
                p.press("B")
    else:
        raise SystemExit("unknown accept %r" % accept)
    return ",".join("%s@%d" % (s, first + 4 * i) for i, s in enumerate(p.steps)), first + 4 * len(p.steps)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    if sys.argv[1] == "plan":
        script, end = plan(sys.argv[2], int(sys.argv[3]), sys.argv[4] if len(sys.argv) > 4 else "A")
        print(script)
    elif sys.argv[1] == "name":
        c = json.load(open(sys.argv[2], encoding="utf-8"))
        print(c["users"][0]["name"] if c.get("users") else "")
