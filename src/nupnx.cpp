// NUP and NX readers. See nupnx.h; the layouts are those of the two specifications, section
// numbers in the comments below.

#include "nupnx.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

namespace nupnx {
namespace {

// Internal failure; becomes the `err` code at Read.
struct Fail {
    const char* code;
};
[[noreturn]] void fail(const char* code) { throw Fail{code}; }

// The most that is ever held of a file at once, whatever its fields say.
constexpr uint64_t kMaxMeta = 16ull << 20;     // one NUP metadata block (a NACP, an NPDM, a few icons)
constexpr uint64_t kMaxToc = 128ull << 20;     // a NUP table of contents (some 1.5 million files)
constexpr uint64_t kMaxIcon = 16ull << 20;     // one icon
constexpr uint64_t kMaxCatalog = 16ull << 20;  // the NX Catalog (its specification's own limit)
constexpr uint32_t kMaxPackages = 65536;       // NUP package records
constexpr size_t kMaxText = 4096;              // a title or publisher, in bytes
constexpr size_t kNacpRead = 0x4000;           // as much of a NACP as holds titles and version
constexpr int kMaxIconSide = 4096;             // pixels; a console icon has 256, some 1024

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t rd64(const uint8_t* p) { return static_cast<uint64_t>(rd32(p)) | (static_cast<uint64_t>(rd32(p + 4)) << 32); }

// ---------------------------------------------------------------- the file

// Positional reads, each checked against the file's length.
class Src {
public:
    bool open(const std::wstring& path) {
#ifdef _WIN32
        f_.open(std::filesystem::path(path), std::ios::binary);
#else
        // (The rest of the program writes Windows paths on every platform.)
        std::wstring p = path;
        std::replace(p.begin(), p.end(), L'\\', L'/');
        f_.open(std::filesystem::path(p), std::ios::binary);
#endif
        if (!f_) return false;
        f_.seekg(0, std::ios::end);
        const std::streamoff end = f_.tellg();
        if (end < 0) return false;
        size_ = static_cast<uint64_t>(end);
        return true;
    }
    uint64_t size() const { return size_; }
    bool has(uint64_t off, uint64_t len) const { return off <= size_ && len <= size_ - off; }
    void read(uint64_t off, uint8_t* dst, size_t len) {
        if (!has(off, len)) fail("BAD_FORMAT");
        if (!len) return;
        f_.clear();
        f_.seekg(static_cast<std::streamoff>(off), std::ios::beg);
        f_.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(len));
        if (!f_ || static_cast<uint64_t>(f_.gcount()) != len) fail("FILE_ERROR");
    }
    std::vector<uint8_t> read(uint64_t off, uint64_t len, uint64_t most) {
        if (len > most || !has(off, len)) fail("BAD_FORMAT");
        std::vector<uint8_t> b(static_cast<size_t>(len));
        read(off, b.data(), b.size());
        return b;
    }

private:
    std::ifstream f_;
    uint64_t size_ = 0;
};

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4), CRC-32C

class Hasher {
public:
    void update(const uint8_t* p, size_t n) {
        total_ += n;
        while (n) {
            const size_t take = (std::min)(n, sizeof(buf_) - fill_);
            std::memcpy(buf_ + fill_, p, take);
            fill_ += take;
            p += take;
            n -= take;
            if (fill_ == sizeof(buf_)) {
                block(buf_);
                fill_ = 0;
            }
        }
    }
    void finish(uint8_t out[32]) {
        const uint64_t bits = total_ * 8;
        const uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (fill_ != 56) update(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; i++) len[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        update(len, 8);
        for (int i = 0; i < 8; i++)
            for (int k = 0; k < 4; k++) out[i * 4 + k] = static_cast<uint8_t>(h_[i] >> (24 - 8 * k));
    }

private:
    static uint32_t rotr(uint32_t v, int n) { return (v >> n) | (v << (32 - n)); }
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
            0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
            0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
            0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
            0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = (static_cast<uint32_t>(p[i * 4]) << 24) | (static_cast<uint32_t>(p[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(p[i * 4 + 2]) << 8) | p[i * 4 + 3];
        for (int i = 16; i < 64; i++) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
        for (int i = 0; i < 64; i++) {
            const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h_[0] += a;
        h_[1] += b;
        h_[2] += c;
        h_[3] += d;
        h_[4] += e;
        h_[5] += f;
        h_[6] += g;
        h_[7] += h;
    }
    uint32_t h_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint8_t buf_[64] = {};
    size_t fill_ = 0;
    uint64_t total_ = 0;
};

// Reflected Castagnoli polynomial, as NX's header check has it (its §3): "123456789" gives 0xe3069283.
// (256 bytes at a time at most are ever checked: no table, so nothing shared between the threads
// that read dumps.)
uint32_t Castagnoli(const uint8_t* p, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0x82f63b78u : c >> 1;
    }
    return c ^ 0xffffffffu;
}

// ---------------------------------------------------------------- text

void put(std::wstring& out, uint32_t cp) {
    if (sizeof(wchar_t) == 2 && cp >= 0x10000) {
        cp -= 0x10000;
        out += static_cast<wchar_t>(0xD800 + (cp >> 10));
        out += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
    } else {
        out += static_cast<wchar_t>(cp);
    }
}

// UTF-8 to the program's wide text, up to the first NUL, with control characters as spaces and
// the ends trimmed. A byte that is no UTF-8 becomes U+FFFD.
std::wstring Wide(const std::string& s) {
    std::wstring out;
    const size_t n = s.size();
    for (size_t i = 0; i < n;) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0) break;
        uint32_t cp = 0xFFFD;
        size_t len = 1;
        if (c < 0x80) {
            cp = c < 0x20 || c == 0x7f ? ' ' : c;
        } else {
            const size_t want = c >= 0xF0 && c <= 0xF4 ? 4 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xC2 && c <= 0xDF ? 2 : 0;
            if (want && i + want <= n) {
                uint32_t v = c & (want == 2 ? 0x1F : want == 3 ? 0x0F : 0x07);
                bool ok = true;
                for (size_t k = 1; k < want; k++) {
                    const unsigned char t = static_cast<unsigned char>(s[i + k]);
                    ok = ok && (t & 0xC0) == 0x80;
                    v = (v << 6) | (t & 0x3F);
                }
                const uint32_t least = want == 2 ? 0x80u : want == 3 ? 0x800u : 0x10000u;
                if (ok && v >= least && v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF)) {
                    cp = v;
                    len = want;
                }
            }
        }
        put(out, cp);
        i += len;
    }
    auto space = [](wchar_t ch) { return ch == L' ' || ch == 0x00a0 || ch == 0x3000 || ch == 0xfeff; };
    size_t a = 0, b = out.size();
    while (a < b && space(out[a])) ++a;
    while (b > a && space(out[b - 1])) --b;
    return out.substr(a, b - a);
}

