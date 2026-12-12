#include "eaw/Xml.hpp"
#include "eaw/Common.hpp"
#include <cstdint>

namespace foundry::eaw {

const std::string* XmlNode::attr(std::string_view n) const {
    for (const auto& [k, v] : attrs) if (iequals(k, n)) return &v;
    return nullptr;
}
const XmlNode* XmlNode::child(std::string_view n) const {
    for (const XmlNode* c : children) if (iequals(c->name, n)) return c;
    return nullptr;
}
std::vector<const XmlNode*> XmlNode::childrenNamed(std::string_view n) const {
    std::vector<const XmlNode*> r;
    for (const XmlNode* c : children) if (iequals(c->name, n)) r.push_back(c);
    return r;
}
std::string_view XmlNode::childText(std::string_view n, std::string_view fallback) const {
    const XmlNode* c = child(n);
    return c ? std::string_view(c->text) : fallback;
}

static void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out.push_back(char(cp));
    else if (cp < 0x800) { out.push_back(char(0xC0 | (cp >> 6))); out.push_back(char(0x80 | (cp & 0x3F))); }
    else if (cp < 0x10000) { out.push_back(char(0xE0 | (cp >> 12))); out.push_back(char(0x80 | ((cp >> 6) & 0x3F))); out.push_back(char(0x80 | (cp & 0x3F))); }
    else { out.push_back(char(0xF0 | (cp >> 18))); out.push_back(char(0x80 | ((cp >> 12) & 0x3F))); out.push_back(char(0x80 | ((cp >> 6) & 0x3F))); out.push_back(char(0x80 | (cp & 0x3F))); }
}

std::string xmlDecode(std::string_view s) {
    if (s.find('&') == std::string_view::npos) return std::string(s);
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out.push_back(s[i]); continue; }
        size_t semi = s.find(';', i);
        if (semi == std::string_view::npos || semi - i > 10) { out.push_back('&'); continue; }
        std::string_view ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out.push_back('&');
        else if (ent == "lt") out.push_back('<');
        else if (ent == "gt") out.push_back('>');
        else if (ent == "quot") out.push_back('"');
        else if (ent == "apos") out.push_back('\'');
        else if (ent.size() > 1 && ent[0] == '#') {
            uint32_t cp = 0; bool hex = ent[1] == 'x' || ent[1] == 'X', okNum = true;
            for (size_t k = hex ? 2 : 1; k < ent.size(); ++k) {
                char c = ent[k]; int d;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (hex && c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (hex && c >= 'A' && c <= 'F') d = c - 'A' + 10;
                else { okNum = false; break; }
                cp = cp * (hex ? 16 : 10) + uint32_t(d);
            }
            if (!okNum) { out.push_back('&'); continue; }
            appendUtf8(out, cp);
        } else { out.push_back('&'); continue; }
        i = semi;
    }
    return out;
}

std::string xmlTextFromBytes(const std::vector<uint8_t>& b) {
    if (b.size() >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) return std::string(b.begin() + 3, b.end());
    bool le = b.size() >= 2 && b[0] == 0xFF && b[1] == 0xFE, be = b.size() >= 2 && b[0] == 0xFE && b[1] == 0xFF;
    if (!le && !be) return std::string(b.begin(), b.end());
    std::string out;
    for (size_t i = 2; i + 1 < b.size(); i += 2) {
        uint32_t u = le ? uint32_t(b[i] | (b[i + 1] << 8)) : uint32_t((b[i] << 8) | b[i + 1]);
        if (u >= 0xD800 && u < 0xDC00 && i + 3 < b.size()) {
            uint32_t lo = le ? uint32_t(b[i + 2] | (b[i + 3] << 8)) : uint32_t((b[i + 2] << 8) | b[i + 3]);
            if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
        }
        appendUtf8(out, u);
    }
    return out;
}

static bool isNameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':' ||
           (unsigned char)c >= 0x80;
}
static bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

