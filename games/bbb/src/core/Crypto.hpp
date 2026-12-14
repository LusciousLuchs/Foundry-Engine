// Boots, Beans, and Bullets: real classical ciphers and the analysis tools a player uses to break them.
// Pure C++20, no engine or rendering dependency. Alphabet is A-Z; Playfair folds J into I.
#pragma once
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace bbb::crypto {

// Uppercase, keep letters only ("Hello, World" -> "HELLOWORLD").
std::string normalize(std::string_view text);

// ---- ciphers (all take/return A-Z strings; inputs are normalized first) ----
std::string caesar_encrypt(std::string_view pt, int shift);
std::string caesar_decrypt(std::string_view ct, int shift);

// Keyed substitution alphabet: keyword letters first (deduplicated), then the rest in order.
std::string keyword_alphabet(std::string_view keyword);
// `alphabet` is a 26-letter permutation: plaintext 'A'+i is replaced by alphabet[i].
std::string substitution_encrypt(std::string_view pt, std::string_view alphabet);
std::string substitution_decrypt(std::string_view ct, std::string_view alphabet);

std::string vigenere_encrypt(std::string_view pt, std::string_view keyword);
std::string vigenere_decrypt(std::string_view ct, std::string_view keyword);

// Simple columnar transposition, no padding (the historical form). Columns are read in alphabetical order of the keyword.
std::string columnar_encrypt(std::string_view pt, std::string_view keyword);
std::string columnar_decrypt(std::string_view ct, std::string_view keyword);

// Playfair, 5x5 square from keyword (J=I). Repeated letters in a pair get an X between; odd length pads with X.
std::string playfair_encrypt(std::string_view pt, std::string_view keyword);
std::string playfair_decrypt(std::string_view ct, std::string_view keyword);

// ---- analysis (what the tally sheet and cipher desk do for the player) ----
std::array<int, 26> letter_counts(std::string_view text);
double index_of_coincidence(std::string_view text);                  // English ~0.066, random ~0.038
// Average IC of the columns when the text is split into `period` interleaved streams.
double period_ic(std::string_view text, int period);
// Candidate Vigenere key lengths, best first (by period_ic), from 1..max_period.
std::vector<int> likely_key_lengths(std::string_view text, int max_period = 12);
// Distances between repeats of `ngram_len`-letter sequences (Kasiski examination).
std::vector<int> kasiski_distances(std::string_view text, int ngram_len = 3);
// Lower is more English-like (chi-squared of letter frequencies).
double english_chi2(std::string_view text);
// Best Caesar shift by chi-squared; the player normally does this by eye with the tally sheet.
int best_caesar_shift(std::string_view ct);
// True if `text` contains `crib` (a guessed word) at some offset, returning the offset or -1.
int find_crib(std::string_view text, std::string_view crib);

} // namespace bbb::crypto
