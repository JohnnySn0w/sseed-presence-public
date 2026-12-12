cmake_minimum_required(VERSION 3.13)

# Raspberry Pi Pico 2 (RP2350). Build: PICO_SDK_PATH=/root/pico-sdk cmake -B build && make -C build
set(PICO_BOARD pico2 CACHE STRING "board")
set(PICO_PLATFORM rp2350 CACHE STRING "platform")

include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(jl_handshaker C CXX ASM)
pico_sdk_init()

add_executable(jl_handshaker main.c)
target_link_libraries(jl_handshaker pico_stdlib)
pico_enable_stdio_usb(jl_handshaker 1)
pico_enable_stdio_uart(jl_handshaker 0)
pico_add_extra_outputs(jl_handshaker)
