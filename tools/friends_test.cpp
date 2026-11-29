// Checks the friends module's building blocks against published vectors and
// its own item format, without any network:
//   SHA-1 / SHA-256 / SHA-512   FIPS 180-4 examples (and the million-'a' ones)
//   HMAC-SHA-256                RFC 4231, cases 1 and 2
//   PBKDF2-HMAC-SHA-256         the "password"/"salt" vectors (1, 2, 4096 rounds)
//   ChaCha20                    RFC 8439, 2.4.2
//   Ed25519                     RFC 8032, 7.1 (tests 1, 2, 3 and SHA(abc))
//   X25519                      RFC 7748, 5.2 (both vectors, 1 and 1000 iterations) and 6.1
//   HKDF-SHA-256                RFC 5869, A.1 and A.3
//   BEP 44                      the specification's two mutable-item examples
//   bencoding; the card, request, note and status formats and their forgeries;
//   the picture: its two keys in the status (and what a reader of before
//   pictures makes of them), its pieces, and which bytes pass as a picture
//   (real JPEG files in friends_test_pics.h, and hostile ones made from them);
//   and the whole protocol between several users of one module over a network
//   inside the process: request, accept, both see each other, removal,
//   decline, withdrawal, two requests at once, someone who only has the code,
//   and a version 1 friends.dat;
//   the terms a user agreed to and the picture switch, kept in friends.dat
//   across starts (the program runs itself again for each start), and that
//   nothing about a picture goes out with the status;
//   a friend's picture arriving: the same bytes, the one before kept until
//   the new one is whole, pieces written over, a picture that is refused, the
//   files in friendpics and their removal;
//   game icons: the status' key for them and its bytes at the largest list
//   of games, what readers of before make of it, hostile values of it; the
//   sender (which six, pieces before the status, keep-alive, sharing off,
//   a friend removed, the next starts) and the receiver (nothing fetched
//   unasked, the same icon from two friends, pieces that are not what they
//   must be, a friend who lists many, the folder's size).
//
// Build and run: tools\build_friends.bat   (or, anywhere:
//   g++ -std=c++17 -Wall -Wextra -O2 tools/friends_test.cpp src/fr_crypto.cpp src/fr_dht.cpp src/fr_net.cpp src/friends.cpp -lpthread)
#define _CRT_SECURE_NO_WARNINGS // (fopen and getenv: a test, not the program)
#include "../src/fr_bencode.h"
#include "../src/fr_crypto.h"
#include "../src/fr_dht.h"
#include "../src/friends.h"
#include "friends_test_pics.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <initializer_list>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

int passed = 0, failed = 0;

void Check(bool ok, const std::string& what) {
    if (ok) passed++;
    else {
        failed++;
        printf("  FAIL  %s\n", what.c_str());
    }
}
void Eq(const std::string& got, const std::string& want, const std::string& what) {
    Check(got == want, what + "\n        got  " + got + "\n        want " + want);
}
std::string H(const std::string& hex) {
    return frc::Unhex(hex);
}

// The random bytes every seed, key and nonce is made of. A generator that
// answers with zeros (a processor's own, on some processors, with every core
// asking) gave users the same places: no word of zeros among 64 000, asked
// for 32 bytes at a time by eight threads at once. (One by chance: 1 in 67 000.)
void Random() {
    std::vector<int> zeros(8, 0), shorts(8, 0);
    std::vector<std::thread> threads;
    for (size_t t = 0; t < zeros.size(); t++)
        threads.emplace_back([&zeros, &shorts, t] {
            for (int i = 0; i < 1000; i++) {
                const std::string r = frc::RandomBytes(32);
                if (r.size() != 32) shorts[t]++;
                for (size_t at = 0; at + 4 <= r.size(); at += 4) zeros[t] += r.compare(at, 4, std::string(4, '\0')) == 0 ? 1 : 0;
            }
        });
    for (auto& th : threads) th.join();
    int z = 0, s = 0;
    for (size_t t = 0; t < zeros.size(); t++) z += zeros[t], s += shorts[t];
    Check(s == 0 && z == 0, "random: 8000 seeds asked for by eight threads at once hold no word of zeros (" + std::to_string(z) + ")");
    Check(frc::RandomBytes(0).empty() && frc::RandomBytes(5).size() == 5 && frc::RandomBytes(32) != frc::RandomBytes(32), "random: as many bytes as asked for, never the same twice");
}

