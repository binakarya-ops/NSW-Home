// Checks the dump reader on compressed dumps (.nsz, .xcz) and on damaged ones (src/nsw.cpp:
// IsDumpName, IsPackedName, PackedKind, ReadTitle). Built by tools\build_nsz.bat into
// build\nsz_test.exe; tools/nsz_test.sh runs it on the stand-in files of tools/make_fake_nsz.py.
//
//   nsz_test names
//       The file names taken for a dump, and for a compressed one.
//   nsz_test read <keys folder> <folder of make_fake_nsz.py>
//       One line per file of good/, kinds/, both/ and bad/, in the form of that tool's expect.txt:
//       "<folder>/<file> | <what ReadTitle gives> | <PackedKind>".
//   nsz_test fuzz <keys folder> <folder>
//       Reads every file of the folder both ways. Nothing is expected of what they give, only
//       that each call comes back, and soon; prints how many there were and the slowest.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "../src/nsw.h"

namespace fs = std::filesystem;

static std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s += c < 0x80 ? static_cast<char>(c) : '?';
    return s;
}

static std::vector<fs::path> Files(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec))
        if (e.is_regular_file()) out.push_back(e.path());
    std::sort(out.begin(), out.end());
    return out;
}

static int Names() {
    int fails = 0;
    struct {
        const wchar_t* name;
        bool dump, packed;
    } const cases[] = {
        {L"a.nsp", true, false},   {L"a.xci", true, false},     {L"a.nsz", true, true},      {L"a.xcz", true, true},
        {L"A.NSZ", true, true},    {L"a.Xcz", true, true},      {L"a.NSP", true, false},     {L"a.ncz", false, false},
        {L"a.nca", false, false},  {L"a.nsz.txt", false, false}, {L"nsz", false, false},     {L".nsz", true, true},
        {L"", false, false},       {L"a.nsx", false, false},    {L"C:\\juegos\\a b.xcz", true, true},
    };
    for (const auto& c : cases) {
        const bool ok = nsw::IsDumpName(c.name) == c.dump && nsw::IsPackedName(c.name) == c.packed;
        if (!ok) {
            printf("FAIL \"%s\": dump %d, compressed %d\n", Narrow(c.name).c_str(), nsw::IsDumpName(c.name), nsw::IsPackedName(c.name));
            fails++;
        }
    }
    printf(fails ? "FAILURES: %d\n" : "ok\n", fails);
    return fails;
}

static int Read(const std::wstring& keys, const fs::path& root) {
    std::vector<std::string> lines;
    for (const char* folder : {"good", "kinds", "both", "bad"})
        for (const fs::path& p : Files(root / folder)) {
            nsw::Title t;
            std::string err;
            std::string line = std::string(folder) + "/" + Narrow(p.filename().wstring()) + " | ";
            if (nsw::ReadTitle(p.wstring(), keys, {0}, t, err)) {
                char id[40];
                snprintf(id, sizeof(id), "ok %s ", t.titleId.c_str());
                line += id + ("\"" + Narrow(t.name) + "\" ") + (t.version.empty() ? "-" : Narrow(t.version)) + " packed " +
                        std::to_string(t.packed);
            } else {
                line += err;
            }
            line += " | " + std::to_string(nsw::PackedKind(p.wstring()));
            lines.push_back(line);
        }
    std::sort(lines.begin(), lines.end());
    for (const std::string& l : lines) printf("%s\n", l.c_str());
    return 0;
}

static int Fuzz(const std::wstring& keys, const fs::path& dir) {
    using clock = std::chrono::steady_clock;
    int n = 0, read = 0, packed = 0;
    double slowest = 0;
    for (const fs::path& p : Files(dir)) {
        const auto t0 = clock::now();
        nsw::Title t;
        std::string err;
        if (nsw::ReadTitle(p.wstring(), keys, {0}, t, err)) read++;
        const int kind = nsw::PackedKind(p.wstring());
        if (kind < 0 || kind > 2) {
            printf("FAIL %s: PackedKind %d\n", Narrow(p.filename().wstring()).c_str(), kind);
            return 1;
        }
        if (kind) packed++;
        slowest = (std::max)(slowest, std::chrono::duration<double>(clock::now() - t0).count());
        n++;
    }
    printf("%d files: %d read, %d seen as compressed, slowest %s\n", n, read, packed, slowest < 1.0 ? "under 1 s" : "OVER 1 s");
    return slowest < 1.0 ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "names")) return Names();
    if (argc == 4 && !strcmp(argv[1], "read")) return Read(fs::path(argv[2]).wstring(), argv[3]);
    if (argc == 4 && !strcmp(argv[1], "fuzz")) return Fuzz(fs::path(argv[2]).wstring(), argv[3]);
    printf("usage: nsz_test names | read <keys folder> <folder> | fuzz <keys folder> <folder>\n");
    return 2;
}
