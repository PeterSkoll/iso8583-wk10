#include "database.hpp"

#include <limits>
#include <utility>

namespace payment_gateway {

namespace {

void check(int rc, const char* operation) {
    if (rc != SQLITE_OK) {
        throw DatabaseError(
            std::string(operation) +
            ": SQLite error " + std::to_string(rc)
        );
    }
}

void check_column(sqlite3_stmt* statement, int column) {
    if (!statement || column < 0 ||
        column >= sqlite3_column_count(statement)) {
        throw DatabaseError("Invalid column index");
    }
}

int parameter_index(sqlite3_stmt* statement,
                    std::string_view name) {
    const std::string parameter(name);
    const int index =
        sqlite3_bind_parameter_index(
            statement, parameter.c_str());

    if (index == 0) {
        throw DatabaseError("Unknown SQL parameter");
    }

    return index;
}

} // namespace

// Database

Database::Database(const std::string& filename) {
    const int rc = sqlite3_open_v2(
        filename.c_str(),
        &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE,
        nullptr
    );

    if (rc != SQLITE_OK) {
        if (db_) sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError("Cannot open database");
    }

    try {
        check(sqlite3_busy_timeout(db_, 5000),
              "Busy timeout");

        execute_trusted("PRAGMA foreign_keys = ON;");
    } catch (...) {
        sqlite3_close(db_);
        db_ = nullptr;
        throw;
    }
}

Database::~Database() noexcept {
    if (db_) sqlite3_close(db_);
}

Statement Database::prepare(const std::string& sql) {
    sqlite3_stmt* statement = nullptr;
    const char* tail = nullptr;

    const int rc = sqlite3_prepare_v2(
        db_, sql.c_str(), -1, &statement, &tail
    );

    if (rc != SQLITE_OK || !statement) {
        if (statement) sqlite3_finalize(statement);
        throw DatabaseError("Cannot prepare SQL");
    }

    // Reject additional SQL statements.
    sqlite3_stmt* extra = nullptr;
    const int tail_rc = sqlite3_prepare_v2(
        db_, tail, -1, &extra, nullptr
    );

    if (tail_rc != SQLITE_OK || extra) {
        if (extra) sqlite3_finalize(extra);
        sqlite3_finalize(statement);
        throw DatabaseError("Unexpected trailing SQL");
    }

    return Statement(statement);
}

void Database::execute_trusted(const std::string& sql) {
    char* error = nullptr;

    const int rc = sqlite3_exec(
        db_, sql.c_str(), nullptr, nullptr, &error
    );

    sqlite3_free(error);
    check(rc, "Execute SQL");
}

Transaction Database::begin_transaction() {
    execute_trusted("BEGIN IMMEDIATE;");
    return Transaction(*this);
}

std::int64_t Database::last_insert_id() const {
    return sqlite3_last_insert_rowid(db_);
}

int Database::changes() const {
    return sqlite3_changes(db_);
}

// Statement

Statement::Statement(sqlite3_stmt* statement) noexcept
    : statement_(statement) {}

Statement::~Statement() noexcept {
    if (statement_) sqlite3_finalize(statement_);
}

Statement::Statement(Statement&& other) noexcept
    : statement_(other.statement_) {
    other.statement_ = nullptr;
}

Statement& Statement::operator=(Statement&& other) noexcept {
    if (this != &other) {
        if (statement_) sqlite3_finalize(statement_);

        statement_ = other.statement_;
        other.statement_ = nullptr;
    }

    return *this;
}

void Statement::bind(int index, std::int64_t value) {
    check(sqlite3_bind_int64(statement_, index, value),
          "Bind integer");
}

void Statement::bind(int index, std::string_view value) {
    if (value.size() >
        static_cast<std::size_t>(
            std::numeric_limits<int>::max())) {
        throw DatabaseError("SQL parameter too long");
    }

    check(
        sqlite3_bind_text(
            statement_,
            index,
            value.empty() ? "" : value.data(),
            static_cast<int>(value.size()),
            SQLITE_TRANSIENT
        ),
        "Bind text"
    );
}

void Statement::bind_null(int index) {
    check(sqlite3_bind_null(statement_, index),
          "Bind NULL");
}

void Statement::bind(std::string_view name,
                     std::int64_t value) {
    bind(parameter_index(statement_, name), value);
}

void Statement::bind(std::string_view name,
                     std::string_view value) {
    bind(parameter_index(statement_, name), value);
}

bool Statement::step() {
    const int rc = sqlite3_step(statement_);

    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;

    throw DatabaseError(
        "SQL step failed: " + std::to_string(rc)
    );
}

std::int64_t Statement::column_int64(int column) const {
    check_column(statement_, column);
    return sqlite3_column_int64(statement_, column);
}

std::string Statement::column_text(int column) const {
    check_column(statement_, column);

    const auto* value =
        sqlite3_column_text(statement_, column);

    if (!value) return {};

    return std::string(
        reinterpret_cast<const char*>(value),
        static_cast<std::size_t>(
            sqlite3_column_bytes(statement_, column))
    );
}

bool Statement::column_is_null(int column) const {
    check_column(statement_, column);

    return sqlite3_column_type(statement_, column)
        == SQLITE_NULL;
}

void Statement::reset() {
    const int reset_rc = sqlite3_reset(statement_);
    const int clear_rc =
        sqlite3_clear_bindings(statement_);

    check(reset_rc, "Reset statement");
    check(clear_rc, "Clear bindings");
}

// Transaction

Transaction::Transaction(Database& database)
    : database_(&database), active_(true) {}

Transaction::~Transaction() noexcept {
    if (active_ && database_) {
        try {
            rollback();
        } catch (...) {
            // Destructors must not throw.
        }
    }
}

Transaction::Transaction(Transaction&& other) noexcept
    : database_(other.database_),
      active_(other.active_) {
    other.database_ = nullptr;
    other.active_ = false;
}

Transaction& Transaction::operator=(
    Transaction&& other) noexcept {

    if (this != &other) {
        if (active_ && database_) {
            try {
                rollback();
            } catch (...) {
                return *this;
            }
        }

        database_ = other.database_;
        active_ = other.active_;

        other.database_ = nullptr;
        other.active_ = false;
    }

    return *this;
}

void Transaction::commit() {
    if (!active_ || !database_) {
        throw DatabaseError("No active transaction");
    }

    database_->execute_trusted("COMMIT;");
    active_ = false;
}

void Transaction::rollback() {
    if (!active_ || !database_) return;

    database_->execute_trusted("ROLLBACK;");
    active_ = false;
}

} // namespace payment_gateway
