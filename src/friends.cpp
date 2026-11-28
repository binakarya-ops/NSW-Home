// See friends.h.
#include "friends.h"
#include "fr_bencode.h"
#include "fr_crypto.h"
#include "fr_dht.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace friends {

const char* const kCardSalt = "card";
const char* const kNoteSalt = "note";
const char* const kStatusSalt = "st";
const char* const kMsgSalt = "msg";

namespace {

// Format version of every stored value (its first byte). Version 1 (round 1:
// one status per code, readable by anyone with the code) is not read any more.
constexpr char kVersion = 2;
// PBKDF2 rounds, twice: between an identity and its code, and between a code
// and the keys of its places. A code is only twelve digits. Making an identity
// that gives a chosen code takes some 10^12 tries of this; trying every code
// against a card's place (to read a nickname off a node) takes 10^12 too.
constexpr uint32_t kCodeRounds = 200000;
// A node accepts 1000 bytes; NSW-Home stops at 800. A node's answer carries
// the value plus some 420 bytes of its own (keys, signature, eight nodes),
// and an answer that does not fit one datagram on the way (1400 bytes on
// some connections) is cut in pieces that many routers throw away.
constexpr size_t kMaxSealed = 800;
constexpr size_t kTag = 16, kNonce = 12;
constexpr size_t kMaxStatusBody = kMaxSealed - 1 - kNonce - kTag;
constexpr size_t kMaxName = 60; // bytes of a nickname or game name
constexpr int64_t kDay = 86400;
// A status' marks for waiting messages: six bytes each (one chance in 2^48 of
// mistaking another's for one's own), and at most a dozen.
constexpr size_t kWakeTag = 6, kMaxWake = 12;
// The first byte of a picture piece's plain text: which layout follows.
constexpr char kPicFormat = 1;
// The longest input PictureCanon looks at (an encoder's output for a picture
// this small, metadata included, is far below it).
constexpr size_t kPicCanonIn = 65536;
// A whole sealed piece (version, nonce, format, hash, index, data, tag) fits a stored value.
static_assert(1 + kNonce + 1 + kPicHash + 1 + kPicChunk + kTag <= kMaxSealed, "a picture piece fits one item");
static_assert(kPicMaxChunks * kPicChunk >= kPicMaxBytes && kPicSendBytes <= kPicMaxBytes, "the pieces hold the longest picture");
// An icon is a picture like any other to the pieces and to the files kept;
// its length fits the two bytes a record has for it.
constexpr int kIconChunks = PicChunks(kIconMaxBytes);
static_assert(kIconChunks <= kPicMaxChunks && kIconSendBytes <= kIconMaxBytes && kIconMaxBytes <= kPicMaxBytes && kIconMaxBytes <= 0xFFFF &&
                  kIconSend <= kIconMaxAnnounce,
              "an icon is a small picture");

// Cuts UTF-8 text to at most n bytes without splitting a character.
std::string Clip(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) n--;
    return s.substr(0, n);
}

// The byte strings in this file that start with "dockside" (historical name)
// are the program's former name, kept on purpose: as key-derivation labels,
// salts and signing contexts they are part of the wire format and decide
// every user's friend code. Changing one would cut everyone off from their
// friends; they stay as they are whatever the program is called.

// Encrypt-then-MAC: ChaCha20 (RFC 8439), then HMAC-SHA-256 over nonce and
// ciphertext cut to 16 bytes, both keys made by HKDF (RFC 5869) from
// `material` and a label of their own, so that no key serves two purposes.
std::string Seal(const std::string& material, const char* label, const std::string& nonce, const std::string& plain) {
    const std::string k = frc::Hkdf("", material, std::string("dockside-v2 ") + label, 64);
    const std::string ct = frc::ChaCha20(k.substr(0, 32), nonce, 1, plain);
    return nonce + ct + frc::HmacSha256(k.substr(32), nonce + ct).substr(0, kTag);
}
bool Unseal(const std::string& material, const char* label, const std::string& sealed, std::string& plain) {
    if (sealed.size() < kNonce + kTag) return false;
    const std::string k = frc::Hkdf("", material, std::string("dockside-v2 ") + label, 64);
    const std::string nonce = sealed.substr(0, kNonce), ct = sealed.substr(kNonce, sealed.size() - kNonce - kTag);
    if (!frc::SameBytes(frc::HmacSha256(k.substr(32), nonce + ct).substr(0, kTag), sealed.substr(sealed.size() - kTag))) return false;
    plain = frc::ChaCha20(k.substr(0, 32), nonce, 1, ct);
    return true;
}

// True when the text is a title ID as a status carries one: 16 hex digits.
bool TitleId(const std::string& idHex) {
    return idHex.size() == 16 && frc::Unhex(idHex).size() == 8;
}

ben::Val BodyOf(const Status& st, size_t games, bool moved) {
    ben::Val d = ben::Val::MakeDict();
    d.Set("v", 2);
    d.Set("n", Clip(st.nick, kMaxName));
    d.Set("s", st.state);
    d.Set("t", st.time);
    d.Set("p", static_cast<int64_t>(st.total));
    d.Set("c", st.colour);
    if (moved) d.Set("m", 1);
    if (st.state == Playing) {
        d.Set("g", Clip(st.game, kMaxName));
        d.Set("i", frc::Unhex(st.gameId));
    }
    ben::Val list = ben::Val::MakeList();
    for (size_t i = 0; i < games && i < st.games.size(); i++) {
        ben::Val g = ben::Val::MakeList();
        g.list.push_back(frc::Unhex(st.games[i].id));
        g.list.push_back(Clip(st.games[i].name, kMaxName));
        g.list.push_back(static_cast<int64_t>(st.games[i].seconds));
        list.list.push_back(std::move(g));
    }
    d.Set("l", std::move(list));
    if (!st.wake.empty()) {
        ben::Val w = ben::Val::MakeList();
        for (size_t i = 0; i < st.wake.size() && i < kMaxWake; i++) w.list.push_back(st.wake[i].substr(0, kWakeTag));
        d.Set("w", std::move(w));
    }
    // The picture's hash and length, both or neither. (A reader of before
    // pictures existed reads its keys by name and passes over these two.)
    if (st.pic.size() == kPicHash && st.picSize >= 1 && st.picSize <= kPicMaxBytes) {
        d.Set("x", st.pic);
        d.Set("z", static_cast<int64_t>(st.picSize));
    }
    // The icons, in the order given: only of games this very body lists (the
    // one being played, or one of the `games` tuples written above) that have
    // a title ID, one per game, each with a hash and a length that are what
    // they must be. A game the caller trims off the list takes its icon along.
    if (!st.icons.empty()) {
        std::vector<std::string> listed, used;
        if (st.state == Playing && TitleId(st.gameId)) listed.push_back(IconKey(st.gameId));
        for (size_t i = 0; i < games && i < st.games.size(); i++)
            if (TitleId(st.games[i].id)) listed.push_back(IconKey(st.games[i].id));
        std::string y;
        for (const IconRef& r : st.icons) {
            if (used.size() >= static_cast<size_t>(kIconMaxAnnounce)) break;
            const std::string key = IconKey(r.id);
            if (key.empty() || r.hash.size() != kPicHash || r.size < kPicMinBytes || r.size > kIconMaxBytes) continue;
            if (std::find(listed.begin(), listed.end(), key) == listed.end() || std::find(used.begin(), used.end(), key) != used.end()) continue;
            used.push_back(key);
            y += key + r.hash;
            y += static_cast<char>(r.size >> 8);
            y += static_cast<char>(r.size & 0xFF);
        }
        if (!y.empty()) d.Set("y", y);
    }
    return d;
}

// The body with as many games as fit in `limit` bytes.
std::string EncodeBody(const Status& st, size_t limit, bool moved = false) {
    size_t n = st.games.size();
    for (;;) {
        std::string out = ben::Encode(BodyOf(st, n, moved));
        if (out.size() <= limit || n == 0) return out;
        n--;
    }
}

bool DecodeBody(const std::string& body, Status& st, bool* moved = nullptr) {
    ben::Val d;
    if (!ben::Decode(body, d) || d.type != ben::Val::Dict || d.Int_("v") != 2) return false;
    if (!d.Has("n", ben::Val::Str) || !d.Has("t", ben::Val::Int)) return false;
    st = Status();
    st.nick = Clip(d.Str_("n"), kMaxName);
    int64_t state = d.Int_("s");
    st.state = state == Playing ? Playing : state == SignedOff ? SignedOff : InMenu;
    st.time = d.Int_("t");
    st.total = static_cast<uint64_t>((std::max)(int64_t{0}, d.Int_("p")));
    int64_t colour = d.Int_("c", -1);
    st.colour = colour >= 0 && colour < 64 ? static_cast<int>(colour) : -1;
    st.game = Clip(d.Str_("g"), kMaxName);
    st.gameId = frc::Hex(d.Str_("i").substr(0, 8));
    if (moved) *moved = d.Int_("m") != 0;
    if (const ben::Val* l = d.Get("l"))
        if (l->type == ben::Val::List)
            for (const auto& g : l->list) {
                if (g.type != ben::Val::List || g.list.size() != 3 || g.list[0].type != ben::Val::Str ||
                    g.list[1].type != ben::Val::Str || g.list[2].type != ben::Val::Int)
                    continue;
                GameTime t;
                t.id = frc::Hex(g.list[0].s.substr(0, 8));
                t.name = Clip(g.list[1].s, kMaxName);
                t.seconds = static_cast<uint64_t>((std::max)(int64_t{0}, g.list[2].i));
                st.games.push_back(std::move(t));
            }
    if (const ben::Val* w = d.Get("w"))
        if (w->type == ben::Val::List)
            for (const auto& t : w->list)
                if (t.type == ben::Val::Str && t.s.size() == kWakeTag && st.wake.size() < kMaxWake) st.wake.push_back(t.s);
    // A picture is only announced by a hash of the right length together with
    // a length in range; anything else there and the status has no picture.
    const int64_t z = d.Int_("z");
    if (d.Has("x", ben::Val::Str) && d.Has("z", ben::Val::Int) && d.Str_("x").size() == kPicHash && z >= 1 &&
        z <= static_cast<int64_t>(kPicMaxBytes)) {
        st.pic = d.Str_("x");
        st.picSize = static_cast<uint32_t>(z);
    }
    // The icons: a string of whole records, of which the first
    // kIconMaxAnnounce are looked at. One is taken when its length is that of
    // a picture an icon may be, its bytes for the game are those of a game
    // this status lists (the first such game: that is whose icon it is) and
    // no record before it was for the same game. Anything else there and that
    // record, or the whole key, is passed over; the status is read all the same.
    // (The game of key "i" counts only while the state is "playing", as for
    // the writer: BodyOf.)
    if (const ben::Val* y = d.Get("y"))
        if (y->type == ben::Val::Str && !y->s.empty() && y->s.size() % kIconRecord == 0) {
            std::vector<std::pair<std::string, std::string>> listed; // bytes for the game, its title ID
            auto list = [&](const std::string& id) {
                if (TitleId(id)) listed.emplace_back(IconKey(id), id);
            };
            if (st.state == Playing) list(st.gameId);
            for (const GameTime& g : st.games) list(g.id);
            const size_t records = (std::min)(y->s.size() / kIconRecord, static_cast<size_t>(kIconMaxAnnounce));
            for (size_t r = 0; r < records; r++) {
                const size_t at = r * kIconRecord;
                const std::string key = y->s.substr(at, kIconKey);
                const uint32_t size = (static_cast<uint32_t>(static_cast<unsigned char>(y->s[at + kIconKey + kPicHash])) << 8) |
                                      static_cast<unsigned char>(y->s[at + kIconKey + kPicHash + 1]);
                if (size < kPicMinBytes || size > kIconMaxBytes) continue;
                std::string id;
                for (const auto& l : listed)
                    if (id.empty() && l.first == key) id = l.second;
                bool twice = id.empty();
                for (const IconRef& have : st.icons) twice = twice || IconKey(have.id) == key;
                if (twice) continue;
                IconRef ref;
                ref.id = id;
                ref.hash = y->s.substr(at + kIconKey, kPicHash);
                ref.size = size;
                st.icons.push_back(std::move(ref));
            }
        }
    return true;
}

int ColourOf(int64_t c) {
    return c >= 0 && c < 64 ? static_cast<int>(c) : -1;
}

// X25519 with the all-zero answer of a low-order point refused (RFC 7748, 6.1).
std::string SharedSecret(const std::string& secret, const std::string& theirs) {
    std::string s = frc::X25519(secret, theirs);
    if (s.size() != 32 || frc::SameBytes(s, std::string(32, '\0'))) return {};
    return s;
}

} // namespace

bool ValidCode(const std::string& code) {
    if (code.size() != 12) return false;
    for (char c : code)
        if (c < '0' || c > '9') return false;
    return true;
}

std::string CodeOf(const std::string& identity) {
    const std::string h = frc::Pbkdf2Sha256(identity, "dockside.friendcode.v2", kCodeRounds);
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v = (v << 8) | static_cast<unsigned char>(h[i]);
    // (64 bits folded to twelve digits: no code is more than 1.00002 times as likely as another.)
    char out[16];
    snprintf(out, sizeof out, "%012llu", static_cast<unsigned long long>(v % 1000000000000ULL));
    return out;
}

Keys DeriveKeys(const std::string& code) {
    Keys k;
    std::string master = frc::Pbkdf2Sha256("dockside-friend-code:" + code, "dockside.friends.v2", kCodeRounds);
    k.seed = frc::Sha256("slot" + master);
    k.seal = frc::Sha256("seal" + master);
    k.pub = frc::Ed25519Public(k.seed);
    return k;
}

int64_t DayOf(int64_t unix) {
    return unix >= 0 ? unix / kDay : (unix - kDay + 1) / kDay;
}

std::string InboxSalt(int64_t day, int slot) {
    return "rq" + std::to_string(day) + "." + std::to_string(slot);
}

std::string SealCard(const Keys& k, const std::string& idSeed, const Card& c, bool open) {
    ben::Val d = ben::Val::MakeDict();
    d.Set("v", 2).Set("o", open ? 1 : 0).Set("x", c.dh);
    if (open) d.Set("n", Clip(c.nick, kMaxName)).Set("c", c.colour);
    const std::string body = ben::Encode(d);
    const std::string idPub = frc::Ed25519Public(idSeed);
    // Signed together with the place it is meant for: a card cannot be moved to another code.
    const std::string plain = idPub + frc::Ed25519Sign(idSeed, idPub, "dockside-card-v2" + k.pub + body) + body;
    // The nonce follows from the content, so that the same card seals to the
    // same bytes and can be written again without anything changing.
    return std::string(1, kVersion) + Seal(k.seal, "card", frc::HmacSha256(k.seal, plain).substr(0, kNonce), plain);
}

bool OpenCard(const Keys& k, const std::string& code, const std::string& value, Card& c, bool& open, bool checkCode) {
    std::string plain;
    if (value.size() < 1 + kNonce + kTag + 96 || value.size() > kMaxSealed || value[0] != kVersion) return false;
    if (!Unseal(k.seal, "card", value.substr(1), plain) || plain.size() < 97) return false;
    const std::string pub = plain.substr(0, 32), sig = plain.substr(32, 64), body = plain.substr(96);
    if (!frc::Ed25519Verify(pub, "dockside-card-v2" + k.pub + body, sig)) return false;
    ben::Val d;
    if (!ben::Decode(body, d) || d.type != ben::Val::Dict || d.Int_("v") != 2 || d.Str_("x").size() != 32) return false;
    if (checkCode && CodeOf(pub) != code) return false;
    c = Card();
    c.code = code;
    c.identity = pub;
    c.dh = d.Str_("x");
    open = d.Int_("o") != 0;
    c.nick = Clip(d.Str_("n"), kMaxName);
    c.colour = ColourOf(d.Int_("c", -1));
    return true;
}

std::string SealRequest(const Card& to, const std::string& fromSeed, const Envelope& e, const std::string& ephemeral) {
    const std::string ePub = frc::X25519Base(ephemeral), ss = SharedSecret(ephemeral, to.dh);
    if (ss.empty() || to.identity.size() != 32) return {};
    ben::Val d = ben::Val::MakeDict();
    d.Set("v", 2).Set("k", e.kind).Set("c", e.from.code).Set("x", e.from.dh).Set("t", e.time);
    if (e.kind == 1) d.Set("n", Clip(e.from.nick, kMaxName)).Set("o", e.from.colour);
    const std::string body = ben::Encode(d);
    const std::string idPub = frc::Ed25519Public(fromSeed);
    // Signed for this recipient: a request cannot be passed on to someone else.
    const std::string plain = idPub + frc::Ed25519Sign(fromSeed, idPub, "dockside-request-v2" + to.identity + body) + body;
    // A new X25519 key for every request: the sealed bytes say nothing about
    // who sent them, even to someone who knows the sender's card.
    return std::string(1, kVersion) + ePub + Seal(frc::Sha256(ss + ePub + to.dh), "request", std::string(kNonce, '\0'), plain);
}

bool OpenRequest(const std::string& myIdentity, const std::string& myDhSecret, const std::string& myDh, const std::string& value, Envelope& e) {
    if (value.size() < 1 + 32 + kNonce + kTag + 97 || value.size() > kMaxSealed || value[0] != kVersion) return false;
    const std::string ePub = value.substr(1, 32), ss = SharedSecret(myDhSecret, ePub);
    std::string plain;
    if (ss.empty() || !Unseal(frc::Sha256(ss + ePub + myDh), "request", value.substr(33), plain) || plain.size() < 97) return false;
    const std::string pub = plain.substr(0, 32), sig = plain.substr(32, 64), body = plain.substr(96);
    if (!frc::Ed25519Verify(pub, "dockside-request-v2" + myIdentity + body, sig)) return false;
    ben::Val d;
    if (!ben::Decode(body, d) || d.type != ben::Val::Dict || d.Int_("v") != 2) return false;
    e = Envelope();
    e.kind = static_cast<int>(d.Int_("k"));
    e.time = d.Int_("t");
    e.from.identity = pub;
    e.from.code = d.Str_("c");
    e.from.dh = d.Str_("x");
    e.from.nick = Clip(d.Str_("n"), kMaxName);
    e.from.colour = ColourOf(d.Int_("o", -1));
    return (e.kind == 1 || e.kind == 2) && ValidCode(e.from.code) && e.from.dh.size() == 32 && pub != myIdentity;
}

PairKeys PairKeysOf(const std::string& shared, const std::string& writer) {
    PairKeys k;
    k.seed = frc::Hkdf("dockside-note-v2", shared, "place" + writer, 32);
    k.seal = frc::Hkdf("dockside-note-v2", shared, "seal" + writer, 32);
    k.pub = frc::Ed25519Public(k.seed);
    return k;
}

std::string SealNote(const PairKeys& k, const Note& n, const std::string& nonce) {
    ben::Val d = ben::Val::MakeDict();
    d.Set("v", 2).Set("s", n.state).Set("t", n.time);
    if (n.state == 1) d.Set("g", n.gen).Set("k", n.key).Set("p", n.place);
    return std::string(1, kVersion) + Seal(k.seal, "note", nonce, ben::Encode(d));
}

bool OpenNote(const PairKeys& k, const std::string& value, Note& n) {
    std::string plain;
    if (value.size() < 1 + kNonce + kTag || value.size() > kMaxSealed || value[0] != kVersion) return false;
    if (!Unseal(k.seal, "note", value.substr(1), plain)) return false;
    ben::Val d;
    if (!ben::Decode(plain, d) || d.type != ben::Val::Dict || d.Int_("v") != 2) return false;
    n = Note();
    n.state = d.Int_("s") == 1 ? 1 : 0;
    n.time = d.Int_("t");
    n.gen = d.Int_("g");
    n.key = d.Str_("k");
    n.place = d.Str_("p");
    return n.state == 0 || (n.key.size() == 32 && n.place.size() == 32);
}

std::string SealStatus(const std::string& key, const Status& st, bool moved, const std::string& nonce) {
    return std::string(1, kVersion) + Seal(key, "status", nonce, EncodeBody(st, kMaxStatusBody, moved));
}

bool OpenStatus(const std::string& key, const std::string& value, Status& st, bool& moved) {
    std::string plain;
    if (value.size() < 1 + kNonce + kTag || value.size() > kMaxSealed || value[0] != kVersion) return false;
    return Unseal(key, "status", value.substr(1), plain) && DecodeBody(plain, st, &moved);
}

std::string SealMessage(const PairKeys& k, const std::string& body, const std::string& nonce) {
    // (Its own label: the key that seals messages is not the one that seals notes.)
    return std::string(1, kVersion) + Seal(k.seal, "message", nonce, body);
}

bool OpenMessage(const PairKeys& k, const std::string& value, std::string& body) {
    if (value.size() < 1 + kNonce + kTag || value.size() > kMaxSealed || value[0] != kVersion) return false;
    return Unseal(k.seal, "message", value.substr(1), body);
}

std::string WakeTag(const PairKeys& k, int64_t statusTime) {
    return frc::HmacSha256(k.seal, "dockside-wake-v2 " + std::to_string(statusTime)).substr(0, kWakeTag);
}

// ---- the picture ------------------------------------------------------------

std::string PictureHash(const std::string& jpeg) {
    return frc::Sha256(jpeg).substr(0, kPicHash);
}

