#!/bin/bash
# Checks that games' titles, publishers and icons follow the menu's language (data.cpp,
# ScanLibrary / RetitleGames; nsw.cpp, LanguageOrder), end to end and offscreen:
#   cmd //c tools\\build_titles.bat && bash tools/titles_test.sh
# The games are stand-in dumps made by tools/make_fake_nsp.py (a made-up key, a different
# title, publisher and icon per language); NSW-Home runs on a data folder of its own in the
# temporary directory, with a config written here (set up, one user, its own keys folder, no
# emulator), so nothing of this PC's emulators or of the real data folder is read or written.
#   EXE=<program>        the build to test (default build/dev.exe)
#   OLD=<program>        also check both ways against that older build (the released 0.1.0):
#                        what it cached is corrected, and it starts on what this one wrote
#   T=<folder>           where to work (default: nswhome_titles_test in the temporary directory;
#                        it is emptied first). The pictures to look at are left in <folder>/shots.
cd "$(dirname "$0")/.."
EXE=${EXE:-./build/dev.exe}
T=${T:-${TMPDIR:-/tmp}/nswhome_titles_test}
rm -rf "$T"
mkdir -p "$T/data" "$T/appdata" "$T/games" "$T/keys" "$T/shots" "$T/keep"
W() { cygpath -w "$1"; }
export NSWHOME_DATA="$(W "$T/data")" NSWHOME_EMUDATA="$(W "$T/appdata")"
LIB="$T/data/library.json"
fails=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fails=$((fails+1)); }
expect() { if [ "$2" = "$3" ]; then ok "$1: $3"; else bad "$1: wanted [$3], got [$2]"; fi; }

FULL=0100abcd12340000; NOEN=0100abcd56780000; ICON=0100abcd9abc0000; ONLY=0100abcddef00000
mk() { python tools/make_fake_nsp.py "$T/games/$1.nsp" "$T/keys" "$2" "${@:3}"; }
# Six languages, each with its icon.
mk full $FULL "0=Test Game (US English)|Pub US" "1=Test Game (UK English)|Pub UK" "2=テストゲーム|Pub JP" "3=Jeu de test|Pub FR" \
  "5=Juego de prueba (Latino)|Pub LATAM" "6=Juego de prueba (España)|Pub ES"
# No English at all.
mk noen $NOEN "2=日本語だけ|Pub JP" "3=Seulement FR|Pub FR"
# English and Spanish titles, but only the English icon.
mk icon $ICON "0=One Icon (US English)|Icon US" "6=Un icono (España)|Icon ES|-"
# One title, in the language no other language's list has.
mk only $ONLY "15=Somente Brasil|Pub BR"