std::string Text(const uint8_t* p, size_t n, size_t most) {
    return std::string(reinterpret_cast<const char*>(p), (std::min)(n, most));
}

std::string LowerAscii(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string Hex16(uint64_t v) {
    static const char digits[] = "0123456789abcdef";
    std::string s(16, '0');
    for (int i = 15; i >= 0; i--, v >>= 4) s[static_cast<size_t>(i)] = digits[v & 15];
    return s;
}

// ---------------------------------------------------------------- languages

// The sixteen languages of a console title in the order a NACP stores them, with the tag both
// formats use for each (NUP's Appendix B; NX: "lowercase ASCII BCP 47") and another spelling of
// it. The program's own number for a language is asked of nsw::LanguageIndex by name.
const struct {
    const char* name;
    const char* tag;
    const char* other;
} kTags[16] = {
    {"AmericanEnglish", "en-us", ""},      {"BritishEnglish", "en-gb", ""},        {"Japanese", "ja", "ja-jp"},
    {"French", "fr", "fr-fr"},             {"German", "de", "de-de"},              {"LatinAmericanSpanish", "es-419", "es-mx"},
    {"Spanish", "es", "es-es"},            {"Italian", "it", "it-it"},             {"Dutch", "nl", "nl-nl"},
    {"CanadianFrench", "fr-ca", ""},       {"Portuguese", "pt", "pt-pt"},          {"Russian", "ru", "ru-ru"},
    {"Korean", "ko", "ko-kr"},             {"TraditionalChinese", "zh-hant", "zh-tw"}, {"SimplifiedChinese", "zh-hans", "zh-cn"},
    {"BrazilianPortuguese", "pt-br", ""},
};

// Where in `list` (pairs whose first is a lower-case tag) the entry for language row `k` is:
// the tag itself, its other spelling, then the tag's first part ("en" for "en-us"), as NUP's
// §5.1 orders it. -1: none, the file's default is used.
template <class T>
int FindTag(const std::vector<std::pair<std::string, T>>& list, int k) {
    const std::string tag = kTags[k].tag, other = kTags[k].other;
    const std::string first = tag.substr(0, tag.find('-'));
    for (const std::string& want : {tag, other, first}) {
        if (want.empty()) continue;
        for (size_t i = 0; i < list.size(); i++)
            if (list[i].first == want) return static_cast<int>(i);
    }
    return -1;
}

// ---------------------------------------------------------------- what both formats give

// A piece of the file: an icon, read only if it is the one wanted.
struct Blob {
    bool has = false;
    uint64_t off = 0, size = 0;
    std::vector<uint8_t> sha;  // NX: the SHA-256 its record gives; empty: none to check
};

struct Raw {
    std::string name, publisher, version, source;            // UTF-8; "" when the file has none
    std::vector<std::pair<std::string, std::string>> names;  // tag, title
    Blob icon;                                               // the default one
    std::vector<std::pair<std::string, Blob>> icons;         // tag, icon
    std::vector<uint8_t> nacp;                               // its first kNacpRead bytes, or empty
};

// JPEG or PNG, and of a size a menu would draw: the two kinds both specifications allow and
// every platform's decoder here takes. The size is read from the picture's own header.
bool ImageOk(const std::vector<uint8_t>& b) {
    const uint8_t* d = b.data();
    const size_t n = b.size();
    if (n >= 24 && !std::memcmp(d, "\x89PNG\r\n\x1a\n", 8)) {
        if (std::memcmp(d + 12, "IHDR", 4)) return false;
        const uint32_t w = (static_cast<uint32_t>(d[16]) << 24) | (d[17] << 16) | (d[18] << 8) | d[19];
        const uint32_t h = (static_cast<uint32_t>(d[20]) << 24) | (d[21] << 16) | (d[22] << 8) | d[23];
        return w >= 1 && h >= 1 && w <= static_cast<uint32_t>(kMaxIconSide) && h <= static_cast<uint32_t>(kMaxIconSide);
    }
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return false;
    // The frame header (SOFn) carries height and width; the segments before it are stepped over.
    size_t i = 2;
    while (i + 4 <= n) {
        if (d[i] != 0xFF) return false;
        const uint8_t m = d[i + 1];
        if (m == 0xFF) {
            i++;
            continue;
        }
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01) {
            i += 2;
            continue;
        }
        const size_t len = (static_cast<size_t>(d[i + 2]) << 8) | d[i + 3];
        if (len < 2 || i + 2 + len > n) return false;
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            if (len < 7) return false;
            const int h = (d[i + 5] << 8) | d[i + 6], w = (d[i + 7] << 8) | d[i + 8];
            return w >= 1 && h >= 1 && w <= kMaxIconSide && h <= kMaxIconSide;
        }
        if (m == 0xDA || m == 0xD9) return false;  // picture data before any frame header
        i += 2 + len;
    }
    return false;
}

