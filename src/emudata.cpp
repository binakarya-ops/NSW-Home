// See emudata.h.
#include "emudata.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>

namespace emudata {

namespace fs = std::filesystem;

namespace {

// The rest of the program writes Windows paths on every platform.
fs::path P(const std::wstring& s) {
#ifdef _WIN32
    return fs::path(s);
#else
    std::wstring t = s;
    std::replace(t.begin(), t.end(), L'\\', L'/');
    return fs::path(t);
#endif
}

std::wstring W(const fs::path& p) {
    std::wstring s = p.wstring();
#ifndef _WIN32
    std::replace(s.begin(), s.end(), L'/', L'\\');
#endif
    return s;
}

bool IsTitleId(const std::wstring& s) {
    if (s.size() != 16) return false;
    for (wchar_t c : s)
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'))) return false;
    return true;
}

std::string LowerAscii(const std::wstring& s) {
    std::string out;
    for (wchar_t c : s) out += static_cast<char>(c >= L'A' && c <= L'Z' ? c - L'A' + L'a' : c);
    return out;
}

// A real directory: not a link, not a junction.
bool PlainDir(const fs::path& p) {
    std::error_code ec;
    return fs::symlink_status(p, ec).type() == fs::file_type::directory && !ec;
}

bool PlainFile(const fs::path& p) {
    std::error_code ec;
    return fs::symlink_status(p, ec).type() == fs::file_type::regular && !ec;
}

uint64_t SizeOfTree(const fs::path& dir, int* files = nullptr) {
    uint64_t total = 0;
    std::error_code ec;
    if (!PlainDir(dir)) return 0;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        if (PlainDir(p)) {
            total += SizeOfTree(p, files);
        } else if (PlainFile(p)) {
            std::error_code se;
            const uintmax_t n = fs::file_size(p, se);
            if (!se) total += n;
            if (files) ++*files;
        }
    }
    return total;
}

// The components of `dir` below `root`, or empty when it is not inside it.
// Both are resolved first, so "..", a different spelling or a link on the way
// cannot make an outside path look like an inside one.
std::vector<std::wstring> Below(const fs::path& root, const fs::path& dir) {
    std::error_code ec;
    const fs::path r = fs::canonical(root, ec);
    if (ec) return {};
    const fs::path d = fs::canonical(dir, ec);
    if (ec) return {};
    auto ri = r.begin(), di = d.begin();
    for (; ri != r.end(); ++ri, ++di)
        if (di == d.end() || LowerAscii(ri->wstring()) != LowerAscii(di->wstring())) return {};
    std::vector<std::wstring> rest;
    for (; di != d.end(); ++di) rest.push_back(di->wstring());
    return rest;
}

bool SameName(const std::wstring& a, const wchar_t* b) {
    return LowerAscii(a) == LowerAscii(b);
}

// Removes a directory tree without ever following a link: anything that is
// not a plain directory is removed as the single entry it is.
bool RemoveTree(const fs::path& dir, uint64_t& bytes) {
    std::error_code ec;
    bool ok = true;
    std::vector<fs::path> entries;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(it->path());
    if (ec) return false;
    for (const fs::path& p : entries) {
        if (PlainDir(p)) {
            ok = RemoveTree(p, bytes) && ok;
            continue;
        }
        std::error_code se;
        const uintmax_t n = PlainFile(p) ? fs::file_size(p, se) : 0;
        // Read-only files are still the emulator's cache: clear the flag and try once more.
        if (!fs::remove(p, ec) || ec) {
            std::error_code pe;
            fs::permissions(p, fs::perms::owner_write, fs::perm_options::add, pe);
            ec.clear();
            if (!fs::remove(p, ec) || ec) {
                ok = false;
                continue;
            }
        }
        if (!se) bytes += n;
    }
    if (!ok) return false;
    fs::remove(dir, ec);
    return !ec;
}

// Copies a tree of plain files and directories; links are left out.
bool CopyTree(const fs::path& from, const fs::path& to, Outcome& out) {
    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec) return false;
    bool ok = true;
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path(), q = to / p.filename();
        if (PlainDir(p)) {
            ok = CopyTree(p, q, out) && ok;
        } else if (PlainFile(p)) {
            std::error_code ce, se;
            if (!fs::copy_file(p, q, fs::copy_options::none, ce) || ce) {
                ok = false;
                continue;
            }
            const uintmax_t a = fs::file_size(p, se), b = fs::file_size(q, se);
            if (se || a != b) {
                ok = false;
                continue;
            }
            out.bytes += b;
            out.items++;
        }
    }
    return ok && !ec;
}

