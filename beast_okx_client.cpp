#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/asio/strand.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <simdjson.h>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <chrono>
#include <memory>
#include <atomic>
#include <thread>
#include <cstring>

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace net = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = boost::asio::ip::tcp;
using namespace std::chrono;

// Message data structure
struct MessageData {
    long long timestamp;
    long long receive_time;
    std::string raw_message;
    
    MessageData() : timestamp(0), receive_time(0) {}
};

// Lock-free SPSC (Single Producer Single Consumer) Ring Buffer
template<typename T, size_t Size>
class LockFreeSPSCRingBuffer {
    static_assert((Size & (Size - 1)) == 0, "Size must be a power of 2");
    
private:
    alignas(64) std::atomic<size_t> write_pos_{0};
    alignas(64) std::atomic<size_t> read_pos_{0};
    T buffer_[Size];
    
    size_t mask() const { return Size - 1; }
    
public:
    bool try_push(const T& item) {
        size_t current_write = write_pos_.load(std::memory_order_relaxed);
        size_t next_write = (current_write + 1) & mask();
        
        // Check if buffer is full
        if (next_write == read_pos_.load(std::memory_order_acquire)) {
            return false; // Buffer full
        }
        
        buffer_[current_write] = item;
        write_pos_.store(next_write, std::memory_order_release);
        return true;
    }
    
    bool try_pop(T& item) {
        size_t current_read = read_pos_.load(std::memory_order_relaxed);
        
        // Check if buffer is empty
        if (current_read == write_pos_.load(std::memory_order_acquire)) {
            return false; // Buffer empty
        }
        
        item = buffer_[current_read];
        read_pos_.store((current_read + 1) & mask(), std::memory_order_release);
        return true;
    }
    
    bool empty() const {
        return read_pos_.load(std::memory_order_acquire) == 
               write_pos_.load(std::memory_order_acquire);
    }
    
    size_t size() const {
        size_t write = write_pos_.load(std::memory_order_acquire);
        size_t read = read_pos_.load(std::memory_order_acquire);
        return (write - read) & mask();
    }
};

class OKXWebSocketClient : public std::enable_shared_from_this<OKXWebSocketClient> {
private:
    tcp::resolver resolver_;
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws_;
    beast::flat_buffer buffer_;
    std::string host_;
    std::vector<long long> latencies_;
    int message_count_ = 0;
    static constexpr int MAX_MESSAGES = 1000;
    
    // Lock-free ring buffer for message data
    static constexpr size_t RING_BUFFER_SIZE = 1024; // Must be power of 2
    LockFreeSPSCRingBuffer<MessageData, RING_BUFFER_SIZE> message_buffer_;
    std::atomic<bool> should_stop_{false};
    std::thread consumer_thread_;
    simdjson::dom::parser parser_;
    net::io_context& ioc_;
    
    long long getCurrentTimestamp() {
        return duration_cast<milliseconds>(
            system_clock::now().time_since_epoch()
        ).count();
    }
    
public:
    explicit OKXWebSocketClient(net::io_context& ioc, ssl::context& ctx)
        : resolver_(net::make_strand(ioc))
        , ws_(net::make_strand(ioc), ctx)
        , host_("ws.okx.com")
        , ioc_(ioc) {
        // Start consumer thread
        consumer_thread_ = std::thread(&OKXWebSocketClient::consumer_loop, this);
    }
    
    ~OKXWebSocketClient() {
        should_stop_.store(true, std::memory_order_release);
        if (consumer_thread_.joinable()) {
            consumer_thread_.join();
        }
    }
    
    // Consumer thread function - reads from ring buffer and prints
    void consumer_loop() {
        MessageData msg;
        while (!should_stop_.load(std::memory_order_acquire) || !message_buffer_.empty()) {
            if (message_buffer_.try_pop(msg)) {
                // Print the message data
                long long latency = msg.receive_time - msg.timestamp;
                std::cout << "[Consumer] Timestamp: " << msg.timestamp 
                         << ", Receive time: " << msg.receive_time
                         << ", Latency: " << latency << "ms" << std::endl;
                std::cout << "[Consumer] Message: " << msg.raw_message << std::endl;
                
                latencies_.push_back(latency);
                message_count_++;
                
                if (message_count_ % 100 == 0) {
                    std::cout << "[Consumer] Processed " << message_count_ 
                             << " messages, Current latency: " << latency << "ms" << std::endl;
                }
                
                if (message_count_ >= MAX_MESSAGES) {
                    printStatistics();
                    should_stop_.store(true, std::memory_order_release);
                    // Schedule close on the io_context thread (thread-safe)
                    net::post(ioc_, [self = shared_from_this()]() {
                        self->ws_.async_close(
                            websocket::close_code::normal,
                            beast::bind_front_handler(
                                &OKXWebSocketClient::on_close,
                                self));
                    });
                    break;
                }
            } else {
                // Buffer empty, yield to avoid busy waiting
                std::this_thread::yield();
            }
        }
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
        std::string msg = R"({"op":"subscribe","args":[{"channel":"books","instId":"BTC-USDT"}]})";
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
            
            // Parse with simdjson
            simdjson::dom::element doc;
            auto error = parser_.parse(message).get(doc);
            
            if (error) {
                std::cerr << "[Boost.Beast] Parse error: " << error << std::endl;
                buffer_.consume(buffer_.size());
                ws_.async_read(
                    buffer_,
                    beast::bind_front_handler(
                        &OKXWebSocketClient::on_read,
                        shared_from_this()));
                return;
            }
            
            // Handle pong messages
            std::string_view event;
            if (doc["event"].get(event) == simdjson::SUCCESS && event == "pong") {
                buffer_.consume(buffer_.size());
                ws_.async_read(
                    buffer_,
                    beast::bind_front_handler(
                        &OKXWebSocketClient::on_read,
                        shared_from_this()));
                return;
            }
            
            // Process data messages
            simdjson::dom::element data;
            if (doc["data"].get(data) == simdjson::SUCCESS) {
                simdjson::dom::array data_array;
                if (data.get_array().get(data_array) == simdjson::SUCCESS && data_array.size() > 0) {
                    simdjson::dom::element first_data;
                    if (data_array.at(0).get(first_data) == simdjson::SUCCESS) {
                        std::string_view ts_str;
                        if (first_data["ts"].get(ts_str) == simdjson::SUCCESS) {
                            long long message_ts = std::stoll(std::string(ts_str));
                            
                            // Create message data and push to ring buffer
                            MessageData msg_data;
                            msg_data.timestamp = message_ts;
                            msg_data.receive_time = receive_time;
                            msg_data.raw_message = message;
                            
                            // Try to push to ring buffer (non-blocking)
                            if (!message_buffer_.try_push(msg_data)) {
                                std::cerr << "[Boost.Beast] Warning: Ring buffer full, dropping message" << std::endl;
                            }
                        }
                    }
                }
            }
        } catch (const std::exception &e) {
            std::cerr << "[Boost.Beast] Error processing message: " << e.what() << std::endl;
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

