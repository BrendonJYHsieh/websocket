#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/asio/strand.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <nlohmann/json.hpp>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <chrono>
#include <memory>

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = boost::asio::ip::tcp;
using json = nlohmann::json;
using namespace std::chrono;

class OKXWebSocketClient : public std::enable_shared_from_this<OKXWebSocketClient> {
private:
    tcp::resolver resolver_;
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws_;
    beast::flat_buffer buffer_;
    std::string host_;
    std::vector<long long> latencies_;
    int message_count_ = 0;
    static constexpr int MAX_MESSAGES = 1000;
    
    long long getCurrentTimestamp() {
        return duration_cast<milliseconds>(
            system_clock::now().time_since_epoch()
        ).count();
    }
    
public:
    explicit OKXWebSocketClient(net::io_context& ioc, ssl::context& ctx)
        : resolver_(net::make_strand(ioc))
        , ws_(net::make_strand(ioc), ctx)
        , host_("ws.okx.com") {
    }
    
    void run() {
        resolver_.async_resolve(
            host_,
            "443",
            beast::bind_front_handler(
                &OKXWebSocketClient::on_resolve,
                shared_from_this()));
    }
    
    void on_resolve(beast::error_code ec, tcp::resolver::results_type results) {
        if (ec) {
            std::cerr << "[Boost.Beast] Resolve failed: " << ec.message() << std::endl;
            return;
        }
        
        beast::get_lowest_layer(ws_).expires_after(std::chrono::seconds(30));
        
        beast::get_lowest_layer(ws_).async_connect(
            results,
            beast::bind_front_handler(
                &OKXWebSocketClient::on_connect,
                shared_from_this()));
    }
    
    void on_connect(beast::error_code ec, tcp::resolver::results_type::endpoint_type ep) {
        if (ec) {
            std::cerr << "[Boost.Beast] Connect failed: " << ec.message() << std::endl;
            return;
        }
        
        beast::get_lowest_layer(ws_).expires_after(std::chrono::seconds(30));
        
        // Set SNI hostname for proper SSL handshake
        if (!SSL_set_tlsext_host_name(ws_.next_layer().native_handle(), host_.c_str())) {
            beast::error_code ec{static_cast<int>(::ERR_get_error()), net::error::get_ssl_category()};
            std::cerr << "[Boost.Beast] SNI setup failed: " << ec.message() << std::endl;
            return;
        }
        
        ws_.next_layer().async_handshake(
            ssl::stream_base::client,
            beast::bind_front_handler(
                &OKXWebSocketClient::on_ssl_handshake,
                shared_from_this()));
    }
    
    void on_ssl_handshake(beast::error_code ec) {
        if (ec) {
            std::cerr << "[Boost.Beast] SSL handshake failed: " << ec.message() << std::endl;
            return;
        }
        
        beast::get_lowest_layer(ws_).expires_never();
        
        ws_.set_option(websocket::stream_base::timeout::suggested(beast::role_type::client));
        ws_.set_option(websocket::stream_base::decorator(
            [](websocket::request_type& req) {
                req.set(http::field::user_agent, "Boost.Beast WebSocket Client");
            }));
        
        ws_.async_handshake(
            host_,
            "/ws/v5/public",
            beast::bind_front_handler(
                &OKXWebSocketClient::on_handshake,
                shared_from_this()));
    }
    
    void on_handshake(beast::error_code ec) {
        if (ec) {
            std::cerr << "[Boost.Beast] WebSocket handshake failed: " << ec.message() << std::endl;
            return;
        }
        
        std::cout << "[Boost.Beast] Connected to OKX WebSocket" << std::endl;
        
        // Subscribe to BTC-USDT book ticker
        json subscribe_msg = {
            {"op", "subscribe"},
            {"args", json::array({
                {
                    {"channel", "books"},
                    {"instId", "BTC-USDT"}
                }
            })}
        };
        
        std::string msg = subscribe_msg.dump();
        ws_.async_write(
            net::buffer(msg),
            beast::bind_front_handler(
                &OKXWebSocketClient::on_write,
                shared_from_this()));
        
        std::cout << "[Boost.Beast] Subscribed to BTC-USDT books" << std::endl;
    }
    
    void on_write(beast::error_code ec, std::size_t bytes_transferred) {
        boost::ignore_unused(bytes_transferred);
        
        if (ec) {
            std::cerr << "[Boost.Beast] Write failed: " << ec.message() << std::endl;
            return;
        }
        
        ws_.async_read(
            buffer_,
            beast::bind_front_handler(
                &OKXWebSocketClient::on_read,
                shared_from_this()));
    }
    
