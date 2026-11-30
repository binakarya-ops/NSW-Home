#!/bin/bash
# All Software's orders and the software groups (issue #23), offscreen, on a library of six
# stand-in dumps with known titles, publishers and play times (tools/groups_check.py):
#   - each of the four orders puts the grid in exactly the expected order, in both styles,
#     light and dark; the HOME row is the same whatever All Software's order is;
#   - the order chosen with X is saved and is there again at the next start;
#   - a group is made (name on the keyboard, software ticked), renamed and deleted (its games
#     stay in the library); its software is edited with the ticks; a game is put in a second
#     group and taken out of one from its options;
#   - a member the library does not have is not shown and is kept;
#   - the same by mouse;
#   - pictures of every new screen in both styles and themes, kept in $T/shots.
#   bash tools/groups_test.sh
#   EXE=<program>   the build to test (default build/dev.exe)
#   T=<folder>      where to work (default: nswhome_groups_test in the temporary directory; emptied first)
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_groups_test}
rm -rf "$T"
mkdir -p "$T/appdata" "$T/empty" "$T/shots" "$T/seq"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
unset NSWHOME_LIVE DOCKSIDE_LIVE NSWHOME_LANGMISS
nsw() { USERPROFILE="$(W "$T/empty")" LOCALAPPDATA="$(W "$T/empty")" ProgramFiles="$(W "$T/empty")" "$@"; }
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }
G() { python tools/groups_check.py "$@"; }
seed() { G setup "$(W "$T")"; G set "$(W "$T")" "$1"; }
q() { G q "$(W "$T")" "$1"; }
# run <state> <frames> [script]: the last frame is $T/last.png
run() {
    rm -rf "$T/seq"; mkdir -p "$T/seq"
    nsw "$EXE" --shotseq "$1" "$(W "$T/seq")" "$2" "${3:-NOP@0}" >/dev/null 2>&1 || bad "$1: exit $?"
    cp "$(ls "$T/seq"/*.png | tail -1)" "$T/last.png" 2>/dev/null
}
keep() { cp "$T/last.png" "$T/shots/$1.png"; }
order() { # order <what> <style> <ids>
    if G order "$(W "$T/last.png")" "$2" "$3"; then ok "$1"; else bad "$1"; fi
}
same() { # same <what> <a.png> <b.png>: the two pictures are identical
    if python -c "import sys; from PIL import Image, ImageChops; a,b=[Image.open(p).convert('RGB') for p in sys.argv[1:3]]; sys.exit(ImageChops.difference(a,b).getbbox() is not None)" "$(W "$2")" "$(W "$3")"; then ok "$1"; else bad "$1"; fi
}
typed() { # typed <text> <first frame>: a script typing it, then Enter
    python -c "import sys; s=sys.argv[1]; f=int(sys.argv[2]); print(','.join('CHAR:%s@%d' % (ch, f + 2 * i) for i, ch in enumerate(s)) + ',ENTER@%d' % (f + 4 + 2 * len(s)))" "$1" "$2"
}

DELTA=0100000000010000 ALPHA=0100000000020000 CHARLIE=0100000000030000 BRAVO=0100000000040000 ECHO=0100000000050000 FOX=0100000000060000
ORD0="$ECHO,$ALPHA,$DELTA,$CHARLIE,$BRAVO,$FOX"   # last played; never played by title
ORD1="$ALPHA,$ECHO,$DELTA,$CHARLIE,$BRAVO,$FOX"   # the user's time; none by title
ORD2="$ALPHA,$BRAVO,$CHARLIE,$DELTA,$ECHO,$FOX"   # title, whatever the case
ORD3="$ECHO,$ALPHA,$FOX,$BRAVO,$DELTA,$CHARLIE"   # publisher, then title; none last
ORDS=("$ORD0" "$ORD1" "$ORD2" "$ORD3")

echo "1. the four orders, both styles, light and dark"
for st in "2 0" "2 1" "1 0" "1 1"; do
    set -- $st
    for s in 0 1 2 3; do
        seed "{'menuStyle': $1, 'dark': bool($2), 'allSort': $s}"
        run all 90
        order "style $1 dark $2: order $s" $1 "${ORDS[$s]}"
        keep "all-s$1-d$2-sort$s"
    done
done

