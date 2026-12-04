# Week 10 - Day 5
## Giving the Gateway Teeth: Local Policy Enforcement

**Student:** Pedro Raul Patino Guerrero

## Build

cd day05_codec_only
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build -j2

## Database initialization

python3 tools/init_database.py --db /tmp/day05.sqlite
export ISO8583_DB_PATH=/tmp/day05.sqlite

## Configuration

- ISO8583_DB_PATH: SQLite database path.
- ISO8583_UPSTREAM_TIMEOUT_MS: default 2000 ms.
- ISO8583_DB_BUSY_TIMEOUT_MS: default 400 ms.

## Public tests

From the day5 directory:

python3 public_tests/test_day05_gateway.py --gateway ./day05_codec_only/build/gateway

## Results

- Day 5 public tests: 8/8 passed.
- Additional acceptance checks: 5/5 passed.
- Legacy tests: 13/15 passed.

The two legacy failures are proxy_tcp_integration and
persistence_network. These tests expect behavior that
Day 5 intentionally replaces.

## Written answers

### 1. Why can a gateway reject a request locally while an upstream authorization remains necessary for allowed requests?

A gateway can reject requests that violate predefined
local policies, such as amount limits, invalid PANs
or unregistered merchants. However, passing these
checks does not mean the transaction is approved.
The upstream authorizer must still evaluate account
information, available funds and issuer-specific
authorization rules.

### 2. Explain how backpressure differs from a transaction policy check.

Backpressure protects system resources when incoming
traffic exceeds processing capacity by limiting
buffers, queues or incoming requests. A transaction
policy check evaluates business rules to determine
whether an individual transaction is eligible for
forwarding. Backpressure is a resource management
mechanism, while policy enforcement is a business
decision mechanism.

### 3. Why should policy evaluation return an explicit result and reason instead of mixing database writes into every rule?

Returning an explicit result and reason separates
decision logic from side effects, making the rules
easier to test, maintain and audit. Centralizing
database writes also prevents duplicate records,
inconsistent transaction states and unnecessary
dependencies between individual rules.

### 4. What is the risk of treating an SQL lookup failure as "merchant not registered"?

An SQL lookup failure means the gateway could not
verify the merchant, not that the merchant is
unregistered. Treating a technical failure as an
invalid merchant could incorrectly decline legitimate
transactions, hide database outages and produce
misleading transaction records. These outcomes must
be handled separately.

### 5. Why is a monotonic clock preferable to wall-clock time when measuring gateway latency?

A monotonic clock moves forward steadily and is not
affected by system clock adjustments or time
synchronization. This makes std::chrono::steady_clock
reliable for measuring elapsed time, while wall-clock
adjustments could produce inaccurate or even negative
latency measurements.
