# WebSocket Speed Comparison: uWebSockets vs Boost.Beast

This project compares the performance of two popular C++ WebSocket libraries:
- **uWebSockets** - High-performance WebSocket library
- **Boost.Beast** - Part of the Boost C++ Libraries

## Test Methodology

Both clients connect to OKX's WebSocket API and subscribe to BTC-USDT order book updates. 

**Latency Calculation:**
```
Latency = Receive Time - Message Timestamp
```

Where:
- `Receive Time`: System time when the message is received
- `Message Timestamp`: Timestamp embedded in the OKX message (from the `ts` field)

Each client collects 1000 messages and calculates:
- Average latency
- Min/Max latency
- Median latency
- P95 (95th percentile) latency
- P99 (99th percentile) latency

## Prerequisites

### macOS (using Homebrew)

```bash
# Install dependencies
brew install boost openssl cmake nlohmann-json

# Install uWebSockets
git clone https://github.com/uNetworking/uWebSockets.git
cd uWebSockets
# Note: uWebSockets is header-only, just need to install uSockets
git clone https://github.com/uNetworking/uSockets.git
cd uSockets
make
sudo make install
cd ../..
```

### Linux (Ubuntu/Debian)

```bash
# Install dependencies
sudo apt update
sudo apt install -y build-essential cmake libboost-all-dev libssl-dev nlohmann-json3-dev zlib1g-dev

# Install uWebSockets
git clone https://github.com/uNetworking/uWebSockets.git
cd uWebSockets
git clone https://github.com/uNetworking/uSockets.git
cd uSockets
make
sudo make install
cd ../..
```

## Building

```bash
# Create build directory
mkdir build
cd build

# Configure and build
cmake ..
make

# This will create two executables:
# - uweb_client (uWebSockets implementation)
# - beast_client (Boost.Beast implementation)
```

## Running the Tests

### Test uWebSockets

```bash
./uweb_client
```

### Test Boost.Beast

```bash
./beast_client
```

## Expected Output

Each client will display:
- Connection status
- Progress updates every 100 messages
- Final statistics including average, min, max, median, P95, and P99 latencies

Example output:
```
========================================
       uWebSockets Performance
========================================
Total messages: 1000
Average latency: 45.23 ms
Min latency: 12 ms
Max latency: 203 ms
Median latency: 38 ms
P95 latency: 89 ms
P99 latency: 156 ms
========================================
```

## Performance Considerations

- **uWebSockets**: Generally known for lower latency and higher throughput
- **Boost.Beast**: More portable and easier to integrate with existing Boost code
- Network conditions and system load can affect results
- Run tests multiple times for more reliable averages

## API Details

**OKX WebSocket Endpoint:** `wss://ws.okx.com:8443/ws/v5/public`

**Subscription Message:**
```json
{
  "op": "subscribe",
  "args": [{
    "channel": "books",
    "instId": "BTC-USDT"
  }]
}
```

**Message Format:**
```json
{
  "data": [{
    "ts": "1234567890123",
    "asks": [...],
    "bids": [...]
  }]
}
```

## Troubleshooting

### uWebSockets not found
Make sure uSockets is properly installed. You may need to manually copy headers and libraries:
```bash
sudo cp uSockets/*.h /usr/local/include/
sudo cp uSockets/*.a /usr/local/lib/
```

### SSL errors
Ensure OpenSSL is properly installed and linked.

### Connection issues
Check your network connection and firewall settings. OKX may have rate limits.

## License

This is a demonstration project for performance comparison purposes.

