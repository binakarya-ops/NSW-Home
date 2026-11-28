// Friends: seeing when someone you are friends with is in NSW-Home too, what
// they are playing and their play time. There is no server: everything lives
// in the public BitTorrent DHT (fr_dht) as small signed values (BEP 44
// mutable items). Friendship is by request, as on the console: a code is
// looked up, a request is sent, the other person accepts or declines, and
// only an accepted request makes two people friends, both ways.
//
// What lives where (version 2; the formats are in friends.cpp):
//   - Each user has an identity key (Ed25519) that never leaves the data
//     folder, and the friend code is MADE from it (a slow hash of its public
//     half, cut to twelve digits): a card that names another identity cannot
//     pass as the code's owner without some 10^12 tries of a fifth of a
//     second each.
//   - The card: nickname, disc colour, identity, and the X25519 key requests
//     are sealed to. Stored at a place made from the code, so anyone who has
//     the code can read it, and also write over it; a card is only believed
//     when its identity makes the code. A card never carries a picture: who
//     only has the code sees the nickname and the disc.
//   - The inbox: four places a day, also made from the code, where requests
//     are left, each sealed to the card's X25519 key and signed by the
//     asker's identity. Nobody but the recipient can read one, nobody but the
//     asker can make one.
//   - Between two friends, a note in each direction at a place only the two
//     can work out (from their X25519 secret): "we are friends, here is my
//     status key and where my status is" or "this friendship is over".
//     Beside it, at the same keys, a message place in each direction
//     (invitations to play together; see SendMessage).
//   - The status: at a place made from a random key of the user's own,
//     sealed with a random status key; both are given only to accepted
//     friends and replaced (new key, new place) whenever a friend is removed.
//     At the same place, sealed with the same key, lie the pieces of the
//     user's profile picture (only for a user who agreed to show it: see
//     PictureWanted) and of the icons of the games the status lists.
//
// The module starts no network activity by itself: nothing is sent until
// sharing is on for a user (SetSharing) or a code is looked up (StartLookup),
// and the pages only do either after the user has agreed. (One thing is
// finished without either: empty pieces still to be written over a picture
// or icons a user took back, when the program was closed before they all
// were, are written at the next start, for up to three hours after they were
// asked for.)
//
// Everything here may be called from the menu's thread at any time; the
// network runs on a thread of the module's own.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace friends {

struct GameTime {
    std::string id; // title ID (16 hex digits) when the game has one
    std::string name;
    uint64_t seconds = 0;
};

enum State { InMenu = 0, Playing = 1, SignedOff = 2 };

// The small picture of a game a status lists (see "game icons" below): which
// game (its title ID, 16 hex digits), the icon's hash (kPicHash bytes) and its
// length in bytes.
struct IconRef {
    std::string id;
    std::string hash;
    uint32_t size = 0;
};

struct Status {
    std::string nick; // UTF-8
    int state = InMenu;
    std::string game, gameId; // while Playing
    int64_t time = 0;         // when it was written (Unix seconds, the writer's clock)
    uint64_t total = 0;       // play time over all games, seconds
    int colour = -1;          // index of the disc colour; -1: the user has a picture
    std::vector<GameTime> games; // most played first, as many as fit
    // Filled in by the module: one mark (6 bytes) per friend a message waits
    // for (see SendMessage); only that friend can tell which one is theirs.
    std::vector<std::string> wake;
    // Filled in by the module as well: the profile picture the user's friends
    // can fetch (see "the picture" below). `pic` is the picture's hash
    // (kPicHash bytes) or empty for none, `picSize` its length in bytes.
    // Whatever a caller of SetSelf puts here is dropped.
    std::string pic;
    uint32_t picSize = 0;
    // And the icons of games this status lists (the one being played, or one
    // of `games`) that friends can fetch, the most wanted first: filled in by
    // the module too, and whatever a caller of SetSelf puts here is dropped.
    // In a status that was read, every entry belongs to a game of that status
    // that has a title ID (`gameId` only while the state is Playing), no game
    // has two, and there are kIconMaxAnnounce at most.
    std::vector<IconRef> icons;
};

// What anyone who has a code can learn about its owner.
struct Card {
    std::string code;     // twelve digits
    std::string nick;     // UTF-8
    int colour = -1;
    std::string identity; // Ed25519 public key (32 bytes); the code is made from it
    std::string dh;       // X25519 public key (32 bytes) requests are sealed to
};

