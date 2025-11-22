#include <libusockets.h>
#include <nlohmann/json.hpp>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>
#include <thread>
#include <openssl/ssl.h>
#include <openssl/err.h>

using json = nlohmann::json;
using namespace std::chrono;

// uSockets SSL flag: 0 = non-SSL, 1 = SSL
#define US_SSL 1

// SSL Info Callback to inject SNI
void ssl_info_callback(const SSL *ssl, int where, int ret) {
    if (where & SSL_CB_HANDSHAKE_START) {
        // We need to cast away constness to modify the SSL object
        SSL *non_const_ssl = const_cast<SSL*>(ssl);
        SSL_set_tlsext_host_name(non_const_ssl, "ws.okx.com");
    }
}

// Forward declaration
class OKXWebSocketClient;

// Socket extension - following echo_server.c pattern
struct client_socket_ext {
    OKXWebSocketClient* client_ptr;
    char* backpressure;
    int backpressure_length;
};

class OKXWebSocketClient {
private:
    us_loop_t *loop_;
    us_socket_context_t *context_;
    us_socket_t *socket_;
    std::vector<long long> latencies;
    int message_count = 0;
    static constexpr int MAX_MESSAGES = 1000;
    std::string recv_buffer;
    bool connected = false;
    bool upgrade_sent = false;
    
    static const char* get_upgrade_request() {
        static const char* request = 
            "GET /ws/v5/public HTTP/1.1\r\n"
            "Host: ws.okx.com\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "User-Agent: uWebSockets Client\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
            "Sec-WebSocket-Version: 13\r\n"
            "\r\n";
        return request;
    }
    
    long long getCurrentTimestamp() {
        return duration_cast<milliseconds>(
            system_clock::now().time_since_epoch()
        ).count();
    }
    
    // Generate random WebSocket key for handshake
    static std::string generateWebSocketKey() {
        // Use a fixed key for now (proper implementation would generate random and base64 encode)
        return "dGhlIHNhbXBsZSBub25jZQ==";
    }
    
    // Create WebSocket frame (client must mask)
    std::string createWebSocketFrame(const std::string& payload) {
        std::string frame;
        size_t payload_len = payload.length();
        
        // First byte: FIN + opcode (0x81 = FIN + text frame)
        frame.push_back(0x81);
        
        // Mask bit + payload length
        if (payload_len < 126) {
            frame.push_back(0x80 | payload_len);
        } else if (payload_len < 65536) {
            frame.push_back(0x80 | 126);
            frame.push_back((payload_len >> 8) & 0xFF);
            frame.push_back(payload_len & 0xFF);
        } else {
            frame.push_back(0x80 | 127);
            for (int i = 7; i >= 0; i--) {
                frame.push_back((payload_len >> (8 * i)) & 0xFF);
            }
        }
        
        // Masking key (4 random bytes)
        unsigned char mask[4];
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<> dis(0, 255);
        for (int i = 0; i < 4; i++) {
            mask[i] = dis(gen);
            frame.push_back(mask[i]);
        }
        
        // Masked payload
        for (size_t i = 0; i < payload_len; i++) {
            frame.push_back(payload[i] ^ mask[i % 4]);
        }
        
        return frame;
    }
    
