#include "iso8583_parser.hpp"
#include <iostream>
#include <limits>

using namespace payment_gateway;

int main() {
    Iso8583Parser parser;
    int passed = 0;
    int failed = 0;

    auto expect_error = [&](const char* name, auto test) {
        try {
            test();
            std::cout << "FAIL: " << name << "\n";
            ++failed;
        } catch (const ParseError&) {
            std::cout << "PASS: " << name << "\n";
            ++passed;
        } catch (...) {
            std::cout << "FAIL: Unexpected exception\n";
            ++failed;
        }
    };

    expect_error("Truncated FIXED field", [&] {
        std::size_t offset = 0;
        parser.parse_fixed("12345", offset, 6);
    });

    expect_error("Integer overflow protection", [&] {
        std::size_t offset = 1;
        parser.parse_fixed(
            "ABC", offset,
            std::numeric_limits<std::size_t>::max());
    });

    expect_error("Offset outside buffer", [&] {
        std::size_t offset = 100;
        parser.parse_fixed("ABC", offset, 1);
    });

    expect_error("Invalid LLVAR prefix", [&] {
        std::size_t offset = 0;
        parser.parse_llvar("A5HELLO", offset, 19);
    });

    expect_error("LLVAR exceeds maximum", [&] {
        std::size_t offset = 0;
        parser.parse_llvar("99HELLO", offset, 19);
    });

    expect_error("Truncated LLVAR value", [&] {
        std::size_t offset = 0;
        parser.parse_llvar("08HELLO", offset, 19);
    });

    expect_error("Invalid LLLVAR prefix", [&] {
        std::size_t offset = 0;
        parser.parse_lllvar("0A5HELLO", offset, 510);
    });

    expect_error("LLLVAR exceeds maximum", [&] {
        std::size_t offset = 0;
        parser.parse_lllvar("999HELLO", offset, 510);
    });

    expect_error("Invalid hexadecimal bitmap", [&] {
        std::size_t offset = 0;
        parser.parse_bitmaps(
            "G000000000000000", offset);
    });

    expect_error("Missing secondary bitmap", [&] {
        std::size_t offset = 0;
        parser.parse_bitmaps(
            "8000000000000000", offset);
    });

    expect_error("Truncated MTI", [&] {
        parser.parse("010");
    });

    expect_error("Invalid MTI", [&] {
        parser.parse("ABCD0000000000000000");
    });

    expect_error("Unsupported Data Element", [&] {
        parser.parse("01000800000000000000");
    });

    expect_error("Trailing bytes", [&] {
        parser.parse("01000000000000000000EXTRA");
    });

    std::cout << "\nSecurity tests passed: "
              << passed << "/14\n";

    std::cout << "Security tests failed: "
              << failed << "\n";

    return failed == 0 ? 0 : 1;
}