// The icon of a game a friend's status lists: the game's title ID (16 hex
// digits, small letters), the icon's name for PictureOf and WantPictures (its
// hash, 32 hex digits), and whether the module holds it (PictureOf answers
// with a picture of the length the status gives, kIconMaxBytes at most).
struct FriendIcon {
    std::string id;
    std::string pic;
    bool ready = false;
};

struct Friend {
    std::string code;
    Status st;            // nick and colour from the request until a status is read
    bool known = false;   // a status has been read
    int64_t seen = 0;     // when the friend was last known to be there (Unix seconds, our clock)
    int64_t since = 0;    // when the friendship began (our clock)
    // Filled in by the module: the picture to show for this friend, as the
    // name PictureOf takes (its hash, 32 hex digits), or empty for the disc.
    // Only ever a picture the module holds whole and has checked.
    std::string pic;
    // Filled in by the module as well: the icons their status announces, the
    // most wanted (by them) first, kIconMaxAnnounce at most, each of a game
    // of `st` (the one being played, or one of st.games) that has a title
    // ID. One that is not `ready` is fetched only when a page asks for it
    // (WantPictures). A game without an entry here has no icon to show.
    std::vector<FriendIcon> icons;
};

struct Request {
    Card who;
    int64_t time = 0; // sent at (the sender's clock)
    int64_t at = 0;   // received: when it arrived here; sent: when it was sent (our clock)
};

// A friend counts as present for this long after the last sign of life.
constexpr int64_t kOnlineSeconds = 15 * 60;
bool Online(const Friend& f, int64_t now);
int64_t UnixNow();
bool ValidCode(const std::string& code);

// ---- the item formats (also used by the tests) ------------------------------

// The code an identity makes: PBKDF2-SHA-256 of its public key, cut to twelve digits.
std::string CodeOf(const std::string& identity);
struct Keys {
    std::string seed, pub; // Ed25519: the card's and the inbox's places
    std::string seal;      // the card's encryption
};
Keys DeriveKeys(const std::string& code);
extern const char* const kCardSalt;
std::string InboxSalt(int64_t day, int slot);
constexpr int kInboxSlots = 4;
int64_t DayOf(int64_t unix);

// The card. `open` false: the owner has stopped sharing (nickname left out).
std::string SealCard(const Keys& k, const std::string& idSeed, const Card& c, bool open);
// False unless the value decrypts, is signed by the identity it names and, when
// `checkCode`, that identity makes `code` (a fifth of a second).
bool OpenCard(const Keys& k, const std::string& code, const std::string& value, Card& c, bool& open, bool checkCode = true);

// A request (kind 1) or the withdrawal of one (kind 2), sealed to the recipient.
struct Envelope {
    int kind = 0;
    Card from;
    int64_t time = 0;
};
std::string SealRequest(const Card& to, const std::string& fromSeed, const Envelope& e, const std::string& ephemeral);
// Decrypts and checks the signature; whether the identity makes the code it
// claims is left to the caller (it is slow).
bool OpenRequest(const std::string& myIdentity, const std::string& myDhSecret, const std::string& myDh, const std::string& value, Envelope& e);

// The note from one friend to the other.
struct Note {
    int state = 0;           // 1: friends; 0: the friendship is over
    int64_t gen = 0;         // which status key this is
    std::string key, place;  // status key; public key of the status's place
    int64_t time = 0;
};
struct PairKeys {
    std::string seed, pub, seal;
};
// Keys of the note `writer` leaves for the other one, from the two users' shared secret.
PairKeys PairKeysOf(const std::string& shared, const std::string& writer);
std::string SealNote(const PairKeys& k, const Note& n, const std::string& nonce);
bool OpenNote(const PairKeys& k, const std::string& value, Note& n);
extern const char* const kNoteSalt;

// The status, sealed with the status key. `moved`: this place is no longer
// written; the reader asks its note for the new one.
std::string SealStatus(const std::string& key, const Status& st, bool moved, const std::string& nonce);
bool OpenStatus(const std::string& key, const std::string& value, Status& st, bool& moved);
extern const char* const kStatusSalt;