# The config of an install that has been set up: `$1` its language ("" = none written).
conf() {
python - "$(W "$T")" "$1" <<'PY'
import json, os, sys
t, lang = sys.argv[1], sys.argv[2]
c = {"dark": False, "setupDone": True, "friendsAsked": True, "emuIdent": 1, "menuStyle": 1, "currentUser": 0,
     "users": [{"id": "00000000000000010000000000000000", "name": "Tester", "friendCode": "123456789012"}],
     "ownKeys": os.path.join(t, "keys"), "gameDirs": [os.path.join(t, "games")],
     "emulators": {}, "perGame": {}, "console": {"system.language": lang} if lang else {}, "played": {}}
json.dump(c, open(os.path.join(t, "data", "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
PY
}
shot() { "$EXE" --no-setup --shot "$1" "$(W "$T/shots/$2.png")" || bad "$1: exit $?"; }
# One field of a game's cache entry: lib <title id> <field>   (names: the languages it holds)
lib() {
python - "$(W "$LIB")" "$1" "$2" <<'PY'
import io, json, sys
sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding='utf-8', newline='\n')
for v in json.load(open(sys.argv[1], encoding='utf-8')).values():
    if v['titleId'] == sys.argv[2]:
        x = v.get(sys.argv[3], '-')
        print(','.join(str(n[0]) for n in x) if sys.argv[3] == 'names' else x)
PY
}
# The language of the icon file a game has now.
icon() { grep -a -o 'ICON-[A-Za-z]*' "$T/data/icons/$1.jpg" 2>/dev/null | head -1 | sed 's/ICON-//'; }
# Cache entries as a version from before this change writes them: Spanish first, no mark.
old_cache() {
python - "$(W "$LIB")" <<'PY'
import json, sys
d = json.load(open(sys.argv[1], encoding='utf-8'))
for v in d.values():
    names = {n[0]: n for n in v.pop('names')}
    for k in ('v', 'icons', 'iconLang'): v.pop(k)
    for l in (6, 5, 0, 1) + tuple(range(16)):
        if l in names:
            v['name'], v['publisher'] = names[l][1], names[l][2]
            break
json.dump(d, open(sys.argv[1], 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
PY
for id in $FULL $NOEN $ICON $ONLY; do printf 'ICON-Old' > "$T/data/icons/$id.jpg"; done
}

echo "1. the console's order of languages (nsw::LanguageOrder)"
if [ -x build/titles_test.exe ]; then
cat > "$T/orders.txt" <<'TABLE'
AmericanEnglish: 0,1,5,7,3,4,6,8,9,10,11,2,14,13,12
BritishEnglish: 1,0,3,4,6,8,9,10,11,5,7,2,14,13,12
Japanese: 2,0,1,5,7,3,4,6,8,9,10,11,14,13,12
French: 3,7,1,0,4,6,8,9,10,11,5,2,14,13,12
German: 4,1,0,3,6,8,9,10,11,5,7,2,14,13,12
LatinAmericanSpanish: 5,6,0,1,10,7,3,8,4,9,11,2,14,13,12
Spanish: 6,5,1,0,3,4,8,9,10,11,7,2,14,13,12
CanadianFrench: 7,3,0,1,5,6,4,8,9,10,11,2,14,13,12
Italian: 8,1,0,3,4,6,9,10,11,5,7,2,14,13,12
Dutch: 9,1,0,3,4,6,8,10,11,5,7,2,14,13,12
Portuguese: 10,1,0,3,4,6,8,9,11,5,7,2,14,13,12
Russian: 11,1,0,3,4,6,8,9,10,5,7,2,14,13,12
Korean: 12,0,1,5,7,3,4,6,8,9,10,11,2,14,13
TraditionalChinese: 13,14,0,1,2,5,7,3,4,6,8,9,10,11,12
SimplifiedChinese: 14,13,0,1,2,5,7,3,4,6,8,9,10,11,12
BrazilianPortuguese: 15,10,5,0,1,2,3,4,6,8,9,7,11,12,14,13
ok
TABLE
  if ./build/titles_test.exe | tr -d '\r' | diff - "$T/orders.txt" > "$T/orders.diff"; then ok "16 lists as the table, each language once"; else bad "lists differ:"; cat "$T/orders.diff"; fi
else
  bad "build/titles_test.exe is missing (tools\\build_titles.bat builds it)"
fi

echo "2. a first search in each language (no cache): title | publisher | icon"
# language, then what each game shows
while IFS='~' read -r code full noen icn; do
  rm -rf "$LIB" "$T/data/icons"
  conf $code
  shot home scan_$code
  expect "$code, six languages" "$(lib $FULL name) | $(lib $FULL publisher) | $(icon $FULL)" "$full"
  expect "$code, Japanese and French only" "$(lib $NOEN name) | $(icon $NOEN)" "$noen"
  expect "$code, one icon" "$(lib $ICON name) | $(icon $ICON)" "$icn"
  expect "$code, Brazilian only" "$(lib $ONLY name) | $(icon $ONLY)" "Somente Brasil | BrazilianPortuguese"
done <<'CASES'
USen~Test Game (US English) | Pub US | AmericanEnglish~Seulement FR | French~One Icon (US English) | AmericanEnglish
EUen~Test Game (UK English) | Pub UK | BritishEnglish~Seulement FR | French~One Icon (US English) | AmericanEnglish
EUes~Juego de prueba (España) | Pub ES | Spanish~Seulement FR | French~Un icono (España) | AmericanEnglish
USes~Juego de prueba (Latino) | Pub LATAM | LatinAmericanSpanish~Seulement FR | French~Un icono (España) | AmericanEnglish
JPja~テストゲーム | Pub JP | Japanese~日本語だけ | Japanese~One Icon (US English) | AmericanEnglish
EUfr~Jeu de test | Pub FR | French~Seulement FR | French~One Icon (US English) | AmericanEnglish
USfr~Jeu de test | Pub FR | French~Seulement FR | French~One Icon (US English) | AmericanEnglish
EUde~Test Game (UK English) | Pub UK | BritishEnglish~Seulement FR | French~One Icon (US English) | AmericanEnglish
USpt~Juego de prueba (Latino) | Pub LATAM | LatinAmericanSpanish~日本語だけ | Japanese~One Icon (US English) | AmericanEnglish
KRko~Test Game (US English) | Pub US | AmericanEnglish~Seulement FR | French~One Icon (US English) | AmericanEnglish
CNzh~Test Game (US English) | Pub US | AmericanEnglish~日本語だけ | Japanese~One Icon (US English) | AmericanEnglish
CASES
rm -rf "$LIB" "$T/data/icons"
conf ""
shot home scan_none
expect "no language in a config that was set up: Spanish, as before" "$(lib $FULL name)" "Juego de prueba (España)"

echo "3. the language changes: titles from the cache alone, icons from the dumps"
rm -rf "$LIB" "$T/data/icons"
conf USen
shot home change_1_usen
expect "English first" "$(lib $FULL name) | $(icon $FULL) | $(lib $FULL names)" "Test Game (US English) | AmericanEnglish | 0,1,2,3,5,6"
# The dumps become unreadable (all zeros) with the size and the time they had.
python - "$(W "$T/games")" "$(W "$T/keep")" zero <<'PY'
import os, shutil, sys
games, keep, what = sys.argv[1:4]
for n in os.listdir(games):
    p = os.path.join(games, n)
    st = os.stat(p)
    shutil.copyfile(p, os.path.join(keep, n))
    open(p, 'wb').write(bytes(st.st_size))
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
PY
conf JPja
shot home change_2_jpja_unreadable
expect "Japanese with no dump to read: the title changes" "$(lib $FULL name) | $(lib $FULL publisher) | $(lib $NOEN name)" "テストゲーム | Pub JP | 日本語だけ"
expect "... the icon waits for the dump" "$(icon $FULL) | $(lib $FULL iconLang) | $(lib $FULL v)" "AmericanEnglish | 0 | 2"
conf EUfr
shot home change_3_eufr_unreadable
expect "French, still unreadable" "$(lib $FULL name) | $(lib $NOEN name) | $(lib $ICON name)" "Jeu de test | Seulement FR | One Icon (US English)"
python - "$(W "$T/games")" "$(W "$T/keep")" <<'PY'
import os, sys
games, keep = sys.argv[1:3]
for n in os.listdir(games):
    p = os.path.join(games, n)
    st = os.stat(p)
    open(p, 'wb').write(open(os.path.join(keep, n), 'rb').read())
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
PY
shot home change_4_eufr
expect "the dumps are back: the icon follows" "$(lib $FULL name) | $(icon $FULL) | $(lib $FULL iconLang)" "Jeu de test | French | 3"

echo "4. a cache written before titles followed the language (Spanish, no mark) is put right by itself"
conf EUes
shot home old_0
old_cache
cp "$LIB" "$T/library_old.json"
expect "the old cache" "$(lib $FULL name) | $(lib $FULL v) | $(lib $ICON name)" "Juego de prueba (España) | - | Un icono (España)"
conf USen
cp "$T/data/config.json" "$T/config_before.json"
shot home old_1_usen
expect "first start in English" "$(lib $FULL name) | $(lib $FULL publisher) | $(icon $FULL) | $(lib $FULL v)" "Test Game (US English) | Pub US | AmericanEnglish | 2"
expect "... every game" "$(lib $NOEN name) | $(lib $ICON name) | $(lib $ONLY name)" "Seulement FR | One Icon (US English) | Somente Brasil"

echo "5. the old cache while the keys are missing: kept as it is, then put right"
cp "$T/library_old.json" "$LIB"
mv "$T/keys/prod.keys" "$T/keys/prod.keys.away"
shot home nokeys_1
expect "no keys: the old entry stays" "$(lib $FULL name) | $(lib $FULL titleId) | $(lib $FULL v)" "Juego de prueba (España) | $FULL | -"
mv "$T/keys/prod.keys.away" "$T/keys/prod.keys"
shot home nokeys_2
expect "keys back" "$(lib $FULL name) | $(lib $FULL v)" "Test Game (US English) | 2"

echo "6. the test state lang:<code>:<state> shows that language's titles"
conf USen
shot home state_usen
shot lang:JPja:home state_jpja
expect "lang:JPja:home" "$(lib $FULL name) | $(icon $FULL)" "テストゲーム | Japanese"
shot lang:USen:home state_usen_again
expect "lang:USen:home after it" "$(lib $FULL name) | $(icon $FULL)" "Test Game (US English) | AmericanEnglish"
if cmp -s "$T/shots/state_usen.png" "$T/shots/state_jpja.png"; then bad "the two pictures are the same"; else ok "the pictures differ"; fi
if cmp -s "$T/shots/state_usen.png" "$T/shots/state_usen_again.png"; then ok "English again: the same picture as at first"; else bad "English again differs from the first picture"; fi

echo "7. the language is chosen in Settings while the menu runs: the home row changes with it"
# Settings > System > Language: the row that opens a list of the 16 languages.
SEC=17; ROW=5
conf USen
"$EXE" --no-setup --shot "langrow:s:$SEC:$ROW@$(W "$T/choices.txt")" "$(W "$T/shots/picker.png")"
conf USen
if [ "$(cat "$T/choices.txt" 2>/dev/null)" = 16 ]; then
  mkdir -p "$T/shots/live"
  # Six rows down from English (United States) is Spanish; accept; back to the home menu.
  "$EXE" --no-setup --shotseq "langrow:s:$SEC:$ROW" "$(W "$T/shots/live")" 160 "DOWN@5,DOWN@10,DOWN@15,DOWN@20,DOWN@25,DOWN@30,A@45,HOME@90" || bad "exit $?"
  expect "the config" "$(grep -o '"system.language": "[^"]*"' "$T/data/config.json")" '"system.language": "EUes"'
  expect "the games" "$(lib $FULL name) | $(icon $FULL) | $(lib $ICON name)" "Juego de prueba (España) | Spanish | Un icono (España)"
  cp "$T/shots/live/f_040.png" "$T/shots/live_1_list.png"; cp "$T/shots/live/f_159.png" "$T/shots/live_2_home.png"
else
  bad "Settings section $SEC row $ROW is not the language row any more (it offers [$(cat "$T/choices.txt" 2>/dev/null)] choices): update SEC and ROW"
fi

echo "8. the config file is not touched by any of it"
conf USen
cp "$T/data/config.json" "$T/config_before.json"
shot home config_1; shot lang:JPja:home config_2
if cmp -s "$T/data/config.json" "$T/config_before.json"; then ok "config.json byte-identical after two starts"; else bad "config.json changed"; fi

if [ -n "$OLD" ]; then
  echo "9. against the older build $OLD"
  rm -rf "$LIB" "$T/data/icons"
  conf USen
  "$OLD" --no-setup --shot home "$(W "$T/shots/older_1.png")" || bad "older build: exit $?"
  expect "the older build, English menu: Spanish title (the fault)" "$(lib $FULL name) | $(lib $FULL v)" "Juego de prueba (España) | -"
  cp "$T/data/config.json" "$T/config_older.json"
  shot home older_2_new
  expect "this build on its data" "$(lib $FULL name) | $(icon $FULL) | $(lib $FULL v)" "Test Game (US English) | AmericanEnglish | 2"
  cp "$LIB" "$T/library_new.json"
  "$OLD" --no-setup --shot home "$(W "$T/shots/older_3_back.png")"
  expect "the older build on this build's cache: starts, and shows the title it was given" "$? | $(lib $FULL name) | $(lib $FULL v)" "0 | Test Game (US English) | -"
  shot home older_4_new
  expect "and forward again" "$(lib $FULL name) | $(lib $FULL v)" "Test Game (US English) | 2"
  python - "$(W "$T/config_older.json")" "$(W "$T/data/config.json")" <<'PY'
import json, sys
a, b = (json.load(open(f, encoding='utf-8')) for f in sys.argv[1:3])
lost = [k for k in a if k not in b or a[k] != b[k]]
print('  ok   config.json: nothing the older build wrote is lost or changed' if not lost else '  FAIL config.json differs in %s' % lost)
sys.exit(1 if lost else 0)
PY
  fails=$((fails+$?))
fi

echo
echo "pictures: $(W "$T/shots")"
[ $fails = 0 ] && echo "ALL OK" || echo "FAILURES: $fails"
exit $fails
