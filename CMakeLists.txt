cmake_minimum_required(VERSION 3.14)
project(FlashDb LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(FLASHDB_BUILD_TESTS "Build the unit tests" ON)
option(FLASHDB_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)

if(FLASHDB_SANITIZE AND NOT MSVC)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
endif()

# Everything except main() lives in a library, so the tests can link it.
add_library(flashdb_core
  src/database.cpp
  src/parser.cpp
  src/commands.cpp
  src/server.cpp
)
target_include_directories(flashdb_core PUBLIC src)
if(WIN32)
  target_link_libraries(flashdb_core PUBLIC ws2_32)
  target_compile_definitions(flashdb_core PUBLIC _WIN32_WINNT=0x0600 _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
  target_compile_options(flashdb_core PRIVATE /W3)
else()
  target_compile_options(flashdb_core PRIVATE -Wall -Wextra)
endif()

add_executable(flashdb-server src/main.cpp)
target_link_libraries(flashdb-server PRIVATE flashdb_core)

add_executable(flashdb-cli src/client.cpp)
target_include_directories(flashdb-cli PRIVATE src)
if(WIN32)
  target_link_libraries(flashdb-cli PRIVATE ws2_32)
  target_compile_definitions(flashdb-cli PRIVATE _WIN32_WINNT=0x0600)
endif()

find_package(Threads REQUIRED)
add_executable(flashdb-bench bench/bench.cpp)
target_include_directories(flashdb-bench PRIVATE src)
target_link_libraries(flashdb-bench PRIVATE Threads::Threads)
if(WIN32)
  target_link_libraries(flashdb-bench PRIVATE ws2_32)
  target_compile_definitions(flashdb-bench PRIVATE _WIN32_WINNT=0x0600)
endif()

if(FLASHDB_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