// A message from one friend to the other (play-together invitations and their
// answers, netplay.h): at the same pair keys as the note, under a salt of its
// own, sealed with a key of its own made from the same pair secret. Only the
// two can read it (the seal) and only the two can write there (the place's
// signing key). What the body says is the caller's.
extern const char* const kMsgSalt;
std::string SealMessage(const PairKeys& k, const std::string& body, const std::string& nonce);
bool OpenMessage(const PairKeys& k, const std::string& value, std::string& body);
// The mark the writer's status carries while a message waits for its reader:
// different at every status (it depends on the status' time), and only
// someone who holds the pair's keys can tell it is theirs.
std::string WakeTag(const PairKeys& k, int64_t statusTime);

// ---- the picture (also used by the tests) -----------------------------------

// A profile picture travels as a small JPEG cut in pieces, each piece an item
// of its own at the status' place, sealed with the status key: whoever can
// read the status can read the picture, and nobody else. The status names the
// picture by its hash and length (keys "x" and "z" of its body).
constexpr size_t kPicHash = 16;        // bytes of the hash that names a picture
constexpr size_t kPicChunk = 750;      // picture bytes in one piece
constexpr int kPicMaxChunks = 8;       // pieces a reader fetches at most
constexpr size_t kPicMinBytes = 125;   // no JPEG of the accepted kind is shorter
constexpr size_t kPicMaxBytes = 6000;  // the longest picture a reader accepts
constexpr size_t kPicSendBytes = 4500; // the longest picture a writer sends (six pieces)
constexpr int kPicMinSide = 32, kPicMaxSide = 256; // pixels; pictures are square

// SHA-256 of the bytes, cut to kPicHash.
std::string PictureHash(const std::string& jpeg);
// How many pieces a picture of `size` bytes takes.
constexpr int PicChunks(size_t size) {
    return static_cast<int>((size + kPicChunk - 1) / kPicChunk);
}

// True only for the one kind of JPEG friends exchange, told from the bytes
// alone before any decoder sees them: kPicMinBytes to kPicMaxBytes long, from
// the start mark to the end mark with nothing after; first the JFIF header
// (so that every decoder takes the three components as brightness and two of
// colour), then before the image data only 8-bit quantization tables,
// Huffman tables, a restart interval and exactly one baseline frame (8 bits, square, kPicMinSide to
// kPicMaxSide, three components, colour at half or full resolution); exactly
// one scan over all three components, and nothing in its data but the image
// (and restart marks when an interval was given). Progressive and arithmetic
// pictures, metadata, comments, a second scan and every length that points
// past the end are refused.
bool PictureCheck(const std::string& jpeg);
// For the writer: the same picture without what PictureCheck refuses but an
// encoder may add (application segments, comments). False, and `out` empty,
// when what is left does not pass PictureCheck (a picture without a JFIF
// header among them), or when the input carries Adobe's mark of a picture in
// red, green and blue: without the mark it would be shown in wrong colours.
bool PictureCanon(const std::string& in, std::string& out);

// Where piece `index` (0 to kPicMaxChunks - 1) is stored: this salt, at the status' place.
std::string PicSalt(int index);
// One piece, sealed with the status key. The same piece seals to the same
// bytes, so it can be written again without anything changing. An all-zero
// hash with no data marks a place as holding no picture any more. Empty when
// the hash, the index or the length of the data is not as it must be.
std::string SealPicChunk(const std::string& key, const std::string& hash, int index, const std::string& data);
// False unless the value opens with the key and is piece `index` of the
// picture `hash`. `data` is at most kPicChunk bytes; whether it is as long as
// that piece has to be is the caller's to check.
bool OpenPicChunk(const std::string& key, const std::string& value, const std::string& hash, int index, std::string& data);

// ---- game icons (also used by the tests) --------------------------------------