void Hashes() {
    using namespace frc;
    const std::string m448 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    const std::string m896 = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    const std::string million(1000000, 'a');
    Eq(Hex(Sha1("abc")), "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA-1 abc");
    Eq(Hex(Sha1("")), "da39a3ee5e6b4b0d3255bfef95601890afd80709", "SHA-1 empty");
    Eq(Hex(Sha1(m448)), "84983e441c3bd26ebaae4aa1f95129e5e54670f1", "SHA-1 448 bits");
    Eq(Hex(Sha1(million)), "34aa973cd4c4daa4f61eeb2bdbad27316534016f", "SHA-1 million a");
    Eq(Hex(Sha256("abc")), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 abc");
    Eq(Hex(Sha256("")), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "SHA-256 empty");
    Eq(Hex(Sha256(m448)), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "SHA-256 448 bits");
    Eq(Hex(Sha256(million)), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", "SHA-256 million a");
    Eq(Hex(Sha512("abc")),
       "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
       "SHA-512 abc");
    Eq(Hex(Sha512("")),
       "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e",
       "SHA-512 empty");
    Eq(Hex(Sha512(m896)),
       "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909",
       "SHA-512 896 bits");
    Eq(Hex(Sha512(million)),
       "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973ebde0ff244877ea60a4cb0432ce577c31beb009c5c2c49aa2e4eadb217ad8cc09b",
       "SHA-512 million a");

    Eq(Hex(HmacSha256(std::string(20, '\x0b'), "Hi There")), "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7",
       "HMAC-SHA-256 RFC 4231 case 1");
    Eq(Hex(HmacSha256("Jefe", "what do ya want for nothing?")), "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
       "HMAC-SHA-256 RFC 4231 case 2");
    Eq(Hex(Pbkdf2Sha256("password", "salt", 1)), "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b", "PBKDF2 1 round");
    Eq(Hex(Pbkdf2Sha256("password", "salt", 2)), "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43", "PBKDF2 2 rounds");
    Eq(Hex(Pbkdf2Sha256("password", "salt", 4096)), "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a", "PBKDF2 4096 rounds");
}

void Cipher() {
    using namespace frc;
    std::string key = H("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    std::string nonce = H("000000000000004a00000000");
    std::string text = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    std::string want = "6e2e359a2568f98041ba0728dd0d6981e97e7aec1d4360c20a27afccfd9fae0bf91b65c5524733ab8f593dabcd62b3571639d624e65152ab"
                       "8f530c359f0861d807ca0dbf500d6a6156a38e088a22b65e52bc514d16ccf806818ce91ab77937365af90bbf74a35be6b40b8eedf2785e42"
                       "874d";
    Eq(Hex(ChaCha20(key, nonce, 1, text)), want, "ChaCha20 RFC 8439 2.4.2");
    Eq(ChaCha20(key, nonce, 1, ChaCha20(key, nonce, 1, text)), text, "ChaCha20 back again");
}

void Signatures() {
    using namespace frc;
    struct V {
        const char *seed, *pub, *msg, *sig;
    } v[] = {
        {"9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
         "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"},
        {"4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb", "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
         "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"},
        {"c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7", "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
         "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"},
        {"833fe62409237b9d62ec77587520911e9a759cec1d19755b7da901b96dca3d42", "ec172b93ad5e563bf4932c70e1245034c35467ef2efd4d64ebf819683467e2bf",
         "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
         "dc2a4459e7369633a52b1bf277839a00201009a3efbf3ecb69bea2186c26b58909351fc9ac90b3ecfdfbc7c66431e0303dca179c138ac17ad9bef1177331a704"},
    };
    int n = 0;
    for (const V& t : v) {
        std::string name = "Ed25519 RFC 8032 vector " + std::to_string(++n);
        std::string seed = H(t.seed), pub = H(t.pub), msg = H(t.msg), sig = H(t.sig);
        Eq(Hex(Ed25519Public(seed)), t.pub, name + " public key");
        Eq(Hex(Ed25519Sign(seed, pub, msg)), t.sig, name + " signature");
        Check(Ed25519Verify(pub, msg, sig), name + " verifies");
        Check(!Ed25519Verify(pub, msg + "x", sig), name + " other message refused");
        std::string bad = sig;
        bad[10] ^= 1;
        Check(!Ed25519Verify(pub, msg, bad), name + " changed R refused");
        bad = sig;
        bad[40] ^= 1;
        Check(!Ed25519Verify(pub, msg, bad), name + " changed S refused");
        bad = pub;
        bad[3] ^= 4;
        Check(!Ed25519Verify(bad, msg, sig), name + " other key refused");
    }
    // S + L is the same point but not a canonical signature.
    {
        std::string pub = H(v[0].pub), sig = H(v[0].sig);
        static const unsigned char L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
                                            0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0x10};
        unsigned carry = 0;
        for (int i = 0; i < 32; i++) {
            unsigned sum = static_cast<unsigned char>(sig[32 + i]) + L[i] + carry;
            sig[32 + i] = static_cast<char>(sum & 255);
            carry = sum >> 8;
        }
        Check(!Ed25519Verify(pub, "", sig), "Ed25519 S + L refused");
    }
}

void Bep44() {
    // The examples of BEP 44 ("Test vectors", mutable items).
    std::string pub = H("77ff84905a91936367c01360803104f92432fcd904a43511876df5cdf3e7e548");
    std::string value = "Hello World!";
    Eq(dht::SignBuffer("", 1, value), "3:seqi1e1:v12:Hello World!", "BEP 44 buffer without salt");
    Eq(dht::SignBuffer("foobar", 1, value), "4:salt6:foobar3:seqi1e1:v12:Hello World!", "BEP 44 buffer with salt");
    Eq(frc::Hex(dht::Target(pub, "")), "4a533d47ec9c7d95b1ad75f576cffc641853b750", "BEP 44 target without salt");
    Eq(frc::Hex(dht::Target(pub, "foobar")), "411eba73b6f087ca51a3795d9c8c938d365e32c1", "BEP 44 target with salt");
    const char* sigPlain = "305ac8aeb6c9c151fa120f120ea2cfb923564e11552d06a5d856091e5e853cff1260d3f39e4999684aa92eb73ffd136e6f4f3ecbfda0ce53a1608ecd7ae21f01";
    const char* sigSalt = "6834284b6b24c3204eb2fea824d82f88883a3d95e8b4a21b8c0ded553d17d17ddf9a8a7104b1258f30bed3787e6cb896fca78c58f8e03b5f18f14951a87d9a08";
    Check(frc::Ed25519Verify(pub, dht::SignBuffer("", 1, value), H(sigPlain)), "BEP 44 signature without salt verifies");
    Check(frc::Ed25519Verify(pub, dht::SignBuffer("foobar", 1, value), H(sigSalt)), "BEP 44 signature with salt verifies");
    Check(!frc::Ed25519Verify(pub, dht::SignBuffer("foobar", 2, value), H(sigSalt)), "BEP 44 signature refused for another sequence number");
}

void Bencode() {
    ben::Val d = ben::Val::MakeDict();
    d.Set("y", "q").Set("t", "aa").Set("q", "ping");
    ben::Val a = ben::Val::MakeDict();
    a.Set("id", "abcdefghij0123456789");
    d.Set("a", a);
    Eq(ben::Encode(d), "d1:ad2:id20:abcdefghij0123456789e1:q4:ping1:t2:aa1:y1:qe", "bencode: BEP 5's ping, keys sorted");
    ben::Val back;
    Check(ben::Decode("d1:ad2:id20:abcdefghij0123456789e1:q4:ping1:t2:aa1:y1:qe", back), "bencode: decodes");
    Eq(back.Str_("q"), "ping", "bencode: string read back");
    Check(back.Get("a") && back.Get("a")->Str_("id") == "abcdefghij0123456789", "bencode: nested dictionary");
    ben::Val l;
    std::string bin("li-42ei0e3:\0\1\2lee", 17);
    Check(ben::Decode(bin, l) && l.list.size() == 4 && l.list[0].i == -42 && l.list[2].s == std::string("\0\1\2", 3), "bencode: list, negative, binary");
    Check(l.list[2].rawBegin == 9 && l.list[2].rawEnd == 14, "bencode: where a value stood");
    Eq(ben::Encode(l), bin, "bencode: encodes back to the same bytes");
    for (const char* bad : {"", "i12", "ie", "i-e", "i1x2e", "5:abc", "l", "d1:a", "di1e1:ae", "x", "i99999999999999999999999e", "1:ab", "d1:a1:bee"})
        Check(!ben::Decode(bad, l), std::string("bencode: refuses \"") + bad + "\"");
    std::string deep(100, 'l');
    deep += std::string(100, 'e');
    Check(!ben::Decode(deep, l), "bencode: refuses 100 nested lists");
}

void KeyAgreement() {
    using namespace frc;
    // RFC 7748, 5.2.
    Eq(Hex(X25519(H("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4"),
                  H("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c"))),
       "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552", "X25519 RFC 7748 5.2 vector 1");
    Eq(Hex(X25519(H("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d"),
                  H("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493"))),
       "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957", "X25519 RFC 7748 5.2 vector 2 (top bit of u set)");
    {
        std::string k = H("0900000000000000000000000000000000000000000000000000000000000000"), u = k;
        for (int i = 1; i <= 1000; i++) {
            std::string r = X25519(k, u);
            u = k;
            k = r;
            if (i == 1) Eq(Hex(k), "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079", "X25519 RFC 7748 5.2 one iteration");
        }
        Eq(Hex(k), "684cf59ba83309552800ef566f2f4d3c1c3887c49360e3875f2eb94d99532c51", "X25519 RFC 7748 5.2 1000 iterations");
    }
    // RFC 7748, 6.1.
    std::string a = H("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    std::string b = H("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    Eq(Hex(X25519Base(a)), "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", "X25519 RFC 7748 6.1 Alice's public key");
    Eq(Hex(X25519Base(b)), "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", "X25519 RFC 7748 6.1 Bob's public key");
    Eq(Hex(X25519(a, X25519Base(b))), "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", "X25519 RFC 7748 6.1 shared secret (Alice)");
    Eq(Hex(X25519(b, X25519Base(a))), "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", "X25519 RFC 7748 6.1 shared secret (Bob)");
    Eq(Hex(X25519(a, std::string(32, '\0'))), std::string(64, '0'), "X25519 with the zero point gives zero (refused by the module)");

    // RFC 5869, A.1 and A.3.
    Eq(Hex(Hkdf(H("000102030405060708090a0b0c"), std::string(22, '\x0b'), H("f0f1f2f3f4f5f6f7f8f9"), 42)),
       "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865", "HKDF RFC 5869 A.1");
    Eq(Hex(Hkdf("", std::string(22, '\x0b'), "", 42)),
       "8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8", "HKDF RFC 5869 A.3 (no salt, no info)");
    Check(SameBytes("abc", "abc") && !SameBytes("abc", "abd") && !SameBytes("abc", "ab"), "bytes compared");
}

// The module's sealing spelled out again (encrypt-then-MAC: ChaCha20, then
// HMAC-SHA-256 cut to 16 bytes, keys by HKDF), to build forgeries with.
std::string SealLike(const std::string& material, const char* label, const std::string& nonce, const std::string& plain) {
    std::string k = frc::Hkdf("", material, std::string("dockside-v2 ") + label, 64);
    std::string ct = frc::ChaCha20(k.substr(0, 32), nonce, 1, plain);
    return nonce + ct + frc::HmacSha256(k.substr(32), nonce + ct).substr(0, 16);
}
std::string UnsealLike(const std::string& material, const char* label, const std::string& sealed) {
    std::string k = frc::Hkdf("", material, std::string("dockside-v2 ") + label, 64);
    return frc::ChaCha20(k.substr(0, 32), sealed.substr(0, 12), 1, sealed.substr(12, sealed.size() - 28));
}

struct Person {
    std::string seed, pub, dhSecret, dh, code;
    friends::Card card;
};
Person MakePerson(const std::string& name, const std::string& nick, int colour) {
    Person p;
    p.seed = frc::Sha256("identity " + name);
    p.pub = frc::Ed25519Public(p.seed);
    p.dhSecret = frc::Sha256("dh " + name);
    p.dh = frc::X25519Base(p.dhSecret);
    p.code = friends::CodeOf(p.pub);
    p.card.code = p.code;
    p.card.nick = nick;
    p.card.colour = colour;
    p.card.identity = p.pub;
    p.card.dh = p.dh;
    return p;
}

void Formats() {
    using namespace friends;
    Check(ValidCode("123456789012") && !ValidCode("12345678901") && !ValidCode("12345678901a"), "friend code: twelve digits");
    auto t0 = std::chrono::steady_clock::now();
    Person A = MakePerson("A", "Prueba A", 3);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("  an identity's code took %.0f ms\n", ms);
    Person B = MakePerson("B", "Prueba B", 5), C = MakePerson("C", "Prueba C", 1), X = MakePerson("X", "Impostor", 3);
    Check(ValidCode(A.code) && A.code == CodeOf(A.pub) && A.code != B.code, "code: twelve digits, made from the identity, one per identity");
    t0 = std::chrono::steady_clock::now();
    Keys kA = DeriveKeys(A.code);
    ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("  a code's keys took %.0f ms\n", ms);
    Keys kB = DeriveKeys(B.code);
    Check(kA.pub.size() == 32 && kA.pub != kB.pub && kA.seal != kB.seal && DeriveKeys(A.code).pub == kA.pub, "keys: one set per code");
    Check(InboxSalt(20000, 3) == "rq20000.3" && DayOf(86399) == 0 && DayOf(86400) == 1, "inbox: four places a day");

    // ---- the card
    std::string card = SealCard(kA, A.seed, A.card, true);
    Card got;
    bool open = false;
    Check(OpenCard(kA, A.code, card, got, open) && open && got.nick == "Prueba A" && got.colour == 3 && got.identity == A.pub &&
              got.dh == A.dh && got.code == A.code,
          "card: opens with the code, every field back");
    Check(SealCard(kA, A.seed, A.card, true) == card, "card: the same card seals to the same bytes (kept alive without a visible change)");
    Check(card.find("Prueba") == std::string::npos && card.find(A.pub) == std::string::npos, "card: nothing readable without the code");
    Check(!OpenCard(kB, B.code, card, got, open), "card: does not open under another code");
    std::string closed = SealCard(kA, A.seed, A.card, false);
    Check(OpenCard(kA, A.code, closed, got, open) && !open && got.nick.empty(), "card: closed (sharing off) carries no nickname");
    for (size_t at : {size_t{0}, size_t{5}, size_t{40}, card.size() - 1}) {
        std::string bad = card;
        bad[at] ^= 0x10;
        Check(!OpenCard(kA, A.code, bad, got, open), "card: byte " + std::to_string(at) + " changed is refused");
    }
    // Someone with A's code writes a card of their own in its place.
    Card fake = X.card;
    fake.code = A.code;
    std::string forged = SealCard(kA, X.seed, fake, true);
    Check(OpenCard(kA, A.code, forged, got, open, false) && got.identity == X.pub, "forged card: opens (they have the code) and names their identity...");
    Check(!OpenCard(kA, A.code, forged, got, open), "forged card: ...which does not make the code: refused");
    {
        // ...nor can they name A's identity: the signature is not A's.
        std::string plain = UnsealLike(kA.seal, "card", forged.substr(1));
        plain.replace(0, 32, A.pub);
        std::string claimed = std::string(1, 2) + SealLike(kA.seal, "card", forged.substr(1, 12), plain);
        Check(!OpenCard(kA, A.code, claimed, got, open), "forged card: A's identity with another's signature is refused");
    }

    // ---- requests
    Envelope e;
    e.kind = 1;
    e.from = A.card;
    e.time = 1790000000;
    std::string req = SealRequest(B.card, A.seed, e, frc::Sha256("ephemeral 1"));
    Envelope out;
    Check(OpenRequest(B.pub, B.dhSecret, B.dh, req, out) && out.kind == 1 && out.from.code == A.code && out.from.nick == "Prueba A" &&
              out.from.colour == 3 && out.from.identity == A.pub && out.from.dh == A.dh && out.time == e.time,
          "request: the recipient opens it, every field back");
    Check(CodeOf(out.from.identity) == out.from.code, "request: the asker's identity makes the code it gives");
    Check(req.size() <= 800, "request: at most 800 bytes (" + std::to_string(req.size()) + ")");
    Check(req.find("Prueba") == std::string::npos && req.find(A.pub) == std::string::npos && req.find(A.code) == std::string::npos &&
              req.find(A.dh) == std::string::npos,
          "request: says nothing of who sent it to anyone else");
    Check(SealRequest(B.card, A.seed, e, frc::Sha256("ephemeral 2")) != req, "request: two copies do not look alike");
    // A third party who has B's code (and so B's card and inbox keys) cannot read it.
    Check(!OpenRequest(X.pub, X.dhSecret, X.dh, req, out), "request: someone with the recipient's code cannot open it");
    Check(!OpenRequest(B.pub, X.dhSecret, B.dh, req, out), "request: nor with the recipient's public keys and another secret");
    for (size_t at : {size_t{0}, size_t{10}, size_t{40}, size_t{90}, req.size() - 1}) {
        std::string bad = req;
        bad[at] ^= 0x04;
        Check(!OpenRequest(B.pub, B.dhSecret, B.dh, bad, out), "request: byte " + std::to_string(at) + " changed is refused");
    }
    // A third party makes a request "from A": A's identity, their own signature.
    {
        ben::Val d = ben::Val::MakeDict();
        d.Set("v", 2).Set("k", 1).Set("c", A.code).Set("x", X.dh).Set("t", int64_t{1790000000}).Set("n", "Prueba A").Set("o", 3);
        std::string body = ben::Encode(d);
        std::string plain = A.pub + frc::Ed25519Sign(X.seed, X.pub, "dockside-request-v2" + B.pub + body) + body;
        std::string eph = frc::Sha256("ephemeral 3"), ePub = frc::X25519Base(eph), ss = frc::X25519(eph, B.dh);
        std::string v = std::string(1, 2) + ePub + SealLike(frc::Sha256(ss + ePub + B.dh), "request", std::string(12, '\0'), plain);
        Check(!OpenRequest(B.pub, B.dhSecret, B.dh, v, out), "forged request: A's identity without A's key is refused");
    }
    // Their own identity with A's code: it opens, but the identity does not make the code.
    {
        Envelope x = e;
        x.from = X.card;
        x.from.code = A.code;
        std::string v = SealRequest(B.card, X.seed, x, frc::Sha256("ephemeral 4"));
        Check(OpenRequest(B.pub, B.dhSecret, B.dh, v, out) && CodeOf(out.from.identity) != out.from.code,
              "forged request: another identity under A's code is told apart by the code");
    }
    // B passes A's request on to C (or a node replays it there): signed for B only.
    {
        std::string ePub = req.substr(1, 32), ss = frc::X25519(B.dhSecret, ePub);
        std::string plain = UnsealLike(frc::Sha256(ss + ePub + B.dh), "request", req.substr(33));
        std::string eph = frc::Sha256("ephemeral 5"), ePub2 = frc::X25519Base(eph), ss2 = frc::X25519(eph, C.dh);
        std::string v = std::string(1, 2) + ePub2 + SealLike(frc::Sha256(ss2 + ePub2 + C.dh), "request", std::string(12, '\0'), plain);
        Check(!OpenRequest(C.pub, C.dhSecret, C.dh, v, out), "forged request: one meant for B does not pass for C");
    }
    e.kind = 2;
    std::string wd = SealRequest(B.card, A.seed, e, frc::Sha256("ephemeral 6"));
    Check(OpenRequest(B.pub, B.dhSecret, B.dh, wd, out) && out.kind == 2 && out.from.identity == A.pub, "withdrawal: opens, signed by the asker");

    // ---- notes between two friends
    std::string sAB = frc::X25519(A.dhSecret, B.dh), sBA = frc::X25519(B.dhSecret, A.dh);
    Check(sAB == sBA && sAB.size() == 32, "note: both ends work out the same secret");
    PairKeys ab = PairKeysOf(sAB, A.pub), ba = PairKeysOf(sAB, B.pub);
    Check(ab.pub != ba.pub && ab.seal != ba.seal, "note: one place each way");
    Note n;
    n.state = 1;
    n.gen = 4;
    n.key = frc::Sha256("status key");
    n.place = frc::Sha256("status place");
    n.time = 1790000000;
    std::string note = SealNote(ab, n, H("0102030405060708090a0b0c"));
    Note nb;
    Check(OpenNote(ab, note, nb) && nb.state == 1 && nb.gen == 4 && nb.key == n.key && nb.place == n.place, "note: opens, every field back");
    Check(!OpenNote(ba, note, nb), "note: not with the other direction's keys");
    PairKeys xa = PairKeysOf(frc::X25519(X.dhSecret, A.dh), B.pub);
    Check(xa.pub != ba.pub && !OpenNote(xa, note, nb), "note: a stranger works out another place and cannot open it");
    Note over;
    over.state = 0;
    Check(OpenNote(ab, SealNote(ab, over, H("0102030405060708090a0b0d")), nb) && nb.state == 0 && nb.key.empty(), "note: 'over' carries no key");

    // ---- the status
    Status st;
    st.nick = "Prueba A";
    st.state = Playing;
    st.game = "Juego de ejemplo: edici\xC3\xB3n \xC3\xB1";
    st.gameId = "0100abcdef012345";
    st.time = 1790000000;
    st.total = 123456;
    st.colour = 3;
    st.games = {{"0100abcdef012345", "Juego de ejemplo", 100000}, {"", "Otro juego", 23456}};
    const std::string K = frc::Sha256("status key one"), nonce = H("000102030405060708090a0b");
    std::string sealed = SealStatus(K, st, false, nonce);
    Status gs;
    bool moved = true;
    Check(OpenStatus(K, sealed, gs, moved) && !moved, "status: opens with the status key");
    Check(gs.nick == st.nick && gs.state == st.state && gs.game == st.game && gs.gameId == st.gameId && gs.time == st.time &&
              gs.total == st.total && gs.colour == st.colour && gs.games.size() == 2 && gs.games[0].id == st.games[0].id &&
              gs.games[0].seconds == 100000 && gs.games[1].id.empty(),
          "status: every field comes back");
    Check(sealed.find("Prueba") == std::string::npos && sealed.find("Juego") == std::string::npos, "status: nothing readable in the stored bytes");
    // Everything someone who has A's code can work out, tried as a status key.
    bool opened = false;
    for (const std::string& k : {kA.seal, kA.seed, kA.pub, frc::Sha256(A.code), A.dh, A.pub})
        opened = opened || OpenStatus(k, sealed, gs, moved);
    Check(!opened, "status: no key that comes from the code opens it");
    const std::string K2 = frc::Sha256("status key two");
    Check(!OpenStatus(K, SealStatus(K2, st, false, nonce), gs, moved), "status: after a new key the old one opens nothing");
    Check(OpenStatus(K, SealStatus(K, Status(), true, nonce), gs, moved) && moved, "status: 'moved' comes back");
    for (size_t at : {size_t{0}, size_t{5}, size_t{30}, sealed.size() - 1}) {
        std::string bad = sealed;
        bad[at] ^= 0x20;
        Check(!OpenStatus(K, bad, gs, moved), "status: byte " + std::to_string(at) + " changed is refused");
    }
    Status big = st;
    big.nick = std::string(200, 'N');
    big.games.clear();
    for (int i = 0; i < 80; i++)
        big.games.push_back({"0100000000000" + std::to_string(100 + i), "Juego con un nombre bastante largo " + std::to_string(i),
                             1000000u - static_cast<unsigned>(i)});
    std::string bigSealed = SealStatus(K, big, false, nonce);
    ben::Val v(bigSealed);
    Check(bigSealed.size() <= 800 && ben::Encode(v).size() <= dht::kMaxValue,
          "size: the stored value is at most 800 bytes, 1000 allowed (" + std::to_string(ben::Encode(v).size()) + ")");
    Check(OpenStatus(K, bigSealed, gs, moved) && gs.nick.size() == 60 && !gs.games.empty() && gs.games.size() < 80 && gs.games[0].seconds == 1000000u,
          "size: opens, most played first");
    printf("  a full status carries %zu games in %zu bytes\n", gs.games.size(), bigSealed.size());

    Friend f;
    f.known = true;
    f.st = st;
    f.seen = 1000000;
    Check(Online(f, 1000000 + 14 * 60) && !Online(f, 1000000 + 16 * 60), "online: for fifteen minutes after the last sign of life");
    f.st.state = SignedOff;
    Check(!Online(f, 1000001), "online: not after signing off");
}

// ---- pictures: the status' two keys, the pieces, and which bytes pass as a picture

template <size_t N> std::string Pic(const unsigned char (&a)[N]) {
    return std::string(reinterpret_cast<const char*>(a), N);
}
std::string Bytes(std::initializer_list<int> list) {
    std::string out;
    for (int b : list) out += static_cast<char>(b);
    return out;
}
// Where the nth segment with this marker starts (at its FF) among the
// segments up to the scan's; npos when there is none.
size_t Seg(const std::string& j, int marker, int nth = 0) {
    size_t p = 2;
    while (p + 4 <= j.size() && static_cast<unsigned char>(j[p]) == 0xFF) {
        const int m = static_cast<unsigned char>(j[p + 1]);
        if (m == marker && nth-- == 0) return p;
        if (m == 0xDA) break;
        p += 2 + static_cast<unsigned char>(j[p + 2]) * 256u + static_cast<unsigned char>(j[p + 3]);
    }
    return std::string::npos;
}
// Bytes a segment takes, marker included.
size_t SegSize(const std::string& j, size_t at) {
    return 2 + static_cast<unsigned char>(j[at + 2]) * 256u + static_cast<unsigned char>(j[at + 3]);
}
// Where the image data starts.
size_t ScanData(const std::string& j) {
    const size_t at = Seg(j, 0xDA);
    return at + SegSize(j, at);
}
std::string With(std::string j, size_t at, int value) {
    j[at] = static_cast<char>(value);
    return j;
}
std::string Insert(std::string j, size_t at, const std::string& what) {
    j.insert(at, what);
    return j;
}
std::string Cut(std::string j, size_t at, size_t n) {
    j.erase(at, n);
    return j;
}
void Refused(const std::string& j, const std::string& what) {
    std::string out = "x";
    Check(!friends::PictureCheck(j), "picture: " + what + " is refused");
    Check(!friends::PictureCanon(j, out) && out.empty(), "picture: " + what + " is not made into a picture either");
}

// A status body read by the rules of before pictures existed (DecodeBody as
// it was then, names not clipped): what a friend who has not updated makes
// of a status that announces a picture.
bool OldDecodeBody(const std::string& body, friends::Status& st) {
    using namespace friends;
    ben::Val d;
    if (!ben::Decode(body, d) || d.type != ben::Val::Dict || d.Int_("v") != 2) return false;
    if (!d.Has("n", ben::Val::Str) || !d.Has("t", ben::Val::Int)) return false;
    st = Status();
    st.nick = d.Str_("n");
    int64_t state = d.Int_("s");
    st.state = state == Playing ? Playing : state == SignedOff ? SignedOff : InMenu;
    st.time = d.Int_("t");
    st.total = static_cast<uint64_t>((std::max)(int64_t{0}, d.Int_("p")));
    int64_t colour = d.Int_("c", -1);
    st.colour = colour >= 0 && colour < 64 ? static_cast<int>(colour) : -1;
    st.game = d.Str_("g");
    st.gameId = frc::Hex(d.Str_("i").substr(0, 8));
    if (const ben::Val* l = d.Get("l"))
        if (l->type == ben::Val::List)
            for (const auto& g : l->list) {
                if (g.type != ben::Val::List || g.list.size() != 3 || g.list[0].type != ben::Val::Str ||
                    g.list[1].type != ben::Val::Str || g.list[2].type != ben::Val::Int)
                    continue;
                GameTime t;
                t.id = frc::Hex(g.list[0].s.substr(0, 8));
                t.name = g.list[1].s;
                t.seconds = static_cast<uint64_t>((std::max)(int64_t{0}, g.list[2].i));
                st.games.push_back(std::move(t));
            }
    if (const ben::Val* w = d.Get("w"))
        if (w->type == ben::Val::List)
            for (const auto& t : w->list)
                if (t.type == ben::Val::Str && t.s.size() == 6 && st.wake.size() < 12) st.wake.push_back(t.s);
    return true;
}

void Pictures() {
    using namespace friends;
    const std::string small = Pic(kPicSmall), full = Pic(kPicFull), restart = Pic(kPicRestart), real = Pic(kPicReal), real2 = Pic(kPicReal2);
    const std::string K = frc::Sha256("status key one"), K2 = frc::Sha256("status key two"), nonce = H("000102030405060708090a0b");

    // ---- the status' two keys
    Status st;
    st.nick = "Prueba A";
    st.state = Playing;
    st.game = "Juego de ejemplo";
    st.gameId = "0100abcdef012345";
    st.time = 1790000000;
    st.total = 123456;
    st.colour = 3;
    st.games = {{"0100abcdef012345", "Juego de ejemplo", 100000}, {"", "Otro juego", 23456}};
    st.wake = {"wake01"};
    Status gs;
    bool moved = true;
    {
        // A status of today: neither key is in it, and it reads as "no picture".
        ben::Val d;
        Check(ben::Decode(UnsealLike(K, "status", SealStatus(K, st, false, nonce).substr(1)), d) && !d.Get("x") && !d.Get("z") &&
                  d.dict.size() == 10,
              "status: without a picture the body has the keys it always had");
        Check(OpenStatus(K, SealStatus(K, st, false, nonce), gs, moved) && gs.pic.empty() && gs.picSize == 0 && gs.game == st.game,
              "status: one without a picture reads as having none");
    }
    const std::string hash = PictureHash(real);
    Check(hash.size() == kPicHash && hash == frc::Sha256(real).substr(0, 16) && hash != PictureHash(real2), "picture: named by SHA-256 cut to 16 bytes");
    st.pic = hash;
    st.picSize = static_cast<uint32_t>(real.size());
    const std::string withPic = SealStatus(K, st, false, nonce);
    Check(OpenStatus(K, withPic, gs, moved) && !moved && gs.pic == hash && gs.picSize == real.size() && gs.nick == st.nick &&
              gs.state == Playing && gs.game == st.game && gs.gameId == st.gameId && gs.total == st.total && gs.colour == 3 &&
              gs.games.size() == 2 && gs.wake.size() == 1,
          "status: the picture's hash and length come back with everything else");
    {
        ben::Val d;
        const std::string body = UnsealLike(K, "status", withPic.substr(1));
        Check(ben::Decode(body, d) && d.Str_("x") == hash && d.Int_("z") == static_cast<int64_t>(real.size()) && d.Int_("v") == 2 &&
                  withPic[0] == 2,
              "status: keys x and z, the format version unchanged");
        Status old;
        Check(OldDecodeBody(body, old) && old.nick == st.nick && old.state == Playing && old.game == st.game && old.gameId == st.gameId &&
                  old.time == st.time && old.total == st.total && old.colour == 3 && old.games.size() == 2 &&
                  old.games[0].name == "Juego de ejemplo" && old.games[1].seconds == 23456 && old.wake.size() == 1,
              "status: a reader of before pictures still gets nickname, state, game and play time from it");
    }
    {
        // The largest list of games: the picture's keys take the room of at most one game.
        Status big = st;
        big.nick = std::string(200, 'N');
        big.wake.assign(12, "wakeup");
        big.games.clear();
        for (int i = 0; i < 80; i++)
            big.games.push_back({"0100000000000" + std::to_string(100 + i), "Juego con un nombre bastante largo " + std::to_string(i),
                                 1000000u - static_cast<unsigned>(i)});
        const std::string sealed = SealStatus(K, big, false, nonce);
        Status plain = big;
        plain.pic.clear();
        plain.picSize = 0;
        Status gp;
        ben::Val v(sealed);
        Check(sealed.size() <= 800 && ben::Encode(v).size() <= dht::kMaxValue,
              "status: with a picture and a full list of games still at most 800 bytes, 1000 allowed (" + std::to_string(sealed.size()) + ")");
        Check(OpenStatus(K, sealed, gs, moved) && gs.pic == hash && gs.picSize == real.size() && gs.wake.size() == 12 &&
                  OpenStatus(K, SealStatus(K, plain, false, nonce), gp, moved) && !gs.games.empty() && gs.games.size() + 1 >= gp.games.size() &&
                  gs.games.size() <= gp.games.size(),
              "status: the picture costs at most one game of the list");
        Status old;
        Check(OldDecodeBody(UnsealLike(K, "status", sealed.substr(1)), old) && old.games.size() == gs.games.size() && old.nick.size() == 60,
              "status: and the full one is read by a reader of before as well");
        printf("  a full status with a picture carries %zu games in %zu bytes (%zu without)\n", gs.games.size(), sealed.size(), gp.games.size());
    }
    {
        // What the writer does not announce: a hash or a length that is not one.
        Status bad = st;
        ben::Val d;
        bool none = true;
        for (int i = 0; i < 5; i++) {
            bad = st;
            if (i == 0) bad.pic = hash.substr(0, 15);
            if (i == 1) bad.pic = hash + "x";
            if (i == 2) bad.picSize = 0;
            if (i == 3) bad.picSize = static_cast<uint32_t>(kPicMaxBytes + 1);
            if (i == 4) bad.pic.clear();
            none = none && ben::Decode(UnsealLike(K, "status", SealStatus(K, bad, false, nonce).substr(1)), d) && !d.Get("x") && !d.Get("z");
        }
        Check(none, "status: a hash of another length or a length out of range is not written at all");
    }
    {
        // What a reader makes of the two keys when they are not as they must be:
        // the status is read, without a picture.
        struct Case {
            const char* what;
            bool hasX, hasZ;
            ben::Val x, z;
        } cases[] = {
            {"a hash of 15 bytes", true, true, ben::Val(hash.substr(0, 15)), ben::Val(int64_t{3000})},
            {"a hash of 17 bytes", true, true, ben::Val(hash + "x"), ben::Val(int64_t{3000})},
            {"an empty hash", true, true, ben::Val(std::string()), ben::Val(int64_t{3000})},
            {"a hash that is a number", true, true, ben::Val(int64_t{16}), ben::Val(int64_t{3000})},
            {"a hash that is a list", true, true, ben::Val::MakeList(), ben::Val(int64_t{3000})},
            {"a length of 0", true, true, ben::Val(hash), ben::Val(int64_t{0})},
            {"a length of 6001", true, true, ben::Val(hash), ben::Val(int64_t{6001})},
            {"a negative length", true, true, ben::Val(hash), ben::Val(int64_t{-1})},
            {"a length of 2^32 + 3000", true, true, ben::Val(hash), ben::Val(INT64_C(4294970296))},
            {"the largest length there is", true, true, ben::Val(hash), ben::Val(INT64_MAX)},
            {"a length that is text", true, true, ben::Val(hash), ben::Val("3000")},
            {"a hash without a length", true, false, ben::Val(hash), ben::Val()},
            {"a length without a hash", false, true, ben::Val(), ben::Val(int64_t{3000})},
        };
        for (const Case& c : cases) {
            ben::Val d = ben::Val::MakeDict();
            d.Set("v", 2).Set("n", "Prueba A").Set("s", 1).Set("t", int64_t{1790000000}).Set("p", 5).Set("c", 3).Set("g", "Juego");
            if (c.hasX) d.Set("x", c.x);
            if (c.hasZ) d.Set("z", c.z);
            const std::string v = std::string(1, 2) + SealLike(K, "status", nonce, ben::Encode(d));
            gs.pic = "left over";
            gs.picSize = 7;
            Check(OpenStatus(K, v, gs, moved) && gs.nick == "Prueba A" && gs.game == "Juego" && gs.pic.empty() && gs.picSize == 0,
                  std::string("status: ") + c.what + " leaves the status without a picture, and still read");
        }
        ben::Val d = ben::Val::MakeDict();
        d.Set("v", 2).Set("n", "Prueba A").Set("t", int64_t{1790000000}).Set("x", hash).Set("z", int64_t{6000});
        Check(OpenStatus(K, std::string(1, 2) + SealLike(K, "status", nonce, ben::Encode(d)), gs, moved) && gs.pic == hash && gs.picSize == 6000,
              "status: a length of 6000 is the longest taken");
        d.Set("z", 1);
        Check(OpenStatus(K, std::string(1, 2) + SealLike(K, "status", nonce, ben::Encode(d)), gs, moved) && gs.pic == hash && gs.picSize == 1,
              "status: a length of 1 is the shortest");
    }

    // ---- the pieces
    Check(PicSalt(0) == "p0" && PicSalt(7) == "p7" && PicChunks(1) == 1 && PicChunks(750) == 1 && PicChunks(751) == 2 &&
              PicChunks(kPicSendBytes) == 6 && PicChunks(kPicMaxBytes) == kPicMaxChunks && PicChunks(real.size()) == 6 && PicChunks(real2.size()) == 2,
          "piece: 750 bytes each under salts p0 to p7; 4500 bytes are six, 6000 are eight");
    {
        std::string back;
        bool allOpen = true, allSmall = true, same = true, unreadable = true;
        std::vector<std::string> sealed;
        for (int i = 0; i < PicChunks(real.size()); i++) {
            const std::string data = real.substr(static_cast<size_t>(i) * kPicChunk, kPicChunk);
            sealed.push_back(SealPicChunk(K, hash, i, data));
            std::string got;
            allOpen = allOpen && OpenPicChunk(K, sealed.back(), hash, i, got) && got == data;
            allSmall = allSmall && !sealed.back().empty() && sealed.back().size() <= 800 && ben::Encode(ben::Val(sealed.back())).size() <= dht::kMaxValue;
            same = same && SealPicChunk(K, hash, i, data) == sealed.back();
            unreadable = unreadable && sealed.back().find("JFIF") == std::string::npos && sealed.back().find(hash) == std::string::npos &&
                         sealed.back().find(data.substr(0, 8)) == std::string::npos;
            back += got;
        }
        Check(allOpen && back == real && PictureHash(back) == hash && PictureCheck(back), "piece: sealed, opened and put together again: the same picture");
        Check(allSmall, "piece: each at most 800 bytes (" + std::to_string(sealed[0].size()) + "), 1000 allowed");
        Check(same, "piece: the same piece seals to the same bytes (kept alive without a visible change)");
        Check(unreadable, "piece: nothing readable in the stored bytes, not even which picture it is");
        Check(sealed[0] != sealed[1] && sealed[0].substr(1, 12) != sealed[1].substr(1, 12) &&
                  SealPicChunk(K, hash, 1, real.substr(0, kPicChunk)).substr(1, 12) != sealed[0].substr(1, 12),
              "piece: another piece, or the same bytes as another piece, never under the same nonce");
        std::string got = "x";
        Check(!OpenPicChunk(K2, sealed[0], hash, 0, got) && got.empty(), "piece: does not open with another status key (after a new key, the old one opens nothing)");
        Check(!OpenPicChunk(K, SealPicChunk(K2, hash, 0, real.substr(0, kPicChunk)), hash, 0, got), "piece: one sealed with another key is refused");
        Check(!OpenPicChunk(K, sealed[0], hash, 1, got) && !OpenPicChunk(K, sealed[1], hash, 0, got) && !OpenPicChunk(K, sealed[5], hash, 7, got),
              "piece: one piece does not pass for another (a node cannot move it to another salt)");
        Check(!OpenPicChunk(K, sealed[0], PictureHash(real2), 0, got) && !OpenPicChunk(K, sealed[0], std::string(16, '\0'), 0, got) &&
                  !OpenPicChunk(K, sealed[0], hash.substr(0, 15), 0, got) && !OpenPicChunk(K, sealed[0], hash + "x", 0, got),
              "piece: one of another picture is refused");
        Check(!OpenPicChunk(K, sealed[0], hash, -1, got) && !OpenPicChunk(K, sealed[0], hash, 8, got) && !OpenPicChunk(K, sealed[0], hash, 256, got),
              "piece: no piece before the first or after the eighth");
        bool anyOpened = false;
        for (size_t at : {size_t{0}, size_t{1}, size_t{12}, size_t{13}, size_t{14}, size_t{30}, size_t{31}, size_t{400}, sealed[0].size() - 17,
                          sealed[0].size() - 1}) {
            std::string bad = sealed[0];
            bad[at] ^= 0x01;
            anyOpened = anyOpened || OpenPicChunk(K, bad, hash, 0, got);
        }
        Check(!anyOpened, "piece: any byte changed is refused");
        anyOpened = false;
        for (size_t n = 0; n < sealed[0].size(); n++) anyOpened = anyOpened || OpenPicChunk(K, sealed[0].substr(0, n), hash, 0, got);
        Check(!anyOpened && !OpenPicChunk(K, std::string(), hash, 0, got) && !OpenPicChunk(K, sealed[0] + std::string(1, '\0'), hash, 0, got),
              "piece: cut short at any length, or with a byte added, is refused");
        // Made by someone who has the key (a friend), outside the format.
        auto forge = [&](const std::string& plain) { return std::string(1, 2) + SealLike(K, "pic", nonce, plain); };
        const std::string head = Bytes({1}) + hash + Bytes({0});
        Check(OpenPicChunk(K, forge(head + std::string(750, 'd')), hash, 0, got) && got.size() == 750, "piece: 750 bytes of data are the most");
        Check(forge(head + std::string(751, 'd')).size() == 798 && !OpenPicChunk(K, forge(head + std::string(751, 'd')), hash, 0, got) && got.empty(),
              "piece: 751 bytes of data are refused");
        Check(forge(head + std::string(753, 'd')).size() == 800 && !OpenPicChunk(K, forge(head + std::string(753, 'd')), hash, 0, got),
              "piece: a value of 800 bytes with more data than a piece holds is refused");
        Check(forge(head + std::string(754, 'd')).size() == 801 && !OpenPicChunk(K, forge(head + std::string(754, 'd')), hash, 0, got) &&
                  !OpenPicChunk(K, forge(head + std::string(5000, 'd')), hash, 0, got),
              "piece: a value of 801 bytes is refused");
        Check(!OpenPicChunk(K, forge(Bytes({2}) + hash + Bytes({0}) + "data"), hash, 0, got) &&
                  !OpenPicChunk(K, forge(Bytes({0}) + hash + Bytes({0}) + "data"), hash, 0, got),
              "piece: another layout byte is refused");
        Check(!OpenPicChunk(K, forge(Bytes({1}) + hash), hash, 0, got) && !OpenPicChunk(K, forge(Bytes({1})), hash, 0, got) &&
                  !OpenPicChunk(K, forge(std::string()), hash, 0, got),
              "piece: one too short to say which piece it is is refused");
        Check(!OpenPicChunk(K, std::string(1, 1) + sealed[0].substr(1), hash, 0, got) && !OpenPicChunk(K, std::string(1, 3) + sealed[0].substr(1), hash, 0, got),
              "piece: another format version is refused");
        // The status and the pieces lie at the same place under the same key: neither passes for the other.
        Check(!OpenStatus(K, sealed[0], gs, moved) && !OpenPicChunk(K, withPic, hash, 0, got) &&
                  !OpenPicChunk(K, std::string(1, 2) + SealLike(K, "status", nonce, head + "data"), hash, 0, got),
              "piece: a status is not a piece and a piece is not a status");
        Check(SealPicChunk(K, hash.substr(0, 15), 0, "d").empty() && SealPicChunk(K, hash, 8, "d").empty() && SealPicChunk(K, hash, -1, "d").empty() &&
                  SealPicChunk(K, hash, 0, std::string(751, 'd')).empty(),
              "piece: none is made with a wrong hash, index or length");
        // The mark that a place holds no picture any more.
        const std::string blank = SealPicChunk(K, std::string(16, '\0'), 3, std::string());
        Check(!blank.empty() && OpenPicChunk(K, blank, std::string(16, '\0'), 3, got) && got.empty() && !OpenPicChunk(K, blank, hash, 3, got),
              "piece: the blank mark opens as no data of no picture, never as a piece of one");
    }

    // ---- which bytes pass as a picture
    Check(PictureCheck(small) && PictureCheck(full) && PictureCheck(restart) && PictureCheck(real) && PictureCheck(real2),
          "picture: baseline JPEGs pass (4:2:0, 4:4:4, with restart marks, 128 pixels)");
    Refused(Pic(kPicProgressive), "a progressive JPEG (SOF2)");
    Refused(Pic(kPicWide), "one that is not square (48x32)");
    Refused(Pic(kPicGrey), "one of a single component");
    Check(!PictureCheck(Pic(kPicMeta)), "picture: one with Exif data and a comment is refused");
    const size_t sof = Seg(small, 0xC0), sos = Seg(small, 0xDA), data = ScanData(small), dqt = Seg(small, 0xDB), dht = Seg(small, 0xC4);
    Check(sof != std::string::npos && sos != std::string::npos && dqt != std::string::npos && dht != std::string::npos && Seg(small, 0xE0) == 2 &&
              Seg(restart, 0xDD) != std::string::npos && data < small.size() - 2,
          "picture: the test finds the segments it changes");
    // The frame. (FF C0, length, precision, height, width, components, then id, sampling, table of each.)
    for (int m = 0xC1; m <= 0xCF; m++)
        if (m != 0xC4) Refused(With(small, sof + 1, m), "a frame of kind " + frc::Hex(Bytes({m})));
    Refused(With(With(With(With(small, sof + 5, 0xFF), sof + 6, 0xFF), sof + 7, 0xFF), sof + 8, 0xFF), "65535x65535");
    Refused(With(With(With(With(small, sof + 5, 0), sof + 6, 0), sof + 7, 0), sof + 8, 0), "0x0");
    Refused(With(With(small, sof + 6, 31), sof + 8, 31), "31x31");
    Refused(With(With(With(With(small, sof + 5, 1), sof + 6, 1), sof + 7, 1), sof + 8, 1), "257x257");
    Refused(With(small, sof + 6, 33), "32 wide and 33 high");
    Refused(With(small, sof + 5, 1), "32 wide and 288 high");
    Check(PictureCheck(With(With(With(With(small, sof + 5, 1), sof + 6, 0), sof + 7, 1), sof + 8, 0)), "picture: 256x256 is the largest that passes");
    Refused(With(small, sof + 4, 12), "12 bits a sample");
    Refused(With(small, sof + 4, 16), "16 bits a sample");
    {
        std::string four = small;
        four[sof + 3] = 20;
        four[sof + 9] = 4;
        four.insert(sof + 19, Bytes({4, 0x11, 0}));
        const size_t s4 = Seg(four, 0xDA);
        four[s4 + 3] = 14;
        four[s4 + 4] = 4;
        four.insert(s4 + 11, Bytes({4, 0x00}));
        Refused(four, "four components");
        Refused(With(small, sof + 9, 4), "four components claimed in a frame of three");
        Refused(With(small, sof + 9, 1), "one component claimed in a frame of three");
    }
    Refused(With(small, sof + 11, 0x21), "brightness at 2x1");
    Refused(With(small, sof + 11, 0x12), "brightness at 1x2");
    Refused(With(small, sof + 11, 0x44), "brightness at 4x4");
    Refused(With(small, sof + 11, 0x00), "brightness at 0x0");
    Refused(With(small, sof + 14, 0x22), "colour at 2x2");
    Refused(With(small, sof + 17, 0x21), "colour at 2x1");
    Refused(With(small, sof + 12, 4), "a component with quantization table 4");
    Refused(With(small, sof + 12, 2), "a component with a quantization table that was not given");
    Refused(With(small, sof + 13, static_cast<unsigned char>(small[sof + 10])), "two components of the same name");
    Refused(Insert(small, sof, small.substr(sof, SegSize(small, sof))), "two frames");
    Refused(Cut(small, sof, SegSize(small, sof)), "no frame");
    Refused(With(small, sof + 3, 16), "a frame segment shorter than its components");
    // The scan. (FF DA, length, components, then name and tables of each, first and last coefficient, bits.)
    Refused(With(small, sos + 11, 1), "a scan that starts at coefficient 1");
    Refused(With(small, sos + 12, 62), "a scan that ends at coefficient 62");
    Refused(With(small, sos + 12, 0), "a scan of the first coefficient only");
    Refused(With(small, sos + 13, 0x10), "a scan of some bits only");
    Refused(With(small, sos + 13, 0x01), "a scan of all but the last bit");
    Refused(With(small, sos + 4, 1), "a scan of one component");
    Refused(With(small, sos + 5, 9), "a scan of a component the frame does not have");
    Refused(With(small, sos + 6, 0x20), "a scan with Huffman table 2");
    Refused(With(small, sos + 6, 0x02), "a scan with AC table 2");
    Refused(Insert(small, small.size() - 2, small.substr(sos, SegSize(small, sos)) + "more"), "two scans");
    Refused(Insert(small, sof, small.substr(sos, SegSize(small, sos))), "a scan before the frame");
    Refused(Cut(small, data, small.size() - 2 - data), "a scan without image data");
    // The tables.
    Refused(With(small, dqt + 4, 0x10), "a quantization table of 16 bits");
    Refused(With(small, dqt + 4, 0x04), "quantization table 4");
    Refused(With(small, dqt + 3, 66), "a quantization segment cut inside its table");
    Refused(Cut(small, Seg(small, 0xDB, 1), SegSize(small, Seg(small, 0xDB, 1))), "a quantization table missing");
    Refused(Insert(small, dqt, Bytes({0xFF, 0xDB, 0, 2})), "an empty quantization segment");
    Refused(With(small, dht + 4, 0x20), "a Huffman table of class 2");
    Refused(With(small, dht + 4, 0x02), "Huffman table 2");
    Refused(With(small, dht + 4 + 16, 100), "a Huffman table with more symbols than its segment holds");
    Refused(With(small, dht + 4 + 16, 255), "a Huffman table with more than 256 symbols");
    Refused(With(small, dht + 4 + 1, 3), "a Huffman table with three codes of one bit");
    Refused(With(small, dht + 4 + 17, 12), "a DC table with a symbol above 11");
    Refused(Cut(small, Seg(small, 0xC4, 3), SegSize(small, Seg(small, 0xC4, 3))), "a Huffman table missing");
    Refused(Insert(small, dht, Bytes({0xFF, 0xC4, 0, 2})), "an empty Huffman segment");
    Refused(Insert(small, dht, Bytes({0xFF, 0xC4, 0, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0})), "a Huffman table without codes");
    {
        // The last table's counts run past the end of everything.
        const size_t last = Seg(small, 0xC4, 3);
        std::string cut = small.substr(0, last + SegSize(small, last));
        Refused(With(cut, last + 4 + 16, 120), "a Huffman table that would be read past the end of the bytes");
        Refused(With(With(small, last + 2, 0xFF), last + 3, 0xFF), "a segment whose length points past the end");
        Refused(With(With(small, last + 2, 0), last + 3, 1), "a segment of length 1");
        Refused(With(With(small, last + 2, 0), last + 3, 0), "a segment of length 0");
    }
    // What has no place in it.
    const std::string exif = Bytes({0xFF, 0xE1, 0, 8}) + std::string("Exif\0\0", 6), comment = Bytes({0xFF, 0xFE, 0, 7}) + "hello";
    const size_t afterHeader = 2 + SegSize(small, 2);
    Check(!PictureCheck(Insert(small, afterHeader, exif)), "picture: an APP1 segment (Exif) is refused");
    Check(!PictureCheck(Insert(small, afterHeader, comment)), "picture: a comment is refused");
    Check(!PictureCheck(Insert(small, sos, comment)), "picture: a comment before the scan is refused");
    for (int m = 0xE1; m <= 0xEF; m++)
        Check(!PictureCheck(Insert(small, afterHeader, Bytes({0xFF, m, 0, 4, 1, 2}))), "picture: an APP" + std::to_string(m - 0xE0) + " segment is refused");
    Check(!PictureCheck(Insert(small, afterHeader, small.substr(2, afterHeader - 2))), "picture: a second JFIF header is refused");
    Check(!PictureCheck(Insert(Cut(small, 2, afterHeader - 2), dqt - (afterHeader - 2) + SegSize(small, dqt), small.substr(2, afterHeader - 2))),
          "picture: a JFIF header that is not the first segment is refused");
    Check(!PictureCheck(With(small, 6, 'X')) && !PictureCheck(With(small, 19, 1)) &&
              !PictureCheck(Insert(With(small, 5, 19), afterHeader, std::string(3, '\0'))),
          "picture: a header that is not plain JFIF, or carries a thumbnail, is refused");
    // (Without the header, decoders do not agree on what the three components
    // are: some take those named R, G and B as red, green and blue.)
    Refused(Cut(small, 2, afterHeader - 2), "one without the JFIF header");
    {
        std::string rgb = Cut(small, 2, afterHeader - 2);
        const size_t f = Seg(rgb, 0xC0), s = Seg(rgb, 0xDA);
        for (int c = 0; c < 3; c++) rgb[f + 10 + 3 * c] = rgb[s + 5 + 2 * c] = "RGB"[c];
        Refused(rgb, "one without the JFIF header whose components are named R, G and B");
        Check(PictureCheck(Insert(rgb, 2, small.substr(2, afterHeader - 2))), "picture: with the JFIF header the components' names do not matter");
    }
    Refused(Insert(small, sos, Bytes({0xFF, 0xDC, 0, 4, 0, 32})), "a line count (DNL)");
    Refused(Insert(small, sos, Bytes({0xFF, 0xCC, 0, 4, 0, 0})), "arithmetic coding (DAC)");
    Refused(Insert(small, sos, Bytes({0xFF, 0xDD, 0, 6, 0, 0, 0, 4})), "a restart interval of four bytes");
    Refused(Insert(small, sos, Bytes({0xFF, 0x01})), "a marker without a length among the segments");
    Refused(Insert(small, sos, Bytes({0xFF, 0xFF})), "fill bytes between segments");
    Refused(Insert(small, sos, Bytes({0x00})), "a byte that is no marker between segments");
    Refused(Insert(small, 2, Bytes({0xFF, 0xD8})), "two start marks");
    // The image data.
    for (int m : {0xC0, 0xC4, 0xD8, 0xDA, 0xDB, 0xE1, 0xFE, 0xFF, 0x01, 0xD0, 0xD7})
        Refused(Insert(small, data + 5, Bytes({0xFF, m})), "a marker " + frc::Hex(Bytes({m})) + " in the image data");
    Check(PictureCheck(Insert(small, data + 5, Bytes({0xFF, 0x00}))), "picture: a data byte FF (written FF 00) in the image data passes");
    Refused(Insert(small, data + 5, Bytes({0xFF, 0xD9})), "an end mark in the middle");
    {
        const size_t rdata = ScanData(restart), first = restart.find(Bytes({0xFF, 0xD0}), rdata);
        Check(first != std::string::npos && restart.find(Bytes({0xFF, 0xD1}), first) != std::string::npos, "picture: the fixture has restart marks");
        Refused(With(restart, first + 1, 0xD1), "restart marks out of their order");
        Refused(Insert(restart, first, Bytes({0xFF, 0xD0})), "a restart mark too many");
        const size_t dri = Seg(restart, 0xDD);
        Refused(With(With(restart, dri + 4, 0), dri + 5, 0), "restart marks after an interval of zero");
        Refused(Cut(restart, dri, SegSize(restart, dri)), "restart marks without an interval");
    }
    // The ends.
    Refused(small + std::string(1, '\0'), "a byte after the end mark");
    Refused(small + "x", "text after the end mark");
    Refused(small + small, "two pictures one after the other");
    Refused(small + Bytes({0xFF, 0xD9}), "two end marks");
    Refused(With(With(small, small.size() - 2, 0), small.size() - 1, 0), "one without the end mark");
    Refused(Cut(small, 0, 1), "one without its first byte");
    Refused(With(small, 1, 0xD9), "one that starts with an end mark");
    for (const std::string& whole : {small, full, restart, real}) {
        bool any = false;
        std::string out;
        for (size_t n = 0; n < whole.size(); n++) any = any || PictureCheck(whole.substr(0, n)) || PictureCanon(whole.substr(0, n), out);
        Check(!any, "picture: cut short at any of its " + std::to_string(whole.size()) + " lengths is refused");
    }
    {
        // The length: image data made longer until the whole is 6000 bytes, then 6001.
        const std::string longest = Insert(small, small.size() - 2, std::string(kPicMaxBytes - small.size(), '\0'));
        Check(longest.size() == 6000 && PictureCheck(longest), "picture: 6000 bytes pass");
        Refused(Insert(longest, longest.size() - 2, std::string(1, '\0')), "6001 bytes");
        Refused(Insert(longest, longest.size() - 2, std::string(70000, '\0')), "76000 bytes");
        Refused(std::string(), "nothing");
        Refused(Bytes({0xFF, 0xD8, 0xFF, 0xD9}), "a start and an end mark alone");
        Refused(std::string(124, '\xFF'), "124 bytes FF");
        Refused(std::string(6000, '\xFF'), "6000 bytes FF");
        Refused(Bytes({0xFF, 0xD8}) + std::string(5998, '\xFF'), "a start mark and 5998 bytes FF");
        Refused(std::string(3000, '\0'), "3000 bytes zero");
    }
    // Other kinds of file.
    Refused(std::string("\x89PNG\r\n\x1a\n\0\0\0\rIHDR\0\0\0\x80\0\0\0\x80\x08\x02\0\0\0", 25) + std::string(400, '\x55'), "a PNG file");
    Refused(std::string("GIF89a\x80\0\x80\0\xF7\0\0", 13) + std::string(400, '\x55'), "a GIF file");
    Refused(std::string("BM", 2) + std::string(400, '\0'), "a BMP file");
    Refused(std::string("RIFF\x24\x01\0\0WEBPVP8 ", 16) + std::string(400, '\x55'), "a WebP file");
    {
        // Every byte of real pictures changed in turn, to several values: no
        // read outside the bytes (the test runs under a memory checker too),
        // and the two functions agree with each other.
        bool agree = true, sound = true;
        size_t tried = 0, stillPass = 0;
        for (const std::string& whole : {small, full, restart}) {
            for (size_t at = 0; at < whole.size(); at++)
                for (int v : {0x00, 0xFF, 0xD9, 0xDA, 0xC4, static_cast<unsigned char>(whole[at]) ^ 0x01, static_cast<unsigned char>(whole[at]) ^ 0x80,
                              static_cast<unsigned char>(whole[at]) + 1}) {
                    const std::string m = With(whole, at, v);
                    std::string out;
                    const bool ok = PictureCheck(m), made = PictureCanon(m, out);
                    tried++;
                    stillPass += ok ? 1 : 0;
                    // What passes is left as it is; what is made passes.
                    agree = agree && (!ok || (made && out == m));
                    sound = sound && (made ? PictureCheck(out) && out.size() <= m.size() : out.empty());
                }
        }
        Check(agree && sound, "picture: with any one byte changed, what the writer makes always passes the reader's check");
        printf("  %zu pictures with one byte changed: %zu still pass the marker check (changes inside tables and image data)\n", tried, stillPass);
    }

    // ---- what the writer makes of an encoder's output
    {
        std::string out;
        Check(PictureCanon(Pic(kPicMeta), out) && out == small && PictureCheck(out),
              "canon: Exif data and a comment are taken out, and what is left is the plain picture, byte for byte");
        Check(PictureCanon(small, out) && out == small && PictureCanon(real, out) && out == real && PictureCanon(restart, out) && out == restart,
              "canon: a picture that passes is left as it is");
        std::string busy = small;
        busy = Insert(busy, Seg(busy, 0xDA), comment);
        busy = Insert(busy, Seg(busy, 0xC0), Bytes({0xFF, 0xEE, 0, 14}) + std::string("Adobe\0d\0\0\0\0\1", 12));
        busy = Insert(busy, afterHeader, Bytes({0xFF, 0xE2, 0, 16}) + std::string("ICC_PROFILE\0\1\1", 14));
        busy = Insert(busy, afterHeader, Bytes({0xFF, 0xE0, 0, 8}) + std::string("JFXX\0\x10", 6));
        busy = Insert(busy, 2, exif);
        Check(!PictureCheck(busy) && PictureCanon(busy, out) && out == small,
              "canon: application segments and comments anywhere before the scan are taken out, the JFIF header goes first");
        out = "left over";
        Check(!PictureCanon(Cut(small, 2, afterHeader - 2), out) && out.empty(), "canon: a picture without a JFIF header is not made into one with it");
        Check(!PictureCanon(Insert(With(small, 5, 19), afterHeader, std::string(3, '\0')), out) && out.empty(),
              "canon: a JFIF header with a thumbnail is taken out whole, and what is left has none");
        // Adobe's segment: taken out when it says "brightness and colour"
        // (above), but a picture it marks as red, green and blue is not made
        // (without the mark every friend would see it in wrong colours).
        for (int transform : {0, 2}) {
            const std::string adobe = Bytes({0xFF, 0xEE, 0, 14}) + std::string("Adobe\0d\0\0\0\0", 11) + std::string(1, static_cast<char>(transform));
            out = "left over";
            Check(!PictureCheck(Insert(small, afterHeader, adobe)) && !PictureCanon(Insert(small, afterHeader, adobe), out) && out.empty() &&
                      !PictureCanon(Insert(small, Seg(small, 0xDA), adobe), out),
                  "canon: a picture Adobe's segment marks as not brightness and colour (transform " + std::to_string(transform) + ") is not made");
        }
        Check(!PictureCanon(Insert(small, afterHeader, Bytes({0xFF, 0xEE, 0, 7}) + "Adobe"), out) && out.empty(),
              "canon: nor one whose Adobe segment is cut short of saying which");
        Check(PictureCanon(Insert(small, afterHeader, Bytes({0xFF, 0xEE, 0, 7}) + "Ducky"), out) && out == small,
              "canon: another program's segment under the same marker is taken out like any other");
        const std::string heavy = Insert(small, afterHeader, Bytes({0xFF, 0xE1, 0xFF, 0xFF}) + std::string(65533, 'e'));
        Check(heavy.size() > 65536 && !PictureCanon(heavy, out) && out.empty(), "canon: more than 64 KB is not looked at");
        const std::string fits = Insert(small, afterHeader, Bytes({0xFF, 0xE1, 0xF0, 0x00}) + std::string(0xF000 - 2, 'e'));
        Check(PictureCanon(fits, out) && out == small, "canon: 60 KB of metadata around a small picture are taken out");
        out = "left over";
        Check(!PictureCanon(Insert(small, small.size() - 2, std::string(kPicMaxBytes, '\0')), out) && out.empty(),
              "canon: a picture that is too long is not made shorter");
    }
}

// ---- game icons: the status' key "y", the bytes that stand for a game, the pieces' places

// A status body read by the rules of the version before icons existed (the
// picture's two keys known, "y" not): what such a friend makes of a status
// that announces icons.
bool PicDecodeBody(const std::string& body, friends::Status& st) {
    ben::Val d;
    if (!OldDecodeBody(body, st) || !ben::Decode(body, d)) return false;
    const int64_t z = d.Int_("z");
    if (d.Has("x", ben::Val::Str) && d.Has("z", ben::Val::Int) && d.Str_("x").size() == friends::kPicHash && z >= 1 &&
        z <= static_cast<int64_t>(friends::kPicMaxBytes)) {
        st.pic = d.Str_("x");
        st.picSize = static_cast<uint32_t>(z);
    }
    return true;
}
// A small picture that is not any other: the 32-pixel one with one value of
// its first quantization table changed (`n` from 0 to 200), and made longer
// by `pad` bytes of image data when asked.
std::string IconPic(int n, size_t pad = 0) {
    std::string j = Pic(kPicSmall);
    j = With(j, Seg(j, 0xDB) + 12, 20 + n);
    if (pad) j = Insert(j, j.size() - 2, std::string(pad, '\0'));
    return j;
}
// One record of the key "y".
std::string IconRecord(const std::string& key, const std::string& hash, unsigned size) {
    return key + hash + static_cast<char>(size >> 8) + static_cast<char>(size & 0xFF);
}
std::string TitleOf(int n) {
    return "0100000000000" + std::to_string(100 + n);
}

void Icons() {
    using namespace friends;
    const std::string K = frc::Sha256("status key one"), K2 = frc::Sha256("status key two"), nonce = H("000102030405060708090a0b");
    auto body = [&](const Status& s) { return UnsealLike(K, "status", SealStatus(K, s, false, nonce).substr(1)); };
    auto sealed = [&](const ben::Val& d) { return std::string(1, 2) + SealLike(K, "status", nonce, ben::Encode(d)); };
    bool moved = false;

    // ---- the bytes that stand for a game, and where pieces lie
    const std::string id1 = "0100abcdef012345", id2 = "0100abcdef012346";
    Check(kIconRecord == 22 && IconKey(id1).size() == kIconKey && IconKey(id1) == IconKey(id1) && IconKey(id1) != IconKey(id2) &&
              IconKey("0100ABCDEF012345") == IconKey(id1),
          "icon: four bytes stand for a game, made from its title ID (either case)");
    Check(IconKey("").empty() && IconKey("0100abcdef01234").empty() && IconKey("0100abcdef0123456").empty() && IconKey("0100abcdef01234g").empty() &&
              IconKey("pc:1234567890abc").empty() && IconKey(std::string(16, ' ')).empty(),
          "icon: a game without a title ID of 16 hex digits has none (a PC game never has an icon sent)");
    const std::string a1 = IconPic(1), a2 = IconPic(2), h1 = PictureHash(a1), h2 = PictureHash(a2);
    Check(PictureCheck(a1) && PictureCheck(a2) && PictureCheck(IconPic(3, 3000)) && IconPic(3, 3012).size() == kIconSendBytes && h1 != h2 &&
              h1 != PictureHash(Pic(kPicSmall)),
          "icon: (the test's icons are pictures of the accepted kind, each its own)");
    {
        bool apart = true, never = true, blind = true;
        std::vector<std::string> all;
        for (int i = 0; i < 6; i++)
            for (const std::string& h : {h1, h2})
                for (const std::string& k : {K, K2}) {
                    const std::string s = IconSalt(k, h, i);
                    apart = apart && !s.empty() && s.size() <= 32 && std::find(all.begin(), all.end(), s) == all.end();
                    all.push_back(s);
                    for (int p = 0; p < kPicMaxChunks; p++) never = never && s != PicSalt(p);
                    never = never && s != kStatusSalt && s != kCardSalt && s != kNoteSalt && s != kMsgSalt && s.compare(0, 2, "rq") != 0;
                    // (Nothing of the hash in it: a node that stores the piece is not told which icon it is.)
                    blind = blind && s.find(frc::Hex(h).substr(0, 6)) == std::string::npos && s.find(h.substr(0, 4)) == std::string::npos;
                }
        Check(apart && IconSalt(K, h1, 0) == IconSalt(K, h1, 0), "icon place: one salt per status key, icon and piece");
        Check(never, "icon place: never a profile picture's place, nor the status', the card's, a note's, a message's or a request's");
        Check(blind, "icon place: the salt does not show the icon's hash");
        Check(IconSalt(K, h1, -1).empty() && IconSalt(K, h1, 6).empty() && IconSalt(K, h1.substr(1), 0).empty() && IconSalt(K.substr(1), h1, 0).empty() &&
                  IconSalt("", h1, 0).empty() && PicChunks(kIconMaxBytes) == 6 && PicChunks(kIconSendBytes) == 5,
              "icon place: none for a seventh piece, a hash or a key of another length");
    }

    // ---- the status' key
    Status st;
    st.nick = "Prueba A";
    st.state = Playing;
    st.game = "Juego de ejemplo";
    st.gameId = id1;
    st.time = 1790000000;
    st.total = 123456;
    st.colour = 3;
    st.games = {{id1, "Juego de ejemplo", 100000}, {"", "Programa de PC", 23456}, {id2, "Otro juego", 500}};
    st.wake = {"wake01"};
    st.pic = PictureHash(Pic(kPicReal));
    st.picSize = static_cast<uint32_t>(sizeof kPicReal);
    Status gs;
    {
        ben::Val d;
        Check(ben::Decode(body(st), d) && !d.Get("y") && d.dict.size() == 12 && OpenStatus(K, SealStatus(K, st, false, nonce), gs, moved) && gs.icons.empty(),
              "status: without icons the body has the keys it had, and reads as having none");
    }
    st.icons = {{id2, h2, static_cast<uint32_t>(a2.size())}, {id1, h1, static_cast<uint32_t>(a1.size())}};
    const std::string two = SealStatus(K, st, false, nonce);
    Check(OpenStatus(K, two, gs, moved) && !moved && gs.icons.size() == 2 && gs.icons[0].id == id2 && gs.icons[0].hash == h2 && gs.icons[0].size == a2.size() &&
              gs.icons[1].id == id1 && gs.icons[1].hash == h1 && gs.icons[1].size == a1.size(),
          "status: the icons come back, each with its game, hash and length, in the order given");
    Check(gs.nick == st.nick && gs.state == Playing && gs.game == st.game && gs.gameId == id1 && gs.total == st.total && gs.colour == 3 &&
              gs.games.size() == 3 && gs.wake.size() == 1 && gs.pic == st.pic && gs.picSize == st.picSize,
          "status: and so does everything else");
    {
        ben::Val d;
        const std::string b = body(st);
        Check(ben::Decode(b, d) && d.Has("y", ben::Val::Str) && d.Str_("y") == IconRecord(IconKey(id2), h2, static_cast<unsigned>(a2.size())) +
                                                                                    IconRecord(IconKey(id1), h1, static_cast<unsigned>(a1.size())) &&
                  d.Int_("v") == 2 && two[0] == 2 && d.dict.size() == 13,
              "status: one key more, y: 22 bytes a record (4 for the game, the hash, the length); the format version unchanged");
        // What friends who have not updated make of it: the program as
        // published today, and the version that knows pictures and no icons.
        Status old, prev;
        Check(OldDecodeBody(b, old) && old.nick == st.nick && old.state == Playing && old.game == st.game && old.gameId == id1 && old.time == st.time &&
                  old.total == st.total && old.colour == 3 && old.games.size() == 3 && old.games[2].name == "Otro juego" && old.games[2].seconds == 500 &&
                  old.wake.size() == 1,
              "status: a reader of before pictures gets nickname, state, game, play time and the list from a status with icons");
        Check(PicDecodeBody(b, prev) && prev.nick == st.nick && prev.game == st.game && prev.games.size() == 3 && prev.games[1].name == "Programa de PC" &&
                  prev.pic == st.pic && prev.picSize == st.picSize && prev.wake.size() == 1 && prev.icons.empty(),
              "status: a reader of before icons gets all of that and the profile picture");
        // And the other way round: this version reads theirs.
        Status mine = st;
        mine.icons.clear();
        Check(OpenStatus(K, SealStatus(K, mine, false, nonce), gs, moved) && gs.icons.empty() && gs.pic == st.pic && gs.games.size() == 3,
              "status: one written without the key (a writer of before icons) reads as having no icons");
    }
    {
        // The cost in bytes: three for the key's name, the length before the
        // string, 22 a record.
        Status none = st;
        none.icons.clear();
        none.games.clear();
        for (int i = 0; i < 6; i++) none.games.push_back({TitleOf(i), "Juego " + std::to_string(i), 1000});
        const size_t base = body(none).size();
        size_t cost[7] = {};
        for (int n = 1; n <= 6; n++) {
            Status with = none;
            for (int i = 0; i < n; i++) with.icons.push_back({TitleOf(i), PictureHash(IconPic(i)), 3000});
            cost[n] = body(with).size() - base;
        }
        Check(cost[1] == 28 && cost[2] == 50 && cost[4] == 94 && cost[5] == 117 && cost[6] == 139, "status: icons cost 28 bytes for one, 94 for four, 139 for six");
    }
    {
        // What the writer does not announce.
        struct Case {
            const char* what;
            IconRef r;
        } cases[] = {
            {"a hash of 15 bytes", {id2, h2.substr(1), 3000}},
            {"a hash of 17 bytes", {id2, h2 + "x", 3000}},
            {"a length of 0", {id2, h2, 0}},
            {"a length below the shortest picture", {id2, h2, 124}},
            {"a length of 4501", {id2, h2, 4501}},
            {"a length of 65536 + 3000", {id2, h2, 68536}},
            {"a game the status does not list", {"0100abcdef012399", h2, 3000}},
            {"a game without a title ID", {"", h2, 3000}},
            {"a second icon for a game", {id1, h2, 3000}},
        };
        bool none = true;
        for (const Case& c : cases) {
            Status bad = st;
            bad.icons = {{id1, h1, 3000}, c.r};
            ben::Val d;
            const bool one = ben::Decode(body(bad), d) && d.Str_("y") == IconRecord(IconKey(id1), h1, 3000);
            if (!one) printf("  (%s)\n", c.what);
            none = none && one;
        }
        Check(none, "status: an icon with a hash or a length that is not one, of a game not listed or without a title ID, or a game's second, is not written");
        Status pc = st;
        pc.state = InMenu;
        pc.games = {{"", "Programa de PC", 23456}};
        pc.icons = {{id1, h1, 3000}, {"", h2, 3000}};
        ben::Val d;
        Check(ben::Decode(body(pc), d) && !d.Get("y"), "status: with no listed game that has a title ID there is no key at all");
        // (The game being played counts only while it is being played.)
        pc.gameId = id1;
        Check(ben::Decode(body(pc), d) && !d.Get("y"), "status: nor for a game named in the status of someone who is not playing");
        pc.state = Playing;
        Check(ben::Decode(body(pc), d) && d.Str_("y").size() == 22, "status: the game being played has its icon without being in the list");
        Status many = st;
        many.games.clear();
        many.icons.clear();
        for (int i = 0; i < 12; i++) {
            many.games.push_back({TitleOf(i), "Juego", 1000});
            many.icons.push_back({TitleOf(i), PictureHash(IconPic(i)), 3000});
        }
        Check(ben::Decode(body(many), d) && d.Str_("y").size() == 22 * static_cast<size_t>(kIconMaxAnnounce) && kIconMaxAnnounce == 8 && kIconSend == 6,
              "status: never more than eight records (the module itself announces six)");
    }

    // ---- the largest list of games
    {
        Status big;
        big.nick = std::string(200, 'N');
        big.state = Playing;
        big.game = "Juego con un nombre bastante largo 0";
        big.gameId = TitleOf(0);
        big.time = 1790000000;
        big.total = 99999999;
        big.colour = -1;
        big.wake.assign(12, "wakeup");
        big.pic = st.pic;
        big.picSize = st.picSize;
        for (int i = 0; i < 80; i++)
            big.games.push_back({TitleOf(i), "Juego con un nombre bastante largo " + std::to_string(i), 1000000u - static_cast<unsigned>(i)});
        Status plain = big, gp;
        Check(OpenStatus(K, SealStatus(K, plain, false, nonce), gp, moved) && !gp.games.empty(), "full status: (without icons it carries some games)");
        const size_t fit = gp.games.size();
        // Six icons, of the six games listed first: all six fit, and games give way.
        for (int i = 0; i < 6; i++) big.icons.push_back({TitleOf(i), PictureHash(IconPic(i)), static_cast<uint32_t>(kIconSendBytes)});
        std::string v = SealStatus(K, big, false, nonce);
        Check(v.size() <= 800 && ben::Encode(ben::Val(v)).size() <= dht::kMaxValue && body(big).size() <= 771,
              "full status: with a picture, six icons and a full list of games at most 800 bytes, 1000 allowed (" + std::to_string(v.size()) + ")");
        Check(OpenStatus(K, v, gs, moved) && gs.pic == st.pic && gs.wake.size() == 12 && gs.nick.size() == 60 && !gs.games.empty() && gs.games.size() <= fit,
              "full status: opens, picture, marks and nickname in it");
        bool belong = !gs.icons.empty();
        for (const IconRef& r : gs.icons) {
            bool in = r.id == gs.gameId;
            for (const GameTime& g : gs.games) in = in || g.id == r.id;
            belong = belong && in;
        }
        Check(belong, "full status: every icon in it belongs to a game in it");
        printf("  a full status with a picture and icons carries %zu games and %zu icons in %zu bytes (%zu games without icons)\n", gs.games.size(),
               gs.icons.size(), v.size(), fit);
        Check(gs.games.size() == 5 && gs.icons.size() == 5 && fit == 7, "full status: five games and their five icons where seven games fitted");
        Status old;
        Check(OldDecodeBody(body(big), old) && old.games.size() == gs.games.size() && old.nick.size() == 60 && PicDecodeBody(body(big), old) &&
                  old.pic == st.pic && old.games.size() == gs.games.size(),
              "full status: and readers of before read the same games from it");
        // Icons of games at the end of the list: a game that does not fit takes its icon along.
        big.icons.clear();
        for (int i = 0; i < 6; i++) big.icons.push_back({TitleOf(79 - i), PictureHash(IconPic(i)), 3000});
        v = SealStatus(K, big, false, nonce);
        ben::Val d;
        Check(v.size() <= 800 && OpenStatus(K, v, gs, moved) && gs.icons.empty() && gs.games.size() == fit && ben::Decode(body(big), d) && !d.Get("y"),
              "full status: a game dropped for room takes its icon with it, and the room goes to the list");
        // One icon of the game being played and five of games at the end: the first stays whatever is dropped.
        big.icons.insert(big.icons.begin(), {TitleOf(0), h1, 3000});
        v = SealStatus(K, big, false, nonce);
        Check(v.size() <= 800 && OpenStatus(K, v, gs, moved) && gs.icons.size() == 1 && gs.icons[0].id == TitleOf(0) && gs.icons[0].hash == h1 &&
                  gs.games.size() + 1 >= fit,
              "full status: the icon of the game being played stays, at the cost of one game at most");
        // The worst there is: names of 60 bytes, every game with a title ID,
        // twelve marks, a picture, playing, and no game of the list fits
        // beside the icons the writer would like to send.
        Status worst = big;
        worst.game = std::string(60, 'G');
        worst.games.clear();
        worst.icons.clear();
        for (int i = 0; i < 20; i++) worst.games.push_back({TitleOf(i), std::string(58, 'J') + std::to_string(10 + i), UINT64_C(4000000000) - static_cast<unsigned>(i)});
        Status wp;
        Check(OpenStatus(K, SealStatus(K, worst, false, nonce), wp, moved), "worst status: (opens without icons)");
        for (int i = 0; i < 6; i++) worst.icons.push_back({TitleOf(i), PictureHash(IconPic(i)), 3750});
        v = SealStatus(K, worst, false, nonce);
        Check(v.size() <= 800 && body(worst).size() <= 771 && OpenStatus(K, v, gs, moved) && gs.icons.size() == 3 && gs.games.size() == 3 && wp.games.size() == 5,
              "worst status: at most 800 bytes; three games and their three icons where five games fitted");
        printf("  the worst status carries %zu games and %zu icons in %zu bytes (%zu games without icons)\n", gs.games.size(), gs.icons.size(), v.size(),
               wp.games.size());
        // No game fits at all: the body is still within its bytes with the one icon it can have.
        worst.games.clear();
        v = SealStatus(K, worst, false, nonce);
        Check(v.size() <= 800 && OpenStatus(K, v, gs, moved) && gs.icons.size() == 1 && gs.games.empty(), "worst status: with no list at all, the one icon of the game being played");
    }

    // ---- what a reader makes of a key that is not as it must be
    {
        auto dict = [&] {
            ben::Val d = ben::Val::MakeDict();
            d.Set("v", 2).Set("n", "Prueba A").Set("s", 1).Set("t", int64_t{1790000000}).Set("p", 5).Set("c", 3).Set("g", "Juego").Set("i", frc::Unhex(id1));
            ben::Val l = ben::Val::MakeList();
            for (int i = 0; i < 10; i++) {
                ben::Val g = ben::Val::MakeList();
                g.list.push_back(frc::Unhex(TitleOf(i)));
                g.list.push_back("Juego " + std::to_string(i));
                g.list.push_back(int64_t{100});
                l.list.push_back(g);
            }
            ben::Val pc = ben::Val::MakeList();
            pc.list.push_back("");
            pc.list.push_back("Programa de PC");
            pc.list.push_back(int64_t{100});
            l.list.push_back(pc);
            d.Set("l", l);
            return d;
        };
        const std::string good = IconRecord(IconKey(TitleOf(0)), h1, 3000), good2 = IconRecord(IconKey(TitleOf(1)), h2, 3750);
        // The whole key passed over.
        struct Whole {
            const char* what;
            ben::Val y;
        } wholes[] = {
            {"21 bytes", ben::Val(good.substr(0, 21))},
            {"23 bytes", ben::Val(good + "x")},
            {"one byte", ben::Val("x")},
            {"43 bytes (a record and most of another)", ben::Val(good + good2.substr(0, 21))},
            {"an empty string", ben::Val(std::string())},
            {"a number", ben::Val(int64_t{22})},
            {"a list of records", ben::Val::MakeList()},
            {"a dictionary", ben::Val::MakeDict()},
        };
        for (const Whole& w : wholes) {
            ben::Val d = dict();
            d.Set("y", w.y);
            gs.icons = {{"left", "over", 7}};
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.nick == "Prueba A" && gs.game == "Juego" && gs.games.size() == 11 && gs.icons.empty(),
                  std::string("hostile icons: ") + w.what + " leaves the status without icons, and still read");
        }
        // One record passed over, the others taken.
        struct One {
            const char* what;
            std::string rec;
        } ones[] = {
            {"a length of 0", IconRecord(IconKey(TitleOf(2)), h2, 0)},
            {"a length of 124", IconRecord(IconKey(TitleOf(2)), h2, 124)},
            {"a length of 4501", IconRecord(IconKey(TitleOf(2)), h2, 4501)},
            {"a length of 65535, the most the record can say", IconRecord(IconKey(TitleOf(2)), h2, 65535)},
            {"the bytes of no game of the status", IconRecord(IconKey("0100abcdef999999"), h2, 3000)},
            {"bytes that are no game's at all", IconRecord(std::string(4, '\0'), h2, 3000)},
            {"a second record for a game", IconRecord(IconKey(TitleOf(0)), h2, 3000)},
        };
        for (const One& o : ones) {
            ben::Val d = dict();
            d.Set("y", good + o.rec + good2);
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.games.size() == 11 && gs.icons.size() == 2 && gs.icons[0].id == TitleOf(0) && gs.icons[0].hash == h1 &&
                      gs.icons[0].size == 3000 && gs.icons[1].id == TitleOf(1) && gs.icons[1].hash == h2 && gs.icons[1].size == 3750,
                  std::string("hostile icons: a record with ") + o.what + " is passed over, the others are taken");
        }
        {
            ben::Val d = dict();
            d.Set("y", IconRecord(IconKey(TitleOf(0)), h1, 125) + IconRecord(IconKey(TitleOf(1)), h2, 4500));
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.icons.size() == 2 && gs.icons[0].size == 125 && gs.icons[1].size == 4500,
                  "hostile icons: 125 and 4500 bytes are the shortest and the longest taken");
            // The game being played and the same game in the list: one icon.
            d = dict();
            d.Set("i", frc::Unhex(TitleOf(0))).Set("y", good + good);
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.icons.size() == 1 && gs.icons[0].id == TitleOf(0), "hostile icons: the same record twice is one icon");
            // Nine records, and sixteen (more do not fit a status): the first eight are looked at.
            std::string nine, thirty;
            for (int i = 0; i < 9; i++) nine += IconRecord(IconKey(TitleOf(i)), PictureHash(IconPic(i)), 3000);
            for (int i = 0; i < 16; i++) thirty += IconRecord(IconKey(TitleOf(i % 10)), PictureHash(IconPic(i)), 3000);
            d = dict();
            d.Set("y", nine);
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.icons.size() == 8 && gs.icons[7].id == TitleOf(7) && gs.icons[7].hash == PictureHash(IconPic(7)),
                  "hostile icons: of nine records the first eight are taken");
            d.Set("y", thirty);
            Check(sealed(d).size() <= 800 && OpenStatus(K, sealed(d), gs, moved) && gs.icons.size() == 8, "hostile icons: and of sixteen");
            d.Set("y", IconRecord(IconKey(TitleOf(0)), h1, 0) + nine);
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.icons.size() == 7 && gs.icons[0].id == TitleOf(0) && gs.icons[6].id == TitleOf(6),
                  "hostile icons: a record passed over among the first eight is not made up for by a ninth");
            // No game with a title ID in the status: nothing to tie a record to.
            ben::Val bare = ben::Val::MakeDict();
            bare.Set("v", 2).Set("n", "Prueba A").Set("t", int64_t{1790000000}).Set("y", nine);
            Check(OpenStatus(K, sealed(bare), gs, moved) && gs.icons.empty(), "hostile icons: records in a status that lists no game are all passed over");
            // A title ID longer than eight bytes is read by its first eight, and that is the game.
            d = dict();
            d.Set("i", frc::Unhex(id2) + "more").Set("y", IconRecord(IconKey(id2), h1, 3000));
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.icons.size() == 1 && gs.icons[0].id == id2 && gs.gameId == id2,
                  "hostile icons: a game is known by the eight bytes of its title ID that are read");
            d.Set("i", frc::Unhex(id2).substr(0, 7));
            Check(OpenStatus(K, sealed(d), gs, moved) && gs.icons.empty(), "hostile icons: a title ID cut short is no game an icon can belong to");
            // The game of key "i" in a status that is not "playing" is no game being played: no icon for it.
            for (int state : {0, 2}) {
                d = dict();
                d.Set("s", state).Set("i", frc::Unhex(id2)).Set("y", IconRecord(IconKey(id2), h2, 3000) + good);
                Status again;
                Check(OpenStatus(K, sealed(d), gs, moved) && gs.state == state && gs.icons.size() == 1 && gs.icons[0].id == TitleOf(0) &&
                          OpenStatus(K, SealStatus(K, gs, false, nonce), again, moved) && again.icons.size() == 1 && again.icons[0].id == TitleOf(0),
                      "hostile icons: in a status of state " + std::to_string(state) + " a record for the game of key i is passed over, as the writer leaves it out");
            }
        }
    }
}

