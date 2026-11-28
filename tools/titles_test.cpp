// Checks the order in which a title is looked for per system language (src/nsw.cpp,
// LanguageOrder / LanguageIndex / PickLanguage). Built by tools\build_titles.bat into
// build\titles_test.exe; tools/titles_test.sh runs it and compares the lists it prints
// ("<language>: <numbers>") with the table written out there.
#include <cstdio>
#include <string>
#include <vector>

#include "../src/nsw.h"

static int fails = 0;

static void check(bool ok, const char* what, const char* name) {
    if (ok) return;
    printf("FAIL %s: %s\n", name, what);
    fails++;
}

int main() {
    static const char* const kNames[16] = {
        "AmericanEnglish", "BritishEnglish", "Japanese", "French", "German", "LatinAmericanSpanish",
        "Spanish", "CanadianFrench", "Italian", "Dutch", "Portuguese", "Russian", "Korean",
        "TraditionalChinese", "SimplifiedChinese", "BrazilianPortuguese",
    };
    for (int i = 0; i < 16; i++) {
        check(nsw::LanguageIndex(kNames[i]) == i, "LanguageIndex does not give its number", kNames[i]);
        const std::vector<int> order = nsw::LanguageOrder(i);
        std::string line;
        bool seen[16] = {};
        bool valid = true;
        for (int l : order) {
            if (l < 0 || l >= 16 || seen[l]) {
                valid = false;
                break;
            }
            seen[l] = true;
            line += (line.empty() ? "" : ",") + std::to_string(l);
        }
        check(valid, "a language twice or out of range", kNames[i]);
        check(!order.empty() && order[0] == i, "does not begin with the language itself", kNames[i]);
        // Every language but Brazilian Portuguese is in every list.
        for (int l = 0; l < 15; l++) check(seen[l], "a language is missing", kNames[i]);
        printf("%s: %s\n", kNames[i], line.c_str());
    }
    check(nsw::LanguageIndex("Klingon") == -1 && nsw::LanguageIndex(nullptr) == -1, "an unknown name has a number", "LanguageIndex");
    check(nsw::LanguageOrder(-1).empty() && nsw::LanguageOrder(16).empty(), "a list for a number out of range", "LanguageOrder");

    // The pick: the first of the order that is there, else the lowest there is, else none.
    check(nsw::PickLanguage(nsw::LanguageOrder(0), {2, 3}) == 3, "English (US) with Japanese and French does not take French", "PickLanguage");
    check(nsw::PickLanguage(nsw::LanguageOrder(2), {2, 3}) == 2, "Japanese does not take Japanese", "PickLanguage");
    check(nsw::PickLanguage(nsw::LanguageOrder(6), {0, 5}) == 5, "Spanish does not take Latin American Spanish before English", "PickLanguage");
    check(nsw::PickLanguage(nsw::LanguageOrder(0), {15}) == 15, "a title only in Brazilian Portuguese is not taken", "PickLanguage");
    check(nsw::PickLanguage(nsw::LanguageOrder(0), {}) == -1, "a pick out of nothing", "PickLanguage");
    check(nsw::PickLanguage({}, {4, 9}) == 4, "no order does not take the lowest", "PickLanguage");
    printf(fails ? "FAILURES: %d\n" : "ok\n", fails);
    return fails;
}
