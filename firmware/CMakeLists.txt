cmake_minimum_required(VERSION 3.18)
set(PICO_BOARD weact_studio_rp2350b_core)
include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)
project(gba_cart_test C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()
add_executable(gba_cart_test main.c)
option(NEON_VELOCITY "Use the racing renderer instead of the island scene" OFF)
target_sources(gba_cart_test PRIVATE island_metrics.c)
if(NEON_VELOCITY)
    target_sources(gba_cart_test PRIVATE neon.c)
    target_compile_definitions(gba_cart_test PRIVATE NEON_VELOCITY=1)
else()
    target_sources(gba_cart_test PRIVATE island_render.c)
endif()
# The whole firmware runs from SRAM, so an 8 MiB ROM can remap the XIP
# address space; the built-in test ROM and the log region stay in the flash.
pico_set_binary_type(gba_cart_test copy_to_ram)
pico_generate_pio_header(gba_cart_test ${CMAKE_CURRENT_LIST_DIR}/cart.pio)
set(CART_SYS_KHZ "300000" CACHE STRING "Cartridge firmware system clock in kHz")
if(NOT CART_SYS_KHZ MATCHES "^(250000|300000)$")
    message(FATAL_ERROR "CART_SYS_KHZ must be 250000 or 300000")
endif()
target_compile_definitions(gba_cart_test PRIVATE CART_SYS_KHZ=${CART_SYS_KHZ})
target_compile_definitions(gba_cart_test PRIVATE PICO_PIO_USE_GPIO_BASE=1 PICO_HEAP_SIZE=0
    PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=0)
target_link_libraries(gba_cart_test pico_stdlib hardware_vreg pico_multicore hardware_dma hardware_flash hardware_pio
    pico_bootrom)
pico_enable_stdio_usb(gba_cart_test 1)
pico_enable_stdio_uart(gba_cart_test 0)
# The cartridge contains ARM7TDMI code, built separately from the Cortex-M33 image.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
set(GBA_BOOT_LOGO_FILE "$ENV{GBA_BOOT_LOGO_FILE}" CACHE FILEPATH "Builder-supplied 156-byte GBA boot header data")
if(NOT GBA_BOOT_LOGO_FILE)
    message(FATAL_ERROR "Set GBA_BOOT_LOGO_FILE to the path of a 156-byte boot header input")
endif()
get_filename_component(BOOT_LOGO_INPUT "${GBA_BOOT_LOGO_FILE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
if(NOT EXISTS "${BOOT_LOGO_INPUT}")
    message(FATAL_ERROR "GBA_BOOT_LOGO_FILE does not exist: ${BOOT_LOGO_INPUT}")
endif()
file(SIZE "${BOOT_LOGO_INPUT}" BOOT_LOGO_BYTES)
if(NOT BOOT_LOGO_BYTES EQUAL 156)
    message(FATAL_ERROR "GBA_BOOT_LOGO_FILE must contain exactly 156 bytes")
endif()
set(CART_HEADER_ARGS "" CACHE STRING "Extra header.py arguments, e.g. --title;NAME")
set(CART_AD_DRIVE "GPIO_DRIVE_STRENGTH_4MA" CACHE STRING "AD0-15 pad drive (GPIO_DRIVE_STRENGTH_2MA/4MA/8MA/12MA)")
set(CART_AD_SLEW_FAST 0 CACHE BOOL "Fast slew on AD0-15")
set(CART_HOLD_BUS 1 CACHE BOOL "Keep AD0-15 driven from the first /RD until /CS rises")
target_compile_definitions(gba_cart_test PRIVATE CART_AD_DRIVE=${CART_AD_DRIVE} CART_AD_SLEW_FAST=$<BOOL:${CART_AD_SLEW_FAST}> CART_HOLD_BUS=$<BOOL:${CART_HOLD_BUS}>)
find_program(ARM_OBJCOPY arm-none-eabi-objcopy REQUIRED)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/pattern.gba
    COMMAND ${CMAKE_ASM_COMPILER} -mcpu=arm7tdmi -marm -nostdlib -Wl,-Ttext=0x08000000,--build-id=none
        ${CMAKE_CURRENT_SOURCE_DIR}/pattern.S -o pattern.elf
    COMMAND ${ARM_OBJCOPY} -O binary -j .text pattern.elf pattern.gba
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/header.py pattern.gba ${CART_HEADER_ARGS} --boot-logo "${BOOT_LOGO_INPUT}"
    DEPENDS pattern.S header.py "${BOOT_LOGO_INPUT}" VERBATIM)
set_source_files_properties(embed.S PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/pattern.gba)
target_sources(gba_cart_test PRIVATE embed.S)
pico_add_extra_outputs(gba_cart_test)

# Large-ROM tests (1, 4, 8, 14 MiB and the 0xeff000 maximum) and UF2s that write them with their
# descriptor: picotool load large-slot.uf2. Not part of the firmware.
set(LARGE_ROM_OUTPUTS)
# Fields: name, size, RAND_SHIFT (see large.S), title, and whether make_slot.py
# makes a UF2 (up to 8 MiB; past that tools/write_rom.py writes the ROM).
foreach(variant "large;0x100000;13;WEACTLARGE1M;uf2" "large4m;0x400000;11;WEACTLARGE4M;uf2"
        "large8m;0x800000;10;WEACTLARGE8M;uf2" "large14m;0xe00000;9;WEACTLARG14M;gba"
        "largemax;0xeff000;9;WEACTLARGMAX;gba")
    list(GET variant 0 name)
    list(GET variant 1 size)
    list(GET variant 2 shift)
    list(GET variant 3 title)
    list(GET variant 4 output)
    add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}.gba
        COMMAND ${CMAKE_ASM_COMPILER} -mcpu=arm7tdmi -marm -nostdlib -Wl,-Ttext=0x08000000,--build-id=none
            -DROM_END=${size} -DRAND_SHIFT=${shift} ${CMAKE_CURRENT_SOURCE_DIR}/large.S -o ${name}.elf
        COMMAND ${ARM_OBJCOPY} -O binary -j .text ${name}.elf ${name}.gba
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/header.py ${name}.gba --size ${size}
            --title ${title} --code TLGJ --boot-logo "${BOOT_LOGO_INPUT}"
        DEPENDS large.S header.py "${BOOT_LOGO_INPUT}" VERBATIM)
    list(APPEND LARGE_ROM_OUTPUTS ${CMAKE_CURRENT_BINARY_DIR}/${name}.gba)
    if(output STREQUAL "uf2")
        add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${name}-slot.uf2
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/make_slot.py ${name}.gba ${name}-slot.uf2
            DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/${name}.gba tools/make_slot.py VERBATIM)
        list(APPEND LARGE_ROM_OUTPUTS ${CMAKE_CURRENT_BINARY_DIR}/${name}-slot.uf2)
    endif()