// ---- the protocol, several users of one module over a network in this process

bool WaitFor(const std::function<bool()>& cond, double seconds) {
    auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (std::chrono::steady_clock::now() < end) {
        if (cond()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return cond();
}
template <class T> bool HasCode(const std::vector<T>& v, const std::string& code) {
    for (const auto& x : v)
        if (x.who.code == code) return true;
    return false;
}
bool FindFriend(const std::string& owner, const std::string& code, friends::Friend& out) {
    for (const auto& f : friends::List(owner))
        if (f.code == code) {
            out = f;
            return true;
        }
    return false;
}
bool IsFriend(const std::string& owner, const std::string& code, bool known = false) {
    friends::Friend f;
    return FindFriend(owner, code, f) && (!known || f.known);
}
std::string GameOf(const std::string& owner, const std::string& code) {
    friends::Friend f;
    return FindFriend(owner, code, f) && f.known && f.st.state == friends::Playing ? f.st.game : std::string();
}
void PutAs(const friends::Keys& k, const std::string& salt, const std::string& value, int64_t seq) {
    friends::MemPut(k.pub, salt, value, seq, frc::Ed25519Sign(k.seed, k.pub, dht::SignBuffer(salt, seq, value)));
}

// What the module's thread logs (one line per network operation), kept for
// the tests that look at the order things were written in.
std::mutex logM;
std::vector<std::string> logLines;
std::vector<double> logTimes; // when each line was logged (seconds, a steady clock)
void KeepLog() {
    friends::SetLog([](const std::string& l) {
        if (getenv("FRIENDS_TEST_LOG")) printf("    | %s\n", l.c_str());
        std::lock_guard<std::mutex> lk(logM);
        logLines.push_back(l);
        logTimes.push_back(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());
    });
}
std::string LogLine(long i) {
    std::lock_guard<std::mutex> lk(logM);
    return i >= 0 && static_cast<size_t>(i) < logLines.size() ? logLines[static_cast<size_t>(i)] : std::string();
}
double LogTime(long i) {
    std::lock_guard<std::mutex> lk(logM);
    return i >= 0 && static_cast<size_t>(i) < logTimes.size() ? logTimes[static_cast<size_t>(i)] : 0;
}
size_t LogSize() {
    std::lock_guard<std::mutex> lk(logM);
    return logLines.size();
}
// The index of the `nth` line from `from` on that holds both texts (-1: none).
long LogFind(const std::string& a, const std::string& b, size_t from = 0, int nth = 1) {
    std::lock_guard<std::mutex> lk(logM);
    for (size_t i = from; i < logLines.size(); i++)
        if (logLines[i].find(a) != std::string::npos && logLines[i].find(b) != std::string::npos && --nth == 0) return static_cast<long>(i);
    return -1;
}
int LogCount(const std::string& a, const std::string& b, size_t from = 0) {
    int n = 0;
    while (LogFind(a, b, from, n + 1) >= 0) n++;
    return n;
}
// A written piece of a picture; a status written with a picture named in it.
const char* const kPieceLine = "put picture piece=";
const char* const kStatusLine = "put status state=";
const char* const kNamedMark = " pic=";

// How many of a place's eight picture places hold anything at all.
int PiecesAt(const std::string& place) {
    int n = 0;
    std::string v;
    int64_t seq = 0;
    for (int i = 0; i < friends::kPicMaxChunks; i++) n += friends::MemGet(place, friends::PicSalt(i), v, seq) ? 1 : 0;
    return n;
}
// The status stored at a place, when it opens with the key and is not "moved".
bool StatusAt(const std::string& key, const std::string& place, friends::Status& st) {
    std::string v;
    int64_t seq = 0;
    bool moved = false;
    st = friends::Status();
    return friends::MemGet(place, friends::kStatusSalt, v, seq) && friends::OpenStatus(key, v, st, moved) && !moved;
}
// The picture a status names, read as a friend would: every piece there,
// opening with the key as that piece of that picture, as long as it must be,
// and the whole with that hash. `seqs`: the number each piece is stored under.
bool FetchPicture(const std::string& key, const std::string& place, const std::string& hash, size_t size, std::string& out,
                  std::vector<int64_t>* seqs = nullptr) {
    out.clear();
    if (seqs) seqs->clear();
    if (size < 1 || size > friends::kPicMaxBytes) return false;
    for (int i = 0; i < friends::PicChunks(size); i++) {
        std::string v, data;
        int64_t seq = 0;
        if (!friends::MemGet(place, friends::PicSalt(i), v, seq) || v.size() > 800 || !friends::OpenPicChunk(key, v, hash, i, data)) return false;
        if (data.size() != (std::min)(friends::kPicChunk, size - friends::kPicChunk * static_cast<size_t>(i))) return false;
        out += data;
        if (seqs) seqs->push_back(seq);
    }
    return out.size() == size && friends::PictureHash(out) == hash;
}
// True when the places `from` to `to - 1` each hold an empty piece (the mark of a picture taken back).
bool BlanksAt(const std::string& key, const std::string& place, int from, int to) {
    for (int i = from; i < to; i++) {
        std::string v, data;
        int64_t seq = 0;
        if (!friends::MemGet(place, friends::PicSalt(i), v, seq) || !friends::OpenPicChunk(key, v, std::string(friends::kPicHash, '\0'), i, data) ||
            !data.empty())
            return false;
    }
    return true;
}
// The folder friends' pictures are kept in (the tests run in the data folder), and its files.
std::string PicPath(const std::string& hash) {
    return "friendpics/" + frc::Hex(hash) + ".jpg";
}
bool FileBytes(const std::string& path, std::string& out) {
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) out.append(buf, n);
    fclose(f);
    return true;
}
// (Asked without opening the file: on Windows a file that is open cannot be
// deleted, and the module's thread may be deleting this one right now.)
bool Exists(const std::string& path) {
#ifdef _WIN32
    return _access(path.c_str(), 0) == 0;
#else
    return access(path.c_str(), F_OK) == 0;
#endif
}
bool FileIs(const std::string& path, const std::string& bytes) {
    std::string got;
    return FileBytes(path, got) && got == bytes;
}
void WriteFile(const std::string& path, const std::string& bytes) {
    if (FILE* f = fopen(path.c_str(), "wb")) {
        fwrite(bytes.data(), 1, bytes.size(), f);
        fclose(f);
    }
}
void MakePicDir() {
#ifdef _WIN32
    _mkdir("friendpics");
#else
    mkdir("friendpics", 0700);
#endif
}
// Removes the folder with whatever the tests may have left in it.
void CleanPics(std::initializer_list<std::string> more = {}) {
    std::vector<std::string> names(more);
    for (const std::string& pic : {Pic(kPicReal), Pic(kPicReal2), Pic(kPicSmall), Pic(kPicProgressive)}) {
        names.push_back(PicPath(friends::PictureHash(pic)));
        names.push_back(names.back() + ".tmp");
    }
    for (const std::string& n : names) remove(n.c_str());
#ifdef _WIN32
    _rmdir("friendpics");
#else
    rmdir("friendpics");
#endif
}
bool ReadDat(ben::Val& users);
// A value put at a place by whoever holds its key: above what is there.
bool Plant(const std::string& seed, const std::string& salt, const std::string& value) {
    const std::string pub = frc::Ed25519Public(seed);
    std::string v;
    int64_t seq = 0;
    friends::MemGet(pub, salt, v, seq);
    seq++;
    return friends::MemPut(pub, salt, value, seq, frc::Ed25519Sign(seed, pub, dht::SignBuffer(salt, seq, value)));
}
const char* const kFetchLine = "get picture from=";

friends::Tuning FastTuning() {
    friends::Tuning t;
    t.pollSeconds = t.watchSeconds = 0.3;
    t.republishSeconds = 2;
    t.inboxSeconds = 0.4;
    t.answerSeconds = 0.2;
    t.noteSeconds = 1;
    t.noteWriteSeconds = 5;
    t.cardSeconds = 1;
    t.resendSeconds = 1;
    t.pictureSeconds = 1;
    t.pictureRetrySeconds = 0.2;
    t.pictureChangeSeconds = 0;
    t.queriesPerSecond = 1000;
    t.iconKeepSeconds = 0; // (an icon no status lists goes at once, unless a test says otherwise)
    return t;
}

void Protocol() {
    using namespace friends;
    // A version 1 friends.dat (round 1's trial): its identity and sharing choice stay, its friends go.
    const std::string v1seed = frc::Sha256("version one");
    {
        ben::Val fr = ben::Val::MakeDict();
        fr.Set("c", "123456789012").Set("k", std::string(32, 'k')).Set("s", int64_t{1}).Set("x", 0);
        ben::Val list = ben::Val::MakeList();
        list.list.push_back(fr);
        ben::Val u = ben::Val::MakeDict();
        u.Set("on", 1).Set("id", v1seed).Set("col", 4).Set("f", list);
        ben::Val users = ben::Val::MakeDict();
        users.Set("v1owner", u);
        ben::Val root = ben::Val::MakeDict();
        root.Set("v", 1).Set("users", users);
        std::string text = ben::Encode(root);
        FILE* f = fopen("friends.dat", "wb");
        if (f) {
            fwrite(text.data(), 1, text.size(), f);
            fclose(f);
        }
    }
    UseMemoryNetwork();
    const Tuning t = FastTuning();
    SetTuning(t);
    KeepLog();
    Init(".", false);
    Check(Sharing("v1owner") && List("v1owner").empty() && Colour("v1owner", -9) == 4, "version 1 file: sharing and colour kept, its friends dropped");
    Check(OwnCode("v1owner") == CodeOf(frc::Ed25519Public(v1seed)), "version 1 file: the identity is kept and the code is made from it");
    Check(Terms("v1owner") == 1 && !PictureOn("v1owner") && !PictureWanted("v1owner"),
          "version 1 file: the terms of then (no picture named), the picture switch off");

    auto user = [](const std::string& id, const std::string& nick, int colour) {
        std::string code = OwnCode(id);
        Status st;
        st.nick = nick;
        st.colour = colour;
        SetSelf(id, st);
        SetSharing(id, true);
        return code;
    };
    // (A card is there a moment after its owner starts sharing: looked up again until found, as a person would.)
    auto look = [](const std::string& code, Look* how = nullptr, bool once = false) {
        Card c;
        Look l = Look::Busy;
        for (int tries = 0; tries < (once ? 1 : 40); tries++) {
            StartLookup(code);
            WaitFor([&] { return (l = LookupState(&c)) != Look::Busy; }, 20);
            CancelLookup();
            if (l == Look::Found) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (how) *how = l;
        return c;
    };
    auto play = [](const std::string& id, const std::string& nick, const std::string& game) {
        Status st;
        st.nick = nick;
        st.state = game.empty() ? InMenu : Playing;
        st.game = game;
        st.total = 3600;
        SetSelf(id, st);
    };

    // ---- request, accept, both see each other
    const std::string a = user("A", "Prueba A", 1), b = user("B", "Prueba B", 2);
    const Keys kA0 = DeriveKeys(a);
    Look how;
    Card cb = look(b, &how);
    Check(how == Look::Found && cb.nick == "Prueba B" && cb.colour == 2 && cb.code == b, "flow: the code's card is found (nickname and colour)");
    play("B", "Prueba B", "Secreto de B");
    Check(SendRequest("A", cb) == Sent::Sent && SendRequest("A", cb) == Sent::Already && HasCode(Outgoing("A"), b), "flow: request sent, listed as sent");
    auto t0 = std::chrono::steady_clock::now();
    Check(WaitFor([&] { return HasCode(Received("B"), a); }, 10), "flow: the request arrives");
    printf("  request arrived after %.2f s (inbox read every %.1f s)\n",
           std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), t.inboxSeconds);
    {
        auto r = Received("B");
        Check(r.size() == 1 && r[0].who.nick == "Prueba A" && r[0].who.colour == 1 && r[0].who.code == a, "flow: the request shows who asks");
    }
    std::string k1, p1;
    Check(List("A").empty() && List("B").empty() && !TestPeek("A", b, k1, p1), "flow: nothing shared before it is accepted");
    Check(Accept("B", a), "flow: accepted");
    Check(WaitFor([&] { return GameOf("A", b) == "Secreto de B" && IsFriend("B", a, true); }, 10),
          "flow: both are friends and see each other's status");
    Check(Outgoing("A").empty() && Received("B").empty(), "flow: no longer listed as requests");
    play("A", "Prueba A", "Ronda 1");
    t0 = std::chrono::steady_clock::now();
    Check(WaitFor([&] { return GameOf("B", a) == "Ronda 1"; }, 10), "flow: a change is seen by the friend");
    printf("  a change seen after %.2f s (read every %.1f s)\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(),
           t.pollSeconds);

    // ---- pictures: what a caller leaves in the status' picture fields never goes out
    // (Once for a user of the terms of before, as everyone is today; once for
    // one who has agreed to the picture and has the switch on: the hash that
    // goes out is the module's own, of a picture it was given, never this one.)
    {
        Check(Terms("A") == 1 && !PictureOn("A") && !PictureWanted("A") && Terms("nobody") == 1 && !PictureOn("nobody") && !PictureWanted("nobody"),
              "picture: a user starts with the terms of before and the switch off");
        for (int round = 0; round < 2; round++) {
            const std::string game = round == 0 ? "Ronda 1b" : "Ronda 1c", who = round == 0 ? "terms 1" : "terms 2, switch on";
            if (round == 1) {
                SetPictureOn("A", true);
                Check(PictureOn("A") && !PictureWanted("A"), "picture: the switch alone is not enough under the terms of before");
                SetTerms("A", kTermsVersion);
                Check(Terms("A") == 2 && PictureWanted("A"), "picture: wanted with the new terms, the switch on and sharing on");
            }
            Status st;
            st.nick = "Prueba A";
            st.state = Playing;
            st.game = game;
            st.total = 3600;
            st.pic = PictureHash(Pic(kPicReal));
            st.picSize = static_cast<uint32_t>(sizeof kPicReal);
            SetSelf("A", st);
            Check(WaitFor([&] { return GameOf("B", a) == game; }, 10), "picture: a status set with a picture's hash in it is published (" + who + ")");
            Friend fa;
            std::string key, place, v;
            int64_t seq = 0;
            Status got;
            bool moved = false;
            ben::Val d;
            Check(FindFriend("B", a, fa) && fa.st.pic.empty() && fa.st.picSize == 0 && TestPeek("B", a, key, place) &&
                      MemGet(place, kStatusSalt, v, seq) && OpenStatus(key, v, got, moved) && got.game == game && got.pic.empty() &&
                      got.picSize == 0 && ben::Decode(UnsealLike(key, "status", v.substr(1)), d) && !d.Get("x") && !d.Get("z"),
                  "picture: ...without the hash and the length: those are not the caller's to send (" + who + ")");
            bool any = false;
            for (int i = 0; i < kPicMaxChunks; i++) any = any || MemGet(place, PicSalt(i), v, seq);
            Check(!any, "picture: no piece of a picture is stored anywhere at the status' place (" + who + ")");
        }
        SetSharing("nobody", false);
        SetTerms("nobody", kTermsVersion);
        SetPictureOn("nobody", true);
        Check(Terms("nobody") == 2 && PictureOn("nobody") && !PictureWanted("nobody"), "picture: not wanted for a user who does not share, whatever else");
        SetPictureOn("A", false);
        Check(Terms("A") == 2 && !PictureWanted("A"), "picture: not wanted with the switch off");
        SetPictureOn("A", true);
        SetTerms("A", 1);
        Check(PictureOn("A") && Terms("A") == 1 && !PictureWanted("A"), "picture: not wanted under the terms of before");
        SetTerms("A", -7);
        SetPictureOn("A", false);
        Check(Terms("A") == 1 && !PictureOn("A"), "picture: the terms are never below 1");
        play("A", "Prueba A", "Ronda 1");
        Check(WaitFor([&] { return GameOf("B", a) == "Ronda 1"; }, 10), "picture: (back to the status of before)");
    }

    // ---- pictures: the sender
    const std::string real = Pic(kPicReal), real2 = Pic(kPicReal2);
    const std::string hReal = PictureHash(real), hReal2 = PictureHash(real2);
    {
        std::string aKey, aPlace;
        TestOwnPlace("A", aKey, aPlace);
        Status st;
        Friend fa;
        std::string got;
        auto pause = [] { std::this_thread::sleep_for(std::chrono::milliseconds(700)); };
        // B's copy of A's status, once it shows `game`.
        auto seenBy = [&](const std::string& game) { return WaitFor([&] { return GameOf("B", a) == game; }, 10) && FindFriend("B", a, fa); };
        // Nothing of a picture anywhere: not in the status, not at the places, never written.
        auto nothing = [&](const std::string& game, const std::string& who) {
            play("A", "Prueba A", game);
            const bool seen = seenBy(game);
            pause();
            Check(seen && fa.st.pic.empty() && fa.st.picSize == 0 && StatusAt(aKey, aPlace, st) && st.game == game && st.pic.empty() && st.picSize == 0,
                  "sender: the status names no picture (" + who + ")");
            Check(PiecesAt(aPlace) == 0, "sender: no piece of the picture is stored at the status' place (" + who + ")");
            Check(LogCount(kPieceLine, "") == 0 && LogCount(kStatusLine, kNamedMark) == 0 && LogCount("picture", "") == 0,
                  "sender: no write of a piece, and no status naming a picture, was ever made (" + who + ")");
        };

        // What is refused as a picture (tried on a user who shares nothing).
        const std::string small = Pic(kPicSmall);
        const std::string longest = Insert(small, small.size() - 2, std::string(kPicSendBytes - small.size(), '\0'));
        Check(longest.size() == 4500 && SetPicture("nobody", longest) && SetPicture("nobody", small), "sender: a picture of 4500 bytes is taken");
        Check(!SetPicture("nobody", Insert(longest, longest.size() - 2, std::string(1, '\0'))) && PictureCheck(Insert(longest, longest.size() - 2, std::string(1, '\0'))),
              "sender: one of 4501 bytes is refused, though a reader would take it");
        Check(!SetPicture("nobody", "not a picture") && !SetPicture("nobody", Pic(kPicProgressive)) && !SetPicture("nobody", Pic(kPicMeta)) &&
                  !SetPicture("nobody", Pic(kPicWide)) && !SetPicture("nobody", real.substr(0, real.size() - 1)),
              "sender: bytes that are no picture of the accepted kind are refused");

        // Terms of before with the switch on; new terms with the switch off.
        Check(Terms("A") == 1 && !PictureOn("A") && Sharing("A"), "sender: (A shares under the terms of before)");
        SetPictureOn("A", true);
        Check(SetPicture("A", real) && !PictureWanted("A"), "sender: a picture handed over under the terms of before is taken, and held");
        nothing("Ronda 2a", "terms 1, switch on");
        SetPictureOn("A", false);
        SetTerms("A", kTermsVersion);
        Check(SetPicture("A", real2) && SetPicture("A", real) && !PictureWanted("A"), "sender: and so with the new terms and the switch off");
        nothing("Ronda 2b", "terms 2, switch off");
        // A user who does not share, and one who shares but has no friend.
        std::string nKey, nPlace, sKey, sPlace;
        TestOwnPlace("nobody", nKey, nPlace);
        Check(Terms("nobody") == 2 && PictureOn("nobody") && !Sharing("nobody"), "sender: (a user with the new terms and the switch on who does not share)");
        user("solo", "Solo", 1);
        SetTerms("solo", kTermsVersion);
        SetPictureOn("solo", true);
        TestOwnPlace("solo", sKey, sPlace);
        Check(PictureWanted("solo") && SetPicture("solo", real2), "sender: (a user who may show a picture and has no friend)");
        nothing("Ronda 2c", "others: not sharing, no friend");
        Check(PiecesAt(nPlace) == 0 && !StatusAt(nKey, nPlace, st) && PiecesAt(sPlace) == 0 && !StatusAt(sKey, sPlace, st),
              "sender: nothing at the place of the user who does not share, nor of the one without friends");

        // The switch on: the pieces first, then the status names the picture.
        // (Looked at as often as the test can: whenever the status names a
        // picture, all of it must be there to fetch.)
        bool early = false;
        auto arrives = [&](const std::string& hash, const std::string& bytes, std::vector<int64_t>* seqs) {
            return WaitFor([&] {
                if (!StatusAt(aKey, aPlace, st) || st.pic.empty()) return false;
                if (st.pic != hash || st.picSize != bytes.size() || !FetchPicture(aKey, aPlace, st.pic, st.picSize, got, seqs) || got != bytes) early = true;
                return true;
            }, 10);
        };
        std::vector<int64_t> seqs, seqs2;
        size_t mark = LogSize();
        SetPictureOn("A", true);
        Check(PictureWanted("A") && arrives(hReal, real, &seqs) && !early, "sender: with the new terms and the switch on, the status names the picture, all of it there");
        const long sixth = LogFind(kPieceLine, "", mark, 6), firstNamed = LogFind(kStatusLine, kNamedMark + frc::Hex(hReal.substr(0, 4)), mark);
        Check(sixth >= 0 && firstNamed > sixth && LogFind(kPieceLine, "piece=5/6", mark) >= 0,
              "sender: all six pieces were written before the first status that names the picture");
        Check(seqs.size() == 6 && std::count(seqs.begin(), seqs.end(), seqs[0]) == 6 && PiecesAt(aPlace) == 6,
              "sender: six pieces under one number, and nothing at the other two places");
        Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.st.pic == hReal && fa.st.picSize == real.size(); }, 10),
              "sender: the friend's copy of the status names the picture");
        Check(!FetchPicture(kA0.seal, aPlace, hReal, real.size(), got) && !FetchPicture(aPlace, aPlace, hReal, real.size(), got),
              "sender: the pieces do not open with what a stranger with the code has");

        // Kept alive: written again as the same bytes under the same number.
        std::vector<std::string> before;
        for (int i = 0; i < 6; i++) {
            std::string v;
            int64_t seq = 0;
            MemGet(aPlace, PicSalt(i), v, seq);
            before.push_back(v);
        }
        mark = LogSize();
        Check(WaitFor([&] { return LogCount(kPieceLine, " refresh", mark) >= 12; }, 10), "sender: every piece is written again after a while");
        bool same = FetchPicture(aKey, aPlace, hReal, real.size(), got, &seqs2) && seqs2 == seqs;
        for (int i = 0; i < 6; i++) {
            std::string v;
            int64_t seq = 0;
            same = same && MemGet(aPlace, PicSalt(i), v, seq) && v == before[static_cast<size_t>(i)];
        }
        Check(same && SetPicture("A", real), "sender: ...as the same bytes under the same number (and handing the same picture over again changes nothing)");

        // Another picture: the status names the old one until the new one is whole.
        bool gap = false;
        early = false;
        mark = LogSize();
        Check(SetPicture("A", real2) && WaitFor([&] {
                  if (!StatusAt(aKey, aPlace, st)) return false;
                  if (st.pic != hReal && st.pic != hReal2) gap = true;
                  if (st.pic != hReal2) return false;
                  if (st.picSize != real2.size() || !FetchPicture(aKey, aPlace, hReal2, real2.size(), got, &seqs2) || got != real2) early = true;
                  return true;
              }, 10) && !gap && !early,
              "sender: another picture is named once it is whole, and the one before until then");
        {
            const long last = LogFind(kPieceLine, "piece=1/2", mark), firstNew = LogFind(kStatusLine, kNamedMark + frc::Hex(hReal2.substr(0, 4)), mark);
            Check(last >= 0 && firstNew > last && LogFind(kPieceLine, "piece=0/2", mark) >= 0 && LogFind(kPieceLine, "piece=0/2", mark) < firstNew,
                  "sender: both its pieces were written before the first status that names it");
        }
        Check(seqs2.size() == 2 && seqs2[0] == seqs2[1] && seqs2[0] > seqs[0], "sender: its pieces go under a higher number");
        Check(WaitFor([&] { return BlanksAt(aKey, aPlace, 2, 6); }, 10) && PiecesAt(aPlace) == 6 && !FetchPicture(aKey, aPlace, hReal, real.size(), got),
              "sender: the places the longer picture used beyond the new one's are written over with empty pieces");
        Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.st.pic == hReal2 && fa.st.picSize == real2.size(); }, 10), "sender: the friend's copy names the new picture");

        // Taken back, four ways; and shown again.
        auto gone = [&](const std::string& how) {
            Check(!PictureWanted("A") || how == "no picture",
                  "sender: (" + how + ": the picture is not wanted)");
            Check(WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.pic.empty() && st.picSize == 0 && BlanksAt(aKey, aPlace, 0, 6); }, 10),
                  "sender: " + how + ": the status stops naming the picture and every place holds an empty piece");
            Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.st.pic.empty() && fa.st.picSize == 0; }, 10) && fa.st.nick == "Prueba A",
                  "sender: " + how + ": the friend's copy names none");
            Check(!FetchPicture(aKey, aPlace, hReal2, real2.size(), got) && !FetchPicture(aKey, aPlace, hReal, real.size(), got),
                  "sender: " + how + ": no piece of either picture is left");
        };
        auto back = [&](const std::string& how) {
            early = false;
            const std::vector<int64_t> was = seqs2;
            Check(PictureWanted("A") && arrives(hReal2, real2, &seqs2) && !early && seqs2.size() == 2 && seqs2[0] > was[0] && BlanksAt(aKey, aPlace, 2, 6),
                  "sender: " + how + ": the picture is written again, above the empty pieces, and named once it is whole");
            Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.st.pic == hReal2; }, 10), "sender: " + how + ": the friend's copy names it again");
        };
        SetPictureOn("A", false);
        gone("switch off");
        SetPictureOn("A", true);
        back("switch on");
        SetTerms("A", 1);
        gone("terms of before");
        SetTerms("A", kTermsVersion);
        back("new terms");
        Check(SetPicture("A", ""), "sender: no picture is handed over (a disc was chosen)");
        gone("no picture");
        SetPictureOn("A", false);
        SetPictureOn("A", true);
        pause();
        Check(PictureWanted("A") && StatusAt(aKey, aPlace, st) && st.pic.empty() && BlanksAt(aKey, aPlace, 0, 6),
              "sender: with no picture handed over, the switch brings nothing back");
        Check(SetPicture("A", real2), "sender: (the picture is handed over again)");
        back("a picture again");

        // Taken back, looked at closely: what is written first, what happens
        // to a write that is on its way, and to a place that cannot be written.
        {
            Tuning quick = t;
            quick.answerSeconds = 0.05;  // (an empty piece is written again after half a second, and again three seconds later)
            quick.pictureSeconds = 1000; // (no piece is written again by itself)
            SetTuning(quick);
            // A piece of the six-piece picture at a place, as a friend reads it; the status naming it, all of it there.
            auto realAt = [&](int i) {
                std::string v, data;
                int64_t seq = 0;
                return MemGet(aPlace, PicSalt(i), v, seq) && OpenPicChunk(aKey, v, hReal, i, data) && !data.empty();
            };
            auto named6 = [&] { return WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.pic == hReal && FetchPicture(aKey, aPlace, hReal, real.size(), got); }, 10); };
            // How many statuses naming a picture, logged from `from` on, were stored on a node.
            auto namedStored = [&](size_t from) {
                int n = 0;
                for (int k = 1;; k++) {
                    const long at = LogFind(kStatusLine, kNamedMark, from, k);
                    if (at < 0) return n;
                    n += LogLine(at).find(" stored=0/") == std::string::npos ? 1 : 0;
                }
            };
            Check(SetPicture("A", real) && named6() && WaitFor([&] { return FindFriend("B", a, fa) && fa.st.pic == hReal; }, 10),
                  "taken back: (the six-piece picture is out and named)");

            // The status that stops naming the picture is written before any
            // empty piece, also when the status changes again at that moment.
            mark = LogSize();
            SetPictureOn("A", false);
            play("A", "Prueba A", "Ronda 2d");
            Check(WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.game == "Ronda 2d" && st.pic.empty() && BlanksAt(aKey, aPlace, 0, 6); }, 10),
                  "taken back: (the status names none and every place holds an empty piece)");
            {
                long bare = -1;
                for (int k = 1; bare < 0; k++) {
                    const long at = LogFind(kStatusLine, "", mark, k);
                    if (at < 0) break;
                    if (LogLine(at).find(kNamedMark) == std::string::npos) bare = at;
                }
                const long blank = LogFind("put picture blank", "", mark);
                Check(bare >= 0 && blank > bare, "taken back: the status that no longer names the picture is written before the first empty piece");
                Check(namedStored(mark) == 0 && LogCount(kPieceLine, "", mark) == 0, "taken back: no status naming it, and no piece, is stored after that moment");
            }
            // Each empty piece three times, the later ones as the same bytes under the same number.
            {
                std::string v0, v1;
                int64_t seq0 = 0, seq1 = 0;
                MemGet(aPlace, PicSalt(5), v0, seq0);
                Check(WaitFor([&] { return LogCount("put picture blank", "", mark) >= 18; }, 10) && LogCount("put picture blank piece=5", " refresh", mark) == 2 &&
                          MemGet(aPlace, PicSalt(5), v1, seq1) && v1 == v0 && seq1 == seq0,
                      "taken back: each empty piece is written three times in all, the same bytes under the same number");
                std::this_thread::sleep_for(std::chrono::milliseconds(800));
                ben::Val users;
                bool left = false;
                if (ReadDat(users) && users.Get("A") && users.Get("A")->Get("e"))
                    for (const auto& e : users.Get("A")->Get("e")->list) left = left || e.Int_("k") == 4;
                Check(LogCount("put picture blank", "", mark) == 18 && !left, "taken back: and no more after that");
            }

            // A piece on its way (the nodes are being found) when the switch goes off: stopped, never stored.
            MemTrouble(aPlace, PicSalt(3), 2.0, false);
            mark = LogSize();
            SetPictureOn("A", true);
            Check(WaitFor([&] { return realAt(2); }, 5) && !realAt(3), "in flight: (pieces 0 to 2 are stored, piece 3 is on its way)");
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            SetPictureOn("A", false);
            MemTrouble(aPlace, PicSalt(3), 0, false);
            {
                bool leaked = false;
                const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (std::chrono::steady_clock::now() < until) {
                    leaked = leaked || realAt(3);
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                const long line = LogFind(kPieceLine, "piece=3/6", mark);
                Check(!leaked && line >= 0 && LogLine(line).find(" stored=0/0") != std::string::npos && LogCount(kPieceLine, "piece=3/6", mark) == 1,
                      "in flight: a piece on its way when the switch goes off is stopped: it is stored nowhere, then or later");
                Check(LogCount(kPieceLine, "piece=4/6", mark) == 0 && LogCount(kPieceLine, "piece=5/6", mark) == 0 && BlanksAt(aKey, aPlace, 0, 6) &&
                          StatusAt(aKey, aPlace, st) && st.pic.empty(),
                      "in flight: no further piece is written, and the places it did reach are written over");
            }

            // A status naming the picture on its way when the switch goes off: stopped as well.
            SetPictureOn("A", true);
            Check(named6(), "in flight: (the picture is out and named again)");
            MemTrouble(aPlace, kStatusSalt, 4.0, false);
            play("A", "Prueba A", "Ronda 2e");
            std::this_thread::sleep_for(std::chrono::milliseconds(3000)); // (by now a status naming it is on its way, whichever was due first)
            mark = LogSize();
            SetPictureOn("A", false);
            MemTrouble(aPlace, kStatusSalt, 0, false);
            Check(WaitFor([&] { return LogFind(kStatusLine, kNamedMark, mark) >= 0; }, 6) && namedStored(mark) == 0,
                  "in flight: a status naming the picture on its way when the switch goes off is stopped: stored nowhere");
            Check(WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.game == "Ronda 2e" && st.pic.empty() && BlanksAt(aKey, aPlace, 0, 6); }, 10) && namedStored(mark) == 0,
                  "in flight: the status written after it names none");

            // A place that cannot be written does not hold up the others...
            SetPictureOn("A", true);
            Check(named6(), "failing place: (the picture is out and named again)");
            MemTrouble(aPlace, PicSalt(5), 0, true);
            SetPictureOn("A", false);
            Check(WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.pic.empty() && BlanksAt(aKey, aPlace, 0, 5); }, 10) && realAt(5),
                  "failing place: a place that cannot be written does not keep the others from being written over");
            // ...and is not forgotten when the picture comes back and goes
            // again before its new pieces have got that far.
            MemTrouble(aPlace, PicSalt(1), 3.0, false);
            SetPictureOn("A", true);
            Check(WaitFor([&] { return realAt(0); }, 5) && !realAt(1) && realAt(5), "failing place: (shown again: piece 0 is stored, piece 1 on its way, place 5 as it was)");
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            MemTrouble(aPlace, PicSalt(5), 0, false);
            SetPictureOn("A", false);
            MemTrouble(aPlace, PicSalt(1), 0, false);
            Check(WaitFor([&] { return BlanksAt(aKey, aPlace, 0, 6); }, 10) && StatusAt(aKey, aPlace, st) && st.pic.empty(),
                  "failing place: taken back again at once, the place that still held a piece from before is written over too");
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            Check(BlanksAt(aKey, aPlace, 0, 6) && !FetchPicture(aKey, aPlace, hReal, real.size(), got), "failing place: and stays so");

            SetTuning(t);
            SetPictureOn("A", true);
            Check(SetPicture("A", real2), "taken back: (the two-piece picture is handed over again)");
            back("after all that");
        }
        // Sharing off: the goodbye names no picture, and the places are written over although the user no longer shares.
        mark = LogSize();
        SetSharing("A", false);
        Check(WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.state == SignedOff && BlanksAt(aKey, aPlace, 0, 6); }, 10) && st.pic.empty() && st.picSize == 0,
              "sender: sharing off: the last status names no picture and every place holds an empty piece");
        // (From the first empty piece on: a write already on its way when sharing went off may still be logged before it.)
        const long blank = LogFind("put picture blank", "", mark);
        mark = blank >= 0 ? static_cast<size_t>(blank) : mark;
        Check(blank >= 0 && LogCount(kStatusLine, kNamedMark, mark) == 0 && LogCount(kPieceLine, "", mark) == 0,
              "sender: sharing off: nothing of the picture was written after it");
        Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.st.state == SignedOff && fa.st.pic.empty(); }, 10), "sender: sharing off: the friend's copy names none");
        pause();
        Check(LogCount(kStatusLine, kNamedMark, mark) == 0 && LogCount(kPieceLine, "", mark) == 0 && BlanksAt(aKey, aPlace, 0, 6),
              "sender: sharing off: and nothing later either");
        SetSharing("A", true);
        back("sharing on");
        play("A", "Prueba A", "Ronda 1");
        Check(seenBy("Ronda 1") && fa.st.pic == hReal2, "sender: (back to the status of before, the picture named)");
    }

    // ---- pictures: the receiver (B, of A's picture)
    const std::string xReal = frc::Hex(hReal), xReal2 = frc::Hex(hReal2);
    {
        std::string aKey, aPlace, got;
        TestOwnPlace("A", aKey, aPlace);
        Status st;
        Friend fa, fb;
        // What B is shown A with ("" is the disc). Whatever it names, the
        // module must hold those very bytes, and they must be a picture.
        bool torn = false;
        auto shown = [&]() -> std::string {
            Friend f;
            std::string bytes;
            for (int tries = 0; tries < 5; tries++) { // (it may change between the two calls)
                if (!FindFriend("B", a, f)) return "?";
                if (f.pic.empty()) return f.pic;
                if (!PictureOf(f.pic, bytes)) continue;
                if (frc::Hex(PictureHash(bytes)) != f.pic || !PictureCheck(bytes)) torn = true;
                return f.pic;
            }
            torn = true;
            return f.pic;
        };
        auto named = [&](const std::string& hash, const std::string& bytes) {
            return WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.pic == hash && FetchPicture(aKey, aPlace, hash, bytes.size(), got); }, 10) &&
                   WaitFor([&] { return FindFriend("B", a, fa) && fa.st.pic == hash; }, 10);
        };
        Check(WaitFor([&] { return shown() == xReal2; }, 10) && PictureOf(xReal2, got) && got == real2,
              "receiver: the friend is shown with the picture, its bytes identical to those handed over");
        Check(FileIs(PicPath(hReal2), real2) && !Exists(PicPath(hReal2) + ".tmp"), "receiver: and it is kept as a file in friendpics, named by its hash");
        Check(!PictureOf(xReal, got) && got.empty() && !PictureOf("", got) && !PictureOf(std::string(32, 'g'), got) && !PictureOf(xReal2.substr(1), got) &&
                  !PictureOf(xReal2 + "00", got) && !PictureOf(frc::Hex(hReal2.substr(0, 15)) + "zz", got),
              "receiver: no bytes for a name that is not that of a picture held");
        TestSetPicture(xReal, real);
        Check(!PictureOf(xReal, got), "receiver: with a network, nothing is put among the pictures by hand");
        Check(FindFriend("A", b, fb) && fb.pic.empty() && fb.st.pic.empty(), "receiver: a friend who shows no picture is shown with none");

        // Another picture: shown once it is whole, the one before until then.
        // (Twice, the second within pictureChangeSeconds of the first.)
        Tuning slow = t;
        slow.pictureChangeSeconds = 3;
        SetTuning(slow);
        bool lost = false;
        auto becomes = [&](const std::string& from, const std::string& to) {
            return WaitFor([&] {
                const std::string x = shown();
                lost = lost || (x != from && x != to);
                return x == to;
            }, 15);
        };
        Check(SetPicture("A", real) && becomes(xReal2, xReal) && !lost && PictureOf(xReal, got) && got == real && FileIs(PicPath(hReal), real),
              "receiver: another picture is shown once it is whole; until then the one before, never the disc");
        const auto t1 = std::chrono::steady_clock::now();
        Check(WaitFor([&] { return !PictureOf(xReal2, got) && !Exists(PicPath(hReal2)); }, 5), "receiver: the picture that was replaced is dropped, its file deleted");
        Check(SetPicture("A", real2) && named(hReal2, real2) && shown() == xReal && PictureOf(xReal, got) && got == real && !PictureOf(xReal2, got),
              "receiver: the status names the next one, all of it there: still shown with the one held");
        Check(becomes(xReal, xReal2) && !lost && std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() >= 2.5 && PictureOf(xReal2, got) && got == real2,
              "receiver: a friend's next picture is not begun until pictureChangeSeconds after the last one was");

        // Taken back: the disc at once.
        Tuning held = t;
        held.pictureChangeSeconds = 600;
        held.pictureSeconds = 1000; // (A writes no piece again: what the test puts there stays)
        SetTuning(held);
        Check(SetPicture("A", "") && WaitFor([&] { return shown().empty() && !PictureOf(xReal2, got) && !Exists(PicPath(hReal2)); }, 10),
              "receiver: taken back by the friend: the disc, and the picture is dropped, its file deleted");

        ben::Val users;
        const std::string aSeed = ReadDat(users) && users.Get("A") ? users.Get("A")->Str_("gs") : std::string();
        Check(aSeed.size() == 32 && frc::Ed25519Public(aSeed) == aPlace, "receiver: (the test has the key of A's status place, as only A does)");

        // A picture whose pieces do not make its hash: one piece is A's own
        // seal over other bytes of the right length.
        size_t mark = LogSize();
        Check(SetPicture("A", real) && named(hReal, real) && shown().empty() && LogCount(kFetchLine + a, "", mark) == 0,
              "receiver: (a new picture is named; B has not begun to fetch it)");
        std::string wrong = real.substr(3 * kPicChunk, kPicChunk);
        wrong[100] ^= 1;
        Check(aSeed.size() == 32 && Plant(aSeed, PicSalt(3), SealPicChunk(aKey, hReal, 3, wrong)), "receiver: (piece 3 written over)");
        held.pictureChangeSeconds = 0;
        SetTuning(held);
        Check(WaitFor([&] { return LogFind("picture from=" + a, " refused", mark) >= 0; }, 10) && shown().empty() && !PictureOf(xReal, got) &&
                  !Exists(PicPath(hReal)) && !Exists(PicPath(hReal) + ".tmp"),
              "receiver: a picture whose pieces do not make the hash named is refused: the disc, nothing kept");
        const int gets = LogCount(kFetchLine + a, "", mark);
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        Check(gets == 6 && LogCount(kFetchLine + a, "", mark) == gets && shown().empty() && FindFriend("B", a, fa) && fa.st.pic == hReal,
              "receiver: and it is not fetched again while the status goes on naming it");

        // A piece written over with something that is no piece: the disc
        // stays and the piece is asked for again, until it is there.
        held.pictureChangeSeconds = 600;
        SetTuning(held);
        mark = LogSize();
        Check(SetPicture("A", real2) && named(hReal2, real2) && shown().empty() && LogCount(kFetchLine + a, "", mark) == 0,
              "receiver: (another picture is named; B has not begun to fetch it)");
        Check(aSeed.size() == 32 && Plant(aSeed, PicSalt(1), std::string(1, 2) + frc::RandomBytes(300)), "receiver: (piece 1 written over with random bytes)");
        held.pictureChangeSeconds = 0;
        SetTuning(held);
        Check(WaitFor([&] { return LogCount(kFetchLine + a + " piece=1/2", " found=0", mark) >= 3; }, 10) && shown().empty() && !PictureOf(xReal2, got),
              "receiver: a piece that is not there is asked for again and again; the disc stays");
        Check(LogCount(kFetchLine + a + " piece=0/2", "", mark) == 1 && LogCount(kFetchLine + a + " piece=0/2", " found=1", mark) == 1,
              "receiver: the piece already read is not asked for again");
        {
            // Each wait twice the one before: pictureRetrySeconds (0.2 here), then 0.4, then 0.8.
            const std::string miss = kFetchLine + a + " piece=1/2";
            Check(WaitFor([&] { return LogCount(miss, " found=0", mark) >= 4; }, 10), "receiver: (asked for a fourth time)");
            double at[4];
            for (int k = 0; k < 4; k++) at[k] = LogTime(LogFind(miss, " found=0", mark, k + 1));
            Check(at[1] - at[0] >= 0.19 && at[2] - at[1] >= 0.39 && at[3] - at[2] >= 0.79 && at[1] - at[0] < 0.39,
                  "receiver: each time after a wait twice as long as the one before");
        }
        Check(aSeed.size() == 32 && Plant(aSeed, PicSalt(1), SealPicChunk(aKey, hReal2, 1, real2.substr(kPicChunk))), "receiver: (piece 1 put back)");
        RefreshNow();
        Check(WaitFor([&] { return shown() == xReal2; }, 10) && PictureOf(xReal2, got) && got == real2 && FileIs(PicPath(hReal2), real2),
              "receiver: once the piece is there the picture arrives, identical");
        Check(!torn, "receiver: whatever picture a friend was shown with all along, the module held its bytes");
        SetTuning(t);
    }

    // ---- someone who only has A's code
    const Keys kA = kA0;
    Person X = MakePerson("X", "Impostor", 3);
    {
        std::string v;
        int64_t seq = 0;
        Card c;
        bool open = false;
        Check(MemGet(kA.pub, kCardSalt, v, seq) && OpenCard(kA, a, v, c, open) && open && c.nick == "Prueba A",
              "stranger: reads the card (nickname and colour)");
        bool anything = false;
        Status st;
        bool moved = false;
        Envelope e;
        const int64_t day = DayOf(UnixNow());
        for (int64_t d = day - 1; d <= day + 1; d++)
            for (int i = 0; i < kInboxSlots; i++)
                if (MemGet(kA.pub, InboxSalt(d, i), v, seq))
                    for (const std::string& k : {kA.seal, kA.seed})
                        anything = anything || OpenStatus(k, v, st, moved) || OpenRequest(X.pub, X.dhSecret, X.dh, v, e) ||
                                   v.find("Ronda") != std::string::npos;
        for (const std::string& k : {kA.seal, kA.seed, kA.pub})
            anything = anything || (MemGet(kA.pub, kStatusSalt, v, seq) && OpenStatus(k, v, st, moved));
        Check(!anything, "stranger: no status, game or request anywhere the code leads");
    }

    // ---- removal: ends it for both, and the removed one reads nothing published after it
    // (A has a second friend, K, who must follow A's status to its new place.)
    const std::string kk = user("K", "Prueba K", 6);
    Check(SendRequest("K", look(a)) == Sent::Sent && WaitFor([&] { return HasCode(Received("A"), kk); }, 10) && Accept("A", kk) &&
              WaitFor([&] { return GameOf("K", a) == "Ronda 1"; }, 10),
          "remove: A has a second friend, K");
    std::string oldKey, oldPlace, bKey, bPlace;
    Check(TestPeek("B", a, oldKey, oldPlace) && TestPeek("A", b, bKey, bPlace), "remove: each holds the other's status key and place");
    {
        Friend fk;
        std::string got;
        Check(WaitFor([&] { return FindFriend("K", a, fk) && fk.st.pic == hReal2; }, 10) && FetchPicture(oldKey, oldPlace, hReal2, real2.size(), got) && got == real2,
              "remove: (A's picture is named in K's copy of the status, and B can fetch it)");
    }
    {
        Friend fk;
        Check(WaitFor([&] { return FindFriend("K", a, fk) && fk.pic == xReal2; }, 10), "remove: (K is shown A with its picture, as B is)");
    }
    const size_t removeMark = LogSize();
    Remove("A", b);
    Check(!IsFriend("A", b), "remove: gone from A's list at once");
    bool sawSecret = false, kLost = false;
    // (K's copy of A's status must name the picture all along: at the new
    // place the status names it from the first one written there.)
    auto watchK = [&] {
        Friend fk;
        kLost = kLost || !FindFriend("K", a, fk) || fk.st.pic != hReal2 || fk.pic != xReal2;
    };
    Check(WaitFor([&] {
              sawSecret = sawSecret || GameOf("B", a) == "Secreto";
              watchK();
              return !IsFriend("B", a);
          }, 10),
          "remove: gone from B's list too");
    play("A", "Prueba A", "Secreto");
    WaitFor([&] {
        sawSecret = sawSecret || GameOf("B", a) == "Secreto";
        watchK();
        return false;
    }, 2.5);
    std::string newKey, newPlace;
    TestOwnPlace("A", newKey, newPlace);
    {
        std::string v;
        int64_t seq = 0;
        Status st;
        bool moved = false;
        Check(newKey != oldKey && newPlace != oldPlace, "remove: A's status has a new key and a new place");
        Check(MemGet(oldPlace, kStatusSalt, v, seq) && OpenStatus(oldKey, v, st, moved) && moved && st.game.empty() && st.nick.empty(),
              "remove: the old place only says 'moved'");
        Check(MemGet(newPlace, kStatusSalt, v, seq) && !OpenStatus(oldKey, v, st, moved) && OpenStatus(newKey, v, st, moved) && st.game == "Secreto",
              "remove: what A publishes now does not open with the key B had");
    }
    Check(WaitFor([&] { return GameOf("K", a) == "Secreto"; }, 10), "remove: K, still a friend, follows A's status to the new place");
    {
        Status st;
        std::string got;
        std::vector<int64_t> seqs;
        Check(WaitFor([&] { return StatusAt(newKey, newPlace, st) && st.pic == hReal2 && FetchPicture(newKey, newPlace, hReal2, real2.size(), got, &seqs); }, 10) &&
                  got == real2 && PiecesAt(newPlace) == 2,
              "remove: the picture is at the new place too, named by the status there");
        Check(!FetchPicture(oldKey, newPlace, hReal2, real2.size(), got) && !BlanksAt(oldKey, newPlace, 0, 1),
              "remove: its pieces there do not open with the key B had");
        Friend fk;
        Check(!kLost && FindFriend("K", a, fk) && fk.st.pic == hReal2 && fk.st.picSize == real2.size(), "remove: K's copy of the status named the picture all along");
        Check(fk.pic == xReal2 && PictureOf(xReal2, got) && got == real2 && LogCount(kFetchLine, "", removeMark) == 0,
              "remove: K was shown A with the picture all along and fetched nothing; B, removed, asked for nothing either");
    }
    Check(!sawSecret, "remove: B never showed anything published after the removal");
    {
        std::string kb2, pb2;
        TestOwnPlace("B", kb2, pb2);
        Check(pb2 != bPlace && kb2 != bKey, "remove: B's status moved as well (A's old copy of B's key opens nothing new)");
    }

    // ---- decline: the asker is told nothing
    const std::string c = user("C", "Prueba C", 3);
    Card ca = look(a);
    Check(SendRequest("C", ca) == Sent::Sent, "decline: C asks A");
    Check(WaitFor([&] { return HasCode(Received("A"), c); }, 10), "decline: A sees it");
    Decline("A", c);
    Check(!WaitFor([&] { return HasCode(Received("A"), c); }, 3), "decline: it does not come back with C's copies");
    Check(HasCode(Outgoing("C"), a) && !IsFriend("C", a) && !IsFriend("A", c), "decline: for C it stays waiting; nobody is a friend");

    // ---- withdraw
    const std::string d = user("D", "Prueba D", 4);
    Check(SendRequest("D", ca) == Sent::Sent, "withdraw: D asks A");
    Check(WaitFor([&] { return HasCode(Received("A"), d); }, 10), "withdraw: A sees it");
    Withdraw("D", a);
    Check(Outgoing("D").empty(), "withdraw: gone from D's sent list");
    Check(WaitFor([&] { return !HasCode(Received("A"), d); }, 10), "withdraw: gone from A's list too");

    // ---- two requests at once
    const std::string e = user("E", "Prueba E", 5), f = user("F", "Prueba F", 6), g = user("G", "Prueba G", 7);
    Card cg = look(g);
    Check(SendRequest("E", cg) == Sent::Sent && SendRequest("F", cg) == Sent::Sent, "two at once: E and F ask G together");
    Check(WaitFor([&] { return HasCode(Received("G"), e) && HasCode(Received("G"), f); }, 10), "two at once: both arrive");
    Accept("G", e);
    Accept("G", f);
    Check(WaitFor([&] { return IsFriend("E", g, true) && IsFriend("F", g, true) && IsFriend("G", e, true) && IsFriend("G", f, true); }, 10),
          "two at once: all friends");

    // ---- both ask each other
    const std::string h = user("H", "Prueba H", 1), i = user("I", "Prueba I", 2);
    Card ci = look(i), ch = look(h);
    SendRequest("H", ci);
    Sent second = SendRequest("I", ch);
    Check(WaitFor([&] { return IsFriend("H", i, true) && IsFriend("I", h, true); }, 10),
          std::string("both ask: friends (the second request ") + (second == Sent::Accepted ? "accepted at once)" : "met the first)"));

    // ---- the stranger with A's code tries harder
    {
        const int64_t day = DayOf(UnixNow());
        // Fills one of A's places for today with something that is not a request, under a number nobody can go above.
        PutAs(kA, InboxSalt(day, 0), std::string(1, 2) + frc::RandomBytes(200), INT64_C(4000000000000000000));
        // Leaves a request "from B" (B's identity, their signature) in another.
        ben::Val dd = ben::Val::MakeDict();
        dd.Set("v", 2).Set("k", 1).Set("c", b).Set("x", X.dh).Set("t", UnixNow()).Set("n", "Prueba B").Set("o", 2);
        std::string body = ben::Encode(dd);
        std::string plain = cb.identity + frc::Ed25519Sign(X.seed, X.pub, "dockside-request-v2" + ca.identity + body) + body;
        std::string eph = frc::Sha256("x eph"), ePub = frc::X25519Base(eph), ss = frc::X25519(eph, ca.dh);
        PutAs(kA, InboxSalt(day, 1), std::string(1, 2) + ePub + SealLike(frc::Sha256(ss + ePub + ca.dh), "request", std::string(12, '\0'), plain),
              UnixNow() + 5);
        Check(WaitFor([&] { return Troubles("A").inbox; }, 10), "stranger: A's page can say its inbox holds things that are not requests");
        Check(!HasCode(Received("A"), b), "stranger: the forged request 'from B' is not shown");
        // A real request still gets through the places left.
        const std::string j = user("J", "Prueba J", 3);
        SendRequest("J", ca);
        Check(WaitFor([&] { return HasCode(Received("A"), j); }, 10), "stranger: a real request still arrives in another place");

        // Writes a card of their own over A's.
        std::string cv;
        int64_t cseq = 0;
        MemGet(kA.pub, kCardSalt, cv, cseq);
        Card fake = X.card;
        fake.code = a;
        PutAs(kA, kCardSalt, SealCard(kA, X.seed, fake, true), cseq + 100);
        Look l2;
        Card seen = look(a, &l2, true);
        Check(l2 == Look::Unverified || (l2 == Look::Found && seen.identity == ca.identity), "stranger: their card never passes as A's");
        bool flagged = WaitFor([&] { return Troubles("A").card; }, 10);
        Check(flagged, "stranger: A sees its card was written over");
        Check(WaitFor([&] {
                  std::string v2;
                  int64_t s2 = 0;
                  Card c2;
                  bool o2 = false;
                  return MemGet(kA.pub, kCardSalt, v2, s2) && OpenCard(kA, a, v2, c2, o2) && c2.identity == ca.identity;
              }, 10),
              "stranger: A's card is written back above it");
        // Toward "E and G are no longer friends": a note at the place a stranger with G's code can work out.
        const Keys kG = DeriveKeys(g);
        std::string sv;
        int64_t ss2 = 0;
        Card gcard;
        bool gopen = false;
        Check(MemGet(kG.pub, kCardSalt, sv, ss2) && OpenCard(kG, g, sv, gcard, gopen), "stranger: G's card read");
        Note over;
        over.state = 0;
        PairKeys guess = PairKeysOf(frc::X25519(X.dhSecret, gcard.dh), gcard.identity);
        std::string nv = SealNote(guess, over, frc::RandomBytes(12));
        friends::MemPut(guess.pub, kNoteSalt, nv, UnixNow() + 10, frc::Ed25519Sign(guess.seed, guess.pub, dht::SignBuffer(kNoteSalt, UnixNow() + 10, nv)));
        play("G", "Prueba G", "Sigue aqui");
        Check(WaitFor([&] { return GameOf("E", g) == "Sigue aqui"; }, 10) && IsFriend("G", e), "stranger: cannot end a friendship it is not part of");
    }

    // ---- pictures: a removed friend's picture is not kept (H removes I)
    {
        const std::string small = Pic(kPicSmall), hSmall = PictureHash(small), xSmall = frc::Hex(hSmall);
        Friend fr;
        std::string got;
        SetTerms("I", kTermsVersion);
        SetPictureOn("I", true);
        Check(SetPicture("I", small) && WaitFor([&] { return FindFriend("H", i, fr) && fr.pic == xSmall && PictureOf(xSmall, got) && got == small; }, 10) &&
                  FileIs(PicPath(hSmall), small),
              "receiver: (H is shown I with its picture, of one piece)");
        Remove("H", i);
        Check(List("H").empty() && WaitFor([&] { return !PictureOf(xSmall, got) && !Exists(PicPath(hSmall)); }, 10),
              "receiver: a removed friend's picture is dropped, its file deleted");
    }

    // ---- pictures: a friend whose status names bytes that are no picture of
    // the accepted kind (a progressive JPEG, whole, with the right hash).
    // G stops sharing, so that the status the test writes at G's place stays.
    {
        const std::string junk = Pic(kPicProgressive), hJunk = PictureHash(junk);
        std::string gKey, gPlace, got;
        TestOwnPlace("G", gKey, gPlace);
        ben::Val users;
        SetSharing("G", false);
        Friend fr;
        Check(WaitFor([&] { return FindFriend("E", g, fr) && fr.st.state == SignedOff && FindFriend("F", g, fr) && fr.st.state == SignedOff; }, 10),
              "receiver: (G has stopped sharing; E and F see it signed off)");
        const std::string gSeed = ReadDat(users) && users.Get("G") ? users.Get("G")->Str_("gs") : std::string();
        bool planted = gSeed.size() == 32 && frc::Ed25519Public(gSeed) == gPlace && junk.size() <= kPicMaxBytes && !PictureCheck(junk);
        const int n = PicChunks(junk.size());
        for (int k = 0; k < n && planted; k++) planted = Plant(gSeed, PicSalt(k), SealPicChunk(gKey, hJunk, k, junk.substr(static_cast<size_t>(k) * kPicChunk, kPicChunk)));
        Status forged;
        forged.nick = "Prueba G";
        forged.time = UnixNow() + 100000;
        forged.pic = hJunk;
        forged.picSize = static_cast<uint32_t>(junk.size());
        const size_t mark = LogSize();
        planted = planted && Plant(gSeed, kStatusSalt, SealStatus(gKey, forged, false, frc::RandomBytes(12)));
        Check(planted, "receiver: (a status naming it, and its pieces, are at G's place)");
        Check(WaitFor([&] { return LogCount("picture from=" + g, " refused", mark) >= 2; }, 10) && FindFriend("E", g, fr) && fr.st.pic == hJunk && fr.pic.empty() &&
                  FindFriend("F", g, fr) && fr.st.pic == hJunk && fr.pic.empty() && !PictureOf(frc::Hex(hJunk), got) && !Exists(PicPath(hJunk)),
              "receiver: bytes with the hash named that are not a picture of the accepted kind are refused: the disc, nothing kept");
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        Check(LogCount(kFetchLine + g, "", mark) == 2 * n && LogCount("picture from=" + g, " taken", mark) == 0, "receiver: and not fetched again");

        // A picture cut at other places than the module cuts it: every piece
        // sealed with G's key as that piece of that picture, the whole of it
        // there, but the first piece one byte shorter than it has to be.
        const std::string cut = Pic(kPicReal), hCut = PictureHash(cut);
        planted = planted && !PictureOf(frc::Hex(hCut), got);
        size_t at = 0;
        for (int k = 0; k < PicChunks(cut.size()) && planted; k++) {
            const size_t len = k == 0 ? kPicChunk - 1 : kPicChunk;
            planted = Plant(gSeed, PicSalt(k), SealPicChunk(gKey, hCut, k, cut.substr(at, len)));
            at += len;
        }
        forged.time++;
        forged.pic = hCut;
        forged.picSize = static_cast<uint32_t>(cut.size());
        const size_t mark2 = LogSize();
        planted = planted && at >= cut.size() && Plant(gSeed, kStatusSalt, SealStatus(gKey, forged, false, frc::RandomBytes(12)));
        Check(planted, "receiver: (a status naming another picture, and its pieces cut elsewhere, are at G's place)");
        Check(WaitFor([&] { return LogCount(kFetchLine + g + " piece=0/6", " found=0", mark2) >= 4; }, 10) && LogCount("picture from=" + g, " taken", mark2) == 0 &&
                  LogCount(kFetchLine + g + " piece=1/6", "", mark2) == 0 && FindFriend("E", g, fr) && fr.st.pic == hCut && fr.pic.empty() &&
                  !PictureOf(frc::Hex(hCut), got),
              "receiver: a piece that is not as long as that piece has to be is not taken, whatever it holds");
    }

    Traffic tr = Counters();
    printf("  in-process network: %llu reads, %llu writes in all\n", static_cast<unsigned long long>(tr.gets), static_cast<unsigned long long>(tr.puts));
    Shutdown();
    {
        std::string key, place, got;
        Status st;
        TestOwnPlace("A", key, place);
        Check(StatusAt(key, place, st) && st.state == SignedOff && st.pic == hReal2 && st.picSize == real2.size() &&
                  FetchPicture(key, place, hReal2, real2.size(), got) && got == real2,
              "exit: the 'signing off' status still names the picture, and its pieces stay");
        TestOwnPlace("nobody", key, place);
        Check(PiecesAt(place) == 0 && !StatusAt(key, place, st), "exit: still nothing at the place of the user who does not share");
    }
    remove("friends.dat");
    remove("friends.dat.tmp");
    CleanPics();
}

