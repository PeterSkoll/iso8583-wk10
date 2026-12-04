#pragma once
#include <boost/asio.hpp>
#include <array>
#include <chrono>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include "database.hpp"
namespace payment_gateway {
namespace asio = boost::asio;
using tcp = asio::ip::tcp;
struct ParsedMessage;
class Session : public std::enable_shared_from_this<Session> {
public:
    Session(asio::io_context& io, tcp::endpoint destination);
    tcp::socket& client();
    void start();
private:
    using Clock = std::chrono::steady_clock;
    struct InFlight {
        std::string mti, stan, rrn, date;
        Clock::time_point started;
        asio::steady_timer timer;
        bool completed = false;
        explicit InFlight(asio::io_context& io) : timer(io) {}
    };
    struct ClientWrite {
        std::string frame;
        std::function<void()> completed;
    };
    void record_transaction(const ParsedMessage& msg, const char* direction,
                            const std::string& local_code = "");
    void read_client();
    void read_authorizer();
    void handle_request();
    void handle_response();
    void forward_request(std::shared_ptr<InFlight> pending);
    void queue_client(std::string frame, std::function<void()> completed);
    void write_client();
    void stop();
    asio::io_context& io_;
    std::unique_ptr<Database> database_;
    tcp::socket client_;
    tcp::socket authorizer_;
    tcp::endpoint destination_;
    std::array<char,2> request_header_{}, response_header_{};
    std::string request_frame_, response_frame_;
    std::list<std::shared_ptr<InFlight>> in_flight_;
    std::deque<ClientWrite> client_writes_;
    std::chrono::milliseconds upstream_timeout_;
    bool connected_ = false;
    bool client_eof_ = false;
    bool stopped_ = false;
};
void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination);
}