const wchar_t* const kRyuSaveParts[] = {L"bis\\user\\save", L"bis\\user\\saveMeta", L"bis\\system\\save\\8000000000000000"};
const wchar_t* const kYuzuSaveParts[] = {L"nand\\user\\save"};

bool HexBytes(const std::string& hex, unsigned char out[16]) {
    if (hex.size() != 32) return false;
    for (int i = 0; i < 16; i++) {
        unsigned v = 0;
        for (int k = 0; k < 2; k++) {
            const char c = hex[i * 2 + k];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        out[i] = static_cast<unsigned char>(v);
    }
    return true;
}

uint64_t Le64(const unsigned char* p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

std::wstring Hex16(uint64_t v) {
    wchar_t b[20];
    swprintf(b, 20, L"%016llx", static_cast<unsigned long long>(v));
    return b;
}

// Ryujinx's save index (the console's own format, "imkvdb.arc"): "IMKV", a
// reserved word and the number of entries; then per entry "IMEN", the sizes
// of key and value (0x40 each) and the two. The key holds the program id
// (0x00), the user's id as two 64-bit halves, each low byte first (0x08) and
// the kind of save (0x20; 1 = a user's save); the value starts with the
// number of the folder under bis\user\save and says where it lives (0x18;
// 1 = the user area). Checked against the owner's index, read only: his
// user "0000000000000001 0000000000000000" is stored as 01 00 .. 00.
// The emulator commits to folder "1" and works in "0".
struct IndexEntry {
    uint64_t program = 0, save = 0;
    unsigned char user[16] = {};
    int type = 0, space = 0;
};

bool ReadRyuIndex(const fs::path& root, std::vector<IndexEntry>& out) {
    const fs::path base = root / P(kRyuSaveParts[2]);
    for (const wchar_t* sub : {L"1", L"0"}) {
        std::ifstream f(base / sub / L"imkvdb.arc", std::ios::binary);
        if (!f) continue;
        std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const unsigned char* b = reinterpret_cast<const unsigned char*>(data.data());
        if (data.size() < 12 || data.compare(0, 4, "IMKV") != 0) continue;
        const uint32_t count = static_cast<uint32_t>(Le64(b + 8) & 0xFFFFFFFFu);
        size_t at = 12;
        std::vector<IndexEntry> list;
        bool good = true;
        for (uint32_t i = 0; i < count && good; i++) {
            if (at + 12 > data.size() || data.compare(at, 4, "IMEN") != 0) {
                good = false;
                break;
            }
            const uint32_t ks = static_cast<uint32_t>(b[at + 4] | (b[at + 5] << 8) | (b[at + 6] << 16)) | (static_cast<uint32_t>(b[at + 7]) << 24);
            const uint32_t vs = static_cast<uint32_t>(b[at + 8] | (b[at + 9] << 8) | (b[at + 10] << 16)) | (static_cast<uint32_t>(b[at + 11]) << 24);
            at += 12;
            if (ks != 0x40 || vs != 0x40 || at + ks + vs > data.size()) {
                good = false;
                break;
            }
            IndexEntry e;
            e.program = Le64(b + at);
            std::copy(b + at + 8, b + at + 24, e.user);
            e.type = b[at + 0x20];
            e.save = Le64(b + at + ks);
            e.space = b[at + ks + 0x18];
            list.push_back(e);
            at += ks + vs;
        }
        if (!good) continue;
        out = std::move(list);
        return true;
    }
    return false;
}

} // namespace

uint64_t TreeSize(const std::wstring& dir) {
    return SizeOfTree(P(dir));
}

bool IsCacheDir(const Root& r, const std::wstring& dir) {
    if (r.dir.empty() || dir.empty()) return false;
    const fs::path d = P(dir);
    if (!PlainDir(d)) return false;
    const std::vector<std::wstring> rest = Below(P(r.dir), d);
    if (r.family == 'r')
        return rest.size() == 4 && SameName(rest[0], L"games") && IsTitleId(rest[1]) && SameName(rest[2], L"cache") &&
               (SameName(rest[3], L"cpu") || SameName(rest[3], L"shader"));
    if (r.family == 'y') return rest.size() == 2 && SameName(rest[0], L"shader") && IsTitleId(rest[1]);
    return false;
}

std::vector<Cache> ListCaches(const Root& r) {
    std::vector<Cache> out;
    if (r.dir.empty()) return out;
    const fs::path root = P(r.dir);
    std::error_code ec;
    auto add = [&](const fs::path& dir, const std::wstring& title) {
        const std::wstring w = W(dir);
        if (!IsCacheDir(r, w)) return;
        out.push_back({w, LowerAscii(title), SizeOfTree(dir)});
    };
    if (r.family == 'r') {
        for (fs::directory_iterator it(root / L"games", ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = it->path().filename().wstring();
            if (!IsTitleId(name) || !PlainDir(it->path())) continue;
            add(it->path() / L"cache" / L"cpu", name);
            add(it->path() / L"cache" / L"shader", name);
        }
    } else if (r.family == 'y') {
        for (fs::directory_iterator it(root / L"shader", ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = it->path().filename().wstring();
            if (IsTitleId(name)) add(it->path(), name);
        }
    }
    std::sort(out.begin(), out.end(), [](const Cache& a, const Cache& b) { return a.dir < b.dir; });
    return out;
}

Outcome RemoveCaches(const Root& r, const std::vector<std::wstring>& dirs) {
    Outcome out;
    for (const std::wstring& d : dirs)
        if (!IsCacheDir(r, d)) {
            out.error = "REFUSED";
            out.where = d;
            return out;
        }
    bool ok = true;
    for (const std::wstring& d : dirs) {
        if (RemoveTree(P(d), out.bytes)) out.items++;
        else ok = false;
    }
    out.ok = ok;
    if (!ok) out.error = "IO";
    return out;
}

std::vector<std::wstring> SaveParts(const Root& r) {
    std::vector<std::wstring> out;
    if (r.dir.empty()) return out;
    auto take = [&](const wchar_t* part) {
        if (PlainDir(P(r.dir) / P(part))) out.push_back(part);
    };
    if (r.family == 'r')
        for (const wchar_t* p : kRyuSaveParts) take(p);
    else if (r.family == 'y')
        for (const wchar_t* p : kYuzuSaveParts) take(p);
    return out;
}

uint64_t SavesSize(const Root& r) {
    uint64_t total = 0;
    for (const std::wstring& part : SaveParts(r)) total += SizeOfTree(P(r.dir) / P(part));
    return total;
}

bool IsDir(const std::wstring& dir) {
    return !dir.empty() && PlainDir(P(dir));
}

bool MakeDir(const std::wstring& dir) {
    std::error_code ec;
    fs::create_directories(P(dir), ec);
    return PlainDir(P(dir));
}

std::vector<std::pair<std::wstring, uint64_t>> ListFiles(const std::wstring& dir) {
    std::vector<std::pair<std::wstring, uint64_t>> out;
    std::error_code ec;
    for (fs::directory_iterator it(P(dir), ec), end; !ec && it != end; it.increment(ec)) {
        if (!PlainFile(it->path())) continue;
        std::error_code se;
        const uintmax_t n = fs::file_size(it->path(), se);
        out.push_back({it->path().filename().wstring(), se ? 0 : static_cast<uint64_t>(n)});
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool FreeSpace(const std::wstring& dir, uint64_t& bytes) {
    std::error_code ec;
    const fs::space_info si = fs::space(P(dir), ec);
    if (ec) return false;
    bytes = si.available;
    return true;
}

namespace {
// The checks every copy-out shares: somewhere new, on a disk with room.
bool ReadyDest(const fs::path& dest, uint64_t need, Outcome& out) {
    std::error_code ec;
    if (dest.empty() || !dest.has_parent_path() || !PlainDir(dest.parent_path())) {
        out.error = "MISSING";
        return false;
    }
    if (fs::exists(fs::symlink_status(dest, ec))) {
        out.error = "EXISTS";
        return false;
    }
    uint64_t free = 0;
    if (FreeSpace(W(dest.parent_path()), free) && free < need + (16u << 20)) {
        out.error = "NO_SPACE";
        return false;
    }
    return true;
}

bool InsideOrSame(const fs::path& root, const fs::path& dir) {
    std::error_code ec;
    const bool same = fs::equivalent(root, dir, ec);
    return (same && !ec) || !Below(root, dir).empty();
}
} // namespace

Outcome BackupSaves(const Root& r, const std::wstring& destW) {
    Outcome out;
    const fs::path dest = P(destW);
    const std::vector<std::wstring> parts = SaveParts(r);
    if (parts.empty()) {
        out.error = "MISSING";
        return out;
    }
    if (!ReadyDest(dest, SavesSize(r), out)) return out;
    // A copy inside the emulator's own data would be picked up by the next copy.
    if (InsideOrSame(P(r.dir), dest.parent_path())) {
        out.error = "REFUSED";
        return out;
    }
    out.where = destW;
    bool ok = true;
    for (const std::wstring& part : parts) ok = CopyTree(P(r.dir) / P(part), dest / P(part), out) && ok;
    out.ok = ok;
    if (!ok) out.error = "IO";
    return out;
}

std::wstring UserSaveFolder(const Root& r, const std::string& userId) {
    unsigned char id[16];
    if (r.family != 'y' || r.dir.empty() || !HexBytes(userId, id)) return {};
    // The folder is the id read as one 128-bit number: its bytes back to front
    // (Eden, src/core/file_sys/savedata_factory.cpp; the owner's Citron folder
    // CCD40B9A... is his user b92807fc...d4cc).
    wchar_t name[33];
    for (int i = 0; i < 16; i++) swprintf(name + i * 2, 3, L"%02X", id[15 - i]);
    return W(P(r.dir) / P(kYuzuSaveParts[0]) / L"0000000000000000" / name);
}

std::vector<std::pair<std::string, std::wstring>> UserSaves(const Root& r, const std::string& userId, std::string& error) {
    std::vector<std::pair<std::string, std::wstring>> out;
    error.clear();
    unsigned char id[16];
    if (r.dir.empty() || !HexBytes(userId, id)) {
        error = "MISSING";
        return out;
    }
    if (r.family == 'y') {
        const fs::path dir = P(UserSaveFolder(r, userId));
        std::error_code ec;
        if (!PlainDir(dir)) return out;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            const std::wstring name = it->path().filename().wstring();
            if (IsTitleId(name) && PlainDir(it->path())) out.push_back({LowerAscii(name), W(it->path())});
        }
    } else {
        std::vector<IndexEntry> index;
        if (!ReadRyuIndex(P(r.dir), index)) {
            error = "NO_INDEX";
            return out;
        }
        // NSW-Home writes the id as the emulator prints it: the high half then
        // the low half, most significant digit first.
        unsigned char stored[16];
        for (int i = 0; i < 8; i++) {
            stored[i] = id[7 - i];
            stored[8 + i] = id[15 - i];
        }
        for (const IndexEntry& e : index) {
            if (e.type != 1 || e.space != 1 || !std::equal(stored, stored + 16, e.user)) continue;
            const fs::path dir = P(r.dir) / P(kRyuSaveParts[0]) / Hex16(e.save);
            if (PlainDir(dir)) out.push_back({LowerAscii(Hex16(e.program)), W(dir)});
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

Outcome ExportUserSaves(const Root& r, const std::string& userId, const std::wstring& destW) {
    Outcome out;
    const auto saves = UserSaves(r, userId, out.error);
    if (!out.error.empty()) return out;
    if (saves.empty()) {
        out.error = "MISSING";
        return out;
    }
    const fs::path dest = P(destW);
    uint64_t need = 0;
    for (const auto& s : saves) need += SizeOfTree(P(s.second));
    if (!ReadyDest(dest, need, out)) return out;
    if (InsideOrSame(P(r.dir), dest.parent_path())) {
        out.error = "REFUSED";
        return out;
    }
    out.where = destW;
    bool ok = true;
    for (const auto& s : saves) ok = CopyTree(P(s.second), dest / fs::path(s.first), out) && ok;
    out.ok = ok;
    if (!ok) out.error = "IO";
    return out;
}

Outcome MoveGameFile(const std::wstring& fileW, const std::wstring& toDirW) {
    Outcome out;
    const fs::path file = P(fileW), toDir = P(toDirW);
    std::error_code ec;
    if (!PlainFile(file) || !PlainDir(toDir)) {
        out.error = "MISSING";
        return out;
    }
    if (fs::equivalent(file.parent_path(), toDir, ec) || ec) {
        out.error = "REFUSED"; // already there
        return out;
    }
    const fs::path dest = toDir / file.filename();
    fs::path part = dest;
    part += L".dockside-part";
    if (fs::exists(fs::symlink_status(dest, ec)) || fs::exists(fs::symlink_status(part, ec))) {
        out.error = "EXISTS";
        return out;
    }
    const uintmax_t size = fs::file_size(file, ec);
    if (ec) {
        out.error = "IO";
        return out;
    }
    uint64_t free = 0;
    if (FreeSpace(toDirW, free) && free < size + (16u << 20)) {
        out.error = "NO_SPACE";
        return out;
    }
    if (!fs::copy_file(file, part, fs::copy_options::none, ec) || ec) {
        std::error_code re;
        fs::remove(part, re);
        out.error = "IO";
        return out;
    }
    const uintmax_t copied = fs::file_size(part, ec);
    if (ec || copied != size) {
        std::error_code re;
        fs::remove(part, re);
        out.error = "VERIFY";
        return out;
    }
    fs::rename(part, dest, ec);
    if (ec) {
        std::error_code re;
        fs::remove(part, re);
        out.error = "IO";
        return out;
    }
    out.where = W(dest);
    out.bytes = size;
    out.items = 1;
    // Only now, with the whole file under its name in the new place.
    if (!fs::remove(file, ec) || ec) {
        out.error = "KEPT";
        return out;
    }
    out.ok = true;
    return out;
}

std::wstring Stamp() {
    const std::time_t t = std::time(nullptr);
    std::tm tm = {};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    wchar_t b[40];
    swprintf(b, 40, L"%04d-%02d-%02d %02d.%02d.%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
             tm.tm_sec);
    return b;
}

// ---- one game's save, copied from one profile to another ----

namespace {

const wchar_t kSizeFile[] = L".yuzu_save_size";

std::wstring WidenAscii(const std::string& s) {
    return std::wstring(s.begin(), s.end());
}

struct FileSum {
    uint64_t size = 0, hash = 0;
    bool operator==(const FileSum& o) const { return size == o.size && hash == o.hash; }
};

// FNV-1a over the whole file: enough to tell a copy that went wrong.
bool HashFile(const fs::path& p, FileSum& s) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    uint64_t h = 1469598103934665603ull, n = 0;
    std::vector<char> buf(1 << 16);
    while (f) {
        f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = f.gcount();
        for (std::streamsize i = 0; i < got; i++) {
            h ^= static_cast<unsigned char>(buf[static_cast<size_t>(i)]);
            h *= 1099511628211ull;
        }
        n += static_cast<uint64_t>(got);
    }
    if (f.bad()) return false;
    s.size = n;
    s.hash = h;
    return true;
}

// Every plain file under `dir` by its path below it; `skipSize` leaves out
// the yuzu family's size file at the top. False when one cannot be read.
bool SumTree(const fs::path& dir, std::map<std::wstring, FileSum>& out, bool skipSize, const std::wstring& at = L"") {
    std::error_code ec;
    if (!PlainDir(dir)) return false;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path p = it->path();
        const std::wstring name = p.filename().wstring();
        if (PlainDir(p)) {
            if (!SumTree(p, out, false, at + name + L"/")) return false;
        } else if (PlainFile(p)) {
            if (skipSize && at.empty() && name == kSizeFile) continue;
            FileSum s;
            if (!HashFile(p, s)) return false;
            out[at + name] = s;
        }
    }
    return !ec;
}

bool SameTree(const fs::path& a, bool skipA, const fs::path& b, bool skipB) {
    std::map<std::wstring, FileSum> x, y;
    return SumTree(a, x, skipA) && SumTree(b, y, skipB) && x == y;
}

std::wstring Newest(const fs::path& dir) {
    std::error_code ec;
    bool any = false;
    fs::file_time_type best{};
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!PlainFile(it->path())) continue;
        std::error_code te;
        const fs::file_time_type t = fs::last_write_time(it->path(), te);
        if (te) continue;
        if (!any || t > best) best = t;
        any = true;
    }
    if (!any) return {};
    const auto sys = std::chrono::system_clock::now() +
                     std::chrono::duration_cast<std::chrono::system_clock::duration>(best - fs::file_time_type::clock::now());
    const std::time_t tt = std::chrono::system_clock::to_time_t(sys);
    std::tm tm = {};
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
    wchar_t b[40];
    swprintf(b, 40, L"%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    return b;
}

// Empties `dir` (made when missing) without following links; `keepSize`
// leaves the yuzu family's size file where it is.
bool ClearDir(const fs::path& dir, bool keepSize) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!PlainDir(dir)) return false;
    std::vector<fs::path> entries;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(it->path());
    if (ec) return false;
    bool ok = true;
    for (const fs::path& p : entries) {
        if (keepSize && p.filename().wstring() == kSizeFile && PlainFile(p)) continue;
        uint64_t bytes = 0;
        if (PlainDir(p)) {
            ok = RemoveTree(p, bytes) && ok;
        } else {
            std::error_code re;
            fs::permissions(p, fs::perms::owner_write, fs::perm_options::add, re);
            re.clear();
            ok = fs::remove(p, re) && !re && ok;
        }
    }
    return ok;
}

// The folders of a save that hold the game's files, as they are replaced.
std::vector<fs::path> Targets(const Root& to, const fs::path& saveDir) {
    if (to.family == 'y') return {saveDir};
    std::vector<fs::path> t = {saveDir / L"0"};
    if (PlainDir(saveDir / L"1")) t.push_back(saveDir / L"1");
    return t;
}

// Replaces the game's files of the save in `saveDir` with those in `from`
// (one folder of files) and compares them. `keepSize`: see ClearDir.
bool PutFiles(const Root& to, const fs::path& from, const fs::path& saveDir, bool keepSize) {
    Outcome scratch;
    for (const fs::path& t : Targets(to, saveDir)) {
        if (!ClearDir(t, keepSize) || !CopyTree(from, t, scratch)) return false;
        if (!SameTree(from, false, t, keepSize)) return false;
    }
    return true;
}

// Puts a backup made by CopyGameSave (a copy of the whole save folder) back.
bool PutBackup(const Root& to, const fs::path& saved, const fs::path& saveDir) {
    Outcome scratch;
    if (to.family == 'y') {
        return ClearDir(saveDir, false) && CopyTree(saved, saveDir, scratch) && SameTree(saved, false, saveDir, false);
    }
    bool any = false;
    for (const wchar_t* sub : {L"0", L"1"}) {
        if (!PlainDir(saved / sub)) continue;
        any = true;
        if (!ClearDir(saveDir / sub, false) || !CopyTree(saved / sub, saveDir / sub, scratch) ||
            !SameTree(saved / sub, false, saveDir / sub, false))
            return false;
    }
    return any;
}

// A new <job> folder for a backup of that profile's save of that game.
fs::path NewJob(const std::wstring& backups, const Root& to, const std::string& user, const std::string& title) {
    const fs::path base = P(backups) / WidenAscii(to.emu) / WidenAscii(LowerAscii(WidenAscii(user))) / WidenAscii(title);
    const std::wstring stamp = Stamp();
    std::error_code ec;
    for (int i = 1; i < 100; i++) {
        const fs::path job = base / (i == 1 ? stamp : stamp + L" (" + std::to_wstring(i) + L")");
        if (!fs::exists(fs::symlink_status(job, ec))) {
            fs::create_directories(job, ec);
            return PlainDir(job) ? job : fs::path();
        }
    }
    return {};
}

// Which data folder a backup came from, kept beside it (as this PC writes text).
const wchar_t kFromFile[] = L"from.txt";
void WriteFrom(const fs::path& job, const Root& to) {
    std::ofstream f(job / kFromFile, std::ios::binary);
    const std::wstring d = to.dir;
    f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size() * sizeof(wchar_t)));
}
std::wstring ReadFrom(const fs::path& job) {
    std::ifstream f(job / kFromFile, std::ios::binary);
    if (!f) return {};
    std::string raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (raw.size() % sizeof(wchar_t) || raw.size() > 8192) return {};
    std::wstring d(raw.size() / sizeof(wchar_t), L' ');
    std::copy(raw.begin(), raw.end(), reinterpret_cast<char*>(&d[0]));
    return d;
}

// A Ryujinx save's sizes (ExtraData: DataSize at 0x58, JournalSize at 0x60,
// little-endian), as the yuzu family's size file, for a new yuzu save.
bool WriteSizeFromExtra(const fs::path& ryuSave, const fs::path& yuzuSave) {
    for (const wchar_t* k : {L"ExtraData0", L"ExtraData1"}) {
        std::ifstream f(ryuSave / k, std::ios::binary);
        unsigned char b[0x68] = {};
        if (!f || !f.read(reinterpret_cast<char*>(b), sizeof b)) continue;
        uint64_t data = 0, journal = 0;
        for (int i = 7; i >= 0; i--) {
            data = data << 8 | b[0x58 + i];
            journal = journal << 8 | b[0x60 + i];
        }
        if (data == 0 || data > (1ull << 36) || journal > (1ull << 36)) continue;
        unsigned char o[16];
        for (int i = 0; i < 8; i++) {
            o[i] = static_cast<unsigned char>(data >> (8 * i));
            o[8 + i] = static_cast<unsigned char>(journal >> (8 * i));
        }
        std::ofstream w(yuzuSave / kSizeFile, std::ios::binary);
        w.write(reinterpret_cast<const char*>(o), 16);
        return static_cast<bool>(w);
    }
    return false;
}

bool RoomFor(const fs::path& dir, uint64_t need) {
    uint64_t free = 0;
    return !FreeSpace(W(dir), free) || free >= need + (16u << 20);
}

} // namespace

