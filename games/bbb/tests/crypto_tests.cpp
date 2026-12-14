#include "Crypto.hpp"
#include "Intel.hpp"
#include <cstdio>
#include <set>

using namespace bbb;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static const char* kPlain = "THE ENEMY WILL ATTACK THE NORTHERN RIDGE AT DAWN WITH TWO BATTALIONS AND SIX FIELD GUNS HOLD YOUR "
    "RESERVES BEHIND THE CANAL UNTIL THE SECOND WAVE HAS CROSSED THE WIRE AND DO NOT ANSWER THIS MESSAGE BY TELEPHONE";

int main() {
    using namespace crypto;
    // Known-answer vectors from the literature.
    CHECK(caesar_encrypt("HELLO", 3) == "KHOOR");
    CHECK(caesar_decrypt("KHOOR", 3) == "HELLO");
    CHECK(vigenere_encrypt("ATTACKATDAWN", "LEMON") == "LXFOPVEFRNHR");
    CHECK(vigenere_decrypt("LXFOPVEFRNHR", "LEMON") == "ATTACKATDAWN");
    CHECK(columnar_encrypt("WE ARE DISCOVERED FLEE AT ONCE", "ZEBRAS") == "EVLNACDTESEAROFODEECWIREE");
    CHECK(columnar_decrypt("EVLNACDTESEAROFODEECWIREE", "ZEBRAS") == "WEAREDISCOVEREDFLEEATONCE");
    CHECK(playfair_encrypt("HIDE THE GOLD IN THE TREE STUMP", "PLAYFAIR EXAMPLE") == "BMODZBXDNABEKUDMUIXMMOUVIF");
    CHECK(playfair_decrypt("BMODZBXDNABEKUDMUIXMMOUVIF", "PLAYFAIR EXAMPLE") == "HIDETHEGOLDINTHETREXESTUMP");
    CHECK(keyword_alphabet("ZEBRAS") == "ZEBRASCDFGHIJKLMNOPQTUVWXY");
    CHECK(substitution_decrypt(substitution_encrypt(kPlain, keyword_alphabet("QWERTY")), keyword_alphabet("QWERTY")) == normalize(kPlain));

    // Round trips for every cipher and a spread of keys.
    for (int s = 0; s < 26; ++s) CHECK(caesar_decrypt(caesar_encrypt(kPlain, s), s) == normalize(kPlain));
    for (const char* k : {"A", "KEY", "SHRAPNEL", "WHEATFIELD"}) {
        CHECK(vigenere_decrypt(vigenere_encrypt(kPlain, k), k) == normalize(kPlain));
        CHECK(columnar_decrypt(columnar_encrypt(kPlain, k), k) == normalize(kPlain));
    }

    // Analysis: the tally sheet finds the shift; IC separates English from a polyalphabetic cipher; key length is recovered.
    CHECK(best_caesar_shift(caesar_encrypt(kPlain, 11)) == 11);
    CHECK(index_of_coincidence(kPlain) > 0.055);
    std::string v = vigenere_encrypt(kPlain, "LANTERN");
    CHECK(index_of_coincidence(v) < index_of_coincidence(kPlain));
    CHECK(likely_key_lengths(v, 12).front() == 7);
    CHECK(find_crib(vigenere_decrypt(v, "LANTERN"), "RESERVES") >= 0 && find_crib(v, "RESERVES") == -1);
    CHECK(!kasiski_distances(vigenere_encrypt("ATTACKATDAWNATTACKATDUSK", "KEY")).empty());

    // Daily key rule.
    intel::KeySchedule sched(12345);
    for (int tier = 0; tier <= 4; ++tier)
        for (int d = 1; d <= 60; ++d) {
            intel::DailyKey k = sched.key_for_day(d, tier);
            CHECK(k.day == d && !k.key.empty() && k.indicator.size() == 3);
            CHECK(k.key == sched.key_for_day(d, tier).key);                       // deterministic
            if (tier == 0) CHECK(k.kind == intel::CipherKind::Caesar);
            intel::Intercept m = intel::make_intercept(k, 7100, kPlain);
            CHECK(intel::decrypt(k.kind, k.key, m.ciphertext) == normalize(kPlain) || k.kind == intel::CipherKind::Playfair);
        }
    std::set<std::string> distinct;
    for (int d = 1; d <= 30; ++d) distinct.insert(sched.key_for_day(d, 4).key + std::to_string(int(sched.key_for_day(d, 4).kind)));
    CHECK(distinct.size() > 15);                                                  // keys change from day to day
    CHECK(sched.key_for_day(3, 4).key != intel::KeySchedule(999).key_for_day(3, 4).key || sched.key_for_day(3, 4).indicator != intel::KeySchedule(999).key_for_day(3, 4).indicator);

    intel::DailyKey day5 = sched.key_for_day(5, 2), day6 = sched.key_for_day(6, 2);
    intel::Intercept msg5 = intel::make_intercept(day5, 6800, kPlain);
    intel::KeyLedger ledger;
    CHECK(!ledger.decipher(msg5));                                                // no key yet: cannot decipher
    ledger.add(day6, intel::KeySource::Captured);
    CHECK(!ledger.decipher(msg5));                                                // yesterday's/tomorrow's key does not help
    CHECK(!ledger.lookup_by_indicator(msg5.indicator));                           // codebook empty
    ledger.learn_codebook_entry(day5);
    const intel::DailyKey* found = ledger.lookup_by_indicator(msg5.indicator);    // codebook route
    CHECK(found && found->key == day5.key);
    ledger.add(*found, intel::KeySource::Codebook);
    CHECK(ledger.decipher(msg5) && *ledger.decipher(msg5) == normalize(kPlain));
    CHECK(intel::key_works(msg5, day5.kind, day5.key));
    CHECK(!intel::key_works(msg5, day5.kind, day6.key));
    CHECK(intel::match_fraction(msg5, normalize(kPlain)) == 1.0 && intel::match_fraction(msg5, "") == 0.0);

    std::printf(failures ? "%d failure(s)\n" : "all bbb tests passed\n", failures);
    return failures;
}
