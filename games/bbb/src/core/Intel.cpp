#include "Intel.hpp"
#include <algorithm>

namespace bbb::intel {

const char* cipher_name(CipherKind k) {
    switch (k) {
        case CipherKind::Caesar: return "Caesar shift";
        case CipherKind::Substitution: return "Substitution";
        case CipherKind::Vigenere: return "Keyword (Vigenere)";
        case CipherKind::Columnar: return "Columnar transposition";
        case CipherKind::Playfair: return "Playfair";
    }
    return "?";
}

std::string encrypt(CipherKind k, std::string_view key, std::string_view pt) {
    using namespace crypto;
    switch (k) {
        case CipherKind::Caesar: return caesar_encrypt(pt, key.empty() ? 0 : (key[0] - 'A'));
        case CipherKind::Substitution: return substitution_encrypt(pt, keyword_alphabet(key));
        case CipherKind::Vigenere: return vigenere_encrypt(pt, key);
        case CipherKind::Columnar: return columnar_encrypt(pt, key);
        case CipherKind::Playfair: return playfair_encrypt(pt, key);
    }
    return {};
}
std::string decrypt(CipherKind k, std::string_view key, std::string_view ct) {
    using namespace crypto;
    switch (k) {
        case CipherKind::Caesar: return caesar_decrypt(ct, key.empty() ? 0 : (key[0] - 'A'));
        case CipherKind::Substitution: return substitution_decrypt(ct, keyword_alphabet(key));
        case CipherKind::Vigenere: return vigenere_decrypt(ct, key);
        case CipherKind::Columnar: return columnar_decrypt(ct, key);
        case CipherKind::Playfair: return playfair_decrypt(ct, key);
    }
    return {};
}

static std::uint64_t mix(std::uint64_t x) {   // splitmix64
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

static const char* const kKeywords[] = {
    "ARTILLERY", "TRENCH", "SALIENT", "PICARDIE", "VERDUN", "MARNE", "FLANDERS", "RAVEN", "LANTERN", "CORPORAL", "BARRAGE",
    "SENTRY", "WIRECUTTER", "HARVEST", "EMBER", "SHRAPNEL", "BRIGADE", "LANCER", "FALCON", "GRENADIER", "MORTAR", "CANAL",
    "RIDGEWAY", "SAPPER", "COURIER", "WHEATFIELD", "IRONSIDE", "CINDER", "VANGUARD", "OUTPOST", "BAYONET", "TIMBER"};
static const int kNumKeywords = int(sizeof(kKeywords) / sizeof(kKeywords[0]));

DailyKey KeySchedule::key_for_day(int day, int tier) const {
    std::uint64_t h = mix(seed_ ^ mix(std::uint64_t(day) * 0x100000001B3ull));
    static const CipherKind byTier[] = {CipherKind::Caesar, CipherKind::Substitution, CipherKind::Vigenere, CipherKind::Columnar, CipherKind::Playfair};
    int t = std::clamp(tier, 0, 4);
    DailyKey k;
    k.day = day;
    k.kind = byTier[mix(h) % std::uint64_t(t + 1)];   // any cipher up to the unlocked tier
    if (k.kind == CipherKind::Caesar) k.key = std::string(1, char('B' + mix(h + 1) % 25));   // never shift 0
    else k.key = kKeywords[mix(h + 2) % kNumKeywords];
    std::uint64_t ih = mix(h + 3);
    for (int i = 0; i < 3; ++i) { k.indicator.push_back(char('A' + ih % 26)); ih /= 26; }
    return k;
}

Intercept make_intercept(const DailyKey& key, int frequency, std::string_view plaintext) {
    Intercept m;
    m.day = key.day;
    m.frequency = frequency;
    m.indicator = key.indicator;
    m.kind = key.kind;
    m.plaintext = crypto::normalize(plaintext);
    m.ciphertext = encrypt(key.kind, key.key, m.plaintext);
    return m;
}

void KeyLedger::add(const DailyKey& key, KeySource source) {
    for (auto& e : held_) if (e.key.day == key.day) { e = {key, source}; return; }
    held_.push_back({key, source});
}
bool KeyLedger::has(int day) const { return get(day) != nullptr; }
const LedgerEntry* KeyLedger::get(int day) const {
    for (auto& e : held_) if (e.key.day == day) return &e;
    return nullptr;
}
void KeyLedger::learn_codebook_entry(const DailyKey& key) {
    for (auto& k : codebook_) if (k.indicator == key.indicator) return;
    codebook_.push_back(key);
}
const DailyKey* KeyLedger::lookup_by_indicator(std::string_view ind) const {
    for (auto& k : codebook_) if (k.indicator == ind) return &k;
    return nullptr;
}
std::optional<std::string> KeyLedger::decipher(const Intercept& msg) const {
    const LedgerEntry* e = get(msg.day);
    if (!e) return std::nullopt;                       // no key for that day: nothing to try
    return decrypt(e->key.kind, e->key.key, msg.ciphertext);
}

bool key_works(const Intercept& msg, CipherKind kind, std::string_view key) {
    return decrypt(kind, key, msg.ciphertext) == msg.plaintext;
}
double match_fraction(const Intercept& msg, std::string_view candidate) {
    std::string c = crypto::normalize(candidate);
    if (msg.plaintext.empty()) return 0;
    size_t same = 0;
    for (size_t i = 0; i < std::min(c.size(), msg.plaintext.size()); ++i) same += c[i] == msg.plaintext[i];
    return double(same) / double(msg.plaintext.size());
}

} // namespace bbb::intel