GameSave FindGameSave(const Root& r, const std::string& titleId, const std::string& userId, std::string& error) {
    GameSave s;
    error.clear();
    unsigned char id[16];
    if (r.dir.empty() || !HexBytes(userId, id) || std::all_of(id, id + 16, [](unsigned char c) { return c == 0; }) ||
        !IsTitleId(WidenAscii(titleId))) {
        error = "MISSING";
        return s;
    }
    const std::string title = LowerAscii(WidenAscii(titleId));
    for (const auto& save : UserSaves(r, userId, error))
        if (save.first == title) {
            if (s.found && LowerAscii(s.dir) != LowerAscii(save.second)) {
                // Two saves for one game and profile: which one the emulator opens is not known.
                error = "TWICE";
                return GameSave();
            }
            s.found = true;
            s.dir = save.second;
        }
    if (!s.found) {
        if (r.family == 'y') {
            std::wstring upper = WidenAscii(title);
            for (wchar_t& c : upper) c = static_cast<wchar_t>(c >= L'a' && c <= L'f' ? c - L'a' + L'A' : c);
            s.dir = UserSaveFolder(r, userId) + L"\\" + upper;
        }
        s.content = s.dir;
        return s;
    }
    const fs::path d = P(s.dir);
    s.content = r.family == 'y' ? s.dir : W(PlainDir(d / L"0") || !PlainDir(d / L"1") ? d / L"0" : d / L"1");
    s.bytes = SizeOfTree(P(s.content), &s.files);
    s.changed = Newest(P(s.content));
    return s;
}