// ---- friends.dat across starts: the terms agreed to and the picture switch
//
// The module reads its file once, at Init, so each start is a run of this
// program of its own (Stored() below starts them, one after the other, in the
// same folder): "--dat-old" starts on a file as it was written before the two
// were kept, "--dat-new" on the file that run left, "--dat-odd" on one whose
// values are not what the module writes.

void WriteDat(const ben::Val& users) {
    ben::Val root = ben::Val::MakeDict();
    root.Set("v", 2).Set("users", users);
    const std::string text = ben::Encode(root);
    FILE* f = fopen("friends.dat", "wb");
    if (f) {
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
    }
}
bool ReadDat(ben::Val& users) {
    // (Tried for a second: while the module saves, the file is away for a
    // moment on Windows, where one file is not moved over another in one step.)
    for (int tries = 0; tries < 50; tries++) {
        std::string text;
        if (FILE* f = fopen("friends.dat", "rb")) {
            char buf[4096];
            for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
            fclose(f);
            ben::Val root;
            if (ben::Decode(text, root) && root.Int_("v") == 2 && root.Get("users")) {
                users = *root.Get("users");
                return users.type == ben::Val::Dict;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}
// A user as a version of before wrote one: every key it had, and no other.
ben::Val OldUser(const std::string& name, bool sharing, bool withFriend) {
    ben::Val u = ben::Val::MakeDict();
    u.Set("on", sharing ? 1 : 0).Set("id", frc::Sha256("identity of " + name)).Set("col", 4).Set("code", "");
    u.Set("cv", "").Set("cs", 0).Set("co", 0);
    u.Set("g", 3).Set("gk", frc::Sha256("status key of " + name)).Set("gs", frc::Sha256("status place of " + name));
    ben::Val f = ben::Val::MakeList();
    if (withFriend) {
        ben::Val body = ben::Val::MakeDict();
        body.Set("v", 2).Set("n", "Amigo de antes").Set("s", 0).Set("t", int64_t{1790000000}).Set("p", 77).Set("c", 2).Set("l", ben::Val::MakeList());
        ben::Val e = ben::Val::MakeDict();
        e.Set("c", "123456789012").Set("n", "Amigo").Set("o", 2).Set("i", frc::Sha256("a friend's identity"));
        e.Set("x", frc::X25519Base(frc::Sha256("a friend's secret")));
        e.Set("k", frc::Sha256("a friend's status key")).Set("p", frc::Sha256("a friend's place")).Set("g", 1);
        e.Set("s", int64_t{1790000100}).Set("a", int64_t{1780000000}).Set("b", ben::Encode(body));
        f.list.push_back(e);
    }
    u.Set("f", f).Set("r", ben::Val::MakeList()).Set("q", ben::Val::MakeList()).Set("d", ben::Val::MakeList()).Set("e", ben::Val::MakeList());
    return u;
}

int DatOld() {
    using namespace friends;
    ben::Val users = ben::Val::MakeDict();
    users.Set("old", OldUser("old", true, true)).Set("off", OldUser("off", false, false));
    WriteDat(users);
    UseMemoryNetwork();
    Init(".", false);
    auto list = List("old");
    Check(Sharing("old") && !Sharing("off") && Colour("old", -9) == 4 && list.size() == 1 && list[0].code == "123456789012" && list[0].known &&
              list[0].st.nick == "Amigo de antes" && list[0].st.total == 77 && list[0].st.pic.empty(),
          "old file: sharing, colour and the friend with their last status are all there");
    Check(Terms("old") == 1 && !PictureOn("old") && !PictureWanted("old") && Terms("off") == 1 && !PictureOn("off") && !PictureWanted("off"),
          "old file: every user has the terms of before and the picture switch off");
    SetPictureOn("old", true);
    Check(!PictureWanted("old"), "old file: the switch alone does not make a picture wanted");
    SetTerms("old", kTermsVersion);
    Check(Terms("old") == 2 && PictureOn("old") && PictureWanted("old"), "old file: wanted once the new terms are agreed to as well");
    SetTerms("off", kTermsVersion);
    SetPictureOn("off", true);
    Check(Terms("off") == 2 && PictureOn("off") && !PictureWanted("off"), "old file: never wanted for the user who does not share");
    Shutdown();
    ben::Val now;
    Check(ReadDat(now) && now.Get("old") && now.Get("off"), "new file: written, both users in it");
    if (now.Get("old") && now.Get("off")) {
        const ben::Val &o = *now.Get("old"), &was = *users.Get("old");
        Check(o.Int_("tv") == 2 && o.Int_("px") == 1 && now.Get("off")->Int_("tv") == 2 && now.Get("off")->Int_("px") == 1 &&
                  now.Get("off")->Int_("on", 1) == 0,
              "new file: the terms and the switch are kept per user (keys tv and px)");
        bool kept = true;
        for (const char* key : {"on", "id", "col", "g", "gk", "gs"})
            kept = kept && o.Get(key) && ben::Encode(*o.Get(key)) == ben::Encode(*was.Get(key));
        for (const char* key : {"code", "cv", "cs", "co", "f", "r", "q", "d", "e"}) kept = kept && o.Get(key);
        Check(kept && o.Get("f")->list.size() == 1 && o.Get("f")->list[0].Str_("c") == "123456789012" && o.dict.size() == was.dict.size() + 2,
              "new file: everything a version of before reads is still there, as it was, with two keys more");
    }
    return failed;
}

int DatNew() {
    using namespace friends;
    UseMemoryNetwork();
    Init(".", false);
    Check(Terms("old") == 2 && PictureOn("old") && PictureWanted("old") && Sharing("old") && List("old").size() == 1,
          "new file: after another start the terms, the switch and the friend are as they were left");
    Check(Terms("off") == 2 && PictureOn("off") && !PictureWanted("off") && !Sharing("off"), "new file: and so for the user who does not share");
    SetSharing("off", true);
    Check(PictureWanted("off"), "new file: turning sharing on is the last thing that user's picture waited for");
    SetSharing("off", false);
    Check(!PictureWanted("off"), "new file: and turning it off ends it");
    SetPictureOn("old", false);
    Check(Terms("old") == 2 && !PictureWanted("old"), "new file: the switch off is enough to end it, the terms stay agreed");
    Shutdown();
    ben::Val now;
    Check(ReadDat(now) && now.Get("old") && now.Get("old")->Int_("tv") == 2 && now.Get("old")->Int_("px", 1) == 0, "new file: the switch off is kept too");
    return failed;
}

int DatOdd() {
    using namespace friends;
    // Values the module never writes there: read as the terms of before and
    // the switch off, except where they plainly say more.
    ben::Val users = ben::Val::MakeDict();
    users.Set("negative", OldUser("negative", true, false).Set("tv", -3).Set("px", 1));
    users.Set("zero", OldUser("zero", true, false).Set("tv", 0).Set("px", 1));
    users.Set("text", OldUser("text", true, false).Set("tv", "2").Set("px", 1));
    users.Set("list", OldUser("list", true, false).Set("tv", ben::Val::MakeList()).Set("px", 1));
    users.Set("switch-text", OldUser("switch-text", true, false).Set("tv", 2).Set("px", "1"));
    users.Set("later", OldUser("later", true, false).Set("tv", INT64_MAX).Set("px", 7));
    users.Set("three", OldUser("three", true, false).Set("tv", 3).Set("px", -1));
    WriteDat(users);
    UseMemoryNetwork();
    Init(".", false);
    bool none = true;
    for (const char* name : {"negative", "zero", "text", "list"}) none = none && Terms(name) == 1 && PictureOn(name) && !PictureWanted(name) && Sharing(name);
    Check(none, "odd file: terms that are negative, zero or not a number are the terms of before");
    Check(Terms("switch-text") == 2 && !PictureOn("switch-text") && !PictureWanted("switch-text"), "odd file: a switch that is not a number is off");
    Check(Terms("later") >= kTermsVersion && PictureOn("later") && PictureWanted("later") && Terms("three") == 3 && PictureWanted("three"),
          "odd file: terms of a later version still name the picture");
    Shutdown();
    return failed;
}

// ---- friends.dat across starts: the picture
//
// "--dat-pic1": two users of one module become friends and one shows a
// picture; "--dat-pic2": the next start on that file (the network in this
// process is empty again); "--dat-pic3": a start on a file with errands of
// kind 4 and picture keys that are not what the module writes.

int DatPic1() {
    using namespace friends;
    const std::string real = Pic(kPicReal), hash = PictureHash(real);
    UseMemoryNetwork();
    SetTuning(FastTuning());
    KeepLog();
    Init(".", false);
    Status st;
    st.nick = "Con imagen";
    const std::string p = OwnCode("P"), q = OwnCode("Q");
    SetSelf("P", st);
    SetSharing("P", true);
    st.nick = "Amigo";
    SetSelf("Q", st);
    SetSharing("Q", true);
    Card cp;
    bool found = false;
    for (int tries = 0; tries < 40 && !found; tries++) {
        StartLookup(p);
        Look l = Look::Busy;
        WaitFor([&] { return (l = LookupState(&cp)) != Look::Busy; }, 20);
        CancelLookup();
        found = l == Look::Found;
        if (!found) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    Check(found && SendRequest("Q", cp) == Sent::Sent && WaitFor([&] { return HasCode(Received("P"), q); }, 10) && Accept("P", q) &&
              WaitFor([&] { return IsFriend("Q", p, true) && IsFriend("P", q, true); }, 10),
          "picture file: (P and Q are friends)");
    SetTerms("P", kTermsVersion);
    SetPictureOn("P", true);
    std::string key, place, got;
    std::vector<int64_t> seqs;
    TestOwnPlace("P", key, place);
    Check(SetPicture("P", real) && WaitFor([&] { return StatusAt(key, place, st) && st.pic == hash && FetchPicture(key, place, hash, real.size(), got, &seqs); }, 10),
          "picture file: (P's picture is out and named)");
    Friend fp;
    Check(WaitFor([&] { return FindFriend("Q", p, fp) && fp.pic == frc::Hex(hash) && PictureOf(fp.pic, got) && got == real; }, 10),
          "picture file: (Q is shown P with it)");
    Shutdown();
    ben::Val users;
    Check(ReadDat(users) && users.Get("P") && users.Get("Q"), "picture file: written, both users in it");
    if (users.Get("P") && users.Get("Q") && !seqs.empty()) {
        const ben::Val &u = *users.Get("P"), &o = *users.Get("Q");
        Check(u.Str_("ph") == hash && u.Int_("pz") == static_cast<int64_t>(real.size()) && u.Int_("pq") == seqs[0] && u.Str_("pd") == u.Str_("gs") &&
                  u.Str_("pd").size() == 32 && u.Str_("pu") == hash && u.Int_("pn") == 6,
              "picture file: the picture named, its number and where its pieces lie are kept (keys ph, pz, pq, pd, pu, pn)");
        Check(!o.Get("ph") && !o.Get("pz") && !o.Get("pq") && !o.Get("pd") && !o.Get("pu") && !o.Get("pn"),
              "picture file: a user who never showed a picture has none of those keys");
        const ben::Val *qf = o.Get("f"), *pf = u.Get("f");
        Check(qf && qf->list.size() == 1 && qf->list[0].Str_("ph") == hash && pf && pf->list.size() == 1 && !pf->list[0].Get("ph"),
              "picture file: the picture a friend is shown with is kept by its hash in that friend's entry (key ph), and only there");
        Check(FileIs(PicPath(hash), real), "picture file: its bytes are in friendpics, in a file named by the hash");
    }
    // The picture itself is not in the file: no run of 24 of its bytes.
    std::string text;
    if (FILE* f = fopen("friends.dat", "rb")) {
        char buf[4096];
        for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
        fclose(f);
    }
    bool inFile = text.empty();
    for (size_t at = 0; at + 24 <= real.size(); at += 24) inFile = inFile || text.find(real.substr(at, 24)) != std::string::npos;
    Check(!inFile, "picture file: no part of the picture's bytes is in friends.dat");
    // Left in the folder for the next start: a picture nobody is shown with,
    // a file that is not the picture its name says, one that is too long, one
    // left half-written, and one that is not the module's.
    const std::string other = Pic(kPicReal2);
    WriteFile(PicPath(PictureHash(other)), other);
    WriteFile(PicPath(PictureHash("not this")), other);
    WriteFile(PicPath(PictureHash("too long")), std::string(7000, 'x'));
    WriteFile(PicPath(PictureHash("half")) + ".tmp", other.substr(0, 100));
    WriteFile("friendpics/notes.txt", "not the module's");
    return failed;
}

int DatPic2() {
    using namespace friends;
    const std::string real = Pic(kPicReal), hash = PictureHash(real);
    ben::Val users;
    const bool read = ReadDat(users) && users.Get("P");
    const int64_t pq = read ? users.Get("P")->Int_("pq") : -1;
    UseMemoryNetwork();
    SetTuning(FastTuning());
    KeepLog();
    Init(".", false);
    std::string key, place, got;
    std::vector<int64_t> seqs;
    Status st;
    TestOwnPlace("P", key, place);
    Check(read && PictureWanted("P") && List("P").size() == 1 && PiecesAt(place) == 0 && !StatusAt(key, place, st),
          "next start: (P may show a picture and has its friend; the network is empty)");
    const std::string pCode = OwnCode("P"), x = frc::Hex(hash), other = Pic(kPicReal2);
    Friend fp;
    Check(WaitFor([&] { return FindFriend("Q", pCode, fp) && fp.pic == x; }, 5) && PictureOf(x, got) && got == real && LogCount(kFetchLine, "") == 0 &&
              FileIs(PicPath(hash), real),
          "next start: Q is shown P with the picture from its file, with nothing read from the network");
    Check(WaitFor([&] { return !Exists(PicPath(PictureHash(other))); }, 5) && !PictureOf(frc::Hex(PictureHash(other)), got),
          "next start: a picture in the folder that no friend is shown with is deleted");
    Check(!Exists(PicPath(PictureHash("not this"))) && !Exists(PicPath(PictureHash("too long"))) && !Exists(PicPath(PictureHash("half")) + ".tmp") &&
              !PictureOf(frc::Hex(PictureHash("not this")), got) && !PictureOf(frc::Hex(PictureHash("too long")), got),
          "next start: so is a file that is not the picture its name says, one that is too long and one left half-written");
    Check(FileIs("friendpics/notes.txt", "not the module's"), "next start: a file there that is not the module's is left alone");
    st.nick = "Con imagen";
    SetSelf("P", st);
    // Nothing has handed the picture over in this run: the status names the one of before all the same.
    Check(WaitFor([&] { return StatusAt(key, place, st); }, 10) && st.pic == hash && st.picSize == real.size(),
          "next start: the first status names the picture it named before, at once");
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    Check(PiecesAt(place) == 0 && LogCount(kPieceLine, "") == 0, "next start: no piece is written before the picture is handed over (it is not in the file)");
    Check(SetPicture("P", real) && WaitFor([&] { return FetchPicture(key, place, hash, real.size(), got, &seqs); }, 10) && got == real,
          "next start: handed over, its pieces are written");
    Check(seqs.size() == 6 && pq > 0 && std::count(seqs.begin(), seqs.end(), pq) == 6, "next start: under the number they had, as the same picture at the same place");
    // Taken back and left so for the next start.
    SetPictureOn("P", false);
    Check(WaitFor([&] { return StatusAt(key, place, st) && st.pic.empty() && BlanksAt(key, place, 0, 6); }, 10), "next start: (the switch off takes it back)");
    Check(WaitFor([&] { return FindFriend("Q", pCode, fp) && fp.pic.empty() && !PictureOf(x, got) && !Exists(PicPath(hash)); }, 10),
          "next start: taken back, Q is shown P with the disc and the file is deleted");
    Shutdown();
    Check(StatusAt(key, place, st) && st.state == SignedOff && st.pic.empty(), "next start: the 'signing off' status of a user with the switch off names none");
    Check(ReadDat(users) && users.Get("P") && !users.Get("P")->Get("ph") && !users.Get("P")->Get("pz") && !users.Get("P")->Get("pd") &&
              !users.Get("P")->Get("pu") && !users.Get("P")->Get("pn") && users.Get("P")->Int_("pq") > pq && users.Get("P")->Int_("px", 1) == 0,
          "next start: the file names no picture any more; the number has gone up");
    Check(users.Get("Q") && users.Get("Q")->Get("f") && users.Get("Q")->Get("f")->list.size() == 1 && !users.Get("Q")->Get("f")->list[0].Get("ph"),
          "next start: nor does Q's entry for P");
    return failed;
}

int DatPic3() {
    using namespace friends;
    const std::string real = Pic(kPicReal), hash = PictureHash(real);
    // (An empty piece still to be written: at which place, how many more times, under which number.)
    auto errand = [](const std::string& name, int64_t from, int64_t left, int64_t seq) {
        ben::Val e = ben::Val::MakeDict();
        e.Set("c", "").Set("n", "").Set("o", -1).Set("i", "").Set("x", "");
        e.Set("k", 4).Set("sd", frc::Sha256("status place of " + name)).Set("ky", frc::Sha256("status key of " + name)).Set("l", left).Set("t", seq).Set("fr", from);
        return e;
    };
    auto with = [](ben::Val u, std::initializer_list<ben::Val> errands) {
        ben::Val l = ben::Val::MakeList();
        for (const ben::Val& e : errands) l.list.push_back(e);
        u.Set("e", l);
        return u;
    };
    ben::Val users = ben::Val::MakeDict();
    // Empty pieces still to be written when the program was closed: for a user who shares, and for one who does not.
    // (A second one for a place that has one already is passed over.)
    users.Set("due", with(OldUser("due", true, true).Set("tv", 2).Set("px", 1),
                          {errand("due", 1, 3, 5000), errand("due", 2, 1, 5000), errand("due", 3, 2, 5000), errand("due", 1, 3, 9000)}));
    users.Set("quiet", with(OldUser("quiet", false, false).Set("tv", 2).Set("px", 1), {errand("quiet", 0, 3, 6000), errand("quiet", 1, 3, 6000)}));
    // Errands that are not what the module writes: none of them writes anything.
    ben::Val shortSeed = errand("odd", 0, 2, 7000), shortKey = errand("odd", 0, 2, 7000);
    shortSeed.Set("sd", "short");
    shortKey.Set("ky", std::string(31, 'k'));
    users.Set("odd", with(OldUser("odd", true, true).Set("tv", 2).Set("px", 1),
                          {errand("odd", 8, 1, 7000), errand("odd", 0, 4, 7000), errand("odd", -1, 2, 7000), errand("odd", 0, 0, 7000),
                           errand("odd", INT64_MAX, 1, 7000), errand("odd", 1, INT64_MAX, 7000), errand("odd", 2, -1, 7000), shortSeed, shortKey}));
    // A picture the status named when the program was closed, for a user who
    // may show one, and nothing hands its bytes over in this run.
    users.Set("unbacked", OldUser("unbacked", true, true).Set("tv", 2).Set("px", 1).Set("ph", PictureHash(Pic(kPicReal2)))
                              .Set("pz", static_cast<int64_t>(sizeof kPicReal2)).Set("pq", 8000).Set("pd", frc::Sha256("status place of unbacked"))
                              .Set("pu", PictureHash(Pic(kPicReal2))).Set("pn", 6));
    // A picture named in the file for users who may not show one: under the
    // terms of before, with the switch off, not sharing.
    for (const char* name : {"terms", "switch", "off"}) {
        const std::string n = name;
        ben::Val u = OldUser(n, n != "off", true);
        u.Set("tv", n == "terms" ? 1 : 2).Set("px", n == "switch" ? 0 : 1);
        u.Set("ph", hash).Set("pz", static_cast<int64_t>(real.size())).Set("pq", 8000).Set("pd", frc::Sha256("status place of " + n)).Set("pu", hash).Set("pn", 6);
        users.Set(n, u);
    }
    // Picture keys that are not what the module writes, for a user who may show one.
    users.Set("keys", OldUser("keys", true, true).Set("tv", 2).Set("px", 1).Set("ph", std::string(15, 'h')).Set("pz", 70000).Set("pq", -5).Set("pd", "x").Set("pu", 3).Set("pn", 99));
    users.Set("size", OldUser("size", true, true).Set("tv", 2).Set("px", 1).Set("ph", hash).Set("pz", INT64_MAX).Set("pq", INT64_MAX));
    // Friends shown with a picture when the program was closed, and what is
    // in the folder under that picture's name: the picture; another picture;
    // bytes that do have that hash and are no picture of the accepted kind.
    const std::string small = Pic(kPicSmall), prog = Pic(kPicProgressive), other = Pic(kPicReal2);
    auto shownWith = [](ben::Val u, const std::string& bytes) {
        ben::Val f = *u.Get("f");
        ben::Val body = ben::Val::MakeDict();
        body.Set("v", 2).Set("n", "Amigo de antes").Set("s", 0).Set("t", int64_t{1790000000}).Set("p", 77).Set("c", 2).Set("l", ben::Val::MakeList());
        body.Set("x", PictureHash(bytes)).Set("z", static_cast<int64_t>(bytes.size()));
        f.list[0].Set("b", ben::Encode(body)).Set("ph", PictureHash(bytes));
        u.Set("f", f);
        return u;
    };
    users.Set("file-good", shownWith(OldUser("file-good", true, true), small));
    users.Set("file-other", shownWith(OldUser("file-other", true, true), real));
    users.Set("file-kind", shownWith(OldUser("file-kind", true, true), prog));
    // A friend's status as a version of before pictures kept it (read then,
    // its picture keys passed over), and that very status still out there:
    // it names a picture, and the picture's pieces are there.
    const std::string upSeed = frc::Sha256("the place of an updated user's friend"), upKey = frc::Sha256("a friend's status key");
    {
        ben::Val u = OldUser("upgraded", true, true);
        ben::Val f = *u.Get("f");
        f.list[0].Set("p", frc::Ed25519Public(upSeed));
        u.Set("f", f);
        users.Set("upgraded", u);
        Status theirs;
        theirs.nick = "Amigo de antes";
        theirs.time = 1790000000; // (the time of the copy in the file)
        theirs.total = 77;
        theirs.colour = 2;
        theirs.pic = PictureHash(other);
        theirs.picSize = static_cast<uint32_t>(other.size());
        Check(Plant(upSeed, kStatusSalt, SealStatus(upKey, theirs, false, std::string(12, 'n'))) &&
                  Plant(upSeed, PicSalt(0), SealPicChunk(upKey, theirs.pic, 0, other.substr(0, kPicChunk))) &&
                  Plant(upSeed, PicSalt(1), SealPicChunk(upKey, theirs.pic, 1, other.substr(kPicChunk))),
              "after an update: (the friend's status and picture are out there)");
    }
    MakePicDir();
    WriteFile(PicPath(PictureHash(small)), small);
    WriteFile(PicPath(hash), other);
    WriteFile(PicPath(PictureHash(prog)), prog);
    WriteDat(users);
    UseMemoryNetwork();
    Tuning tuning = FastTuning();
    tuning.pictureWaitSeconds = 5;
    SetTuning(tuning);
    KeepLog();
    Init(".", false);
    std::string key, place;
    Status st;
    for (const char* name : {"due", "odd", "terms", "switch", "off", "keys", "size", "unbacked"}) {
        st = Status();
        st.nick = name;
        SetSelf(name, st);
    }
    {
        std::string bytes;
        std::vector<Friend> l;
        Check(WaitFor([&] { return (l = List("file-good")).size() == 1 && l[0].pic == frc::Hex(PictureHash(small)); }, 5) && PictureOf(l[0].pic, bytes) &&
                  bytes == small && FileIs(PicPath(PictureHash(small)), small),
              "picture files: a friend is shown with the picture kept in the folder");
        l = List("file-other");
        Check(l.size() == 1 && l[0].pic.empty() && l[0].st.pic == hash && !PictureOf(frc::Hex(hash), bytes) && !Exists(PicPath(hash)),
              "picture files: a file that is not the picture its name says is not shown, and is deleted");
        l = List("file-kind");
        Check(l.size() == 1 && l[0].pic.empty() && l[0].st.pic == PictureHash(prog) && !PictureOf(frc::Hex(PictureHash(prog)), bytes) &&
                  !Exists(PicPath(PictureHash(prog))),
              "picture files: nor is one with the hash of its name that is no picture of the accepted kind");
    }
    TestOwnPlace("due", key, place);
    Check(WaitFor([&] { return BlanksAt(key, place, 1, 4); }, 10) && PiecesAt(place) == 3, "errands: empty pieces left to write at the last exit are written at the next start");
    {
        std::string v;
        int64_t seq = 0, seq1 = 0;
        Check(MemGet(place, PicSalt(3), v, seq) && seq == 5000 && MemGet(place, PicSalt(1), v, seq1) && seq1 == 5000, "errands: under the number they were given");
    }
    {
        // A friend's status kept by a version of before, read again by this one.
        std::vector<Friend> l;
        std::string bytes;
        const std::string x = frc::Hex(PictureHash(other));
        Check(WaitFor([&] { return (l = List("upgraded")).size() == 1 && l[0].st.pic == PictureHash(other) && l[0].pic == x; }, 10) &&
                  PictureOf(x, bytes) && bytes == other && l[0].st.time == 1790000000 && LogFind("picture from=123456789012 hash=" + x.substr(0, 8), " taken") >= 0,
              "after an update: a status held without its picture is taken once more when the same status names one, and the picture is fetched");
    }
    TestOwnPlace("quiet", key, place);
    Check(WaitFor([&] { return BlanksAt(key, place, 0, 2); }, 10) && PiecesAt(place) == 2 && !StatusAt(key, place, st),
          "errands: and so for a user who does not share (nothing else is written for that user)");
    for (const char* name : {"terms", "switch", "off"}) {
        const std::string n = name;
        TestOwnPlace(n, key, place);
        Check(!PictureWanted(n) && WaitFor([&] { return BlanksAt(key, place, 0, 6); }, 10),
              "file naming a picture, user '" + n + "': every place that may hold a piece is written over");
        if (n != "off")
            Check(WaitFor([&] { return StatusAt(key, place, st); }, 10) && st.pic.empty() && st.picSize == 0, "file naming a picture, user '" + n + "': the status names none");
        else
            Check(!StatusAt(key, place, st), "file naming a picture, user 'off': no status is written");
    }
    TestOwnPlace("keys", key, place);
    Check(PictureWanted("keys") && WaitFor([&] { return StatusAt(key, place, st); }, 10) && st.pic.empty() && st.picSize == 0,
          "odd picture keys: a hash, length or place of the wrong size names no picture");
    std::string key2, place2;
    TestOwnPlace("size", key2, place2);
    Check(WaitFor([&] { return StatusAt(key2, place2, st); }, 10) && st.pic.empty(), "odd picture keys: a length out of range names no picture");
    // (A number at the far end of the range must not stop a picture being shown.)
    std::string got;
    Check(SetPicture("size", real) && WaitFor([&] { return StatusAt(key2, place2, st) && st.pic == hash && FetchPicture(key2, place2, hash, real.size(), got); }, 10),
          "odd picture keys: a number at the end of the range does not stop a picture being shown");
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    TestOwnPlace("odd", key, place);
    Check(PiecesAt(place) == 0 && PiecesAt(place2) == 6 && LogCount(kStatusLine, kNamedMark) >= 1,
          "errands: those that are not what the module writes write nothing");
    {
        // The picture named in the file and never handed over: named at
        // first, as after every start, then taken back.
        TestOwnPlace("unbacked", key, place);
        const std::string mark = kNamedMark + frc::Hex(PictureHash(other).substr(0, 4));
        Check(PictureWanted("unbacked") && WaitFor([&] { return LogFind(kStatusLine, mark) >= 0; }, 10),
              "picture never handed over: the status names the picture of before at first");
        Check(WaitFor([&] { return StatusAt(key, place, st) && st.pic.empty() && st.picSize == 0 && BlanksAt(key, place, 0, 6); }, 15),
              "picture never handed over: after pictureWaitSeconds the status names none and its places are written over");
        ben::Val now;
        Check(ReadDat(now) && now.Get("unbacked") && !now.Get("unbacked")->Get("ph") && !now.Get("unbacked")->Get("pd") && PictureWanted("unbacked"),
              "picture never handed over: nor does the file name it any more (the user may still show one)");
        std::string got2;
        Check(SetPicture("unbacked", other) && WaitFor([&] { return StatusAt(key, place, st) && st.pic == PictureHash(other) && FetchPicture(key, place, st.pic, other.size(), got2); }, 10) &&
                  BlanksAt(key, place, 2, 6),
              "picture never handed over: handed over later, it is shown again");
    }
    {
        TestOwnPlace("keys", key, place);
        Check(PiecesAt(place) == 0, "odd picture keys: nothing is written at that user's picture places");
    }
    Shutdown();
    return failed;
}

// "--pic-offline": the module as a test run of the menu has it (no thread, no
// network, no disk), with a made-up friend and picture.
int PicOffline() {
    using namespace friends;
    Init(".", true);
    const std::string small = Pic(kPicSmall), x = frc::Hex(PictureHash(small)), y(32, '0');
    Friend f;
    f.code = "123456789012";
    f.st.nick = "Amiga";
    f.known = true;
    f.pic = x;
    TestAddFriend("U", f);
    std::string got;
    Check(List("U").size() == 1 && List("U")[0].pic == x && !PictureOf(x, got), "offline: a made-up friend names a picture; none is held yet");
    const unsigned v = Version();
    TestSetPicture(x, small);
    Check(PictureOf(x, got) && got == small && Version() != v, "offline: the bytes given for a name are what PictureOf answers");
    TestSetPicture(y, "not a picture");
    Check(PictureOf(y, got) && got == "not a picture", "offline: as they are, checked by nothing (the page must cope with bytes that do not decode)");
    TestSetPicture("xyz", small);
    TestSetPicture(x + "00", small);
    TestSetPicture(y, std::string(kPicMaxBytes + 1, 'x'));
    Check(!PictureOf("xyz", got) && !PictureOf(x + "00", got) && PictureOf(y, got) && got == "not a picture", "offline: a name that is not 32 hex digits, or bytes too long, change nothing");
    TestSetPicture(x, "");
    Check(!PictureOf(x, got) && PictureOf(y, got), "offline: empty bytes take a picture away");
    // A made-up friend whose status lists icons: the entry shows them, held or not.
    Friend h;
    h.code = "210987654321";
    h.st.nick = "Jugadora";
    h.known = true;
    h.st.games = {{TitleOf(1), "Juego 1", 100}, {TitleOf(2), "Juego 2", 50}};
    h.st.icons = {{TitleOf(1), PictureHash(small), static_cast<uint32_t>(small.size())}, {TitleOf(2), frc::Unhex(y), 3000}, {"", frc::Unhex(y), 3000}, {TitleOf(3), "short", 3000}};
    TestAddFriend("U", h);
    auto l = List("U");
    Check(l.size() == 2 && l[1].icons.size() == 2 && l[1].icons[0].id == TitleOf(1) && l[1].icons[0].pic == x && !l[1].icons[0].ready && l[1].icons[1].pic == y &&
              l[1].icons[1].ready && l[0].icons.empty(),
          "offline: a made-up friend's icons are listed by game and name, and say whether their bytes are held");
    TestSetPicture(x, small);
    WantPictures("U", {{h.code, x}});
    l = List("U");
    Check(l.size() == 2 && l[1].icons[0].ready && PictureOf(l[1].icons[0].pic, got) && got == small, "offline: bytes given for an icon's name make it ready");
    Shutdown();
    Check(!Exists(PicPath(PictureHash(small))) && !Exists("friendpics/notes.txt") && !Exists("friends.dat"), "offline: nothing is written to disk");
    return failed;
}

// ---- game icons between users of one module, over the network in this process
//
// "--icon-send1": the sender (what is refused, that nothing leaves without
// sharing, which six go out and in which order, pieces before the status,
// keep-alive, a game or an icon that changes, sharing off and on, a write on
// its way, a friend removed, the exit); "--icon-send2" and "--icon-send3":
// the next starts on the file that run left; "--icon-dat": a friends.dat
// whose icon keys and errands are not what the module writes.

// Two users of one module become friends as people would: the code looked
// up, a request sent, the request accepted.
bool Befriend(const std::string& asker, const std::string& other) {
    using namespace friends;
    const std::string code = OwnCode(other), mine = OwnCode(asker);
    Card c;
    bool found = false;
    for (int tries = 0; tries < 40 && !found; tries++) {
        StartLookup(code);
        Look l = Look::Busy;
        WaitFor([&] { return (l = LookupState(&c)) != Look::Busy; }, 20);
        CancelLookup();
        found = l == Look::Found;
        if (!found) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return found && SendRequest(asker, c) == Sent::Sent && WaitFor([&] { return HasCode(Received(other), mine); }, 10) && Accept(other, mine) &&
           WaitFor([&] { return IsFriend(asker, code, true) && IsFriend(other, mine, true); }, 10);
}
// An icon read as a friend would: every piece at its place, opening with the
// key as that piece of that icon, as long as it must be, the whole with that
// hash. `seqs`: the number each piece is stored under.
bool FetchIcon(const std::string& key, const std::string& place, const std::string& hash, size_t size, std::string& out, std::vector<int64_t>* seqs = nullptr) {
    out.clear();
    if (seqs) seqs->clear();
    if (size < 1 || size > friends::kIconMaxBytes) return false;
    for (int i = 0; i < friends::PicChunks(size); i++) {
        std::string v, data;
        int64_t seq = 0;
        if (!friends::MemGet(place, friends::IconSalt(key, hash, i), v, seq) || v.size() > 800 || !friends::OpenPicChunk(key, v, hash, i, data)) return false;
        if (data.size() != (std::min)(friends::kPicChunk, size - friends::kPicChunk * static_cast<size_t>(i))) return false;
        out += data;
        if (seqs) seqs->push_back(seq);
    }
    return out.size() == size && friends::PictureHash(out) == hash;
}
// How many of an icon's six places hold anything at all; whether its first
// `n` each hold an empty piece; whether place `i` holds a piece of the icon.
int IconPiecesAt(const std::string& key, const std::string& place, const std::string& hash) {
    int n = 0;
    std::string v;
    int64_t seq = 0;
    for (int i = 0; i < 6; i++) n += friends::MemGet(place, friends::IconSalt(key, hash, i), v, seq) ? 1 : 0;
    return n;
}
bool IconBlanksAt(const std::string& key, const std::string& place, const std::string& hash, int n) {
    for (int i = 0; i < n; i++) {
        std::string v, data;
        int64_t seq = 0;
        if (!friends::MemGet(place, friends::IconSalt(key, hash, i), v, seq) || !friends::OpenPicChunk(key, v, std::string(friends::kPicHash, '\0'), i, data) ||
            !data.empty())
            return false;
    }
    return true;
}
bool IconPieceAt(const std::string& key, const std::string& place, const std::string& hash, int i) {
    std::string v, data;
    int64_t seq = 0;
    return friends::MemGet(place, friends::IconSalt(key, hash, i), v, seq) && friends::OpenPicChunk(key, v, hash, i, data) && !data.empty();
}
// The games a status' icons are of, as numbers of TitleOf, in their order ("0,3,1").
std::string IconGames(const friends::Status& st) {
    std::string out;
    for (const friends::IconRef& r : st.icons) {
        int n = -1;
        for (int k = 0; k < 100 && n < 0; k++)
            if (r.id == TitleOf(k)) n = k;
        out += (out.empty() ? "" : ",") + std::to_string(n);
    }
    return out;
}
const char* const kIconPieceLine = "put icon "; // (with " bytes=": a piece; with " blank": an empty one)
const char* const kIconBlankLine = "put icon blank";
const char* const kIconsMark = " icons=";

// The icons of the test's games: number 1 is of five pieces, number 2 of two.
struct TestIcons {
    std::vector<std::string> pic;
    TestIcons() {
        for (int k = 0; k < 100; k++) pic.push_back(IconPic(k, k == 1 ? 3012 : k == 2 ? 700 : 0));
    }
    std::string hash(int k) const { return friends::PictureHash(pic[static_cast<size_t>(k)]); }
    std::string hex(int k) const { return frc::Hex(hash(k).substr(0, 4)); }
    int give(const std::string& who, std::initializer_list<int> order) const {
        std::vector<friends::IconOut> list;
        for (int k : order) list.push_back({TitleOf(k), pic[static_cast<size_t>(k)]});
        return friends::SetIcons(who, list);
    }
};
// A user's status: playing game `playing` (-1: in the menu), with `games`
// games in its list (number 0 the most played) and a PC program after them.
void SelfWith(const std::string& who, int playing, int games, bool longNames = false) {
    friends::Status st;
    st.nick = "Prueba " + who;
    st.total = 5000;
    auto name = [&](int k) { return (longNames ? std::string(50, 'J') : std::string("Juego ")) + std::to_string(k); };
    if (playing >= 0) {
        st.state = friends::Playing;
        st.game = name(playing);
        st.gameId = TitleOf(playing);
    }
    for (int k = 0; k < games; k++) st.games.push_back({TitleOf(k), name(k), static_cast<uint64_t>(100000 - k)});
    st.games.push_back({"", "Programa de PC", 50});
    friends::SetSelf(who, st);
}
void StartUser(const std::string& who) {
    friends::OwnCode(who);
    SelfWith(who, -1, 0);
    friends::SetSharing(who, true);
}

int IconSend1() {
    using namespace friends;
    const TestIcons ic;
    const std::string real2 = Pic(kPicReal2), hReal2 = PictureHash(real2);
    UseMemoryNetwork();
    Tuning t = FastTuning();
    t.iconSeconds = 1.5;
    SetTuning(t);
    KeepLog();
    Init(".", false);
    for (const char* who : {"A", "B", "C", "S"}) StartUser(who);
    const std::string a = OwnCode("A"), c = OwnCode("C");
    Check(Befriend("A", "B") && Befriend("C", "A"), "icons: (A is friends with B and with C)");
    std::string aKey, aPlace, got;
    TestOwnPlace("A", aKey, aPlace);
    Status st;
    Friend fa;

    // ---- what is taken as an icon (tried on a user who never shares)
    Check(SetIcons("N", {{TitleOf(0), ic.pic[0]},
                         {"", ic.pic[1]},
                         {"pc:0123456789abc", ic.pic[2]},
                         {TitleOf(3) + "0", ic.pic[3]},
                         {TitleOf(4), "not a picture"},
                         {TitleOf(5), Pic(kPicProgressive)},
                         {TitleOf(6), Pic(kPicMeta)},
                         {TitleOf(7), IconPic(7, 3013)},
                         {TitleOf(8), Pic(kPicReal)},
                         {TitleOf(0), ic.pic[9]},
                         {TitleOf(10), ic.pic[0]},
                         {"0100ABCDEF012345", ic.pic[11]}}) == 2 &&
              IconPic(7, 3013).size() == kIconSendBytes + 1 && PictureCheck(IconPic(7, 3013)),
          "icons: taken only for a game with a title ID, as a picture of the accepted kind of 3750 bytes at most, one per game and per picture");
    Check(ic.give("N", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14}) == 12 && SetIcons("N", {}) == 0 && ic.give("N", {1, 0}) == 2,
          "icons: twelve are held at most; an empty list hands over none");

    // ---- nothing leaves for a user who does not share, nor for one without friends
    std::string nKey, nPlace, sKey, sPlace;
    TestOwnPlace("N", nKey, nPlace);
    TestOwnPlace("S", sKey, sPlace);
    SelfWith("N", 0, 4);
    SelfWith("S", 0, 4);
    Check(ic.give("S", {0, 1, 2}) == 3 && Sharing("S") && !Sharing("N") && List("S").empty(), "icons: (handed over by a user who does not share, and by one who has no friend)");
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    Check(LogCount("icon", "") == 0, "icons: not sharing, or no friend: no icon is written and no status names one");
    Check(!StatusAt(nKey, nPlace, st) && !StatusAt(sKey, sPlace, st) && IconPiecesAt(nKey, nPlace, ic.hash(0)) + IconPiecesAt(nKey, nPlace, ic.hash(1)) +
                                                                                   IconPiecesAt(sKey, sPlace, ic.hash(0)) + IconPiecesAt(sKey, sPlace, ic.hash(1)) == 0,
          "icons: nothing at their places");

    // ---- A shows a profile picture as well, all along
    SetTerms("A", kTermsVersion);
    SetPictureOn("A", true);
    Check(SetPicture("A", real2) && WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.pic == hReal2 && FetchPicture(aKey, aPlace, hReal2, real2.size(), got); }, 10),
          "icons: (A's profile picture is out and named)");
    auto pictureThere = [&] { return StatusAt(aKey, aPlace, st) && st.pic == hReal2 && FetchPicture(aKey, aPlace, hReal2, real2.size(), got) && got == real2 && PiecesAt(aPlace) == 2; };

    // ---- six icons: the game being played first, then as handed over; the pieces before the status
    // (Looked at as often as the test can: whatever icon the status names must be there to fetch, whole.)
    bool early = false;
    std::vector<std::string> pics = ic.pic; // what A's games look like now
    auto sound = [&](const std::string& key, const std::string& place, const Status& s) {
        for (const IconRef& r : s.icons) {
            int n = -1;
            for (int k = 0; k < 100 && n < 0; k++)
                if (r.id == TitleOf(k)) n = k;
            std::string bytes;
            if (n < 0 || !FetchIcon(key, place, r.hash, r.size, bytes) || !PictureCheck(bytes)) return false;
        }
        return true;
    };
    auto named = [&](const std::string& games) {
        return WaitFor([&] {
            if (!StatusAt(aKey, aPlace, st)) return false;
            if (!sound(aKey, aPlace, st)) early = true;
            return IconGames(st) == games;
        }, 15);
    };
    auto is = [&](const Status& s, size_t at, int game) {
        return at < s.icons.size() && s.icons[at].id == TitleOf(game) && s.icons[at].hash == PictureHash(pics[static_cast<size_t>(game)]) &&
               s.icons[at].size == pics[static_cast<size_t>(game)].size();
    };
    SelfWith("A", 0, 8);
    size_t mark = LogSize();
    Check(ic.give("A", {3, 1, 0, 2, 4, 5, 6, 7}) == 8 && named("0,3,1,2,4,5") && !early,
          "icons: six are named: the game being played first, then the order handed over; each whole when named");
    Check(is(st, 0, 0) && is(st, 1, 3) && is(st, 2, 1) && is(st, 3, 2) && is(st, 4, 4) && is(st, 5, 5), "icons: each by its game, its hash and its length");
    {
        const long firstNamed = LogFind(kStatusLine, kIconsMark, mark), playing = LogFind(kIconPieceLine + ic.hex(0) + " piece=0/1", "", mark);
        Check(playing >= 0 && firstNamed > playing, "icons: the pieces were written before the first status that names an icon");
        std::vector<int64_t> seqs;
        Check(FetchIcon(aKey, aPlace, ic.hash(1), ic.pic[1].size(), got, &seqs) && got == ic.pic[1] && seqs.size() == 5 &&
                  std::count(seqs.begin(), seqs.end(), seqs[0]) == 5 && IconPiecesAt(aKey, aPlace, ic.hash(1)) == 5 &&
                  FetchIcon(aKey, aPlace, ic.hash(2), ic.pic[2].size(), got, &seqs) && seqs.size() == 2 && IconPiecesAt(aKey, aPlace, ic.hash(2)) == 2,
              "icons: an icon of five pieces lies at five places under one number, one of two at two");
        Check(IconPiecesAt(aKey, aPlace, ic.hash(6)) == 0 && IconPiecesAt(aKey, aPlace, ic.hash(7)) == 0 && LogCount(kIconPieceLine + ic.hex(6), "") == 0 &&
                  LogCount(kIconPieceLine + ic.hex(7), "") == 0,
              "icons: the seventh and the eighth game's are not sent at all");
        const Keys kA = DeriveKeys(a);
        Check(!FetchIcon(kA.seal, aPlace, ic.hash(0), ic.pic[0].size(), got) && IconPiecesAt(kA.seal, aPlace, ic.hash(0)) == 0 &&
                  IconPiecesAt(aPlace, aPlace, ic.hash(0)) == 0 && IconSalt(aKey, ic.hash(0), 0).find(frc::Hex(ic.hash(0)).substr(0, 8)) == std::string::npos,
              "icons: someone with the code only finds no piece: the places come from the status key");
        // The status as stored, read by the rules of before.
        std::string v;
        int64_t seq = 0;
        Status old, prev;
        ben::Val d;
        Check(MemGet(aPlace, kStatusSalt, v, seq) && v.size() <= 800 && ben::Decode(UnsealLike(aKey, "status", v.substr(1)), d) && d.Str_("y").size() == 6 * 22 &&
                  OldDecodeBody(UnsealLike(aKey, "status", v.substr(1)), old) && old.nick == "Prueba A" && old.state == Playing && old.gameId == TitleOf(0) &&
                  old.games.size() == 9 && PicDecodeBody(UnsealLike(aKey, "status", v.substr(1)), prev) && prev.pic == hReal2 && prev.games.size() == 9,
              "icons: the status that names them is read by the versions of before, game, list and profile picture");
    }
    Check(WaitFor([&] { return FindFriend("B", a, fa) && IconGames(fa.st) == "0,3,1,2,4,5"; }, 10) && is(fa.st, 0, 0) && is(fa.st, 2, 1),
          "icons: the friend's copy of the status names the six");
    Check(pictureThere() && IconGames(st) == "0,3,1,2,4,5", "icons: the profile picture is named and there beside them");

    // ---- kept alive: the same bytes under the same number
    {
        std::vector<std::string> before;
        std::vector<int64_t> seqs;
        for (int i = 0; i < 5; i++) {
            std::string v;
            int64_t seq = 0;
            MemGet(aPlace, IconSalt(aKey, ic.hash(1), i), v, seq);
            before.push_back(v);
            seqs.push_back(seq);
        }
        mark = LogSize();
        Check(WaitFor([&] { return LogCount(kIconPieceLine + ic.hex(1) + " piece=4/5", " refresh", mark) >= 2 && LogCount(kIconPieceLine + ic.hex(5), " refresh", mark) >= 2; }, 10),
              "icons: every piece is written again after iconSeconds");
        bool same = true;
        for (int i = 0; i < 5; i++) {
            std::string v;
            int64_t seq = 0;
            same = same && MemGet(aPlace, IconSalt(aKey, ic.hash(1), i), v, seq) && v == before[static_cast<size_t>(i)] && seq == seqs[static_cast<size_t>(i)];
        }
        Check(same, "icons: ...as the same bytes under the same number");
        t.iconSeconds = 1000; // (from here on no piece is written again by itself)
        SetTuning(t);
        std::this_thread::sleep_for(std::chrono::milliseconds(2500));
        mark = LogSize();
        Check(ic.give("A", {3, 1, 0, 2, 4, 5, 6, 7}) == 8, "icons: (the same list is handed over again)");
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        Check(LogCount(kIconPieceLine, "", mark) == 0 && named("0,3,1,2,4,5"), "icons: handing the same icons over again writes nothing");
    }

    // ---- another game is played: its icon first, the sixth of before no longer named, its pieces left alone
    early = false;
    SelfWith("A", 6, 8);
    Check(named("6,3,1,0,2,4") && !early && is(st, 0, 6) && is(st, 3, 0), "icons: the game now played comes first once its icon is whole; the last of the six gives way");
    Check(FetchIcon(aKey, aPlace, ic.hash(5), ic.pic[5].size(), got) && LogCount(kIconBlankLine, "") == 0, "icons: the pieces of the one no longer named are left to run out, not written over");
    // ---- a game's icon changes
    pics[3] = IconPic(53);
    {
        std::vector<IconOut> list;
        for (int k : {3, 1, 0, 2, 4, 5, 6, 7}) list.push_back({TitleOf(k), pics[static_cast<size_t>(k)]});
        early = false;
        Check(SetIcons("A", list) == 8 && WaitFor([&] {
                  if (!StatusAt(aKey, aPlace, st)) return false;
                  if (!sound(aKey, aPlace, st)) early = true;
                  return IconGames(st) == "6,3,1,0,2,4" && is(st, 1, 3);
              }, 15) && !early,
              "icons: a game's new icon is named once it is whole");
    }
    // ---- a list of games too long for a status: no icon for a game the status cannot list
    SelfWith("A", 6, 60, true);
    Check(ic.give("A", {59, 0, 6}) == 3 && named("6,0") && LogCount(kIconPieceLine + ic.hex(59), "") == 0 && IconPiecesAt(aKey, aPlace, ic.hash(59)) == 0,
          "icons: none is sent for a game that does not fit the status' list");
    // ---- a list a little longer than the status, the icons handed over for its last games first:
    // six are named all the same, each of a game the status lists, and none is written for a game it drops
    {
        SelfWith("A", -1, 12, true);
        mark = LogSize();
        auto listedGames = [&](const Status& s) {
            int n = 0;
            for (const GameTime& g : s.games) n += g.id.empty() ? 0 : 1;
            return n;
        };
        // (True when the status names six icons, of six games next to each other in the list, the later ones first, all listed.)
        auto sixListed = [&](const Status& s, int& top) {
            if (s.icons.size() != 6) return false;
            top = -1;
            for (int k = 0; k < 12 && top < 0; k++)
                if (s.icons[0].id == TitleOf(k)) top = k;
            bool good = top >= 5 && top < listedGames(s);
            for (int k = 0; k < 6 && good; k++) good = s.icons[static_cast<size_t>(k)].id == TitleOf(top - k);
            return good;
        };
        int top = -1, top2 = -1;
        early = false;
        Check(ic.give("A", {11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0}) == 12 && WaitFor([&] {
                  if (!StatusAt(aKey, aPlace, st)) return false;
                  if (!sound(aKey, aPlace, st)) early = true;
                  return st.state == InMenu && sixListed(st, top);
              }, 15) && !early && listedGames(st) < 12 && st.pic == hReal2,
              "plan: with a list longer than the status and icons for its last games first, six are named, all of games the status lists (" + IconGames(st) + " of " +
                  std::to_string(listedGames(st)) + " games)");
        bool beyond = false;
        for (int k = top + 1; k < 12; k++) beyond = beyond || LogCount(kIconPieceLine + ic.hex(k), "", mark) > 0 || IconPiecesAt(aKey, aPlace, ic.hash(k)) > 0;
        Check(top >= 0 && !beyond, "plan: no piece is written for an icon whose game the status has no room for");
        // A message's mark in the status takes no game that has an icon off the list.
        const std::string games = IconGames(st);
        Check(SendMessage("A", OwnCode("B"), "hola") && WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.wake.size() == 1; }, 10) && sixListed(st, top2) && top2 == top &&
                  IconGames(st) == games,
              "plan: a status that carries a message's mark names the same six");
    }
    SelfWith("A", 6, 8);
    {
        std::vector<IconOut> list;
        for (int k : {3, 1, 0, 2, 4, 5, 6, 7}) list.push_back({TitleOf(k), pics[static_cast<size_t>(k)]});
        early = false;
        Check(SetIcons("A", list) == 8 && named("6,3,1,0,2,4") && !early && is(st, 1, 3) && WaitFor([&] { return FindFriend("B", a, fa) && IconGames(fa.st) == "6,3,1,0,2,4"; }, 10),
              "icons: (back to eight games and their icons)");
    }
    const std::vector<int> six = {6, 3, 1, 0, 2, 4};
    auto hashOf = [&](int k) { return PictureHash(pics[static_cast<size_t>(k)]); };
    auto piecesOf = [&](int k) { return PicChunks(pics[static_cast<size_t>(k)].size()); };

    // ---- sharing off: the status names none, and every place is written over
    t.answerSeconds = 0.05; // (an empty piece is written again after half a second, and again three seconds later)
    SetTuning(t);
    mark = LogSize();
    SetSharing("A", false);
    std::vector<std::pair<std::string, int>> out = {{ic.hash(5), 1}, {ic.hash(3), 1}}; // every icon with a piece out there: the two no longer named, and the six
    for (int k : six) out.emplace_back(hashOf(k), piecesOf(k));
    // (And whichever of the long list's last games had one written: one piece each.)
    int more = 0;
    for (int k = 7; k < 12; k++)
        if (LogCount(kIconPieceLine + ic.hex(k), "") > 0) out.emplace_back(ic.hash(k), 1), more++;
    auto allBlank = [&] {
        bool all = true;
        for (const auto& x : out) all = all && IconBlanksAt(aKey, aPlace, x.first, x.second);
        return all;
    };
    Check(WaitFor([&] { return StatusAt(aKey, aPlace, st) && st.state == SignedOff && allBlank(); }, 15) && st.icons.empty() && st.pic.empty(),
          "sharing off: the last status names no icon, and every place of the six holds an empty piece; so do those of icons no longer named");
    {
        std::string v;
        int64_t seq = 0;
        ben::Val d;
        Check(MemGet(aPlace, kStatusSalt, v, seq) && ben::Decode(UnsealLike(aKey, "status", v.substr(1)), d) && !d.Get("y") && !d.Get("x"),
              "sharing off: the status stored has no key for icons at all");
        long bye = -1;
        for (int k = 1; bye < 0; k++) {
            const long at = LogFind("put status state=2", "", mark, k);
            if (at < 0) break;
            if (LogLine(at).find(kIconsMark) == std::string::npos) bye = at;
        }
        const long blank = LogFind(kIconBlankLine, "", mark);
        Check(bye >= 0 && blank > bye, "sharing off: the status that names none is written before the first empty piece");
        int stored = 0;
        for (int k = 1;; k++) {
            const long at = LogFind(kStatusLine, kIconsMark, mark, k);
            if (at < 0) break;
            stored += LogLine(at).find(" stored=0/") == std::string::npos ? 1 : 0;
        }
        Check(stored == 0 && LogCount(kIconPieceLine, " bytes=", blank >= 0 ? static_cast<size_t>(blank) : mark) == 0,
              "sharing off: no status naming an icon is stored after that moment, and no piece is written after the first empty one");
    }
    Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.st.state == SignedOff && fa.st.icons.empty(); }, 10), "sharing off: the friend's copy names none");
    Check(BlanksAt(aKey, aPlace, 0, 2), "sharing off: the profile picture is taken back with them, as before");
    {
        // The eleven pieces of the six (one of five pieces, one of two), and one each of those no longer named: each three times.
        int places = static_cast<int>(out.size()) - 6;
        for (int k : six) places += piecesOf(k);
        Check(places == 13 + more && WaitFor([&] { return LogCount(kIconBlankLine, "", mark) >= 3 * places; }, 20), "sharing off: each empty piece is written three times in all");
        std::this_thread::sleep_for(std::chrono::milliseconds(800));
        ben::Val users;
        bool left = false;
        if (ReadDat(users) && users.Get("A") && users.Get("A")->Get("e"))
            for (const auto& e : users.Get("A")->Get("e")->list) left = left || e.Int_("k") == 5;
        Check(LogCount(kIconBlankLine, "", mark) == 3 * places && !left && users.Get("A") && !users.Get("A")->Get("ic") && users.Get("A")->Int_("iq") > 0,
              "sharing off: and no more after that; the file names no icon any more");
        // Whatever is handed over or set now, nothing goes out.
        std::string v0, v1;
        int64_t seq0 = 0, seq1 = 0;
        MemGet(aPlace, kStatusSalt, v0, seq0);
        mark = LogSize();
        pics[0] = IconPic(60);
        SelfWith("A", 0, 8);
        std::vector<IconOut> list;
        for (int k : {0, 1, 2}) list.push_back({TitleOf(k), pics[static_cast<size_t>(k)]});
        Check(SetIcons("A", list) == 3, "sharing off: (icons are handed over all the same)");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        Check(LogCount("icon", "", mark) == 0 && MemGet(aPlace, kStatusSalt, v1, seq1) && v1 == v0 && seq1 == seq0 && IconPiecesAt(aKey, aPlace, hashOf(0)) == 0 &&
                  allBlank() && StatusAt(aKey, aPlace, st) && st.state == SignedOff && st.icons.empty(),
              "sharing off: icons handed over by a user who does not share stay here: no piece, no hash, no status");
    }

    // ---- sharing on again, and off while a piece is on its way
    SelfWith("A", 6, 8);
    {
        std::vector<IconOut> list;
        for (int k : {3, 1, 0, 2, 4, 5, 6, 7}) list.push_back({TitleOf(k), pics[static_cast<size_t>(k)]});
        Check(SetIcons("A", list) == 8, "in flight: (the eight are handed over again)");
    }
    MemTrouble(aPlace, IconSalt(aKey, hashOf(3), 0), 2.0, false);
    mark = LogSize();
    SetSharing("A", true);
    Check(WaitFor([&] { return IconPieceAt(aKey, aPlace, hashOf(6), 0); }, 10) && !IconPieceAt(aKey, aPlace, hashOf(3), 0),
          "in flight: (sharing again: the first icon is stored, the second is on its way)");
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    SetSharing("A", false);
    MemTrouble(aPlace, IconSalt(aKey, hashOf(3), 0), 0, false);
    {
        bool leaked = false;
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (std::chrono::steady_clock::now() < until) {
            leaked = leaked || IconPieceAt(aKey, aPlace, hashOf(3), 0) || IconPieceAt(aKey, aPlace, hashOf(1), 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const std::string line = kIconPieceLine + frc::Hex(hashOf(3).substr(0, 4)) + " piece=0/1";
        const long at = LogFind(line, "", mark);
        Check(!leaked && at >= 0 && LogLine(at).find(" stored=0/0") != std::string::npos && LogCount(line, "", mark) == 1,
              "in flight: a piece on its way when sharing goes off is stopped: it is stored nowhere, then or later");
        Check(LogCount(kIconPieceLine + ic.hex(1), " bytes=", mark) == 0 && WaitFor([&] { return IconBlanksAt(aKey, aPlace, hashOf(6), 1) && IconBlanksAt(aKey, aPlace, hashOf(3), 1); }, 10),
              "in flight: no further piece is written, and the places it did reach, or was about to, are written over");
    }

    // ---- sharing on: written again above the empty pieces, named when whole
    {
        std::vector<int64_t> now;
        std::string v;
        int64_t blankSeq = 0;
        MemGet(aPlace, IconSalt(aKey, hashOf(1), 0), v, blankSeq);
        early = false;
        SetSharing("A", true);
        Check(named("6,3,1,0,2,4") && !early && FetchIcon(aKey, aPlace, hashOf(1), pics[1].size(), got, &now) && got == pics[1] && now.size() == 5 && now[0] > blankSeq,
              "sharing on: the icons are written again, above the empty pieces, and named once whole");
        Check(WaitFor([&] { return pictureThere(); }, 10) && WaitFor([&] { return FindFriend("B", a, fa) && IconGames(fa.st) == "6,3,1,0,2,4" && fa.st.pic == hReal2; }, 10),
              "sharing on: the profile picture is back beside them, and the friend's copy names both");
    }

    // ---- a friend is removed: the status moves, names the icons at once, and they are written at the new place
    t.answerSeconds = 0.2;
    SetTuning(t);
    std::string oldKey = aKey, oldPlace = aPlace, cKey, cPlace;
    Check(TestPeek("C", a, cKey, cPlace) && cKey == aKey && cPlace == aPlace, "remove: (C holds A's status key and place)");
    mark = LogSize();
    Remove("A", c);
    TestOwnPlace("A", aKey, aPlace);
    bool bLost = false, fewer = false;
    Check(aKey != oldKey && aPlace != oldPlace && WaitFor([&] {
              Friend f;
              bLost = bLost || !FindFriend("B", a, f) || IconGames(f.st) != "6,3,1,0,2,4";
              if (!StatusAt(aKey, aPlace, st)) return false;
              fewer = fewer || IconGames(st) != "6,3,1,0,2,4";
              return sound(aKey, aPlace, st);
          }, 15) && !fewer,
          "remove: at the new place the status names the six from its first writing, and their pieces follow");
    Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.st.time >= st.time; }, 10) && !bLost && IconGames(fa.st) == "6,3,1,0,2,4",
          "remove: the friend who stays saw the six named all along");
    {
        bool none = true;
        for (int k : six) {
            none = none && !FetchIcon(oldKey, aPlace, hashOf(k), pics[static_cast<size_t>(k)].size(), got) && IconPiecesAt(oldKey, aPlace, hashOf(k)) == 0 &&
                   IconSalt(oldKey, hashOf(k), 0) != IconSalt(aKey, hashOf(k), 0);
        }
        Status theirs;
        Check(none && !StatusAt(oldKey, aPlace, theirs), "remove: the one removed cannot work out the new places, nor open what lies there");
        Check(LogCount(kIconBlankLine, "", mark) == 0, "remove: (nothing is written over for that: the old place is left to run out)");
    }

    Shutdown();
    Check(StatusAt(aKey, aPlace, st) && st.state == SignedOff && IconGames(st) == "6,3,1,0,2,4" && sound(aKey, aPlace, st) && st.pic == hReal2,
          "exit: the 'signing off' status still names the icons, and their pieces stay");
    Check(!StatusAt(nKey, nPlace, st) && !StatusAt(sKey, sPlace, st), "exit: still nothing at the place of the user who does not share, nor of the one without friends");
    ben::Val users;
    Check(ReadDat(users) && users.Get("A") && users.Get("N"), "icon file: written");
    if (users.Get("A") && users.Get("N")) {
        const ben::Val& u = *users.Get("A");
        const ben::Val* list = u.Get("ic");
        bool good = list && list->type == ben::Val::List && list->list.size() >= 6 && u.Str_("is") == u.Str_("gs") && u.Int_("iq") > 0;
        int namedInFile = 0;
        if (good)
            for (const ben::Val& e : list->list) {
                good = good && e.Str_("k").size() == 8 && e.Str_("h").size() == 16 && e.Int_("z") >= 125 && e.Int_("q") > 0 && e.Int_("q") <= u.Int_("iq");
                namedInFile += e.Int_("m") != 0 && e.Int_("a") > 0 && e.Int_("n") == PicChunks(static_cast<size_t>(e.Int_("z"))) ? 1 : 0;
            }
        Check(good && namedInFile == 6, "icon file: which icons lie where, under which number, and which are named (keys ic, is, iq)");
        Check(!users.Get("N")->Get("ic") && !users.Get("N")->Get("is") && !users.Get("N")->Get("iq") && users.Get("B") && !users.Get("B")->Get("ic") &&
                  !users.Get("B")->Get("is"),
              "icon file: a user who sent none has none of those keys");
        Check(u.Str_("id").size() == 32 && CodeOf(frc::Ed25519Public(u.Str_("id"))) == a && u.Str_("code") == a,
              "icon file: the user's identity is as it was (it still makes the code)");
    }
    std::string text;
    FileBytes("friends.dat", text);
    bool inFile = text.empty();
    for (int k : {0, 1, 2, 3, 6})
        for (size_t at = 0; at + 24 <= pics[static_cast<size_t>(k)].size(); at += 24) {
            const std::string run = pics[static_cast<size_t>(k)].substr(at, 24);
            // (Only what tells this icon from any other small picture: tables are common to all.)
            if (Pic(kPicSmall).find(run) == std::string::npos && run != std::string(24, '\0')) inFile = inFile || text.find(run) != std::string::npos;
        }
    Check(!inFile, "icon file: no part of an icon's bytes is in friends.dat");
    return failed;
}