std::vector<uint8_t> LoadIcon(Src& s, const Blob& b) {
    std::vector<uint8_t> out;
    if (!b.has || b.size == 0 || b.size > kMaxIcon || !s.has(b.off, b.size)) return out;
    try {
        out = s.read(b.off, b.size, kMaxIcon);
    } catch (const Fail&) {
        return {};
    }
    if (!b.sha.empty()) {
        uint8_t sum[32];
        Hasher h;
        h.update(out.data(), out.size());
        h.finish(sum);
        if (b.sha.size() != 32 || std::memcmp(sum, b.sha.data(), 32)) return {};
    }
    if (!ImageOk(out)) return {};
    return out;
}

// Titles and publishers per language and the display version, from a NACP (0x300 bytes per
// language: 0x200 of title, 0x100 of publisher; the version at 0x3060).
void ReadNacp(const std::vector<uint8_t>& nacp, std::vector<nsw::Title::Names>& names, std::wstring& version) {
    auto text = [&](size_t at, size_t len) {
        if (at >= nacp.size()) return std::wstring();
        return Wide(Text(nacp.data() + at, (std::min)(len, nacp.size() - at), len));
    };
    if (nacp.size() < 0x3000) return;
    for (int k = 0; k < 16; k++) {
        const int lang = nsw::LanguageIndex(kTags[k].name);
        const std::wstring name = text(static_cast<size_t>(k) * 0x300, 0x200);
        if (lang >= 0 && !name.empty()) names.push_back({lang, name, text(static_cast<size_t>(k) * 0x300 + 0x200, 0x100)});
    }
    version = text(0x3060, 0x10);
}

// The name of the dump a file was made from, without its folder and its extension.
std::wstring SourceName(const std::string& source) {
    std::wstring w = Wide(source);
    const size_t slash = w.find_last_of(L"\\/");
    if (slash != std::wstring::npos) w = w.substr(slash + 1);
    const size_t dot = w.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0 && w.size() - dot <= 5) w = w.substr(0, dot);
    return w;
}

// From what the file gives to what the library keeps (see Read in nupnx.h).
void Build(Src& s, const Raw& raw, const std::vector<int>& languages, nsw::Title& t) {
    const std::wstring def = Wide(raw.name), pub = Wide(raw.publisher);
    t.version = Wide(raw.version);

    // Titles: a language's own, else the default. Only when at least one language has its own
    // is there anything to choose from: otherwise the default is simply the name.
    std::vector<nsw::Title::Names> own, rest;
    for (int k = 0; k < 16; k++) {
        const int lang = nsw::LanguageIndex(kTags[k].name);
        if (lang < 0) continue;
        const int at = FindTag(raw.names, k);
        const std::wstring name = at < 0 ? std::wstring() : Wide(raw.names[static_cast<size_t>(at)].second);
        if (!name.empty()) own.push_back({lang, name, pub});
        else if (!def.empty()) rest.push_back({lang, def, pub});
    }
    std::vector<nsw::Title::Names> nacp;
    std::wstring nacpVersion;
    ReadNacp(raw.nacp, nacp, nacpVersion);
    if (!own.empty()) {
        t.all = own;
        t.all.insert(t.all.end(), rest.begin(), rest.end());
    } else if (def.empty()) {
        t.all = nacp;
    }
    std::sort(t.all.begin(), t.all.end(), [](const nsw::Title::Names& a, const nsw::Title::Names& b) { return a.lang < b.lang; });

    std::vector<int> have;
    for (const nsw::Title::Names& n : t.all) have.push_back(n.lang);
    const int pick = nsw::PickLanguage(languages, have);
    t.name = def;
    t.publisher = pub;
    for (const nsw::Title::Names& n : t.all)
        if (n.lang == pick) {
            t.name = n.name;
            t.publisher = n.publisher;
        }
    // A title only in languages no console has a place for: the first of them.
    for (size_t i = 0; t.name.empty() && i < raw.names.size(); i++) t.name = Wide(raw.names[i].second);
    if (t.publisher.empty())
        for (const nsw::Title::Names& n : nacp)
            if (!n.publisher.empty() && (t.publisher.empty() || n.lang == pick)) t.publisher = n.publisher;
    if (t.version.empty()) t.version = nacpVersion;
    if (t.name.empty()) t.name = SourceName(raw.source);

    // The icon: the same rule. With a default icon and some languages having their own, every
    // language has one (iconLangs says so), and the icon read is the menu's first language's.
    std::vector<std::pair<int, const Blob*>> mine;
    for (int k = 0; k < 16; k++) {
        const int lang = nsw::LanguageIndex(kTags[k].name);
        const int at = lang < 0 ? -1 : FindTag(raw.icons, k);
        if (at >= 0 && raw.icons[static_cast<size_t>(at)].second.has) mine.push_back({lang, &raw.icons[static_cast<size_t>(at)].second});
    }
    const Blob* chosen = nullptr;
    if (!mine.empty() && raw.icon.has) {
        const int first = !languages.empty() && languages[0] >= 0 && languages[0] < 16 ? languages[0] : 0;
        for (int i = 0; i < 16; i++) t.iconLangs.push_back(i);
        t.iconLang = first;
        chosen = &raw.icon;
        for (const auto& m : mine)
            if (m.first == first) chosen = m.second;
    } else if (!mine.empty()) {
        for (const auto& m : mine) t.iconLangs.push_back(m.first);
        std::sort(t.iconLangs.begin(), t.iconLangs.end());
        t.iconLang = nsw::PickLanguage(languages, t.iconLangs);
        for (const auto& m : mine)
            if (m.first == t.iconLang) chosen = m.second;
    } else if (raw.icon.has) {
        chosen = &raw.icon;
    }
    if (chosen) t.icon = LoadIcon(s, *chosen);
    if (t.icon.empty() && chosen && chosen != &raw.icon) t.icon = LoadIcon(s, raw.icon);
    if (t.icon.empty()) {
        t.iconLangs.clear();
        t.iconLang = -1;
    }
}

