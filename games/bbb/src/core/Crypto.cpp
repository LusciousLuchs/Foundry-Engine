#include "Crypto.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <numeric>

namespace bbb::crypto {

std::string normalize(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
        if (std::isalpha(c)) out.push_back(char(std::toupper(c)));
    return out;
}

static char shift_char(char c, int s) { return char('A' + ((c - 'A' + s) % 26 + 26) % 26); }

std::string caesar_encrypt(std::string_view pt, int shift) {
    std::string out = normalize(pt);
    for (char& c : out) c = shift_char(c, shift);
    return out;
}
std::string caesar_decrypt(std::string_view ct, int shift) { return caesar_encrypt(ct, -shift); }

std::string keyword_alphabet(std::string_view keyword) {
    std::string out;
    bool used[26] = {};
    for (char c : normalize(keyword))
        if (!used[c - 'A']) { used[c - 'A'] = true; out.push_back(c); }
    for (char c = 'A'; c <= 'Z'; ++c)
        if (!used[c - 'A']) out.push_back(c);
    return out;
}

std::string substitution_encrypt(std::string_view pt, std::string_view alphabet) {
    std::string out = normalize(pt);
    for (char& c : out) c = alphabet[c - 'A'];
    return out;
}
std::string substitution_decrypt(std::string_view ct, std::string_view alphabet) {
    char inv[26];
    for (int i = 0; i < 26; ++i) inv[alphabet[i] - 'A'] = char('A' + i);
    std::string out = normalize(ct);
    for (char& c : out) c = inv[c - 'A'];
    return out;
}

static std::string vigenere(std::string_view in, std::string_view keyword, int sign) {
    std::string key = normalize(keyword), out = normalize(in);
    if (key.empty()) return out;
    for (size_t i = 0; i < out.size(); ++i) out[i] = shift_char(out[i], sign * (key[i % key.size()] - 'A'));
    return out;
}
std::string vigenere_encrypt(std::string_view pt, std::string_view kw) { return vigenere(pt, kw, +1); }
std::string vigenere_decrypt(std::string_view ct, std::string_view kw) { return vigenere(ct, kw, -1); }

// Column read order: indices of keyword letters sorted alphabetically, ties left to right.
static std::vector<int> column_order(const std::string& key) {
    std::vector<int> order(key.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return key[a] < key[b]; });
    return order;
}

std::string columnar_encrypt(std::string_view pt, std::string_view keyword) {
    std::string key = normalize(keyword), text = normalize(pt), out;
    if (key.empty()) return text;
    for (int col : column_order(key))
        for (size_t i = col; i < text.size(); i += key.size()) out.push_back(text[i]);
    return out;
}
std::string columnar_decrypt(std::string_view ct, std::string_view keyword) {
    std::string key = normalize(keyword), text = normalize(ct);
    if (key.empty()) return text;
    size_t n = text.size(), w = key.size(), pos = 0;
    std::string out(n, '?');
    for (int col : column_order(key)) {
        size_t len = n / w + (size_t(col) < n % w ? 1 : 0);
        for (size_t r = 0; r < len; ++r) out[r * w + col] = text[pos++];
    }
    return out;
}

// ---- Playfair ----
struct Square { char g[5][5]; int row[26], col[26]; };
static Square make_square(std::string_view keyword) {
    std::string k = normalize(keyword);
    for (char& c : k) if (c == 'J') c = 'I';
    std::string seq;
    bool used[26] = {};
    auto add = [&](char c) { if (!used[c - 'A']) { used[c - 'A'] = true; seq.push_back(c); } };
    for (char c : k) add(c);
    for (char c = 'A'; c <= 'Z'; ++c) if (c != 'J') add(c);
    Square s{};
    for (int i = 0; i < 25; ++i) { s.g[i / 5][i % 5] = seq[i]; s.row[seq[i] - 'A'] = i / 5; s.col[seq[i] - 'A'] = i % 5; }
    s.row['J' - 'A'] = s.row['I' - 'A']; s.col['J' - 'A'] = s.col['I' - 'A'];
    return s;
}
std::string playfair_encrypt(std::string_view pt, std::string_view keyword) {
    Square s = make_square(keyword);
    std::string t = normalize(pt), in;
    for (char c : t) in.push_back(c == 'J' ? 'I' : c);
    std::string out;
    for (size_t i = 0; i < in.size();) {
        char a = in[i], b = (i + 1 < in.size() && in[i + 1] != a) ? in[i + 1] : 'X';
        i += (i + 1 < in.size() && in[i + 1] != a) ? 2 : 1;
        int ra = s.row[a - 'A'], ca = s.col[a - 'A'], rb = s.row[b - 'A'], cb = s.col[b - 'A'];
        if (ra == rb) { out.push_back(s.g[ra][(ca + 1) % 5]); out.push_back(s.g[rb][(cb + 1) % 5]); }
        else if (ca == cb) { out.push_back(s.g[(ra + 1) % 5][ca]); out.push_back(s.g[(rb + 1) % 5][cb]); }
        else { out.push_back(s.g[ra][cb]); out.push_back(s.g[rb][ca]); }
    }
    return out;
}
std::string playfair_decrypt(std::string_view ct, std::string_view keyword) {
    Square s = make_square(keyword);
    std::string in = normalize(ct), out;
    for (size_t i = 0; i + 1 < in.size(); i += 2) {
        char a = in[i], b = in[i + 1];
        int ra = s.row[a - 'A'], ca = s.col[a - 'A'], rb = s.row[b - 'A'], cb = s.col[b - 'A'];
        if (ra == rb) { out.push_back(s.g[ra][(ca + 4) % 5]); out.push_back(s.g[rb][(cb + 4) % 5]); }
        else if (ca == cb) { out.push_back(s.g[(ra + 4) % 5][ca]); out.push_back(s.g[(rb + 4) % 5][cb]); }
        else { out.push_back(s.g[ra][cb]); out.push_back(s.g[rb][ca]); }
    }
    return out;
}

