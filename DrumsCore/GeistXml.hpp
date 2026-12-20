#pragma once

// A deliberately small XML reader for FXpansion Geist files: elements with
// attributes, nesting, self-closing tags, comments, an XML declaration and
// the five predefined entities. No text content is kept (Geist writes
// none), no namespaces, no DTD. Hermetic on purpose: the importer must
// build on every platform with no XML library.

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Swift C++ interop (the AU appex imports the document engine, which
// includes this): the importer would otherwise emit thunks for these
// std::function-taking signatures and fail to link. C++-only.
#if defined(__clang__) && __has_attribute(availability)
#pragma clang attribute push (__attribute__((availability(swift, unavailable, message = "C++ only"))), apply_to = any(function, record))
#define OXO_SWIFT_CPP_ONLY_BEGIN 1
#endif

namespace oxo {
namespace geist {

struct XmlNode {
    std::string tag;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<XmlNode> children;

    const std::string *Attribute(const std::string &name) const {
        for (const auto &attribute : attributes) {
            if (attribute.first == name) return &attribute.second;
        }
        return nullptr;
    }

    std::string AttributeOr(const std::string &name, const std::string &fallback) const {
        const std::string *value = Attribute(name);
        return value != nullptr ? *value : fallback;
    }

    // First child with this tag (and, optionally, this `name` attribute).
    const XmlNode *Child(const std::string &tag, const std::string &name = "") const {
        for (const XmlNode &child : children) {
            if (child.tag != tag) continue;
            if (!name.empty() && child.AttributeOr("name", "") != name) continue;
            return &child;
        }
        return nullptr;
    }

    std::vector<const XmlNode *> Children(const std::string &tag) const {
        std::vector<const XmlNode *> result;
        for (const XmlNode &child : children) {
            if (child.tag == tag) result.push_back(&child);
        }
        return result;
    }
};

namespace detail {

inline std::string DecodeEntities(const std::string &raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '&') { out.push_back(raw[i]); continue; }
        const std::size_t end = raw.find(';', i);
        if (end == std::string::npos) { out.push_back(raw[i]); continue; }
        const std::string entity = raw.substr(i + 1, end - i - 1);
        if (entity == "amp") out.push_back('&');
        else if (entity == "lt") out.push_back('<');
        else if (entity == "gt") out.push_back('>');
        else if (entity == "quot") out.push_back('"');
        else if (entity == "apos") out.push_back('\'');
        else if (!entity.empty() && entity[0] == '#') {
            const int code = entity.size() > 1 && (entity[1] == 'x' || entity[1] == 'X')
                ? std::stoi(entity.substr(2), nullptr, 16) : std::stoi(entity.substr(1));
            if (code < 0x80) out.push_back((char)code);
            else if (code < 0x800) { out.push_back((char)(0xC0 | (code >> 6))); out.push_back((char)(0x80 | (code & 0x3F))); }
            else { out.push_back((char)(0xE0 | (code >> 12))); out.push_back((char)(0x80 | ((code >> 6) & 0x3F))); out.push_back((char)(0x80 | (code & 0x3F))); }
        } else {
            out.append(raw, i, end - i + 1);
        }
        i = end;
    }
    return out;
}

class Parser {
public:
    explicit Parser(const std::string &text) : text_(text) {}

    std::optional<XmlNode> ParseDocument() {
        SkipMisc();
        XmlNode root;
        if (!ParseElement(root)) return std::nullopt;
        return root;
    }

private:
    static bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    static bool IsNameChar(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '_' || c == '-' || c == '.' || c == ':';
    }

    void SkipSpace() { while (pos_ < text_.size() && IsSpace(text_[pos_])) ++pos_; }

    bool StartsWith(const char *s) const { return text_.compare(pos_, std::string(s).size(), s) == 0; }

    void SkipUntil(const char *s) {
        const std::size_t at = text_.find(s, pos_);
        pos_ = at == std::string::npos ? text_.size() : at + std::string(s).size();
    }

    // Whitespace, the declaration, comments, processing instructions, text.
    void SkipMisc() {
        for (;;) {
            SkipSpace();
            if (StartsWith("<?")) { SkipUntil("?>"); continue; }
            if (StartsWith("<!--")) { SkipUntil("-->"); continue; }
            if (StartsWith("<!")) { SkipUntil(">"); continue; }
            if (pos_ < text_.size() && text_[pos_] != '<') { // text content: ignored
                while (pos_ < text_.size() && text_[pos_] != '<') ++pos_;
                continue;
            }
            return;
        }
    }

    bool ParseName(std::string &out) {
        const std::size_t start = pos_;
        while (pos_ < text_.size() && IsNameChar(text_[pos_])) ++pos_;
        if (pos_ == start) return false;
        out = text_.substr(start, pos_ - start);
        return true;
    }

    bool ParseElement(XmlNode &node) {
        if (pos_ >= text_.size() || text_[pos_] != '<') return false;
        ++pos_;
        if (!ParseName(node.tag)) return false;
        for (;;) {
            SkipSpace();
            if (pos_ >= text_.size()) return false;
            if (StartsWith("/>")) { pos_ += 2; return true; }
            if (text_[pos_] == '>') { ++pos_; break; }
            std::string name;
            if (!ParseName(name)) return false;
            SkipSpace();
            if (pos_ >= text_.size() || text_[pos_] != '=') return false;
            ++pos_;
            SkipSpace();
            if (pos_ >= text_.size() || (text_[pos_] != '"' && text_[pos_] != '\'')) return false;
            const char quote = text_[pos_++];
            const std::size_t end = text_.find(quote, pos_);
            if (end == std::string::npos) return false;
            node.attributes.emplace_back(name, DecodeEntities(text_.substr(pos_, end - pos_)));
            pos_ = end + 1;
        }
        // Children until the matching close tag.
        for (;;) {
            SkipMisc();
            if (pos_ >= text_.size()) return false;
            if (StartsWith("</")) {
                pos_ += 2;
                std::string closing;
                if (!ParseName(closing) || closing != node.tag) return false;
                SkipSpace();
                if (pos_ >= text_.size() || text_[pos_] != '>') return false;
                ++pos_;
                return true;
            }
            XmlNode child;
            if (!ParseElement(child)) return false;
            node.children.push_back(std::move(child));
        }
    }

    const std::string &text_;
    std::size_t pos_ = 0;
};

} // namespace detail

inline std::optional<XmlNode> ParseXml(const std::string &text) {
    detail::Parser parser(text);
    return parser.ParseDocument();
}

} // namespace geist
} // namespace oxo

#if defined(OXO_SWIFT_CPP_ONLY_BEGIN)
#pragma clang attribute pop
#undef OXO_SWIFT_CPP_ONLY_BEGIN
#endif
