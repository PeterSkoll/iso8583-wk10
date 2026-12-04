#pragma once

#include "iso8583_parser.hpp"
#include "database.hpp"
#include <string>

namespace payment_gateway {

enum class PolicyOutcome {
    Allow,
    Reject,
    Error
};

struct Decision {
    PolicyOutcome outcome;
    std::string reason;
    std::string response_code;
};

bool luhn_valid(const std::string& pan);

Decision evaluate_policy(
    const ParsedMessage& request,
    Database* database
);

}