    // Parse WebSocket frame (server frames are NOT masked)
    std::string parseWebSocketFrame(const char* data, size_t length, size_t& consumed) {
        if (length < 2) {
            consumed = 0;
            return "";
        }
        
        unsigned char byte1 = data[0];
        unsigned char byte2 = data[1];
        
        unsigned char opcode = byte1 & 0x0F;
        bool masked = (byte2 & 0x80) != 0;
        uint64_t payload_len = byte2 & 0x7F;
        
        size_t header_len = 2;
        
        if (payload_len == 126) {
            if (length < 4) {
                consumed = 0;
                return "";
            }
            payload_len = ((unsigned char)data[2] << 8) | (unsigned char)data[3];
            header_len = 4;
        } else if (payload_len == 127) {
            if (length < 10) {
                consumed = 0;
                return "";
            }
            payload_len = 0;
            for (int i = 0; i < 8; i++) {
                payload_len = (payload_len << 8) | (unsigned char)data[2 + i];
            }
            header_len = 10;
        }
        
        if (masked) {
            header_len += 4;
        }
        
        if (length < header_len + payload_len) {
            consumed = 0;
            return "";
        }
        
        consumed = header_len + payload_len;
        
        if (opcode == 0x8) {  // Close frame
            return "";
        }
        
        if (opcode == 0x1 || opcode == 0x2) {  // Text or binary
            const char* payload_start = data + header_len;
            return std::string(payload_start, payload_len);
        }
        
        return "";
    }
    
    static us_socket_t* on_socket_open(us_socket_t *s, int is_client, char *ip, int ip_length) {
        std::cout << "[DEBUG] on_socket_open called" << std::endl;
        std::cout << "  - is_client: " << is_client << std::endl;
        if (ip && ip_length > 0) {
            std::cout << "  - IP: " << std::string(ip, ip_length) << std::endl;
        }
        // Following echo_server.c pattern - extension is the struct itself
        struct client_socket_ext *ext = (struct client_socket_ext *) us_socket_ext(US_SSL, s);
        std::cout << "  - Extension pointer: " << (void*)ext << std::endl;
        
        if (!ext) {
            std::cerr << "[ERROR] Extension is null!" << std::endl;
            return us_socket_close(US_SSL, s, 0, nullptr);
        }
        
        // Initialize extension following echo_server pattern
        ext->backpressure = nullptr;
        ext->backpressure_length = 0;
        
        OKXWebSocketClient *client = ext->client_ptr;
        std::cout << "  - Client pointer: " << (void*)client << std::endl;
        
        if (!client) {
            std::cerr << "[ERROR] Client pointer is null in extension!" << std::endl;
            return us_socket_close(US_SSL, s, 0, nullptr);
        }
        
        std::cout << "[DEBUG] Client state:" << std::endl;
        std::cout << "  - connected: " << client->connected << std::endl;
        std::cout << "  - upgrade_sent: " << client->upgrade_sent << std::endl;
        
        // Check if socket is established
        int is_established = us_socket_is_established(US_SSL, s);
        std::cout << "[DEBUG] Socket established: " << is_established << std::endl;
        
        if (!is_established) {
            std::cout << "[INFO] Socket not yet established, waiting..." << std::endl;
            return s;
        }
        
        std::cout << "[DEBUG] SSL handshake complete, sending upgrade request..." << std::endl;
        
        const char* upgrade_request = OKXWebSocketClient::get_upgrade_request();
        int request_len = strlen(upgrade_request);
        std::cout << "[DEBUG] Upgrade request length: " << request_len << " bytes" << std::endl;
        
        // Try to write - following echo_server pattern
        int written = us_socket_write(US_SSL, s, upgrade_request, request_len, 0);
        std::cout << "[DEBUG] us_socket_write returned: " << written << " of " << request_len << std::endl;
        
        if (written == request_len) {
            client->upgrade_sent = true;
            std::cout << "[SUCCESS] Upgrade request sent completely" << std::endl;
        } else if (written > 0) {
            // Partial write - buffer the remainder
            std::cout << "[INFO] Partial write: " << written << " of " << request_len << ", buffering remainder" << std::endl;
            ext->backpressure_length = request_len - written;
            ext->backpressure = (char*)malloc(ext->backpressure_length);
            memcpy(ext->backpressure, upgrade_request + written, ext->backpressure_length);
            client->upgrade_sent = false;
        } else if (written == 0) {
            // Backpressured - buffer entire request
            std::cout << "[INFO] Write backpressured (returned 0), buffering entire request" << std::endl;
            ext->backpressure_length = request_len;
            ext->backpressure = (char*)malloc(ext->backpressure_length);
            memcpy(ext->backpressure, upgrade_request, ext->backpressure_length);
            client->upgrade_sent = false;
        } else {
            std::cerr << "[ERROR] Write failed: " << written << std::endl;
            client->upgrade_sent = false;
        }
        
        // Set timeout like echo_server does
        us_socket_timeout(US_SSL, s, 30);
        return s;
    }
    