// ---------------------------------------------------------------- NUP

struct Tlv {
    uint16_t type = 0;
    size_t off = 0, size = 0;  // the payload, within the block
};

struct MetaBlock {
    uint64_t at = 0;  // where the block is in the file
    std::vector<uint8_t> bytes;
    std::vector<Tlv> recs;
    bool shifted = false;
    const Tlv* first(uint16_t type) const {
        for (const Tlv& r : recs)
            if (r.type == type) return &r;
        return nullptr;
    }
    std::string text(uint16_t type, size_t most) const {
        const Tlv* r = first(type);
        return r ? Text(bytes.data() + r->off, r->size, most) : std::string();
    }
};

// A package's metadata (its §5): records of type, reserved, size, payload, until the next
// header would pass the end. A record that says it is longer than what is left ends the list.
//
// Files written by the reference packer number the types from 0 where the specification numbers
// them from 1. The rule of its pull request 32, as that code walks it: a record of type 0 says
// so at once; so does, at the end of a block read whole, a first record of type 7 that does not
// have a build id's 32 bytes (in such a block it is the source dump's name). Every type up to 9
// is then read as one more.
//
// Only the first record of each type up to 10 is kept, in the block's order (all that is ever
// asked for), so that a block of millions of empty records holds no more than eleven.
void ParseMeta(MetaBlock& m) {
    const std::vector<uint8_t>& b = m.bytes;
    bool zero = false, whole = true;
    bool kept[11] = {};
    size_t pos = 0;
    while (pos + 8 <= b.size()) {
        const uint16_t type = rd16(&b[pos]);
        const uint32_t size = rd32(&b[pos + 4]);
        if (size > b.size() - pos - 8) {
            whole = false;
            break;
        }
        if (type == 0) zero = true;
        if (type <= 10 && !kept[type]) {
            kept[type] = true;
            m.recs.push_back({type, pos + 8, size});
        }
        pos += 8 + static_cast<size_t>(size);
    }
    const Tlv* seven = m.first(7);
    m.shifted = zero || (whole && seven && seven->size != 32);
    if (m.shifted)
        for (Tlv& r : m.recs)
            if (r.type <= 9) r.type = static_cast<uint16_t>(r.type + 1);
}

// The records of a localized list (its §5.1): a tag's length, the tag, the data's length, the
// data. `each` gets the tag in small letters and where the data is in the block.
template <class F>
void Localized(const MetaBlock& m, uint16_t type, F each) {
    const Tlv* r = m.first(type);
    if (!r) return;
    const uint8_t* p = m.bytes.data() + r->off;
    size_t pos = 0;
    int count = 0;
    while (pos < r->size && count++ < 256) {
        const size_t tagLen = p[pos++];
        if (tagLen > r->size - pos || r->size - pos - tagLen < 4) return;
        const std::string tag = LowerAscii(Text(p + pos, tagLen, 64));
        pos += tagLen;
        const uint32_t len = rd32(p + pos);
        pos += 4;
        if (len > r->size - pos) return;
        if (!tag.empty()) each(tag, r->off + pos, static_cast<size_t>(len));
        pos += len;
    }
}

