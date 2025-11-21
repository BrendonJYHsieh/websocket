#!/bin/bash

echo "=========================================="
echo "WebSocket Speed Comparison Test"
echo "uWebSockets vs Boost.Beast"
echo "=========================================="
echo ""

# Check if executables exist
if [ ! -f "build/uweb_client" ] || [ ! -f "build/beast_client" ]; then
    echo "Error: Executables not found. Please build the project first:"
    echo "  mkdir build && cd build && cmake .. && make"
    exit 1
fi

echo "Running uWebSockets test..."
echo "------------------------------------------"
./build/uweb_client
echo ""

echo "Waiting 5 seconds before next test..."
sleep 5
echo ""

echo "Running Boost.Beast test..."
echo "------------------------------------------"
./build/beast_client
echo ""

echo "=========================================="
echo "Comparison complete!"
echo "=========================================="