// The icon of a game travels as a profile picture does: the same kind of JPEG
// (PictureCheck), cut in the same sealed pieces (SealPicChunk), at the status'
// place. Only games that have a console title ID get one: the picture of any
// other program may be an image its user chose. The status announces them in
// its key "y": one record of kIconRecord bytes per icon, the most wanted
// first: kIconKey bytes that tie it to a game of that same status, the
// icon's hash (kPicHash bytes) and its length (two bytes, high one first). A
// reader of before icons existed reads its keys by name and passes over it.
constexpr size_t kIconKey = 4;          // bytes that tie a record to a game of the same status
constexpr size_t kIconRecord = kIconKey + kPicHash + 2;
constexpr int kIconSend = 6;            // icons a writer announces at most
constexpr int kIconMaxAnnounce = 8;     // records a reader takes from one status
constexpr size_t kIconSendBytes = 3750; // the longest icon a writer sends (five pieces)
constexpr size_t kIconMaxBytes = 4500;  // the longest icon a reader fetches (six pieces)
// The bytes that stand for a game in a record: made from its title ID (16 hex
// digits, either case). Empty when `idHex` is not one: such a game has no icon.
std::string IconKey(const std::string& idHex);
// Where piece `index` of the icon `hash` is stored, at the status' place: a
// salt made from the hash under the status key, so that whoever holds the key
// and reads the hash in the status can work it out, and a node that stores
// the piece cannot tell which icon (and so which game) it is. Empty when the
// key, the hash or the index is not as it must be.
std::string IconSalt(const std::string& key, const std::string& hash, int index);

// ---- the service ----------------------------------------------------------

// `dataDir` (UTF-8) is where friends.dat lives. `offline` is for test runs:
// no thread, no network, nothing read from or written to disk.
void Init(const std::string& dataDir, bool offline);
// Writes "signing off" where a status was published, then stops. Waits a few
// seconds at most.
void Shutdown();

// Per NSW-Home user (`owner` is the user's id).
// The user's friend code (made, with the identity, on the first call: a fifth of a second).
std::string OwnCode(const std::string& owner);
bool Sharing(const std::string& owner);
void SetSharing(const std::string& owner, bool on);
std::vector<Friend> List(const std::string& owner);
// Ends the friendship for both: the other is told, and the status moves to a
// new key and place they do not have.
void Remove(const std::string& owner, const std::string& code);
// The disc colour the user chose (-1: a picture); remembered for the card and the status.
void SetColour(const std::string& owner, int colour);
int Colour(const std::string& owner, int fallback);

// Which text the user agreed to when sharing was turned on. Version 1 (and
// every friends.dat written before this was kept) names the nickname, the
// disc colour and the activity; version 2 names the profile picture as well.
// Kept per user in friends.dat; never below 1.
constexpr int kTermsVersion = 2;
int Terms(const std::string& owner);
void SetTerms(const std::string& owner, int version);
// The user's own switch for showing the picture to friends (off until turned on).
bool PictureOn(const std::string& owner);
void SetPictureOn(const std::string& owner, bool on);
// True only while the user shares, has agreed to terms that name the picture
// (kTermsVersion or later) and has the switch on. For any other user no byte
// of a picture and no hash of one leaves this PC: the module holds to that by
// itself, whatever it is handed; a page asks this to know whether making a
// picture is worth the work.
bool PictureWanted(const std::string& owner);
// Hands over the user's picture as its friends are to get it: a JPEG that
// passes PictureCheck, kPicSendBytes at most (PictureCanon makes an encoder's
// output fit). Empty: the user has none (a disc), and one sent before is
// taken back. False when the bytes are refused; nothing changes then, a
// picture handed over before stays the user's. The bytes are held in memory
// only, never in friends.dat, and are handed over again after every start.
//
// What goes out, and when (only ever while PictureWanted is true, the user
// has at least one friend and a status is set):
//   - A new picture's pieces are all stored first; only then does the status
//     name it. Until then the status goes on naming the one before.
//   - After a start, and after the status has moved to a new place (a friend
//     was removed), the status names the picture it named before at once and
//     the pieces are written right after: friends hold it already.
//   - Every piece is written again every Tuning::pictureSeconds.
//   - A page must call this once per start for every user who shares, with
//     the bytes or with none: the pieces cannot be kept alive without the
//     bytes. If nothing has been handed over Tuning::pictureWaitSeconds
//     after the module's thread started, the picture the status still names
//     from the run before is taken back as below.
//   - The moment the user stops sharing, turns the switch off, is back under
//     terms that do not name the picture or hands over no picture, the status
//     stops naming it: that status is written first, and then every place
//     that held a piece is written over with an empty one, each a few times
//     some minutes apart. (What a friend has already fetched stays with
//     them.)
//   - A write that carries a piece, or a status that names the picture, and
//     is on its way at that moment is stopped: nothing of it is sent from
//     then on. What cannot be taken back is a packet already handed to the
//     network (a write sends its packets within about a second, after the
//     seconds it takes to find the nodes) and what nodes already hold until
//     the empty piece reaches them or they drop it (a couple of hours).
//   - The "signing off" status written at exit still names the picture, so
//     that friends keep it while the user is away.
bool SetPicture(const std::string& owner, const std::string& jpeg);

