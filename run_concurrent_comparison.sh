#!/bin/bash

echo "=========================================="
echo "Concurrent WebSocket Speed Comparison Test"
echo "uWebSockets vs Boost.Beast"
echo "=========================================="
echo ""

# Check if executables exist
if [ ! -f "build/uweb_client" ] || [ ! -f "build/beast_client" ]; then
    echo "Error: Executables not found. Please build the project first:"
    echo "  mkdir build && cd build && cmake .. && make"
    exit 1
fi

echo "Starting clients concurrently..."
echo "------------------------------------------"

# Run clients in background
./build/uweb_client > uweb_output.txt 2>&1 &
UWEB_PID=$!
echo "Started uWebSockets client (PID: $UWEB_PID)"

./build/beast_client > beast_output.txt 2>&1 &
BEAST_PID=$!
echo "Started Boost.Beast client (PID: $BEAST_PID)"

echo ""
echo "Waiting for clients to complete..."

# Wait for both to finish
wait $UWEB_PID
wait $BEAST_PID

echo ""
echo "------------------------------------------"
echo "Both clients finished."
echo "------------------------------------------"
echo ""

echo "uWebSockets Results:"
echo "--------------------"
tail -n 15 uweb_output.txt

echo ""
echo "Boost.Beast Results:"
echo "--------------------"
tail -n 15 beast_output.txt

echo ""
echo "=========================================="
echo "Comparison complete!"
echo "=========================================="
