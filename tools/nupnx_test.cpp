// Checks the reader of NUP and NX containers (src/nupnx.cpp) and the names taken for a dump.
// Built by tools\build_nupnx.bat into build\nupnx_test.exe; tools/nupnx_test.sh runs it on the
// made-up files of tools/make_fake_nupnx.py. `self` needs no files (CMake runs it as a test).
//
//   nupnx_test names
//       The file names taken for a dump, for a container, and for a compressed dump.
//   nupnx_test self <folder>
//       Writes the smallest NUP and NX files into the folder (it must exist) and reads them back.
//   nupnx_test read <folder of make_fake_nupnx.py>
//       One line per file of good/, bad/ and names/ and per language (es, ja, it), in the form
//       of that tool's expect.txt:
//       "<folder>/<file> | <language> | <Sniff> | <what Read gives>".
//   nupnx_test fuzz <folder>
//       Reads every file of the folder. Nothing is expected of what they give, only that each
//       call comes back, soon, and that the program never holds much memory; prints how many
//       there were, the slowest and the most memory held.
//   nupnx_test big <file>
//       Reads one file (the big/ ones of make_fake_nupnx.py, whose fields ask for a lot) and
//       prints what it gives, the seconds it took and the most memory held.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

#include "../src/nsw.h"
#include "../src/nupnx.h"

namespace fs = std::filesystem;

static std::string Utf8(const std::wstring& w) {
    std::string s;
    for (size_t i = 0; i < w.size(); i++) {
        uint32_t c = static_cast<uint32_t>(w[i]);
        if (sizeof(wchar_t) == 2 && c >= 0xD800 && c < 0xDC00 && i + 1 < w.size())
            c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<uint32_t>(w[++i]) - 0xDC00);
        if (c < 0x80) {
            s += static_cast<char>(c);
        } else if (c < 0x800) {
            s += static_cast<char>(0xC0 | (c >> 6));
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            s += static_cast<char>(0xE0 | (c >> 12));
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | (c >> 18));
            s += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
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
        bool dump, box, packed;
    } const cases[] = {
        {L"a.nup", true, true, false},  {L"a.nx", true, true, false},    {L"A.NUP", true, true, false},  {L"a.Nx", true, true, false},
        {L"a.nsp", true, false, false}, {L"a.nsz", true, false, true},   {L"a.xcz", true, false, true},  {L"a.nxs", false, false, false},
        {L"a.nu", false, false, false}, {L"a.nup.txt", false, false, false}, {L"nx", false, false, false}, {L".nx", true, true, false},
        {L"", false, false, false},     {L"a.onx", false, false, false}, {L"C:\\juegos\\a b.nup", true, true, false},
        {L"a.nx.bak", false, false, false},
    };
    for (const auto& c : cases) {
        const bool ok = nsw::IsDumpName(c.name) == c.dump && nupnx::IsName(c.name) == c.box && nsw::IsPackedName(c.name) == c.packed;
        if (!ok) {
            printf("FAIL \"%s\": dump %d, container %d, compressed %d\n", Utf8(c.name).c_str(), nsw::IsDumpName(c.name), nupnx::IsName(c.name),
                   nsw::IsPackedName(c.name));
            fails++;
        }
    }
    printf(fails ? "FAILURES: %d\n" : "ok\n", fails);
    return fails;
}

// The mark tools/make_fake_nupnx.py puts inside each icon: "ICON-<label>".
static std::string IconOf(const std::vector<uint8_t>& icon) {
    if (icon.empty()) return "none";
    std::string s = icon.size() > 3 && icon[0] == 0xFF && icon[1] == 0xD8 ? "jpeg:" : icon.size() > 4 && icon[1] == 'P' ? "png:" : "other:";
    static const char mark[] = "ICON-";
    auto at = std::search(icon.begin(), icon.end(), mark, mark + 5);
    if (at == icon.end()) return s + "?";
    for (at += 5; at != icon.end() && isalnum(*at); ++at) s += static_cast<char>(*at);
    return s;
}

