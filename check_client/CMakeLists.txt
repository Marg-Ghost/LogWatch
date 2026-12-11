cmake_minimum_required(VERSION 3.16)
project(untitled1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

include(CTest)

set(LOGWATCH_DATABASE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../data/Docker.db" CACHE FILEPATH
        "Shared SQLite database path used by the checker and controller")
if(NOT IS_ABSOLUTE "${LOGWATCH_DATABASE_PATH}")
    message(FATAL_ERROR "LOGWATCH_DATABASE_PATH must be an absolute path")
endif()

add_library(logwatch_core
        structure/API/Database.cpp
        structure/FormalStructures/Item.cpp
        structure/FormalStructures/PrefixTree.cpp
        structure/FormalStructures/Stack.cpp
        structure/FormalStructures/TrieNode.cpp
        structure/API/ServerPort.cpp
        structure/logic/DockerSystem.cpp
        structure/logic/ErrorDetector.cpp
)

target_link_libraries(logwatch_core PUBLIC SQLite::SQLite3)
target_compile_definitions(logwatch_core PUBLIC
        LOGWATCH_DEFAULT_DATABASE_PATH="${LOGWATCH_DATABASE_PATH}"
        LOGWATCH_ERROR_KEYWORDS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/get_logs/error_fails.txt")
target_link_libraries(logwatch_core PUBLIC Threads::Threads)

add_executable(untitled1
        main.cpp
)

target_link_libraries(untitled1 PRIVATE logwatch_core)

if(BUILD_TESTING)
    add_executable(logwatch_core_tests tests/core_tests.cpp)
    target_link_libraries(logwatch_core_tests PRIVATE logwatch_core)
    add_test(NAME logwatch_core_tests COMMAND logwatch_core_tests)
endif()