    static us_socket_t* on_socket_connect_error(us_socket_t *s, int code) {
        std::cerr << "[ERROR] on_socket_connect_error called, code: " << code << std::endl;
        
        struct client_socket_ext *ext = (struct client_socket_ext *) us_socket_ext(US_SSL, s);
        if (!ext) {
            std::cerr << "[ERROR] Extension is null in connect_error!" << std::endl;
            return s;
        }
        
        OKXWebSocketClient *client = ext->client_ptr;
        std::cerr << "  - Client pointer: " << (void*)client << std::endl;
        
        if (client) {
            std::cerr << "  - Client state:" << std::endl;
            std::cerr << "    * connected: " << client->connected << std::endl;
            std::cerr << "    * upgrade_sent: " << client->upgrade_sent << std::endl;
            std::cerr << "  - Waking up loop due to connection error" << std::endl;
            if (client->loop_) {
                us_wakeup_loop(client->loop_);
            } else {
                std::cerr << "  - ERROR: Loop pointer is null!" << std::endl;
            }
        } else {
            std::cerr << "[WARN] Client pointer is null in error handler" << std::endl;
        }
        return s;
    }
    
    static us_socket_t* on_socket_data(us_socket_t *s, char *data, int length) {
        // Following echo_server.c pattern
        struct client_socket_ext *ext = (struct client_socket_ext *) us_socket_ext(US_SSL, s);
        if (!ext) {
            std::cerr << "[ERROR] Extension is null in on_socket_data!" << std::endl;
            return s;
        }
        
        OKXWebSocketClient *client = ext->client_ptr;
 
        if (!client) {
            std::cerr << "[ERROR] Client pointer is null in on_socket_data!" << std::endl;
            return s;
        }
        
        if (!client->connected) {
            std::cout << "[DEBUG] Processing handshake response..." << std::endl;
            client->recv_buffer.append(data, length);
            std::cout << "  - recv_buffer size after: " << client->recv_buffer.length() << std::endl;
            
            // Print first bytes of received data
            size_t print_len = length < 200 ? length : 200;
            std::cout << "  - First " << print_len << " bytes (hex): ";
            for (size_t i = 0; i < print_len && i < (size_t)length; i++) {
                printf("%02x ", (unsigned char)data[i]);
            }
            std::cout << std::endl;
            std::cout << "  - First " << print_len << " bytes (text): " << std::string(data, print_len) << std::endl;
            
            if (client->recv_buffer.length() < 500) {
                std::cout << "  - Full buffer content so far (" << client->recv_buffer.length() << " bytes):" << std::endl;
                std::cout << client->recv_buffer << std::endl;
            }
            
            bool has_101 = client->recv_buffer.find("101 Switching Protocols") != std::string::npos;
        bool has_upgrade = (client->recv_buffer.find("Upgrade") != std::string::npos) || 
                          (client->recv_buffer.find("upgrade") != std::string::npos);
        bool has_end_of_headers = client->recv_buffer.find("\r\n\r\n") != std::string::npos;
        
        std::cout << "  - Contains '101 Switching Protocols': " << has_101 << std::endl;
        std::cout << "  - Contains 'Upgrade'/'upgrade': " << has_upgrade << std::endl;
        std::cout << "  - Contains end of headers: " << has_end_of_headers << std::endl;
        
        if (has_101 && has_upgrade && has_end_of_headers) {
                std::cout << "[SUCCESS] WebSocket handshake response detected!" << std::endl;
                client->connected = true;
                client->recv_buffer.clear();
                
                std::cout << "[INFO] WebSocket handshake complete" << std::endl;
                std::cout << "[INFO] Connected to OKX WebSocket" << std::endl;
                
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
                std::cout << "[DEBUG] Creating subscription message: " << msg << std::endl;
                std::string frame = client->createWebSocketFrame(msg);
                std::cout << "[DEBUG] WebSocket frame created, size: " << frame.length() << " bytes" << std::endl;
                
                int sub_written = us_socket_write(US_SSL, s, frame.c_str(), frame.length(), 0);
                std::cout << "[DEBUG] Subscription write result: " << sub_written << " of " << frame.length() << std::endl;
                if (sub_written == (int)frame.length()) {
                    std::cout << "[SUCCESS] Subscribed to BTC-USDT books" << std::endl;
                } else {
                    std::cerr << "[WARN] Subscription message partially sent: " << sub_written << " of " << frame.length() << std::endl;
                }
            } else {
                // std::cout << "[DEBUG] Handshake response not complete yet, waiting for more data..." << std::endl;
            }
            return s;
        }
        
        // std::cout << "[DEBUG] Processing WebSocket frame data..." << std::endl;
        
        client->recv_buffer.append(data, length);
        
        size_t offset = 0;
        while (offset < client->recv_buffer.length()) {
            size_t consumed = 0;
            std::string payload = client->parseWebSocketFrame(
                client->recv_buffer.data() + offset,
                client->recv_buffer.length() - offset,
                consumed);
            
            if (consumed == 0) {
                if (offset > 0) {
                    client->recv_buffer = client->recv_buffer.substr(offset);
                }
                break;
            }
            
            offset += consumed;
            
            if (!payload.empty()) {
                auto receive_time = client->getCurrentTimestamp();
                
                try {
                    auto j = json::parse(payload);
                    
                    if (j.contains("event") && j["event"] == "pong") {
                        continue;
                    }
                    
                    if (j.contains("data") && j["data"].is_array() && !j["data"].empty()) {
                        auto msg_data = j["data"][0];
                        
                        if (msg_data.contains("ts")) {
                            long long message_ts = std::stoll(msg_data["ts"].get<std::string>());
                            long long latency = receive_time - message_ts;
                            
                            client->latencies.push_back(latency);
                            client->message_count++;
                            
                            if (client->message_count % 100 == 0) {
                                std::cout << "[uSockets] Processed " << client->message_count 
                                         << " messages, Current latency: " << latency << "ms" << std::endl;
                            }
                            
                            if (client->message_count >= MAX_MESSAGES) {
                                client->printStatistics();
                                us_socket_close(US_SSL, s, 0, nullptr);
                                return s;
                            }
                        }
                    }
                } catch (const std::exception &e) {
                    std::cerr << "[uSockets] Error parsing message: " << e.what() << std::endl;
                }
            }
        }
        
        if (offset > 0 && offset >= client->recv_buffer.length()) {
            client->recv_buffer.clear();
        }
        
        return s;
    }
    