static std::string Line(const fs::path& p, const std::vector<int>& order) {
    nsw::Title t;
    nupnx::Info info;
    std::string err;
    if (!nupnx::Read(p.wstring(), order, t, info, err)) return err;
    char head[64];
    snprintf(head, sizeof(head), "ok id=%016llx", static_cast<unsigned long long>(info.id));
    std::string holds;
    holds += info.base ? 'b' : '-';
    // 'U': updates only, and one of them starts the game without a base (issue #27).
    bool standalone = false;
    for (const nupnx::Package& k : info.packages) standalone = standalone || k.standalone;
    holds += info.updates ? (!info.base && standalone ? 'U' : 'u') : '-';
    holds += info.dlc ? 'd' : '-';
    return std::string(head) + " name=\"" + Utf8(t.name) + "\" pub=\"" + Utf8(t.publisher) + "\" ver=\"" + Utf8(t.version) + "\" plat=" +
           std::to_string(info.platform) + " holds=" + holds + " icon=" + IconOf(t.icon) + " iconLang=" + std::to_string(t.iconLang) +
           " langs=" + std::to_string(t.all.size()) + " iconLangs=" + std::to_string(t.iconLangs.size()) + " pkgs=" +
           std::to_string(info.packages.size()) + " shifted=" + std::to_string(info.shifted ? 1 : 0);
}

static int Read(const fs::path& root) {
    const struct {
        const char* code;
        const char* name;
    } langs[] = {{"es", "Spanish"}, {"ja", "Japanese"}, {"it", "Italian"}};
    std::vector<std::string> lines;
    for (const char* folder : {"good", "bad", "names"})
        for (const fs::path& p : Files(root / folder))
            for (const auto& l : langs)
                lines.push_back(std::string(folder) + "/" + Utf8(p.filename().wstring()) + " | " + l.code + " | " +
                                std::to_string(nupnx::Sniff(p.wstring())) + " | " + Line(p, nsw::LanguageOrder(nsw::LanguageIndex(l.name))));
    std::sort(lines.begin(), lines.end());
    for (const std::string& l : lines) printf("%s\n", l.c_str());
    return 0;
}

// The most memory this program has held, in megabytes.
static double PeakMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS pmc = {};
    pmc.cb = sizeof(pmc);
    if (!K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) return 0;
    return static_cast<double>(pmc.PeakPagefileUsage) / (1024.0 * 1024.0);
#else
    rusage u = {};
    getrusage(RUSAGE_SELF, &u);
#ifdef __APPLE__
    return static_cast<double>(u.ru_maxrss) / (1024.0 * 1024.0);
#else
    return static_cast<double>(u.ru_maxrss) / 1024.0;
#endif
#endif
}

static int Fuzz(const fs::path& dir) {
    using clock = std::chrono::steady_clock;
    int n = 0, read = 0, nup = 0, nx = 0;
    double slowest = 0;
    for (const fs::path& p : Files(dir)) {
        const auto t0 = clock::now();
        const int kind = nupnx::Sniff(p.wstring());
        if (kind != nupnx::kNone && kind != nupnx::kNup && kind != nupnx::kNx) {
            printf("FAIL %s: Sniff %d\n", Utf8(p.filename().wstring()).c_str(), kind);
            return 1;
        }
        nup += kind == nupnx::kNup;
        nx += kind == nupnx::kNx;
        for (const char* lang : {"Spanish", "Japanese"}) {
            nsw::Title t;
            nupnx::Info info;
            std::string err;
            if (nupnx::Read(p.wstring(), nsw::LanguageOrder(nsw::LanguageIndex(lang)), t, info, err)) {
                read++;
                // What a file gives is held to the reader's own limits.
                if (t.icon.size() > (16u << 20) || t.name.size() > 4096 || t.all.size() > 16 || info.packages.size() > 65536) {
                    printf("FAIL %s: more than the reader may give\n", Utf8(p.filename().wstring()).c_str());
                    return 1;
                }
            } else if (err.empty()) {
                printf("FAIL %s: no error code\n", Utf8(p.filename().wstring()).c_str());
                return 1;
            }
        }
        slowest = (std::max)(slowest, std::chrono::duration<double>(clock::now() - t0).count());
        n++;
    }
    const double peak = PeakMb();
    printf("%d files (%d NUP, %d NX by their first bytes): %d readings gave a game, slowest %s, at most %d MB held\n", n, nup, nx, read,
           slowest < 1.0 ? "under 1 s" : "OVER 1 s", static_cast<int>(peak + 0.5));
    return slowest < 1.0 && peak < 200 ? 0 : 1;
}

// One large file, read once in Spanish by a process of its own: what Read gives, the seconds it
// took and the most memory the process held, "<line> | <seconds> | <MB>".
static int Big(const fs::path& file) {
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    const std::string line = Line(file, nsw::LanguageOrder(nsw::LanguageIndex("Spanish")));
    const double secs = std::chrono::duration<double>(clock::now() - t0).count();
    printf("%s | %.2f | %d\n", line.c_str(), secs, static_cast<int>(PeakMb() + 0.5));
    return 0;
}

// ---- self: the smallest files, written here ---------------------------------------------------