// The next start on the file IconSend1 left (the network in this process is
// empty again): the status names the icons it named, and nothing is written
// for them, before or after they are handed over, until they are due.
int IconSend2() {
    using namespace friends;
    const TestIcons ic;
    ben::Val users;
    const bool read = ReadDat(users) && users.Get("A") && users.Get("A")->Get("ic");
    UseMemoryNetwork();
    Tuning t = FastTuning();
    t.iconSeconds = 1000;
    t.pictureWaitSeconds = 600;
    SetTuning(t);
    KeepLog();
    Init(".", false);
    std::string key, place;
    Status st;
    TestOwnPlace("A", key, place);
    Check(read && Sharing("A") && List("A").size() == 1 && !StatusAt(key, place, st), "icons, next start: (A shares and has its friend; the network is empty)");
    SelfWith("A", 6, 8);
    bool fewer = false;
    Check(WaitFor([&] {
              if (!StatusAt(key, place, st)) return false;
              fewer = fewer || st.icons.size() != 6;
              return true;
          }, 10) && !fewer && st.icons.size() == 6 && st.icons[0].id == TitleOf(6) && st.icons[0].hash == ic.hash(6),
          "icons, next start: the first status names the six it named before, the game being played first");
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    Check(LogCount(kIconPieceLine, "") == 0, "icons, next start: no piece is written before the icons are handed over (they are not in the file)");
    std::vector<IconOut> list;
    for (int k : {3, 1, 0, 2, 4, 5, 6, 7}) list.push_back({TitleOf(k), k == 3 ? IconPic(53) : k == 0 ? IconPic(60) : ic.pic[static_cast<size_t>(k)]});
    Check(SetIcons("A", list) == 8, "icons, next start: (the icons are handed over)");
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    Check(LogCount(kIconPieceLine, "") == 0 && StatusAt(key, place, st) && IconGames(st) == "6,3,1,0,2,4",
          "icons, next start: handed over, they are not written again before they are due: a start soon after an exit costs no write");
    Shutdown();
    return failed;
}

