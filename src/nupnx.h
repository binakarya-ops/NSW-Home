// Reader for two containers of already decrypted dumps: NUP (.nup, "NUP\x01") and NX
// (.nx, "NXAR"). One such file can hold a game, its updates and its DLC, for the first or the
// second console; the emulator that opens it loads all of them itself. Neither needs keys:
// title, publisher, icon and version are stored in the clear, never compressed.
//
// Written from the two specifications (github.com/a55uka/nup SPEC.md, 1.0-draft;
// github.com/fab918/nxformat docs/SPEC.md, release 1.0.4, header versions (0,2) and (0,3)).
// Tried with made-up files only (tools/nupnx_test.sh), never with a real dump.
//
// Portable C++17: the standard library, plus nsw.h for the numbering of languages. Every offset
// and size comes from the file and is checked against its length before it is used; at most two
// NUP metadata blocks of 16 MiB, or the NX Catalog (16 MiB), plus one icon are held at once,
// whatever the file says, and a NUP table of contents over 128 MiB is not read through. A file
// that cannot be read gives false, never an exception.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "nsw.h"

namespace nupnx {

// What a file is. The values are the kinds nsw::Title::packed, Game::packed and
// content::Dump::packed carry for these files, after the two kinds of compressed dump (1, 2).
enum Format { kNone = 0, kNup = 3, kNx = 4 };

// A name that ends in .nup or .nx, in any case. A name says nothing for sure (".nx" is used by
// other things): Sniff decides.
bool IsName(const std::wstring& name);
// By the file's first bytes, whatever its name: "NUP" at 0; "NXAR" at 0 or at 4096 (an NX file
// has its header twice, and the first copy may be the damaged one). kNone for anything else and
// for a file that cannot be opened. Never throws.
int Sniff(const std::wstring& file);

// One of the things inside: the game, an update of it, or a DLC.
struct Package {
    int kind = 0;           // 0 game, 1 update, 2 DLC
    uint64_t id = 0;        // its title id (a DLC's own; 0 when the file does not give it)
    uint32_t version = 0;   // the number the dump gave, as it is
    std::wstring display;   // "1.2.0" when the file has it for this package
    // An update the game starts from with no base in the file (issue #27), as Lichii boots it:
    // a NUP update with an ExeFS of its own (the packer drops an empty base/ and marks such
    // updates standalone_update), an NX update or standalone-update snapshot of a primary
    // program (every NX snapshot is a complete view of the game, its §8).
    bool standalone = false;
};

struct Info {
    int format = kNone;
    int platform = 0;       // 0 not said (NUP never says), 1 the first console, 2 the second
    uint64_t id = 0;        // the game's title id
    bool base = false, updates = false, dlc = false;  // what it holds
    bool shifted = false;   // NUP: metadata numbered one too low (a packer's fault), read right
    std::vector<Package> packages;
};

// Reads the file. `languages`: as nsw::ReadTitle takes them, the menu's first. Fills `out` the
// way nsw::ReadTitle does (titleId, name, publisher, version, icon, all, iconLangs, iconLang,
// and packed = the format), so the library treats the game like any other:
//   name       the title in the menu's language when the file has one, else its default title,
//              else its NACP's, else the name of the dump it was made from; empty when the file
//              has none of these (the caller then uses the file's name)
//   all        every language the file has a title for; when it also has a default title, the
//              languages without one of their own carry the default
//   icon       JPEG or PNG bytes; iconLangs as `all`
//   version    the display version the file carries for its newest content
// Error codes: FILE_ERROR, BAD_FORMAT, UNSUPPORTED (a version of the format this does not
// know), INTERNAL. Never throws.
bool Read(const std::wstring& file, const std::vector<int>& languages, nsw::Title& out, Info& info, std::string& err);

// The two checks the formats rest on (SHA-256, FIPS 180-4; CRC-32C, the Castagnoli polynomial
// reflected, as NX's header has it), for the tools that write test files.
void Sha256(const uint8_t* data, size_t size, uint8_t out[32]);
uint32_t Crc32c(const uint8_t* data, size_t size);

}  // namespace nupnx
