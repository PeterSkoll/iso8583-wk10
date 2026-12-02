# Week 10, Day 3 — ISO 8583 Parser (C++17)

This repository begins with the **completed Day 2 TCP gateway**. Its networking
code is provided so that you can concentrate on the ISO 8583 message parser.

## What you receive

- `include/iso8583_parser.hpp`: the complete public class interface and its contracts.
- `src/iso8583_parser.cpp`: function bodies with numbered `TODO` markers.
- `include/{session,gateway,logger}.hpp` and corresponding `.cpp` files:
  the working Day 2 reference gateway.
- `CMakeLists.txt`: builds the gateway and the standalone parser library.
- `tests/parser_tests.cpp`: public tests for the parser.
- `Day_03_Student_Worksheet.md`: assignment and five secure-coding questions.

## Build

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The starter **compiles**, but the parser tests intentionally fail until the
`TODO` implementations are complete.

## Important boundaries

1. The parser receives an entire ISO **payload**. Do not include the two-byte
   TCP length header in `Iso8583Parser::parse()`.
2. Use the NIBSS POS Interface v1.16 specification supplied in the lab.
   Never assume that another ISO 8583 profile has identical field formats.
   The [official NIBSS specification](https://nibss-plc.com.ng/wp-content/uploads/2023/03/pos-interface-specification-ver-1-161.pdf)
   is also available online.
3. The bitmap in this exercise uses 16 ASCII hexadecimal characters per
   64-bit bitmap. Support primary and secondary bitmaps.
4. Only decode fields. No Luhn checks, authorization logic, SQL, or response
   generation is required today.
5. Do not silently accept truncated data, unknown fields or leftover bytes.
   Throw `ParseError` and do not return partial results.
6. The Day 2 gateway continues forwarding bytes unchanged. The parser is a
   separate component; do not modify transaction contents while parsing.

Keep the given class and function signatures. Automated grading calls them
directly, so replacing the interface will make otherwise working code harder
to grade.

---

# Week 10 Day 3 - Secure Coding Questions

## Question 1 - Fixed field bounds checking

The substr() function can return fewer bytes than requested
if the remaining string is too short. This could cause the
parser to accept an incomplete field and position the
cursor incorrectly.

A safe bounds check is:

    if (offset > wire.size() || 6 > wire.size() - offset) {
        throw ParseError("Truncated field");
    }

This ensures that all six bytes are available before
extraction.

## Question 2 - Integer overflow

Since std::size_t is an unsigned integer type, adding a
large length to the offset can cause integer overflow.
The result can wrap around to a smaller number and
incorrectly pass the bounds check.

A safer implementation is:

    if (offset > wire.size() || length > wire.size() - offset) {
        throw ParseError("Invalid field length");
    }

The offset is validated first to ensure that the
subtraction is safe.

## Question 3 - Buffer overflow

Copying 24 bytes into a 16-byte buffer causes a buffer
overflow because eight bytes are written outside the
allocated memory. This can corrupt neighboring variables
or control information.

Under certain conditions, corruption of control
information can allow an attacker to manipulate the
execution flow and potentially execute arbitrary code.

One coding-level defense is to validate incoming lengths
against the destination capacity before copying data.

## Question 4 - Heap buffer overflow

The declared length is untrusted because it comes from an
external message. If it exceeds the 32-byte buffer size,
memcpy() writes outside the allocated memory. It may also
read outside the source if insufficient data is available.

Before copying, validate the destination capacity,
available source bytes, and the maximum length allowed
by the specification.

Invalid lengths must be rejected.

## Question 5 - Format-string injection

When received text is passed directly as a format string,
printf() may interpret format specifiers as instructions.
This can cause unauthorized memory disclosure or memory
corruption.

Using printf("%s", received_text) is safer because the
format string is controlled by the developer and the
received text is treated as data.

Additional precautions include proper string termination,
escaping control characters, limiting logged data,
masking the PAN, and avoiding logging sensitive
authentication data.