// A JPEG is a row of segments: FF, a marker byte, a two-byte length that
// counts itself, the content. After the "start of scan" segment comes the
// image data, in which FF is always followed by 00 (a data byte FF) or by a
// marker. Every position read below is checked against the end first, and a
// length is believed only when it stays inside the bytes.
bool PictureCheck(const std::string& jpeg) {
    const size_t n = jpeg.size();
    if (n < kPicMinBytes || n > kPicMaxBytes) return false;
    auto b = [&](size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(jpeg[i])); };
    if (b(0) != 0xFF || b(1) != 0xD8) return false;
    bool frame = false;
    bool quant[4] = {false, false, false, false}, huff[2][2] = {{false, false}, {false, false}};
    unsigned restart = 0, compId[3] = {0, 0, 0}, compQuant[3] = {0, 0, 0};
    size_t p = 2;
    for (;;) {
        // (p never passes n: it only moves to the end of a segment checked to lie inside.)
        if (n - p < 4 || b(p) != 0xFF) return false;
        const unsigned marker = b(p + 1);
        const size_t len = (b(p + 2) << 8) | b(p + 3);
        if (len < 2 || len > n - p - 2) return false;
        const size_t d = p + 4, end = p + 2 + len, size = len - 2; // the content is [d, end)
        // The JFIF header is the first segment and no other is: with it the
        // three components are brightness and two of colour for every
        // decoder, whatever names the frame gives them.
        if ((p == 2) != (marker == 0xE0)) return false;
        if (marker == 0xE0) {
            // (Without a thumbnail.)
            if (size != 14 || jpeg.compare(d, 5, "JFIF\0", 5) != 0 || b(d + 12) != 0 || b(d + 13) != 0) return false;
        } else if (marker == 0xDB) {
            // Quantization tables: each a byte (precision, number) and 64 values of 8 bits.
            if (size == 0 || size % 65 != 0) return false;
            for (size_t q = d; q < end; q += 65) {
                if (b(q) > 3) return false; // (precision in the high half: 0 is 8 bits)
                quant[b(q)] = true;
            }
        } else if (marker == 0xC4) {
            // Huffman tables: each a byte (class, number), how many codes there
            // are of each length from 1 to 16 bits, then that many symbols.
            if (size == 0) return false;
            for (size_t q = d; q < end;) {
                if (end - q < 17) return false;
                const unsigned cls = b(q) >> 4, id = b(q) & 15;
                if (cls > 1 || id > 1) return false;
                size_t total = 0;
                unsigned left = 1; // codes still free at this length: more codes than that is no table
                for (size_t l = 1; l <= 16; l++) {
                    const unsigned count = b(q + l);
                    left <<= 1;
                    if (count > left) return false;
                    left -= count;
                    total += count;
                }
                if (total == 0 || total > 256 || total > end - q - 17) return false;
                // (A DC symbol is a number of bits, at most 11 for 8-bit pictures.)
                if (cls == 0)
                    for (size_t i = 0; i < total; i++)
                        if (b(q + 17 + i) > 11) return false;
                huff[cls][id] = true;
                q += 17 + total;
            }
        } else if (marker == 0xDD) {
            if (size != 2) return false;
            restart = (b(d) << 8) | b(d + 1);
        } else if (marker == 0xC0) {
            // The frame: baseline, 8 bits, square, three components.
            if (frame || size != 15 || b(d) != 8 || b(d + 5) != 3) return false;
            const unsigned height = (b(d + 1) << 8) | b(d + 2), width = (b(d + 3) << 8) | b(d + 4);
            if (width != height || width < static_cast<unsigned>(kPicMinSide) || width > static_cast<unsigned>(kPicMaxSide)) return false;
            for (size_t c = 0; c < 3; c++) {
                compId[c] = b(d + 6 + 3 * c);
                const unsigned sampling = b(d + 7 + 3 * c);
                compQuant[c] = b(d + 8 + 3 * c);
                // Brightness at 1x1 or 2x2, colour at 1x1.
                if (c == 0 ? (sampling != 0x11 && sampling != 0x22) : sampling != 0x11) return false;
                if (compQuant[c] > 3) return false;
            }
            if (compId[0] == compId[1] || compId[0] == compId[2] || compId[1] == compId[2]) return false;
            frame = true;
        } else if (marker == 0xDA) {
            // The one scan: all three components in the frame's order, the
            // whole range of coefficients at once, with tables that were given.
            if (!frame || size != 10 || b(d) != 3) return false;
            for (size_t c = 0; c < 3; c++) {
                const unsigned tables = b(d + 2 + 2 * c);
                if (b(d + 1 + 2 * c) != compId[c] || (tables >> 4) > 1 || (tables & 15) > 1) return false;
                if (!huff[0][tables >> 4] || !huff[1][tables & 15] || !quant[compQuant[c]]) return false;
            }
            if (b(d + 7) != 0 || b(d + 8) != 63 || b(d + 9) != 0) return false;
            p = end;
            break;
        } else {
            // Every other marker: progressive, extended, lossless and
            // arithmetic frames, application segments, comments, a line count,
            // or a marker that has no place here at all.
            return false;
        }
        p = end;
    }
    // The image data, up to the end mark that must be the last two bytes.
    const size_t first = p;
    unsigned nextRestart = 0;
    for (;;) {
        if (p >= n) return false;
        if (b(p) != 0xFF) {
            p++;
            continue;
        }
        if (n - p < 2) return false;
        const unsigned marker = b(p + 1);
        if (marker == 0x00 || (restart != 0 && marker == 0xD0 + nextRestart)) {
            // (Restart marks only when an interval was given, and in their order, 0 to 7 and around.)
            if (marker != 0x00) nextRestart = (nextRestart + 1) & 7;
            p += 2;
            continue;
        }
        return marker == 0xD9 && p + 2 == n && p > first;
    }
}

bool PictureCanon(const std::string& in, std::string& out) {
    out.clear();
    const size_t n = in.size();
    if (n < 4 || n > kPicCanonIn) return false;
    auto b = [&](size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(in[i])); };
    if (b(0) != 0xFF || b(1) != 0xD8) return false;
    std::string header, rest;
    size_t p = 2;
    for (;;) {
        if (n - p < 4 || b(p) != 0xFF) return false;
        const unsigned marker = b(p + 1);
        const size_t len = (b(p + 2) << 8) | b(p + 3);
        if (len < 2 || len > n - p - 2) return false;
        if (marker == 0xDA) {
            // From the scan on, everything as it is (PictureCheck looks at it).
            rest.append(in, p, n - p);
            break;
        }
        if (marker == 0xEE && len >= 7 && in.compare(p + 4, 5, "Adobe") == 0 && (len < 14 || b(p + 4 + 11) != 1)) {
            // Adobe's segment saying the components are not brightness and
            // colour (red, green and blue as they are): taken out, the
            // picture would be shown in wrong colours, so none is made.
            return false;
        }
        if (marker == 0xE0 && header.empty() && len == 16 && in.compare(p + 4, 5, "JFIF\0", 5) == 0) {
            header = in.substr(p, 2 + len); // the first plain JFIF header is kept, and goes first
        } else if ((marker >= 0xE0 && marker <= 0xEF) || marker == 0xFE) {
            // Application segments (Exif, colour profiles, thumbnails) and comments: dropped.
        } else {
            rest.append(in, p, 2 + len);
        }
        p += 2 + len;
    }
    std::string made = in.substr(0, 2) + header + rest;
    if (!PictureCheck(made)) return false;
    out.swap(made);
    return true;
}

std::string PicSalt(int index) {
    return "p" + std::to_string(index);
}

std::string IconKey(const std::string& idHex) {
    if (!TitleId(idHex)) return {};
    return frc::Sha256("dockside-icon-v2" + frc::Unhex(idHex)).substr(0, kIconKey);
}

namespace {
// What an icon's places have in common (eight bytes), and the salt of one.
// (Under the status key: a salt goes to the nodes as it is, and the hash of a
// well-known game's icon would tell them the game.)
constexpr size_t kIconTag = 8;
std::string IconTag(const std::string& key, const std::string& hash) {
    return frc::HmacSha256(key, "dockside-icon-place-v2" + hash).substr(0, kIconTag);
}
std::string IconTagSalt(const std::string& tag, int index) {
    return "g" + frc::Hex(tag) + "." + std::to_string(index);
}
} // namespace

std::string IconSalt(const std::string& key, const std::string& hash, int index) {
    if (key.size() != 32 || hash.size() != kPicHash || index < 0 || index >= kIconChunks) return {};
    return IconTagSalt(IconTag(key, hash), index);
}

std::string SealPicChunk(const std::string& key, const std::string& hash, int index, const std::string& data) {
    if (hash.size() != kPicHash || index < 0 || index >= kPicMaxChunks || data.size() > kPicChunk) return {};
    const std::string plain = std::string(1, kPicFormat) + hash + std::string(1, static_cast<char>(index)) + data;
    // The nonce follows from the content, as the card's does: written again, a piece is the same bytes.
    return std::string(1, kVersion) + Seal(key, "pic", frc::HmacSha256(key, plain).substr(0, kNonce), plain);
}

bool OpenPicChunk(const std::string& key, const std::string& value, const std::string& hash, int index, std::string& data) {
    data.clear();
    const size_t head = 1 + kPicHash + 1;
    if (hash.size() != kPicHash || index < 0 || index >= kPicMaxChunks) return false;
    if (value.size() < 1 + kNonce + kTag + head || value.size() > kMaxSealed || value[0] != kVersion) return false;
    std::string plain;
    if (!Unseal(key, "pic", value.substr(1), plain) || plain.size() < head || plain.size() > head + kPicChunk) return false;
    if (plain[0] != kPicFormat || !frc::SameBytes(plain.substr(1, kPicHash), hash) || static_cast<unsigned char>(plain[1 + kPicHash]) != index)
        return false;
    data = plain.substr(head);
    return true;
}

int64_t UnixNow() {
    return static_cast<int64_t>(std::time(nullptr));
}

bool Online(const Friend& f, int64_t now) {
    return f.known && f.st.state != SignedOff && now - f.seen < kOnlineSeconds;
}

namespace {

// ---- the module's state ---------------------------------------------------

// A picture of a friend's being fetched (not kept on disk): the profile
// picture their status names, or the icon of a game it lists. Which one and
// how long it is, the pieces read so far (an empty one is still to be read),
// when the next read is due, how long the wait after a miss has become, and
// whether a piece of it has been asked for yet.
struct Fetch {
    bool icon = false;
    std::string hash;
    uint32_t size = 0;
    std::vector<std::string> parts;
    double at = 0, delay = 0;
    bool begun = false;
};
// Icons of one friend's that arrived whole and were refused: so many are
// remembered, the latest ones.
constexpr size_t kIconBadMost = 16;

struct Mate {
    Friend f;
    std::string identity, dh;     // theirs
    std::string key, place;       // their status key and place, from their note
    int64_t gen = -1;
    // The picture shown for them: the hash of one whose bytes are held
    // (Shared::pics), or empty for the disc. `f.pic` is this, in hex.
    std::string shown;
    // Not kept on disk:
    std::string shared;           // X25519 secret of the two
    double readAt = 0, noteReadAt = 0, noteWriteAt = 0, lastOkAt = -1e9;
    int64_t knownSeq = -1, noteSeq = -1;
    bool noteDirty = true;        // our note to them has to be written
    // Messages (not kept on disk: they only matter for minutes). Ours to them:
    std::string msgOut;
    bool msgDirty = false;
    MsgState msgState = MsgState::None;
    int msgFails = 0, msgSerial = 0;
    double msgWriteAt = 0;
    int64_t msgAt = 0;            // when it was stored (Unix): the status carries its mark for a while
    // Theirs to us:
    std::string msgIn;
    int64_t msgInSeq = -1, msgInAt = 0;
    double msgReadAt = -1;        // -1: no read due; else when
    int msgRetries = 0;
    bool expect = false;
    double expectAt = 0;
    // What is being fetched from them (not kept on disk): at most one
    // profile picture, the first entry when there is one, and the icons of
    // their status that a page asked for (kIconMaxAnnounce at most). See
    // SettlePictures. `getBeganAt`: when the first piece of the last profile
    // picture fetched from them was asked for (another one is not begun for
    // a while after that).
    std::vector<Fetch> gets;
    double getBeganAt = -1e18;
    // A picture of theirs that arrived whole and was not what its hash or a
    // picture has to be: not fetched again. And so for icons.
    std::string picBad;
    std::vector<std::string> iconBad;
    // How many more icons of theirs may be begun right now, and when that
    // was worked out: kIconMaxAnnounce at once, then one more every
    // Tuning::iconStartSeconds. A friend whose status lists other icons every
    // time costs so many reads and no more.
    double iconTokens = kIconMaxAnnounce, iconTokenAt = 0;
};

struct Asking {
    Request r;
    double writeAt = 0, pollAt = 0;
    int64_t day = -1;
    int slot = -1;
};

// Writes that have to happen whatever else goes on: kind 1, a withdrawn
// request's notice into its recipient's inbox; 2, "the friendship is over"
// in our note to someone; 3, "moved" at a status place no longer used; 4, an
// empty piece over a place that held a piece of a picture taken back: place
// `from` at `seed`, under the number `time`, `left` more times (like the
// others it is written a few times, apart: see section 6 of Run). At most one
// of kind 4 per place: see QueueBlanks. Kind 5 is the same for a piece of a
// game's icon: piece `from` of the icon whose places share `tag`.
constexpr int kBlankWrites = 3;
// An empty piece not written this long after it was asked for is of no use
// any more: nodes drop a piece a couple of hours after its last write, and
// none was written after that moment. (Its number says nothing of this: it
// follows the number of the pieces, which may be weeks old.)
constexpr int64_t kBlankForget = 3 * 3600;
// Empty pieces of kind 5 read from friends.dat at most (six games of five
// pieces, with room for some that were left to run out).
constexpr size_t kIconBlanksMost = 512;
struct Errand {
    int kind = 0;
    Card to;
    std::string seed, key, tag;
    int from = 0;
    int left = 1;
    int64_t time = 0;
    double at = 0;
    int64_t born = 0; // kinds 4 and 5: when it was asked for (Unix seconds)
};

// A game's icon as the page handed it over: the game's title ID (16 hex
// digits, small letters), the JPEG and its hash. In memory only.
struct IconHeld {
    std::string id, jpeg, hash;
};
// How many handed over are held (the six that go out are chosen among them
// by what the status lists), and how many of a list are looked at.
constexpr size_t kIconHold = 12, kIconLooked = 64;
// An icon's pieces at the status' place of now. Kept on disk: the game, the
// hash and the length; how many of its places may hold a piece (noted before
// each is written); the number the pieces go under there (0: none written
// yet); when all of them were last stored there and when one last was (Unix
// seconds, 0: never); and whether the status may name it: all its pieces were
// stored once (at this place, or at the one the status had before a friend
// was removed: friends hold it already then, and it is written here next).
// Not kept: per piece, whether it is stored here and when it is written next.
struct IconUp {
    std::string id, hash;
    uint32_t size = 0;
    int places = 0;
    int64_t seq = 0, storedAt = 0, touched = 0;
    bool named = false;
    bool ok[kIconChunks] = {};
    double at[kIconChunks] = {};
};
// Icons no longer sent are remembered this long after their last write, so
// that their places can still be written over should the user stop sharing
// (nodes drop a piece a couple of hours after its last write); and at most
// this many icons are remembered at all.
constexpr int64_t kIconForget = 3 * 3600;
constexpr size_t kIconUpMost = 24;

struct Owner {
    bool sharing = false;
    int colour = -2; // -2: never chosen
    // The terms agreed to (1: those of before the picture was named in them)
    // and the user's picture switch. See PictureAllowed.
    int terms = 1;
    bool picOn = false;
    std::string idSeed, idPub, dhSecret, dhPub, code;
    // The card as last written, and where things stand with it.
    std::string cardValue;
    int64_t cardSeq = 0;
    bool cardOpen = false, cardDirty = true, cardTrouble = false;
    double cardAt = 0;
    // The status key and place of now.
    int64_t gen = 0;
    std::string key, seed;
    std::vector<Mate> mates;
    std::vector<Request> received;
    std::vector<Asking> sent;
    std::vector<std::pair<std::string, int64_t>> declined; // identity, time of the request declined
    std::vector<Errand> errands;
    // Inbox places: when each was read, the version known, whether it holds something that is not ours.
    std::map<std::string, double> inboxAt;
    std::map<std::string, int64_t> inboxSeq;
    std::map<std::string, bool> junk;
    std::set<std::string> inboxOnce;
    // The status.
    Status self;
    bool selfSet = false, dirty = false;
    double dirtyAt = 0, nextPublish = 0;
    bool live = false; // a status that is not "signed off" is out there
    std::string liveSeed, liveKey;
    int64_t statusTime = 0; // of the last status written: the next one is always later
    Status liveSt;
    // The picture. What SetPicture handed over and its hash (not kept on disk):
    std::string pic, picHash;
    // The picture the status names, by hash and length: one whose pieces were
    // all stored. Empty whenever PictureAllowed is false.
    std::string annHash;
    uint32_t annSize = 0;
    // The number pieces are written under (it only ever goes up); the place
    // (its seed) where pieces may lie, the picture that number stands for
    // there, and how many places from p0 on may hold one. All kept on disk.
    int64_t picSeq = 0;
    std::string picSeed, picFor;
    int picPlaces = 0;
    // The writing of the pieces (not kept on disk): for which picture and
    // place the rest holds; per piece whether it was stored, under which
    // number, and when it is written next.
    std::string upHash, upSeed;
    bool upOk[kPicMaxChunks] = {};
    int64_t upSeq[kPicMaxChunks] = {};
    double upAt[kPicMaxChunks] = {};
    // A write that carries a piece of the picture, or a status that names
    // it, is on its way (the lock is not held meanwhile): taking the picture
    // back stops it. See WithdrawPicture.
    bool picFlying = false;
    // The games' icons. What SetIcons handed over, the most recently played
    // first (not kept on disk), and whether anything was in this run.
    std::vector<IconHeld> iconsIn;
    bool iconsGiven = false;
    // Those to send, the most wanted first (the game being played, then as
    // handed over; only games the status lists; kIconSend at most), worked
    // out again whenever `planStale`. See IconPlan.
    std::vector<IconRef> plan;
    bool planStale = true;
    // The pieces written: per icon, at the place `iconSeed` (the status' of
    // now, or these are none), and the number the last ones went under (it
    // only ever goes up). Kept on disk.
    std::vector<IconUp> iconUp;
    std::string iconSeed;
    int64_t iconSeq = 0;
    // A write that carries a piece of an icon, or a status that names one,
    // is on its way: stopped when the icons are taken back. See WithdrawIcons.
    bool iconFlying = false;
    // The friends' icons a page asked for (WantPictures): the friend's code
    // and the icon's hash, the most wanted first. Not kept on disk.
    std::vector<std::pair<std::string, std::string>> want;
};
// How many a page can ask for at a time.
constexpr size_t kWantMost = 64;

// What the network is: the DHT, or (unit tests) a store inside this process.
class Net {
public:
    virtual ~Net() = default;
    virtual dht::GetResult Get(const std::string& pub, const std::string& salt, int64_t knownSeq, double maxSeconds) = 0;
    virtual dht::PutResult Put(const std::string& pub, const std::string& salt, const std::string& value, int64_t seq,
                               const std::string& sig, double maxSeconds, bool refresh) = 0;
    virtual void SetRate(double) {}
    virtual void Count(Traffic&) {}
    virtual void Close() {}
};

struct MemItem {
    std::string value;
    int64_t seq = 0;
};
std::mutex memM;
std::map<std::string, MemItem> memStore;

// For the tests: what a write to a place runs into. `wait`: it takes that long
// before anything is stored, as the DHT's lookup does, and is given up when
// the operation is stopped meanwhile; `fail`: it reaches no node.
struct MemHurdle {
    double wait = 0;
    bool fail = false;
};
std::map<std::string, MemHurdle> memHurdles;

class MemNet : public Net {
public:
    explicit MemNet(std::atomic<bool>* stop) : stop_(stop) {}
    dht::GetResult Get(const std::string& pub, const std::string& salt, int64_t knownSeq, double) override {
        dht::GetResult g;
        g.reached = true;
        std::string v;
        int64_t seq = 0;
        if (MemGet(pub, salt, v, seq)) {
            g.maxSeq = seq;
            g.holders = 1;
            if (seq > knownSeq) g.items.push_back({v, seq});
        }
        return g;
    }
    dht::PutResult Put(const std::string& pub, const std::string& salt, const std::string& value, int64_t seq, const std::string& sig,
                       double, bool refresh) override {
        dht::PutResult r;
        r.reached = true;
        MemHurdle hurdle;
        {
            std::lock_guard<std::mutex> lk(memM);
            auto it = memHurdles.find(dht::Target(pub, salt));
            if (it != memHurdles.end()) hurdle = it->second;
        }
        for (const double until = frn::Now() + hurdle.wait; frn::Now() < until;) {
            if (stop_->load()) return r; // (stopped before anything was sent)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        r.sent = 1;
        if (hurdle.fail) return r;
        std::string old;
        int64_t oldSeq = 0;
        if (MemGet(pub, salt, old, oldSeq) && (oldSeq > seq || (oldSeq == seq && !refresh && old != value))) {
            r.conflicts = 1;
            return r;
        }
        r.stored = MemPut(pub, salt, value, seq, sig) ? 1 : 0;
        return r;
    }

private:
    std::atomic<bool>* stop_;
};

class DhtNet : public Net {
public:
    explicit DhtNet(std::atomic<bool>* stop) : c_(stop) {}
    dht::GetResult Get(const std::string& pub, const std::string& salt, int64_t knownSeq, double maxSeconds) override {
        return c_.Get(pub, salt, knownSeq, maxSeconds);
    }
    dht::PutResult Put(const std::string& pub, const std::string& salt, const std::string& value, int64_t seq, const std::string& sig,
                       double maxSeconds, bool refresh) override {
        return c_.Put(pub, salt, value, seq, sig, maxSeconds, refresh);
    }
    void SetRate(double r) override { c_.SetRate(r); }
    void Count(Traffic& t) override {
        t.packetsOut = c_.packetsOut;
        t.packetsIn = c_.packetsIn;
        t.bytesOut = c_.bytesOut;
        t.bytesIn = c_.bytesIn;
    }
    void Close() override { c_.Close(); }

private:
    dht::Client c_;
};

// Everything the module holds. Kept alive by the thread as well, so that a
// thread that could not be stopped in time (stuck in a name lookup) can be
// left behind at exit without touching freed memory.
struct Shared {
    std::mutex m;
    std::condition_variable cv;
    bool inited = false, offline = false, memory = false, threadStarted = false;
    std::string dir;
    std::map<std::string, Owner> owners;
    // Friends' pictures, by hash: every profile picture some friend is shown
    // with, every icon held that some friend's status lists, and no other.
    // Each has passed PictureCheck and has the hash it is filed under
    // (offline test runs put in what they like: TestSetPicture); the same
    // content named by two friends is held once. The same bytes are in
    // <data>/friendpics, which only the module's thread touches.
    std::map<std::string, std::string> pics;
    // The order they came in (those read from the folder at the start
    // first): when the folder is over its size, the oldest icon goes first.
    std::map<std::string, uint64_t> picAge;
    uint64_t picSerial = 0;
    // Icons dropped for the folder's size though a page wanted them: not
    // fetched again until there is room, or the pages want something else.
    std::set<std::string> capDropped;
    // Icons held (and no friend's profile picture): when a friend's status
    // last listed each (frn::Now). One no status lists any more stays for
    // Tuning::iconKeepSeconds after that. Not kept on disk.
    std::map<std::string, double> picListed;
    // An icon's piece is being written or read (the lock is not held
    // meanwhile): a message to write stops it. See SendMessage.
    bool iconOp = false;
    // A picture that has just arrived and whose file is being written: held
    // (it counts for the folder's size, and is not fetched again), and not
    // there for the pages until the file is. See section 6 of Run.
    std::string arriving;

