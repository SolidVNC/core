// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

/**
 * The settings that the administrator of an organization makes for many
 * computers. A user cannot change them. docs/policy.md has the details.
 */
namespace solidvnc::policy {

/** The programs that have policies. Each one has its own policies. */
enum class Program { Server, Client };

/**
 * The system has a policy that the program cannot use. Do not continue
 * without it, because it can limit the access to the computer.
 */
class PolicyError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

/** The names and the values of settings. */
class Policy {
public:
    using Values = std::map<std::string, std::string, std::less<>>;

    /**
     * Read text with one setting on each line, as "name = value". A line that
     * starts with # is a comment.
     * @param text  The text.
     * @throws PolicyError  A line is not correct. The message has its number.
     */
    static Policy parse(std::string_view text);

    /**
     * Add a setting.
     * @param name   The name. Large letters become small.
     * @param value  The value, as one line of text.
     * @throws PolicyError  The name or the value is not correct, or the policy
     *                      has the setting.
     */
    void add(std::string_view name, std::string_view value);

    /**
     * Add the settings of a different policy. The settings that are here do
     * not change.
     * @param weaker  The policy.
     */
    void addMissing(const Policy& weaker);

    /**
     * Find the value of a setting.
     * @param name  The name, in small letters.
     * @return The value, or null if the user can select it.
     */
    const std::string* find(std::string_view name) const;

    /** Get all of the settings. Look for names that the program does not know. */
    const Values& values() const noexcept { return values_; }

private:
    Values values_;
};

/**
 * Read the policies of this computer and of this user. The policies of the
 * computer are stronger. The server has no policies of a user.
 * @param program  The program.
 * @return The settings. They are empty if there is no policy.
 * @throws PolicyError  The system has a policy that is not correct.
 */
Policy systemPolicy(Program program);

}  // namespace solidvnc::policy
