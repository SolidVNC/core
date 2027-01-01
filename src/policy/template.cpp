// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/policy/template.h"

#include <algorithm>

namespace solidvnc::policy {
namespace {

constexpr char kHeader[] =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<policyDefinition%s xmlns=\"http://schemas.microsoft.com/GroupPolicy/2006/07/PolicyDefinitions\""
    " revision=\"1.0\" schemaVersion=\"1.0\">\n";

/**
 * Make the start of a file.
 * @param suffix  The end of the name of the first element.
 */
std::string header(const char* suffix) {
    std::string text = kHeader;
    return text.replace(text.find("%s"), 2, suffix);
}

/**
 * Change the characters that have a function in XML.
 * @param text  The text.
 */
std::string escape(std::string_view text) {
    std::string out;
    for (const char letter : text) {
        switch (letter) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += letter;
        }
    }
    return out;
}

/**
 * Make a name for a template. It can have only letters, digits and "_".
 * @param setting  The setting.
 * @param choice   One of its values, or empty.
 */
std::string identifier(const Setting& setting, std::string_view choice = {}) {
    std::string name = setting.name;
    if (!choice.empty()) name.append("_").append(choice);
    std::ranges::replace(name, '-', '_');
    return name;
}

/**
 * Make the element for the value of a setting that is not a switch.
 * @param setting  The setting.
 */
std::string element(const Setting& setting) {
    const std::string names = " id=\"value\" valueName=\"" + setting.name + "\"";
    if (setting.type == ValueType::Number) {
        return "        <decimal" + names + " minValue=\"" + std::to_string(setting.minimum) + "\" maxValue=\"" +
               std::to_string(setting.maximum) + "\" />\n";
    }
    if (setting.type == ValueType::Text) return "        <text" + names + " />\n";
    std::string text = "        <enum" + names + " required=\"true\">\n";
    for (const std::string& choice : setting.choices) {
        text += "          <item displayName=\"$(string." + identifier(setting, choice) + ")\"><value><string>" +
                escape(choice) + "</string></value></item>\n";
    }
    return text + "        </enum>\n";
}

/**
 * Make the policy for a setting.
 * @param setting  The setting.
 * @param start    The attributes that all policies have.
 */
std::string policyElement(const Setting& setting, const std::string& start) {
    const std::string id = identifier(setting);
    const bool isSwitch = setting.type == ValueType::Switch;
    std::string text = "    <policy name=\"" + id + "\"" + start + " displayName=\"$(string." + id +
                       ")\" explainText=\"$(string." + id + "_help)\"";
    text += isSwitch ? " valueName=\"" + setting.name + "\"" : " presentation=\"$(presentation." + id + ")\"";
    text += ">\n      <parentCategory ref=\"Settings\" />\n      <supportedOn ref=\"All\" />\n";
    if (isSwitch) {
        text += "      <enabledValue><string>on</string></enabledValue>\n"
                "      <disabledValue><string>off</string></disabledValue>\n";
    } else {
        text += "      <elements>\n" + element(setting) + "      </elements>\n";
    }
    return text + "    </policy>\n";
}

/**
 * Make one entry of the text table.
 * @param id    The name of the entry.
 * @param text  The text.
 */
std::string stringElement(const std::string& id, std::string_view text) {
    return "      <string id=\"" + id + "\">" + escape(text) + "</string>\n";
}

/**
 * Make the field for the value of a setting that is not a switch.
 * @param setting  The setting.
 */
std::string field(const Setting& setting) {
    std::string text = "      <presentation id=\"" + identifier(setting) + "\">";
    const std::string label = escape(setting.name);
    if (setting.type == ValueType::Number) {
        text += "<decimalTextBox refId=\"value\" defaultValue=\"" + std::to_string(setting.minimum) + "\">" + label +
                "</decimalTextBox>";
    } else if (setting.type == ValueType::Text) {
        text += "<textBox refId=\"value\"><label>" + label + "</label></textBox>";
    } else {
        text += "<dropdownList refId=\"value\" noSort=\"true\">" + label + "</dropdownList>";
    }
    return text + "</presentation>\n";
}

}  // namespace

Template makeTemplate(Program program, std::span<const Setting> settings) {
    const std::string name = program == Program::Server ? "Server" : "Client";
    // The server does not read the policies of a user.
    const std::string start = std::string(" class=\"") + (program == Program::Server ? "Machine" : "Both") +
                              "\" key=\"Software\\Policies\\SolidVNC\\" + name + "\"";
    std::string policies, strings, fields;
    for (const Setting& setting : settings) {
        policies += policyElement(setting, start);
        strings += stringElement(identifier(setting), setting.name);
        strings += stringElement(identifier(setting) + "_help", setting.help);
        for (const std::string& choice : setting.choices) strings += stringElement(identifier(setting, choice), choice);
        if (setting.type != ValueType::Switch) fields += field(setting);
    }
    Template result;
    result.admx = header("s") +
                  "  <policyNamespaces>\n    <target prefix=\"solidvnc\" namespace=\"SolidVNC.Policies." + name +
                  "\" />\n  </policyNamespaces>\n"
                  "  <resources minRequiredRevision=\"1.0\" />\n"
                  "  <supportedOn>\n    <definitions>\n"
                  "      <definition name=\"All\" displayName=\"$(string.Supported)\" />\n"
                  "    </definitions>\n  </supportedOn>\n"
                  "  <categories>\n    <category name=\"Settings\" displayName=\"$(string.Category)\" />\n"
                  "  </categories>\n  <policies>\n" + policies + "  </policies>\n</policyDefinitions>\n";
    result.adml = header("Resources") + "  <displayName>SolidVNC " + name + "</displayName>\n  <description></description>\n"
                  "  <resources>\n    <stringTable>\n" +
                  stringElement("Category", "SolidVNC " + name) +
                  stringElement("Supported", "All versions of SolidVNC") + strings + "    </stringTable>\n" +
                  (fields.empty() ? "" : "    <presentationTable>\n" + fields + "    </presentationTable>\n") +
                  "  </resources>\n</policyDefinitionResources>\n";
    return result;
}

}  // namespace solidvnc::policy
