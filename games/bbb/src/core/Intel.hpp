// Daily enemy key schedule, intercepted messages, and the player's key ledger.
// Core rule: a message can only be deciphered with the key of the day it was sent.
#pragma once
#include "Crypto.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bbb::intel {

enum class CipherKind { Caesar, Substitution, Vigenere, Columnar, Playfair };
const char* cipher_name(CipherKind k);

std::string encrypt(CipherKind k, std::string_view key, std::string_view plaintext);
std::string decrypt(CipherKind k, std::string_view key, std::string_view ciphertext);

struct DailyKey {
    int day = 0;
    CipherKind kind = CipherKind::Caesar;
    std::string key;        // Caesar: one letter ('D' = shift 3); others: a keyword
    std::string indicator;  // 3-letter group sent in the clear that points at this key in a codebook
};

// Deterministic: same (seed, day, tier) always gives the same key. `tier` (0..4) unlocks harder ciphers.
class KeySchedule {
public:
    explicit KeySchedule(std::uint64_t campaign_seed) : seed_(campaign_seed) {}
    DailyKey key_for_day(int day, int tier) const;
private:
    std::uint64_t seed_;
};

struct Intercept {
    int day = 0;            // the day it was transmitted (decides which key applies)
    int frequency = 0;      // dial position, kHz-ish; used for tuning
    std::string indicator;  // sent in the clear
    CipherKind kind{};      // known to the player only once they work it out (or a tutorial reveals it)
    std::string ciphertext;
    std::string plaintext;  // the truth; never shown to the player
};

Intercept make_intercept(const DailyKey& key, int frequency, std::string_view plaintext);

enum class KeySource { Captured, Codebook, Broken, Tutorial };

struct LedgerEntry { DailyKey key; KeySource source; };

// The keys the player currently holds.
class KeyLedger {
public:
    void add(const DailyKey& key, KeySource source);
    bool has(int day) const;
    const LedgerEntry* get(int day) const;
    // Codebook route: look a key up by the indicator group in a message. Only works for days whose key is in the book.
    void learn_codebook_entry(const DailyKey& key);
    const DailyKey* lookup_by_indicator(std::string_view indicator) const;
    // Decipher only with the right day's key; otherwise nothing (the player must first obtain that day's key).
    std::optional<std::string> decipher(const Intercept& msg) const;
private:
    std::vector<LedgerEntry> held_;
    std::vector<DailyKey> codebook_;
};

// The player proposes a key for a message; true only if it really decrypts it (compared against the truth).
bool key_works(const Intercept& msg, CipherKind kind, std::string_view key);
// 0..1: fraction of letters of the player's candidate plaintext that match the truth, for the scratch-pad checker.
double match_fraction(const Intercept& msg, std::string_view candidate);

} // namespace bbb::intel
