// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "json.h"

#include <algorithm>
#include <cstdint>
#include <locale>
#include <sstream>

#include "solidvnc/base/error.h"

namespace solidvnc::sso {

/** Reads a JSON text from its start to its end. */
class JsonParser {
public:
    /**
     * Keep the text.
     * @param text  The text.
     */
    explicit JsonParser(std::string_view text) : rest_(text) {}

    /** Read the full text. */
    Json readAll() {
        Json value = readValue(0);
        skipSpaces();
        if (!rest_.empty()) fail();
        return value;
    }

private:
    static constexpr int kMaxDepth = 32;

    [[noreturn]] static void fail() { throw AuthenticationError("The JSON text is not correct."); }

    /** Go to the next character that is not a space. */
    void skipSpaces() {
        const std::size_t count = rest_.find_first_not_of(" \t\r\n");
        rest_.remove_prefix(std::min(count, rest_.size()));
    }

    /**
     * Go after a text if it comes next.
     * @param text  The text.
     * @return False if there is different text.
     */
    bool accept(std::string_view text) {
        if (!rest_.starts_with(text)) return false;
        rest_.remove_prefix(text.size());
        return true;
    }

    /**
     * Go after a necessary character, and the spaces before it.
     * @param c  The character.
     */
    void expect(char c) {
        skipSpaces();
        if (!accept({&c, 1})) fail();
    }

    /**
     * Read one value.
     * @param depth  The number of lists and objects around it.
     */
    Json readValue(int depth) {
        if (depth > kMaxDepth) fail();
        skipSpaces();
        Json value;
        if (accept("{")) {
            value.type_ = Json::Type::Object;
            readItems(value, '}', depth);
        } else if (accept("[")) {
            value.type_ = Json::Type::List;
            readItems(value, ']', depth);
        } else if (rest_.starts_with('"')) {
            value.type_ = Json::Type::Text;
            value.text_ = readText();
        } else if (accept("true")) {
            value.type_ = Json::Type::Boolean;
            value.number_ = 1;
        } else if (accept("false")) {
            value.type_ = Json::Type::Boolean;
        } else if (!accept("null")) {
            value.type_ = Json::Type::Number;
            value.number_ = readNumber();
        }
        return value;
    }

    /**
     * Read the values of a list or an object.
     * @param parent  Receives the values.
     * @param end     The last character.
     * @param depth   The number of lists and objects around it.
     */
    void readItems(Json& parent, char end, int depth) {
        skipSpaces();
        if (accept({&end, 1})) return;
        do {
            if (parent.type_ == Json::Type::Object) {
                skipSpaces();
                parent.names_.push_back(readText());
                expect(':');
            }
            parent.items_.push_back(readValue(depth + 1));
            skipSpaces();
        } while (accept(","));
        expect(end);
    }

    /** Read a number. */
    double readNumber() {
        const std::size_t size = std::min(rest_.find_first_not_of("+-.0123456789eE"), rest_.size());
        // A decimal point of std::strtod() depends on the language of the
        // system. The stream always uses a point.
        std::istringstream digits{std::string(rest_.substr(0, size))};
        digits.imbue(std::locale::classic());
        double value = 0;
        if (!(digits >> value) || digits.peek() != std::istringstream::traits_type::eof()) fail();
        rest_.remove_prefix(size);
        return value;
    }

    /** Read a text with its quotation marks. */
    std::string readText() {
        if (!accept("\"")) fail();
        std::string text;
        while (!accept("\"")) {
            if (rest_.empty() || static_cast<unsigned char>(rest_[0]) < ' ') fail();
            const char c = rest_[0];
            rest_.remove_prefix(1);
            if (c == '\\') readEscape(text);
            else text += c;
        }
        return text;
    }

    /**
     * Read the characters after a backslash.
     * @param text  Receives the character.
     */
    void readEscape(std::string& text) {
        constexpr std::string_view kNames = "\"\\/bfnrt";
        constexpr std::string_view kValues = "\"\\/\b\f\n\r\t";
        if (rest_.empty()) fail();
        const char c = rest_[0];
        rest_.remove_prefix(1);
        if (const std::size_t index = kNames.find(c); index != std::string_view::npos) {
            text += kValues[index];
            return;
        }
        if (c != 'u') fail();
        std::uint32_t code = readHex();
        if (code >= 0xD800 && code < 0xDC00) {
            // Two escapes make one character.
            if (!accept("\\u")) fail();
            const std::uint32_t low = readHex();
            if (low < 0xDC00 || low > 0xDFFF) fail();
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        } else if (code >= 0xDC00 && code < 0xE000) {
            fail();
        }
        putUtf8(text, code);
    }

    /** Read a number with 4 hexadecimal digits. */
    std::uint32_t readHex() {
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            constexpr std::string_view kDigits = "0123456789abcdefABCDEF";
            const std::size_t digit = rest_.empty() ? std::string_view::npos : kDigits.find(rest_[0]);
            if (digit == std::string_view::npos) fail();
            value = value << 4 | static_cast<std::uint32_t>(digit > 15 ? digit - 6 : digit);
            rest_.remove_prefix(1);
        }
        return value;
    }

    /**
     * Add a character to a UTF-8 text.
     * @param text  The text.
     * @param code  The Unicode number.
     */
    static void putUtf8(std::string& text, std::uint32_t code) {
        const auto put = [&text](std::uint32_t byte) { text += static_cast<char>(byte); };
        if (code < 0x80) return put(code);
        if (code < 0x800) {
            put(0xC0 | code >> 6);
        } else {
            if (code < 0x10000) {
                put(0xE0 | code >> 12);
            } else {
                put(0xF0 | code >> 18);
                put(0x80 | (code >> 12 & 0x3F));
            }
            put(0x80 | (code >> 6 & 0x3F));
        }
        put(0x80 | (code & 0x3F));
    }

    std::string_view rest_;
};

Json Json::parse(std::string_view text) { return JsonParser(text).readAll(); }

const Json& Json::operator[](std::string_view name) const {
    static const Json none;
    const auto found = std::ranges::find(names_, name);
    if (found == names_.end()) return none;
    // Two programs can read such a text differently, thus nobody can trust it.
    if (std::find(found + 1, names_.end(), name) != names_.end()) {
        throw AuthenticationError("The JSON text has a name two times.");
    }
    return items_[static_cast<std::size_t>(found - names_.begin())];
}

}  // namespace solidvnc::sso
