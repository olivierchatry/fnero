#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#include "test_rom.h"

TEST_CASE("the European ROM is present") { CHECK(testRomBytes().size() == 512 * 1024); }