    Look look = Look::Idle;
    bool lookTaken = false;
    std::string lookCode;
    Card lookResult;
    double lookReadyAt = 0;
    Look testLook = Look::NotFound;
    Card testCard;
    double testDelay = 1;

    bool watching = false, refresh = false;
    int refreshing = 0;
    std::atomic<unsigned> version{0};
    std::atomic<bool> abortOp{false}, quit{false}, done{false};
    Tuning tune;
    Traffic traffic;
    std::function<void(const std::string&)> log;
};

std::shared_ptr<Shared>& G() {
    static std::shared_ptr<Shared> g = std::make_shared<Shared>();
    return g;
}

void Log(Shared& s, const std::string& line) {
    if (s.log) s.log(line);
}

// ---- identities -------------------------------------------------------------

void NewGen(Owner& o) {
    o.gen++;
    o.key = frc::RandomBytes(32);
    o.seed = frc::RandomBytes(32);
}

void Complete(Owner& o) {
    if (o.idSeed.size() != 32) {
        o.idSeed = frc::RandomBytes(32);
        o.code.clear();
    }
    o.idPub = frc::Ed25519Public(o.idSeed);
    o.dhSecret = frc::Sha256("dockside-dh-v2" + o.idSeed);
    o.dhPub = frc::X25519Base(o.dhSecret);
    if (o.key.size() != 32 || o.seed.size() != 32) NewGen(o);
}

Owner& OwnerOf(Shared& s, const std::string& id) {
    Owner& o = s.owners[id];
    if (o.idPub.empty()) Complete(o);
    return o;
}

// (A fifth of a second, once per identity.)
const std::string& CodeFor(Owner& o) {
    if (o.code.empty()) o.code = CodeOf(o.idPub);
    return o.code;
}

Card CardOf(Owner& o) {
    Card c;
    c.code = CodeFor(o);
    c.nick = o.self.nick;
    c.colour = o.colour != -2 ? o.colour : o.self.colour;
    c.identity = o.idPub;
    c.dh = o.dhPub;
    return c;
}

// The one rule for everything about a user's picture that could leave this
// PC, its hash in the status included: the user shares, has agreed to terms
// that name the picture, and has the switch on.
bool PictureAllowed(const Owner& o) {
    return o.sharing && o.terms >= kTermsVersion && o.picOn;
}

// Has the places `from` to `to - 1` at the user's status place of now written
// over with empty pieces, under `seq`: one errand per place (the one that
// was still waiting for a place is replaced), the highest place first.
void QueueBlanks(Owner& o, int from, int to, int64_t seq) {
    to = (std::min)(to, kPicMaxChunks);
    if (from < 0 || to <= from || o.seed.size() != 32 || o.key.size() != 32) return;
    o.errands.erase(std::remove_if(o.errands.begin(), o.errands.end(),
                                   [&](const Errand& e) { return e.kind == 4 && e.seed == o.seed && e.from >= from && e.from < to; }),
                    o.errands.end());
    for (int place = to - 1; place >= from; place--) {
        Errand e;
        e.kind = 4;
        e.seed = o.seed;
        e.key = o.key;
        e.from = place;
        e.left = kBlankWrites;
        e.time = seq;
        e.born = UnixNow();
        o.errands.push_back(e);
    }
}

// Takes the user's picture back: the status stops naming it at once (the
// caller sees to its being written) and every place that may hold a piece is
// written over with an empty one, under a number above the pieces'. A piece,
// or a status naming the picture, that is on its way at this moment is
// stopped: what has not been sent yet is not sent (the place it was meant
// for is among those written over). The bytes handed over stay in memory.
// Pieces at a place the status has left (a friend was removed) are not
// touched: nobody is given that place any more, and they expire there.
void WithdrawPicture(Shared& s, Owner& o) {
    // (The module's thread lowers the flag again when that write has returned.)
    if (o.picFlying) s.abortOp = true;
    if (!o.annHash.empty()) {
        o.annHash.clear();
        o.annSize = 0;
        o.dirty = true;
        o.dirtyAt = frn::Now();
    }
    if (o.picSeed == o.seed && o.picPlaces > 0) QueueBlanks(o, 0, o.picPlaces, ++o.picSeq);
    o.picSeed.clear();
    o.picFor.clear();
    o.picPlaces = 0;
    o.upHash.clear();
    o.upSeed.clear();
}

// ---- the games' icons, the sender's side --------------------------------------

// The one rule for everything about a user's game icons that could leave this
// PC, their hashes in the status included: the user shares. (What the user
// plays is what sharing shows accepted friends; the icon of a game with a
// title ID says nothing its name does not.)
bool IconsAllowed(const Owner& o) {
    return o.sharing;
}

IconUp* IconUpOf(Owner& o, const std::string& hash) {
    for (IconUp& u : o.iconUp)
        if (u.hash == hash) return &u;
    return nullptr;
}
const IconUp* IconUpOf(const Owner& o, const std::string& hash) {
    for (const IconUp& u : o.iconUp)
        if (u.hash == hash) return &u;
    return nullptr;
}

// Has every place of an icon's first `places` pieces at the user's status
// place of now written over with an empty piece, under `seq`: one errand per
// place (one still waiting for that place is replaced).
void QueueIconBlanks(Owner& o, const std::string& hash, int places, int64_t seq) {
    places = (std::min)(places, kIconChunks);
    if (places <= 0 || hash.size() != kPicHash || o.seed.size() != 32 || o.key.size() != 32) return;
    const std::string tag = IconTag(o.key, hash);
    o.errands.erase(std::remove_if(o.errands.begin(), o.errands.end(), [&](const Errand& e) { return e.kind == 5 && e.seed == o.seed && e.tag == tag; }),
                    o.errands.end());
    for (int place = places - 1; place >= 0; place--) {
        Errand e;
        e.kind = 5;
        e.seed = o.seed;
        e.key = o.key;
        e.tag = tag;
        e.from = place;
        e.left = kBlankWrites;
        e.time = seq;
        e.born = UnixNow();
        o.errands.push_back(e);
    }
}

// Takes the user's game icons back, all of them: the status stops naming them
// at once (the caller sees to its being written) and every place that may
// hold a piece of one is written over with an empty piece, under a number
// above the pieces'; also the places of icons no longer sent whose pieces may
// not have run out yet. A piece, or a status naming icons, that is on its way
// at this moment is stopped. What was handed over stays in memory. (Places
// the status has left are not touched, as for the picture.)
void WithdrawIcons(Shared& s, Owner& o) {
    if (o.iconFlying) s.abortOp = true;
    bool named = false;
    for (const IconUp& u : o.iconUp) {
        named = named || u.named;
        if (o.iconSeed == o.seed && u.places > 0) QueueIconBlanks(o, u.hash, u.places, ++o.iconSeq);
    }
    o.iconUp.clear();
    o.planStale = true;
    if (named) {
        o.dirty = true;
        o.dirtyAt = frn::Now();
    }
}

// The status has a new place (a friend was removed): what was written at the
// old one is of no use to anyone still a friend and runs out there. Every
// icon is to be written again here, under a new number; one the status named
// goes on being named, since friends hold it.
void IconsMoved(Owner& o) {
    if (o.iconSeed == o.seed) return;
    o.iconSeed = o.seed;
    for (IconUp& u : o.iconUp) {
        u.places = 0;
        u.seq = u.storedAt = u.touched = 0;
        for (int i = 0; i < kIconChunks; i++) u.ok[i] = false, u.at[i] = frn::Now();
    }
}

std::string LowerId(const std::string& idHex) {
    return frc::Hex(frc::Unhex(idHex));
}

// The icons to send, the most wanted first (see Owner::plan). Before anything
// was handed over in this run: those the status named when the program was
// closed, for as long as they are named (see Run).
const std::vector<IconRef>& IconPlan(Owner& o) {
    if (!o.planStale) return o.plan;
    o.planStale = false;
    o.plan.clear();
    if (IconsAllowed(o) && o.selfSet) {
        // The status as section 4 of Run writes it at its fullest: the
        // profile picture named whenever the user may show one, and a mark
        // for a message to every friend (twelve at most). The icons are
        // chosen against that, so that none is sent for a game the status
        // then has no room to list, and a message's mark never pushes a game
        // that has an icon off the list.
        Status st = o.self;
        st.icons.clear();
        st.time = (std::max)(UnixNow(), o.statusTime + 1);
        if (o.colour != -2) st.colour = o.colour;
        st.wake.assign((std::min)(o.mates.size(), kMaxWake), std::string(kWakeTag, 'w'));
        st.pic = PictureAllowed(o) ? std::string(kPicHash, 'x') : std::string();
        st.picSize = PictureAllowed(o) ? static_cast<uint32_t>(kPicMaxBytes) : 0;
        // How many games of the list that status carries beside `records` icons.
        auto fits = [&](size_t records) {
            const size_t extra = records == 0 ? 0 : ben::Encode(ben::Val::MakeDict().Set("y", std::string(records * kIconRecord, 'y'))).size() - 2;
            size_t fit = 0, over = st.games.size() + 1;
            while (fit + 1 < over) {
                const size_t mid = (fit + over) / 2;
                if (ben::Encode(BodyOf(st, mid, false)).size() + extra <= kMaxStatusBody) fit = mid;
                else over = mid;
            }
            return fit;
        };
        const std::string playing = st.state == Playing && TitleId(st.gameId) ? LowerId(st.gameId) : std::string();
        // The candidates, the most wanted first: the icon of the game being
        // played, then the others as handed over (before anything was handed
        // over in this run: those named before); each with where its game
        // stands in the list (the list's length: nowhere).
        struct Cand {
            IconRef r;
            size_t at;
        };
        std::vector<Cand> cands;
        auto add = [&](const std::string& id, const std::string& hash, size_t size, bool first) {
            if ((id == playing) != first) return;
            for (const Cand& c : cands)
                if (c.r.id == id || c.r.hash == hash) return;
            Cand c;
            c.r.id = id;
            c.r.hash = hash;
            c.r.size = static_cast<uint32_t>(size);
            c.at = 0;
            while (c.at < st.games.size() && !(TitleId(st.games[c.at].id) && LowerId(st.games[c.at].id) == id)) c.at++;
            if (first || c.at < st.games.size()) cands.push_back(std::move(c));
        };
        for (const bool first : {true, false}) {
            if (o.iconsGiven) {
                for (const IconHeld& h : o.iconsIn) add(h.id, h.hash, h.jpeg.size(), first);
            } else {
                for (const IconUp& u : o.iconUp)
                    if (u.named) add(u.id, u.hash, u.size, first);
            }
        }
        // As many as can be, kIconSend at most: the more icons, the fewer
        // games fit, and an icon whose game falls off gives its turn to the
        // next candidate whose game stays.
        for (size_t k = (std::min)(cands.size(), static_cast<size_t>(kIconSend)); k >= 1 && o.plan.empty(); k--) {
            const size_t fit = fits(k);
            std::vector<IconRef> chosen;
            for (const Cand& c : cands)
                if (chosen.size() < k && (c.r.id == playing || c.at < fit)) chosen.push_back(c.r);
            if (chosen.size() == k) o.plan = std::move(chosen);
        }
    }
    // Icons no longer sent are forgotten once nothing of them can be left on
    // the nodes; when there are too many, the one written longest ago has its
    // places written over instead.
    auto sent = [&](const IconUp& u) {
        for (const IconRef& r : o.plan)
            if (r.hash == u.hash) return true;
        return false;
    };
    const int64_t unow = UnixNow();
    o.iconUp.erase(std::remove_if(o.iconUp.begin(), o.iconUp.end(),
                                  [&](const IconUp& u) { return !sent(u) && (u.places == 0 || unow - u.touched > kIconForget); }),
                   o.iconUp.end());
    while (o.iconUp.size() > kIconUpMost) {
        auto oldest = o.iconUp.end();
        for (auto it = o.iconUp.begin(); it != o.iconUp.end(); ++it)
            if (!sent(*it) && (oldest == o.iconUp.end() || it->touched < oldest->touched)) oldest = it;
        if (oldest == o.iconUp.end()) break;
        if (o.iconSeed == o.seed) QueueIconBlanks(o, oldest->hash, oldest->places, ++o.iconSeq);
        o.iconUp.erase(oldest);
    }
    return o.plan;
}

// What the status says of the user's icons: those to send whose pieces were
// all stored, in their order. None for a user who does not share.
std::vector<IconRef> IconsNamed(Owner& o) {
    std::vector<IconRef> out;
    if (!IconsAllowed(o) || o.iconSeed != o.seed) return out;
    for (const IconRef& r : IconPlan(o)) {
        const IconUp* u = IconUpOf(o, r.hash);
        if (u && u->named) out.push_back(r);
    }
    return out;
}

Mate* MateOf(Owner& o, const std::string& identity) {
    for (Mate& m : o.mates)
        if (m.identity == identity) return &m;
    return nullptr;
}
Mate* MateByCode(Owner& o, const std::string& code) {
    for (Mate& m : o.mates)
        if (m.f.code == code) return &m;
    return nullptr;
}

// A new status key and place: everyone still a friend is given them in our
// note; the old place is told "moved" once and then left alone. Whoever is
// not a friend any more has neither.
void Rotate(Owner& o) {
    // (The old place gets "moved", not a goodbye with the last status in it.)
    o.live = false;
    Errand e;
    e.kind = 3;
    e.seed = o.seed;
    e.key = o.key;
    o.errands.push_back(e);
    NewGen(o);
    IconsMoved(o);
    o.planStale = true; // (a friend fewer: one mark fewer to leave room for)
    for (Mate& m : o.mates) m.noteDirty = true;
    o.dirty = true;
    o.dirtyAt = 0;
}

void MakeFriend(Shared& s, Owner& o, const Card& who) {
    Mate* m = MateOf(o, who.identity);
    if (!m) {
        o.mates.emplace_back();
        m = &o.mates.back();
    }
    *m = Mate();
    m->identity = who.identity;
    m->dh = who.dh;
    m->f.code = who.code;
    m->f.st.nick = who.nick;
    m->f.st.colour = who.colour;
    m->f.st.state = SignedOff;
    m->f.since = UnixNow();
    m->shared = SharedSecret(o.dhSecret, who.dh);
    // (By code: a code is made from its identity, so one names the other.)
    o.received.erase(std::remove_if(o.received.begin(), o.received.end(), [&](const Request& r) { return r.who.code == who.code; }),
                     o.received.end());
    o.sent.erase(std::remove_if(o.sent.begin(), o.sent.end(), [&](const Asking& a) { return a.r.who.code == who.code; }), o.sent.end());
    // Our status is written at once: they may be looking.
    o.dirty = true;
    o.dirtyAt = 0;
    o.planStale = true; // (a friend more: one more mark to leave room for)
    s.version++;
}

// ---- friends.dat ------------------------------------------------------------

// Plain C files (the C++ streams would add a fifth to the size of the
// program); the path is UTF-8, which Windows' C library only takes as UTF-16.
#ifdef _WIN32
std::wstring Wide(const std::string& u8) {
    std::wstring out;
    for (size_t i = 0; i < u8.size();) {
        unsigned char c = static_cast<unsigned char>(u8[i]);
        uint32_t cp = c;
        size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (n > 1) cp = c & (0xFF >> (n + 1));
        for (size_t k = 1; k < n && i + k < u8.size(); k++) cp = (cp << 6) | (static_cast<unsigned char>(u8[i + k]) & 0x3F);
        i += n;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out += static_cast<wchar_t>(0xD800 + (cp >> 10));
            out += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
        } else {
            out += static_cast<wchar_t>(cp);
        }
    }
    return out;
}
FILE* OpenFile(const std::string& path, bool write) {
    FILE* f = nullptr;
    return _wfopen_s(&f, Wide(path).c_str(), write ? L"wb" : L"rb") == 0 ? f : nullptr;
}
bool MoveOver(const std::string& from, const std::string& to) {
    if (_wrename(Wide(from).c_str(), Wide(to).c_str()) == 0) return true;
    _wremove(Wide(to).c_str()); // rename does not replace a file there
    return _wrename(Wide(from).c_str(), Wide(to).c_str()) == 0;
}
const char kSlash = '\\';
void MakeDir(const std::string& path) {
    _wmkdir(Wide(path).c_str());
}
void RemoveFile(const std::string& path) {
    _wremove(Wide(path).c_str());
}
// The names of the files in a folder, `most` at most; those not in plain ASCII are left out.
void ListDir(const std::string& dir, size_t most, std::vector<std::string>& names) {
    _wfinddata64_t fd;
    const intptr_t h = _wfindfirst64(Wide(dir + "\\*").c_str(), &fd);
    if (h == -1) return;
    do {
        std::string name;
        bool plain = !(fd.attrib & _A_SUBDIR);
        for (const wchar_t* p = fd.name; *p && plain; p++) {
            plain = *p < 128;
            name += static_cast<char>(*p);
        }
        if (plain && names.size() < most) names.push_back(name);
    } while (names.size() < most && _wfindnext64(h, &fd) == 0);
    _findclose(h);
}
#else
FILE* OpenFile(const std::string& path, bool write) {
    return fopen(path.c_str(), write ? "wb" : "rb");
}
bool MoveOver(const std::string& from, const std::string& to) {
    return rename(from.c_str(), to.c_str()) == 0;
}
const char kSlash = '/';
void MakeDir(const std::string& path) {
    mkdir(path.c_str(), 0700);
}
void RemoveFile(const std::string& path) {
    remove(path.c_str());
}
void ListDir(const std::string& dir, size_t most, std::vector<std::string>& names) {
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (names.size() < most)
        if (const dirent* e = readdir(d)) names.push_back(e->d_name);
        else break;
    closedir(d);
}
#endif

std::string StorePath(const Shared& s) {
    return s.dir + kSlash + "friends.dat";
}

// ---- friends' pictures on disk ----------------------------------------------
//
// One file per picture held, <data>/friendpics/<its hash in hex>.jpg, so that
// friends are shown with their pictures from the start, before anything is
// read from the network. Only the module's thread reads, writes or removes
// them; the pages get the bytes from memory (PictureOf).

// How many pictures and icons are held at most, whatever their size (at an
// icon's usual two or three thousand bytes that many are less than the
// folder's size in bytes allows: see SettlePictures), one file each; twice as
// many names of the folder are looked at, for the files there that are none.
constexpr size_t kPicFilesMost = 4096;
// What a profile picture's fetch and an icon's have in common: see Fetch.
Fetch* FetchOf(Mate& m, bool icon, const std::string& hash) {
    for (Fetch& g : m.gets)
        if (g.icon == icon && g.hash == hash) return &g;
    return nullptr;
}
// Where a friend's icon stands in what the pages asked for (0: the most
// wanted); kWantMost when nobody asked for it.
size_t WantRank(const Owner& o, const std::string& code, const std::string& hash) {
    for (size_t i = 0; i < o.want.size(); i++)
        if (o.want[i].second == hash && o.want[i].first == code) return i;
    return kWantMost;
}

std::string PicDir(const Shared& s) {
    return s.dir + kSlash + "friendpics";
}
std::string PicFile(const Shared& s, const std::string& hash) {
    return PicDir(s) + kSlash + frc::Hex(hash) + ".jpg";
}

// Reads the pictures kept in the folder. A file with one of the module's
// names that is not a picture with the hash its name gives (cut short, written
// over, too long, left half-written) is removed; other files are left alone.
void LoadPictures(const Shared& s, std::map<std::string, std::string>& out) {
    if (s.dir.empty()) return;
    std::vector<std::string> names;
    ListDir(PicDir(s), 2 * kPicFilesMost, names);
    for (const std::string& name : names) {
        const size_t hex = 2 * kPicHash;
        const bool whole = name.size() == hex + 4, part = name.size() == hex + 8 && name.compare(hex + 4, 4, ".tmp") == 0;
        if ((!whole && !part) || name.compare(hex, 4, ".jpg") != 0) continue;
        bool ours = true;
        for (size_t i = 0; i < hex; i++) ours = ours && ((name[i] >= '0' && name[i] <= '9') || (name[i] >= 'a' && name[i] <= 'f'));
        if (!ours) continue;
        const std::string path = PicDir(s) + kSlash + name, hash = frc::Unhex(name.substr(0, hex));
        std::string bytes;
        bool ok = false;
        if (FILE* f = whole ? OpenFile(path, false) : nullptr) {
            // (One byte more than the longest picture: a longer file is not read to its end.)
            char buf[kPicMaxBytes + 1];
            const size_t n = fread(buf, 1, sizeof buf, f);
            fclose(f);
            bytes.assign(buf, n);
            ok = n <= kPicMaxBytes && frc::SameBytes(PictureHash(bytes), hash) && PictureCheck(bytes);
        }
        if (ok) out[hash] = bytes;
        else RemoveFile(path);
    }
}

// Written whole beside its place, then moved there.
void StorePicture(const Shared& s, const std::string& hash, const std::string& bytes) {
    if (s.dir.empty()) return;
    MakeDir(PicDir(s));
    const std::string path = PicFile(s, hash), tmp = path + ".tmp";
    FILE* f = OpenFile(tmp, true);
    if (!f) return;
    bool ok = fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = fclose(f) == 0 && ok;
    if (!ok || !MoveOver(tmp, path)) RemoveFile(tmp);
}

// Brings what each friend is shown with, and what is being fetched from
// them, in line with what their status says and with the pictures held.
// Called with the lock, by the module's thread only, once the folder has
// been read.
// The profile picture:
//   - The status names no picture: the disc, at once.
//   - It names one that is held: that one.
//   - It names another: the one shown before stays until the new one has
//     arrived whole; its fetching is begun here (the pieces are read in
//     section 6 of Run), for a user who shares.
//   - It names one that arrived and was refused: the disc.
// The icons of the games their status lists:
//   - One that is held (whoever it came from: the same bytes are the same
//     icon) is there for the pages, and kept.
//   - One that is not is fetched only if a page asked for that friend's
//     (WantPictures), for a user who shares, and it was not refused before
//     nor dropped for the folder's size.
// Every picture no friend is shown with and no friend's status lists any
// more is dropped from memory and named in `gone` (the caller removes its
// file): a removed friend's, one that was replaced or taken back, the icon of
// a game that left a status. (An icon stays Tuning::iconKeepSeconds after
// the last status listed it; a picture a friend was shown with does not.)
// And when what is held is more than Tuning::pictureCacheBytes, or more
// pictures than Tuning::pictureCacheFiles, icons are dropped until it is
// not: first those no status lists, then those no page asked for, the one
// that came first first; then those asked for, the least wanted first. A profile picture a friend is shown with is never
// dropped for that. True when something the pages show, or friends.dat
// keeps, has changed.
bool SettlePictures(Shared& s, std::vector<std::string>& gone) {
    bool changed = false;
    std::set<std::string> used, faces, busy, listed;
    // (An icon another friend is delivering piece after piece is not begun a second time.)
    for (auto& kv : s.owners)
        for (const Mate& m : kv.second.mates)
            for (const Fetch& g : m.gets)
                if (g.icon && g.begun && g.delay <= 0) busy.insert(g.hash);
    for (auto& kv : s.owners) {
        const Owner& o = kv.second;
        for (Mate& m : kv.second.mates) {
            const Status& st = m.f.st;
            // (Only ever a hash of the right length for a picture a reader accepts: at most kPicMaxChunks pieces.)
            const bool names = m.f.known && st.pic.size() == kPicHash && st.picSize >= 1 && st.picSize <= kPicMaxBytes;
            std::string shown = m.shown;
            if (!shown.empty() && !s.pics.count(shown)) shown.clear();
            bool fetch = false;
            if (!names || st.pic == m.picBad) shown.clear();
            else if (st.pic == s.arriving) used.insert(st.pic), faces.insert(st.pic); // (kept; shown from the next pass on)
            else if (s.pics.count(st.pic)) shown = st.pic;
            else fetch = o.sharing;
            // What is to be fetched from this friend from now on: a fetch
            // under way for the same picture goes on, any other is given up.
            std::vector<Fetch> gets;
            auto carry = [&](bool icon, const std::string& hash, uint32_t size) {
                for (const Fetch& g : gets)
                    if (g.icon == icon && g.hash == hash) return;
                Fetch* have = FetchOf(m, icon, hash);
                if (have && have->size == size) {
                    gets.push_back(std::move(*have));
                    have->hash.clear();
                    return;
                }
                if (icon && busy.count(hash)) return;
                Fetch g;
                g.icon = icon;
                g.hash = hash;
                g.size = size;
                g.parts.assign(static_cast<size_t>(PicChunks(size)), std::string());
                // (A profile picture is due at once; an icon after what was waiting already.)
                g.at = icon ? frn::Now() : 0;
                gets.push_back(std::move(g));
            };
            if (fetch) carry(false, st.pic, st.picSize);
            size_t looked = 0;
            for (const IconRef& r : st.icons) {
                // (As a status that was read has them; a made-up friend of a test run may have anything.)
                if (!m.f.known || ++looked > static_cast<size_t>(kIconMaxAnnounce) || r.hash.size() != kPicHash || r.size < kPicMinBytes || r.size > kIconMaxBytes)
                    continue;
                const auto have = s.pics.find(r.hash);
                if (have != s.pics.end()) {
                    // Held: this record's icon only when it is as long as the
                    // record says (so kIconMaxBytes at most). A picture of
                    // that name and another length (a profile picture, which
                    // may be longer and is fetched unasked) is no icon, and
                    // nothing with that name and this length can arrive.
                    if (have->second.size() == r.size) used.insert(r.hash), listed.insert(r.hash);
                    continue;
                }
                if (!o.sharing || WantRank(o, m.f.code, r.hash) >= kWantMost || s.capDropped.count(r.hash)) continue;
                if (std::find(m.iconBad.begin(), m.iconBad.end(), r.hash) != m.iconBad.end()) continue;
                carry(true, r.hash, r.size);
            }
            m.gets.swap(gets);
            const std::string hex = shown.empty() ? std::string() : frc::Hex(shown);
            if (shown != m.shown || hex != m.f.pic) changed = true;
            m.shown = shown;
            m.f.pic = hex;
            if (!shown.empty()) used.insert(shown), faces.insert(shown);
        }
    }
    // When each icon was last listed. (Never a picture some friend is shown
    // with: that one goes the moment it is neither shown nor listed.)
    const double nowAt = frn::Now(), keep = s.tune.iconKeepSeconds;
    for (const std::string& h : listed) {
        if (faces.count(h)) s.picListed.erase(h);
        else s.picListed[h] = nowAt;
    }
    size_t total = 0;
    std::set<std::string> idle; // icons no status lists, kept for a while yet
    for (auto it = s.pics.begin(); it != s.pics.end();) {
        if (used.count(it->first)) {
            total += it->second.size();
            ++it;
            continue;
        }
        // An icon no status lists any more stays for a while: senders leave
        // one out for a moment in ordinary use (a list handed over in parts
        // after a start, a game that leaves the list and comes back), and it
        // would be fetched whole again.
        const auto seen = s.picListed.find(it->first);
        if (seen != s.picListed.end() && nowAt - seen->second < keep) {
            total += it->second.size();
            idle.insert(it->first);
            ++it;
            continue;
        }
        gone.push_back(it->first);
        s.picAge.erase(it->first);
        s.picListed.erase(it->first);
        it = s.pics.erase(it);
    }
    // (Room was made: what was dropped for the size may be fetched again.)
    if (!gone.empty()) s.capDropped.clear();
    const size_t most = (std::min)(s.tune.pictureCacheFiles, kPicFilesMost);
    if (total > s.tune.pictureCacheBytes || s.pics.size() > most) {
        // The icons held, in the order they would go: those no status lists
        // any more (the one listed longest ago first), then those not asked
        // for by any page (by when they came), then those asked for (the
        // least wanted first).
        struct Held {
            int wanted; // 0: listed by no status; 1: asked for by no page; 2: asked for
            double order;
            std::string hash;
        };
        std::vector<Held> held;
        for (const auto& kv : s.pics) {
            if (faces.count(kv.first)) continue;
            size_t rank = kWantMost;
            for (const auto& ov : s.owners)
                for (size_t i = 0; i < ov.second.want.size() && i < rank; i++)
                    if (ov.second.want[i].second == kv.first) rank = i;
            const auto age = s.picAge.find(kv.first);
            if (idle.count(kv.first)) held.push_back({0, s.picListed[kv.first], kv.first});
            else if (rank < kWantMost) held.push_back({2, static_cast<double>(kWantMost - rank), kv.first});
            else held.push_back({1, age == s.picAge.end() ? 0.0 : static_cast<double>(age->second), kv.first});
        }
        std::sort(held.begin(), held.end(), [](const Held& a, const Held& b) { return a.wanted != b.wanted ? a.wanted < b.wanted : a.order < b.order; });
        if (s.capDropped.size() > 4 * kPicFilesMost) s.capDropped.clear();
        for (const Held& h : held) {
            if (total <= s.tune.pictureCacheBytes && s.pics.size() <= most) break;
            auto it = s.pics.find(h.hash);
            total -= it->second.size();
            gone.push_back(h.hash);
            s.capDropped.insert(h.hash);
            s.picAge.erase(h.hash);
            s.picListed.erase(h.hash);
            s.pics.erase(it);
        }
    }
    return changed || !gone.empty();
}

ben::Val CardVal(const Card& c) {
    ben::Val e = ben::Val::MakeDict();
    e.Set("c", c.code).Set("n", c.nick).Set("o", c.colour).Set("i", c.identity).Set("x", c.dh);
    return e;
}
Card CardFrom(const ben::Val& e) {
    Card c;
    c.code = e.Str_("c");
    c.nick = Clip(e.Str_("n"), kMaxName);
    c.colour = ColourOf(e.Int_("o", -1));
    c.identity = e.Str_("i");
    c.dh = e.Str_("x");
    return c;
}
bool CardOk(const Card& c) {
    return ValidCode(c.code) && c.identity.size() == 32 && c.dh.size() == 32;
}

void Save(Shared& s) {
    if (s.offline || s.dir.empty()) return;
    ben::Val users = ben::Val::MakeDict();
    for (const auto& kv : s.owners) {
        const Owner& o = kv.second;
        ben::Val u = ben::Val::MakeDict();
        u.Set("on", o.sharing ? 1 : 0).Set("id", o.idSeed).Set("col", o.colour).Set("code", o.code);
        u.Set("cv", o.cardValue).Set("cs", o.cardSeq).Set("co", o.cardOpen ? 1 : 0);
        u.Set("g", o.gen).Set("gk", o.key).Set("gs", o.seed);
        // (Two keys a version of before does not know and passes over.)
        u.Set("tv", o.terms).Set("px", o.picOn ? 1 : 0);
        // The picture: what the status names, the pieces' number, and where
        // pieces may lie. Never the picture itself.
        if (!o.annHash.empty()) u.Set("ph", o.annHash).Set("pz", static_cast<int64_t>(o.annSize));
        if (o.picSeq > 0) u.Set("pq", o.picSeq);
        if (!o.picSeed.empty()) u.Set("pd", o.picSeed).Set("pu", o.picFor).Set("pn", o.picPlaces);
        // The games' icons: which pieces may lie where, under which number,
        // and which of them the status names. Never an icon itself. (Three
        // more keys a version of before passes over.)
        if (o.iconSeq > 0) u.Set("iq", o.iconSeq);
        if (!o.iconUp.empty()) {
            ben::Val ic = ben::Val::MakeList();
            for (const IconUp& x : o.iconUp)
                ic.list.push_back(ben::Val::MakeDict()
                                      .Set("k", frc::Unhex(x.id))
                                      .Set("h", x.hash)
                                      .Set("z", static_cast<int64_t>(x.size))
                                      .Set("n", x.places)
                                      .Set("q", x.seq)
                                      .Set("a", x.storedAt)
                                      .Set("w", x.touched)
                                      .Set("m", x.named ? 1 : 0));
            u.Set("is", o.iconSeed).Set("ic", std::move(ic));
        }
        ben::Val f = ben::Val::MakeList();
        for (const Mate& m : o.mates) {
            Card c;
            c.code = m.f.code;
            c.nick = m.f.st.nick;
            c.colour = m.f.st.colour;
            c.identity = m.identity;
            c.dh = m.dh;
            ben::Val e = CardVal(c);
            e.Set("k", m.key).Set("p", m.place).Set("g", m.gen).Set("s", m.f.seen).Set("a", m.f.since);
            if (m.f.known) e.Set("b", EncodeBody(m.f.st, 4096));
            // (A key a version of before does not know and passes over.)
            if (!m.shown.empty()) e.Set("ph", m.shown);
            if (m.noteDirty) e.Set("w", 1);
            f.list.push_back(std::move(e));
        }
        u.Set("f", std::move(f));
        ben::Val r = ben::Val::MakeList();
        for (const Request& q : o.received) r.list.push_back(CardVal(q.who).Set("t", q.time).Set("a", q.at));
        u.Set("r", std::move(r));
        ben::Val q = ben::Val::MakeList();
        for (const Asking& a : o.sent) q.list.push_back(CardVal(a.r.who).Set("t", a.r.time).Set("a", a.r.at));
        u.Set("q", std::move(q));
        ben::Val d = ben::Val::MakeList();
        for (const auto& x : o.declined) d.list.push_back(ben::Val::MakeDict().Set("i", x.first).Set("t", x.second));
        u.Set("d", std::move(d));
        ben::Val e = ben::Val::MakeList();
        for (const Errand& x : o.errands) {
            e.list.push_back(CardVal(x.to).Set("k", x.kind).Set("sd", x.seed).Set("ky", x.key).Set("l", x.left).Set("t", x.time));
            // ("qa": a key a version of before does not know and passes over.)
            if (x.kind >= 4) e.list.back().Set("fr", x.from).Set("qa", x.born);
            if (x.kind == 5) e.list.back().Set("tg", x.tag);
        }
        u.Set("e", std::move(e));
        users.Set(kv.first, std::move(u));
    }
    ben::Val root = ben::Val::MakeDict();
    root.Set("v", 2).Set("users", std::move(users));
    // (The identity keys are in this file: written whole, beside it, then moved over it.)
    const std::string path = StorePath(s), tmp = path + ".tmp", text = ben::Encode(root);
    FILE* f = OpenFile(tmp, true);
    if (!f) return;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fclose(f) == 0 && ok;
    if (ok) MoveOver(tmp, path);
}

void Load(Shared& s) {
    FILE* f = OpenFile(StorePath(s), false);
    if (!f) return;
    std::string text;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
    fclose(f);
    ben::Val root;
    if (!ben::Decode(text, root)) return;
    const ben::Val* users = root.Get("users");
    if (!users || users->type != ben::Val::Dict) return;
    // Version 1 (round 1's trial) is read for the identity and the sharing
    // choice only; its friends were one-way and are not carried over.
    const bool v1 = root.Int_("v") != 2;
    for (const auto& kv : users->dict) {
        const ben::Val& u = kv.second;
        if (u.type != ben::Val::Dict) continue;
        Owner o;
        o.sharing = u.Int_("on") != 0;
        o.colour = static_cast<int>(u.Int_("col", -2));
        // A file of before these were kept has neither: the terms of then, the switch off.
        o.terms = static_cast<int>((std::min)(int64_t{INT_MAX}, (std::max)(int64_t{1}, u.Int_("tv", 1))));
        o.picOn = u.Int_("px") != 0;
        o.idSeed = u.Str_("id");
        if (o.idSeed.size() != 32) o.idSeed.clear();
        if (!v1) {
            o.code = u.Str_("code");
            if (!ValidCode(o.code)) o.code.clear();
            o.cardValue = u.Str_("cv");
            o.cardSeq = u.Int_("cs");
            o.cardOpen = u.Int_("co") != 0;
            o.gen = u.Int_("g");
            o.key = u.Str_("gk");
            o.seed = u.Str_("gs");
            // The picture's keys, each only as the module writes it.
            const int64_t pz = u.Int_("pz"), pn = u.Int_("pn");
            if (u.Str_("ph").size() == kPicHash && pz >= 1 && pz <= static_cast<int64_t>(kPicMaxBytes)) {
                o.annHash = u.Str_("ph");
                o.annSize = static_cast<uint32_t>(pz);
            }
            // (Far below the largest number: one is added to it at times.)
            o.picSeq = (std::min)(INT64_C(1) << 60, (std::max)(int64_t{0}, u.Int_("pq")));
            if (u.Str_("pd").size() == 32 && u.Str_("pu").size() == kPicHash && pn >= 0 && pn <= kPicMaxChunks) {
                o.picSeed = u.Str_("pd");
                o.picFor = u.Str_("pu");
                o.picPlaces = static_cast<int>(pn);
            }
            // The icons' keys, each entry only as the module writes it, and
            // only for the status' place of now.
            const int64_t far = INT64_C(1) << 60;
            o.iconSeq = (std::min)(far, (std::max)(int64_t{0}, u.Int_("iq")));
            const ben::Val* ic = u.Get("ic");
            if (ic && ic->type == ben::Val::List && u.Str_("is").size() == 32 && u.Str_("is") == o.seed) {
                o.iconSeed = o.seed;
                const int64_t unow = UnixNow();
                const double now = frn::Now(), every = (std::max)(1.0, s.tune.iconSeconds);
                for (const ben::Val& e : ic->list) {
                    if (o.iconUp.size() >= kIconUpMost) break;
                    const int64_t z = e.Int_("z"), n = e.Int_("n"), q = e.Int_("q"), a = e.Int_("a"), w = e.Int_("w");
                    if (e.type != ben::Val::Dict || e.Str_("k").size() != 8 || e.Str_("h").size() != kPicHash || IconUpOf(o, e.Str_("h"))) continue;
                    if (z < static_cast<int64_t>(kPicMinBytes) || z > static_cast<int64_t>(kIconSendBytes) || n < 0 || n > kIconChunks || q < 0 || q > far ||
                        a < 0 || w < 0)
                        continue;
                    IconUp x;
                    x.id = frc::Hex(e.Str_("k"));
                    x.hash = e.Str_("h");
                    x.size = static_cast<uint32_t>(z);
                    x.places = static_cast<int>(n);
                    x.seq = q;
                    x.storedAt = (std::min)(a, unow);
                    x.touched = (std::min)(w, unow);
                    x.named = e.Int_("m") != 0;
                    // Stored whole not long ago: each piece is written again
                    // when its time comes. Otherwise at once (when the bytes
                    // are handed over).
                    const bool whole = x.storedAt > 0 && x.seq > 0 && static_cast<double>(unow - x.storedAt) < every;
                    for (int i = 0; i < kIconChunks; i++) {
                        x.ok[i] = whole;
                        x.at[i] = whole ? now + every - static_cast<double>(unow - x.storedAt) : now;
                    }
                    o.iconSeq = (std::max)(o.iconSeq, x.seq);
                    o.iconUp.push_back(std::move(x));
                }
            }
        }
        Complete(o);
        if (o.idSeed != u.Str_("id")) o.code.clear();
        auto list = [&](const char* key) -> const std::vector<ben::Val>* {
            const ben::Val* l = v1 ? nullptr : u.Get(key);
            return l && l->type == ben::Val::List ? &l->list : nullptr;
        };
        if (auto l = list("f"))
            for (const auto& e : *l) {
                Card c = CardFrom(e);
                if (!CardOk(c)) continue;
                Mate m;
                m.identity = c.identity;
                m.dh = c.dh;
                m.f.code = c.code;
                m.key = e.Str_("k");
                m.place = e.Str_("p");
                m.gen = e.Int_("g", -1);
                if (m.key.size() != 32 || m.place.size() != 32) m.key.clear(), m.place.clear(), m.gen = -1;
                m.f.seen = e.Int_("s");
                m.f.since = e.Int_("a");
                m.f.known = e.Has("b", ben::Val::Str) && DecodeBody(e.Str_("b"), m.f.st);
                if (!m.f.known) {
                    m.f.st.nick = c.nick;
                    m.f.st.colour = c.colour;
                    m.f.st.state = SignedOff;
                }
                m.noteDirty = e.Int_("w") != 0;
                // (Shown only once the module's thread has found its bytes in the folder.)
                if (e.Str_("ph").size() == kPicHash) m.shown = e.Str_("ph");
                m.shared = SharedSecret(o.dhSecret, m.dh);
                if (!m.shared.empty()) o.mates.push_back(std::move(m));
            }
        if (auto l = list("r"))
            for (const auto& e : *l) {
                Request q;
                q.who = CardFrom(e);
                q.time = e.Int_("t");
                q.at = e.Int_("a");
                if (CardOk(q.who)) o.received.push_back(q);
            }
        if (auto l = list("q"))
            for (const auto& e : *l) {
                Asking a;
                a.r.who = CardFrom(e);
                a.r.time = e.Int_("t");
                a.r.at = e.Int_("a");
                if (CardOk(a.r.who)) o.sent.push_back(a);
            }
        if (auto l = list("d"))
            for (const auto& e : *l) o.declined.emplace_back(e.Str_("i"), e.Int_("t"));
        if (auto l = list("e"))
            for (const auto& e : *l) {
                Errand x;
                x.to = CardFrom(e);
                x.kind = static_cast<int>(e.Int_("k"));
                x.seed = e.Str_("sd");
                x.key = e.Str_("ky");
                const int64_t left = e.Int_("l", 1), from = e.Int_("fr");
                x.time = e.Int_("t");
                if (x.kind < 1 || x.kind > 5 || left < 1 || left > 1000) continue;
                x.left = static_cast<int>(left);
                if (x.kind >= 4) {
                    // An empty piece asked for so long ago that nothing can be
                    // left to write over is dropped. (A file of before this was
                    // kept, or a clock that went back: asked for now.)
                    const int64_t unow = UnixNow(), born = e.Int_("qa", unow);
                    x.born = born < 0 || born > unow ? unow : born;
                    if (unow - x.born > kBlankForget) continue;
                }
                if (x.kind == 5) {
                    // (One piece of an icon's six, a write or a few, one errand per place, and not without end.)
                    x.tag = e.Str_("tg");
                    if (x.seed.size() != 32 || x.key.size() != 32 || x.tag.size() != kIconTag || from < 0 || from >= kIconChunks || left > kBlankWrites) continue;
                    x.from = static_cast<int>(from);
                    bool twice = false;
                    size_t have = 0;
                    for (const Errand& y : o.errands) {
                        have += y.kind == 5 ? 1 : 0;
                        twice = twice || (y.kind == 5 && y.seed == x.seed && y.tag == x.tag && y.from == x.from);
                    }
                    if (twice || have >= kIconBlanksMost) continue;
                }
                if (x.kind == 4) {
                    // (One place of the eight, a write or a few, and one errand per place.)
                    if (x.seed.size() != 32 || x.key.size() != 32 || from < 0 || from >= kPicMaxChunks || left > kBlankWrites) continue;
                    x.from = static_cast<int>(from);
                    bool twice = false;
                    for (const Errand& y : o.errands) twice = twice || (y.kind == 4 && y.seed == x.seed && y.from == x.from);
                    if (twice) continue;
                }
                o.errands.push_back(x);
            }
        // A file that names a picture for a user who may not show one (never
        // written so by the module): taken back like any other.
        if (!PictureAllowed(o)) WithdrawPicture(s, o);
        // And so for icons in the file of a user who does not share.
        if (!IconsAllowed(o)) WithdrawIcons(s, o);
        s.owners[kv.first] = std::move(o);
    }
}

// ---- the network thread ---------------------------------------------------------

// How often the answer to a request still waiting is looked for: often at
// first (the other person may be at the PC right now), then less.
double AnswerGap(const Tuning& t, double age) {
    return age < 15 * t.answerSeconds ? t.answerSeconds : age < 60 * t.answerSeconds ? 5 * t.answerSeconds : 15 * t.answerSeconds;
}

void Run(std::shared_ptr<Shared> sp) {
    Shared& s = *sp;
    std::unique_ptr<Net> net;
    if (s.memory) net.reset(new MemNet(&s.abortOp));
    else net.reset(new DhtNet(&s.abortOp));
    std::map<std::string, Keys> keyCache;          // deriving a code's keys takes a fifth of a second
    std::map<std::string, std::string> codeCache;  // and so does an identity's code
    std::map<std::string, int64_t> lastSeq;        // per place: the highest number we wrote
    auto keysOf = [&](const std::string& code) -> Keys {
        auto it = keyCache.find(code);
        if (it == keyCache.end()) it = keyCache.emplace(code, DeriveKeys(code)).first;
        return it->second;
    };
    auto codeOf = [&](const std::string& identity) -> std::string {
        auto it = codeCache.find(identity);
        if (it == codeCache.end()) it = codeCache.emplace(identity, CodeOf(identity)).first;
        return it->second;
    };
    auto get = [&](const std::string& pub, const std::string& salt, int64_t known, double secs) {
        s.traffic.gets++;
        return net->Get(pub, salt, known, secs);
    };
    // Writes one item, going above whatever number a node holds (written by
    // someone else who has the place's key, or by a clock that ran ahead).
    // Called without the lock. `seq` < 0: the clock.
    auto put = [&](const std::string& what, const std::string& seed, const std::string& salt, const std::string& value, int64_t seq,
                   double maxSeconds, bool refresh = false) {
        const std::string pub = frc::Ed25519Public(seed);
        const std::string where = pub + salt;
        if (seq < 0) seq = (std::max)(lastSeq[where] + 1, UnixNow());
        s.traffic.puts++;
        dht::PutResult r = net->Put(pub, salt, value, seq, frc::Ed25519Sign(seed, pub, dht::SignBuffer(salt, seq, value)), maxSeconds, refresh);
        int queried = r.queried;
        double seconds = r.seconds;
        if (r.conflicts > 0 && r.stored == 0 && !s.abortOp.load()) {
            dht::GetResult g = get(pub, salt, -1, maxSeconds);
            seq = (std::max)(g.maxSeq, seq) + 1;
            s.traffic.puts++;
            r = net->Put(pub, salt, value, seq, frc::Ed25519Sign(seed, pub, dht::SignBuffer(salt, seq, value)), maxSeconds, false);
            queried += g.queried + r.queried;
            seconds += g.seconds + r.seconds;
        }
        lastSeq[where] = (std::max)(lastSeq[where], seq);
        Log(s, "put " + what + " seq=" + std::to_string(seq) + " stored=" + std::to_string(r.stored) + "/" + std::to_string(r.sent) +
                   " conflicts=" + std::to_string(r.conflicts) + " lookup_queries=" + std::to_string(queried) +
                   " seconds=" + std::to_string(seconds) + (refresh ? " refresh" : "") + (r.errors.empty() ? "" : " errors=" + r.errors) +
                   (r.reached ? "" : " unreachable"));
        return r.stored > 0;
    };
    // Leaves a request (or its withdrawal) in someone's inbox: in a place of
    // today's four that is free or already ours, else in the one that comes
    // from our identity (over whatever lies there).
    auto deliver = [&](const Card& to, const std::string& idSeed, const Envelope& e, int64_t& dayOut, int& slotOut, int prefer) {
        const Keys k = keysOf(to.code);
        const int64_t day = DayOf(UnixNow());
        int first = prefer >= 0 ? prefer : static_cast<int>(static_cast<unsigned char>(frc::Sha256(e.from.identity + to.code + std::to_string(day))[0]) % kInboxSlots);
        int slot = first;
        int64_t above = -1;
        for (int probe = 0; probe < (prefer >= 0 ? 1 : kInboxSlots); probe++) {
            const int at = (first + probe) % kInboxSlots;
            dht::GetResult g = get(k.pub, InboxSalt(day, at), -1, 15);
            // Something written in the last day by someone else: taken.
            bool taken = false;
            for (const auto& it : g.items) taken = taken || it.seq > UnixNow() - kDay;
            if (!taken || probe == kInboxSlots - 1) {
                slot = taken ? first : at;
                if (!taken) above = g.maxSeq;
                break;
            }
            if (s.abortOp.load()) break;
        }
        const std::string value = SealRequest(to, idSeed, e, frc::RandomBytes(32));
        dayOut = day;
        slotOut = slot;
        if (value.empty()) return false;
        int64_t seq = (std::max)(UnixNow(), above + 1);
        return put(std::string(e.kind == 1 ? "request" : "withdrawal") + " to=" + to.code + " place=" + std::to_string(slot), k.seed,
                   InboxSalt(day, slot), value, seq, 20);
    };

    // The friends' pictures kept from before, read here and not by the menu's thread.
    std::map<std::string, std::string> kept;
    LoadPictures(s, kept);
    int sincePic = 0; // operations since a piece of a picture was last written or read (see 6 below)
    const double startedAt = frn::Now();
    // An empty piece waits while its user's status is about to be written:
    // the status that stops naming the picture goes out first.
    auto blankWaits = [](const Owner& o, const Errand& e) {
        return e.seed == o.seed && o.sharing && o.selfSet && !o.mates.empty() && o.dirty;
    };
    std::unique_lock<std::mutex> lk(s.m);
    for (auto& kv : kept) {
        s.picAge[kv.first] = ++s.picSerial;
        s.pics.emplace(kv.first, std::move(kv.second));
    }
    for (;;) {
        // ---- 0. Friends' pictures: what each is shown with follows their
        // status and the pictures held (whatever happened since the last
        // pass: a status read, a picture arrived, a friend removed); those
        // nobody is shown with any more are removed, their files as well.
        {
            std::vector<std::string> gone;
            if (SettlePictures(s, gone)) {
                Save(s);
                s.version++;
            }
            if (!gone.empty()) {
                lk.unlock();
                for (const std::string& h : gone) RemoveFile(PicFile(s, h));
                lk.lock();
            }
        }
        net->SetRate(s.tune.queriesPerSecond);
        net->Count(s.traffic);
        const double now = frn::Now();
        const int64_t unow = UnixNow();
        const bool quitting = s.quit.load();
        const Tuning tune = s.tune;

        // A picture the status names since the run before (it was the user's
        // then) whose bytes nothing has handed over in this one: its pieces
        // are not being kept alive, so after a while it is taken back like
        // any other, and shown again when it is handed over.
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            if (quitting || o.annHash.empty() || !o.pic.empty() || now - startedAt < tune.pictureWaitSeconds) continue;
            Log(s, "picture named and not handed over: taken back");
            WithdrawPicture(s, o);
            Save(s);
        }
        // And so for the icons the status names since the run before: with
        // nothing handed over, their pieces are not kept alive, and the
        // status stops naming them (with its next writing). They are named
        // again, once written again, when they are handed over.
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            if (quitting || o.iconsGiven || o.iconUp.empty() || now - startedAt < tune.pictureWaitSeconds) continue;
            bool named = false;
            for (IconUp& u : o.iconUp) {
                named = named || u.named;
                u.named = false;
                for (int i = 0; i < kIconChunks; i++) u.ok[i] = false, u.at[i] = now;
            }
            if (!named) continue;
            Log(s, "icons named and not handed over: no longer named");
            o.planStale = true;
            // (The status that stops naming them is due now, not at its next turn.)
            o.dirty = true;
            o.dirtyAt = now;
            Save(s);
        }