void ReadNup(Src& s, Raw& raw, Info& info) {
    // Superblock (its §2).
    uint8_t sb[0x80];
    if (s.size() < sizeof(sb)) fail("BAD_FORMAT");
    s.read(0, sb, sizeof(sb));
    if (std::memcmp(sb, "NUP", 3)) fail("BAD_FORMAT");
    if (sb[3] != 1) fail("UNSUPPORTED");
    const uint64_t headerSize = rd16(sb + 4), tocOff = rd64(sb + 8), tocSize = rd64(sb + 0x10);
    const uint64_t blobOff = rd64(sb + 0x38), fileSize = rd64(sb + 0x40);
    const uint32_t count = rd32(sb + 0x48);
    if (rd32(sb + 0x4c) != 0) fail("UNSUPPORTED");  // flags: none defined, an unknown one refuses
    if (headerSize < 0x80 || tocOff != headerSize || fileSize != s.size() || !s.has(tocOff, tocSize)) fail("BAD_FORMAT");
    if (tocSize > kMaxToc) fail("UNSUPPORTED");  // not hashed through, however large the file
    if (blobOff % 16 || blobOff < tocOff + tocSize || blobOff > s.size()) fail("BAD_FORMAT");
    if (count < 1) fail("BAD_FORMAT");
    if (count > kMaxPackages) fail("UNSUPPORTED");
    const uint64_t headLen = 0x30 + static_cast<uint64_t>(count) * 0x40;
    if (headLen > tocSize) fail("BAD_FORMAT");

    // The table of contents (its §3): only its head and the package records are kept; the rest
    // (every folder and file of the game) goes through the hash in pieces and is let go.
    std::vector<uint8_t> head = s.read(tocOff, headLen, headLen);
    // (A head that is no table of contents is refused before the rest is hashed.)
    if (std::memcmp(head.data(), "TOC\x01", 4) || rd32(&head[4]) != count) fail("BAD_FORMAT");
    {
        Hasher h;
        h.update(head.data(), head.size());
        std::vector<uint8_t> piece(256 * 1024);
        for (uint64_t at = headLen; at < tocSize;) {
            const size_t n = static_cast<size_t>((std::min)(static_cast<uint64_t>(piece.size()), tocSize - at));
            s.read(tocOff + at, piece.data(), n);
            h.update(piece.data(), n);
            at += n;
        }
        uint8_t sum[32];
        h.finish(sum);
        if (std::memcmp(sum, sb + 0x18, 32)) fail("BAD_FORMAT");
    }

    struct Pkg {
        uint64_t id = 0, metaOff = 0;
        uint32_t version = 0, metaSize = 0;
        int kind = 0;
        // Marked standalone_update (flags bit 0): the packer's mark for updates packed
        // from a dump whose base/ was empty. An ExeFS alone is not enough: nearly every
        // update has one, and its RomFS is still a patch of a base found elsewhere.
        bool program = false;
    };
    std::vector<Pkg> pkgs;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* r = &head[0x30 + static_cast<size_t>(i) * 0x40];
        Pkg p;
        p.id = rd64(r);
        p.version = rd32(r + 0x14);
        p.kind = r[0x18];
        p.metaOff = rd64(r + 0x20);
        p.metaSize = rd32(r + 0x28);
        p.program = (r[0x19] & 1) != 0;
        pkgs.push_back(p);
    }

    // What it holds. Kinds 3 and 4 are reserved and anything above unknown: not counted.
    int base = -1, newest = -1, firstUpdate = -1;
    for (size_t i = 0; i < pkgs.size(); i++) {
        const Pkg& p = pkgs[i];
        if (p.kind == 0 && base < 0) base = static_cast<int>(i);
        if (p.kind == 1) {
            if (firstUpdate < 0) firstUpdate = static_cast<int>(i);
            if (newest < 0 || p.version > pkgs[static_cast<size_t>(newest)].version) newest = static_cast<int>(i);
        }
        info.base = info.base || p.kind == 0;
        info.updates = info.updates || p.kind == 1;
        info.dlc = info.dlc || p.kind == 2;
        if (p.kind <= 2) {
            Package out;
            out.kind = p.kind;
            out.id = p.id;
            out.version = p.version;
            out.standalone = p.kind == 1 && p.program;
            info.packages.push_back(out);
        }
    }
    info.format = kNup;
    // An update carries its game's id (the packer takes it from the update's own program, or
    // from the game's).
    info.id = pkgs[static_cast<size_t>(base >= 0 ? base : firstUpdate >= 0 ? firstUpdate : 0)].id;

    // Metadata blocks: at most a few are read, each no larger than kMaxMeta, and two at most
    // held at once. A block that overlaps one read already is not read (its §6.1.2: regions
    // do not overlap), so one block named by every package is read once.
    int loads = 0;
    std::vector<std::pair<uint64_t, uint64_t>> done;  // the ranges read
    auto load = [&](int index, MetaBlock& m) {
        const Pkg& p = pkgs[static_cast<size_t>(index)];
        if (!p.metaOff || !p.metaSize || p.metaSize > kMaxMeta || !s.has(p.metaOff, p.metaSize) || loads >= 8) return false;
        for (const auto& r : done)
            if (p.metaOff < r.first + r.second && r.first < p.metaOff + p.metaSize) return false;
        done.push_back({p.metaOff, p.metaSize});
        loads++;
        try {
            m.bytes = s.read(p.metaOff, p.metaSize, kMaxMeta);
        } catch (const Fail&) {
            return false;
        }
        m.at = p.metaOff;
        ParseMeta(m);
        info.shifted = info.shifted || m.shifted;
        return true;
    };
    auto display = [&](int index, const MetaBlock& m) {
        const std::wstring v = Wide(m.text(4, 256));
        const Pkg& p = pkgs[static_cast<size_t>(index)];
        for (Package& out : info.packages)
            if (out.kind == p.kind && out.id == p.id && out.version == p.version) out.display = v;
    };

    // The application's metadata is in the game's block, or the first package's when the file
    // has no game (its §5.1); should that one have none, the first other block that has any.
    MetaBlock meta;
    const int owner = base >= 0 ? base : 0;
    auto named = [](const MetaBlock& m) { return m.first(5) || m.first(9) || m.first(2) || m.first(3); };
    bool got = load(owner, meta);
    if (got) display(owner, meta);
    if (!got || !named(meta)) {
        for (size_t i = 0; i < pkgs.size() && loads < 6; i++) {
            if (static_cast<int>(i) == owner || pkgs[i].kind > 1) continue;
            MetaBlock other;
            if (load(static_cast<int>(i), other) && named(other)) {
                if (got && raw.version.empty()) raw.version = meta.text(4, 256);
                meta = std::move(other);
                got = true;
                break;
            }
        }
    }
    if (got) {
        raw.name = meta.text(5, kMaxText);
        raw.publisher = meta.text(6, kMaxText);
        if (raw.version.empty()) raw.version = meta.text(4, 256);
        raw.source = meta.text(8, kMaxText);
        if (const Tlv* n = meta.first(2)) raw.nacp.assign(meta.bytes.begin() + static_cast<std::ptrdiff_t>(n->off),
                                                          meta.bytes.begin() + static_cast<std::ptrdiff_t>(n->off + (std::min)(n->size, kNacpRead)));
        if (const Tlv* ic = meta.first(3)) {
            raw.icon.has = ic->size > 0;
            raw.icon.off = meta.at + ic->off;
            raw.icon.size = ic->size;
        }
        Localized(meta, 9, [&](const std::string& tag, size_t off, size_t len) {
            for (const auto& have : raw.names)
                if (have.first == tag) return;
            raw.names.push_back({tag, Text(meta.bytes.data() + off, len, kMaxText)});
        });
        Localized(meta, 10, [&](const std::string& tag, size_t off, size_t len) {
            for (const auto& have : raw.icons)
                if (have.first == tag) return;
            Blob b;
            b.has = len > 0;
            b.off = meta.at + off;
            b.size = len;
            raw.icons.push_back({tag, b});
        });
    }
    // The version shown: the newest update's own text when its block has one, else the
    // application's.
    if (newest >= 0 && newest != owner) {
        MetaBlock upd;
        if (load(newest, upd)) {
            display(newest, upd);
            const std::string v = upd.text(4, 256);
            if (!Wide(v).empty()) raw.version = v;
        }
    }
}