echo "2. the HOME row keeps its order"
for s in 1 2; do
    seed "{'menuStyle': $s, 'allSort': 0}"; run home 60; cp "$T/last.png" "$T/home0.png"
    seed "{'menuStyle': $s, 'allSort': 3}"; run home 60
    same "style $s: HOME with the publisher order is HOME with the last played one" "$T/home0.png" "$T/last.png"
done

echo "3. X chooses the order; it is saved and there at the next start"
for s in 1 2; do
    seed "{'menuStyle': $s, 'allSort': 0}"
    run all 160 "RIGHT@60,X@75,DOWN@95,DOWN@100,A@115"
    expect "style $s: saved order" "$(q "c['allSort']")" "2"
    order "style $s: the grid in title order" $s "$ORD2"
    run all 90
    order "style $s: still in title order at the next start" $s "$ORD2"
    seed "{'menuStyle': $s, 'allSort': 2}"
    run all 140 "RIGHT@60,RIGHT@65,X@75,DOWN@95,DOWN@100,A@115,STATE@130"
    expect "style $s: publisher order saved" "$(q "c['allSort']")" "3"
done

echo "4. a group is made from All Software: R, Crear grupo, a name, three games ticked"
for s in 1 2; do
    seed "{'menuStyle': $s, 'allSort': 2}"
    SCRIPT="R@70,A@90,$(typed RPG 110),A@200,RIGHT@210,A@215,RIGHT@220,RIGHT@225,A@230,PLUS@250"
    run all 330 "$SCRIPT"
    keep "groups-after-create-s$s"
    expect "style $s: one group" "$(q "len(c['groups'])")" "1"
    expect "style $s: its name" "$(q "c['groups'][0]['name']")" "RPG"
    expect "style $s: its software, in the order ticked" "$(q "','.join(name(i) for i in c['groups'][0]['members'])")" "alpha,Bravo,Delta"
    run all 90
    order "style $s: All Software still has every game" $s "$ORD2"
done
seed "{'menuStyle': 1}"
run all 120 "R@20,A@40,ESC@60,B@80"
expect "a cancelled name makes no group" "$(q "len(c.get('groups', []))")" "0"
run all 160 "R@20,A@40,$(typed Vacio 50),PLUS@100,A@120,B@130,B@140"
expect "no group without software" "$(q "len(c.get('groups', []))")" "0"

GRP="'groups': [{'id': 'g1', 'name': 'Uno', 'members': ['$FOX', '$ALPHA', '$DELTA']}, {'id': 'g2', 'name': 'Dos', 'members': ['$ECHO']}], 'groupSeq': 3"

echo "5. a group's grid, its order, and the pictures"
for st in "2 0" "2 1" "1 0" "1 1"; do
    set -- $st
    seed "{'menuStyle': $1, 'dark': bool($2), 'allSort': 2, $GRP}"
    run group-view 90
    order "style $1 dark $2: the group's games in title order" $1 "$ALPHA,$DELTA,$FOX"
    keep "group-view-s$1-d$2"
    run groups 90 "RIGHT@60"
    keep "groups-s$1-d$2"
    run group-pick 90
    keep "group-pick-s$1-d$2"
    run group-opts 60
    keep "group-opts-s$1-d$2"
    run opts-addgroup 60
    keep "opts-addgroup-s$1-d$2"
done
seed "{'menuStyle': 1, 'allSort': 1, $GRP}"
run group-view 60 "X@20,DOWN@30,DOWN@35,DOWN@40,A@50"
order "the group's own order (publisher)" 1 "$ALPHA,$FOX,$DELTA"
expect "a group's order is not saved" "$(q "c['allSort']")" "1"
seed "{'menuStyle': 1, 'groups': [], 'groupSeq': 1}"
run groups 60
keep "groups-empty-s1"

echo "6. editing a group's software with the ticks"
seed "{'menuStyle': 1, 'allSort': 2, $GRP}"
# title order: alpha (a member: taken out), Bravo, Charlie (put in)
run group-pick 90 "A@20,RIGHT@30,RIGHT@35,A@40,PLUS@60"
expect "members" "$(q "','.join(name(i) for i in c['groups'][0]['members'])")" "Foxtrot,Delta,Charlie"
run group-pick 90 "A@20,B@40,A@60"
expect "B and Descartar keep the group as it was" "$(q "','.join(name(i) for i in c['groups'][0]['members'])")" "Foxtrot,Delta,Charlie"