        // ---- 1. Goodbyes: whoever was published and should no longer be is
        // shown signed off; a card whose owner stopped sharing is closed.
        bool did = false;
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            if (o.live && (quitting || !o.sharing)) {
                Status st = o.liveSt;
                st.state = SignedOff;
                // (Later than the last status written, as every status is: a
                // reader passes over one that is not newer than what it holds,
                // and this one must be taken.)
                st.time = (std::max)(unow, o.statusTime + 1);
                o.statusTime = st.time;
                st.game.clear();
                // At exit the picture stays named, for friends to keep while
                // the user is away; for a user who stopped sharing, or may not
                // show one for any other reason, it is gone from here as well.
                const bool named = PictureAllowed(o) && o.annHash.size() == kPicHash;
                st.pic = named ? o.annHash : std::string();
                st.picSize = named ? o.annSize : 0;
                // The icons likewise: named at exit, never for a user who stopped sharing.
                st.icons = o.seed == o.liveSeed ? IconsNamed(o) : std::vector<IconRef>();
                const bool icons = !st.icons.empty();
                const std::string seed = o.liveSeed, key = o.liveKey;
                o.live = false;
                o.picFlying = named;
                o.iconFlying = icons;
                s.abortOp = false;
                lk.unlock();
                put("status state=2" + (st.pic.empty() ? "" : " pic=" + frc::Hex(st.pic.substr(0, 4))) + (icons ? " icons=" + std::to_string(st.icons.size()) : ""),
                    seed, kStatusSalt, SealStatus(key, st, false, frc::RandomBytes(kNonce)), -1, quitting ? 2.5 : 8);
                lk.lock();
                o.picFlying = false;
                o.iconFlying = false;
                // (The picture was taken back while this was on its way: it
                // was stopped, and a goodbye that names none is written.)
                if (named && !(PictureAllowed(o) && o.annHash == st.pic)) o.live = true;
                if (icons && !IconsAllowed(o)) o.live = true;
                did = true;
                break;
            }
            if (!quitting && !o.sharing && o.cardOpen && o.selfSet) {
                const Card me = CardOf(o);
                const std::string idSeed = o.idSeed;
                const int64_t seq = o.cardSeq + 1;
                lk.unlock();
                const Keys k = keysOf(me.code);
                const std::string value = SealCard(k, idSeed, me, false);
                bool ok = put("card closed", k.seed, kCardSalt, value, seq, 15);
                lk.lock();
                if (ok) {
                    o.cardOpen = false;
                    o.cardSeq = (std::max)(o.cardSeq, lastSeq[k.pub + kCardSalt]);
                    o.cardValue = value;
                    o.cardDirty = true; // written again in full when sharing is back
                    Save(s);
                } else {
                    o.cardOpen = false; // tried once: the card expires on its own anyway
                }
                did = true;
                break;
            }
        }
        if (did) continue;
        if (quitting) break;

        // ---- 2. A code being looked up: someone is waiting at the screen.
        if (s.look == Look::Busy && !s.lookTaken) {
            s.lookTaken = true;
            const std::string code = s.lookCode;
            lk.unlock();
            const Keys k = keysOf(code);
            dht::GetResult g = get(k.pub, kCardSalt, -1, 20);
            Look result = g.reached ? Look::NotFound : Look::NoNetwork;
            Card best;
            int64_t bestSeq = -1;
            int forged = 0;
            bool closed = false;
            for (const auto& it : g.items) {
                Card c;
                bool open = false;
                if (!OpenCard(k, code, it.value, c, open, false) || codeOf(c.identity) != code) {
                    forged++;
                    continue;
                }
                if (it.seq > bestSeq) {
                    bestSeq = it.seq;
                    best = c;
                    closed = !open;
                }
            }
            if (bestSeq >= 0) result = closed ? Look::NotFound : Look::Found;
            else if (forged > 0) result = Look::Unverified;
            Log(s, "lookup code=" + code + " reached=" + std::to_string(g.reached) + " values=" + std::to_string(g.items.size()) +
                       " forged=" + std::to_string(forged) + " result=" + std::to_string(static_cast<int>(result)) + " queries=" +
                       std::to_string(g.queried) + " seconds=" + std::to_string(g.seconds));
            lk.lock();
            if (s.look == Look::Busy && s.lookCode == code) {
                s.look = result;
                s.lookResult = best;
                s.version++;
            }
            sincePic++;
            continue;
        }

        // ---- 3. Writes the user is waiting for, or that must happen.
        // Messages first (someone is waiting at the screen, maybe on both
        // sides), then errands, then our notes to friends, then new requests.
        // (Not the empty pieces over a picture taken back: those are written
        // in section 6, after the status that stops naming it.)
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            const bool on = o.sharing;
            for (Mate& m : o.mates) {
                if (!on) break;
                if (!m.msgDirty || m.msgWriteAt > now || m.shared.empty()) continue;
                const PairKeys pk = PairKeysOf(m.shared, o.idPub);
                const std::string owner = kv.first, identity = m.identity, code = m.f.code, body = m.msgOut;
                const int serial = m.msgSerial;
                lk.unlock();
                bool ok = put("message to=" + code + " bytes=" + std::to_string(body.size()), pk.seed, kMsgSalt,
                              SealMessage(pk, body, frc::RandomBytes(kNonce)), -1, 20);
                lk.lock();
                auto oit = s.owners.find(owner);
                if (oit != s.owners.end())
                    if (Mate* mm = MateOf(oit->second, identity))
                        if (mm->msgSerial == serial) { // (not replaced meanwhile: that one goes next)
                            if (ok) {
                                mm->msgDirty = false;
                                mm->msgState = MsgState::Stored;
                                mm->msgAt = UnixNow();
                                // The mark goes out with the status now, not before: a
                                // reader woken earlier would find the old message.
                                oit->second.dirty = true;
                                oit->second.dirtyAt = frn::Now();
                            } else if (++mm->msgFails >= 4) {
                                mm->msgDirty = false;
                                mm->msgState = MsgState::Failed;
                            } else {
                                mm->msgWriteAt = frn::Now() + 3.0 * mm->msgFails;
                            }
                            s.version++;
                        }
                did = true;
                break;
            }
            if (did) break;
            for (size_t i = 0; i < o.errands.size() && !did && on; i++) {
                if (o.errands[i].at > now || o.errands[i].kind >= 4) continue;
                Errand e = o.errands[i];
                const std::string owner = kv.first, idSeed = o.idSeed, idPub = o.idPub, dhSecret = o.dhSecret;
                Card me;
                if (e.kind == 1) me = CardOf(o);
                lk.unlock();
                bool ok = false;
                if (e.kind == 1) {
                    Envelope env;
                    env.kind = 2;
                    env.from = me;
                    env.time = e.time;
                    int64_t day = 0;
                    int slot = 0;
                    ok = deliver(e.to, idSeed, env, day, slot, -1);
                } else if (e.kind == 2) {
                    const std::string sh = SharedSecret(dhSecret, e.to.dh);
                    if (!sh.empty()) {
                        Note n;
                        n.state = 0;
                        n.time = UnixNow();
                        ok = put("note over to=" + e.to.code, PairKeysOf(sh, idPub).seed, kNoteSalt, SealNote(PairKeysOf(sh, idPub), n, frc::RandomBytes(kNonce)),
                                 -1, 20);
                    } else {
                        ok = true;
                    }
                } else if (e.kind == 3) {
                    Status st;
                    st.state = SignedOff;
                    st.time = UnixNow();
                    ok = put("status moved", e.seed, kStatusSalt, SealStatus(e.key, st, true, frc::RandomBytes(kNonce)), -1, 20);
                }
                lk.lock();
                auto oit = s.owners.find(owner);
                if (oit != s.owners.end()) {
                    for (auto it = oit->second.errands.begin(); it != oit->second.errands.end(); ++it) {
                        if (it->kind != e.kind || it->to.identity != e.to.identity || it->seed != e.seed) continue;
                        // Repeated a few times, apart: one write can be missed
                        // by nodes that drop the item soon after.
                        if (ok) it->left--;
                        it->at = frn::Now() + (ok ? 10 * tune.answerSeconds * (it->left == 1 ? 6 : 1) : 30);
                        if (it->left <= 0) oit->second.errands.erase(it);
                        break;
                    }
                    Save(s);
                }
                did = true;
            }
            if (did) break;
            if (!on) continue;
            for (Mate& m : o.mates) {
                if (!(m.noteDirty || m.noteWriteAt <= now) || m.shared.empty()) continue;
                if (!m.noteDirty && m.noteWriteAt == 0) {
                    m.noteWriteAt = now + tune.noteWriteSeconds * 0.5; // (staggered after a start: written again in time)
                    continue;
                }
                Note n;
                n.state = 1;
                n.gen = o.gen;
                n.key = o.key;
                n.place = frc::Ed25519Public(o.seed);
                n.time = unow;
                const PairKeys pk = PairKeysOf(m.shared, o.idPub);
                const std::string owner = kv.first, identity = m.identity, code = m.f.code;
                const int64_t gen = o.gen;
                lk.unlock();
                bool ok = put("note to=" + code + " gen=" + std::to_string(gen), pk.seed, kNoteSalt, SealNote(pk, n, frc::RandomBytes(kNonce)), -1, 20);
                lk.lock();
                auto oit = s.owners.find(owner);
                if (oit != s.owners.end())
                    if (Mate* mm = MateOf(oit->second, identity)) {
                        if (ok && oit->second.gen == gen) mm->noteDirty = false;
                        mm->noteWriteAt = frn::Now() + (ok ? tune.noteWriteSeconds : 30);
                        if (mm->noteReadAt == 0) mm->noteReadAt = frn::Now();
                        Save(s);
                    }
                did = true;
                break;
            }
            if (did) break;
            for (Asking& a : o.sent) {
                if (a.writeAt > now) continue;
                if (unow - a.r.at > 30 * kDay) {
                    a.writeAt = 1e18; // a month without an answer: no longer written, still shown
                    if (a.pollAt == 0) a.pollAt = now;
                    continue;
                }
                Envelope env;
                env.kind = 1;
                env.from = CardOf(o);
                env.time = a.r.time;
                const Card to = a.r.who;
                const std::string owner = kv.first, idSeed = o.idSeed;
                // Written again where it was written today: over our own copy, not into another place.
                const int prefer = a.day == DayOf(unow) ? a.slot : -1;
                lk.unlock();
                int64_t day = 0;
                int slot = 0;
                bool ok = deliver(to, idSeed, env, day, slot, prefer);
                lk.lock();
                auto oit = s.owners.find(owner);
                if (oit != s.owners.end())
                    for (Asking& b : oit->second.sent)
                        if (b.r.who.identity == to.identity) {
                            b.writeAt = frn::Now() + (ok ? tune.resendSeconds : 30);
                            b.day = day;
                            b.slot = slot;
                            if (b.pollAt == 0) b.pollAt = frn::Now() + tune.answerSeconds;
                        }
                did = true;
                break;
            }
            if (did) break;
        }
        if (did) {
            sincePic++;
            continue;
        }

        // ---- 4. The status: whenever it changes and every ten minutes, while
        // there is anyone to read it.
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            if (!o.sharing || !o.selfSet || o.mates.empty()) continue;
            const bool signedOff = o.self.state == SignedOff;
            const bool due = (o.dirty && now >= o.dirtyAt) || (!signedOff && now >= o.nextPublish);
            if (!due || (signedOff && !o.live && !o.dirty)) continue;
            o.dirty = false;
            Status st = o.self;
            // A reader takes a status only when it is newer than the last it
            // read, by its time: two in the same second must still differ, or
            // a message's mark in the second would go unseen.
            st.time = (std::max)(unow, o.statusTime + 1);
            o.statusTime = st.time;
            if (o.colour != -2) st.colour = o.colour;
            st.wake.clear();
            // The picture: only one whose pieces were all stored, and only for
            // a user who may show one. (What a caller left in these two fields
            // never goes out: SetSelf has dropped it.)
            const bool named = PictureAllowed(o) && o.annHash.size() == kPicHash;
            st.pic = named ? o.annHash : std::string();
            st.picSize = named ? o.annSize : 0;
            // The icons: only those whose pieces were all stored, of games
            // this status lists, for a user who shares. (Never a caller's.)
            st.icons = IconsNamed(o);
            const bool icons = !st.icons.empty();
            for (const Mate& m : o.mates)
                if (m.msgState == MsgState::Stored && m.msgAt > 0 && unow - m.msgAt < tune.wakeSeconds && !m.shared.empty())
                    st.wake.push_back(WakeTag(PairKeysOf(m.shared, o.idPub), st.time));
            const std::string seed = o.seed, key = o.key, owner = kv.first;
            // (One that names the picture is stopped on its way if the
            // picture is taken back meanwhile; the status is due again then.)
            o.picFlying = named;
            o.iconFlying = icons;
            lk.unlock();
            bool ok = put("status state=" + std::to_string(st.state) + (st.pic.empty() ? "" : " pic=" + frc::Hex(st.pic.substr(0, 4))) +
                              (icons ? " icons=" + std::to_string(st.icons.size()) : ""),
                          seed, kStatusSalt, SealStatus(key, st, false, frc::RandomBytes(kNonce)), -1, 20);
            lk.lock();
            if ((named || icons) && !s.quit.load()) s.abortOp = false;
            auto oit = s.owners.find(owner);
            if (oit != s.owners.end()) {
                Owner& p = oit->second;
                p.picFlying = false;
                p.iconFlying = false;
                if (ok) {
                    p.live = st.state != SignedOff;
                    p.liveSeed = seed;
                    p.liveKey = key;
                    p.liveSt = st;
                }
                // Nodes drop an item a couple of hours after its last write; a
                // write that reached nobody is tried again soon.
                p.nextPublish = frn::Now() + (ok ? tune.republishSeconds : 30);
            }
            did = true;
            break;
        }
        if (did) {
            sincePic++;
            continue;
        }

        // ---- 5. Reads, the most overdue first.
        struct Pick {
            int kind = 0; // 1 status, 2 note, 3 answer, 4 inbox, 5 card, 6 message
            double due = 1e18;
            std::string owner, who, salt;
        } pick;
        const double interval = s.watching ? tune.watchSeconds : tune.pollSeconds;
        if (s.refresh) {
            s.refresh = false;
            s.refreshing = 0;
            for (auto& kv : s.owners) {
                if (!kv.second.sharing) continue;
                for (Mate& m : kv.second.mates) {
                    m.readAt = 0;
                    if (m.key.empty()) m.noteReadAt = 0;
                    else s.refreshing++;
                    // (A picture or an icon being fetched: its next piece now, without the wait a miss left.)
                    for (Fetch& g : m.gets) g.at = g.delay = 0;
                }
                for (Asking& a : kv.second.sent) a.pollAt = now;
                for (auto& x : kv.second.inboxAt) x.second = -1e9;
            }
            s.version++;
        }
        double soonest = now + 1.0;
        auto consider = [&](int kind, double due, const std::string& owner, const std::string& who, const std::string& salt = {}) {
            soonest = (std::min)(soonest, due);
            if (due <= now && due < pick.due) pick = {kind, due, owner, who, salt};
        };
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            if (!o.sharing) continue;
            for (Mate& m : o.mates) {
                // Messages before everything else that is due: someone waits for them.
                if (m.msgReadAt >= 0) consider(6, m.msgReadAt == 0 ? now - 3e6 : m.msgReadAt, kv.first, m.identity);
                if (m.expect) consider(6, m.expectAt == 0 ? now - 3e6 : m.expectAt, kv.first, m.identity);
                if (!m.key.empty()) consider(1, m.readAt == 0 ? now - 1e6 : m.readAt + interval, kv.first, m.identity);
                double gap = m.key.empty() ? AnswerGap(tune, static_cast<double>(unow - m.f.since)) : tune.noteSeconds;
                consider(2, m.noteReadAt == 0 ? now - 1e6 + 1 : m.noteReadAt + gap, kv.first, m.identity);
            }
            for (Asking& a : o.sent)
                if (a.pollAt > 0) consider(3, a.pollAt, kv.first, a.r.who.identity);
            if (!o.selfSet) continue;
            consider(5, o.cardDirty ? now - 2e6 : o.cardAt, kv.first, {});
            // Today's four places, and the day before (and after) around midnight
            // or once after a start, for clocks that disagree a little.
            const int64_t day = DayOf(unow), into = unow - day * kDay;
            const double inbox = s.watching ? tune.inboxSeconds / 2 : tune.inboxSeconds;
            for (int64_t d = day - 1; d <= day + 1; d++) {
                for (int i = 0; i < kInboxSlots; i++) {
                    const std::string salt = InboxSalt(d, i);
                    if (d != day && !((d < day && into < 900) || (d > day && into > kDay - 900) || (d < day && !o.inboxOnce.count(salt))))
                        continue;
                    auto it = o.inboxAt.find(salt);
                    if (it == o.inboxAt.end()) it = o.inboxAt.emplace(salt, now - inbox + i * inbox / kInboxSlots).first;
                    consider(4, it->second + inbox, kv.first, {}, salt);
                }
            }
        }

        // ---- 6. Pictures, one piece at a time, the own ones written and
        // friends' read: when nothing else is due, and otherwise after every
        // third operation of another kind, so that neither holds the other
        // up for long. An empty piece over a picture taken back goes before
        // the others, also for a user who no longer shares.
        struct {
            std::string owner;
            Errand e;
            double due = 1e18;
        } blank;
        double blankSoonest = 1e18;
        for (auto& kv : s.owners)
            for (const Errand& e : kv.second.errands) {
                if (e.kind < 4 || blankWaits(kv.second, e)) continue;
                blankSoonest = (std::min)(blankSoonest, e.at);
                if (e.at <= now && e.at < blank.due) blank.owner = kv.first, blank.e = e, blank.due = e.at;
            }
        if (!blank.owner.empty() && (pick.kind == 0 || sincePic >= 3)) {
            sincePic = 0;
            const Errand e = blank.e;
            // (Kind 4: a place of the profile picture; kind 5: of a game's icon.)
            const bool icon = e.kind == 5;
            const std::string salt = icon ? IconTagSalt(e.tag, e.from) : PicSalt(e.from);
            const std::string owner = blank.owner, where = frc::Ed25519Public(e.seed) + salt;
            // The first time above whatever was written at this place; after
            // that as the same bytes under the same number, which keeps the
            // empty piece alive on the nodes that hold it and puts it on
            // those the earlier write did not reach.
            const bool again = e.left < kBlankWrites;
            const int64_t seq = again ? e.time : (std::max)(e.time, lastSeq[where] + 1);
            lk.unlock();
            const std::string value = SealPicChunk(e.key, std::string(kPicHash, '\0'), e.from, "");
            const bool ok = !value.empty() && put(std::string(icon ? "icon" : "picture") + " blank piece=" + std::to_string(e.from), e.seed, salt, value, seq, 20, again);
            lk.lock();
            auto oit = s.owners.find(owner);
            if (oit == s.owners.end()) continue;
            Owner& p = oit->second;
            // (Above this, and above whatever number the write had to take, goes the next picture.)
            if (icon) p.iconSeq = (std::max)(p.iconSeq, lastSeq[where]);
            else p.picSeq = (std::max)(p.picSeq, lastSeq[where]);
            // Each place by itself: one that cannot be written is tried again
            // later and holds up no other. Nothing if the errand was replaced
            // or dropped meanwhile.
            for (auto it = p.errands.begin(); it != p.errands.end(); ++it) {
                if (it->kind != e.kind || it->seed != e.seed || it->tag != e.tag || it->from != e.from || it->time != e.time || it->left != e.left) continue;
                if (ok) {
                    // Repeated a few times, apart, as the other errands are:
                    // nodes that held the piece and were not among those this
                    // write reached would go on giving it out.
                    it->time = lastSeq[where];
                    it->left--;
                    it->at = frn::Now() + 10 * tune.answerSeconds * (it->left == 1 ? 6 : 1);
                    if (it->left <= 0) p.errands.erase(it);
                } else {
                    it->at = frn::Now() + 30;
                }
                break;
            }
            Save(s);
            continue;
        }
        struct {
            std::string owner;
            int index = -1;
            double due = 1e18;
        } piece;
        double pieceSoonest = 1e18;
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            if (!PictureAllowed(o) || !o.selfSet || o.mates.empty() || o.pic.empty()) continue;
            if (o.upHash != o.picHash || o.upSeed != o.seed) {
                // Another picture, or another place: every piece is to be written.
                o.upHash = o.picHash;
                o.upSeed = o.seed;
                for (int i = 0; i < kPicMaxChunks; i++) o.upOk[i] = false, o.upSeq[i] = -1, o.upAt[i] = 0;
            }
            for (int i = 0; i < PicChunks(o.pic.size()) && i < kPicMaxChunks; i++) {
                if (o.upAt[i] <= now && o.upAt[i] < piece.due) piece.owner = kv.first, piece.index = i, piece.due = o.upAt[i];
                pieceSoonest = (std::min)(pieceSoonest, o.upAt[i]);
            }
        }
        // The own games' icons, for a user who shares, has a friend and has
        // handed icons over in this run: a whole icon at a time, the most
        // wanted first; among users, the piece due longest. (An icon met here
        // for the first time is due from now on: after the picture's pieces
        // and whatever else was waiting already.)
        struct {
            std::string owner, hash;
            int index = -1;
            double due = 1e18;
        } ipiece;
        double ipieceSoonest = 1e18;
        for (auto& kv : s.owners) {
            Owner& o = kv.second;
            if (!IconsAllowed(o) || !o.selfSet || o.mates.empty() || !o.iconsGiven) continue;
            IconsMoved(o);
            bool chosen = false;
            for (const IconRef& r : IconPlan(o)) {
                IconUp* u = IconUpOf(o, r.hash);
                if (!u) {
                    IconUp fresh;
                    fresh.hash = r.hash;
                    fresh.size = r.size;
                    for (int i = 0; i < kIconChunks; i++) fresh.at[i] = now;
                    o.iconUp.push_back(fresh);
                    u = &o.iconUp.back();
                }
                u->id = r.id;
                for (int i = 0; i < PicChunks(r.size) && i < kIconChunks; i++) {
                    ipieceSoonest = (std::min)(ipieceSoonest, u->at[i]);
                    if (chosen || u->at[i] > now) continue;
                    chosen = true;
                    if (u->at[i] < ipiece.due) ipiece.owner = kv.first, ipiece.hash = r.hash, ipiece.index = i, ipiece.due = u->at[i];
                }
            }
        }
        // Friends' pictures and icons, for a user who shares. A profile
        // picture: the most overdue first; one not yet begun waits until
        // pictureChangeSeconds after that friend's last was begun: a friend
        // whose status names another picture every time costs a handful of
        // reads now and then, no more. An icon: of those due, the one the
        // pages want most; one not yet begun waits while that friend's
        // allowance of new icons is used up (see Mate::iconTokens).
        struct Target {
            std::string owner, who, hash;
            bool icon = false;
            double due = 1e18;
            size_t rank = 0;
        } fetch, ifetch;
        double fetchSoonest = 1e18;
        const double perIcon = tune.iconStartSeconds;
        // (An icon one friend is delivering piece after piece is not begun from another meanwhile.)
        std::set<std::string> arriving;
        for (auto& kv : s.owners)
            for (const Mate& m : kv.second.mates)
                for (const Fetch& g : m.gets)
                    if (g.icon && g.begun && g.delay <= 0) arriving.insert(g.hash);
        for (auto& kv : s.owners) {
            if (!kv.second.sharing) continue;
            for (const Mate& m : kv.second.mates) {
                if (m.key.empty()) continue;
                const double tokens = perIcon <= 0 ? kIconMaxAnnounce : (std::min)(static_cast<double>(kIconMaxAnnounce), m.iconTokens + (now - m.iconTokenAt) / perIcon);
                for (const Fetch& g : m.gets) {
                    if (g.icon && !g.begun && arriving.count(g.hash)) continue;
                    double due = g.at;
                    if (!g.begun && !g.icon) due = (std::max)(g.at, m.getBeganAt + tune.pictureChangeSeconds);
                    if (!g.begun && g.icon && tokens < 1) due = (std::max)(g.at, now + (1 - tokens) * perIcon);
                    fetchSoonest = (std::min)(fetchSoonest, due);
                    if (due > now) continue;
                    if (!g.icon) {
                        if (due < fetch.due) fetch.owner = kv.first, fetch.who = m.identity, fetch.hash = g.hash, fetch.due = due;
                        continue;
                    }
                    const size_t rank = WantRank(kv.second, m.f.code, g.hash);
                    if (!ifetch.owner.empty() && (rank > ifetch.rank || (rank == ifetch.rank && due >= ifetch.due))) continue;
                    ifetch.owner = kv.first, ifetch.who = m.identity, ifetch.hash = g.hash, ifetch.icon = true, ifetch.due = due, ifetch.rank = rank;
                }
            }
        }
        // Which of the four, when it is their turn at all: a friend's
        // profile picture or the own one's piece, whichever is due longer;
        // then a friend's icon or the own icons' piece likewise.
        int doing = 0; // 1: a friend's picture; 2: the own picture; 3: a friend's icon; 4: an own icon
        if (pick.kind == 0 || sincePic >= 3) {
            if (!fetch.owner.empty() && (piece.index < 0 || fetch.due < piece.due)) doing = 1;
            else if (piece.index >= 0) doing = 2;
            else if (!ifetch.owner.empty() && (ipiece.index < 0 || ifetch.due <= ipiece.due)) doing = 3;
            else if (ipiece.index >= 0) doing = 4;
        }
        if (doing == 1 || doing == 3) {
            sincePic = 0;
            const Target& tgt = doing == 1 ? fetch : ifetch;
            const bool icon = tgt.icon;
            const char* const what = icon ? "icon" : "picture";
            Mate& m = *MateOf(s.owners[tgt.owner], tgt.who);
            Fetch* f = FetchOf(m, icon, tgt.hash);
            if (!f) continue;
            // The first piece not read yet. Its length follows from the
            // picture's, which the status gave: 1 to kPicMaxBytes (an icon's:
            // to kIconMaxBytes), so at most kPicMaxChunks (kIconChunks)
            // pieces of kPicChunk bytes or less.
            size_t i = 0;
            while (i < f->parts.size() && !f->parts[i].empty()) i++;
            const size_t n = f->parts.size(), size = f->size;
            if (i >= n || n != static_cast<size_t>(PicChunks(size)) || n > static_cast<size_t>(icon ? kIconChunks : kPicMaxChunks)) {
                // (Never so: begun again from the status.)
                m.gets.erase(m.gets.begin() + (f - m.gets.data()));
                continue;
            }
            const size_t length = (std::min)(kPicChunk, size - kPicChunk * i);
            if (!f->begun) {
                f->begun = true;
                if (icon) {
                    m.iconTokens = (perIcon <= 0 ? kIconMaxAnnounce : (std::min)(static_cast<double>(kIconMaxAnnounce), m.iconTokens + (now - m.iconTokenAt) / perIcon)) - 1;
                    m.iconTokenAt = now;
                } else {
                    m.getBeganAt = now;
                }
            }
            const std::string owner = tgt.owner, identity = m.identity, code = m.f.code, place = m.place, key = m.key, hash = f->hash;
            // (An icon's read gives way to a message to write: see SendMessage.)
            s.iconOp = icon;
            lk.unlock();
            // (An icon's place is made from its hash under the friend's status key.)
            const std::string salt = icon ? IconSalt(key, hash, static_cast<int>(i)) : PicSalt(static_cast<int>(i));
            dht::GetResult g;
            if (!salt.empty()) g = get(place, salt, -1, 20);
            // Of what the nodes hold there, the value that opens with the
            // friend's status key as this piece of this picture and is as
            // long as this piece has to be. Anything else is passed over: an
            // empty piece, a piece of another picture (the friend is changing
            // it), something a node made up.
            std::string data;
            bool hit = false;
            for (const auto& it : g.items) {
                std::string d;
                if (hit || !OpenPicChunk(key, it.value, hash, static_cast<int>(i), d) || d.size() != length) continue;
                data = d;
                hit = true;
            }
            Log(s, std::string("get ") + what + " from=" + code + (icon ? " hash=" + frc::Hex(hash.substr(0, 4)) : "") + " piece=" + std::to_string(i) + "/" +
                       std::to_string(n) + " reached=" + std::to_string(g.reached) + " found=" + std::to_string(hit ? 1 : 0) + " values=" +
                       std::to_string(g.items.size()) + " queries=" + std::to_string(g.queried) + " seconds=" + std::to_string(g.seconds));
            lk.lock();
            // (Stopped for a message: the flag is lowered again, and the
            // piece is due at once, with no longer a wait than it had.)
            const bool stopped = s.iconOp && s.abortOp.load() && !s.quit.load();
            if (stopped) s.abortOp = false;
            s.iconOp = false;
            auto oit = s.owners.find(owner);
            Mate* mm = oit != s.owners.end() ? MateOf(oit->second, identity) : nullptr;
            Fetch* ff = mm ? FetchOf(*mm, icon, hash) : nullptr;
            // (Nothing if the friend is gone, or their status names another
            // picture by now, or no page wants the icon any more.)
            if (!ff || ff->size != size || ff->parts.size() != n || !ff->parts[i].empty()) continue;
            if (!hit && stopped) {
                ff->at = frn::Now();
                continue;
            }
            if (!hit) {
                // Not there (yet: the pieces follow the status after a start
                // and at a new place), or not reached: again after a wait
                // that doubles, and never given up for good.
                ff->delay = ff->delay <= 0 ? tune.pictureRetrySeconds : (std::min)(2 * ff->delay, 90 * tune.pictureRetrySeconds);
                ff->at = frn::Now() + ff->delay;
                continue;
            }
            ff->parts[i] = data;
            ff->delay = 0;
            ff->at = frn::Now();
            if (i + 1 < n) continue;
            // All of it: taken only if it is as long as the status said, has
            // the hash the status named and is the one kind of JPEG friends
            // exchange (told from the bytes: no decoder has seen them).
            std::string whole;
            for (const std::string& part : ff->parts) whole += part;
            mm->gets.erase(mm->gets.begin() + (ff - mm->gets.data()));
            const bool good = whole.size() == size && whole.size() <= (icon ? kIconMaxBytes : kPicMaxBytes) && frc::SameBytes(PictureHash(whole), hash) &&
                              PictureCheck(whole);
            Log(s, std::string(what) + " from=" + code + " hash=" + frc::Hex(hash.substr(0, 4)) + " bytes=" + std::to_string(whole.size()) + (good ? " taken" : " refused"));
            if (!good) {
                // (The disc, or no icon; not fetched again from this friend.)
                if (icon) {
                    if (mm->iconBad.size() >= kIconBadMost) mm->iconBad.erase(mm->iconBad.begin());
                    mm->iconBad.push_back(hash);
                } else {
                    mm->picBad = hash;
                }
                continue;
            }
            // Among the pictures held first, though not yet there for the
            // pages (`arriving`), and what is held is brought in line at
            // once (the friend may be gone or name another by now, and with
            // this one the folder may be over its size): the files that have
            // to go are removed before this one is written, and it is
            // written only if it stays. So the folder is never over its
            // size, and a picture is in its file before a page is told of
            // it (at the top of the next pass).
            if (!s.pics.count(hash)) s.picAge[hash] = ++s.picSerial;
            s.pics[hash] = whole;
            s.arriving = hash;
            std::vector<std::string> gone;
            if (SettlePictures(s, gone)) Save(s);
            const bool stays = s.pics.count(hash) != 0;
            lk.unlock();
            for (const std::string& h : gone) RemoveFile(PicFile(s, h));
            if (stays) StorePicture(s, hash, whole);
            lk.lock();
            s.arriving.clear();
            s.version++;
            continue;
        }
        if (doing == 2) {
            sincePic = 0;
            Owner& o = s.owners[piece.owner];
            const int i = piece.index, n = PicChunks(o.pic.size());
            bool save = false;
            if (o.picSeed != o.seed || o.picFor != o.picHash) {
                // The number at this place stands for another picture, or for
                // none: a new number, above every one used before (an empty
                // piece's included). Only the same picture at the same place
                // (after a start) goes under the number it had, and so as the
                // very same bytes.
                if (o.picSeed != o.seed) o.picPlaces = 0;
                o.picSeq = (std::max)(unow, o.picSeq + 1);
                o.picSeed = o.seed;
                o.picFor = o.picHash;
                // Empty pieces still to be written here would go over the new
                // ones: only those beyond this picture's last piece stay due.
                // The places of the others may still hold a piece of the
                // picture taken back, and count as used from here on: they
                // are written over again should this picture be taken back
                // before its pieces have replaced them.
                for (auto it = o.errands.begin(); it != o.errands.end();) {
                    if (it->kind == 4 && it->seed == o.seed && it->from < n) {
                        o.picPlaces = (std::max)(o.picPlaces, it->from + 1);
                        it = o.errands.erase(it);
                    } else {
                        ++it;
                    }
                }
                save = true;
            }
            // (Noted before the piece is written: should the picture be taken
            // back while it is on its way, this place is written over too.)
            if (o.picPlaces < i + 1) o.picPlaces = i + 1, save = true;
            if (save) Save(s);
            const std::string owner = piece.owner, seed = o.seed, key = o.key, hash = o.picHash;
            const std::string data = o.pic.substr(static_cast<size_t>(i) * kPicChunk, kPicChunk);
            const int64_t seq = o.upSeq[i] >= 0 ? o.upSeq[i] : o.picSeq;
            const size_t size = o.pic.size();
            // The user may show the picture now, and may stop wanting to
            // while this piece is on its way (finding the nodes takes
            // seconds; only then are the bytes sent): the write is stopped
            // then, and what has not been sent yet stays here.
            o.picFlying = true;
            lk.unlock();
            // (Written "again" every time: under one number a place only ever
            // gets the same bytes, so a piece some nodes already hold is kept
            // alive there and stored on the others.)
            const std::string value = SealPicChunk(key, hash, i, data);
            const bool ok = !value.empty() && put("picture piece=" + std::to_string(i) + "/" + std::to_string(n) + " bytes=" + std::to_string(data.size()),
                                                  seed, PicSalt(i), value, seq, 20, true);
            lk.lock();
            if (!s.quit.load()) s.abortOp = false;
            auto oit = s.owners.find(owner);
            if (oit == s.owners.end()) continue;
            Owner& p = oit->second;
            p.picFlying = false;
            const int64_t wrote = lastSeq[frc::Ed25519Public(seed) + PicSalt(i)];
            save = wrote > p.picSeq;
            p.picSeq = (std::max)(p.picSeq, wrote);
            // (Not if the picture, the place or the user's choice changed meanwhile.)
            if (PictureAllowed(p) && p.upHash == hash && p.upSeed == seed && p.picHash == hash && p.seed == seed) {
                if (ok) p.upOk[i] = true, p.upSeq[i] = wrote;
                // Nodes drop a piece a couple of hours after its last write; a
                // write that reached nobody is tried again soon.
                p.upAt[i] = frn::Now() + (ok ? tune.pictureSeconds : 30);
                bool all = true;
                for (int k = 0; k < n; k++) all = all && p.upOk[k];
                if (all && (p.annHash != hash || p.picPlaces > n)) {
                    // Every piece is stored: now the status may name the
                    // picture. Places a longer picture of before used beyond
                    // this one's last piece are written over with empty ones.
                    if (p.annHash != hash) {
                        p.annHash = hash;
                        p.annSize = static_cast<uint32_t>(size);
                        p.dirty = true;
                        p.dirtyAt = 0;
                    }
                    if (p.picPlaces > n) {
                        QueueBlanks(p, n, p.picPlaces, p.picSeq);
                        p.picPlaces = n;
                    }
                    save = true;
                }
            }
            if (save) Save(s);
            continue;
        }
        if (doing == 4) {
            sincePic = 0;
            Owner& o = s.owners[ipiece.owner];
            IconUp* u = IconUpOf(o, ipiece.hash);
            const IconHeld* held = nullptr;
            for (const IconHeld& h : o.iconsIn)
                if (h.hash == ipiece.hash) held = &h;
            if (!u || !held) continue; // (never so: the plan is made of what was handed over)
            const int i = ipiece.index, n = PicChunks(held->jpeg.size());
            bool save = false;
            if (u->seq == 0) {
                // The first piece of this icon at this place: a new number,
                // above every one used before (an empty piece's included).
                // Empty pieces still to be written here would go over the new
                // ones: they are dropped, and their places count as used.
                u->seq = o.iconSeq = (std::max)(unow, o.iconSeq + 1);
                const std::string tag = IconTag(o.key, u->hash);
                for (auto it = o.errands.begin(); it != o.errands.end();) {
                    if (it->kind == 5 && it->seed == o.seed && it->tag == tag) {
                        u->places = (std::max)(u->places, it->from + 1);
                        it = o.errands.erase(it);
                    } else {
                        ++it;
                    }
                }
                save = true;
            }
            // (Noted before the piece is written: should the icons be taken
            // back while it is on its way, this place is written over too.)
            if (u->places < i + 1) u->places = i + 1, save = true;
            if (save) Save(s);
            const std::string owner = ipiece.owner, seed = o.seed, key = o.key, hash = u->hash;
            const std::string data = held->jpeg.substr(static_cast<size_t>(i) * kPicChunk, kPicChunk);
            const int64_t seq = u->seq;
            // The user shares now, and may stop while this piece is on its
            // way: the write is stopped then, as a piece of the picture is.
            // It also gives way to a message to write (see SendMessage).
            o.iconFlying = true;
            s.iconOp = true;
            lk.unlock();
            // (Written "again" every time, as the picture's pieces are: under
            // one number a place only ever gets the same bytes.)
            const std::string salt = IconSalt(key, hash, i), value = SealPicChunk(key, hash, i, data);
            const bool ok = !salt.empty() && !value.empty() &&
                            put("icon " + frc::Hex(hash.substr(0, 4)) + " piece=" + std::to_string(i) + "/" + std::to_string(n) + " bytes=" + std::to_string(data.size()),
                                seed, salt, value, seq, 20, true);
            lk.lock();
            // (Stopped, by a message or by the icons being taken back: a
            // piece that is still to be sent is due again at once.)
            const bool stopped = s.abortOp.load();
            s.iconOp = false;
            if (!s.quit.load()) s.abortOp = false;
            auto oit = s.owners.find(owner);
            if (oit == s.owners.end()) continue;
            Owner& p = oit->second;
            p.iconFlying = false;
            const int64_t wrote = lastSeq[frc::Ed25519Public(seed) + salt];
            save = wrote > p.iconSeq || ok;
            p.iconSeq = (std::max)(p.iconSeq, wrote);
            // (Not if the icons were taken back or the place changed meanwhile.)
            IconUp* v = IconsAllowed(p) && p.seed == seed && p.iconSeed == seed ? IconUpOf(p, hash) : nullptr;
            if (v && v->seq != 0) {
                v->seq = (std::max)(v->seq, wrote);
                if (ok) v->ok[i] = true, v->touched = UnixNow();
                // Nodes drop a piece a couple of hours after its last write; a
                // write that reached nobody is tried again soon.
                v->at[i] = frn::Now() + (ok ? tune.iconSeconds : stopped ? 0 : 30);
                bool all = ok;
                for (int k = 0; k < n && k < kIconChunks; k++) all = all && v->ok[k];
                if (all) v->storedAt = UnixNow();
                if (all && !v->named) {
                    // Every piece is stored: now the status may name it. The
                    // icon of the game being played goes out at once, and so
                    // does the last one still awaited; the others ride the
                    // next status, so that six icons are not six statuses.
                    v->named = true;
                    const std::vector<IconRef>& plan = IconPlan(p);
                    const bool playing = !plan.empty() && plan[0].hash == hash && p.self.state == Playing && TitleId(p.self.gameId) &&
                                         LowerId(p.self.gameId) == plan[0].id;
                    bool awaited = false;
                    for (const IconRef& r : plan) {
                        const IconUp* w = IconUpOf(p, r.hash);
                        awaited = awaited || !w || !w->named;
                    }
                    if (playing || !awaited) {
                        p.dirty = true;
                        p.dirtyAt = 0;
                    }
                }
            }
            if (save) Save(s);
            continue;
        }

        if (pick.kind == 0) {
            double wait = (std::max)(0.02, (std::min)(1.0, soonest - now));
            if (piece.index < 0) wait = (std::min)(wait, (std::max)(0.02, pieceSoonest - now));
            if (ipiece.index < 0) wait = (std::min)(wait, (std::max)(0.02, ipieceSoonest - now));
            if (fetch.owner.empty() && ifetch.owner.empty()) wait = (std::min)(wait, (std::max)(0.02, fetchSoonest - now));
            // (An empty piece is due whether its user shares or not; one that
            // waits for its user's status is covered by that status below.)
            if (blank.owner.empty()) wait = (std::min)(wait, (std::max)(0.02, blankSoonest - now));
            for (auto& kv : s.owners) {
                const Owner& o = kv.second;
                if (!o.sharing) continue;
                if (o.dirty) wait = (std::min)(wait, (std::max)(0.02, o.dirtyAt - now));
                else if (o.selfSet && !o.mates.empty()) wait = (std::min)(wait, (std::max)(0.02, o.nextPublish - now));
                for (const Errand& e : o.errands)
                    if (e.kind < 4) wait = (std::min)(wait, (std::max)(0.02, e.at - now));
                for (const Asking& a : o.sent) wait = (std::min)(wait, (std::max)(0.02, a.writeAt - now));
            }
            s.cv.wait_for(lk, std::chrono::duration<double>(wait));
            continue;
        }

        sincePic++;
        Owner& o = s.owners[pick.owner];
        const std::string owner = pick.owner;
        if (pick.kind == 6) {
            Mate& m = *MateOf(o, pick.who);
            const bool woken = m.msgReadAt >= 0 && m.msgReadAt <= now;
            if (woken) m.msgReadAt = -1;
            if (m.expect) m.expectAt = now + tune.messageSeconds;
            const PairKeys pk = PairKeysOf(m.shared, m.identity);
            const std::string identity = m.identity, code = m.f.code;
            const int64_t known = m.msgInSeq;
            if (m.shared.empty()) continue;
            lk.unlock();
            dht::GetResult g = get(pk.pub, kMsgSalt, known, 20);
            std::string body;
            int64_t bestSeq = -1;
            for (const auto& it : g.items) {
                std::string b;
                if (it.seq > bestSeq && OpenMessage(pk, it.value, b)) body = b, bestSeq = it.seq;
            }
            Log(s, "message from=" + code + " reached=" + std::to_string(g.reached) + " found=" + std::to_string(bestSeq >= 0 ? 1 : 0) +
                       " seq=" + std::to_string(bestSeq) + " queries=" + std::to_string(g.queried) + " seconds=" + std::to_string(g.seconds));
            lk.lock();
            auto oit = s.owners.find(owner);
            if (oit == s.owners.end()) continue;
            Mate* mm = MateOf(oit->second, identity);
            if (!mm) continue;
            // A wake-up whose read reached nobody, or found nothing at all yet
            // (the nodes asked may not have the value): tried a few times.
            // (Nothing newer than what we hold is the usual answer to a
            // status written again while its mark lasts.)
            if (woken && (!g.reached || (bestSeq < 0 && known < 0)) && mm->msgRetries < 4) {
                mm->msgRetries++;
                mm->msgReadAt = frn::Now() + 3.0 * mm->msgRetries;
            }
            if (bestSeq > mm->msgInSeq) {
                mm->msgInSeq = bestSeq;
                mm->msgIn = body;
                mm->msgInAt = UnixNow();
                s.version++;
            }
            continue;
        }
        if (pick.kind == 1) {
            Mate& m = *MateOf(o, pick.who);
            const std::string place = m.place, key = m.key, code = m.f.code, identity = m.identity;
            const int64_t knownSeq = m.knownSeq;
            m.readAt = now; // (also when it fails: tried again after an interval)
            lk.unlock();
            dht::GetResult g = get(place, kStatusSalt, knownSeq, 20);
            Status best;
            bool found = false, moved = false;
            int64_t bestSeq = -1;
            for (const auto& it : g.items) {
                Status st;
                bool mv = false;
                if (!OpenStatus(key, it.value, st, mv)) continue;
                if (mv) {
                    moved = true;
                    continue;
                }
                if (!found || st.time > best.time) best = st, bestSeq = it.seq;
                found = true;
            }
            Log(s, "get code=" + code + " reached=" + std::to_string(g.reached) + " statuses=" + std::to_string(found ? 1 : 0) + " holders=" +
                       std::to_string(g.holders) + " max_seq=" + std::to_string(g.maxSeq) + " queries=" + std::to_string(g.queried) +
                       " replies=" + std::to_string(g.replied) + " seconds=" + std::to_string(g.seconds) + (moved ? " moved" : "") +
                       (found ? " state=" + std::to_string(best.state) + " game=" + best.game + " t=" + std::to_string(best.time) : ""));
            lk.lock();
            bool changed = false;
            if (s.refreshing > 0 && --s.refreshing == 0) changed = true;
            auto oit = s.owners.find(owner);
            if (oit != s.owners.end())
                if (Mate* mm = MateOf(oit->second, identity))
                    if (mm->key == key && g.reached) {
                        const double after = frn::Now();
                        // Read less than two and a half intervals ago and newer
                        // now: written in between, so the friend is there now
                        // whatever their clock says.
                        const bool live = after - mm->lastOkAt < 2.5 * tune.pollSeconds;
                        if (moved) mm->noteReadAt = 0; // the note says where the status went
                        if (found) {
                            mm->knownSeq = (std::max)(mm->knownSeq, bestSeq);
                            // Only ever forwards: an old status sent again changes nothing.
                            // (But the very status held is taken once more
                            // when it names a picture and the copy held does
                            // not: a version of before pictures read it and
                            // kept it without that.)
                            if (!mm->f.known || best.time > mm->f.st.time ||
                                (best.time == mm->f.st.time && mm->f.st.pic.empty() && !best.pic.empty()) ||
                                (best.time == mm->f.st.time && mm->f.st.icons.empty() && !best.icons.empty())) {
                                // A message waits for us there: read at once.
                                if (!best.wake.empty() && !mm->shared.empty()) {
                                    const std::string tag = WakeTag(PairKeysOf(mm->shared, mm->identity), best.time);
                                    for (const auto& w : best.wake)
                                        if (frc::SameBytes(w, tag)) {
                                            mm->msgReadAt = 0;
                                            mm->msgRetries = 0;
                                            Log(s, "wake from=" + code);
                                        }
                                }
                                mm->f.seen = live ? UnixNow() : (std::min)(best.time, UnixNow());
                                mm->f.st = best;
                                mm->f.known = true;
                                changed = true;
                            }
                        }
                        mm->lastOkAt = after;
                    }
            if (changed) {
                Save(s);
                s.version++;
            }
            continue;
        }
        if (pick.kind == 2 || pick.kind == 3) {
            // A note to us: from a friend, or the answer to a request we sent.
            Card who;
            std::string shared;
            if (pick.kind == 2) {
                Mate& m = *MateOf(o, pick.who);
                m.noteReadAt = now;
                who.identity = m.identity;
                who.dh = m.dh;
                who.code = m.f.code;
                shared = m.shared;
            } else {
                for (Asking& a : o.sent)
                    if (a.r.who.identity == pick.who) {
                        who = a.r.who;
                        a.pollAt = now + AnswerGap(tune, static_cast<double>(unow - a.r.at));
                    }
                shared = SharedSecret(o.dhSecret, who.dh);
            }
            if (shared.empty()) continue;
            const PairKeys pk = PairKeysOf(shared, who.identity);
            lk.unlock();
            dht::GetResult g = get(pk.pub, kNoteSalt, -1, 20);
            Note best;
            bool found = false;
            int64_t bestSeq = -1;
            for (const auto& it : g.items) {
                Note n;
                if (OpenNote(pk, it.value, n) && it.seq > bestSeq) best = n, bestSeq = it.seq, found = true;
            }
            Log(s, std::string(pick.kind == 2 ? "note" : "answer") + " from=" + who.code + " reached=" + std::to_string(g.reached) +
                       " found=" + std::to_string(found) + (found ? " state=" + std::to_string(best.state) + " gen=" + std::to_string(best.gen) : "") +
                       " queries=" + std::to_string(g.queried) + " seconds=" + std::to_string(g.seconds));
            lk.lock();
            auto oit = s.owners.find(owner);
            if (oit == s.owners.end() || !found) continue;
            Owner& p = oit->second;
            Mate* mm = MateOf(p, who.identity);
            if (pick.kind == 3 && !mm) {
                bool waiting = false;
                for (const Asking& a : p.sent) waiting = waiting || a.r.who.identity == who.identity;
                if (!waiting || best.state != 1) continue;
                // Accepted. (Our note to them follows; theirs gives us their status.)
                MakeFriend(s, p, who);
                mm = MateOf(p, who.identity);
                Log(s, "accepted by=" + who.code);
            }
            if (!mm) continue;
            if (best.state == 0) {
                // Over, from their side: gone from ours too, and our status
                // moves where they cannot follow.
                p.mates.erase(std::remove_if(p.mates.begin(), p.mates.end(), [&](const Mate& x) { return x.identity == who.identity; }),
                              p.mates.end());
                Rotate(p);
                Log(s, "removed by=" + who.code);
            } else if (best.gen != mm->gen || best.key != mm->key || best.place != mm->place) {
                mm->gen = best.gen;
                mm->key = best.key;
                mm->place = best.place;
                mm->knownSeq = -1;
                mm->readAt = 0;
            }
            Save(s);
            s.version++;
            continue;
        }
        if (pick.kind == 4) {
            o.inboxAt[pick.salt] = now;
            o.inboxOnce.insert(pick.salt);
            const std::string code = CodeFor(o), idPub = o.idPub, dhSecret = o.dhSecret, dhPub = o.dhPub;
            const int64_t known = o.inboxSeq.count(pick.salt) ? o.inboxSeq[pick.salt] : -1;
            lk.unlock();
            const Keys k = keysOf(code);
            dht::GetResult g = get(k.pub, pick.salt, known, 20);
            std::vector<Envelope> got;
            int junk = 0;
            for (const auto& it : g.items) {
                Envelope e;
                // A request is believed only from an identity that makes the code it gives.
                if (OpenRequest(idPub, dhSecret, dhPub, it.value, e) && codeOf(e.from.identity) == e.from.code) got.push_back(e);
                else junk++;
            }
            Log(s, "inbox place=" + pick.salt + " reached=" + std::to_string(g.reached) + " values=" + std::to_string(g.items.size()) +
                       " requests=" + std::to_string(got.size()) + " other=" + std::to_string(junk) + " max_seq=" + std::to_string(g.maxSeq) +
                       " queries=" + std::to_string(g.queried) + " seconds=" + std::to_string(g.seconds));
            lk.lock();
            auto oit = s.owners.find(owner);
            if (oit == s.owners.end() || !g.reached) continue;
            Owner& p = oit->second;
            if (g.maxSeq > known && junk == 0) p.inboxSeq[pick.salt] = g.maxSeq;
            if (!g.items.empty() || g.maxSeq < 0) p.junk[pick.salt] = junk > 0 && got.empty();
            bool changed = false;
            for (const Envelope& e : got) {
                if (e.kind == 2) {
                    size_t before = p.received.size();
                    p.received.erase(std::remove_if(p.received.begin(), p.received.end(),
                                                    [&](const Request& r) { return r.who.identity == e.from.identity && e.time >= r.time; }),
                                     p.received.end());
                    changed = changed || before != p.received.size();
                    continue;
                }
                if (MateOf(p, e.from.identity)) continue;
                bool declined = false;
                for (const auto& d : p.declined) declined = declined || (d.first == e.from.identity && d.second >= e.time);
                if (declined) continue;
                bool asked = false;
                for (const Asking& a : p.sent) asked = asked || a.r.who.identity == e.from.identity;
                if (asked) {
                    // Both asked: as good as accepted on both sides.
                    MakeFriend(s, p, e.from);
                    Log(s, "both asked code=" + e.from.code);
                    changed = true;
                    continue;
                }
                bool known2 = false;
                for (Request& r : p.received)
                    if (r.who.identity == e.from.identity) {
                        known2 = true;
                        if (e.time > r.time) r.time = e.time, r.who = e.from, changed = true;
                    }
                if (!known2) {
                    Request r;
                    r.who = e.from;
                    r.time = e.time;
                    r.at = UnixNow();
                    p.received.push_back(r);
                    changed = true;
                    Log(s, "received from=" + e.from.code + " nick=" + e.from.nick);
                }
            }
            if (changed) Save(s);
            s.version++;
            continue;
        }
        if (pick.kind == 5) {
            // The own card: kept alive under the same number while it is the
            // newest there (nothing an outsider could see change), written
            // above anything else someone has put in its place.
            o.cardAt = now + tune.cardSeconds;
            const bool wasDirty = o.cardDirty;
            o.cardDirty = false;
            const std::string code = CodeFor(o), idSeed = o.idSeed, oldValue = o.cardValue;
            const Card me = CardOf(o);
            const int64_t oldSeq = o.cardSeq;
            lk.unlock();
            const Keys k = keysOf(code);
            const std::string value = SealCard(k, idSeed, me, true);
            dht::GetResult g = get(k.pub, kCardSalt, -1, 20);
            bool ours = false, foreign = false;
            int64_t oursSeq = -1;
            for (const auto& it : g.items) {
                if (it.value == value) ours = true, oursSeq = (std::max)(oursSeq, it.seq);
                else if (it.value != oldValue) foreign = foreign || it.seq >= oldSeq;
            }
            const bool newestOurs = ours && oursSeq >= g.maxSeq;
            bool ok = false;
            int64_t seq = 0;
            if (newestOurs) {
                seq = oursSeq;
                ok = put("card refresh", k.seed, kCardSalt, value, seq, 20, true);
            } else if (g.reached) {
                seq = (std::max)(oldSeq + (value == oldValue ? 0 : 1), g.maxSeq + 1);
                if (g.items.empty() && value == oldValue && g.maxSeq < 0) seq = (std::max<int64_t>)(oldSeq, 1);
                ok = put("card", k.seed, kCardSalt, value, seq, 20, value == oldValue && seq == oldSeq);
            }
            Log(s, "card own=" + std::to_string(ours) + " newest_ours=" + std::to_string(newestOurs) + " foreign=" + std::to_string(foreign) +
                       " max_seq=" + std::to_string(g.maxSeq) + " reached=" + std::to_string(g.reached));
            lk.lock();
            auto oit = s.owners.find(owner);
            if (oit == s.owners.end()) continue;
            Owner& p = oit->second;
            if (!g.reached || !ok) {
                p.cardAt = frn::Now() + (std::min)(60.0, tune.cardSeconds);
                p.cardDirty = p.cardDirty || wasDirty;
                continue;
            }
            if (p.cardTrouble != foreign) s.version++;
            p.cardTrouble = foreign;
            p.cardValue = value;
            p.cardSeq = (std::max)(seq, lastSeq[k.pub + kCardSalt]);
            p.cardOpen = true;
            Save(s);
            continue;
        }
    }
    net->Count(s.traffic);
    Log(s, "traffic gets=" + std::to_string(s.traffic.gets) + " puts=" + std::to_string(s.traffic.puts) + " packets_out=" +
               std::to_string(s.traffic.packetsOut) + " packets_in=" + std::to_string(s.traffic.packetsIn) + " bytes_out=" +
               std::to_string(s.traffic.bytesOut) + " bytes_in=" + std::to_string(s.traffic.bytesIn));
    net->Close();
    s.done = true;
    s.cv.notify_all();
}

