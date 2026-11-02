# Build-time .kbd compilation; the resulting firmware has no host dependency.
get_filename_component(KEYBOARD_CONNECT_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(KEYBOARD_ADAPTER_KANATA_CONFIG "" CACHE FILEPATH "Kanata .kbd file to compile into Pico firmware (empty = passthrough)")
if(KEYBOARD_ADAPTER_KANATA_CONFIG)
    if(NOT PICO_PLATFORM STREQUAL "rp2350-arm-s")
        message(FATAL_ERROR "Kanata runtime requires RP2350 Arm Secure firmware (Pico 2 W)")
    endif()
    get_filename_component(KEYBOARD_ADAPTER_KANATA_CONFIG "${KEYBOARD_ADAPTER_KANATA_CONFIG}" ABSOLUTE BASE_DIR "${KEYBOARD_CONNECT_ROOT}")
    if(NOT EXISTS "${KEYBOARD_ADAPTER_KANATA_CONFIG}")
        message(FATAL_ERROR "Kanata config does not exist: ${KEYBOARD_ADAPTER_KANATA_CONFIG}")
    endif()
    find_program(KEYBOARD_CONNECT_CARGO cargo HINTS "${KEYBOARD_CONNECT_ROOT}/build/cargo/bin")
    if(NOT KEYBOARD_CONNECT_CARGO)
        message(FATAL_ERROR "Install Rust/cargo and the thumbv8m.main-none-eabi target for Kanata configs")
    endif()
    set(KANATA_ENV)
    # A portable project-local Rust installation is optional; normal rustup works too.
    if(EXISTS "${KEYBOARD_CONNECT_ROOT}/build/rustup/settings.toml")
        list(APPEND KANATA_ENV "RUSTUP_HOME=${KEYBOARD_CONNECT_ROOT}/build/rustup" "CARGO_HOME=${KEYBOARD_CONNECT_ROOT}/build/cargo")
    endif()
    if(CMAKE_HOST_WIN32)
        set(KANATA_HOST_EXE .exe)
        list(APPEND KANATA_ENV "CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUSTFLAGS=-C link-self-contained=yes")
        get_filename_component(KANATA_RUST_BIN "${KEYBOARD_CONNECT_CARGO}" DIRECTORY)
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${KANATA_ENV}
            "${KANATA_RUST_BIN}/rustc.exe" --print sysroot OUTPUT_VARIABLE KANATA_SYSROOT
            OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE KANATA_SYSROOT_RESULT)
        set(KANATA_NATIVE_LIBS "${KANATA_SYSROOT}/lib/rustlib/x86_64-pc-windows-gnu/lib/self-contained")
        if(KANATA_SYSROOT_RESULT EQUAL 0 AND EXISTS "${KANATA_NATIVE_LIBS}/libgcc_eh.a")
            # Cargo's cross-build host build scripts do not inherit target rustflags.
            list(APPEND KANATA_ENV "LIBRARY_PATH=${KANATA_NATIVE_LIBS}")
        endif()
    endif()
    set(KANATA_HOST_TARGET "${KEYBOARD_CONNECT_ROOT}/build/kanata-host")
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env ${KANATA_ENV}
        "CARGO_TARGET_DIR=${KANATA_HOST_TARGET}" "${KEYBOARD_CONNECT_CARGO}" build --locked --release
        --manifest-path "${KEYBOARD_CONNECT_ROOT}/config/kanata-compiler/Cargo.toml"
        RESULT_VARIABLE KANATA_RESULT)
    if(NOT KANATA_RESULT EQUAL 0)
        message(FATAL_ERROR "Kanata configuration compiler failed to build")
    endif()
    set(KANATA_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/kanata-config.rs")
    execute_process(COMMAND "${KANATA_HOST_TARGET}/release/keyboard-connect-config${KANATA_HOST_EXE}"
        "${KEYBOARD_ADAPTER_KANATA_CONFIG}" "${KANATA_GENERATED}" RESULT_VARIABLE KANATA_RESULT)
    if(NOT KANATA_RESULT EQUAL 0)
        message(FATAL_ERROR "Kanata config rejected; no new firmware was generated")
    endif()
    include("${CMAKE_CURRENT_BINARY_DIR}/kanata-config.cmake")
    file(GLOB_RECURSE KANATA_SOURCES CONFIGURE_DEPENDS
        "${KEYBOARD_CONNECT_ROOT}/firmware/kanata-runtime/src/*.rs"
        "${KEYBOARD_CONNECT_ROOT}/config/kanata-compiler/src/*.rs"
        "${KEYBOARD_CONNECT_ROOT}/third_party/kanata/keyberon/src/*.rs"
        "${KEYBOARD_CONNECT_ROOT}/third_party/kanata/parser/src/*.rs")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${KANATA_SOURCES}
        "${KEYBOARD_CONNECT_ROOT}/config/kanata-compiler/Cargo.toml"
        "${KEYBOARD_CONNECT_ROOT}/config/kanata-compiler/Cargo.lock")
    set(KANATA_TARGET_DIR "${CMAKE_CURRENT_BINARY_DIR}/kanata-build")
    set(KANATA_LIBRARY "${KANATA_TARGET_DIR}/thumbv8m.main-none-eabi/release/libkeyboard_connect_runtime.a")
    add_custom_command(OUTPUT "${KANATA_LIBRARY}"
        COMMAND "${CMAKE_COMMAND}" -E env --unset=RUSTFLAGS ${KANATA_ENV}
            "CARGO_TARGET_DIR=${KANATA_TARGET_DIR}" "KEYBOARD_CONNECT_CONFIG_RS=${KANATA_GENERATED}"
            "${KEYBOARD_CONNECT_CARGO}" build --locked --release --features embedded
            --target thumbv8m.main-none-eabi
            --manifest-path "${KEYBOARD_CONNECT_ROOT}/firmware/kanata-runtime/Cargo.toml"
        DEPENDS ${KANATA_SOURCES} "${KANATA_GENERATED}"
            "${KEYBOARD_CONNECT_ROOT}/firmware/kanata-runtime/Cargo.toml"
            "${KEYBOARD_CONNECT_ROOT}/firmware/kanata-runtime/Cargo.lock"
        VERBATIM)
    add_custom_target(kanata_runtime_build DEPENDS "${KANATA_LIBRARY}")
    add_library(kanata_runtime STATIC IMPORTED)
    set_target_properties(kanata_runtime PROPERTIES IMPORTED_LOCATION "${KANATA_LIBRARY}")
    add_dependencies(kanata_runtime kanata_runtime_build)
    target_link_libraries(pico_keyboard_adapter kanata_runtime)
    target_include_directories(pico_keyboard_adapter PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(pico_keyboard_adapter PRIVATE KEYBOARD_ADAPTER_KANATA=1 PICO_STACK_SIZE=32768)
    # The SDK normally places the main stack in a 4 KiB scratch bank. Reserve
    # 32 KiB at the top of main SRAM instead; leave Bluetooth's flash banks intact.
    set(KANATA_LINKER_SOURCE "${PICO_SDK_PATH}/src/rp2_common/pico_crt0/rp2350/memmap_default.ld")
    file(READ "${KANATA_LINKER_SOURCE}" KANATA_LINKER)
    string(REPLACE "\r\n" "\n" KANATA_LINKER "${KANATA_LINKER}")
    foreach(MARKER "RAM(rwx) : ORIGIN =  0x20000000, LENGTH = 512k" "> SCRATCH_Y" "__StackTop = ORIGIN(SCRATCH_Y) + LENGTH(SCRATCH_Y);")
        string(FIND "${KANATA_LINKER}" "${MARKER}" MARKER_POSITION)
        if(MARKER_POSITION LESS 0)
            message(FATAL_ERROR "SDK linker script changed; review the Kanata stack reservation")
        endif()
    endforeach()
    string(REPLACE "RAM(rwx) : ORIGIN =  0x20000000, LENGTH = 512k"
        "RAM(rwx) : ORIGIN = 0x20000000, LENGTH = 480k\n    KANATA_STACK(rwx) : ORIGIN = 0x20078000, LENGTH = 32k"
        KANATA_LINKER "${KANATA_LINKER}")
    # Preserve the scratch_y data section; move only the .stack_dummy reservation.
    string(REPLACE "KEEP(*(.stack*))\n    } > SCRATCH_Y" "KEEP(*(.stack*))\n    } > KANATA_STACK" KANATA_LINKER "${KANATA_LINKER}")
    string(REPLACE "__StackTop = ORIGIN(SCRATCH_Y) + LENGTH(SCRATCH_Y);"
        "__StackTop = ORIGIN(KANATA_STACK) + LENGTH(KANATA_STACK);" KANATA_LINKER "${KANATA_LINKER}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/kanata_memmap.ld" "${KANATA_LINKER}")
    pico_set_linker_script(pico_keyboard_adapter "${CMAKE_CURRENT_BINARY_DIR}/kanata_memmap.ld")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${KANATA_LINKER_SOURCE}")
else()
    target_compile_definitions(pico_keyboard_adapter PRIVATE KEYBOARD_ADAPTER_KANATA=0)
endif()
