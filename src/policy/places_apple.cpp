// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The policies are in the property lists that macOS makes from the profiles of a
// device management service. Only the system can write these files.
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <pwd.h>
#include <unistd.h>

#include <memory>

#include "file_text.h"
#include "places.h"

namespace solidvnc::policy {
namespace {

/** Releases an object of Core Foundation. */
struct Release {
    void operator()(const void* object) const noexcept { CFRelease(object); }
};
using Owned = std::unique_ptr<const void, Release>;

/**
 * Read a property list. macOS 10.6 and later have the function, but the headers
 * of clang-retro are older, thus the program looks for its name.
 * @param data  The contents of the file.
 * @return The property list, or null if the data is not correct.
 */
CFPropertyListRef readList(CFDataRef data) {
    using Function = CFPropertyListRef(CFAllocatorRef, CFDataRef, CFOptionFlags, CFPropertyListFormat*, CFErrorRef*);
    auto* const function = reinterpret_cast<Function*>(dlsym(RTLD_DEFAULT, "CFPropertyListCreateWithData"));
    return function != nullptr ? function(nullptr, data, kCFPropertyListImmutable, nullptr, nullptr) : nullptr;
}

/**
 * Change text of the system to UTF-8.
 * @param text  The text.
 */
std::string toUtf8(CFStringRef text) {
    const CFIndex room = CFStringGetMaximumSizeForEncoding(CFStringGetLength(text), kCFStringEncodingUTF8) + 1;
    std::string out(static_cast<std::size_t>(room), '\0');
    if (!CFStringGetCString(text, out.data(), room, kCFStringEncodingUTF8)) throw PolicyError("The text is not correct.");
    out.resize(out.find('\0'));
    return out;
}

/**
 * Change a value to text.
 * @param value  The value.
 * @throws PolicyError  A policy cannot have this type.
 */
std::string toText(CFTypeRef value) {
    const CFTypeID type = CFGetTypeID(value);
    if (type == CFStringGetTypeID()) return toUtf8(static_cast<CFStringRef>(value));
    if (type == CFBooleanGetTypeID()) return CFBooleanGetValue(static_cast<CFBooleanRef>(value)) ? "on" : "off";
    long long number = 0;
    if (type == CFNumberGetTypeID() &&
        CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberLongLongType, &number)) {
        return std::to_string(number);
    }
    throw PolicyError("A policy must be a string, an integer or a boolean.");
}

}  // namespace

std::vector<std::string> places(Program program) {
    const std::string directory = "/Library/Managed Preferences/";
    if (program == Program::Server) return {directory + "com.solidvnc.server.plist"};
    const std::string name = "com.solidvnc.client.plist";
    std::vector<std::string> list{directory + name};
    const passwd* const user = getpwuid(getuid());
    if (user != nullptr) list.push_back(directory + user->pw_name + "/" + name);
    return list;
}

Policy readPlace(const std::string& place) {
    Policy policy;
    const std::optional<std::string> text = fileText(place);
    if (!text) return policy;
    const Owned data(CFDataCreate(nullptr, reinterpret_cast<const UInt8*>(text->data()),
                                  static_cast<CFIndex>(text->size())));
    const Owned list(readList(static_cast<CFDataRef>(data.get())));
    if (!list || CFGetTypeID(list.get()) != CFDictionaryGetTypeID()) throw PolicyError("This is not a property list.");
    const auto table = static_cast<CFDictionaryRef>(list.get());
    const auto count = static_cast<std::size_t>(CFDictionaryGetCount(table));
    std::vector<const void*> names(count), values(count);
    CFDictionaryGetKeysAndValues(table, names.data(), values.data());
    for (std::size_t i = 0; i < count; ++i) {
        const std::string name = toUtf8(static_cast<CFStringRef>(names[i]));
        // The profile service adds its own names, for example PayloadUUID.
        if (!name.starts_with("Payload")) policy.add(name, toText(values[i]));
    }
    return policy;
}

}  // namespace solidvnc::policy
