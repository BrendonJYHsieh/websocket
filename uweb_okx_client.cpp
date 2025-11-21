#include <iostream>
#include <string>
#include <chrono>
#include <vector>
#include <algorithm>
#include <thread>
#include <atomic>
#include <App.h>
#include <nlohmann/json.hpp>

using json = nlohmann::json;
using namespace std::chrono;

struct EmptyUserData {};

class OKXWebSocketClient {
private:
    std::vector<long long> latencies;
    std::atomic<int> message_count{0};
    std::atomic<bool> running{true};
    static constexpr int MAX_MESSAGES = 1000;
    
    long long getCurrentTimestamp() {
        return duration_cast<milliseconds>(
            system_clock::now().time_since_epoch()
        ).count();
    }
    
public:
    void run() {
        uWS::App::WebSocketBehavior<EmptyUserData> behavior;
        behavior.compression = uWS::DISABLED;
        behavior.maxPayloadLength = 16 * 1024 * 1024;
        behavior.idleTimeout = 60;
        
        behavior.open = [this](auto *ws) {
            std::cout << "[uWebSockets] Connected to OKX WebSocket" << std::endl;
            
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
            ws->send(msg, uWS::OpCode::TEXT);
            std::cout << "[uWebSockets] Subscribed to BTC-USDT books" << std::endl;
        };
        
        behavior.message = [this](auto *ws, std::string_view message, uWS::OpCode opCode) {
            auto receive_time = getCurrentTimestamp();
            
            try {
                auto j = json::parse(message);
                
                // Handle pong messages
                if (j.contains("event") && j["event"] == "pong") {
                    return;
                }
                
                // Process data messages
                if (j.contains("data") && j["data"].is_array() && !j["data"].empty()) {
                    auto data = j["data"][0];
                    
                    if (data.contains("ts")) {
                        long long message_ts = std::stoll(data["ts"].get<std::string>());
                        long long latency = receive_time - message_ts;
                        
                        latencies.push_back(latency);
                        message_count++;
                        
                        if (message_count % 100 == 0) {
                            std::cout << "[uWebSockets] Processed " << message_count 
                                     << " messages, Current latency: " << latency << "ms" << std::endl;
                        }
                        
                        if (message_count >= MAX_MESSAGES) {
                            printStatistics();
                            running = false;
                            ws->close();
                        }
                    }
                }
            } catch (const std::exception &e) {
                std::cerr << "[uWebSockets] Error parsing message: " << e.what() << std::endl;
            }
        };
        
        behavior.close = [this](auto *ws, int code, std::string_view message) {
            std::cout << "[uWebSockets] Connection closed. Code: " << code << std::endl;
            running = false;
        };
        
        // Note: uWebSockets is primarily a server library and doesn't have a simple client API
        // This is a placeholder - the actual client connection would need to be implemented
        // using uSockets directly or a different library
        std::cerr << "[uWebSockets] Client connections are not directly supported by uWebSockets." << std::endl;
        std::cerr << "[uWebSockets] This would require using uSockets directly for client connections." << std::endl;
        
        std::cout << "[uWebSockets] Event loop stopped" << std::endl;
    }
    
    void printStatistics() {
        if (latencies.empty()) {
            std::cout << "\n[uWebSockets] No latency data collected" << std::endl;
            return;
        }
        
        std::sort(latencies.begin(), latencies.end());
        
        double sum = 0;
        for (auto lat : latencies) {
            sum += lat;
        }
        double avg = sum / latencies.size();
        
        long long min_latency = latencies.front();
        long long max_latency = latencies.back();
        long long median = latencies[latencies.size() / 2];
        long long p95 = latencies[static_cast<size_t>(latencies.size() * 0.95)];
        long long p99 = latencies[static_cast<size_t>(latencies.size() * 0.99)];
        
        std::cout << "\n========================================" << std::endl;
        std::cout << "       uWebSockets Performance" << std::endl;
        std::cout << "========================================" << std::endl;
        std::cout << "Total messages: " << latencies.size() << std::endl;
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
    std::cout << "Starting OKX WebSocket Client (uWebSockets)..." << std::endl;
    std::cout << "Collecting 1000 messages for latency analysis..." << std::endl;
    
    OKXWebSocketClient client;
    client.run();
    
    return 0;
}

