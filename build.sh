#!/bin/bash

echo "Building WebSocket Speed Comparison Project..."
echo ""

# Create build directory if it doesn't exist
if [ ! -d "build" ]; then
    echo "Creating build directory..."
    mkdir build
fi

# Navigate to build directory
cd build

# Run CMake
echo "Running CMake..."
cmake ..

if [ $? -ne 0 ]; then
    echo "Error: CMake configuration failed!"
    exit 1
fi

# Build the project
echo ""
echo "Building executables..."
make -j$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)

if [ $? -ne 0 ]; then
    echo "Error: Build failed!"
    exit 1
fi

echo ""
echo "=========================================="
echo "Build successful!"
echo "=========================================="
echo "Executables created:"
echo "  - build/uweb_client (uWebSockets)"
echo "  - build/beast_client (Boost.Beast)"
echo ""
echo "To run the comparison test:"
echo "  ./run_comparison.sh"
echo ""
echo "Or run individually:"
echo "  ./build/uweb_client"
echo "  ./build/beast_client"
echo "=========================================="