// A friend's picture, by the name Friend::pic gives: a copy of its bytes, a
// JPEG that has passed PictureCheck (square, kPicMaxSide pixels at most,
// baseline, kPicMaxBytes at most). False when the module holds none by that
// name. From memory: this never reads the disk.
//
// How a friend's picture gets here (the module's thread does all of it; a
// user needs to have agreed to nothing to be shown their friends' pictures):
//   - A friend's status names a picture the module does not hold: its pieces
//     are read one at a time, and the picture is taken only if every piece
//     opens with that friend's status key as that piece of that picture, the
//     whole has the length and the hash the status gave, and PictureCheck
//     passes. Until then the friend is shown as before (the picture of
//     before, or the disc).
//   - A piece that is not there is asked for again after
//     Tuning::pictureRetrySeconds, then twice that, and so on (ninety times
//     that at most). A picture that arrived whole and was refused is not
//     fetched again.
//   - A friend's status names no picture: the disc at once.
//   - Pictures are kept in <data>/friendpics (one small file each) and read
//     from there at the next start. One that no friend is shown with any more
//     (the friend was removed, changed it or took it back) is deleted.
bool PictureOf(const std::string& name, std::string& bytes);

// The icons of the user's games, as its friends are to get them. Each entry
// is a game by its title ID (16 hex digits) and its icon as a JPEG that
// passes PictureCheck, kIconSendBytes at most (PictureCanon makes an
// encoder's output fit): the page makes them, the module encodes nothing.
// The list is in the order the games were last played, the latest first, and
// replaces the one handed over before; an empty list hands over none. An
// entry that is not as said, a game's second entry and a second game with the
// very same bytes are passed over; the first twelve good ones are held (in
// memory only, never in friends.dat). Returns how many were taken.
// The whole list goes in one call: a page that makes the icons one by one
// calls this when all are made, not after each (every call replaces the list,
// and friends would be told of one icon, then two, and so on).
//
// What goes out, and when: only ever while the user shares (nothing else is
// asked: what the user plays is what sharing shows friends), has at least one
// friend and a status is set. With nothing handed over nothing is sent.
//   - Which: the icon of the game being played first, then the others in the
//     order handed over; only of games the status lists (the one being
//     played, and those of Status::games that fit a status); kIconSend at
//     most. A program without a title ID never has an icon sent. "Fit" is
//     reckoned for the fullest status the user can have: with those icons,
//     the profile picture named (when the user may show one) and a message's
//     mark for every friend. An icon whose game would fall off that status
//     is not sent, and the next one handed over whose game stays takes its
//     turn; so a mark for a message never takes an icon away.
//   - An icon's pieces are all stored first, at places made from its hash
//     under the status key (IconSalt); only then does the status name it.
//     Each piece is written again every Tuning::iconSeconds.
//   - After a start the status goes on naming the icons it named before, and
//     their pieces are written again when they are due, once the icons are
//     handed over: a page calls this once per start for every user who
//     shares. If nothing is handed over Tuning::pictureWaitSeconds after the
//     module's thread started, the status stops naming them.
//   - After the status has moved to a new place (a friend was removed) it
//     goes on naming them, and the pieces are written there right after.
//   - An icon no longer among those sent (the game left the list, or its icon
//     changed) is no longer named, and its pieces are left to run out: a
//     place made from a hash the status does not give cannot be worked out.
//   - The moment the user stops sharing, the status stops naming every icon
//     (the "signed off" status written then names none), and every place that
//     may still hold a piece, also of an icon no longer sent, is written over
//     with an empty one, each a few times, as the picture's are. A piece, or
//     a status naming icons, on its way at that moment is stopped.
//   - The "signing off" status written at exit still names them.
struct IconOut {
    std::string id;   // title ID, 16 hex digits
    std::string jpeg; // the icon
};
int SetIcons(const std::string& owner, const std::vector<IconOut>& icons);