// Starts the thread once there is something for it to do. Called with the lock.
void Kick(std::shared_ptr<Shared>& sp) {
    Shared& s = *sp;
    if (s.offline || !s.inited) return;
    if (!s.threadStarted) {
        bool need = s.look == Look::Busy;
        for (const auto& kv : s.owners) {
            need = need || kv.second.sharing;
            // Empty pieces still to be written over what a user took back
            // (the program was closed before they all were): written
            // whether anyone shares or not.
            for (const Errand& e : kv.second.errands) need = need || e.kind >= 4;
        }
        if (!need) return;
        s.threadStarted = true;
        std::thread(Run, sp).detach();
    }
    s.cv.notify_all();
}

void Changed(std::shared_ptr<Shared>& sp) {
    Save(*sp);
    sp->version++;
    Kick(sp);
}

Owner* Find(Shared& s, const std::string& owner) {
    auto it = s.owners.find(owner);
    return it == s.owners.end() ? nullptr : &it->second;
}

} // namespace

void Init(const std::string& dataDir, bool offline) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    if (sp->inited) return;
    sp->inited = true;
    sp->offline = offline;
    sp->dir = dataDir;
    if (!offline) Load(*sp);
    Kick(sp);
}

void Shutdown() {
    auto sp = G();
    std::unique_lock<std::mutex> lk(sp->m);
    if (!sp->threadStarted || sp->done) return;
    // (Both under the lock, in this order: the thread clears the abort flag
    // again once it has seen `quit`.)
    sp->abortOp = true; // whatever is being read gives way to the goodbye
    sp->quit = true;
    sp->cv.notify_all();
    // The goodbye is allowed two and a half seconds; a thread that is still
    // busy after that (a name lookup without a network) is left behind.
    if (!sp->cv.wait_for(lk, std::chrono::milliseconds(3200), [&] { return sp->done.load(); })) {
        sp->abortOp = true;
        sp->cv.wait_for(lk, std::chrono::milliseconds(300), [&] { return sp->done.load(); });
    }
}