// The start after that, with nothing handed over for a while: the status
// stops naming the icons; handed over later, they are written and named again.
int IconSend3() {
    using namespace friends;
    const TestIcons ic;
    ben::Val users;
    int64_t was = 0;
    if (ReadDat(users) && users.Get("A")) was = users.Get("A")->Int_("iq");
    if (users.Get("A")) {
        // (Without the profile picture the file names: taking that one back
        // after the same wait writes a status of its own.)
        ben::Val u = ben::Val::MakeDict();
        for (const auto& kv : users.Get("A")->dict)
            if (kv.first != "ph" && kv.first != "pz" && kv.first != "px") u.Set(kv.first, kv.second);
        users.Set("A", u);
        WriteDat(users);
    }
    UseMemoryNetwork();
    Tuning t = FastTuning();
    t.iconSeconds = 1000;
    t.pictureWaitSeconds = 2.5;
    t.republishSeconds = 600; // (no status is written again by itself in this run)
    SetTuning(t);
    KeepLog();
    Init(".", false);
    std::string key, place, got;
    Status st;
    TestOwnPlace("A", key, place);
    SelfWith("A", 6, 8);
    Check(was > 0 && WaitFor([&] { return StatusAt(key, place, st); }, 10) && st.icons.size() == 6, "icons never handed over: the status names those of before at first");
    Check(WaitFor([&] { return StatusAt(key, place, st) && st.icons.empty(); }, 8) && LogFind("icons named and not handed over", "") >= 0 &&
              LogCount(kIconPieceLine, "") == 0 && LogCount(kIconBlankLine, "") == 0,
          "icons never handed over: after pictureWaitSeconds the status names none, written then and not at its next turn; nothing was written for them");
    Check(ReadDat(users) && users.Get("A") && users.Get("A")->Get("ic") && users.Get("A")->Get("ic")->list.size() >= 6, "icons never handed over: (the file still knows where their pieces may lie)");
    if (users.Get("A") && users.Get("A")->Get("ic")) {
        bool none = true;
        for (const ben::Val& e : users.Get("A")->Get("ic")->list) none = none && e.Int_("m", 1) == 0;
        Check(none, "icons never handed over: and names none of them");
    }
    std::vector<IconOut> list;
    for (int k : {3, 1, 0, 2, 4, 5, 6, 7}) list.push_back({TitleOf(k), k == 3 ? IconPic(53) : k == 0 ? IconPic(60) : ic.pic[static_cast<size_t>(k)]});
    std::vector<int64_t> seqs;
    Check(SetIcons("A", list) == 8 && WaitFor([&] { return StatusAt(key, place, st) && IconGames(st) == "6,3,1,0,2,4"; }, 15) &&
              FetchIcon(key, place, ic.hash(1), ic.pic[1].size(), got, &seqs) && got == ic.pic[1] && seqs.size() == 5 && seqs[0] > 0,
          "icons never handed over: handed over later, they are written again and named once whole");
    // Taken back at the next start by a file that says the user does not share.
    Shutdown();
    return failed;
}