// Friends' game icons, the receiving side. Friend::icons says which icons a
// friend's status announces; none is fetched until a page asks for it here:
// each entry is a friend's code and an icon's name (FriendIcon::pic), the
// most wanted first; the list replaces the one given before (an empty one:
// nothing is wanted), and its first sixty-four good entries count. A page
// asks only for what it is about to draw and does not have by itself (a game
// the user owns too is drawn with the user's own picture, and never asked for).
//
// What happens then (the module's thread does all of it, for a user who
// shares; a user needs to have agreed to nothing more to be shown friends'
// icons):
//   - An icon is fetched only while it is asked for, that friend's status of
//     now lists it, and the module does not hold it: one piece at a time, the
//     most wanted first, a piece that is not there asked for again as a
//     profile picture's is (a read on its way gives way to a message to
//     write, see SendMessage). It is taken only if every piece opens with that
//     friend's status key as that piece of that icon, the whole has the
//     length and the hash the status gave, is kIconMaxBytes at most, and
//     passes PictureCheck. One that arrived whole and was refused is not
//     fetched from that friend again.
//   - From one friend at most kIconMaxAnnounce icons are begun at once, and
//     one more every Tuning::iconStartSeconds.
//   - Pictures are held by their content: an icon two friends announce is
//     fetched and kept once, and Friend::icons shows it ready for both.
//     PictureOf answers for an icon as for a profile picture, from memory.
//     A picture held by that name counts as the icon only when it is as long
//     as the status says.
//   - An icon stays (in memory and in <data>/friendpics) for as long as some
//     friend's status lists it, asked for or not, and for
//     Tuning::iconKeepSeconds after the last one did (the game left the
//     list, the friend was removed or stopped sharing): a game that is back
//     on a list within that time costs no read. Then it is deleted; so is,
//     at a start, one in the folder that no status lists. (A picture some
//     friend was shown with is not kept so: it goes at once.)
//   - What is held is never more than Tuning::pictureCacheBytes nor more
//     than Tuning::pictureCacheFiles pictures, in memory or in the folder:
//     before an icon that arrived is written there, icons are deleted until
//     it fits: those no status lists first, then those no page asks for (the
//     one that came first first), then those asked for, the least wanted
//     first, the one that arrived among them; never a profile picture a
//     friend is shown with. One dropped so is not fetched again until
//     something else has gone or the pages ask for something else.
// Version() goes up when an icon arrives or goes.
void WantPictures(const std::string& owner, const std::vector<std::pair<std::string, std::string>>& codeAndPic);

// The status of a user; published (while the user shares and has friends)
// whenever it changes and every ten minutes. `time` is filled in here.
void SetSelf(const std::string& owner, const Status& st);

// Looking a code up (its card). One at a time.
enum class Look { Idle, Busy, Found, NotFound, NoNetwork, Unverified };
void StartLookup(const std::string& code);
Look LookupState(Card* found = nullptr);
void CancelLookup();

// Requests.
enum class Sent { Sent, Already, Friends, Accepted, Failed };
Sent SendRequest(const std::string& owner, const Card& to);
std::vector<Request> Received(const std::string& owner);
std::vector<Request> Outgoing(const std::string& owner);
bool Accept(const std::string& owner, const std::string& code);
void Decline(const std::string& owner, const std::string& code);
void Withdraw(const std::string& owner, const std::string& code);

// Signs that someone who has the user's code is writing where they should not.
struct Trouble {
    bool card = false;  // another value lies over the user's card
    bool inbox = false; // the inbox holds values that are not requests to the user
};
Trouble Troubles(const std::string& owner);

// Messages to and from friends (the transport of netplay.h). Each friend has
// one place for each of the two: a new message replaces the one before.
// The status then carries a mark for that friend for a while (wakeSeconds),
// so their NSW-Home reads the message at its next reading of the status.
constexpr size_t kMaxMessage = 600;
// False when `code` is not a friend or the body is too long. Written at once
// (before notes, statuses and reads); a piece of a game's icon being written
// or read at that moment is stopped for it and done again afterwards.
bool SendMessage(const std::string& owner, const std::string& code, const std::string& body);
enum class MsgState { None, Writing, Stored, Failed };
MsgState MessageState(const std::string& owner, const std::string& code);
struct Message {
    std::string code;  // from whom
    std::string body;
    int64_t seq = 0;   // the place's number (only ever goes up)
    int64_t at = 0;    // when it was read here (our clock)
};
// The latest message from each friend who has left one (since this start).
std::vector<Message> Messages(const std::string& owner);
// While on, that friend's place is read every messageSeconds (an answer is
// awaited); off, only when their status carries the mark.
void Expect(const std::string& owner, const std::string& code, bool on);

