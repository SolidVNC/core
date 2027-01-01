// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace solidvnc::sso {

/** A value of a JSON text (RFC 8259). */
class Json {
public:
    enum class Type { Null, Boolean, Number, Text, List, Object };

    Json() = default;

    /**
     * Read a JSON text.
     * @param text  The UTF-8 text.
     * @throws AuthenticationError  The text is not correct, or it has more than 32 levels.
     */
    static Json parse(std::string_view text);

    /** Get the type. */
    Type type() const noexcept { return type_; }

    /**
     * Get a member of an object.
     * @param name  The name. If an object has it two times, the text is not correct.
     * @return The member, or a null value if there is none.
     */
    const Json& operator[](std::string_view name) const;

    /** Get the text, or an empty text for the other types. */
    const std::string& text() const noexcept { return text_; }

    /** Get the number, or 0 for the other types. */
    double number() const noexcept { return type_ == Type::Number ? number_ : 0; }

    /** Tell if the value is true. */
    bool isTrue() const noexcept { return type_ == Type::Boolean && number_ != 0; }

    /** Get the values of a list. It is empty for the other types. */
    const std::vector<Json>& items() const noexcept { return items_; }

private:
    friend class JsonParser;

    Type type_ = Type::Null;
    double number_ = 0;
    std::string text_;
    std::vector<Json> items_;         ///< The values of a list or an object.
    std::vector<std::string> names_;  ///< The names of the members of an object.
};

}  // namespace solidvnc::sso