    static us_socket_t* on_socket_writable(us_socket_t *s) {
        std::cout << "[DEBUG] on_socket_writable called" << std::endl;
        
        // Following echo_server.c pattern
        struct client_socket_ext *ext = (struct client_socket_ext *) us_socket_ext(US_SSL, s);
        
        if (!ext) {
            std::cerr << "[ERROR] Extension is null in writable!" << std::endl;
            return s;
        }
        
        OKXWebSocketClient *client = ext->client_ptr;
        if (!client) {
            std::cerr << "[ERROR] Client pointer is null!" << std::endl;
            return s;
        }
        
        // If we have backpressure, continue writing it
        if (ext->backpressure && ext->backpressure_length > 0) {
            std::cout << "[DEBUG] Writing backpressure: " << ext->backpressure_length << " bytes" << std::endl;
            int written = us_socket_write(US_SSL, s, ext->backpressure, ext->backpressure_length, 0);
            std::cout << "[DEBUG] Backpressure write result: " << written << " of " << ext->backpressure_length << std::endl;
            
            if (written == ext->backpressure_length) {
                // All written
                free(ext->backpressure);
                ext->backpressure = nullptr;
                ext->backpressure_length = 0;
                if (!client->upgrade_sent) {
                    client->upgrade_sent = true;
                    std::cout << "[SUCCESS] Upgrade request completed via writable callback!" << std::endl;
                }
            } else if (written > 0) {
                // Partial write - keep remainder
                char *new_buffer = (char *) malloc(ext->backpressure_length - written);
                memcpy(new_buffer, ext->backpressure + written, ext->backpressure_length - written);
                free(ext->backpressure);
                ext->backpressure = new_buffer;
                ext->backpressure_length -= written;
                std::cout << "[INFO] Partial backpressure write, remaining: " << ext->backpressure_length << std::endl;
            } else {
                std::cout << "[INFO] Backpressure write returned " << written << ", will retry" << std::endl;
            }
        } else if (!client->upgrade_sent) {
            // No backpressure but upgrade not sent - try sending now
            std::cout << "[DEBUG] No backpressure, attempting to send upgrade request..." << std::endl;
            const char* upgrade_request = OKXWebSocketClient::get_upgrade_request();
            int request_len = strlen(upgrade_request);
            int written = us_socket_write(US_SSL, s, upgrade_request, request_len, 0);
            
            if (written == request_len) {
                client->upgrade_sent = true;
                std::cout << "[SUCCESS] Upgrade request sent via writable callback!" << std::endl;
            } else if (written > 0) {
                // Buffer remainder
                ext->backpressure_length = request_len - written;
                ext->backpressure = (char*)malloc(ext->backpressure_length);
                memcpy(ext->backpressure, upgrade_request + written, ext->backpressure_length);
                std::cout << "[INFO] Partial write, buffered " << ext->backpressure_length << " bytes" << std::endl;
            }
        }
        
        // Reset timeout like echo_server
        us_socket_timeout(US_SSL, s, 30);
        
        return s;
    }
    