// Read everything again now ("Actualizar"); a friends page is on screen (read more often).
void RefreshNow();
void Watching(bool on);
// Goes up whenever something the pages show has changed.
unsigned Version();
// True while friends' statuses are being read after RefreshNow.
bool Refreshing();

// ---- for tests ------------------------------------------------------------

// Offline mode: what the next lookup answers, and after how long.
void TestLookup(Look result, const Card& c, double seconds);
// Offline mode: made-up entries for the pages.
void TestAddFriend(const std::string& owner, const Friend& f);
void TestAddReceived(const std::string& owner, const Request& r);
void TestAddSent(const std::string& owner, const Request& r);
void TestSetTrouble(const std::string& owner, const Trouble& t);
// Offline mode: the bytes PictureOf answers for a name (32 hex digits), as
// they are, checked by nothing; empty takes them away. A made-up friend is
// shown with them when its Friend::pic is that name, and an icon of its
// status by that name counts as held.
void TestSetPicture(const std::string& name, const std::string& bytes);

struct Tuning {
    double pollSeconds = 60, watchSeconds = 30, republishSeconds = 600;
    double queriesPerSecond = 8;
    double inboxSeconds = 120;     // each inbox place read this often (one read every inboxSeconds / 4)
    double answerSeconds = 60;     // a request just sent: how often the answer is looked for (it slows down later)
    double noteSeconds = 1800;     // a friend's note read again (sooner when their status says it moved)
    double noteWriteSeconds = 7200;// our note to each friend written again
    double cardSeconds = 900;      // the own card looked at (someone else's over it is noticed) and kept alive
    double resendSeconds = 1800;   // a request still waiting written again
    double messageSeconds = 4;     // a friend's message place read this often while an answer is awaited
    double wakeSeconds = 900;      // how long the status carries the mark of a message written
    double pictureSeconds = 1800;  // each piece of the own picture written again
    double pictureWaitSeconds = 600;   // after a start: how long the status goes on naming the picture of before while nothing hands its bytes over
    double pictureRetrySeconds = 20;   // a piece of a friend's picture that was not there: asked for again (then twice as long, and so on)
    double pictureChangeSeconds = 600; // after a friend's picture was begun to be fetched, another one of theirs is not begun for this long
    double iconSeconds = 3600;     // each piece of the own games' icons written again
    double iconStartSeconds = 450; // from one friend, after eight icons begun at once, one more is begun this often (0: no limit)
    size_t pictureCacheBytes = 16u << 20; // friends' pictures and icons held at most, in bytes (profile pictures are never dropped for it)
    size_t pictureCacheFiles = 4096;      // and in number (4096 at most, whatever is set here)
    double iconKeepSeconds = 7200; // a friend's icon no status lists any more is kept this long (0: dropped at once)
};
void SetTuning(const Tuning& t);
// One line per network operation, from the module's thread.
void SetLog(std::function<void(const std::string&)> fn);
// Before Init: a network inside this process instead of the DHT (the unit
// tests run several users of one module against it), and what is stored there.
void UseMemoryNetwork();
bool MemPut(const std::string& pub, const std::string& salt, const std::string& value, int64_t seq, const std::string& sig);
bool MemGet(const std::string& pub, const std::string& salt, std::string& value, int64_t& seq);
// What the module's own writes to one place of that network run into from
// now on: each takes `waitSeconds` before anything is stored (as finding the
// nodes does on the DHT) and is given up if the operation is stopped
// meanwhile; with `fail` it reaches no node. Zero and false: as before.
void MemTrouble(const std::string& pub, const std::string& salt, double waitSeconds, bool fail);
// What a user holds: the status key and place it got from a friend's note
// (false: none yet), and its own of now.
bool TestPeek(const std::string& owner, const std::string& friendCode, std::string& key, std::string& place);
void TestOwnPlace(const std::string& owner, std::string& key, std::string& place);
// Traffic so far (operations, packets) for the tests' report.
struct Traffic {
    uint64_t gets = 0, puts = 0, packetsOut = 0, packetsIn = 0, bytesOut = 0, bytesIn = 0;
};
Traffic Counters();

} // namespace friends