Outcome CopyGameSave(const Root& from, const std::string& fromUser, const Root& to, const std::string& toUser,
                     const std::string& titleId, const std::wstring& backups) {
    Outcome out;
    std::string e1, e2;
    const GameSave src = FindGameSave(from, titleId, fromUser, e1);
    if (!src.found || !PlainDir(P(src.content))) {
        out.error = e1.empty() ? "MISSING" : e1;
        return out;
    }
    const GameSave dst = FindGameSave(to, titleId, toUser, e2);
    if (to.family == 'r' && !dst.found) {
        // (An emulator with no save at all has no index yet either.)
        out.error = e2.empty() || e2 == "NO_INDEX" ? "NEEDS_LAUNCH" : e2;
        return out;
    }
    if (!e2.empty() || dst.dir.empty()) {
        out.error = e2.empty() ? "MISSING" : e2;
        return out;
    }
    std::error_code ec;
    if (LowerAscii(src.dir) == LowerAscii(dst.dir) || (dst.found && fs::equivalent(P(src.dir), P(dst.dir), ec))) {
        out.error = "SAME";
        return out;
    }
    const uint64_t had = dst.found ? SizeOfTree(P(dst.dir)) : 0;
    if (!RoomFor(P(backups).has_parent_path() ? P(backups).parent_path() : P(backups), src.bytes + had) ||
        !RoomFor(P(to.dir), src.bytes)) {
        out.error = "NO_SPACE";
        return out;
    }
    const std::string title = LowerAscii(WidenAscii(titleId));
    const fs::path job = NewJob(backups, to, toUser, title);
    if (job.empty()) {
        out.error = "IO";
        return out;
    }
    WriteFrom(job, to);
    uint64_t gone = 0;
    // 1. The source, copied aside and compared. (Not the yuzu family's size
    // file for a Ryujinx: it means nothing there.)
    const bool skipSize = to.family != 'y';
    const fs::path stage = job / L"incoming";
    Outcome scratch;
    if (!CopyTree(P(src.content), stage, scratch)) {
        RemoveTree(job, gone);
        out.error = "IO";
        return out;
    }
    if (skipSize) fs::remove(stage / kSizeFile, ec);
    if (!SameTree(P(src.content), skipSize, stage, false)) {
        RemoveTree(job, gone);
        out.error = "VERIFY";
        return out;
    }
    // 2. What the target has, kept.
    const fs::path saved = job / L"save";
    if (dst.found && (!CopyTree(P(dst.dir), saved, scratch) || !SameTree(P(dst.dir), false, saved, false))) {
        RemoveTree(job, gone);
        out.error = "VERIFY";
        return out;
    }
    // 3. The target's files replaced, and compared with the copy.
    const bool keepSize = to.family == 'y' && !PlainFile(stage / kSizeFile);
    if (!PutFiles(to, stage, P(dst.dir), keepSize)) {
        if (dst.found) {
            PutBackup(to, saved, P(dst.dir));
            out.where = W(job);
        } else {
            RemoveTree(P(dst.dir), gone);
            RemoveTree(job, gone);
        }
        RemoveTree(stage, gone);
        out.error = "VERIFY";
        return out;
    }
    RemoveTree(stage, gone);
    // A new yuzu save from a Ryujinx one: the size the game asked for, from its ExtraData
    // (without it yuzu says the save is 0 bytes big).
    if (to.family == 'y' && from.family == 'r' && !PlainFile(P(dst.dir) / kSizeFile)) WriteSizeFromExtra(P(src.dir), P(dst.dir));
    if (dst.found) out.where = W(job);
    else RemoveTree(job, gone);
    out.ok = true;
    out.bytes = src.bytes;
    out.items = src.files;
    return out;
}

