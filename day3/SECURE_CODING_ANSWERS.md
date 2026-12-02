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
