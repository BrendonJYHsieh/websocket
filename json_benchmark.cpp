#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <iomanip>
#include <numeric>

// Include libraries
#include <nlohmann/json.hpp>
#include "simdjson.h"
#include <rapidjson/document.h>
#include <boost/json.hpp>
#include <boost/json/src.hpp>

// Sample data
const std::string json_data = R"({"code":"0","msg":"","data":[{"asks":[["83907.1","0.43492597","0","10"]],"bids": [["83907","0.05154507","0","5"]],"ts": "1763785482100"}]})";
const int ITERATIONS = 1000000;

void benchmark_nlohmann() {
    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i) {
        auto j = nlohmann::json::parse(json_data);
        // Access a value to ensure parsing actually happens and isn't optimized away
        volatile auto ts = j["data"][0]["ts"].get<std::string>().c_str(); 
    }
    auto end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> diff = end - start;
    
    std::cout << std::left << std::setw(20) << "nlohmann::json" 
              << std::setw(15) << diff.count() 
              << std::setw(15) << (ITERATIONS / diff.count()) << " ops/sec" << std::endl;
}

void benchmark_simdjson() {
    simdjson::dom::parser parser;
    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i) {
        simdjson::dom::element doc = parser.parse(json_data);
        // Access a value
        simdjson::dom::element data;
        if (doc["data"].get(data) == simdjson::SUCCESS) {
             simdjson::dom::element first_data;
             if (data.at(0).get(first_data) == simdjson::SUCCESS) {
                 std::string_view ts;
                 if (first_data["ts"].get(ts) == simdjson::SUCCESS) {
                     volatile auto v = ts.data();
                 }
             }
        }
    }
    auto end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> diff = end - start;
    
    std::cout << std::left << std::setw(20) << "simdjson" 
              << std::setw(15) << diff.count() 
              << std::setw(15) << (ITERATIONS / diff.count()) << " ops/sec" << std::endl;
}

void benchmark_rapidjson() {
    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i) {
        rapidjson::Document d;
        d.Parse(json_data.c_str());
        // Access a value
        if (d.HasMember("data") && d["data"].IsArray() && d["data"].Size() > 0) {
            const auto& data = d["data"][0];
            if (data.HasMember("ts") && data["ts"].IsString()) {
                volatile auto ts = data["ts"].GetString();
            }
        }
    }
    auto end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> diff = end - start;
    
    std::cout << std::left << std::setw(20) << "RapidJSON" 
              << std::setw(15) << diff.count() 
              << std::setw(15) << (ITERATIONS / diff.count()) << " ops/sec" << std::endl;
}

void benchmark_boost_json() {
    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < ITERATIONS; ++i) {
        boost::json::value jv = boost::json::parse(json_data);
        // Access a value
        if (jv.as_object().contains("data")) {
             auto& data_arr = jv.as_object().at("data").as_array();
             if (!data_arr.empty()) {
                 auto& first_elem = data_arr[0].as_object();
                 if (first_elem.contains("ts")) {
                     volatile auto ts = first_elem.at("ts").as_string().c_str();
                 }
             }
        }
    }
    auto end = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> diff = end - start;
    
    std::cout << std::left << std::setw(20) << "Boost.JSON" 
              << std::setw(15) << diff.count() 
              << std::setw(15) << (ITERATIONS / diff.count()) << " ops/sec" << std::endl;
}

int main() {
    std::cout << "Benchmarking JSON Parsers (" << ITERATIONS << " iterations)" << std::endl;
    std::cout << "Data size: " << json_data.size() << " bytes" << std::endl;
    std::cout << "------------------------------------------------------------" << std::endl;
    std::cout << std::left << std::setw(20) << "Parser" 
              << std::setw(15) << "Total Time(s)" 
              << std::setw(15) << "Throughput" << std::endl;
    std::cout << "------------------------------------------------------------" << std::endl;

    benchmark_simdjson();
    benchmark_rapidjson();
    benchmark_boost_json();
    benchmark_nlohmann();

    return 0;
}
