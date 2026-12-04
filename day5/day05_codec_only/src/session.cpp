#include "session.hpp"
#include "logger.hpp"
#include "policy.hpp"
#include <limits>
#include <climits>
#include "iso8583_parser.hpp"
#include <stdexcept>
#include <string>
#include <algorithm>
#include <unistd.h>
#include <ctime>
#include <cstdlib>
#include <cstdint>
#include <memory>
namespace payment_gateway {
namespace {
std::string now_utc() {
    const auto t=std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t,&tm);
    char buffer[32];
    std::strftime(buffer,sizeof(buffer),"%Y-%m-%dT%H:%M:%SZ",&tm);
    return buffer;
}
std::string transaction_date(const std::string& mmdd) {
    if(mmdd.size()!=4 || mmdd.find_first_not_of("0123456789")!=std::string::npos)
        throw DatabaseError("invalid transaction date");
    const int mm=std::stoi(mmdd.substr(0,2)),dd=std::stoi(mmdd.substr(2,2));
    if(mm<1||mm>12||dd<1||dd>31)throw DatabaseError("invalid transaction date");
    std::time_t current=std::time(nullptr);
    std::tm now{};gmtime_r(&current,&now);
    std::tm candidate=now;
    candidate.tm_mon=mm-1;candidate.tm_mday=dd;
    candidate.tm_hour=12;candidate.tm_min=0;candidate.tm_sec=0;
    candidate.tm_isdst=0;
    std::time_t timestamp=timegm(&candidate);
    if(timestamp>current+15552000) candidate.tm_year-=1;
    else if(timestamp<current-15552000)candidate.tm_year+=1;
    candidate.tm_hour=12;
    timestamp=timegm(&candidate);
    std::tm checked{};gmtime_r(&timestamp,&checked);
    if(checked.tm_mon!=mm-1||checked.tm_mday!=dd)throw DatabaseError("invalid transaction date");
    char result[11];std::strftime(result,sizeof(result),"%Y-%m-%d",&checked);
    return result;
}
std::string right_trim(std::string v) {
    while(!v.empty() && v.back()==' ')v.pop_back();
    return v;
}
}
void Session::record_transaction(const ParsedMessage& msg, const char* direction,
                                 const std::string& local_code) {
    if(!database_)return;
    static constexpr struct {const char* req;const char* response;const char* op;} types[]={
        {"0100","0110","AUTHORIZATION"},
        {"0200","0210","FINANCIAL"},
        {"0220","0230","ADVICE"},
        {"0420","0430","REVERSAL"}
    };
    const bool is_request=std::string(direction)=="request";
    const char* operation=nullptr;
    for(const auto& type:types){
        if(msg.mti==(is_request?type.req:type.response)) {operation=type.op;break;}
    }
    if(!operation)return;
    if(!msg.present[11]||!msg.present[37]||!msg.present[13])return;
    const std::string& stan=msg.fields[11];
    const std::string& rrn=msg.fields[37];
    const std::string day=transaction_date(msg.fields[13]);
    auto tx=database_->begin_transaction();
    if(is_request){
        auto existing=database_->prepare(
            "SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation LIMIT 1");
        existing.bind(":stan",std::string_view(stan));
        existing.bind(":rrn",std::string_view(rrn));
        existing.bind(":day",std::string_view(day));
        existing.bind(":operation",std::string_view(operation));
        if(existing.step()) {
            if(!local_code.empty()) {
                auto update=database_->prepare(
                    "UPDATE transactions SET status='DECLINED',outcome_code=?,completed_at=? WHERE id=?");
                update.bind(1,std::string_view(local_code));
                update.bind(2,std::string_view(now_utc()));
                update.bind(3,existing.column_int64(0));
                (void)update.step();
            }
            tx.commit();return;
        }
        const bool valid_amount=msg.present[4] && msg.fields[4].size()==12 &&
            msg.fields[4].find_first_not_of("0123456789")==std::string::npos;
        if(!valid_amount && local_code.empty())return;
        auto insert=database_->prepare(
            "INSERT INTO transactions(stan,rrn,transaction_date,cardholder_ref,merchant_ref,"
            "operation,amount_minor,currency,status,outcome_code,created_at,completed_at) "
            "VALUES(:stan,:rrn,:day,NULL,:merchant,:op,:amount,:currency,:status,:code,:created,:completed)");
        insert.bind(":stan",std::string_view(stan));
        insert.bind(":rrn",std::string_view(rrn));
        insert.bind(":day",std::string_view(day));
        insert.bind(":merchant",std::string_view(msg.present[42]?right_trim(msg.fields[42]):""));
        insert.bind(":op",std::string_view(operation));
        if(valid_amount) insert.bind(":amount",static_cast<std::int64_t>(std::stoll(msg.fields[4])));
        else insert.bind_null(6);
        insert.bind(":currency",std::string_view(msg.present[49]?msg.fields[49]:""));
        const std::string received=now_utc();
        insert.bind(":created",std::string_view(received));
        insert.bind(":status",std::string_view(local_code.empty()?"PENDING":"DECLINED"));
        if(local_code.empty()) {
            insert.bind_null(9);
            insert.bind_null(11);
        } else {
            insert.bind(":code",std::string_view(local_code));
            insert.bind(":completed",std::string_view(received));
        }
        (void)insert.step();
    } else {
        if(!msg.present[39])return;
        auto update=database_->prepare(
            "UPDATE transactions SET status=:status, outcome_code=:code,completed_at=:completed "
            "WHERE id=(SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation ORDER BY id DESC LIMIT 1) "
            "AND status='PENDING'");
        const std::string status=msg.fields[39]=="00"?"APPROVED":"DECLINED";
        update.bind(":status",std::string_view(status));
        update.bind(":code",std::string_view(msg.fields[39]));
        const std::string completed=now_utc();
        update.bind(":completed",std::string_view(completed));
        update.bind(":stan",std::string_view(stan));
        update.bind(":rrn",std::string_view(rrn));
        update.bind(":day",std::string_view(day));
        update.bind(":operation",std::string_view(operation));
        (void)update.step();
    }
    tx.commit();
}