// ---------------------------------------------------------------- NX

struct NxHeader {
    bool ok = false, unsupported = false;
    uint8_t raw[256] = {};
    uint64_t generation = 0, archive = 0, catOff = 0, catSize = 0, mediaOff = 0, mediaSize = 0;
};

// One of the two copies of the header (its §3), checked on its own.
NxHeader NxSlot(Src& s, uint64_t off) {
    NxHeader h;
    if (!s.has(off, sizeof(h.raw))) return h;
    try {
        s.read(off, h.raw, sizeof(h.raw));
    } catch (const Fail&) {
        return h;
    }
    const uint8_t* r = h.raw;
    if (std::memcmp(r, "NXAR", 4) || Castagnoli(r, 252) != rd32(r + 252)) return h;
    // A version this does not know is not read as one it does (its §3, §11).
    if (rd16(r + 4) != 0 || (rd16(r + 6) != 2 && rd16(r + 6) != 3) || rd16(r + 12) != 1 || rd16(r + 14) != 0) {
        h.unsupported = true;
        return h;
    }
    if (rd32(r + 8) != 256) return h;
    for (int i = 228; i < 252; i++)
        if (r[i]) return h;
    h.archive = rd64(r + 16);
    h.catOff = rd64(r + 24);
    h.catSize = rd64(r + 32);
    h.mediaOff = rd64(r + 40);
    h.mediaSize = rd64(r + 48);
    h.generation = rd64(r + 216);
    auto inside = [&](uint64_t at, uint64_t len) { return at <= h.archive && len <= h.archive - at; };
    if (h.archive > s.size()) return h;
    if (h.catOff % 16 || h.catSize < 128 || h.catSize > kMaxCatalog || !inside(h.catOff, h.catSize)) return h;
    if ((h.mediaOff == 0) != (h.mediaSize == 0)) return h;
    if (h.mediaSize && (h.mediaOff % 16 || h.mediaSize < 32 || !inside(h.mediaOff, h.mediaSize))) return h;
    h.ok = true;
    return h;
}

// The Catalog a header points at, when its hash is right.
bool NxCatalog(Src& s, const NxHeader& h, std::vector<uint8_t>& cat) {
    try {
        cat = s.read(h.catOff, h.catSize, kMaxCatalog);
    } catch (const Fail&) {
        return false;
    }
    uint8_t sum[32];
    Hasher sha;
    sha.update(cat.data(), cat.size());
    sha.finish(sum);
    return !std::memcmp(sum, h.raw + 120, 32);
}

// The Media region (its §5): a header of 32 bytes, records of 64, then the payloads.
struct NxMedia {
    bool ok = false;
    uint64_t off = 0, size = 0;
    uint32_t count = 0;
};