// A friends.dat whose icon keys and errands are not what the module writes.
int IconDat() {
    using namespace friends;
    const TestIcons ic;
    auto entry = [&](int game, int64_t places, int64_t seq, int64_t stored, int64_t named) {
        ben::Val e = ben::Val::MakeDict();
        e.Set("k", frc::Unhex(TitleOf(game))).Set("h", ic.hash(game)).Set("z", static_cast<int64_t>(ic.pic[static_cast<size_t>(game)].size()));
        e.Set("n", places).Set("q", seq).Set("a", stored).Set("w", stored).Set("m", named);
        return e;
    };
    auto listOf = [](std::initializer_list<ben::Val> entries) {
        ben::Val l = ben::Val::MakeList();
        for (const ben::Val& e : entries) l.list.push_back(e);
        return l;
    };
    auto placeOf = [](const std::string& name) { return frc::Sha256("status place of " + name); };
    auto keyOf = [](const std::string& name) { return frc::Sha256("status key of " + name); };
    const int64_t unow = UnixNow();
    ben::Val users = ben::Val::MakeDict();
    // As the module writes it: one icon named, all its pieces stored a minute ago.
    users.Set("good", OldUser("good", true, true).Set("is", placeOf("good")).Set("iq", 7000).Set("ic", listOf({entry(1, 5, 7000, unow - 60, 1)})));
    // Entries that are not what the module writes, around one that is.
    {
        ben::Val l = ben::Val::MakeList();
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("k", std::string(7, 'k')));
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("k", 8));
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("h", ic.hash(0).substr(1)));
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("h", ben::Val::MakeList()));
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("z", 124));
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("z", 3751));
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("z", INT64_MAX));
        l.list.push_back(entry(0, 1, 5, unow, 1).Set("z", -738));
        l.list.push_back(entry(0, 7, 5, unow, 1));
        l.list.push_back(entry(0, -1, 5, unow, 1));
        l.list.push_back(entry(0, INT64_MAX, 5, unow, 1));
        l.list.push_back(entry(0, 1, -5, unow, 1));
        l.list.push_back(entry(0, 1, INT64_MAX, unow, 1));
        l.list.push_back(entry(0, 1, 5, -1, 1));
        l.list.push_back(ben::Val(int64_t{5}));
        l.list.push_back(ben::Val("an entry"));
        l.list.push_back(ben::Val::MakeList());
        l.list.push_back(entry(2, 2, 6000, unow - 60, 1));
        l.list.push_back(entry(2, 2, 6001, unow - 60, 1)); // (a second one for the same icon)
        users.Set("odd", OldUser("odd", true, true).Set("is", placeOf("odd")).Set("iq", INT64_MAX).Set("ic", l));
    }
    // More entries than are ever kept; a list that is none; a place that is not the status'.
    {
        ben::Val l = ben::Val::MakeList();
        for (int k = 0; k < 90; k++) l.list.push_back(entry(k, 1, 5000, unow - 60, 1));
        users.Set("many", OldUser("many", true, true).Set("is", placeOf("many")).Set("iq", 5000).Set("ic", l));
    }
    users.Set("text", OldUser("text", true, true).Set("is", placeOf("text")).Set("iq", "7").Set("ic", "not a list"));
    users.Set("moved", OldUser("moved", true, true).Set("is", placeOf("another")).Set("iq", -9).Set("ic", listOf({entry(1, 5, 7000, unow - 60, 1)})));
    users.Set("short", OldUser("short", true, true).Set("is", "short").Set("ic", listOf({entry(1, 5, 7000, unow - 60, 1)})));
    // Icons in the file of a user who does not share (never written so by the module): taken back.
    users.Set("quiet", OldUser("quiet", false, false).Set("is", placeOf("quiet")).Set("iq", 7000).Set("ic", listOf({entry(2, 2, 7000, unow - 60, 1), entry(4, 0, 0, 0, 0)})));
    // Empty pieces still to be written at the last exit, and errands that are not what the module writes.
    auto tagOf = [&](const std::string& name, int game) { return frc::Unhex(IconSalt(keyOf(name), ic.hash(game), 0).substr(1, 16)); };
    auto errand = [&](const std::string& name, int game, int64_t from, int64_t left, int64_t seq) {
        ben::Val e = ben::Val::MakeDict();
        e.Set("c", "").Set("n", "").Set("o", -1).Set("i", "").Set("x", "");
        e.Set("k", 5).Set("sd", placeOf(name)).Set("ky", keyOf(name)).Set("l", left).Set("t", seq).Set("fr", from).Set("tg", tagOf(name, game));
        return e;
    };
    users.Set("due", OldUser("due", true, true).Set("e", listOf({errand("due", 1, 0, 3, 5000), errand("due", 1, 4, 1, 5000), errand("due", 1, 4, 2, 9000)})));
    users.Set("idle", OldUser("idle", false, false).Set("e", listOf({errand("idle", 2, 1, 2, 6000)})));
    {
        ben::Val shortSeed = errand("bad", 3, 0, 2, 7000), shortKey = errand("bad", 3, 0, 2, 7000), shortTag = errand("bad", 3, 0, 2, 7000),
                 noTag = errand("bad", 3, 0, 2, 7000), kind6 = errand("bad", 3, 0, 2, 7000);
        shortSeed.Set("sd", "short");
        shortKey.Set("ky", std::string(31, 'k'));
        shortTag.Set("tg", tagOf("bad", 3).substr(1));
        noTag.Set("tg", 8);
        kind6.Set("k", 6);
        users.Set("bad", OldUser("bad", true, true).Set("e", listOf({errand("bad", 3, 6, 1, 7000), errand("bad", 3, -1, 1, 7000), errand("bad", 3, INT64_MAX, 1, 7000),
                                                                      errand("bad", 3, 0, 4, 7000), errand("bad", 3, 0, 0, 7000), errand("bad", 3, 0, INT64_MAX, 7000),
                                                                      shortSeed, shortKey, shortTag, noTag, kind6})));
    }
    {
        // More empty pieces than are ever read: each of its own icon.
        ben::Val l = ben::Val::MakeList();
        for (int k = 0; k < 700; k++) {
            ben::Val e = errand("flood", 0, 0, 1, 7000);
            e.Set("tg", frc::Sha256("tag " + std::to_string(k)).substr(0, 8));
            l.list.push_back(e);
        }
        users.Set("flood", OldUser("flood", false, false).Set("e", l));
    }
    // A friend's status as a version of before icons kept it (read then, the
    // key "y" passed over, and written to the file without it), and that very
    // status still out there, naming an icon.
    {
        const std::string upSeed = frc::Sha256("the place of an updated user's friend"), upKey = frc::Sha256("a friend's status key");
        ben::Val u = OldUser("upgraded", true, true);
        ben::Val f = *u.Get("f");
        ben::Val body = ben::Val::MakeDict(), l = ben::Val::MakeList(), game = ben::Val::MakeList();
        game.list.push_back(frc::Unhex(TitleOf(1)));
        game.list.push_back("Juego 1");
        game.list.push_back(int64_t{100});
        l.list.push_back(game);
        body.Set("v", 2).Set("n", "Amigo de antes").Set("s", 0).Set("t", int64_t{1790000000}).Set("p", 77).Set("c", 2).Set("l", l);
        f.list[0].Set("p", frc::Ed25519Public(upSeed)).Set("b", ben::Encode(body));
        u.Set("f", f);
        users.Set("upgraded", u);
        Status theirs;
        theirs.nick = "Amigo de antes";
        theirs.time = 1790000000; // (the time of the copy in the file)
        theirs.total = 77;
        theirs.colour = 2;
        theirs.games.push_back({TitleOf(1), "Juego 1", 100});
        theirs.icons.push_back({TitleOf(1), ic.hash(1), static_cast<uint32_t>(ic.pic[1].size())});
        Check(Plant(upSeed, kStatusSalt, SealStatus(upKey, theirs, false, std::string(12, 'n'))), "after an update: (the friend's status, naming an icon, is out there)");
    }
    WriteDat(users);
    UseMemoryNetwork();
    Tuning t = FastTuning();
    t.iconSeconds = 1000;
    t.pictureWaitSeconds = 600;
    SetTuning(t);
    KeepLog();
    Init(".", false);
    {
        std::vector<Friend> l = List("upgraded");
        Check(l.size() == 1 && l[0].known && l[0].st.time == 1790000000 && l[0].st.games.size() == 1 && l[0].icons.empty(), "after an update: (the copy kept names no icon)");
        Check(WaitFor([&] { return (l = List("upgraded")).size() == 1 && l[0].icons.size() == 1; }, 10) && l[0].icons[0].id == TitleOf(1) &&
                  l[0].icons[0].pic == frc::Hex(ic.hash(1)) && l[0].st.time == 1790000000,
              "after an update: a status held without its icons is taken once more when the same status names some");
    }
    for (const char* name : {"good", "odd", "many", "text", "moved", "short", "due", "bad"}) SelfWith(name, 1, 8);
    Status st;
    std::string got;
    auto statusOf = [&](const std::string& name) { return WaitFor([&] { return StatusAt(keyOf(name), frc::Ed25519Public(placeOf(name)), st); }, 10); };
    Check(statusOf("good") && IconGames(st) == "1" && st.icons[0].hash == ic.hash(1) && st.icons[0].size == ic.pic[1].size(),
          "icon file: an icon the file names is named by the first status");
    Check(statusOf("odd") && IconGames(st) == "2" && st.icons[0].hash == ic.hash(2), "icon file: entries that are not the module's are passed over, the one that is stays");
    Check(statusOf("many") && IconGames(st) == "1,0,2,3,4,5", "icon file: of ninety entries no more than the module ever keeps are read; six are named, the game played first");
    Check(statusOf("text") && st.icons.empty() && statusOf("moved") && st.icons.empty() && statusOf("short") && st.icons.empty(),
          "icon file: a list that is none, or one for a place that is not the status', names nothing");
    // (A number at the far end of the range must not stop icons being sent.)
    Check(ic.give("odd", {2, 1}) == 2 && WaitFor([&] { return StatusAt(keyOf("odd"), frc::Ed25519Public(placeOf("odd")), st) && IconGames(st) == "1,2"; }, 10) &&
              FetchIcon(keyOf("odd"), frc::Ed25519Public(placeOf("odd")), ic.hash(1), ic.pic[1].size(), got) && got == ic.pic[1],
          "icon file: a number at the end of the range does not stop an icon being sent");
    Check(ic.give("text", {1}) == 1 && WaitFor([&] { return StatusAt(keyOf("text"), frc::Ed25519Public(placeOf("text")), st) && IconGames(st) == "1"; }, 10),
          "icon file: nor does a number that is none");
    {
        const std::string place = frc::Ed25519Public(placeOf("quiet"));
        Check(!Sharing("quiet") && WaitFor([&] { return IconBlanksAt(keyOf("quiet"), place, ic.hash(2), 2); }, 10) && IconPiecesAt(keyOf("quiet"), place, ic.hash(2)) == 2 &&
                  IconPiecesAt(keyOf("quiet"), place, ic.hash(4)) == 0 && !StatusAt(keyOf("quiet"), place, st),
              "icon file: icons in the file of a user who does not share are taken back: their places written over, nothing else written");
    }
    {
        const std::string place = frc::Ed25519Public(placeOf("due"));
        std::string v;
        int64_t seq0 = 0, seq4 = 0;
        Check(WaitFor([&] { return IconBlanksAt(keyOf("due"), place, ic.hash(1), 1) && MemGet(place, IconSalt(keyOf("due"), ic.hash(1), 4), v, seq4); }, 10) &&
                  IconPiecesAt(keyOf("due"), place, ic.hash(1)) == 2 && MemGet(place, IconSalt(keyOf("due"), ic.hash(1), 0), v, seq0) && seq0 == 5000 && seq4 == 5000,
              "icon errands: empty pieces left to write at the last exit are written, under the number they were given (a place's second errand is passed over)");
        const std::string idle = frc::Ed25519Public(placeOf("idle"));
        Check(WaitFor([&] { return MemGet(idle, IconSalt(keyOf("idle"), ic.hash(2), 1), v, seq0); }, 10) && seq0 == 6000 && IconPiecesAt(keyOf("idle"), idle, ic.hash(2)) == 1,
              "icon errands: and so for a user who does not share");
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    Check(IconPiecesAt(keyOf("bad"), frc::Ed25519Public(placeOf("bad")), ic.hash(3)) == 0 && statusOf("bad"), "icon errands: those that are not what the module writes write nothing");
    Shutdown();
    ben::Val now;
    size_t flood = 0;
    if (ReadDat(now) && now.Get("flood") && now.Get("flood")->Get("e")) flood = now.Get("flood")->Get("e")->list.size();
    Check(flood <= 512 && now.Get("many") && now.Get("many")->Get("ic") && now.Get("many")->Get("ic")->list.size() <= 24,
          "icon file: no more empty pieces and no more icons are kept than the module ever writes (" + std::to_string(flood) + ")");
    return failed;
}

// A friends.dat in which nobody shares and empty pieces are still to be
// written (sharing was turned off and the program closed right after): they
// are written at the next start all the same, unless they were asked for so
// long ago that nothing can be left to write over.
int IconDat2() {
    using namespace friends;
    const TestIcons ic;
    auto placeOf = [](const std::string& name) { return frc::Sha256("status place of " + name); };
    auto keyOf = [](const std::string& name) { return frc::Sha256("status key of " + name); };
    // (`asked` < 0: no such key, as a file of before it was kept.)
    auto errand = [&](const std::string& name, int kind, int game, int64_t from, int64_t asked) {
        ben::Val e = ben::Val::MakeDict();
        e.Set("c", "").Set("n", "").Set("o", -1).Set("i", "").Set("x", "");
        e.Set("k", kind).Set("sd", placeOf(name)).Set("ky", keyOf(name)).Set("l", 1).Set("t", 6000).Set("fr", from);
        if (kind == 5) e.Set("tg", frc::Unhex(IconSalt(keyOf(name), ic.hash(game), 0).substr(1, 16)));
        if (asked >= 0) e.Set("qa", asked);
        return e;
    };
    const int64_t unow = UnixNow();
    ben::Val users = ben::Val::MakeDict(), l = ben::Val::MakeList();
    l.list.push_back(errand("idle", 5, 1, 0, unow - 60));       // an icon's piece, asked for a minute ago
    l.list.push_back(errand("idle", 5, 2, 1, -1));              // one from a file that does not say when
    l.list.push_back(errand("idle", 5, 3, 0, unow - 4 * 3600)); // one asked for four hours ago
    l.list.push_back(errand("idle", 5, 4, 0, unow + 9 * 3600)); // one asked for in the future: as if now
    l.list.push_back(errand("idle", 4, 0, 0, unow - 60));       // the profile picture's places likewise
    l.list.push_back(errand("idle", 4, 0, 1, -1));
    l.list.push_back(errand("idle", 4, 0, 2, unow - 4 * 3600));
    users.Set("idle", OldUser("idle", false, false).Set("e", l));
    users.Set("other", OldUser("other", false, true));
    WriteDat(users);
    UseMemoryNetwork();
    SetTuning(FastTuning());
    KeepLog();
    Init(".", false);
    const std::string key = keyOf("idle"), place = frc::Ed25519Public(placeOf("idle"));
    std::string v;
    int64_t seq = 0;
    Check(!Sharing("idle") && !Sharing("other"), "errands, nobody shares: (no user of the file shares)");
    Check(WaitFor([&] {
              return IconBlanksAt(key, place, ic.hash(1), 1) && MemGet(place, IconSalt(key, ic.hash(2), 1), v, seq) && IconBlanksAt(key, place, ic.hash(4), 1) &&
                     BlanksAt(key, place, 0, 2);
          }, 10),
          "errands, nobody shares: empty pieces left to write are written at the next start though no user shares");
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    Status st;
    Check(IconPiecesAt(key, place, ic.hash(3)) == 0 && PiecesAt(place) == 2 && !StatusAt(key, place, st),
          "errands, nobody shares: one asked for more than three hours ago is not written (nothing can be left there); nor is anything else");
    Check(LogCount("put ", "") == 5 && LogCount(" blank piece=", "") == 5 && LogCount("get ", "") == 0, "errands, nobody shares: those five writes are all the network sees");
    Shutdown();
    ben::Val now;
    Check(ReadDat(now) && now.Get("idle") && now.Get("idle")->Get("e") && now.Get("idle")->Get("e")->list.empty(),
          "errands, nobody shares: the file keeps none of them, written or too old");
    return failed;
}

// The sender while something else is wanted of the network: a message is
// not kept waiting by a piece of an icon on its way, the status goes before
// the pieces still to write, and neither is the exit kept waiting.
int IconWait() {
    using namespace friends;
    const TestIcons ic;
    UseMemoryNetwork();
    Tuning t = FastTuning();
    t.iconSeconds = 1000;
    SetTuning(t);
    KeepLog();
    Init(".", false);
    for (const char* who : {"A", "B"}) StartUser(who);
    const std::string b = OwnCode("B");
    Check(Befriend("A", "B"), "waiting: (A and B are friends)");
    std::string aKey, aPlace;
    TestOwnPlace("A", aKey, aPlace);
    Status st;
    auto since = [](std::chrono::steady_clock::time_point from) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); };
    // The first piece of the second icon (five pieces) takes three seconds to find its nodes; so does the first of the third.
    SelfWith("A", -1, 4);
    MemTrouble(aPlace, IconSalt(aKey, ic.hash(1), 0), 3.0, false);
    MemTrouble(aPlace, IconSalt(aKey, ic.hash(2), 0), 3.0, false);
    Check(ic.give("A", {0, 1, 2}) == 3 && WaitFor([&] { return IconPieceAt(aKey, aPlace, ic.hash(0), 0); }, 10), "waiting: (the first icon is stored; a piece of the second is on its way)");
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    const std::string held = kIconPieceLine + ic.hex(1) + " piece=0/5";
    size_t mark = LogSize();
    auto from = std::chrono::steady_clock::now();
    Check(LogCount(held, "") == 0 && SendMessage("A", b, "hola") && WaitFor([&] { return MessageState("A", b) == MsgState::Stored; }, 10),
          "waiting: (a message is sent while that piece is on its way)");
    const double took = since(from);
    const long stopped = LogFind(held, " stored=0/0", mark), message = LogFind("put message to=" + b, "", mark);
    Check(took < 1.0, "waiting: the message is stored without waiting for the piece (" + std::to_string(took) + " s; the piece takes 3 s)");
    Check(stopped >= 0 && message > stopped && !IconPieceAt(aKey, aPlace, ic.hash(1), 0), "waiting: the piece on its way was stopped for it, nothing of it stored");
    Check(WaitFor([&] { return IconPieceAt(aKey, aPlace, ic.hash(1), 1); }, 10) && IconPieceAt(aKey, aPlace, ic.hash(1), 0) && LogCount(held, "", mark) == 2 &&
              LogCount(held, " stored=1/1", mark) == 1,
          "waiting: the piece is written again right after, and the icon's other pieces follow");
    {
        // The status that carries the message's mark was due while the piece was written again: it goes before the next piece.
        const long status = LogFind(kStatusLine, "", static_cast<size_t>(message)), next = LogFind(kIconPieceLine + ic.hex(1) + " piece=1/5", "", mark);
        Check(status >= 0 && next > status && StatusAt(aKey, aPlace, st) && st.wake.size() == 1, "waiting: a status that is due is written before the pieces still to write");
    }
    // The exit while a piece is on its way.
    Check(WaitFor([&] { return IconPieceAt(aKey, aPlace, ic.hash(1), 4); }, 10), "waiting: (the second icon is stored; a piece of the third is on its way)");
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    from = std::chrono::steady_clock::now();
    Shutdown();
    const double exitTook = since(from);
    Check(exitTook < 1.0 && StatusAt(aKey, aPlace, st) && st.state == SignedOff && !IconPieceAt(aKey, aPlace, ic.hash(2), 0),
          "waiting: the exit does not wait for a piece on its way either: the goodbye is written, the piece is not (" + std::to_string(exitTook) + " s)");
    Check(IconGames(st) == "0,1", "waiting: the goodbye names the icons that were whole");
    return failed;
}

