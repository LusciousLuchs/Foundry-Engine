#pragma once
// Small, lenient XML DOM for game data files. The game's own parser tolerates things a strict parser rejects
// (mismatched close-tag case, stray close tags, unclosed elements at end of file, bare '&', several top-level
// elements), and mods rely on that, so this parser recovers and records a warning instead of failing.
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace foundry::eaw {

struct XmlNode {
    std::string name;
    std::string text;   // character data directly inside this element, entity-decoded and trimmed
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<XmlNode*> children;
    XmlNode* parent = nullptr;
    int line = 0;

    const std::string* attr(std::string_view n) const;            // case-insensitive
    const XmlNode* child(std::string_view n) const;               // first child, case-insensitive
    std::vector<const XmlNode*> childrenNamed(std::string_view n) const;
    std::string_view childText(std::string_view n, std::string_view fallback = {}) const;
};

class XmlDocument {
public:
    bool parse(std::string_view text);                           // false only when there is no element at all
    const XmlNode* root() const { return roots_.empty() ? nullptr : roots_.front(); }
    const std::vector<XmlNode*>& roots() const { return roots_; }  // usually one
    const std::vector<std::string>& warnings() const { return warnings_; }
    size_t nodeCount() const { return nodes_.size(); }

private:
    std::deque<XmlNode> nodes_;
    std::vector<XmlNode*> roots_;
    std::vector<std::string> warnings_;
};

// Decodes XML entities (&amp; &lt; &gt; &quot; &apos; &#N; &#xN;); unknown or bare '&' is kept as-is.
std::string xmlDecode(std::string_view s);
// Converts a byte buffer to UTF-8 text: strips a UTF-8 BOM, converts UTF-16LE/BE with BOM.
std::string xmlTextFromBytes(const std::vector<uint8_t>& bytes);

}  // namespace foundry::eaw