NxMedia NxOpenMedia(Src& s, const NxHeader& h) {
    NxMedia m;
    if (!h.mediaSize) return m;
    uint8_t r[32];
    try {
        s.read(h.mediaOff, r, sizeof(r));
    } catch (const Fail&) {
        return m;
    }
    m.off = h.mediaOff;
    m.size = h.mediaSize;
    m.count = rd32(r + 16);
    m.ok = !std::memcmp(r, "NXMD", 4) && rd16(r + 4) == 1 && rd16(r + 6) == 32 && rd64(r + 8) == m.size && m.count >= 1 &&
           m.count <= 65535 && rd16(r + 20) == 64 && rd32(r + 24) == 32 && 32 + static_cast<uint64_t>(m.count) * 64 <= m.size;
    return m;
}

// Record `index` when it is of one of the two wanted types (0: any one will do) and stored
// plain: where its payload is.
bool NxRecord(Src& s, const NxMedia& m, uint32_t index, int typeA, int typeB, Blob& out) {
    if (!m.ok || index >= m.count) return false;
    uint8_t r[64];
    try {
        s.read(m.off + 32 + static_cast<uint64_t>(index) * 64, r, sizeof(r));
    } catch (const Fail&) {
        return false;
    }
    const int type = rd16(r);
    const uint64_t stored = rd64(r + 4), at = rd64(r + 20);
    if ((type != typeA && type != typeB) || r[2] != 0 || stored < 1 || stored > (64ull << 20) || rd64(r + 12) != stored) return false;
    if (at < 32 + static_cast<uint64_t>(m.count) * 64 || at > m.size || stored > m.size - at) return false;
    out.has = true;
    out.off = m.off + at;
    out.size = stored;
    out.sha.assign(r + 28, r + 60);
    return true;
}

void ReadNx(Src& s, Raw& raw, Info& info) {
    // The header is there twice, each copy in a page of its own: the valid one of the higher
    // generation counts; two of the same generation must be the same bytes; and of two valid
    // generations the older is taken when the newer's Catalog is damaged (its §1).
    NxHeader a = NxSlot(s, 0), b = NxSlot(s, 4096);
    if (!a.ok && !b.ok) fail(a.unsupported || b.unsupported ? "UNSUPPORTED" : "BAD_FORMAT");
    const NxHeader* order[2] = {a.ok ? &a : &b, nullptr};  // the one to try first, then the other if any
    if (a.ok && b.ok && a.generation == b.generation) {
        if (std::memcmp(a.raw, b.raw, sizeof(a.raw))) fail("BAD_FORMAT");
    } else if (a.ok && b.ok) {
        order[0] = a.generation > b.generation ? &a : &b;
        order[1] = a.generation > b.generation ? &b : &a;
    }
    const NxHeader* h = nullptr;
    std::vector<uint8_t> cat;
    for (const NxHeader* one : order)
        if (one && !h && NxCatalog(s, *one, cat)) h = one;
    if (!h) fail("BAD_FORMAT");

    // Catalog header (its §4). Offsets inside it are from its first byte.
    const uint8_t* c = cat.data();
    const uint64_t n = cat.size();
    if (std::memcmp(c, "NXCT", 4) || rd16(c + 4) != 1 || rd16(c + 6) != 128 || rd64(c + 8) != n) fail("BAD_FORMAT");
    const uint32_t apps = rd32(c + 20), snaps = rd32(c + 28), locs = rd32(c + 32);
    if (apps < 1 || apps > 4096 || snaps < 1 || snaps > 65536 || locs > 16384) fail("BAD_FORMAT");
    auto table = [&](size_t field, uint64_t rows, uint64_t rowSize) -> const uint8_t* {
        const uint64_t at = rd64(c + field);
        if (rows == 0) return c;
        if (at < 128 || at > n || rows * rowSize > n - at) fail("BAD_FORMAT");
        return c + at;
    };
    const uint8_t* appT = table(48, apps, 80);
    const uint8_t* snapT = table(64, snaps, 120);
    const uint8_t* locT = table(72, locs, 24);
    const uint32_t progs = rd32(c + 24);
    if (progs > 16384) fail("BAD_FORMAT");
    const uint8_t* progT = table(56, progs, 64);
    const uint64_t poolOff = rd64(c + 96), poolSize = rd64(c + 104);
    if (poolOff > n || poolSize > n - poolOff) fail("BAD_FORMAT");
    // A string: an offset into the pool and a length; absent is 0xffffffff, 0.
    auto str = [&](const uint8_t* ref, size_t most) {
        const uint32_t off = rd32(ref), len = rd32(ref + 4);
        if (off == 0xffffffffu || len == 0) return std::string();
        if (off > poolSize || len > poolSize - off) fail("BAD_FORMAT");
        return Text(c + poolOff + off, len, most);
    };

    // The application shown: the first that has a game in it, else the first.
    const uint8_t* app = appT;
    for (uint32_t i = 0; i < apps; i++)
        if (appT[static_cast<size_t>(i) * 80 + 9] & 1) {
            app = appT + static_cast<size_t>(i) * 80;
            break;
        }
    info.format = kNx;
    info.id = rd64(app);
    info.platform = app[8] == 1 || app[8] == 2 ? app[8] : 0;
    info.base = (app[9] & 1) != 0;
    info.dlc = (app[9] & 2) != 0;
    raw.name = str(app + 28, kMaxText);
    raw.publisher = str(app + 36, kMaxText);

    // Its snapshots: each a whole version of the game, or a DLC.
    const uint32_t firstSnap = rd32(app + 20), snapCount = rd32(app + 24);
    if (firstSnap > snaps || snapCount > snaps - firstSnap) fail("BAD_FORMAT");
    const uint32_t shown = rd32(app + 68);
    std::string best;
    uint32_t bestVersion = 0;
    for (uint32_t i = firstSnap; i < firstSnap + snapCount; i++) {
        const uint8_t* sn = snapT + static_cast<size_t>(i) * 120;
        const int type = sn[4];
        if (type > 3) continue;
        Package p;
        p.kind = type == 0 ? 0 : type == 2 ? 2 : 1;
        p.version = rd32(sn + 8);
        const std::string display = str(sn + 24, 256);
        p.display = Wide(display);
        // (A DLC made from a NUP or a folder carries its own title id where others have a content id.)
        p.id = p.kind != 2 ? info.id : (sn[5] & 2) ? rd64(sn + 32) : 0;
        // (Lichii boots any snapshot but a DLC's whose program is the primary one, kind 0.)
        const uint32_t prog = rd32(sn);
        p.standalone = p.kind == 1 && prog < progs && progT[static_cast<size_t>(prog) * 64 + 12] == 0;
        info.base = info.base || p.kind == 0;
        info.updates = info.updates || p.kind == 1;
        info.dlc = info.dlc || p.kind == 2;
        if (p.kind != 2 && !p.display.empty() && (best.empty() || p.version >= bestVersion)) {
            best = display;
            bestVersion = p.version;
        }
        info.packages.push_back(p);
    }
    // The version: of the snapshot the file itself names as the one whose metadata it shows,
    // else of the newest that has one.
    if (shown != 0xffffffffu && shown < snaps) raw.version = str(snapT + static_cast<size_t>(shown) * 120 + 24, 256);
    if (Wide(raw.version).empty()) raw.version = best;

    const NxMedia media = NxOpenMedia(s, *h);
    NxRecord(s, media, rd32(app + 44), 1, 2, raw.icon);
    Blob nacp;
    if (NxRecord(s, media, rd32(app + 56), 4, 4, nacp)) {
        try {
            raw.nacp = s.read(nacp.off, (std::min)(nacp.size, static_cast<uint64_t>(kNacpRead)), kNacpRead);
        } catch (const Fail&) {
            raw.nacp.clear();
        }
    }
    const uint32_t firstLoc = rd32(app + 48), locCount = rd32(app + 52);
    if (firstLoc > locs || locCount > locs - firstLoc) fail("BAD_FORMAT");
    for (uint32_t i = firstLoc; i < firstLoc + locCount; i++) {
        const uint8_t* e = locT + static_cast<size_t>(i) * 24;
        const std::string tag = LowerAscii(str(e, 63));
        if (tag.empty()) continue;
        const std::string title = str(e + 8, kMaxText);
        if (!title.empty()) raw.names.push_back({tag, title});
        Blob icon;
        if (NxRecord(s, media, rd32(e + 16), 1, 2, icon)) raw.icons.push_back({tag, icon});
    }
}

