# Installation Guide

## Quick Start for macOS

```bash
# 1. Install Homebrew dependencies
brew install boost openssl cmake nlohmann-json

# 2. Install uWebSockets and uSockets
cd /tmp
git clone https://github.com/uNetworking/uSockets.git
cd uSockets
WITH_OPENSSL=1 make
sudo make install

# Copy headers for uWebSockets (header-only)
cd ..
git clone https://github.com/uNetworking/uWebSockets.git
sudo cp -r uWebSockets/src/* /usr/local/include/

# 3. Return to project and build
cd /Users/chunyao/AsterQuant/websocket
./build.sh

# 4. Run comparison
./run_comparison.sh
```

## Detailed Installation Steps

### Step 1: Install System Dependencies

**macOS:**
```bash
brew install boost openssl cmake nlohmann-json
```

**Linux (Ubuntu/Debian):**
```bash
sudo apt update
sudo apt install -y build-essential cmake libboost-all-dev \
                     libssl-dev nlohmann-json3-dev zlib1g-dev
```

### Step 2: Install uSockets (required for uWebSockets)

```bash
cd /tmp
git clone https://github.com/uNetworking/uSockets.git
cd uSockets

# Build with OpenSSL support
WITH_OPENSSL=1 make

# Install (requires sudo)
sudo make install

# On macOS, you might also need to:
sudo cp *.h /usr/local/include/
sudo cp *.a /usr/local/lib/
```

### Step 3: Install uWebSockets (header-only)

```bash
cd /tmp
git clone https://github.com/uNetworking/uWebSockets.git

# Copy headers to system include directory
sudo cp -r uWebSockets/src/* /usr/local/include/
```

Alternatively, on macOS:
```bash
brew install uwebsockets
```

### Step 4: Build the Project

Navigate back to the project directory:
```bash
cd /Users/chunyao/AsterQuant/websocket
./build.sh
```

Or manually:
```bash
mkdir build
cd build
cmake ..
make -j$(nproc)
```

### Step 5: Run the Tests

```bash
# Run both tests in sequence
./run_comparison.sh

# Or run individually
./build/uweb_client
./build/beast_client
```

## Troubleshooting

### Issue: "uSockets not found"

**Solution:** Make sure uSockets is properly installed and libraries are in the correct path:
```bash
# Check if library exists
ls /usr/local/lib/libuSockets.a

# If not, reinstall uSockets
cd /tmp/uSockets
sudo make clean
WITH_OPENSSL=1 make
sudo make install
```

### Issue: "App.h not found"

**Solution:** uWebSockets headers are not in the include path:
```bash
sudo cp -r /tmp/uWebSockets/src/* /usr/local/include/
```

### Issue: "nlohmann/json.hpp not found"

**Solution:**
- **macOS:** `brew install nlohmann-json`
- **Linux:** `sudo apt install nlohmann-json3-dev`

Or install manually:
```bash
cd /tmp
git clone https://github.com/nlohmann/json.git
sudo cp -r json/include/nlohmann /usr/local/include/
```

### Issue: Boost libraries not found

**Solution:**
- **macOS:** `brew install boost`
- **Linux:** `sudo apt install libboost-all-dev`

### Issue: OpenSSL errors

**Solution on macOS:**
```bash
brew install openssl
# Add to CMakeLists.txt if needed:
# set(OPENSSL_ROOT_DIR /usr/local/opt/openssl)
```

**Solution on Linux:**
```bash
sudo apt install libssl-dev
```

### Issue: Permission denied when running scripts

**Solution:**
```bash
chmod +x build.sh run_comparison.sh
```

## Verifying Installation

After installation, verify all dependencies:

```bash
# Check Boost
ls /usr/local/include/boost || ls /opt/homebrew/include/boost

# Check OpenSSL
openssl version

# Check nlohmann/json
ls /usr/local/include/nlohmann/json.hpp

# Check uSockets
ls /usr/local/lib/libuSockets.a

# Check uWebSockets headers
ls /usr/local/include/App.h
```

## Alternative: Docker (Coming Soon)

For a fully reproducible environment, consider using Docker:
```bash
# TODO: Add Dockerfile
docker build -t websocket-comparison .
docker run websocket-comparison
```

