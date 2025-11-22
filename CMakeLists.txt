cmake_minimum_required(VERSION 3.15)
project(WebSocketSpeedComparison)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Find required packages
find_package(Boost REQUIRED COMPONENTS system)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)

# uWebSockets client
add_executable(uweb_client uweb_okx_client.cpp)
target_include_directories(uweb_client PRIVATE 
    ${OPENSSL_INCLUDE_DIR}
    /usr/local/include
    /home/ch3884/Arbitrage-Bot/FastSockets
)
target_link_libraries(uweb_client 
    PRIVATE 
    ${OPENSSL_LIBRARIES}
    Threads::Threads
    z
    /usr/local/lib/uSockets.a
    ssl
    crypto
)

# Boost.Beast client
add_executable(beast_client beast_okx_client.cpp libs/simdjson/simdjson.cpp)
target_include_directories(beast_client PRIVATE 
    ${Boost_INCLUDE_DIRS} 
    ${OPENSSL_INCLUDE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/libs/simdjson
)
target_link_libraries(beast_client 
    PRIVATE 
    Boost::system
    ${OPENSSL_LIBRARIES}
    Threads::Threads
)

# Compiler flags for optimization
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")

