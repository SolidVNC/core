// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#ifndef macintosh
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#else
// The classic Mac OS has no command line. Refer to tests/classic/run.py.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <fstream>
#include <string>

/** Run the tests whose names agree with the text in the file filter.txt. */
int main() {
    doctest::Context context;
    std::string filter;
    if (std::ifstream file("filter.txt"); std::getline(file, filter)) context.addFilter("test-case", filter.c_str());
    context.setOption("no-colors", true);
    context.setOption("duration", true);
    return context.run();
}
#endif