echo "7. from a game's options: into a second group, out of one"
seed "{'menuStyle': 1, 'allSort': 0, $GRP}"
# games[0] is Echo, in "Dos"; the list: Crear grupo nuevo, Uno, Dos
run opts-addgroup 60 "DOWN@20,A@30"
expect "Echo in two groups" "$(q "sum('$ECHO' in g['members'] for g in c['groups'])")" "2"
expect "added at the end of Uno" "$(q "name(c['groups'][0]['members'][-1])")" "Echo"
run opts-addgroup 60 "DOWN@20,DOWN@25,A@30"
expect "Echo taken out of Dos" "$(q "c['groups'][1]['members']")" "[]"
run opts-addgroup 90 "A@20,$(typed Nuevo 30)"
expect "a new group from the options, with the game in it" "$(q "[(g['name'], g['members']) for g in c['groups'][2:]]")" "[('Nuevo', ['$ECHO'])]"
expect "ids are not reused" "$(q "c['groups'][2]['id']")" "g3"

echo "8. rename and delete"
seed "{'menuStyle': 1, $GRP}"
run group-opts 90 "DOWN@20,A@30,BKSP@40,BKSP@42,BKSP@44,$(typed Juegos 50)"
expect "renamed" "$(q "c['groups'][0]['name']")" "Juegos"
run group-opts 90 "DOWN@20,DOWN@25,A@30,A@50"
expect "deleted" "$(q "[g['name'] for g in c['groups']]")" "['Dos']"
G set "$(W "$T")" "{'allSort': 0}"
run all 60
order "every game still in All Software" 1 "$ORD0"
seed "{'menuStyle': 2, $GRP}"
run group-view 160 "Y@60,DOWN@80,DOWN@85,A@95,A@120"
expect "style 2: deleted from the group's own grid (Y)" "$(q "[g['name'] for g in c['groups']]")" "['Dos']"

