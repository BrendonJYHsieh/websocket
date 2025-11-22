#!/bin/bash
g++ -std=c++17 -O3 -DNDEBUG \
    -I./libs/rapidjson \
    -I./libs/simdjson \
    json_benchmark.cpp \
    libs/simdjson/simdjson.cpp \
    -o json_benchmark \
    -lpthread