    static us_socket_t* on_socket_close(us_socket_t *s, int code, void *reason) {
        std::cout << "[DEBUG] ===== on_socket_close called =====" << std::endl;
        std::cout << "  - Close code: " << code << " (0=normal, <0=error)" << std::endl;
        std::cout << "  - Socket pointer: " << (void*)s << std::endl;
        if (reason) {
            std::cout << "  - Reason: " << (const char*)reason << std::endl;
        } else {
            std::cout << "  - Reason: nullptr" << std::endl;
        }
        
        // Check if socket is still established
        int still_established = us_socket_is_established(US_SSL, s);
        std::cout << "  - Socket still established: " << still_established << std::endl;
        
        void* ext_ptr = us_socket_ext(US_SSL, s);
        std::cout << "  - Extension pointer: " << ext_ptr << std::endl;
        if (!ext_ptr) {
            std::cerr << "[ERROR] Extension pointer is null!" << std::endl;
            return s;
        }
        
        OKXWebSocketClient *client = *((OKXWebSocketClient**)ext_ptr);
        std::cout << "  - Client pointer: " << (void*)client << std::endl;
        
        if (client) {
            std::cout << "  - Client state at close:" << std::endl;
            std::cout << "    * connected: " << client->connected << std::endl;
            std::cout << "    * upgrade_sent: " << client->upgrade_sent << std::endl;
            std::cout << "    * recv_buffer size: " << client->recv_buffer.length() << std::endl;
            std::cout << "    * message_count: " << client->message_count << std::endl;
            
            if (!client->connected) {
                std::cout << "[WARN] Connection closed before WebSocket handshake completed!" << std::endl;
                std::cout << "  - This suggests the server closed the connection" << std::endl;
                std::cout << "  - Possible reasons:" << std::endl;
                std::cout << "    1. SSL handshake failed" << std::endl;
                std::cout << "    2. Server rejected connection" << std::endl;
                std::cout << "    3. Timeout waiting for upgrade request" << std::endl;
                if (client->recv_buffer.length() > 0) {
                    size_t print_len = client->recv_buffer.length() < 500 ? client->recv_buffer.length() : 500;
                    std::cout << "  - Last received data (" << print_len << " bytes):" << std::endl;
                    std::cout << client->recv_buffer.substr(0, print_len) << std::endl;
                } else {
                    std::cout << "  - No data received before close" << std::endl;
                }
            } else {
                std::cout << "[INFO] Connection closed after handshake" << std::endl;
            }
            
            if (client->loop_) {
                std::cout << "  - Waking up event loop" << std::endl;
                us_wakeup_loop(client->loop_);
            } else {
                std::cerr << "  - ERROR: Loop pointer is null!" << std::endl;
            }
        } else {
            std::cerr << "[WARN] Client pointer is null in close handler" << std::endl;
        }
        std::cout << "[DEBUG] ===== on_socket_close returning =====" << std::endl;
        return s;
    }
    