endforeach()
add_custom_target(large_rom DEPENDS ${LARGE_ROM_OUTPUTS})

# Standalone fixture for a module disconnected from the console. Runs in SRAM.
add_executable(cart_timing EXCLUDE_FROM_ALL main.c embed.S)
pico_set_binary_type(cart_timing no_flash)
pico_generate_pio_header(cart_timing ${CMAKE_CURRENT_LIST_DIR}/cart.pio OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/timing_headers)
target_compile_definitions(cart_timing PRIVATE CART_TIMING_BENCH=1 PICO_PIO_USE_GPIO_BASE=1 PICO_HEAP_SIZE=0)
target_link_libraries(cart_timing pico_stdlib hardware_vreg pico_multicore hardware_dma hardware_pio hardware_flash
    hardware_xip_cache pico_bootrom hardware_watchdog)
pico_enable_stdio_usb(cart_timing 1)
pico_enable_stdio_uart(cart_timing 0)
pico_add_extra_outputs(cart_timing)

# Run from SRAM so the probe can use QMI without fetching instructions from CS0.
add_executable(external_flash_probe EXCLUDE_FROM_ALL external_flash_probe.c)
target_link_libraries(external_flash_probe PRIVATE pico_stdlib pico_bootrom)
pico_set_binary_type(external_flash_probe no_flash)
pico_enable_stdio_usb(external_flash_probe 1)
pico_enable_stdio_uart(external_flash_probe 0)
option(U7_WRITE_TEST "Program, verify and erase three blank U7 sectors once" OFF)
if(U7_WRITE_TEST)
    target_compile_definitions(external_flash_probe PRIVATE U7_WRITE_TEST=1)
