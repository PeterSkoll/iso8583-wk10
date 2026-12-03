#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <cstdlib>
#include <ctime>
#include <cmath>
namespace payment_gateway {

namespace {

struct Operation {
    const char* name;
    bool request;
};

Operation operation_for(const std::string& mti) {
    if (mti == "0100" || mti == "0110")
        return {"AUTHORIZATION", mti == "0100"};

    if (mti == "0200" || mti == "0210")
        return {"FINANCIAL", mti == "0200"};

    if (mti == "0220" || mti == "0230")
        return {"ADVICE", mti == "0220"};

    if (mti == "0420" || mti == "0430")
        return {"REVERSAL", mti == "0420"};

    return {nullptr, false};
}

bool digits(const std::string& value,
            std::size_t length) {
    return value.size() == length &&
        std::all_of(value.begin(), value.end(),
            [](char c) {
                return c >= '0' && c <= '9';
            });
}

std::string utc_format(std::time_t time,
                       const char* format) {
    std::tm utc{};
    char result[32]{};

    if (!gmtime_r(&time, &utc) ||
        !std::strftime(result, sizeof(result),
                       format, &utc)) {
        throw DatabaseError("UTC conversion failed");
    }

    return result;
}

std::string transaction_day(
    const std::string& mmdd, std::time_t now) {

    if (!digits(mmdd, 4))
        throw DatabaseError("Invalid transaction date");

    std::tm today{};

    if (!gmtime_r(&now, &today))
        throw DatabaseError("UTC conversion failed");

    const int month = std::stoi(mmdd.substr(0, 2));
    const int day = std::stoi(mmdd.substr(2, 2));

    today.tm_hour = today.tm_min = today.tm_sec = 0;
    const auto midnight = timegm(&today);

    double best = 184.0 * 86400;
    std::string result;

    for (int offset = -1; offset <= 1; ++offset) {
        std::tm candidate{};

        candidate.tm_year = today.tm_year + offset;
        candidate.tm_mon = month - 1;
        candidate.tm_mday = day;

        const auto epoch = timegm(&candidate);

        if (candidate.tm_mon != month - 1 ||
            candidate.tm_mday != day)
            continue;

        const double distance =
            std::abs(std::difftime(epoch, midnight));

        if (distance < best) {
            best = distance;
            result = utc_format(epoch, "%Y-%m-%d");
        }
    }

    if (result.empty())
        throw DatabaseError("Invalid transaction date");

    return result;
}

void persist(Database& db,
             const ParsedMessage& m,
             Operation op) {

    if (!m.present[11] ||
        !digits(m.fields[11], 6) ||
        !m.present[37] ||
        m.fields[37].find_first_not_of(' ')
            == std::string::npos ||
        !m.present[13]) {
        throw DatabaseError("Missing correlation data");
    }

    const auto now = std::time(nullptr);

    const auto day =
        transaction_day(m.fields[13], now);

    const auto timestamp =
        utc_format(now, "%Y-%m-%dT%H:%M:%SZ");

    auto bind_key = [&](Statement& st) {
        st.bind(":stan", m.fields[11]);
        st.bind(":rrn", m.fields[37]);
        st.bind(":day", day);
        st.bind(":operation", op.name);
    };

    auto tx = db.begin_transaction();

    if (op.request) {

        if (m.present[4] &&
            !digits(m.fields[4], 12))
            throw DatabaseError("Invalid amount");

        if (m.present[49] &&
            !digits(m.fields[49], 3))
            throw DatabaseError("Invalid currency");

        std::string merchant = m.fields[42];

        merchant.erase(
            merchant.find_last_not_of(' ') + 1
        );

        auto st = db.prepare(
            "INSERT INTO transactions("
            "stan,rrn,transaction_date,operation,"
            "amount_minor,merchant_ref,currency,"
            "created_at) "
            "SELECT :stan,:rrn,:day,:operation,"
            ":amount,NULLIF(:merchant,''),"
            "NULLIF(:currency,''),:created "
            "WHERE NOT EXISTS ("
            "SELECT 1 FROM transactions "
            "WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day "
            "AND operation=:operation)"
        );

        bind_key(st);

        static constexpr int kAmount = 5;

        if (m.present[4]) {
            st.bind(
                ":amount",
                static_cast<std::int64_t>(
                    std::stoll(m.fields[4]))
            );
        } else {
            st.bind_null(kAmount);
        }

        st.bind(":merchant", merchant);
        st.bind(":currency", m.fields[49]);
        st.bind(":created", timestamp);

        st.step();

    } else {

        if (!m.present[39] ||
            m.fields[39].find_first_not_of(' ')
                == std::string::npos)
            throw DatabaseError("Missing outcome");

        std::int64_t id;

        {
            auto st = db.prepare(
                "SELECT id,status FROM transactions "
                "WHERE stan=:stan AND rrn=:rrn "
                "AND transaction_date=:day "
                "AND operation=:operation LIMIT 2"
            );

            bind_key(st);

            if (!st.step()) return;

            id = st.column_int64(0);
            const auto status = st.column_text(1);

            if (st.step())
                throw DatabaseError(
                    "Ambiguous transaction");

            if (status != "PENDING") return;
        }

        auto st = db.prepare(
            "UPDATE transactions "
            "SET status=:status,"
            "outcome_code=:code,"
            "completed_at=:completed "
            "WHERE id=:id AND status='PENDING'"
        );

        st.bind(
            ":status",
            m.fields[39] == "00"
                ? "APPROVED" : "DECLINED"
        );

        st.bind(":code", m.fields[39]);
        st.bind(":completed", timestamp);
        st.bind(":id", id);

        st.step();

        if (db.changes() != 1)
            throw DatabaseError(
                "Unexpected update count");
    }

    tx.commit();
}

} // namespace

void Session::observe_frames(std::string& pending,const char* data,std::size_t size,const char* direction) {
    constexpr std::size_t header_size=2;
    constexpr std::size_t max_frame_size=65535;
    pending.append(data,size);
    static const Iso8583Parser parser{};
    while(pending.size()>=header_size) {
        const auto b0=static_cast<unsigned char>(pending[0]);
        const auto b1=static_cast<unsigned char>(pending[1]);
        const std::size_t length=(static_cast<std::size_t>(b0)<<8U)|b1;
        if(length==0 || length>max_frame_size){log(std::string(direction)+" invalid frame length");pending.clear();return;}
        if(pending.size()-header_size<length)return;
        const std::string payload=pending.substr(header_size,length);
        try {
            const auto message=parser.parse(payload);
            const auto op = operation_for(message.mti);
            const char* path = std::getenv("ISO8583_DB_PATH");

            if (op.name && path && *path) {
                try {
                    if (!database_)
                        database_ = std::make_unique<Database>(path);

                    persist(*database_, message, op);

                } catch (const std::exception&) {
                    log("Transaction persistence failed; forwarding unchanged");
                }
            }
            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));
        } catch(const ParseError& error) {log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());}
        pending.erase(0,header_size+length);
    }
}
Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) {}
tcp::socket& Session::client(){return client_;}
void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_,error);
    if(error){log("Authorizer connection failed: "+error.message());stop();return;}
    read_client();read_authorizer();
}
void Session::read_client() {
    auto self=shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->client_eof_=true;self->half_close(self->authorizer_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request");
            asio::async_write(self->authorizer_,asio::buffer(self->to_authorizer_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_client();
            });
        }
    });
}
void Session::read_authorizer() {
    auto self=shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->authorizer_eof_=true;self->half_close(self->client_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_responses_,self->to_client_.data(),bytes,"response");
            asio::async_write(self->client_,asio::buffer(self->to_client_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_authorizer();
            });
        }
    });
}
void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send,ignored);
}
void Session::finish_if_done(){if(client_eof_ && authorizer_eof_)stop();}
void Session::stop(){
    if(stopped_)return;
    stopped_=true;
    boost::system::error_code ignored;
    client_.close(ignored);
    authorizer_.close(ignored);
}
void serve_client(tcp::socket::native_handle_type fd,tcp::endpoint destination){
    try {
        asio::io_context io;
        auto session=std::make_shared<Session>(io,destination);
        boost::system::error_code error;
        session->client().assign(tcp::v4(),fd,error);
        if(error){::close(fd);throw std::runtime_error("Socket assignment: "+error.message());}
        session->start();io.run();
    }catch(const std::exception& error){log(std::string("Session failure: ")+error.what());}
}
}
