#include "iso8583_parser.hpp"

#include <utility>

namespace payment_gateway {

Iso8583Parser::Iso8583Parser(FieldTable fields)
    : fields_(std::move(fields)) {}

// Task 4
Iso8583Parser::FieldTable Iso8583Parser::nibss_fields() {
    FieldTable table{};

    // NIBSS POS Interface v1.16
    table[2]   = {FieldFormat::llvar, 19};
    table[3]   = {FieldFormat::fixed, 6};
    table[4]   = {FieldFormat::fixed, 12};
    table[7]   = {FieldFormat::fixed, 10};
    table[11]  = {FieldFormat::fixed, 6};
    table[12]  = {FieldFormat::fixed, 6};
    table[13]  = {FieldFormat::fixed, 4};
    table[14]  = {FieldFormat::fixed, 4};
    table[18]  = {FieldFormat::fixed, 4};
    table[22]  = {FieldFormat::fixed, 3};
    table[25]  = {FieldFormat::fixed, 2};
    table[32]  = {FieldFormat::llvar, 11};
    table[35]  = {FieldFormat::llvar, 37};
    table[37]  = {FieldFormat::fixed, 12};
    table[39]  = {FieldFormat::fixed, 2};
    table[41]  = {FieldFormat::fixed, 8};
    table[42]  = {FieldFormat::fixed, 15};
    table[49]  = {FieldFormat::fixed, 3};
    table[55]  = {FieldFormat::lllvar, 510};
    table[123] = {FieldFormat::lllvar, 15};

    return table;
}

// Task 1
std::string Iso8583Parser::parse_fixed(const std::string& wire,
                                       std::size_t& offset,
                                       std::size_t length) {

    if (offset > wire.size() || length > wire.size() - offset) {
        throw ParseError("Truncated fixed field");
    }

    std::string value = wire.substr(offset, length);
    offset += length;

    return value;
}

// Task 2
static std::string parse_variable(
    const std::string& wire,
    std::size_t& offset,
    std::size_t maximum,
    std::size_t prefix_size) {

    std::size_t cursor = offset;

    // Read the length prefix safely.
    std::string prefix =
        Iso8583Parser::parse_fixed(wire, cursor, prefix_size);

    // Validate and convert the decimal length.
    std::size_t length = 0;

    for (char c : prefix) {
        if (c < '0' || c > '9') {
            throw ParseError("Invalid length prefix");
        }

        length = length * 10 + (c - '0');
    }

    // Validate against the field specification.
    if (length > maximum) {
        throw ParseError("Field exceeds maximum length");
    }

    // Read the field and update the cursor.
    std::string value =
        Iso8583Parser::parse_fixed(wire, cursor, length);

    offset = cursor;

    return value;
}

std::string Iso8583Parser::parse_llvar(
    const std::string& wire,
    std::size_t& offset,
    std::size_t maximum) {

    return parse_variable(wire, offset, maximum, 2);
}

std::string Iso8583Parser::parse_lllvar(
    const std::string& wire,
    std::size_t& offset,
    std::size_t maximum) {

    return parse_variable(wire, offset, maximum, 3);
}

// Task 3
static unsigned int hex_to_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }

    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }

    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }

    throw ParseError("Invalid hexadecimal bitmap character");
}

Iso8583Parser::PresenceMap Iso8583Parser::parse_bitmaps(
    const std::string& wire, std::size_t& offset) {

    PresenceMap present{};
    std::size_t cursor = offset;

    // Read and decode one 64-bit bitmap.
    auto decode_bitmap = [&](std::size_t first_de) {
        std::string bitmap = parse_fixed(wire, cursor, 16);

        for (std::size_t i = 0; i < bitmap.size(); ++i) {
            unsigned int value = hex_to_value(bitmap[i]);

            for (std::size_t bit = 0; bit < 4; ++bit) {
                std::size_t de = first_de + i * 4 + bit;

                unsigned int mask = 1u << (3 - bit);

                present[de] = (value & mask) != 0;
            }
        }
    };

    // Primary bitmap: bits 1 to 64.
    decode_bitmap(1);

    // Bit 1 indicates a secondary bitmap.
    bool has_secondary = present[1];
    present[1] = false;

    if (has_secondary) {
        decode_bitmap(65);
    }

    offset = cursor;

    return present;
}

// Task 5
ParsedMessage Iso8583Parser::parse(
    const std::string& payload) const {

    ParsedMessage message{};
    std::size_t offset = 0;

    // Step 1: Extract and validate the MTI.
    message.mti = parse_fixed(payload, offset, 4);

    for (char c : message.mti) {
        if (c < '0' || c > '9') {
            throw ParseError("Invalid MTI");
        }
    }

    // Step 2: Decode primary and secondary bitmaps.
    message.present = parse_bitmaps(payload, offset);

    // Step 3: Parse present fields in ascending order.
    for (std::size_t de = 2; de < message.present.size(); ++de) {

        if (!message.present[de]) {
            continue;
        }

        const FieldSpec& spec = fields_[de];

        // Step 4: Select the correct field parser.
        switch (spec.format) {

            case FieldFormat::fixed:
                message.fields[de] =
                    parse_fixed(payload, offset, spec.maximum);
                break;

            case FieldFormat::llvar:
                message.fields[de] =
                    parse_llvar(payload, offset, spec.maximum);
                break;

            case FieldFormat::lllvar:
                message.fields[de] =
                    parse_lllvar(payload, offset, spec.maximum);
                break;

            case FieldFormat::unused:
            default:
                throw ParseError(
                    "Unsupported data element: " + std::to_string(de));
        }
    }

    // Step 5: Reject unexpected trailing bytes.
    if (offset != payload.size()) {
        throw ParseError("Unexpected trailing bytes");
    }

    // Step 6: Return only a complete parsed message.
    return message;
}

} // namespace payment_gateway
