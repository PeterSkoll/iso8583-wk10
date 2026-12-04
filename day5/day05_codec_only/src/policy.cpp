#include "policy.hpp"
#include <algorithm>
#include <cstdint>

namespace payment_gateway {

namespace {

bool digits_only(const std::string& value) {
    return !value.empty() &&
        std::all_of(
            value.begin(),
            value.end(),
            [](char c) {
                return c >= '0' && c <= '9';
            }
        );
}

}

bool luhn_valid(const std::string& pan) {
    if (pan.empty() || !digits_only(pan)) {
        return false;
    }

    int sum = 0;
    bool double_it = false;

    for (std::size_t i = pan.size(); i-- > 0;) {
        int digit = pan[i] - '0';

        if (double_it) {
            digit *= 2;

            if (digit > 9) {
                digit -= 9;
            }
        }

        sum += digit;
        double_it = !double_it;
    }

    return sum % 10 == 0;
}

Decision evaluate_policy(
    const ParsedMessage& request,
    Database* database
) {
    // Only authorization and financial requests
    // are subject to local policy checks.
    if (request.mti != "0100" &&
        request.mti != "0200") {
        return {
            PolicyOutcome::Allow,
            "policy_not_applicable",
            ""
        };
    }

    // Required policy fields.
    if (!request.present[2] ||
        !request.present[4] ||
        !request.present[42]) {
        return {
            PolicyOutcome::Reject,
            "missing_required_field",
            "30"
        };
    }

    // Rule 1: Amount limit.
    const auto& amount = request.fields[4];

    if (amount.size() != 12 ||
        !digits_only(amount)) {
        return {
            PolicyOutcome::Reject,
            "invalid_amount_format",
            "30"
        };
    }

    const auto amount_minor = std::stoll(amount);

    if (amount_minor >= 1000000) {
        return {
            PolicyOutcome::Reject,
            "amount_limit",
            "61"
        };
    }

    // Rule 2: PAN length and Luhn checksum.
    const auto& pan = request.fields[2];

    if (pan.size() < 12 ||
        pan.size() > 19 ||
        !luhn_valid(pan)) {
        return {
            PolicyOutcome::Reject,
            "invalid_pan",
            "14"
        };
    }

    // Rule 3: Authorized merchant.
    const auto& merchant = request.fields[42];

    if (merchant.size() != 15) {
        return {
            PolicyOutcome::Reject,
            "invalid_merchant_format",
            "30"
        };
    }

    if (database == nullptr) {
        return {
            PolicyOutcome::Error,
            "database_unavailable",
            ""
        };
    }

    try {
        auto statement = database->prepare(
            "SELECT 1 FROM authorized_merchants "
            "WHERE merchant_ref = ? LIMIT 1"
        );

        statement.bind(
            1, std::string_view(merchant)
        );

        if (!statement.step()) {
            return {
                PolicyOutcome::Reject,
                "merchant_not_registered",
                "03"
            };
        }

    } catch (const DatabaseError&) {
        return {
            PolicyOutcome::Error,
            "merchant_lookup_failed",
            ""
        };
    }

    return {
        PolicyOutcome::Allow,
        "all_checks_passed",
        ""
    };
}

}