endif()
option(U7_XIP_TEST "Compare CS1 XIP with SPI during the blank-sector test" OFF)
if(U7_XIP_TEST)
    target_compile_definitions(external_flash_probe PRIVATE U7_WRITE_TEST=1 U7_XIP_TEST=1)
    target_link_libraries(external_flash_probe PRIVATE hardware_xip_cache hardware_clocks)
endif()

# Build the deterministic 16 MiB test image and its SRAM-only U7 installer.
add_custom_command(OUTPUT large16m.gba
    COMMAND ${CMAKE_ASM_COMPILER} -mcpu=arm7tdmi -marm -nostdlib -Wl,-Ttext=0x08000000,--build-id=none
        -DROM_END=0x1000000 -DRAND_SHIFT=9 ${CMAKE_CURRENT_SOURCE_DIR}/large.S -o large16m.elf
    COMMAND ${ARM_OBJCOPY} -O binary -j .text large16m.elf large16m.gba
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/header.py large16m.gba --size 0x1000000
        --title WEACTLARG16M --code TLGJ --boot-logo "${BOOT_LOGO_INPUT}"
    DEPENDS large.S header.py "${BOOT_LOGO_INPUT}" VERBATIM)
add_executable(u7_install EXCLUDE_FROM_ALL external_flash_probe.c u7_header.S)
set_source_files_properties(u7_header.S PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/large16m.gba)
target_compile_definitions(u7_install PRIVATE U7_INSTALL=1)
target_link_libraries(u7_install PRIVATE pico_stdlib pico_bootrom)
pico_set_binary_type(u7_install no_flash)
pico_enable_stdio_usb(u7_install 1)
pico_enable_stdio_uart(u7_install 0)

option(U7_CART "Serve the verified 16 MiB U7 test image over WS2" OFF)
if(U7_CART)
    target_compile_definitions(gba_cart_test PRIVATE U7_CART=1)
    target_compile_definitions(cart_timing PRIVATE U7_CART=1)
endif()

option(DUAL_XIP_BENCH "RAM-only CS1/CS0 boundary test with the existing flash contents" OFF)
if(DUAL_XIP_BENCH)
    target_compile_definitions(cart_timing PRIVATE U7_CART=1 DUAL_XIP_BENCH=1)
endif()

option(DUAL_CART "Serve 16 MiB on U7 followed by 14 MiB on U6" OFF)
if(DUAL_CART)
    target_compile_definitions(gba_cart_test PRIVATE U7_CART=1 DUAL_CART=1)
    add_custom_command(OUTPUT large30m.gba u6-14m.bin u7-16m.bin
        COMMAND ${CMAKE_ASM_COMPILER} -mcpu=arm7tdmi -marm -nostdlib -Wl,-Ttext=0x08000000,--build-id=none
            -DROM_END=0x1e00000 -DRAND_SHIFT=8 ${CMAKE_CURRENT_SOURCE_DIR}/large.S -o large30m.elf
        COMMAND ${ARM_OBJCOPY} -O binary -j .text large30m.elf large30m.gba
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/header.py large30m.gba --size 0x1e00000
            --title WEACTLARG30M --code TLGJ --boot-logo "${BOOT_LOGO_INPUT}"
        COMMAND ${Python3_EXECUTABLE} -c "from pathlib import Path; b=Path('large30m.gba').read_bytes(); Path('u7-16m.bin').write_bytes(b[:1<<24]); Path('u6-14m.bin').write_bytes(b[1<<24:])"
        DEPENDS large.S header.py "${BOOT_LOGO_INPUT}" VERBATIM)
    add_executable(dual_install EXCLUDE_FROM_ALL external_flash_probe.c dual_header.S)
    set_source_files_properties(dual_header.S PROPERTIES OBJECT_DEPENDS
        "${CMAKE_CURRENT_BINARY_DIR}/large16m.gba;${CMAKE_CURRENT_BINARY_DIR}/large30m.gba")
    target_compile_definitions(dual_install PRIVATE U7_INSTALL=1 DUAL_INSTALL=1)
    target_link_libraries(dual_install PRIVATE pico_stdlib pico_bootrom)
    pico_set_binary_type(dual_install no_flash)
    pico_enable_stdio_usb(dual_install 1)
    pico_enable_stdio_uart(dual_install 0)
endif()