std::vector<SaveBackup> ListSaveBackups(const std::wstring& backups) {
    std::vector<SaveBackup> out;
    auto dirs = [](const fs::path& d) {
        std::vector<fs::path> v;
        std::error_code ec;
        for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec))
            if (PlainDir(it->path())) v.push_back(it->path());
        return v;
    };
    for (const fs::path& e : dirs(P(backups)))
        for (const fs::path& u : dirs(e))
            for (const fs::path& t : dirs(u)) {
                if (!IsTitleId(t.filename().wstring())) continue;
                for (const fs::path& j : dirs(t)) {
                    if (!PlainDir(j / L"save")) continue;
                    SaveBackup b;
                    b.emu = LowerAscii(e.filename().wstring());
                    b.user = LowerAscii(u.filename().wstring());
                    b.title = LowerAscii(t.filename().wstring());
                    b.stamp = j.filename().wstring();
                    b.dir = W(j);
                    b.from = ReadFrom(j);
                    b.bytes = SizeOfTree(j / L"save");
                    out.push_back(b);
                }
            }
    std::sort(out.begin(), out.end(), [](const SaveBackup& a, const SaveBackup& b) { return a.stamp > b.stamp; });
    return out;
}

Outcome RestoreGameSave(const Root& to, const SaveBackup& b, const std::wstring& backups) {
    Outcome out;
    const fs::path saved = P(b.dir) / L"save";
    std::map<std::wstring, FileSum> sums;
    if (!PlainDir(saved) || to.emu != b.emu || (!b.from.empty() && LowerAscii(b.from) != LowerAscii(to.dir))) {
        out.error = "MISSING";
        return out;
    }
    // The backup itself, read through before anything is changed.
    if (!SumTree(saved, sums, false)) {
        out.error = "VERIFY";
        return out;
    }
    std::string e;
    const GameSave dst = FindGameSave(to, b.title, b.user, e);
    if (to.family == 'r' && !dst.found) {
        out.error = e.empty() || e == "NO_INDEX" ? "NEEDS_LAUNCH" : e;
        return out;
    }
    if (!e.empty() || dst.dir.empty()) {
        out.error = e.empty() ? "MISSING" : e;
        return out;
    }
    const uint64_t need = SizeOfTree(saved), had = dst.found ? SizeOfTree(P(dst.dir)) : 0;
    if (!RoomFor(P(backups).has_parent_path() ? P(backups).parent_path() : P(backups), had + need) ||
        !RoomFor(P(to.dir), need)) {
        out.error = "NO_SPACE";
        return out;
    }
    const fs::path job = NewJob(backups, to, b.user, b.title);
    if (job.empty()) {
        out.error = "IO";
        return out;
    }
    WriteFrom(job, to);
    uint64_t gone = 0;
    Outcome scratch;
    const fs::path now = job / L"save";
    if (dst.found && (!CopyTree(P(dst.dir), now, scratch) || !SameTree(P(dst.dir), false, now, false))) {
        RemoveTree(job, gone);
        out.error = "VERIFY";
        return out;
    }
    if (!PutBackup(to, saved, P(dst.dir))) {
        if (dst.found) PutBackup(to, now, P(dst.dir));
        else RemoveTree(P(dst.dir), gone);
        out.error = "VERIFY";
        if (dst.found) out.where = W(job);
        else RemoveTree(job, gone);
        return out;
    }
    if (dst.found) out.where = W(job);
    else RemoveTree(job, gone);
    out.ok = true;
    out.bytes = need;
    return out;
}

} // namespace emudata