std::string OwnCode(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    const bool fresh = o.code.empty();
    std::string code = CodeFor(o);
    if (fresh) Save(*sp);
    return code;
}

bool Sharing(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    return o && o->sharing;
}

void SetSharing(const std::string& owner, bool on) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    if (o.sharing == on) return;
    o.sharing = on;
    o.dirty = true;
    o.dirtyAt = frn::Now();
    o.cardDirty = true;
    o.planStale = true;
    if (!PictureAllowed(o)) WithdrawPicture(*sp, o);
    if (!IconsAllowed(o)) WithdrawIcons(*sp, o);
    Changed(sp);
}

std::vector<Friend> List(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    std::vector<Friend> out;
    if (Owner* o = Find(*sp, owner))
        for (const Mate& m : o->mates) {
            out.push_back(m.f);
            // The icons of the games their status lists, and whether each is held.
            size_t looked = 0;
            for (const IconRef& r : m.f.st.icons) {
                if (++looked > static_cast<size_t>(kIconMaxAnnounce) || r.hash.size() != kPicHash || !TitleId(r.id)) continue;
                FriendIcon icon;
                icon.id = LowerId(r.id);
                icon.pic = frc::Hex(r.hash);
                // (Held as that icon: by that name and of the length the status gives.)
                const auto have = sp->pics.find(r.hash);
                icon.ready = have != sp->pics.end() && r.hash != sp->arriving && (sp->offline || have->second.size() == r.size);
                out.back().icons.push_back(std::move(icon));
            }
        }
    return out;
}