    void on_read(beast::error_code ec, std::size_t bytes_transferred) {
        boost::ignore_unused(bytes_transferred);
        
        if (ec) {
            std::cerr << "[Boost.Beast] Read failed: " << ec.message() << std::endl;
            return;
        }
        
        auto receive_time = getCurrentTimestamp();
        
        try {
            std::string message = beast::buffers_to_string(buffer_.data());
            auto j = json::parse(message);
            
            // Handle pong messages
            if (j.contains("event") && j["event"] == "pong") {
                buffer_.consume(buffer_.size());
                ws_.async_read(
                    buffer_,
                    beast::bind_front_handler(
                        &OKXWebSocketClient::on_read,
                        shared_from_this()));
                return;
            }
            
            // Process data messages
            if (j.contains("data") && j["data"].is_array() && !j["data"].empty()) {
                auto data = j["data"][0];
                
                if (data.contains("ts")) {
                    long long message_ts = std::stoll(data["ts"].get<std::string>());
                    long long latency = receive_time - message_ts;
                    
                    latencies_.push_back(latency);
                    message_count_++;
                    
                    if (message_count_ % 100 == 0) {
                        std::cout << "[Boost.Beast] Processed " << message_count_ 
                                 << " messages, Current latency: " << latency << "ms" << std::endl;
                    }
                    
                    if (message_count_ >= MAX_MESSAGES) {
                        printStatistics();
                        ws_.async_close(
                            websocket::close_code::normal,
                            beast::bind_front_handler(
                                &OKXWebSocketClient::on_close,
                                shared_from_this()));
                        return;
                    }
                }
            }
        } catch (const std::exception &e) {
            std::cerr << "[Boost.Beast] Error parsing message: " << e.what() << std::endl;
        }
        
        buffer_.consume(buffer_.size());
        
        ws_.async_read(
            buffer_,
            beast::bind_front_handler(
                &OKXWebSocketClient::on_read,
                shared_from_this()));
    }
    
    void on_close(beast::error_code ec) {
        if (ec) {
            std::cerr << "[Boost.Beast] Close failed: " << ec.message() << std::endl;
            return;
        }
        
        std::cout << "[Boost.Beast] Connection closed" << std::endl;
    }
    
    void printStatistics() {
        if (latencies_.empty()) {
            std::cout << "\n[Boost.Beast] No latency data collected" << std::endl;
            return;
        }
        
        std::sort(latencies_.begin(), latencies_.end());
        
        double sum = 0;
        for (auto lat : latencies_) {
            sum += lat;
        }
        double avg = sum / latencies_.size();
        
        long long min_latency = latencies_.front();
        long long max_latency = latencies_.back();
        long long median = latencies_[latencies_.size() / 2];
        long long p95 = latencies_[static_cast<size_t>(latencies_.size() * 0.95)];
        long long p99 = latencies_[static_cast<size_t>(latencies_.size() * 0.99)];
        
        std::cout << "\n========================================" << std::endl;
        std::cout << "       Boost.Beast Performance" << std::endl;
        std::cout << "========================================" << std::endl;
        std::cout << "Total messages: " << latencies_.size() << std::endl;
        std::cout << "Average latency: " << avg << " ms" << std::endl;
        std::cout << "Min latency: " << min_latency << " ms" << std::endl;
        std::cout << "Max latency: " << max_latency << " ms" << std::endl;
        std::cout << "Median latency: " << median << " ms" << std::endl;
        std::cout << "P95 latency: " << p95 << " ms" << std::endl;
        std::cout << "P99 latency: " << p99 << " ms" << std::endl;
        std::cout << "========================================\n" << std::endl;
    }
};

int main() {
    std::cout << "Starting OKX WebSocket Client (Boost.Beast)..." << std::endl;
    std::cout << "Collecting 1000 messages for latency analysis..." << std::endl;
    
    try {
        net::io_context ioc;
        ssl::context ctx{ssl::context::tlsv12_client};
        
        // Load system certificates
        ctx.set_default_verify_paths();
        
        // Set to verify_none to avoid certificate verification issues
        // In production, you should use verify_peer and handle certificates properly
        ctx.set_verify_mode(ssl::verify_none);
        
        auto client = std::make_shared<OKXWebSocketClient>(ioc, ctx);
        client->run();
        
        ioc.run();
    } catch (const std::exception& e) {
        std::cerr << "[Boost.Beast] Exception: " << e.what() << std::endl;
        return EXIT_FAILURE;
    }
    
    return 0;
}

