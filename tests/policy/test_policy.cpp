// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "places.h"
#include "solidvnc/base/files.h"
#include "solidvnc/policy/policy.h"
#include "solidvnc/policy/template.h"

#ifdef _WIN32
#include <windows.h>
#endif

using namespace solidvnc;
using policy::Policy;
using policy::PolicyError;
using policy::Program;

TEST_CASE("The text of a policy has one setting on each line") {
    const Policy policy = Policy::parse("# The access\r\nencryption = require-256\r\n\r\n Port=5901 \naddresses = -a=b");
    CHECK(policy.values() ==
          Policy::Values{{"addresses", "-a=b"}, {"encryption", "require-256"}, {"port", "5901"}});
    CHECK(*policy.find("port") == "5901");
    CHECK(policy.find("record") == nullptr);
    CHECK(Policy::parse("").values().empty());
    CHECK(*Policy::parse("gateway =").find("gateway") == "");
}

TEST_CASE("A policy that is not correct gives an error") {
    for (const char* const text : {"port", "= 1", "a b = 1", "port = 1\nPORT = 2"}) {
        CAPTURE(text);
        CHECK_THROWS_AS(Policy::parse(text), PolicyError);
    }
    CHECK_THROWS_WITH(Policy::parse("# One\nport"), "Line 2: The character \"=\" is missing.");
    Policy policy;
    CHECK_THROWS_AS(policy.add("permissions", "alice:admin\nbob:admin"), PolicyError);
}

TEST_CASE("The policy of the computer is stronger") {
    Policy computer = Policy::parse("encryption = require");
    computer.addMissing(Policy::parse("encryption = optional\nrecord = on"));
    CHECK(computer.values() == Policy::Values{{"encryption", "require"}, {"record", "on"}});
}

TEST_CASE("The places of the system are readable") {
    CHECK(policy::places(Program::Client).size() >= policy::places(Program::Server).size());
    CHECK_NOTHROW(policy::systemPolicy(Program::Server));
    CHECK_NOTHROW(policy::systemPolicy(Program::Client));
}

#ifdef _WIN32
TEST_CASE("The policies come from the registry") {
    const char path[] = "Software\\SolidVNC policy test";
    const std::string place = std::string("HKEY_CURRENT_USER\\") + path;
    RegDeleteKeyA(HKEY_CURRENT_USER, path);
    CHECK(policy::readPlace(place).values().empty());
    HKEY key = nullptr;
    REQUIRE(RegCreateKeyExA(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, nullptr) ==
            ERROR_SUCCESS);
    const auto set = [&](const char* name, DWORD type, const void* data, std::size_t size) {
        RegSetValueExA(key, name, 0, type, static_cast<const BYTE*>(data), static_cast<DWORD>(size));
    };
    const DWORD port = 5901;
    set("Port", REG_DWORD, &port, sizeof(port));
    set("encryption", REG_SZ, "require-256", 12);
    set("addresses", REG_SZ, "-*", 2);  // The zero at the end is missing.
    set("gateway", REG_SZ, "", 1);
    CHECK(policy::readPlace(place).values() == Policy::Values{{"addresses", "-*"},
                                                              {"encryption", "require-256"},
                                                              {"gateway", ""},
                                                              {"port", "5901"}});
    set("record", REG_BINARY, "\1", 1);
    CHECK_THROWS_AS(policy::readPlace(place), PolicyError);
    RegCloseKey(key);
    RegDeleteKeyA(HKEY_CURRENT_USER, path);
}
#else
TEST_CASE("The policies come from a file") {
    const std::string path = joinPath(settingsDirectory(), "policy-test");
    removeFile(path);
    CHECK(policy::readPlace(path).values().empty());
    if (policy::places(Program::Server).empty()) return;  // This system has no policies.
    // The system cannot tell if this file is there, thus the program must not continue.
    CHECK_THROWS_AS(policy::readPlace(joinPath(settingsDirectory(), std::string(5000, 'a'))), PolicyError);
#ifdef __APPLE__
    writeFile(path, R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>record</key><true/><key>port</key><integer>5901</integer>
<key>PayloadUUID</key><string>1</string><key>encryption</key><string>require-256</string></dict></plist>)");
#else
    writeFile(path, "record = on\nport = 5901\nencryption = require-256\n");
#endif
    CHECK(policy::readPlace(path).values() ==
          Policy::Values{{"encryption", "require-256"}, {"port", "5901"}, {"record", "on"}});
    writeFile(path, "<plist><string>no</string></plist>");
    CHECK_THROWS_AS(policy::readPlace(path), PolicyError);
    removeFile(path);
}
#endif

TEST_CASE("The template has all settings") {
    using policy::ValueType;
    const policy::Setting settings[] = {
        {"blank-screen", "Make the screen <black>.", ValueType::Switch},
        {"port", "The port.", ValueType::Number, 1, 65535},
        {"addresses", "For example \"+10.0.0.0/8 & more\".", ValueType::Text},
        {"approval", "Ask the user.", ValueType::Choice, 0, 0, {"never", "when-logged-on"}},
    };
    const auto [admx, adml] = policy::makeTemplate(Program::Server, settings);
    const auto has = [](const std::string& text, std::string_view part) { return text.find(part) != text.npos; };
    CHECK(has(admx, "key=\"Software\\Policies\\SolidVNC\\Server\""));
    CHECK(has(admx, "valueName=\"blank-screen\""));
    CHECK(has(admx, "<decimal id=\"value\" valueName=\"port\" minValue=\"1\" maxValue=\"65535\" />"));
    CHECK(has(admx, "<item displayName=\"$(string.approval_when_logged_on)\"><value><string>when-logged-on</string>"));
    CHECK(has(adml, "<string id=\"blank_screen_help\">Make the screen &lt;black&gt;.</string>"));
    CHECK(has(adml, "&quot;+10.0.0.0/8 &amp; more&quot;"));
    CHECK(has(adml, "<textBox refId=\"value\"><label>addresses</label></textBox>"));
    // Each name in the first file has its text in the second file.
    for (std::size_t at = 0; (at = admx.find("$(", at)) != admx.npos; ++at) {
        const std::size_t point = admx.find('.', at);
        const std::string id = admx.substr(point + 1, admx.find(')', at) - point - 1);
        CAPTURE(id);
        CHECK(has(adml, admx.substr(at + 2, point - at - 2) + " id=\"" + id + "\""));
    }
    if (const std::string directory = environment("SOLIDVNC_TEMPLATE_DIR"); !directory.empty()) {
        writeFile(joinPath(directory, "test.admx"), admx);
        writeFile(joinPath(directory, "test.adml"), adml);
    }
}
