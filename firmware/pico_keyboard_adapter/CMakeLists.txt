cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD pico2_w CACHE STRING "Raspberry Pi board")
if (DEFINED ENV{PICO_SDK_PATH} AND NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()
if (NOT PICO_SDK_PATH)
    message(FATAL_ERROR "Set PICO_SDK_PATH to a Pico SDK 2.2.0 or newer checkout")
endif()
include(${PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(pico_keyboard_adapter C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
pico_sdk_init()
if (PICO_SDK_VERSION_STRING VERSION_LESS "2.2.0")
    message(FATAL_ERROR "Pico 2 W firmware requires Pico SDK 2.2.0 or newer")
endif()
if (NOT PICO_CYW43_SUPPORTED)
    message(FATAL_ERROR "Select a wireless Pico board (default: pico2_w)")
endif()
if (NOT TARGET pico_cyw43_arch_poll)
    message(FATAL_ERROR "Initialize the SDK submodules, including lib/lwip, for the polling radio target")
endif()

option(KEYBOARD_ADAPTER_KEYBOARD_ONLY "Omit USB serial for simple USB hosts" OFF)
option(KEYBOARD_ADAPTER_LEGACY_CONTROL "Use eight-byte USB control packets" ON)
add_executable(pico_keyboard_adapter main.cpp BluetoothKeyboard.cpp UsbKeyboard.cpp KeyboardMapping.cpp
    ../keyboard_adapter/HidKeyboardParser.cpp)
include(../../config/Kanata.cmake)
target_include_directories(pico_keyboard_adapter PRIVATE . ../keyboard_adapter)
target_compile_definitions(pico_keyboard_adapter PRIVATE
    CYW43_LWIP=0
    KEYBOARD_ADAPTER_KEYBOARD_ONLY=$<BOOL:${KEYBOARD_ADAPTER_KEYBOARD_ONLY}>
    KEYBOARD_ADAPTER_LEGACY_CONTROL=$<BOOL:${KEYBOARD_ADAPTER_LEGACY_CONTROL}>)
target_compile_options(pico_keyboard_adapter PRIVATE -Wall -Wextra)
target_link_libraries(pico_keyboard_adapter pico_stdlib pico_unique_id
    pico_cyw43_arch_poll pico_btstack_ble pico_btstack_classic pico_btstack_cyw43 pico_rand
    tinyusb_device tinyusb_board)
pico_enable_stdio_usb(pico_keyboard_adapter 0)
pico_enable_stdio_uart(pico_keyboard_adapter 0)
pico_add_extra_outputs(pico_keyboard_adapter)
