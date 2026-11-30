# Host unit tests for the hardware-free code, built with the host compiler (no ARM toolchain):
#   cmake -S tests -B build-host && cmake --build build-host && ctest --test-dir build-host --output-on-failure
cmake_minimum_required(VERSION 3.25)
project(openscopemeter_host_tests C)
enable_testing()

set(HOST_FLAGS -Wall -Wextra -Werror -fsanitize=address,undefined -ffp-contract=off)

add_executable(test_scpi test_scpi.c ../src/scpi.c ../src/oscfmt.c)
target_include_directories(test_scpi PRIVATE ../src)
target_compile_options(test_scpi PRIVATE ${HOST_FLAGS})
target_link_options(test_scpi PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scpi PROPERTIES C_STANDARD 11)
add_test(NAME scpi COMMAND test_scpi)

# meterfmt.c and meter_scpi.c, the latter against a fake meter.c (fake_meter in test_meter.c)
add_executable(test_meter test_meter.c ../src/meterfmt.c ../src/meter_scpi.c ../src/scpi.c)
target_include_directories(test_meter PRIVATE ../src)
target_compile_options(test_meter PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_link_options(test_meter PRIVATE -fsanitize=address,undefined)
set_target_properties(test_meter PROPERTIES C_STANDARD 11)
add_test(NAME meter COMMAND test_meter)

# Serial decoders (src/decode/), deepread.c on a fake FPGA, decode_scpi.c on a fake deep read
set(DECODE_SOURCES ../src/decode/decode.c ../src/decode/uart.c ../src/decode/i2c.c ../src/decode/spi.c)
add_executable(test_decode test_decode.c ${DECODE_SOURCES})
add_executable(test_deepread test_deepread.c ../src/deepread.c)
target_compile_options(test_deepread PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h)
add_executable(test_decode_scpi test_decode_scpi.c ../src/decode_scpi.c ../src/scpi.c ${DECODE_SOURCES})
foreach(t decode deepread decode_scpi)
  target_include_directories(test_${t} PRIVATE ../src)
  target_compile_options(test_${t} PRIVATE ${HOST_FLAGS})
  target_link_options(test_${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_${t} PROPERTIES C_STANDARD 11)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

# Calibration formulas against this unit's record from Tools-Bench (skipped when the dump isn't there)
set(BENCH_FLASH ${CMAKE_CURRENT_SOURCE_DIR}/../../Tools-Bench/hds25s/out/firmware/gd32f303-flash-a.bin
  CACHE FILEPATH "MCU flash dump holding the calibration record at 0x7D800")
add_executable(test_cal test_cal.c ../src/cal.c)
target_include_directories(test_cal PRIVATE ../src)
target_compile_options(test_cal PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_cal PRIVATE BENCH_FLASH="${BENCH_FLASH}")
target_link_options(test_cal PRIVATE -fsanitize=address,undefined)
set_target_properties(test_cal PROPERTIES C_STANDARD 11)
add_test(NAME cal COMMAND test_cal)
set_tests_properties(cal PROPERTIES SKIP_RETURN_CODE 77)

# Timebase list and windows against stock's sweep; the trigger-delay part needs the record, as test_cal
add_executable(test_timebase test_timebase.c ../src/timebase.c ../src/oscfmt.c ../src/scpi.c ../src/cal.c
  ../src/ui/menu_scope.c)
target_include_directories(test_timebase PRIVATE ../src)
target_compile_options(test_timebase PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_timebase PRIVATE BENCH_FLASH="${BENCH_FLASH}")
target_link_options(test_timebase PRIVATE -fsanitize=address,undefined)
set_target_properties(test_timebase PROPERTIES C_STANDARD 11)
add_test(NAME timebase COMMAND test_timebase)

add_executable(test_battery test_battery.c ../src/battery.c)
target_include_directories(test_battery PRIVATE ../src)
target_compile_options(test_battery PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_battery PRIVATE BATTERY_HOST_TEST)
target_link_options(test_battery PRIVATE -fsanitize=address,undefined)
add_test(NAME battery COMMAND test_battery)

# UI toolkit (src/ui/): drawing, fonts, widgets, menus
set(UI_SOURCES ../src/ui/gfx.c ../src/ui/fonts.c ../src/ui/widgets.c ../src/ui/menu.c ../src/ui/menu_scope.c
  ../src/ui/scope_screen.c ../src/ui/meter_screen.c ../src/ui/gen_screen.c)
add_executable(test_ui test_ui.c ${UI_SOURCES})
target_include_directories(test_ui PRIVATE ../src)
target_compile_options(test_ui PRIVATE ${HOST_FLAGS})
target_link_options(test_ui PRIVATE -fsanitize=address,undefined)
set_target_properties(test_ui PROPERTIES C_STANDARD 11)
add_test(NAME ui COMMAND test_ui)

# Screen previews to PNG in build-host/ui-preview/ (needs zlib; skipped without it)
find_package(ZLIB)
if(ZLIB_FOUND)
  add_executable(ui_preview ui_preview.c ${UI_SOURCES})
  target_include_directories(ui_preview PRIVATE ../src)
  target_compile_options(ui_preview PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(ui_preview PRIVATE ZLIB::ZLIB m)
  set_target_properties(ui_preview PROPERTIES C_STANDARD 11)
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ui-preview)
  add_test(NAME ui_preview COMMAND ui_preview ${CMAKE_CURRENT_BINARY_DIR}/ui-preview)
endif()