void WantPictures(const std::string& owner, const std::vector<std::pair<std::string, std::string>>& codeAndPic) {
    std::vector<std::pair<std::string, std::string>> want;
    size_t looked = 0;
    for (const auto& w : codeAndPic) {
        if (++looked > 4 * kWantMost || want.size() >= kWantMost) break;
        const std::string hash = w.second.size() == 2 * kPicHash ? frc::Unhex(w.second) : std::string();
        if (!ValidCode(w.first) || hash.size() != kPicHash) continue;
        if (std::find(want.begin(), want.end(), std::make_pair(w.first, hash)) != want.end()) continue;
        want.emplace_back(w.first, hash);
    }
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    if (!o || o->want == want) return;
    o->want = std::move(want);
    // (What was dropped for the folder's size may be what is wanted most now.)
    sp->capDropped.clear();
    Kick(sp);
}

void Remove(const std::string& owner, const std::string& code) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    Mate* m = o ? MateByCode(*o, code) : nullptr;
    if (!m) return;
    Errand e;
    e.kind = 2;
    e.to.code = m->f.code;
    e.to.identity = m->identity;
    e.to.dh = m->dh;
    e.left = 3;
    o->errands.push_back(e);
    const std::string identity = m->identity;
    o->mates.erase(std::remove_if(o->mates.begin(), o->mates.end(), [&](const Mate& x) { return x.identity == identity; }), o->mates.end());
    Rotate(*o);
    Changed(sp);
}