// ---- analysis ----
std::array<int, 26> letter_counts(std::string_view text) {
    std::array<int, 26> n{};
    for (char c : normalize(text)) ++n[c - 'A'];
    return n;
}
double index_of_coincidence(std::string_view text) {
    auto n = letter_counts(text);
    double total = std::accumulate(n.begin(), n.end(), 0.0), sum = 0;
    if (total < 2) return 0;
    for (int c : n) sum += double(c) * (c - 1);
    return sum / (total * (total - 1));
}
double period_ic(std::string_view text, int period) {
    std::string t = normalize(text);
    if (period < 1 || t.empty()) return 0;
    double acc = 0; int used = 0;
    for (int p = 0; p < period; ++p) {
        std::string col;
        for (size_t i = p; i < t.size(); i += period) col.push_back(t[i]);
        if (col.size() >= 2) { acc += index_of_coincidence(col); ++used; }
    }
    return used ? acc / used : 0;
}
std::vector<int> likely_key_lengths(std::string_view text, int max_period) {
    std::vector<std::pair<double, int>> scored;
    for (int p = 1; p <= max_period; ++p) scored.push_back({period_ic(text, p), p});
    // Multiples of the true length score as well as the true length; prefer the shortest among near-equal scores.
    std::stable_sort(scored.begin(), scored.end(), [](auto& a, auto& b) { return a.first > b.first + 0.004 || (std::abs(a.first - b.first) <= 0.004 && a.second < b.second); });
    std::vector<int> out;
    for (auto& s : scored) out.push_back(s.second);
    return out;
}
std::vector<int> kasiski_distances(std::string_view text, int len) {
    std::string t = normalize(text);
    std::map<std::string, int> last;
    std::vector<int> out;
    for (int i = 0; i + len <= int(t.size()); ++i) {
        std::string g = t.substr(i, len);
        auto it = last.find(g);
        if (it != last.end()) out.push_back(i - it->second);
        last[g] = i;
    }
    return out;
}
static const double kEnglish[26] = {8.167, 1.492, 2.782, 4.253, 12.702, 2.228, 2.015, 6.094, 6.966, 0.153, 0.772, 4.025, 2.406,
                                    6.749, 7.507, 1.929, 0.095, 5.987, 6.327, 9.056, 2.758, 0.978, 2.360, 0.150, 1.974, 0.074};
double english_chi2(std::string_view text) {
    auto n = letter_counts(text);
    double total = std::accumulate(n.begin(), n.end(), 0.0), chi = 0;
    if (total == 0) return 1e9;
    for (int i = 0; i < 26; ++i) { double e = total * kEnglish[i] / 100.0; chi += (n[i] - e) * (n[i] - e) / e; }
    return chi;
}
int best_caesar_shift(std::string_view ct) {
    int best = 0; double bestScore = 1e18;
    for (int s = 0; s < 26; ++s) {
        double c = english_chi2(caesar_decrypt(ct, s));
        if (c < bestScore) { bestScore = c; best = s; }
    }
    return best;
}
int find_crib(std::string_view text, std::string_view crib) {
    auto pos = normalize(text).find(normalize(crib));
    return pos == std::string::npos ? -1 : int(pos);
}

} // namespace bbb::crypto