// "--icon-get1": the receiver (nothing fetched that no page asked for, one
// icon asked for, the same icon from two friends, a game that leaves a
// status, pieces that are not what they must be, a friend who lists many,
// the folder's size, a friend removed elsewhere); "--icon-get2": the next
// start on what that run left.

const char* const kIconFetchLine = "get icon from=";
std::string HexOf(const std::string& hash) {
    return frc::Hex(hash);
}
// A friend's icon as the pages see it: the entry of List for that game ("" when there is none).
friends::FriendIcon IconOf(const std::string& owner, const std::string& code, int game) {
    friends::Friend f;
    if (FindFriend(owner, code, f))
        for (const friends::FriendIcon& i : f.icons)
            if (i.id == TitleOf(game)) return i;
    return {};
}
void CleanIconPics() {
    for (int k = 0; k < 100; k++)
        for (size_t pad : {size_t{0}, size_t{700}, size_t{3012}}) {
            const std::string path = PicPath(friends::PictureHash(IconPic(k, pad)));
            remove(path.c_str());
            remove((path + ".tmp").c_str());
        }
    CleanPics();
}

int IconGet1() {
    using namespace friends;
    const TestIcons ic;
    const std::string real2 = Pic(kPicReal2), hReal2 = PictureHash(real2), xReal2 = frc::Hex(hReal2);
    UseMemoryNetwork();
    Tuning t = FastTuning();
    t.iconSeconds = 1000;
    SetTuning(t);
    KeepLog();
    Init(".", false);
    for (const char* who : {"A", "B", "C", "G"}) StartUser(who);
    const std::string a = OwnCode("A"), b = OwnCode("B"), c = OwnCode("C"), g = OwnCode("G");
    Check(Befriend("B", "A") && Befriend("B", "C") && Befriend("B", "G") && Befriend("A", "C"), "icons: (B is friends with A, C and G; A with C)");
    std::string aKey, aPlace, got;
    TestOwnPlace("A", aKey, aPlace);
    Status st;
    Friend fa;
    auto hx = [&](int k) { return HexOf(ic.hash(k)); };
    auto fetched = [&](const std::string& from, const std::string& hash, size_t since = 0) { return LogCount(kIconFetchLine + from, " hash=" + frc::Hex(hash.substr(0, 4)), since); };
    auto ready = [&](const std::string& code, int game, int icon) {
        const FriendIcon i = IconOf("B", code, game);
        std::string bytes;
        return i.pic == hx(icon) && i.ready && PictureOf(i.pic, bytes) && bytes == ic.pic[static_cast<size_t>(icon)] && PictureCheck(bytes);
    };
    auto listed = [&](const std::string& code, int game, int icon) {
        const FriendIcon i = IconOf("B", code, game);
        return i.pic == hx(icon) && !i.ready;
    };
    auto held = [&](int icon) {
        std::string bytes;
        return PictureOf(hx(icon), bytes) && bytes == ic.pic[static_cast<size_t>(icon)];
    };

    // ---- A shows a profile picture and four icons; B asks for none
    SetTerms("A", kTermsVersion);
    SetPictureOn("A", true);
    SelfWith("A", 0, 8);
    Check(SetPicture("A", real2) && ic.give("A", {0, 1, 2, 3}) == 4 && WaitFor([&] { return FindFriend("B", a, fa) && IconGames(fa.st) == "0,1,2,3" && fa.pic == xReal2; }, 15),
          "receiver: (A's status names four icons; B is shown A with its profile picture)");
    Check(fa.icons.size() == 4 && listed(a, 0, 0) && listed(a, 1, 1) && listed(a, 2, 2) && listed(a, 3, 3) && IconOf("B", a, 4).pic.empty(),
          "receiver: the friend's entry lists the four, each by its game and its name, none held");
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    Check(LogCount(kIconFetchLine, "") == 0 && !held(0) && !held(1) && !Exists(PicPath(ic.hash(1))) && PictureOf(xReal2, got) && got == real2,
          "receiver: an icon no page asked for is not fetched; the profile picture is, as before");
    // What a page may hand over that is no wish at all.
    WantPictures("B", {{"12345", hx(1)}, {a, "zz"}, {a, hx(1).substr(1)}, {a, hx(1) + "00"}, {"", ""}});
    WantPictures("nobody at all", {{a, hx(1)}});
    WantPictures("A", {{a, hx(1)}});
    std::this_thread::sleep_for(std::chrono::milliseconds(700));
    Check(LogCount(kIconFetchLine, "") == 0, "receiver: a wish that names no friend's icon fetches nothing (nor one of a user who is not that friend's friend)");

    // ---- B asks for one
    const unsigned version = Version();
    WantPictures("B", {{a, hx(1)}});
    Check(WaitFor([&] { return ready(a, 1, 1); }, 10) && FileIs(PicPath(ic.hash(1)), ic.pic[1]) && Version() != version,
          "receiver: the icon asked for arrives: the entry says so, the bytes are identical, and it is kept as a file");
    Check(fetched(a, ic.hash(1)) == 5 && LogCount(kIconFetchLine, "") == 5 && LogCount(kIconFetchLine, " found=1") == 5 && listed(a, 0, 0) && listed(a, 2, 2) && !held(0),
          "receiver: read in five pieces, each once; the three not asked for are not fetched");
    Check(FindFriend("B", a, fa) && fa.pic == xReal2 && PictureOf(xReal2, got) && got == real2, "receiver: the profile picture is shown beside it");

    // ---- the same icon announced by two friends is fetched and kept once
    SelfWith("C", 0, 3);
    Check(SetIcons("C", {{TitleOf(0), ic.pic[0]}, {TitleOf(1), ic.pic[1]}, {TitleOf(2), ic.pic[9]}}) == 3 &&
              WaitFor([&] { Friend f; return FindFriend("B", c, f) && f.icons.size() == 3; }, 15),
          "two friends: (C's status names three icons, two of them the very icons A has)");
    Check(ready(c, 1, 1) && fetched(c, ic.hash(1)) == 0 && listed(c, 0, 0) && listed(c, 2, 9), "two friends: the one B holds from A is there for C's entry at once, with nothing fetched");
    Check(Terms("C") == 1 && !PictureOn("C") && !PictureWanted("C") && Sharing("C"),
          "two friends: (C sends its icons under the terms of before, with the picture switch off: sharing is all it takes)");
    size_t mark = LogSize();
    WantPictures("B", {{c, hx(0)}, {a, hx(0)}, {a, hx(1)}, {c, hx(1)}});
    Check(WaitFor([&] { return ready(c, 0, 0) && ready(a, 0, 0); }, 10) && LogCount(kIconFetchLine, " hash=" + hx(0).substr(0, 8)) == 1 && fetched(c, ic.hash(0)) == 1 &&
              LogCount(kIconFetchLine, "", mark) == 1 && FileIs(PicPath(ic.hash(0)), ic.pic[0]),
          "two friends: asked for from both, it is read once (from the one wanted more) and held once, for both entries");

    // ---- a game leaves a status: its icon stays while another status lists it, and goes when none does
    SelfWith("A", 0, 1);
    Check(WaitFor([&] { return FindFriend("B", a, fa) && IconGames(fa.st) == "0"; }, 10) && fa.icons.size() == 1, "dropped: (A's status lists one game and its icon)");
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    Check(held(1) && Exists(PicPath(ic.hash(1))) && ready(c, 1, 1), "dropped: an icon one friend no longer lists stays while another's status lists it");
    Check(SetIcons("C", {{TitleOf(0), ic.pic[0]}, {TitleOf(2), ic.pic[9]}}) == 2 && WaitFor([&] { return !held(1) && !Exists(PicPath(ic.hash(1))); }, 10) &&
              IconOf("B", c, 1).pic.empty(),
          "dropped: once no friend's status lists it, it is dropped and its file deleted (though a page still asks for it)");
    Check(held(0) && ready(a, 0, 0) && ready(c, 0, 0) && FindFriend("B", a, fa) && fa.pic == xReal2, "dropped: the others stay");
    // ---- ...and with iconKeepSeconds it stays that long after the last status listed it
    {
        t.iconKeepSeconds = 2.5;
        SetTuning(t);
        WantPictures("B", {{c, hx(9)}});
        Check(WaitFor([&] { return ready(c, 2, 9); }, 10), "kept: (B holds an icon of C's)");
        mark = LogSize();
        Check(SetIcons("C", {{TitleOf(0), ic.pic[0]}}) == 1 && WaitFor([&] { return IconOf("B", c, 2).pic.empty() && FindFriend("B", c, fa) && fa.icons.size() == 1; }, 10),
              "kept: (C's status no longer lists it)");
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        Check(held(9) && FileIs(PicPath(ic.hash(9)), ic.pic[9]), "kept: an icon no status lists any more is still held a while later");
        Check(SetIcons("C", {{TitleOf(0), ic.pic[0]}, {TitleOf(2), ic.pic[9]}}) == 2 && WaitFor([&] { return ready(c, 2, 9); }, 10) && fetched(c, ic.hash(9), mark) == 0,
              "kept: listed again within that time, it is there at once with nothing read");
        Check(SetIcons("C", {{TitleOf(0), ic.pic[0]}}) == 1 && WaitFor([&] { return IconOf("B", c, 2).pic.empty(); }, 10), "kept: (and no longer listed again)");
        const auto from = std::chrono::steady_clock::now();
        Check(WaitFor([&] { return !held(9) && !Exists(PicPath(ic.hash(9))); }, 10) &&
                  std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count() > 1.5 && held(0),
              "kept: after iconKeepSeconds it is dropped and its file deleted");
        // A profile picture is not kept so, though an icon record names it too.
        t.iconKeepSeconds = 0;
        SetTuning(t);
        WantPictures("B", {});
        Check(Tuning().iconKeepSeconds == 7200 && SetIcons("C", {{TitleOf(0), ic.pic[0]}, {TitleOf(2), ic.pic[9]}}) == 2 &&
                  WaitFor([&] { return listed(c, 2, 9); }, 10),
              "kept: (C lists the icon again, as before; two hours is how long one is kept)");
    }

    // ---- pieces that are not what they must be
    ben::Val users;
    const std::string aSeed = ReadDat(users) && users.Get("A") ? users.Get("A")->Str_("gs") : std::string();
    Check(aSeed.size() == 32 && frc::Ed25519Public(aSeed) == aPlace, "hostile pieces: (the test has the key of A's status place, as only A does)");
    WantPictures("B", {});
    SelfWith("A", 0, 8);
    Check(WaitFor([&] { return FindFriend("B", a, fa) && IconGames(fa.st) == "0,1,2,3"; }, 10) && ready(a, 0, 0) && listed(a, 1, 1) && listed(a, 2, 2) && listed(a, 3, 3),
          "hostile pieces: (A's status names the four again)");
    // One piece written over with something that is no piece: asked for again, never shown; put back, the icon arrives.
    Check(aSeed.size() == 32 && Plant(aSeed, IconSalt(aKey, ic.hash(2), 1), std::string(1, 2) + frc::RandomBytes(300)), "hostile pieces: (a piece of an icon of two is written over with random bytes)");
    mark = LogSize();
    WantPictures("B", {{a, hx(2)}});
    {
        const std::string miss = kIconFetchLine + a + " hash=" + hx(2).substr(0, 8) + " piece=1/2";
        Check(WaitFor([&] { return LogCount(miss, " found=0", mark) >= 4; }, 10) && listed(a, 2, 2) && !held(2) && !Exists(PicPath(ic.hash(2))),
              "hostile pieces: a piece that is not there is asked for again and again; the icon is not held");
        Check(LogCount(kIconFetchLine + a + " hash=" + hx(2).substr(0, 8) + " piece=0/2", "", mark) == 1, "hostile pieces: the piece already read is not asked for again");
        double at[4];
        for (int k = 0; k < 4; k++) at[k] = LogTime(LogFind(miss, " found=0", mark, k + 1));
        Check(at[1] - at[0] >= 0.19 && at[2] - at[1] >= 0.39 && at[3] - at[2] >= 0.79, "hostile pieces: each time after a wait twice as long as the one before");
        Check(Plant(aSeed, IconSalt(aKey, ic.hash(2), 1), SealPicChunk(aKey, ic.hash(2), 1, ic.pic[2].substr(kPicChunk))), "hostile pieces: (the piece is put back)");
        RefreshNow();
        Check(WaitFor([&] { return ready(a, 2, 2); }, 10) && FileIs(PicPath(ic.hash(2)), ic.pic[2]), "hostile pieces: once the piece is there the icon arrives, identical");
    }
    // A piece of the profile picture, and a piece of another icon, offered at an icon's place: not taken.
    Check(Plant(aSeed, IconSalt(aKey, ic.hash(3), 0), SealPicChunk(aKey, hReal2, 0, real2.substr(0, kPicChunk))), "hostile pieces: (a piece of the profile picture is put at an icon's place)");
    mark = LogSize();
    WantPictures("B", {{a, hx(3)}, {a, hx(2)}});
    {
        const std::string line = kIconFetchLine + a + " hash=" + hx(3).substr(0, 8) + " piece=0/1";
        Check(WaitFor([&] { return LogCount(line, " found=0", mark) >= 2; }, 10) && LogCount(line, " found=1", mark) == 0 && listed(a, 3, 3),
              "hostile pieces: a piece of the profile picture under an icon's name is not taken");
        Check(Plant(aSeed, IconSalt(aKey, ic.hash(3), 0), SealPicChunk(aKey, ic.hash(0), 0, ic.pic[0])) && Plant(aSeed, IconSalt(aKey, ic.hash(3), 0), SealPicChunk(aKey, ic.hash(3), 0, ic.pic[3].substr(1))),
              "hostile pieces: (then a piece of another icon, then one of this icon that is a byte short)");
        RefreshNow();
        const int before = LogCount(line, " found=0", mark);
        Check(WaitFor([&] { return LogCount(line, " found=0", mark) >= before + 2; }, 10) && LogCount(line, " found=1", mark) == 0, "hostile pieces: nor is one of another icon, or of another length");
        // Sealed by the friend as that piece of that icon, as long as it must be, and not the bytes the hash names: refused, for good.
        std::string wrong = ic.pic[3];
        wrong[400] ^= 1;
        Check(Plant(aSeed, IconSalt(aKey, ic.hash(3), 0), SealPicChunk(aKey, ic.hash(3), 0, wrong)), "hostile pieces: (then the friend's own seal over other bytes of the right length)");
        RefreshNow();
        Check(WaitFor([&] { return LogFind("icon from=" + a + " hash=" + hx(3).substr(0, 8), " refused", mark) >= 0; }, 10) && listed(a, 3, 3) && !Exists(PicPath(ic.hash(3))) &&
                  !Exists(PicPath(ic.hash(3)) + ".tmp") && !Exists(PicPath(PictureHash(wrong))),
              "hostile pieces: an icon whose bytes do not make the hash named is refused: not held, nothing kept");
        const int gets = LogCount(line, "", mark);
        RefreshNow();
        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
        Check(LogCount(line, "", mark) == gets && listed(a, 3, 3) && ready(a, 2, 2), "hostile pieces: and it is not fetched from that friend again while the status goes on listing it");
    }

    // ---- a friend whose status lists more than a status may, a length no icon has, and other icons every time
    {
        std::string gKey, gPlace;
        TestOwnPlace("G", gKey, gPlace);
        SetSharing("G", false);
        Friend fg;
        Check(WaitFor([&] { return FindFriend("B", g, fg) && fg.st.state == SignedOff; }, 10), "many icons: (G has stopped sharing; the test writes at G's place from here on)");
        const std::string gSeed = ReadDat(users) && users.Get("G") ? users.Get("G")->Str_("gs") : std::string();
        auto status = [&](int64_t time, const std::string& y) {
            ben::Val d = ben::Val::MakeDict();
            d.Set("v", 2).Set("n", "Prueba G").Set("s", 0).Set("t", time).Set("p", 5).Set("c", 3);
            ben::Val l = ben::Val::MakeList();
            for (int k = 0; k < 8; k++) {
                ben::Val game = ben::Val::MakeList();
                game.list.push_back(frc::Unhex(TitleOf(k)));
                game.list.push_back("Juego " + std::to_string(k));
                game.list.push_back(int64_t{100});
                l.list.push_back(game);
            }
            d.Set("l", l).Set("y", y);
            return std::string(1, 2) + SealLike(gKey, "status", frc::RandomBytes(12), ben::Encode(d));
        };
        auto name = [](const std::string& what, int k) { return friends::PictureHash(what + std::to_string(k)); };
        // Nine records: the first names a length no icon has, the ninth is one too many.
        std::string y = IconRecord(IconKey(TitleOf(0)), name("z", 0), 65535);
        std::vector<std::pair<std::string, std::string>> want = {{g, HexOf(name("z", 0))}};
        for (int k = 0; k < 8; k++) {
            y += IconRecord(IconKey(TitleOf(k)), name("x", k), 3000);
            want.emplace_back(g, HexOf(name("x", k)));
        }
        const int64_t time = UnixNow() + 100000;
        mark = LogSize();
        Check(gSeed.size() == 32 && frc::Ed25519Public(gSeed) == gPlace && Plant(gSeed, kStatusSalt, status(time, y)) &&
                  WaitFor([&] { return FindFriend("B", g, fg) && fg.icons.size() == 7; }, 10) && fg.icons[0].id == TitleOf(0) && fg.icons[0].pic == HexOf(name("x", 0)) &&
                  fg.icons[6].pic == HexOf(name("x", 6)),
              "many icons: of nine records, one with a length of 65535, the seven good ones among the first eight are listed");
        WantPictures("B", want);
        auto begun = [&](const std::string& what) {
            int n = 0;
            for (int k = 0; k < 8; k++) n += fetched(g, name(what, k), mark) > 0 ? 1 : 0;
            return n;
        };
        Check(WaitFor([&] { return begun("x") == 7; }, 10) && fetched(g, name("z", 0), mark) == 0 && fetched(g, name("x", 7), mark) == 0,
              "many icons: those seven are asked for; the one with the huge length and the ninth never are");
        // Eight other icons at once: only one more is begun (eight in all), the rest wait their turn.
        y.clear();
        want.clear();
        for (int k = 0; k < 8; k++) {
            y += IconRecord(IconKey(TitleOf(k)), name("y", k), 3000);
            want.emplace_back(g, HexOf(name("y", k)));
        }
        Check(Plant(gSeed, kStatusSalt, status(time + 1, y)) && WaitFor([&] { return FindFriend("B", g, fg) && fg.icons.size() == 8 && fg.icons[0].pic == HexOf(name("y", 0)); }, 10),
              "many icons: (the status lists eight other icons)");
        WantPictures("B", want);
        std::this_thread::sleep_for(std::chrono::milliseconds(2000));
        Check(begun("y") == 1 && fetched(g, name("y", 0), mark) > 0, "many icons: of a friend's icons eight are begun at once and no more: the ninth is the one wanted most, the others wait");
        t.iconStartSeconds = 0.4;
        SetTuning(t);
        Check(WaitFor([&] { return begun("y") >= 4; }, 10), "many icons: one more is begun every iconStartSeconds");
        t.iconStartSeconds = 0;
        SetTuning(t);
        // A record that names A's profile picture (which B holds, fetched unasked) with a length that is not its own:
        // not that icon, and not fetched; with its own length it is the same picture, and held.
        const size_t mark2 = LogSize();
        const unsigned other = real2.size() == 3000 ? 2999 : 3000;
        Check(real2.size() <= kIconMaxBytes && Plant(gSeed, kStatusSalt, status(time + 2, IconRecord(IconKey(TitleOf(0)), hReal2, other))) &&
                  WaitFor([&] { return FindFriend("B", g, fg) && fg.icons.size() == 1 && fg.icons[0].pic == xReal2; }, 10),
              "held by name: (a status lists an icon by the name of a profile picture B holds, with another length)");
        WantPictures("B", {{g, xReal2}});
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        Check(FindFriend("B", g, fg) && fg.icons.size() == 1 && !fg.icons[0].ready && fetched(g, hReal2, mark2) == 0 && PictureOf(xReal2, got) && got == real2,
              "held by name: a picture of that name and another length does not count as the icon, and nothing is fetched for it");
        Check(Plant(gSeed, kStatusSalt, status(time + 3, IconRecord(IconKey(TitleOf(0)), hReal2, static_cast<unsigned>(real2.size())))) &&
                  WaitFor([&] { return FindFriend("B", g, fg) && fg.icons.size() == 1 && fg.icons[0].ready; }, 10) && fetched(g, hReal2, mark2) == 0,
              "held by name: with the length it has, the same bytes are the same icon");
        Check(Plant(gSeed, kStatusSalt, status(time + 4, IconRecord(IconKey("0100abcdef999999"), hReal2, 3000))) &&
                  WaitFor([&] { return FindFriend("B", g, fg) && fg.icons.empty(); }, 10),
              "held by name: (G's status lists no icon again)");
        WantPictures("B", {});
    }

    // ---- the folder's size: icons nobody asks for go first, then the least wanted; a profile picture never
    {
        std::vector<IconOut> list;
        for (int k = 0; k < 4; k++) list.push_back({TitleOf(k), ic.pic[static_cast<size_t>(20 + k)]});
        Check(SetIcons("C", {}) == 0 && SetIcons("A", list) == 4 && WaitFor([&] { return listed(a, 0, 20) && listed(a, 3, 23) && !held(0) && !held(2); }, 15),
              "size: (A's four games have other icons now; C names none; what B held of the ones before is dropped)");
        WantPictures("B", {{a, hx(20)}, {a, hx(21)}, {a, hx(22)}, {a, hx(23)}});
        Check(WaitFor([&] { return ready(a, 0, 20) && ready(a, 1, 21) && ready(a, 2, 22) && ready(a, 3, 23); }, 10), "size: (B holds the four, and A's profile picture)");
        WantPictures("B", {{a, hx(20)}, {a, hx(21)}});
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        Check(ready(a, 2, 22) && ready(a, 3, 23), "size: an icon no page asks for any more stays while the status lists it and there is room");
        const size_t one = ic.pic[20].size();
        t.pictureCacheBytes = real2.size() + 3 * one + 10;
        SetTuning(t);
        Check(WaitFor([&] { return listed(a, 2, 22) && !Exists(PicPath(ic.hash(22))); }, 10) && ready(a, 3, 23) && ready(a, 0, 20) && ready(a, 1, 21),
              "size: over the size, an icon nobody asks for goes first, the one that came first");
        t.pictureCacheBytes = real2.size() + 2 * one + 10;
        SetTuning(t);
        Check(WaitFor([&] { return listed(a, 3, 23) && !Exists(PicPath(ic.hash(23))); }, 10) && ready(a, 0, 20) && ready(a, 1, 21), "size: then the other one nobody asks for");
        mark = LogSize();
        t.pictureCacheBytes = real2.size() + one + 10;
        SetTuning(t);
        Check(WaitFor([&] { return listed(a, 1, 21) && !Exists(PicPath(ic.hash(21))); }, 10) && ready(a, 0, 20), "size: then, of those asked for, the least wanted");
        t.pictureCacheBytes = 10;
        SetTuning(t);
        Check(WaitFor([&] { return listed(a, 0, 20) && !Exists(PicPath(ic.hash(20))); }, 10) && FindFriend("B", a, fa) && fa.pic == xReal2 && PictureOf(xReal2, got) &&
                  got == real2 && FileIs(PicPath(hReal2), real2),
              "size: a profile picture a friend is shown with is never dropped for the size");
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        Check(LogCount(kIconFetchLine, "", mark) == 0 && listed(a, 0, 20) && listed(a, 1, 21), "size: what was dropped for the size is not fetched again while nothing changes");
        t.pictureCacheBytes = Tuning().pictureCacheBytes;
        SetTuning(t);
        WantPictures("B", {{a, hx(23)}, {a, hx(22)}, {a, hx(21)}, {a, hx(20)}});
        Check(Tuning().pictureCacheBytes == (16u << 20) && WaitFor([&] { return ready(a, 0, 20) && ready(a, 1, 21) && ready(a, 2, 22) && ready(a, 3, 23); }, 10),
              "size: with room again, and asked for again, they are fetched again (16 MB is the size a folder may have)");
        // The number of pictures held has its limit too: four icons and a profile picture are five.
        t.pictureCacheFiles = 4;
        SetTuning(t);
        Check(WaitFor([&] { return listed(a, 0, 20) && !Exists(PicPath(ic.hash(20))); }, 10) && ready(a, 1, 21) && ready(a, 2, 22) && ready(a, 3, 23) &&
                  FileIs(PicPath(hReal2), real2),
              "size: over the number of pictures, the least wanted icon goes; the profile picture stays");
        t.pictureCacheFiles = Tuning().pictureCacheFiles;
        SetTuning(t);
        WantPictures("B", {{a, hx(20)}, {a, hx(23)}, {a, hx(22)}, {a, hx(21)}});
        Check(Tuning().pictureCacheFiles == 4096 && WaitFor([&] { return ready(a, 0, 20) && ready(a, 1, 21) && ready(a, 2, 22) && ready(a, 3, 23); }, 10),
              "size: (with room again it is fetched again; 4096 pictures is the number a folder may have)");
    }

    // ---- A removes C: A's status moves; B follows it and fetches nothing again; C is left with nothing new
    {
        std::string oldKey = aKey, oldPlace = aPlace;
        mark = LogSize();
        Remove("A", c);
        TestOwnPlace("A", aKey, aPlace);
        bool lost = false;
        Check(aPlace != oldPlace && WaitFor([&] {
                  lost = lost || !ready(a, 0, 20) || !ready(a, 3, 23);
                  std::string k, p;
                  return TestPeek("B", a, k, p) && p == aPlace && StatusAt(aKey, aPlace, st) && st.icons.size() == 4 && FindFriend("B", a, fa) && fa.st.time >= st.time &&
                         FetchIcon(aKey, aPlace, ic.hash(23), ic.pic[23].size(), got);
              }, 15) && !lost && LogCount(kIconFetchLine, "", mark) == 0 && ready(a, 1, 21),
              "friend removed elsewhere: B follows A's status to its new place with its icons held all along and nothing fetched again");
        Check(WaitFor([&] { return !IsFriend("C", a); }, 10) && !FetchIcon(oldKey, aPlace, ic.hash(20), ic.pic[20].size(), got) && IconPiecesAt(oldKey, aPlace, ic.hash(20)) == 0,
              "friend removed elsewhere: the one removed has no key that opens, or finds, the pieces at the new place");
    }
    Shutdown();
    return failed;
}

// The next start: friends' icons are there from their files, with nothing read from the network.
int IconGet2() {
    using namespace friends;
    const TestIcons ic;
    const std::string real2 = Pic(kPicReal2), xReal2 = frc::Hex(PictureHash(real2));
    // (Left in the folder: an icon no friend's status lists.)
    WriteFile(PicPath(ic.hash(40)), ic.pic[40]);
    UseMemoryNetwork();
    SetTuning(FastTuning());
    KeepLog();
    Init(".", false);
    const std::string a = OwnCode("A");
    Friend fa;
    std::string got;
    Check(WaitFor([&] { return FindFriend("B", a, fa) && fa.pic == xReal2 && fa.icons.size() == 4 && fa.icons[0].ready && fa.icons[3].ready; }, 5) &&
              fa.icons[0].pic == frc::Hex(ic.hash(20)) && PictureOf(fa.icons[0].pic, got) && got == ic.pic[20] && PictureOf(fa.icons[3].pic, got) && got == ic.pic[23] &&
              PictureOf(xReal2, got) && got == real2,
          "icons, next start: a friend's icons and profile picture are there from their files");
    Check(WaitFor([&] { return !Exists(PicPath(ic.hash(40))); }, 5) && !PictureOf(frc::Hex(ic.hash(40)), got), "icons, next start: an icon in the folder that no friend's status lists is deleted");
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    Check(LogCount(kIconFetchLine, "") == 0 && LogCount(kFetchLine, "") == 0 && FileIs(PicPath(ic.hash(21)), ic.pic[21]), "icons, next start: with nothing read from the network");
    Shutdown();
    return failed;
}

// Runs this program again with one argument; what it prints goes where ours does.
int RunSelf(const std::string& self, const char* arg) {
    fflush(stdout);
#ifdef _WIN32
    // (The command processor takes off the outermost pair of quotes.)
    const std::string cmd = "\"\"" + self + "\" " + arg + "\"";
#else
    const std::string cmd = "\"" + self + "\" " + arg;
#endif
    return system(cmd.c_str());
}

void Stored(const std::string& self) {
    remove("friends.dat");
    CleanPics({"friendpics/notes.txt"});
    Check(RunSelf(self, "--pic-offline") == 0, "offline: a made-up friend with a made-up picture (run --pic-offline)");
    Check(RunSelf(self, "--dat-old") == 0, "friends.dat: a file of before the terms and the switch were kept (run --dat-old)");
    Check(RunSelf(self, "--dat-new") == 0, "friends.dat: the file that run wrote, at the next start (run --dat-new)");
    Check(RunSelf(self, "--dat-odd") == 0, "friends.dat: a file with values that are not the module's (run --dat-odd)");
    remove("friends.dat");
    Check(RunSelf(self, "--dat-pic1") == 0, "friends.dat: two friends, one shows a picture (run --dat-pic1)");
    Check(RunSelf(self, "--dat-pic2") == 0, "friends.dat: the next start on that file (run --dat-pic2)");
    Check(RunSelf(self, "--dat-pic3") == 0, "friends.dat: errands and picture keys that are not the module's (run --dat-pic3)");
    remove("friends.dat");
    CleanPics({"friendpics/notes.txt", PicPath(friends::PictureHash("not this")), PicPath(friends::PictureHash("too long")),
               PicPath(friends::PictureHash("half")) + ".tmp"});
    Check(RunSelf(self, "--icon-send1") == 0, "icons: the sender, two friends and more (run --icon-send1)");
    Check(RunSelf(self, "--icon-send2") == 0, "icons: the next start on that file (run --icon-send2)");
    Check(RunSelf(self, "--icon-send3") == 0, "icons: a start with nothing handed over (run --icon-send3)");
    remove("friends.dat");
    Check(RunSelf(self, "--icon-dat") == 0, "icons: a file with icon keys and errands that are not the module's (run --icon-dat)");
    remove("friends.dat");
    Check(RunSelf(self, "--icon-dat2") == 0, "icons: a file where nobody shares and empty pieces wait (run --icon-dat2)");
    remove("friends.dat");
    Check(RunSelf(self, "--icon-wait") == 0, "icons: a message, a status and the exit while pieces are written (run --icon-wait)");
    remove("friends.dat");
    CleanIconPics();
    Check(RunSelf(self, "--icon-get1") == 0, "icons: the receiver (run --icon-get1)");
    Check(RunSelf(self, "--icon-get2") == 0, "icons: the next start on what that run left (run --icon-get2)");
    CleanIconPics();
    remove("friends.dat");
    remove("friends.dat.tmp");
    CleanPics({"friendpics/notes.txt", PicPath(friends::PictureHash("not this")), PicPath(friends::PictureHash("too long")),
               PicPath(friends::PictureHash("half")) + ".tmp"});
}
} // namespace

int main(int argc, char** argv) {
    if (argc >= 2) {
        const std::string arg = argv[1];
        const int bad = arg == "--dat-old"    ? DatOld()
                        : arg == "--dat-new"  ? DatNew()
                        : arg == "--dat-odd"  ? DatOdd()
                        : arg == "--dat-pic1" ? DatPic1()
                        : arg == "--dat-pic2" ? DatPic2()
                        : arg == "--dat-pic3" ? DatPic3()
                        : arg == "--pic-offline" ? PicOffline()
                        : arg == "--icon-send1" ? IconSend1()
                        : arg == "--icon-send2" ? IconSend2()
                        : arg == "--icon-send3" ? IconSend3()
                        : arg == "--icon-dat" ? IconDat()
                        : arg == "--icon-dat2" ? IconDat2()
                        : arg == "--icon-wait" ? IconWait()
                        : arg == "--icon-get1" ? IconGet1()
                        : arg == "--icon-get2" ? IconGet2()
                                              : -1;
        if (bad < 0) printf("usage: friends_test   (no arguments)\n");
        return bad ? 1 : 0;
    }
    Random();
    Hashes();
    Cipher();
    Signatures();
    KeyAgreement();
    Bep44();
    Bencode();
    Formats();
    Pictures();
    Icons();
    Stored(argv[0]);
    Protocol();
    printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
