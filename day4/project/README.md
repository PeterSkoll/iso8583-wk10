# ISO 8583 - Week 10 Day 4 - Transaction Persistence

## Overview

This project extends the Day 3 TCP gateway and ISO 8583
parser with SQLite transaction persistence using C++17.

Financial requests are recorded as PENDING and updated
when their corresponding responses arrive. The gateway
remains a transparent bidirectional TCP proxy.

## Build

From the project directory:

    cmake -S . -B build -DBUILD_TESTING=ON
    cmake --build build -j2

## Database initialization

    python3 tools/init_database.py --db /tmp/day04.sqlite --reset

The initialization script creates the supplied schema
and enables WAL mode. Remove --reset to preserve
existing records.

## Run the gateway

With the authorizer running on port 8501:

    ISO8583_DB_PATH=/tmp/day04.sqlite \
        ./build/gateway 127.0.0.1:8500 127.0.0.1:8501

## Run tests

    ctest --test-dir build --output-on-failure
    python3 tests/test_gateway_integration.py --gateway ./build/gateway
    python3 tests/public/test_persistence.py --gateway ./build/gateway

## Implementation

- SQLite resource management through RAII.
- Prepared statements and bound SQL parameters.
- Independent database connections for each worker.
- Five-second SQLite busy timeout.
- Correlation using STAN, RRN, transaction date and operation type.
- Duplicate request and response handling.
- Separate records for reversals.
- Automatic rollback for uncommitted transactions.
- Sanitized diagnostics on database failures.
- Original TCP messages forwarded unchanged.

Supported request/response pairs:

| Request | Response | Operation |
|---|---|---|
| 0100 | 0110 | AUTHORIZATION |
| 0200 | 0210 | FINANCIAL |
| 0220 | 0230 | ADVICE |
| 0420 | 0430 | REVERSAL |

A response code of 00 completes a transaction as
APPROVED. Other response codes complete it as DECLINED.
Transactions without a response remain PENDING.

The transaction date is derived from DE13 using UTC
year context. Cardholder references are left NULL.

Full PAN, Track 2, PIN blocks, DE55 and raw ISO messages
are not persisted. The gateway does not generate
local ISO 8583 responses.

## Test results

- C++17 build: PASS
- Parser regression: 1/1 passed
- TCP gateway integration: PASS
- Public persistence scenarios: 6/6 passed

Additional manual checks:

- Duplicate requests and responses: PASS
- Out-of-order responses: PASS
- Same STAN/RRN on different dates: PASS
- Financial advice: PASS
- Independent reversal record: PASS
- Forwarding despite database failure: PASS

## SQL and relational database questions

### 1. What is SQL injection?

SQL injection is a vulnerability that occurs when
untrusted input is interpreted as part of a SQL
statement. Parameterized queries separate the SQL
structure from its input values. The database prepares
the statement first and then binds the values,
preventing external input from modifying the SQL logic.

### 2. Explain the purpose of a primary key and a foreign key.

A primary key uniquely identifies each record in a
table. For example, a transaction ID identifies an
individual payment transaction.

A foreign key references a key in another table and
maintains referential integrity. For example, a
terminal ID in a transactions table can reference
an existing terminal in a terminals table.

### 3. Explain atomicity, COMMIT and ROLLBACK.

Atomicity ensures that all operations within a database
transaction succeed together or none are applied.

If both updates succeed, COMMIT makes the changes
permanent. If the second update fails, ROLLBACK undoes
the changes made within the transaction, preventing
an incomplete result.

### 4. What is a lost update and how can it be prevented?

A lost update occurs when two clients read the same
record and one client's update overwrites the other
client's changes.

Optimistic locking can prevent this by including an
expected version in the UPDATE condition and increasing
the version when the update succeeds. If the version
has changed, the update affects zero rows, allowing
the application to detect the conflict.

### 5. How does an index improve searches and what is its cost?

An index allows the database to locate matching records
without scanning the entire table. A composite index
containing transaction references and dates can improve
transaction searches.

However, indexes require additional storage and must
be maintained during insertions, updates and deletions,
which can reduce write performance.