bool EndsWithNoCase(const std::wstring& s, const wchar_t* suffix) {
    const size_t n = std::wcslen(suffix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        wchar_t ch = s[s.size() - n + i];
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
        if (ch != suffix[i]) return false;
    }
    return true;
}

int SniffSrc(Src& s) {
    uint8_t m[4];
    if (s.size() < 4) return kNone;
    s.read(0, m, 4);
    if (!std::memcmp(m, "NUP", 3)) return kNup;
    if (!std::memcmp(m, "NXAR", 4)) return kNx;
    if (s.size() < 4096 + 4) return kNone;
    s.read(4096, m, 4);
    return !std::memcmp(m, "NXAR", 4) ? kNx : kNone;
}

}  // namespace

void Sha256(const uint8_t* data, size_t size, uint8_t out[32]) {
    Hasher h;
    h.update(data, size);
    h.finish(out);
}

uint32_t Crc32c(const uint8_t* data, size_t size) {
    return Castagnoli(data, size);
}

bool IsName(const std::wstring& name) {
    return EndsWithNoCase(name, L".nup") || EndsWithNoCase(name, L".nx");
}

int Sniff(const std::wstring& file) {
    try {
        Src s;
        if (!s.open(file)) return kNone;
        return SniffSrc(s);
    } catch (...) {
        return kNone;
    }
}

bool Read(const std::wstring& file, const std::vector<int>& languages, nsw::Title& out, Info& info, std::string& err) {
    const char* code = "INTERNAL";
    try {
        err.clear();
        Src s;
        if (!s.open(file)) fail("FILE_ERROR");
        const int format = SniffSrc(s);
        Raw raw;
        Info i;
        nsw::Title t;
        if (format == kNup) ReadNup(s, raw, i);
        else if (format == kNx) ReadNx(s, raw, i);
        else fail("BAD_FORMAT");
        Build(s, raw, languages, t);
        if (i.id) t.titleId = Hex16(i.id);
        t.packed = i.format;
        out = std::move(t);
        info = std::move(i);
        return true;
    } catch (const Fail& f) {
        code = f.code;
    } catch (...) {
    }
    try {
        err = code;
    } catch (...) {
    }
    return false;
}

}  // namespace nupnx
