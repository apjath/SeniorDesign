cmake_minimum_required(VERSION 3.20.0)
# Keep compiler capability caches inside the build, including under sysbuild.
set(USER_CACHE_DIR "${CMAKE_BINARY_DIR}/.cache" CACHE PATH "Zephyr compiler cache")
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(cellular_sensors)
target_sources(app PRIVATE src/main.c src/sensors.c src/telemetry.c src/cellular.c)