void SetColour(const std::string& owner, int colour) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    if (o.colour == colour) return;
    o.colour = colour;
    o.planStale = true;
    o.cardDirty = true;
    o.dirty = true;
    o.dirtyAt = frn::Now() + 1.5;
    Save(*sp);
    sp->cv.notify_all();
}

int Colour(const std::string& owner, int fallback) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    return !o || o->colour == -2 ? fallback : o->colour;
}

int Terms(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    return o ? o->terms : 1;
}

void SetTerms(const std::string& owner, int version) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    version = (std::max)(version, 1);
    if (o.terms == version) return;
    o.terms = version;
    o.planStale = true;
    if (!PictureAllowed(o)) WithdrawPicture(*sp, o);
    Changed(sp);
}

bool PictureOn(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    return o && o->picOn;
}

void SetPictureOn(const std::string& owner, bool on) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    if (o.picOn == on) return;
    o.picOn = on;
    o.planStale = true;
    if (!PictureAllowed(o)) WithdrawPicture(*sp, o);
    Changed(sp);
}

bool PictureWanted(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    return o && PictureAllowed(*o);
}

bool SetPicture(const std::string& owner, const std::string& jpeg) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    if (jpeg.empty()) {
        // No picture: the one sent before, or being sent, is taken back.
        o.pic.clear();
        o.picHash.clear();
        if (!o.annHash.empty() || !o.picSeed.empty()) {
            WithdrawPicture(*sp, o);
            Save(*sp);
            Kick(sp);
        }
        return true;
    }
    if (jpeg.size() > kPicSendBytes || !PictureCheck(jpeg)) return false;
    const std::string hash = PictureHash(jpeg);
    if (hash == o.picHash) return true;
    // Held for the network thread, which writes the pieces when and if the
    // user may show a picture (section 6 of Run); nothing is decided here.
    o.pic = jpeg;
    o.picHash = hash;
    Kick(sp);
    return true;
}

int SetIcons(const std::string& owner, const std::vector<IconOut>& icons) {
    std::vector<IconHeld> in;
    size_t looked = 0;
    for (const IconOut& c : icons) {
        if (++looked > kIconLooked || in.size() >= kIconHold) break;
        if (!TitleId(c.id) || c.jpeg.size() > kIconSendBytes || !PictureCheck(c.jpeg)) continue;
        IconHeld h;
        h.id = LowerId(c.id);
        h.hash = PictureHash(c.jpeg);
        bool twice = false;
        for (const IconHeld& have : in) twice = twice || have.id == h.id || have.hash == h.hash;
        if (twice) continue;
        h.jpeg = c.jpeg;
        in.push_back(std::move(h));
    }
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    bool same = o.iconsGiven && o.iconsIn.size() == in.size();
    for (size_t i = 0; same && i < in.size(); i++) same = o.iconsIn[i].id == in[i].id && o.iconsIn[i].hash == in[i].hash;
    if (same) return static_cast<int>(in.size());
    // Held for the network thread, which writes the pieces when and if the
    // user shares (section 6 of Run); nothing is decided here.
    o.iconsIn = std::move(in);
    o.iconsGiven = true;
    o.planStale = true;
    Kick(sp);
    return static_cast<int>(o.iconsIn.size());
}

bool PictureOf(const std::string& hashHex, std::string& bytes) {
    bytes.clear();
    if (hashHex.size() != 2 * kPicHash) return false;
    const std::string hash = frc::Unhex(hashHex);
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    auto it = hash.size() == kPicHash && hash != sp->arriving ? sp->pics.find(hash) : sp->pics.end();
    if (it == sp->pics.end()) return false;
    bytes = it->second;
    return true;
}

void SetSelf(const std::string& owner, const Status& st) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    auto same = [](const Status& a, const Status& b) {
        if (a.nick != b.nick || a.state != b.state || a.game != b.game || a.gameId != b.gameId || a.total != b.total ||
            a.colour != b.colour || a.games.size() != b.games.size())
            return false;
        for (size_t i = 0; i < a.games.size(); i++)
            if (a.games[i].id != b.games[i].id || a.games[i].name != b.games[i].name || a.games[i].seconds != b.games[i].seconds)
                return false;
        return true;
    };
    if (o.selfSet && same(o.self, st)) return;
    if (!o.selfSet || o.self.nick != st.nick || o.self.colour != st.colour) o.cardDirty = true;
    o.selfSet = true;
    o.self = st;
    // (The picture's hash and length are the module's to fill in; they are not compared above either.)
    o.self.pic.clear();
    o.self.picSize = 0;
    o.self.icons.clear();
    o.planStale = true;
    o.dirty = true;
    // A moment's patience: a change is often followed by another at once
    // (a game ends: the state and the play time).
    o.dirtyAt = frn::Now() + 1.5;
    Kick(sp);
}

void StartLookup(const std::string& code) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    sp->look = Look::Busy;
    sp->lookTaken = false;
    sp->lookCode = code;
    sp->lookReadyAt = frn::Now() + sp->testDelay;
    Kick(sp);
}

Look LookupState(Card* found) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    if (sp->offline && sp->look == Look::Busy && frn::Now() >= sp->lookReadyAt) {
        sp->look = sp->testLook;
        sp->lookResult = sp->testCard;
        sp->lookResult.code = sp->lookCode;
    }
    if (found && sp->look == Look::Found) *found = sp->lookResult;
    return sp->look;
}

void CancelLookup() {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    sp->look = Look::Idle;
}

Sent SendRequest(const std::string& owner, const Card& to) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    if (!ValidCode(to.code) || (!sp->offline && !CardOk(to)) || to.code == o.code) return Sent::Failed;
    for (const Mate& m : o.mates)
        if (m.f.code == to.code) return Sent::Friends;
    for (const Asking& a : o.sent)
        if (a.r.who.code == to.code) return Sent::Already;
    for (const Request& r : o.received)
        if (r.who.code == to.code && r.who.identity == to.identity) {
            MakeFriend(*sp, o, r.who);
            Changed(sp);
            return Sent::Accepted;
        }
    Asking a;
    a.r.who = to;
    a.r.time = a.r.at = UnixNow();
    o.sent.push_back(a);
    // A request sent again after being withdrawn is a new one.
    o.errands.erase(std::remove_if(o.errands.begin(), o.errands.end(), [&](const Errand& e) { return e.kind <= 2 && e.to.identity == to.identity; }),
                    o.errands.end());
    Changed(sp);
    return Sent::Sent;
}

std::vector<Request> Received(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    return o ? o->received : std::vector<Request>();
}

std::vector<Request> Outgoing(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    std::vector<Request> out;
    if (Owner* o = Find(*sp, owner))
        for (const Asking& a : o->sent) out.push_back(a.r);
    return out;
}

bool Accept(const std::string& owner, const std::string& code) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    if (!o) return false;
    for (const Request& r : o->received)
        if (r.who.code == code) {
            const Card who = r.who;
            MakeFriend(*sp, *o, who);
            Changed(sp);
            return true;
        }
    return false;
}

void Decline(const std::string& owner, const std::string& code) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    if (!o) return;
    for (auto it = o->received.begin(); it != o->received.end(); ++it)
        if (it->who.code == code) {
            // Nothing is written: for the asker it stays waiting. Their copies
            // of this request (written again every half hour) are not shown again.
            o->declined.emplace_back(it->who.identity, it->time);
            if (o->declined.size() > 200) o->declined.erase(o->declined.begin());
            o->received.erase(it);
            Changed(sp);
            return;
        }
}

void Withdraw(const std::string& owner, const std::string& code) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    if (!o) return;
    for (auto it = o->sent.begin(); it != o->sent.end(); ++it)
        if (it->r.who.code == code) {
            const Card to = it->r.who;
            o->sent.erase(it);
            if (!sp->offline) {
                // A notice into their inbox takes the request off their list;
                // a note "over" covers an acceptance that crossed it on the way.
                Errand e;
                e.kind = 1;
                e.to = to;
                e.time = UnixNow();
                e.left = 2;
                o->errands.push_back(e);
                e.kind = 2;
                e.left = 1;
                o->errands.push_back(e);
            }
            Changed(sp);
            return;
        }
}

Trouble Troubles(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Trouble t;
    Owner* o = Find(*sp, owner);
    if (!o || !o->sharing) return t;
    t.card = o->cardTrouble;
    const int64_t day = DayOf(UnixNow());
    for (const auto& kv : o->junk)
        if (kv.second && kv.first.rfind("rq" + std::to_string(day) + ".", 0) == 0) t.inbox = true;
    return t;
}

bool SendMessage(const std::string& owner, const std::string& code, const std::string& body) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    Mate* m = o ? MateByCode(*o, code) : nullptr;
    if (!m || body.size() > kMaxMessage) return false;
    m->msgOut = body;
    m->msgDirty = true;
    m->msgState = MsgState::Writing;
    m->msgFails = 0;
    m->msgSerial++;
    m->msgWriteAt = 0;
    // An icon's piece being written or read gives way: it is simply due
    // again, and the message is the next thing written.
    if (sp->iconOp) sp->abortOp = true;
    sp->version++;
    Kick(sp);
    return true;
}

MsgState MessageState(const std::string& owner, const std::string& code) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    Mate* m = o ? MateByCode(*o, code) : nullptr;
    return m ? m->msgState : MsgState::None;
}

std::vector<Message> Messages(const std::string& owner) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    std::vector<Message> out;
    if (Owner* o = Find(*sp, owner))
        for (const Mate& m : o->mates)
            if (m.msgInSeq >= 0) out.push_back({m.f.code, m.msgIn, m.msgInSeq, m.msgInAt});
    return out;
}

void Expect(const std::string& owner, const std::string& code, bool on) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    Mate* m = o ? MateByCode(*o, code) : nullptr;
    if (!m || m->expect == on) return;
    m->expect = on;
    m->expectAt = 0;
    Kick(sp);
}

void RefreshNow() {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    if (sp->offline) return;
    sp->refresh = true;
    Kick(sp);
}

void Watching(bool on) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    if (sp->watching == on) return;
    sp->watching = on;
    sp->cv.notify_all();
}

unsigned Version() {
    return G()->version.load();
}

bool Refreshing() {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    return sp->refreshing > 0 || sp->refresh;
}

void TestLookup(Look result, const Card& c, double seconds) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    sp->testLook = result;
    sp->testCard = c;
    sp->testDelay = seconds;
}

void TestAddFriend(const std::string& owner, const Friend& f) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    if (MateByCode(o, f.code)) return;
    Mate m;
    m.f = f;
    m.identity = frc::Sha256("test" + f.code);
    o.mates.push_back(m);
    sp->version++;
}

void TestAddReceived(const std::string& owner, const Request& r) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    for (const Request& q : o.received)
        if (q.who.code == r.who.code) return;
    o.received.push_back(r);
    sp->version++;
}

void TestAddSent(const std::string& owner, const Request& r) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    for (const Asking& q : o.sent)
        if (q.r.who.code == r.who.code) return;
    Asking a;
    a.r = r;
    o.sent.push_back(a);
    sp->version++;
}

void TestSetPicture(const std::string& hashHex, const std::string& bytes) {
    const std::string hash = hashHex.size() == 2 * kPicHash ? frc::Unhex(hashHex) : std::string();
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    // (Offline only: with a network, nothing gets among the pictures but what was fetched and checked.)
    if (!sp->offline || hash.size() != kPicHash || bytes.size() > kPicMaxBytes) return;
    if (bytes.empty()) sp->pics.erase(hash);
    else sp->pics[hash] = bytes;
    sp->version++;
}

void TestSetTrouble(const std::string& owner, const Trouble& t) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    o.cardTrouble = t.card;
    o.junk[InboxSalt(DayOf(UnixNow()), 0)] = t.inbox;
    sp->version++;
}

void SetTuning(const Tuning& t) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    sp->tune = t;
    sp->cv.notify_all();
}

void SetLog(std::function<void(const std::string&)> fn) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    sp->log = std::move(fn);
}

void UseMemoryNetwork() {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    sp->memory = true;
}

bool MemPut(const std::string& pub, const std::string& salt, const std::string& value, int64_t seq, const std::string& sig) {
    // As a BEP 44 node: a correctly signed value, and never under a lower number.
    if (value.size() > dht::kMaxValue || !frc::Ed25519Verify(pub, dht::SignBuffer(salt, seq, value), sig)) return false;
    std::lock_guard<std::mutex> lk(memM);
    MemItem& it = memStore[dht::Target(pub, salt)];
    if (!it.value.empty() && it.seq > seq) return false;
    if (!it.value.empty() && it.seq == seq) return true; // kept alive, not replaced
    it.value = value;
    it.seq = seq;
    return true;
}

void MemTrouble(const std::string& pub, const std::string& salt, double waitSeconds, bool fail) {
    std::lock_guard<std::mutex> lk(memM);
    if (waitSeconds <= 0 && !fail) {
        memHurdles.erase(dht::Target(pub, salt));
        return;
    }
    MemHurdle& h = memHurdles[dht::Target(pub, salt)];
    h.wait = waitSeconds;
    h.fail = fail;
}

bool MemGet(const std::string& pub, const std::string& salt, std::string& value, int64_t& seq) {
    std::lock_guard<std::mutex> lk(memM);
    auto it = memStore.find(dht::Target(pub, salt));
    if (it == memStore.end()) return false;
    value = it->second.value;
    seq = it->second.seq;
    return true;
}

bool TestPeek(const std::string& owner, const std::string& friendCode, std::string& key, std::string& place) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner* o = Find(*sp, owner);
    Mate* m = o ? MateByCode(*o, friendCode) : nullptr;
    if (!m || m->key.empty()) return false;
    key = m->key;
    place = m->place;
    return true;
}

void TestOwnPlace(const std::string& owner, std::string& key, std::string& place) {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    Owner& o = OwnerOf(*sp, owner);
    key = o.key;
    place = frc::Ed25519Public(o.seed);
}

Traffic Counters() {
    auto& sp = G();
    std::lock_guard<std::mutex> lk(sp->m);
    return sp->traffic;
}

} // namespace friends
