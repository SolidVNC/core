// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The policies are in the registry. The Group Policy of a domain writes them there.
#include <algorithm>
#include <cstring>

#include "native_text.h"
#include "places.h"

namespace solidvnc::policy {
namespace {

constexpr std::string_view kComputer = "HKEY_LOCAL_MACHINE\\";
constexpr std::string_view kUser = "HKEY_CURRENT_USER\\";

/** Keeps a key of the registry open. */
class Key {
public:
    /**
     * Open a key to read it.
     * @param place  The full name of the key.
     * @throws PolicyError  The program cannot read the key.
     */
    explicit Key(const std::string& place) {
        const bool user = place.starts_with(kUser);
        const std::string path = place.substr((user ? kUser : kComputer).size());
        const LONG result = RegOpenKeyEx(user ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE, native(path).c_str(), 0,
                                         KEY_QUERY_VALUE, &key_);
        if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) key_ = nullptr;
        else check(result);
    }
    ~Key() {
        if (key_ != nullptr) RegCloseKey(key_);
    }
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;

    /** Read all values. */
    Policy read() const {
        Policy policy;
        if (key_ == nullptr) return policy;
        DWORD longestName = 0, longestValue = 0;
        check(RegQueryInfoKey(key_, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &longestName,
                              &longestValue, nullptr, nullptr));
        NativeString name(longestName + 1, TEXT('\0'));
        // The last character is always 0, also if the registry has text without an end.
        NativeString value(std::max<std::size_t>(longestValue, sizeof(DWORD)) / sizeof(TCHAR) + 2, TEXT('\0'));
        for (DWORD i = 0;; ++i) {
            DWORD nameLength = static_cast<DWORD>(name.size());
            DWORD size = static_cast<DWORD>((value.size() - 1) * sizeof(TCHAR));
            DWORD type = 0;
            std::fill(value.begin(), value.end(), TEXT('\0'));
            const LONG result = RegEnumValue(key_, i, name.data(), &nameLength, nullptr, &type,
                                             reinterpret_cast<BYTE*>(value.data()), &size);
            if (result == ERROR_NO_MORE_ITEMS) return policy;
            check(result);
            // The value without a name belongs to the key.
            if (nameLength != 0) policy.add(fromNative(name.c_str()), text(type, value));
        }
    }

private:
    /**
     * Examine the result of a function.
     * @param result  The result.
     * @throws PolicyError  The function failed.
     */
    static void check(LONG result) {
        if (result != ERROR_SUCCESS) {
            throw PolicyError("The program cannot read the registry (error " + std::to_string(result) + ").");
        }
    }

    /**
     * Change a value to text.
     * @param type   The type.
     * @param value  The data, with a zero at the end.
     * @throws PolicyError  A policy cannot have this type.
     */
    static std::string text(DWORD type, const NativeString& value) {
        if (type == REG_SZ || type == REG_EXPAND_SZ) return fromNative(value.c_str());
        if (type != REG_DWORD) throw PolicyError("A policy must have the type REG_SZ or REG_DWORD.");
        DWORD number = 0;
        std::memcpy(&number, value.data(), sizeof(number));
        return std::to_string(number);
    }

    HKEY key_ = nullptr;
};

}  // namespace

std::vector<std::string> places(Program program) {
    const std::string path = "Software\\Policies\\SolidVNC\\";
    const std::string computer = std::string(kComputer) + path;
    if (program == Program::Server) return {computer + "Server"};
    return {computer + "Client", std::string(kUser) + path + "Client"};
}

Policy readPlace(const std::string& place) { return Key(place).read(); }

}  // namespace solidvnc::policy
