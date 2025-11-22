# JSON Parser Benchmark Results

## Overview
We benchmarked four popular C++ JSON libraries parsing a sample `book_ticker` message from OKX.
The benchmark measured the time taken to parse the JSON string and access a nested value (`data[0].ts`) 1,000,000 times.

## Results

| Parser | Total Time (s) | Throughput (ops/sec) | Relative Speed |
| :--- | :--- | :--- | :--- |
| **simdjson** | 0.284 | **3,520,590** | 1.0x (Fastest) |
| **RapidJSON** | 0.860 | 1,162,230 | ~3.0x slower |
| **Boost.JSON** | 1.124 | 889,316 | ~4.0x slower |
| **nlohmann::json** | 3.716 | 269,134 | ~13.1x slower |

## Methodology
- **Hardware**: Linux Environment
- **Compiler**: g++ (C++17) with `-O3 -DNDEBUG`
- **Iterations**: 1,000,000
- **Data**: 138-byte JSON string
  ```json
  {"code":"0","msg":"","data":[{"asks":[["83907.1","0.43492597","0","10"]],"bids": [["83907","0.05154507","0","5"]],"ts": "1763785482100"}]}
  ```

## Conclusion
- **simdjson** is significantly faster than the others, achieving over 3.5 million parses per second.
- **RapidJSON** and **Boost.JSON** offer good performance, with RapidJSON being slightly faster in this test.
- **nlohmann::json** is the slowest but offers the most user-friendly API.

## Recommendation
For high-frequency trading (HFT) or latency-sensitive applications like the OKX WebSocket client, **simdjson** is the best choice for parsing incoming messages.