echo "9. a member the library does not have"
GONE=0100000000990000
seed "{'menuStyle': 1, 'allSort': 2, 'groups': [{'id': 'g1', 'name': 'Uno', 'members': ['$GONE', '$ECHO']}]}"
run group-view 60
order "not shown" 1 "$ECHO"
run group-pick 90 "A@20,PLUS@40"
expect "kept after an edit" "$(q "c['groups'][0]['members']")" "['$GONE', '$ECHO', '$ALPHA']"
# the game comes back: its folder has it again (with Foxtrot's picture, to be told by its colour)
python - "$(W "$T")" <<'PY2'
import json, os, shutil, sys
t = sys.argv[1]
lib = json.load(open(os.path.join(t, "data", "library.json"), encoding="utf-8"))
k = next(k for k, v in lib.items() if v["titleId"] == "0100000000060000")
v = dict(lib[k]); v["titleId"] = "0100000000990000"; v["name"] = "Zulu"
p = os.path.join(t, "games", "Zulu.nsp"); open(p, "wb").write(b"\0" * 4096)
st = os.stat(p); v["size"] = st.st_size; v["mtime"] = str(st.st_mtime_ns // 100 + 116444736000000000)
lib[os.path.abspath(p).lower()] = v
json.dump(lib, open(os.path.join(t, "data", "library.json"), "w", encoding="utf-8"), indent=1)
icons = os.path.join(t, "data", "icons")
shutil.copy(os.path.join(icons, "0100000000060000.jpg"), os.path.join(icons, "0100000000990000.jpg"))
PY2
run group-view 60
order "shown again when the library has it again" 1 "$ALPHA,$ECHO,$FOX"
keep "group-view-back"

echo "10. by mouse"
for s in 1 2; do
    seed "{'menuStyle': $s, 'allSort': 2}"
    if [ $s = 2 ]; then TAB="MCLICK:720:45"; else TAB="R"; fi
    # the Grupos tab (style 1: R), the create tile, a name, a click on the first tile, + to take it
    SCRIPT="$TAB@70,MCLICK:248:210@100,$(typed Raton 120),MCLICK:248:210@220,PLUS@250"
    [ $s = 1 ] && SCRIPT="R@20,MCLICK:150:206@40,$(typed Raton 60),MCLICK:150:206@120,PLUS@140"
    run all 320 "$SCRIPT"
    expect "style $s: a group made by mouse" "$(q "[(g['name'], [name(i) for i in g['members']]) for g in c.get('groups', [])]")" "[('Raton', ['alpha'])]"
    seed "{'menuStyle': $s, 'allSort': 0}"
    if [ $s = 2 ]; then
        # (the click leaves the menu in pointer mode: the first DOWN only brings the focus back)
        run all 140 "MCLICK:1150:110@70,DOWN@85,DOWN@90,DOWN@95,A@105"
    else
        run all 60 "MCLICK:1180:68@10,DOWN@20,DOWN@25,A@35"
    fi
    expect "style $s: the order's label opens the orders" "$(q "c['allSort']")" "2"
done

echo "11. configs edited by hand, limits"
seed "{'menuStyle': 1, 'groups': [{'id': 'g1', 'name': 'Uno', 'members': ['$ALPHA']}, {'id': 'g1', 'name': 'Copia', 'members': ['$ECHO']}], 'groupSeq': 2}"
run group-opts 90 "DOWN@20,DOWN@25,A@30,A@50"
expect "a second group with the same id is dropped; deleting leaves none" "$(q "[g['name'] for g in c['groups']]")" "[]"
seed "{'menuStyle': 1, 'allSort': 0, 'groups': [{'id': 'g7', 'name': '   ', 'members': ['$FOX']}, {'id': 'g8', 'name': 'Un nombre mucho mas largo que veinte', 'members': ['$FOX']}], 'groupSeq': 9}"
run opts-addgroup 60 "DOWN@20,A@30"
expect "an empty name becomes Grupo, a long one is cut to 20" "$(q "[g['name'] for g in c['groups']]")" "['Grupo', 'Un nombre mucho mas ']"
seed "{'menuStyle': 1, 'allSort': 0, 'groups': [{'id': 'g2147483647', 'name': 'Big', 'members': ['$FOX']}, {'id': 'g1', 'name': 'One', 'members': ['$FOX']}], 'groupSeq': 9999999999}"
run opts-addgroup 90 "A@20,$(typed Nuevo 30)"
expect "a huge id or counter does not overflow; the new id is not in use" "$(q "[g['id'] for g in c['groups']]")" "['g2147483647', 'g1', 'g2']"
expect "the counter saved is sane" "$(q "c['groupSeq']")" "3"
seed "{'menuStyle': 1, 'allSort': 2, $GRP}"
# title order: alpha, Bravo, Charlie, Delta, Echo, Foxtrot; Uno has alpha, Delta, Foxtrot: all three unticked
run group-pick 120 "A@20,RIGHT@30,RIGHT@35,RIGHT@40,A@45,RIGHT@50,RIGHT@55,A@60,PLUS@75"
expect "an existing group cannot be left with no software" "$(q "','.join(name(i) for i in c['groups'][0]['members'])")" "Foxtrot,alpha,Delta"

echo "12. every new string has an English line"
for st in all groups group-view group-pick group-opts opts-addgroup groups-empty; do
    for s in 1 2; do
        seed "{'menuStyle': $s, 'console': {'system.language': 'USen'}, $GRP}"
        rm -f "$T/miss.txt"
        NSWHOME_LANGMISS="$(W "$T/miss.txt")" run $st 60 "X@30"
        # (blank lines and the stand-in dumps' publisher are not menu text)
        python -c "import sys,os
p=sys.argv[1]
b=open(p,'rb').read() if os.path.exists(p) else b''
t=b.decode('utf-16') if b[:2] in (b'\xff\xfe',b'\xfe\xff') else b.decode('utf-8','replace')
open(sys.argv[2],'w',encoding='utf-8').write(''.join(l.strip()+'\n' for l in t.splitlines() if l.strip() and l.strip(' |')!='Atlus'))" "$(W "$T/miss.txt")" "$(W "$T/miss2.txt")"
        if [ -s "$T/miss2.txt" ]; then bad "style $s $st: untranslated: $(tr '\n' '|' < "$T/miss2.txt")"; else ok "style $s $st: nothing untranslated"; fi
    done
done
echo "$fails failure(s); pictures in $T/shots"
exit $((fails > 0))