static void W16(std::vector<uint8_t>& b, size_t at, uint16_t v) {
    b[at] = static_cast<uint8_t>(v);
    b[at + 1] = static_cast<uint8_t>(v >> 8);
}
static void W32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}
static void W64(std::vector<uint8_t>& b, size_t at, uint64_t v) {
    for (int i = 0; i < 8; i++) b[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}
static void Put(std::vector<uint8_t>& b, size_t at, const char* s) {
    std::memcpy(&b[at], s, std::strlen(s));
}

static int fails = 0;
static void Check(bool ok, const char* what) {
    if (!ok) {
        printf("FAIL %s\n", what);
        fails++;
    }
}

static bool Save(const fs::path& p, const std::vector<uint8_t>& b) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    return static_cast<bool>(f);
}

static int Self(const fs::path& dir) {
    // The checks' own published values (FIPS 180-4, RFC 3720).
    uint8_t sum[32];
    nupnx::Sha256(reinterpret_cast<const uint8_t*>("abc"), 3, sum);
    static const uint8_t abc[4] = {0xba, 0x78, 0x16, 0xbf};
    Check(!std::memcmp(sum, abc, 4) && sum[31] == 0xad, "SHA-256 of \"abc\"");
    std::vector<uint8_t> million(1000000, 'a');
    nupnx::Sha256(million.data(), million.size(), sum);
    static const uint8_t ma[4] = {0xcd, 0xc7, 0x6e, 0x5c};
    Check(!std::memcmp(sum, ma, 4) && sum[31] == 0xd0, "SHA-256 of a million \"a\"");
    Check(nupnx::Crc32c(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0xe3069283u, "CRC-32C of \"123456789\"");

    const std::vector<int> spanish = nsw::LanguageOrder(nsw::LanguageIndex("Spanish"));

    // A NUP: superblock, a table of contents with one package and nothing else, a metadata block
    // with a title, a publisher and a version, numbered as the specification numbers them, then
    // the same block numbered one too low with a first record of type 0.
    for (int shift = 0; shift < 2; shift++) {
        std::vector<uint8_t> meta;
        auto tlv = [&](uint16_t type, const std::string& payload) {
            const size_t at = meta.size();
            meta.resize(at + 8 + payload.size());
            W16(meta, at, static_cast<uint16_t>(type - shift));
            W32(meta, at + 4, static_cast<uint32_t>(payload.size()));
            std::memcpy(meta.data() + at + 8, payload.data(), payload.size());
        };
        tlv(1, "META");
        tlv(4, "1.2.3");
        tlv(5, "Self Game");
        tlv(6, "Self Pub");
        const size_t tocAt = 0x80, tocSize = 0x30 + 0x40, blob = 0x100, metaAt = blob;
        std::vector<uint8_t> f(metaAt + meta.size());
        Put(f, tocAt, "TOC\x01");
        W32(f, tocAt + 4, 1);
        W64(f, tocAt + 0x18, tocSize);
        W64(f, tocAt + 0x30, 0x0400123400010000ull);  // title id
        W32(f, tocAt + 0x30 + 0x08, 0);
        W32(f, tocAt + 0x30 + 0x0c, 0xffffffffu);
        W32(f, tocAt + 0x30 + 0x10, 0xffffffffu);
        W64(f, tocAt + 0x30 + 0x20, metaAt);
        W32(f, tocAt + 0x30 + 0x28, static_cast<uint32_t>(meta.size()));
        std::memcpy(f.data() + metaAt, meta.data(), meta.size());
        Put(f, 0, "NUP\x01");
        W16(f, 4, 0x80);
        W16(f, 6, 1);
        W64(f, 8, tocAt);
        W64(f, 0x10, tocSize);
        nupnx::Sha256(f.data() + tocAt, tocSize, f.data() + 0x18);
        W64(f, 0x38, blob);
        W64(f, 0x40, f.size());
        W32(f, 0x48, 1);
        const fs::path p = dir / (shift ? "self-shifted.nup" : "self.nup");
        Check(Save(p, f), "writing the NUP");
        nsw::Title t;
        nupnx::Info info;
        std::string err;
        Check(nupnx::Sniff(p.wstring()) == nupnx::kNup, "a NUP by its first bytes");
        Check(nupnx::Read(p.wstring(), spanish, t, info, err), "the NUP is read");
        Check(t.titleId == "0400123400010000" && t.name == L"Self Game" && t.publisher == L"Self Pub" && t.version == L"1.2.3", "the NUP's fields");
        Check(t.packed == nupnx::kNup && info.base && !info.updates && !info.dlc && info.shifted == (shift == 1), "what the NUP holds");
        // One byte of the table of contents changed: its hash no longer matches.
        f[tocAt + 0x30 + 0x14] ^= 1;
        Check(Save(p, f) && !nupnx::Read(p.wstring(), spanish, t, info, err) && err == "BAD_FORMAT", "a changed table of contents is refused");
    }

    // An NX: two header pages, a Catalog with one application and one snapshot, no Media.
    {
        const size_t catAt = 8192;
        std::vector<uint8_t> cat(128 + 80 + 120 + 16);
        const char* strings = "Self NX" "2.0.1";
        Put(cat, 0, "NXCT");
        W16(cat, 4, 1);
        W16(cat, 6, 128);
        W64(cat, 8, cat.size());
        W32(cat, 20, 1);
        W32(cat, 28, 1);
        W64(cat, 48, 128);
        W64(cat, 64, 128 + 80);
        W64(cat, 96, 128 + 80 + 120);
        W64(cat, 104, 12);
        std::memcpy(&cat[128 + 80 + 120], strings, 12);
        const size_t app = 128, snap = 128 + 80;
        W64(cat, app, 0x0400123400020000ull);
        cat[app + 8] = 2;
        cat[app + 9] = 1;
        W32(cat, app + 12, 0xffffffffu);
        W32(cat, app + 24, 1);
        W32(cat, app + 28, 0);
        W32(cat, app + 32, 7);
        W32(cat, app + 36, 0xffffffffu);
        W32(cat, app + 44, 0xffffffffu);
        W32(cat, app + 56, 0xffffffffu);
        W32(cat, app + 68, 0);
        W32(cat, snap, 0xffffffffu);
        W32(cat, snap + 24, 7);
        W32(cat, snap + 28, 5);
        std::vector<uint8_t> f(catAt + cat.size());
        std::memcpy(f.data() + catAt, cat.data(), cat.size());
        std::vector<uint8_t> head(256);
        Put(head, 0, "NXAR");
        W16(head, 6, 2);
        W32(head, 8, 256);
        W16(head, 12, 1);
        W64(head, 16, f.size());
        W64(head, 24, catAt);
        W64(head, 32, cat.size());
        nupnx::Sha256(cat.data(), cat.size(), head.data() + 120);
        W32(head, 224, 16384);
        W32(head, 252, nupnx::Crc32c(head.data(), 252));
        std::memcpy(f.data(), head.data(), 256);
        std::memcpy(f.data() + 4096, head.data(), 256);
        const fs::path p = dir / "self.nx";
        Check(Save(p, f), "writing the NX");
        nsw::Title t;
        nupnx::Info info;
        std::string err;
        Check(nupnx::Sniff(p.wstring()) == nupnx::kNx, "an NX by its first bytes");
        Check(nupnx::Read(p.wstring(), spanish, t, info, err), "the NX is read");
        Check(t.titleId == "0400123400020000" && t.name == L"Self NX" && t.version == L"2.0.1" && info.platform == 2 && info.base, "the NX's fields");
        // The first header page wiped: the second one counts, and the file is still known by it.
        std::fill(f.begin(), f.begin() + 4096, static_cast<uint8_t>(0));
        Check(Save(p, f) && nupnx::Sniff(p.wstring()) == nupnx::kNx && nupnx::Read(p.wstring(), spanish, t, info, err) && t.name == L"Self NX",
              "the second header page alone");
        // Both gone: not readable.
        f[4096 + 100] ^= 1;
        Check(Save(p, f) && !nupnx::Read(p.wstring(), spanish, t, info, err) && err == "BAD_FORMAT", "no header page left");
    }
    {
        const fs::path p = dir / "self-other.nx";
        std::vector<uint8_t> text(6000, 'x');
        nsw::Title t;
        nupnx::Info info;
        std::string err;
        Check(Save(p, text) && nupnx::Sniff(p.wstring()) == nupnx::kNone && !nupnx::Read(p.wstring(), spanish, t, info, err), "another kind of .nx file");
        Check(nupnx::Sniff((dir / "not-there.nup").wstring()) == nupnx::kNone, "a file that is not there");
    }
    printf(fails ? "FAILURES: %d\n" : "ok\n", fails);
    return fails;
}

int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "names")) return Names();
    if (argc == 3 && !strcmp(argv[1], "self")) return Self(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "read")) return Read(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "fuzz")) return Fuzz(argv[2]);
    if (argc == 3 && !strcmp(argv[1], "big")) return Big(argv[2]);
    printf("usage: nupnx_test names | self <folder> | read <folder> | fuzz <folder> | big <file>\n");
    return 2;
}