namespace {
std::size_t frame_length(const std::array<char,2>& header) {
    return (static_cast<std::size_t>(static_cast<unsigned char>(header[0]))<<8U)
        | static_cast<unsigned char>(header[1]);
}
std::string framed(const std::string& payload) {
    if(payload.empty() || payload.size()>65535) throw ComposeError("invalid frame length");
    std::string frame;
    frame.push_back(static_cast<char>((payload.size()>>8U)&255U));
    frame.push_back(static_cast<char>(payload.size()&255U));
    return frame+payload;
}
std::chrono::milliseconds timeout_from_env(const char* name, int fallback) {
    const char* value=std::getenv(name);
    if(value && *value) {
        try {
            std::size_t used=0;
            const auto n=std::stoll(value,&used);
            if(used==std::string(value).size() && n>0 && n<=INT_MAX)
                return std::chrono::milliseconds(n);
        } catch(const std::exception&) {}
    }
    return std::chrono::milliseconds(fallback);
}
std::string response_mti(std::string mti) {
    if(mti[2]>='0' && mti[2]<'9') ++mti[2];
    return mti;
}
std::string safe_code(const ParsedMessage& msg) {
    if(msg.present[39] && msg.fields[39].size()==2 &&
        msg.fields[39].find_first_not_of("0123456789")==std::string::npos) return msg.fields[39];
    return "--";
}
std::string elapsed(std::chrono::steady_clock::time_point start) {
    return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now()-start).count());
}
}
Session::Session(asio::io_context& io,tcp::endpoint destination)
    : io_(io),client_(io),authorizer_(io),destination_(destination),
      upstream_timeout_(timeout_from_env("ISO8583_UPSTREAM_TIMEOUT_MS",2000)) {
    const char* path=std::getenv("ISO8583_DB_PATH");
    if(path && *path) {
        try {database_=std::make_unique<Database>(path);}
        catch(const std::exception&){log("database_unavailable");}
    }
}
tcp::socket& Session::client(){return client_;}
void Session::start(){read_client();}
void Session::read_client() {
    if(stopped_)return;
    auto self=shared_from_this();
    asio::async_read(client_,asio::buffer(request_header_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error){
            if(error==asio::error::eof && bytes==0){
                self->client_eof_=true;
                if(self->connected_){boost::system::error_code ignored;self->authorizer_.shutdown(tcp::socket::shutdown_send,ignored);}
                if(self->in_flight_.empty() && self->client_writes_.empty())self->stop();
            } else {log("client truncated_header_or_read_error");self->stop();}
            return;
        }
        const auto length=frame_length(self->request_header_);
        if(length<20){log("client invalid_frame_length");self->stop();return;}
        self->request_frame_.assign(self->request_header_.data(),2);
        self->request_frame_.resize(length+2);
        asio::async_read(self->client_,asio::buffer(&self->request_frame_[2],length),
            [self](const boost::system::error_code& e,std::size_t){
                if(self->stopped_)return;
                if(e){log("client truncated_frame_or_read_error");self->stop();return;}
                self->handle_request();
            });
    });
}
void Session::handle_request(){
    const auto started=Clock::now();
    static const Iso8583Parser codec{};
    try {
        const auto msg=codec.parse(request_frame_.substr(2));
        const auto decision=evaluate_policy(msg,database_.get());
        if(decision.outcome==PolicyOutcome::Error){
            log("technical_failure reason="+decision.reason+" code=-- elapsed_ms="+elapsed(started));stop();return;
        }
        if(decision.outcome==PolicyOutcome::Reject){
            if(!msg.present[11] || !msg.present[37]){
                log("local_response_unavailable code="+decision.response_code+" elapsed_ms="+elapsed(started));stop();return;
            }
            ParsedMessage reply{};
            reply.mti=response_mti(msg.mti);
            for(int de:{11,13,37}) if(msg.present[de]){reply.present[de]=true;reply.fields[de]=msg.fields[de];}
            reply.present[39]=true;reply.fields[39]=decision.response_code;
            auto frame=framed(codec.compose(reply));
            try {record_transaction(msg,"request",decision.response_code);}
            catch(const std::exception&){log("database_persistence_failed local_decline");}
            queue_client(std::move(frame),[this,started,decision]{
                log("local_decline reason="+decision.reason+" code="+decision.response_code+" elapsed_ms="+elapsed(started));
                read_client();
            });
            return;
        }
        try {record_transaction(msg,"request");}
        catch(const std::exception&){
            log("database_persistence_failed request");
            if(msg.mti=="0100" || msg.mti=="0200"){stop();return;}
        }
        auto pending=std::make_shared<InFlight>(io_);
        pending->mti=response_mti(msg.mti);
        pending->stan=msg.fields[11];pending->rrn=msg.fields[37];pending->date=msg.fields[13];
        pending->started=started;
        in_flight_.push_back(pending);
        pending->timer.expires_at(started+upstream_timeout_);
        auto self=shared_from_this();
        pending->timer.async_wait([self,pending](const boost::system::error_code& e){
            if(!e && !self->stopped_ && !pending->completed){log("upstream_timeout code=-- elapsed_ms="+elapsed(pending->started));self->stop();}
        });
        if(!connected_){
            authorizer_.async_connect(destination_,[self,pending](const boost::system::error_code& e){
                if(self->stopped_)return;
                if(e){log("upstream_connect_failed code=-- elapsed_ms="+elapsed(pending->started));self->stop();return;}
                self->connected_=true;self->read_authorizer();self->forward_request(pending);
            });
        } else forward_request(pending);
    } catch(const ParseError&){log("client unparsed ISO8583 frame code=-- elapsed_ms="+elapsed(started));stop();}
      catch(const std::exception&){log("request_processing_failed code=-- elapsed_ms="+elapsed(started));stop();}
}
void Session::forward_request(std::shared_ptr<InFlight> pending){
    auto self=shared_from_this();
    asio::async_write(authorizer_,asio::buffer(request_frame_),[self,pending](const boost::system::error_code& e,std::size_t){
        if(self->stopped_)return;
        if(e){log("upstream_write_failed code=-- elapsed_ms="+elapsed(pending->started));self->stop();return;}
        self->read_client();
    });
}
void Session::read_authorizer(){
    if(stopped_)return;
    auto self=shared_from_this();
    asio::async_read(authorizer_,asio::buffer(response_header_),[self](const boost::system::error_code& e,std::size_t bytes){
        if(self->stopped_)return;
        if(e){
            if(e==asio::error::eof && bytes==0 && self->in_flight_.empty())self->stop();
            else {log("upstream_read_failed_or_truncated");self->stop();}
            return;
        }
        const auto length=frame_length(self->response_header_);
        if(length<20){log("upstream invalid_frame_length");self->stop();return;}
        self->response_frame_.assign(self->response_header_.data(),2);
        self->response_frame_.resize(length+2);
        asio::async_read(self->authorizer_,asio::buffer(&self->response_frame_[2],length),
            [self](const boost::system::error_code& error,std::size_t){
                if(self->stopped_)return;
                if(error){log("upstream truncated_frame_or_read_error");self->stop();return;}
                self->handle_response();
            });
    });
}
void Session::handle_response(){
    static const Iso8583Parser codec{};
    try {
        const auto msg=codec.parse(response_frame_.substr(2));
        auto found=std::find_if(in_flight_.begin(),in_flight_.end(),[&msg](const auto& p){
            return p->mti==msg.mti && p->stan==msg.fields[11] && p->rrn==msg.fields[37] &&
                (p->date==msg.fields[13] || !msg.present[13]);
        });
        std::shared_ptr<InFlight> pending;
        if(found!=in_flight_.end()){pending=*found;in_flight_.erase(found);}
        try {record_transaction(msg,"response");}
        catch(const std::exception&){log("database_persistence_failed response");}
        queue_client(std::move(response_frame_),[this,pending,code=safe_code(msg)]{
            if(pending){
                pending->completed=true;
                pending->timer.cancel();
                log("forwarded code="+code+" elapsed_ms="+elapsed(pending->started));
            } else log("upstream_response_unmatched code="+code);
            if(client_eof_ && in_flight_.empty() && client_writes_.empty())stop();
            else read_authorizer();
        });
    } catch(const std::exception&){log("upstream unparsed ISO8583 frame");stop();}
}
void Session::queue_client(std::string frame,std::function<void()> completed){
    const bool idle=client_writes_.empty();
    client_writes_.push_back({std::move(frame),std::move(completed)});
    if(idle)write_client();
}
void Session::write_client(){
    if(stopped_ || client_writes_.empty())return;
    auto self=shared_from_this();
    asio::async_write(client_,asio::buffer(client_writes_.front().frame),[self](const boost::system::error_code& e,std::size_t){
        if(self->stopped_)return;
        if(e){log("client_write_failed");self->stop();return;}
        auto completed=std::move(self->client_writes_.front().completed);
        self->client_writes_.pop_front();
        // Start the already queued write first to preserve FIFO and avoid double writes.
        if(!self->client_writes_.empty())self->write_client();
        completed();
    });
}
void Session::stop(){
    if(stopped_)return;
    stopped_=true;
    for(const auto& pending:in_flight_)pending->timer.cancel();
    boost::system::error_code ignored;
    client_.close(ignored);authorizer_.close(ignored);
}
void serve_client(tcp::socket::native_handle_type fd,tcp::endpoint destination){
    try {
        asio::io_context io;
        auto session=std::make_shared<Session>(io,destination);
        boost::system::error_code error;
        session->client().assign(tcp::v4(),fd,error);
        if(error){::close(fd);throw std::runtime_error("Socket assignment failed");}
        session->start();io.run();
    }catch(const std::exception&){log("session_failure");}
}
}