bool XmlDocument::parse(std::string_view s) {
    nodes_.clear(); roots_.clear(); warnings_.clear();
    std::vector<XmlNode*> stack;
    std::string pendingText;
    size_t i = 0;
    int line = 1;
    auto warn = [&](const std::string& m) { if (warnings_.size() < 200) warnings_.push_back("line " + std::to_string(line) + ": " + m); };
    auto advanceTo = [&](size_t to) {   // move i to `to`, counting newlines
        for (; i < to && i < s.size(); ++i) if (s[i] == '\n') ++line;
    };
    auto flushText = [&]() {
        if (!stack.empty()) {
            std::string_view t = trim(pendingText);
            if (!t.empty()) {
                std::string& dst = stack.back()->text;
                if (!dst.empty()) dst.push_back(' ');
                dst += xmlDecode(t);
            }
        }
        pendingText.clear();
    };

    while (i < s.size()) {
        if (s[i] != '<') {
            size_t lt = s.find('<', i);
            if (lt == std::string_view::npos) lt = s.size();
            pendingText.append(s.substr(i, lt - i));
            advanceTo(lt);
            continue;
        }
        if (s.compare(i, 4, "<!--") == 0) {
            size_t e = s.find("-->", i + 4);
            if (e == std::string_view::npos) { warn("unterminated comment"); advanceTo(s.size()); break; }
            advanceTo(e + 3);
            continue;
        }
        if (s.compare(i, 9, "<![CDATA[") == 0) {
            size_t e = s.find("]]>", i + 9);
            if (e == std::string_view::npos) e = s.size();
            if (!stack.empty()) {   // CDATA is literal: decode the pending text first so entities are not applied to it
                flushText();
                std::string& dst = stack.back()->text;
                dst.append(s.substr(i + 9, e - i - 9));
            }
            advanceTo(std::min(s.size(), e + 3));
            continue;
        }
        if (s.compare(i, 2, "<?") == 0 || s.compare(i, 2, "<!") == 0) {
            size_t e = s.find('>', i);
            advanceTo(e == std::string_view::npos ? s.size() : e + 1);
            continue;
        }
        if (i + 1 < s.size() && s[i + 1] == '/') {   // close tag
            size_t e = s.find('>', i);
            if (e == std::string_view::npos) { warn("unterminated close tag"); advanceTo(s.size()); break; }
            std::string_view name = trim(s.substr(i + 2, e - i - 2));
            flushText();
            // Find the nearest open element with this name (case-insensitive); close everything above it.
            int match = -1;
            for (int k = int(stack.size()) - 1; k >= 0; --k) if (iequals(stack[k]->name, name)) { match = k; break; }
            if (match < 0) warn("stray </" + std::string(name) + "> ignored");
            else {
                if (match != int(stack.size()) - 1) warn("</" + std::string(name) + "> closes unclosed <" + stack.back()->name + ">");
                stack.resize(size_t(match));
            }
            advanceTo(e + 1);
            continue;
        }
        // open tag
        size_t j = i + 1;
        while (j < s.size() && isNameChar(s[j])) ++j;
        if (j == i + 1) { pendingText.push_back('<'); advanceTo(i + 1); continue; }   // "<" in text
        flushText();
        nodes_.emplace_back();
        XmlNode* n = &nodes_.back();
        n->name.assign(s.substr(i + 1, j - i - 1));
        n->line = line;
        n->parent = stack.empty() ? nullptr : stack.back();
        if (n->parent) n->parent->children.push_back(n); else roots_.push_back(n);
        advanceTo(j);
        bool selfClose = false;
        // attributes
        while (i < s.size()) {
            while (i < s.size() && isSpace(s[i])) advanceTo(i + 1);
            if (i >= s.size()) break;
            if (s[i] == '>') { advanceTo(i + 1); break; }
            if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '>') { selfClose = true; advanceTo(i + 2); break; }
            size_t ns = i;
            while (i < s.size() && isNameChar(s[i])) ++i;
            if (i == ns) { warn("bad character in <" + n->name + ">"); advanceTo(i + 1); continue; }
            std::string key(s.substr(ns, i - ns));
            while (i < s.size() && isSpace(s[i])) advanceTo(i + 1);
            std::string value;
            if (i < s.size() && s[i] == '=') {
                advanceTo(i + 1);
                while (i < s.size() && isSpace(s[i])) advanceTo(i + 1);
                if (i < s.size() && (s[i] == '"' || s[i] == '\'')) {
                    char q = s[i];
                    size_t e = s.find(q, i + 1);
                    if (e == std::string_view::npos) e = s.size();
                    value = xmlDecode(s.substr(i + 1, e - i - 1));
                    advanceTo(std::min(s.size(), e + 1));
                } else {   // unquoted value
                    size_t vs = i;
                    while (i < s.size() && !isSpace(s[i]) && s[i] != '>' && !(s[i] == '/' && i + 1 < s.size() && s[i + 1] == '>')) ++i;
                    value = xmlDecode(s.substr(vs, i - vs));
                }
            }
            n->attrs.emplace_back(std::move(key), std::move(value));
        }
        if (!selfClose) stack.push_back(n);
    }
    flushText();
    if (!stack.empty()) warn("end of file with " + std::to_string(stack.size()) + " unclosed element(s), first <" + stack.front()->name + ">");
    return !roots_.empty();
}

}  // namespace foundry::eaw