    static us_socket_t* on_socket_timeout(us_socket_t *s) {
        return s;
    }
    
    static us_socket_t* on_socket_end(us_socket_t *s) {
        us_socket_shutdown(US_SSL, s);
        return us_socket_close(US_SSL, s, 0, nullptr);
    }
    
    static void on_wakeup(us_loop_t *loop) {
    }
    
    static void on_pre(us_loop_t *loop) {
    }
    
    static void on_post(us_loop_t *loop) {
    }
    
public:
    void run() {
        std::cout << "[DEBUG] ===== Starting run() =====" << std::endl;
        
        std::cout << "[DEBUG] Creating event loop..." << std::endl;
        loop_ = us_create_loop(nullptr, on_wakeup, on_pre, on_post, 0);
        if (!loop_) {
            std::cerr << "[ERROR] Failed to create event loop!" << std::endl;
            return;
        }
        std::cout << "[DEBUG] Event loop created: " << (void*)loop_ << std::endl;
        
        std::cout << "[DEBUG] Creating SSL socket context..." << std::endl;
        us_socket_context_options_t options = {};
        options.key_file_name = nullptr;
        options.cert_file_name = nullptr;
        options.passphrase = nullptr;
        options.dh_params_file_name = nullptr;
        options.ca_file_name = nullptr;
        options.ssl_ciphers = nullptr;
        options.ssl_prefer_low_memory_usage = 0;
        std::cout << "[DEBUG] SSL context options configured (all nullptr for client)" << std::endl;
        
        // Use sizeof(client_socket_ext) for context extension size
        context_ = us_create_socket_context(US_SSL, loop_, sizeof(struct client_socket_ext), options);
        if (!context_) {
            std::cerr << "[ERROR] Failed to create SSL socket context!" << std::endl;
            return;
        }
        std::cout << "[DEBUG] SSL socket context created: " << (void*)context_ << std::endl;
    
    // Disable SSL verification on the context
    void* native_context = us_socket_context_get_native_handle(US_SSL, context_);
    if (native_context) {
        std::cout << "[DEBUG] Got native context handle, disabling SSL verification..." << std::endl;
        SSL_CTX* ssl_ctx = (SSL_CTX*)native_context;
        SSL_CTX_set_verify(ssl_ctx, SSL_VERIFY_NONE, nullptr);
        
        // Set info callback to inject SNI
        SSL_CTX_set_info_callback(ssl_ctx, ssl_info_callback);
    } else {
        std::cerr << "[WARN] Failed to get native context handle!" << std::endl;
    }

    std::cout << "[DEBUG] Registering callbacks..." << std::endl;
        us_socket_context_on_open(US_SSL, context_, on_socket_open);
        std::cout << "  - on_open registered" << std::endl;
        us_socket_context_on_data(US_SSL, context_, on_socket_data);
        std::cout << "  - on_data registered" << std::endl;
        us_socket_context_on_writable(US_SSL, context_, on_socket_writable);
        std::cout << "  - on_writable registered" << std::endl;
        us_socket_context_on_close(US_SSL, context_, on_socket_close);
        std::cout << "  - on_close registered" << std::endl;
        us_socket_context_on_timeout(US_SSL, context_, on_socket_timeout);
        std::cout << "  - on_timeout registered" << std::endl;
        us_socket_context_on_end(US_SSL, context_, on_socket_end);
        std::cout << "  - on_end registered" << std::endl;
        us_socket_context_on_connect_error(US_SSL, context_, on_socket_connect_error);
        std::cout << "  - on_connect_error registered" << std::endl;
        
        std::cout << "[DEBUG] Initiating connection to ws.okx.com:443..." << std::endl;
        std::cout << "  - SSL flag: " << US_SSL << std::endl;
        std::cout << "  - Context: " << (void*)context_ << std::endl;
        std::cout << "  - Host: ws.okx.com" << std::endl;
        std::cout << "  - Port: 443" << std::endl;
        std::cout << "  - Extension size: " << sizeof(struct client_socket_ext) << " bytes" << std::endl;
        
        // Use sizeof(client_socket_ext) for extension size, following echo_server pattern
        socket_ = us_socket_context_connect(US_SSL, context_, "ws.okx.com", 443, nullptr, 0, sizeof(struct client_socket_ext));
        
        if (!socket_) {
            std::cerr << "[ERROR] us_socket_context_connect returned nullptr!" << std::endl;
            std::cerr << "[ERROR] Failed to initiate connection" << std::endl;
            return;
        }
        std::cout << "[DEBUG] Connection initiated, socket created: " << (void*)socket_ << std::endl;
        
        std::cout << "[DEBUG] Setting client pointer in socket extension..." << std::endl;
        struct client_socket_ext *ext = (struct client_socket_ext *) us_socket_ext(US_SSL, socket_);
        if (ext) {
            ext->client_ptr = this;
            ext->backpressure = nullptr;
            ext->backpressure_length = 0;
            std::cout << "  - Extension pointer: " << (void*)ext << std::endl;
            std::cout << "  - This pointer: " << (void*)this << std::endl;
            std::cout << "  - Client pointer set in extension" << std::endl;
            
            // Verify the pointer was set correctly
            if (ext->client_ptr == this) {
                std::cout << "[DEBUG] Verified: Client pointer correctly set in extension" << std::endl;
            } else {
                std::cerr << "[ERROR] Verification failed! Expected " << (void*)this << " got " << (void*)ext->client_ptr << std::endl;
            }
        } else {
            std::cerr << "[ERROR] Failed to get extension!" << std::endl;
            return;
        }
        
        int is_established = us_socket_is_established(US_SSL, socket_);
        std::cout << "[DEBUG] Socket established status: " << is_established << std::endl;
        std::cout << "[INFO] Socket created, waiting for connection events..." << std::endl;
        
        std::cout << "[DEBUG] Starting event loop..." << std::endl;
        us_loop_run(loop_);
        std::cout << "[DEBUG] Event loop exited" << std::endl;
        
        std::cout << "[DEBUG] Cleaning up..." << std::endl;
        us_socket_context_free(US_SSL, context_);
        us_loop_free(loop_);
        std::cout << "[DEBUG] Cleanup complete" << std::endl;
    }
    
    void printStatistics() {
        if (latencies.empty()) {
            std::cout << "\n[uSockets] No latency data collected" << std::endl;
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
        std::cout << "       uSockets Performance" << std::endl;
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
    std::cout << "Starting OKX WebSocket Client (uSockets)..." << std::endl;
    std::cout << "Collecting 1000 messages for latency analysis..." << std::endl;
    
    OKXWebSocketClient client;
    client.run();
    
    return 0;
}
