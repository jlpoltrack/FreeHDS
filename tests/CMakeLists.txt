# Host unit tests for the hardware-free code, built with the host compiler (no ARM toolchain):
#   cmake -S tests -B build-host && cmake --build build-host && ctest --test-dir build-host --output-on-failure
cmake_minimum_required(VERSION 3.25)
project(openscopemeter_host_tests C)
enable_testing()

set(HOST_FLAGS -Wall -Wextra -Werror -fsanitize=address,undefined -ffp-contract=off)
link_libraries(m)  # every test: Linux (CI) needs libm named, macOS links it anyway

add_executable(test_scpi test_scpi.c ../src/scpi.c ../src/oscfmt.c)
target_include_directories(test_scpi PRIVATE ../src)
target_compile_options(test_scpi PRIVATE ${HOST_FLAGS})
target_link_options(test_scpi PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scpi PROPERTIES C_STANDARD 11)
add_test(NAME scpi COMMAND test_scpi)

# meterfmt.c and meter_scpi.c, the latter against a fake meter.c (fake_meter in test_meter.c)
add_executable(test_meter test_meter.c ../src/meterfmt.c ../src/meter_scpi.c ../src/scpi.c ../src/tc.c ../src/tcmeter.c
  ../src/battery.c)
target_include_directories(test_meter PRIVATE ../src)
target_compile_options(test_meter PRIVATE -Wall -Wextra -Werror -fsanitize=address,undefined)
target_compile_definitions(test_meter PRIVATE BATTERY_HOST_TEST)
target_link_options(test_meter PRIVATE -fsanitize=address,undefined)
set_target_properties(test_meter PROPERTIES C_STANDARD 11)
add_test(NAME meter COMMAND test_meter)

# The thermocouple functions (tc.c, NIST tables) and the mode on U15's frames (tcmeter.c, with battery.c's sensor formula)
add_executable(test_tc test_tc.c ../src/tc.c)
add_executable(test_tcmeter test_tcmeter.c ../src/tc.c ../src/tcmeter.c ../src/meterfmt.c ../src/battery.c)
foreach(t tc tcmeter)
  target_include_directories(test_${t} PRIVATE ../src)
  target_compile_options(test_${t} PRIVATE ${HOST_FLAGS})
  target_compile_definitions(test_${t} PRIVATE BATTERY_HOST_TEST)
  target_link_options(test_${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_${t} PROPERTIES C_STANDARD 11)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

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

# Calibration formulas against this unit's record from the flash dump (out/firmware, git-ignored; skipped without it)
set(FLASH_DUMP ${CMAKE_CURRENT_SOURCE_DIR}/../out/firmware/gd32f303-flash-a.bin
  CACHE FILEPATH "MCU flash dump holding the calibration record at 0x7D800")
add_executable(test_cal test_cal.c ../src/cal.c)
target_include_directories(test_cal PRIVATE ../src)
target_compile_options(test_cal PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_cal PRIVATE FLASH_DUMP="${FLASH_DUMP}")
target_link_options(test_cal PRIVATE -fsanitize=address,undefined)
set_target_properties(test_cal PROPERTIES C_STANDARD 11)
add_test(NAME cal COMMAND test_cal)
set_tests_properties(cal PROPERTIES SKIP_RETURN_CODE 77)

# Timebase list and windows against stock's sweep; the trigger-delay part needs the record, as test_cal
add_executable(test_timebase test_timebase.c ../src/timebase.c ../src/oscfmt.c ../src/scpi.c ../src/cal.c
  ../src/ui/menu_scope.c)
target_include_directories(test_timebase PRIVATE ../src)
target_compile_options(test_timebase PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_timebase PRIVATE FLASH_DUMP="${FLASH_DUMP}")
target_link_options(test_timebase PRIVATE -fsanitize=address,undefined)
set_target_properties(test_timebase PROPERTIES C_STANDARD 11)
add_test(NAME timebase COMMAND test_timebase)

# scope.c's trigger coupling on a fake FPGA, board and log (zeroed record: its fallbacks)
add_executable(test_scope_trig test_scope_trig.c ../src/scope.c ../src/cal.c ../src/timebase.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c)
target_include_directories(test_scope_trig PRIVATE ../src)
target_compile_options(test_scope_trig PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_link_options(test_scope_trig PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scope_trig PROPERTIES C_STANDARD 11)
add_test(NAME scope_trig COMMAND test_scope_trig)

# scope.c's horizontal position: 15/17 running, the time over timebase changes, roll, the stopped pan
add_executable(test_scope_hoff test_scope_hoff.c ../src/scope.c ../src/cal.c ../src/timebase.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c)
target_include_directories(test_scope_hoff PRIVATE ../src)
target_compile_options(test_scope_hoff PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_link_options(test_scope_hoff PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scope_hoff PROPERTIES C_STANDARD 11)
add_test(NAME scope_hoff COMMAND test_scope_hoff)

# scope.c's V/div ladder, attenuator relay pulse and trigger levels against stock's emulated steps (vdiv_cases.h) with
# this unit's record from the flash dump (skipped without it); one process per scenario, scope.c keeps its state
add_executable(test_scope_vdiv test_scope_vdiv.c ../src/scope.c ../src/cal.c ../src/timebase.c ../src/screenfreq.c
  ../src/oscfmt.c ../src/scpi.c ../src/ilv.c ../src/ctrfilter.c)
target_include_directories(test_scope_vdiv PRIVATE ../src)
target_compile_options(test_scope_vdiv PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_compile_definitions(test_scope_vdiv PRIVATE FLASH_DUMP="${FLASH_DUMP}")
target_link_options(test_scope_vdiv PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scope_vdiv PROPERTIES C_STANDARD 11)
foreach(i 0 1 2 3 4 5 levels)
  add_test(NAME scope_vdiv_${i} COMMAND test_scope_vdiv ${i})
  set_tests_properties(scope_vdiv_${i} PROPERTIES SKIP_RETURN_CODE 77)
endforeach()

# The trigger level in the settings record: every level round-trips at every probe and range, old records load
add_executable(test_settings_level test_settings_level.c ../src/settings_level.c ../src/scope.c ../src/cal.c
  ../src/timebase.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c)
target_include_directories(test_settings_level PRIVATE ../src)
target_compile_options(test_settings_level PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_link_options(test_settings_level PRIVATE -fsanitize=address,undefined)
set_target_properties(test_settings_level PROPERTIES C_STANDARD 11)
add_test(NAME settings_level COMMAND test_settings_level)

# scope.c's screen readout (pairs at one value per column) and the fast timebases' frequency measurements
add_executable(test_scope_screen test_scope_screen.c ../src/scope.c ../src/cal.c ../src/timebase.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c)
target_include_directories(test_scope_screen PRIVATE ../src)
target_compile_options(test_scope_screen PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_link_options(test_scope_screen PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scope_screen PROPERTIES C_STANDARD 11)
add_test(NAME scope_screen COMMAND test_scope_screen)

add_executable(test_battery test_battery.c ../src/battery.c)
target_include_directories(test_battery PRIVATE ../src)
target_compile_options(test_battery PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_battery PRIVATE BATTERY_HOST_TEST)
target_link_options(test_battery PRIVATE -fsanitize=address,undefined)
add_test(NAME battery COMMAND test_battery)

# powermgr.c's backlight (dim, wake, low-battery halving, the blank at power-off) against stubbed lcd, log and line counters
add_executable(test_powermgr test_powermgr.c ../src/powermgr.c ../src/battery.c)
target_include_directories(test_powermgr PRIVATE ../src)
target_compile_options(test_powermgr PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_powermgr PRIVATE BATTERY_HOST_TEST)
target_link_options(test_powermgr PRIVATE -fsanitize=address,undefined)
add_test(NAME powermgr COMMAND test_powermgr)

add_executable(test_crc32 test_crc32.c ../src/crc32.c)  # the loader's image check
target_include_directories(test_crc32 PRIVATE ../src)
target_compile_options(test_crc32 PRIVATE ${HOST_FLAGS})
target_link_options(test_crc32 PRIVATE -fsanitize=address,undefined)
add_test(NAME crc32 COMMAND test_crc32)

# SCPI over USART0: the line ring, replies through the TX ring, base64 for binary ones, LOG?, on a fake UART
add_executable(test_uart_scpi test_uart_scpi.c ../src/uart_scpi.c ../src/line_rx.c ../src/log.c ../src/scpi.c ../src/uart_baud.c ../src/uart_flow.c)
target_include_directories(test_uart_scpi PRIVATE ../src)
target_compile_options(test_uart_scpi PRIVATE ${HOST_FLAGS})
target_link_options(test_uart_scpi PRIVATE -fsanitize=address,undefined)
set_target_properties(test_uart_scpi PROPERTIES C_STANDARD 11)
add_test(NAME uart_scpi COMMAND test_uart_scpi)

# The USART0 link rate (the fixed constant's register error, the counters' query) and the DMA receive ring on a fake counter
add_executable(test_uart_baud test_uart_baud.c ../src/uart_baud.c ../src/scpi.c)
add_executable(test_uart_rx test_uart_rx.c ../src/uart_rx.c ../src/line_rx.c)
add_executable(test_uart_flow test_uart_flow.c ../src/uart_flow.c)
foreach(t uart_baud uart_rx uart_flow)
  target_include_directories(test_${t} PRIVATE ../src)
  target_compile_options(test_${t} PRIVATE ${HOST_FLAGS})
  target_link_options(test_${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_${t} PROPERTIES C_STANDARD 11)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

add_executable(test_update test_update.c ../src/loader/update.c ../src/line_rx.c ../src/scpi.c ../src/crc32.c)  # fake flash
target_include_directories(test_update PRIVATE ../src ../src/loader)
target_compile_options(test_update PRIVATE ${HOST_FLAGS})
target_link_options(test_update PRIVATE -fsanitize=address,undefined)
set_target_properties(test_update PROPERTIES C_STANDARD 11)
add_test(NAME update COMMAND test_update)

add_executable(test_settings_log test_settings_log.c ../src/settings_log.c ../src/crc32.c)  # on a fake flash
target_include_directories(test_settings_log PRIVATE ../src)
target_compile_options(test_settings_log PRIVATE ${HOST_FLAGS})
target_link_options(test_settings_log PRIVATE -fsanitize=address,undefined)
set_target_properties(test_settings_log PROPERTIES C_STANDARD 11)
add_test(NAME settings_log COMMAND test_settings_log)

# The data flash: driver and write policy on a fake GD25Q64E (fake_dataflash.h: page and sector rules, busy time, power
# cuts that tear the op in progress), the settings ring over it, and the first boot's import of the internal pages.
# The "full" runs add the scatter tear model with more seeds and a second cut in the reboot.
add_executable(test_dataflash test_dataflash.c ../src/dataflash.c ../src/dataflash_policy.c ../src/settings_log.c ../src/crc32.c)
add_executable(test_dataflash_store test_dataflash_store.c ../src/dataflash.c ../src/dataflash_policy.c ../src/settings_log.c
  ../src/crc32.c)
add_executable(test_settings_import test_settings_import.c ../src/settings_import.c ../src/dflash_report.c ../src/dataflash.c
  ../src/dataflash_policy.c ../src/settings_log.c ../src/crc32.c)
add_executable(test_dflash_etest test_dflash_etest.c ../src/dflash_etest.c ../src/dataflash.c ../src/dataflash_policy.c
  ../src/settings_log.c ../src/crc32.c)
add_executable(test_shots test_shots.c ../src/shots.c ../src/shots_scpi.c ../src/scrpng.c ../src/png_enc.c ../src/scpi.c ../src/dataflash.c ../src/dataflash_policy.c
  ../src/settings_log.c ../src/crc32.c)
foreach(t dataflash dataflash_store settings_import dflash_etest shots)
  target_include_directories(test_${t} PRIVATE ../src)
  target_compile_options(test_${t} PRIVATE ${HOST_FLAGS})
  target_link_options(test_${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_${t} PROPERTIES C_STANDARD 11)
endforeach()
add_test(NAME dataflash COMMAND test_dataflash)
add_test(NAME dataflash_store COMMAND test_dataflash_store)
add_test(NAME dataflash_store_full COMMAND test_dataflash_store full)
add_test(NAME dflash_etest COMMAND test_dflash_etest)
add_test(NAME shots COMMAND test_shots)
add_test(NAME settings_import COMMAND test_settings_import)
add_test(NAME settings_import_full COMMAND test_settings_import full)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# The PNG encoder (src/png_enc.c): test_png_enc writes images, test_png_enc.py reads them back with zlib (CRCs, Adler-32, pixels)
add_executable(test_png_enc test_png_enc.c ../src/png_enc.c ../src/crc32.c)
target_include_directories(test_png_enc PRIVATE ../src)
target_compile_options(test_png_enc PRIVATE ${HOST_FLAGS})
target_link_options(test_png_enc PRIVATE -fsanitize=address,undefined)
set_target_properties(test_png_enc PROPERTIES C_STANDARD 11)
add_test(NAME png_enc COMMAND test_png_enc ${CMAKE_CURRENT_BINARY_DIR}/png-out)
add_test(NAME png_enc_read COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_png_enc.py ${CMAKE_CURRENT_BINARY_DIR}/png-out)
set_tests_properties(png_enc PROPERTIES FIXTURES_SETUP png_images)
set_tests_properties(png_enc_read PROPERTIES FIXTURES_REQUIRED png_images)

# The loader slots: stage 0's choice, the main image's slot writer with a power cut at every step, the flash ranges
foreach(t slots loader_update flash_policy)
  set(extra "")
  if(t STREQUAL slots)
    set(extra ../src/slots.c ../src/crc32.c)
  elseif(t STREQUAL loader_update)
    set(extra ../src/loader_update.c ../src/slots.c ../src/crc32.c ../src/flash_policy.c)
  else()
    set(extra ../src/flash_policy.c ../src/slots.c ../src/crc32.c)
  endif()
  add_executable(test_${t} test_${t}.c ${extra})
  target_include_directories(test_${t} PRIVATE ../src)
  target_compile_options(test_${t} PRIVATE ${HOST_FLAGS})
  target_link_options(test_${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_${t} PROPERTIES C_STANDARD 11)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

# loader_mgr.c: the main image's slot update policy, on a fake flash and the real mkslots.py's blobs
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fake_blobs.c ${CMAKE_CURRENT_BINARY_DIR}/fake_b.bin
  COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/make_fake_blobs.py ${CMAKE_CURRENT_BINARY_DIR}/fake_blobs.c
    ${CMAKE_CURRENT_BINARY_DIR}/fake_b.bin
  DEPENDS make_fake_blobs.py ../tools/mkslots.py ../tools/oslayout.py ../src/layout.h ../src/layout_v1.h)
add_custom_target(fake_blobs_gen DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/fake_blobs.c ${CMAKE_CURRENT_BINARY_DIR}/fake_b.bin)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fake_stage0.c
  COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/make_fake_stage0.py ${CMAKE_CURRENT_BINARY_DIR}/fake_stage0.c
  DEPENDS make_fake_stage0.py ../tools/mkstage0.py ../tools/oslayout.py ../src/layout.h ../src/layout_v1.h)
add_custom_target(fake_stage0_gen DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/fake_stage0.c)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/fake_blobs.c ${CMAKE_CURRENT_BINARY_DIR}/fake_stage0.c PROPERTIES GENERATED TRUE)
add_executable(test_loader_mgr test_loader_mgr.c ../src/loader_mgr.c ../src/loader_update.c ../src/slots.c
  ../src/flash_policy.c ../src/crc32.c ../src/scpi.c ${CMAKE_CURRENT_BINARY_DIR}/fake_blobs.c)
target_include_directories(test_loader_mgr PRIVATE ../src)
target_compile_definitions(test_loader_mgr PRIVATE FAKE_B_BIN="${CMAKE_CURRENT_BINARY_DIR}/fake_b.bin")
target_compile_options(test_loader_mgr PRIVATE ${HOST_FLAGS})
target_link_options(test_loader_mgr PRIVATE -fsanitize=address,undefined)
set_target_properties(test_loader_mgr PROPERTIES C_STANDARD 11)
add_dependencies(test_loader_mgr fake_blobs_gen)
add_test(NAME loader_mgr COMMAND test_loader_mgr)

# The migration image (docs/plan-layout.md 3, 4): stage0_update.c's classification, refusals, window order, retries,
# restore and a power cut at every step (boot_sim.h: what the unit does after each); then migrate.c and the whole flow
add_executable(test_stage0_update test_stage0_update.c ../src/migrate/stage0_update.c ../src/slots.c ../src/slots_v1.c
  ../src/crc32.c ../src/flash_policy.c)
target_include_directories(test_stage0_update PRIVATE ../src)
target_compile_options(test_stage0_update PRIVATE ${HOST_FLAGS})
target_link_options(test_stage0_update PRIVATE -fsanitize=address,undefined)
set_target_properties(test_stage0_update PROPERTIES C_STANDARD 11)
add_test(NAME stage0_update COMMAND test_stage0_update)

set(MIGRATE_SOURCES ../src/migrate/migrate.c ../src/migrate/stage0_update.c ../src/loader_mgr.c ../src/loader_update.c
  ../src/slots.c ../src/slots_v1.c ../src/flash_policy.c ../src/crc32.c ../src/scpi.c ../src/dataflash.c
  ../src/dataflash_policy.c ../src/settings_import.c ../src/settings_log.c ${CMAKE_CURRENT_BINARY_DIR}/fake_blobs.c
  ${CMAKE_CURRENT_BINARY_DIR}/fake_stage0.c)
foreach(t migrate migration_flow)
  add_executable(test_${t} test_${t}.c ${MIGRATE_SOURCES})
  add_dependencies(test_${t} fake_blobs_gen fake_stage0_gen)
  target_include_directories(test_${t} PRIVATE ../src)
  target_compile_definitions(test_${t} PRIVATE MIGRATE_FROM_V1 MIGRATE_HOST_TEST)
  target_compile_options(test_${t} PRIVATE ${HOST_FLAGS})
  target_link_options(test_${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_${t} PROPERTIES C_STANDARD 11)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

# mkinstall.py's image, read back by slots.c
add_executable(test_install_image test_install_image.c ../src/slots.c ../src/crc32.c)
target_include_directories(test_install_image PRIVATE ../src)
target_compile_options(test_install_image PRIVATE ${HOST_FLAGS})
target_link_options(test_install_image PRIVATE -fsanitize=address,undefined)
set_target_properties(test_install_image PROPERTIES C_STANDARD 11)
add_test(NAME mkinstall COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_mkinstall.py)
add_test(NAME install_image_write COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_mkinstall.py
  --write ${CMAKE_CURRENT_BINARY_DIR}/fake_install.bin)
add_test(NAME install_image COMMAND test_install_image ${CMAKE_CURRENT_BINARY_DIR}/fake_install.bin)
set_tests_properties(install_image_write PROPERTIES FIXTURES_SETUP fake_install)
set_tests_properties(install_image PROPERTIES FIXTURES_REQUIRED fake_install)

# The layout lives in src/layout.h only: linker scripts, tools/re/mcuflash.py and Tools-Bench oscupdate.py are
# checked against it
set(BENCH_TOOLS ${CMAKE_CURRENT_SOURCE_DIR}/../../Tools-Bench/hds25s/tools CACHE PATH "Tools-Bench hds25s/tools (oscupdate.py)")
add_test(NAME layout COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_layout.py --bench ${BENCH_TOOLS})
set_tests_properties(layout PROPERTIES SKIP_RETURN_CODE 77)

add_executable(test_layout_c test_layout.c)
target_include_directories(test_layout_c PRIVATE ../src)
target_compile_options(test_layout_c PRIVATE ${HOST_FLAGS})
target_link_options(test_layout_c PRIVATE -fsanitize=address,undefined)
set_target_properties(test_layout_c PROPERTIES C_STANDARD 11)
add_test(NAME layout_relations COMMAND test_layout_c)
add_test(NAME mkstage0 COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_mkstage0.py)

# mcuflash.py's check of what write-app may flash (synthetic images, no probe)
add_test(NAME mcuflash COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_mcuflash.py)

# The main image's word-wide memset, built here as os_memset and compared with the host's
add_executable(test_fastmem test_fastmem.c ../src/fastmem.c)
target_compile_definitions(test_fastmem PRIVATE FASTMEM_MEMSET=os_memset)
target_compile_options(test_fastmem PRIVATE ${HOST_FLAGS})
target_link_options(test_fastmem PRIVATE -fsanitize=address,undefined)
set_target_properties(test_fastmem PROPERTIES C_STANDARD 11)
add_test(NAME fastmem COMMAND test_fastmem)

# lcd_stream.c (the frame's DMA transfer as a state machine) on a fake channel
add_executable(test_lcd_stream test_lcd_stream.c ../src/lcd_stream.c)
target_include_directories(test_lcd_stream PRIVATE ../src)
target_compile_options(test_lcd_stream PRIVATE ${HOST_FLAGS})
target_link_options(test_lcd_stream PRIVATE -fsanitize=address,undefined)
set_target_properties(test_lcd_stream PROPERTIES C_STANDARD 11)
add_test(NAME lcd_stream COMMAND test_lcd_stream)

# UI toolkit (src/ui/): drawing, fonts, widgets, menus
set(UI_SOURCES ../src/ui/gfx.c ../src/ui/fonts.c ../src/ui/widgets.c ../src/ui/menu.c ../src/ui/menu_scope.c
  ../src/ui/scope_screen.c ../src/ui/meter_screen.c ../src/ui/gen_screen.c ../src/ui/loader_screen.c)
# The main image (and so the host tests) draws text with GFX_FAST; the loaders keep the original code
set_source_files_properties(../src/ui/gfx.c PROPERTIES COMPILE_DEFINITIONS GFX_FAST)
add_executable(test_ui test_ui.c ${UI_SOURCES})
target_include_directories(test_ui PRIVATE ../src)
target_compile_options(test_ui PRIVATE ${HOST_FLAGS})
target_link_options(test_ui PRIVATE -fsanitize=address,undefined)
set_target_properties(test_ui PROPERTIES C_STANDARD 11)
add_test(NAME ui COMMAND test_ui)

# GFX_FAST text against the original code: the same random scene through both, byte for byte (a copy of gfx.c
# without the define is the reference)
configure_file(../src/ui/gfx.c ${CMAKE_CURRENT_BINARY_DIR}/gfx_ref.c COPYONLY)
add_executable(gfx_scene_fast gfx_scene.c ../src/ui/gfx.c ../src/ui/fonts.c)
add_executable(gfx_scene_ref gfx_scene.c ${CMAKE_CURRENT_BINARY_DIR}/gfx_ref.c ../src/ui/fonts.c)
foreach(t gfx_scene_fast gfx_scene_ref)
  target_include_directories(${t} PRIVATE ../src ../src/ui)
  target_compile_options(${t} PRIVATE ${HOST_FLAGS})
  target_link_options(${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(${t} PROPERTIES C_STANDARD 11)
endforeach()
add_test(NAME gfx_fast COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_gfx_fast.py
  $<TARGET_FILE:gfx_scene_ref> $<TARGET_FILE:gfx_scene_fast>)

# Screen previews to PNG in build-host/ui-preview/ (needs zlib; skipped without it)
find_package(ZLIB)
if(ZLIB_FOUND)
  add_executable(ui_preview ui_preview.c ../src/png_enc.c ../src/crc32.c ${UI_SOURCES})
  target_include_directories(ui_preview PRIVATE ../src)
  target_compile_options(ui_preview PRIVATE -Wall -Wextra -Werror)
  target_link_libraries(ui_preview PRIVATE ZLIB::ZLIB)
  set_target_properties(ui_preview PROPERTIES C_STANDARD 11)
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/ui-preview)
  add_test(NAME ui_preview COMMAND ui_preview ${CMAKE_CURRENT_BINARY_DIR}/ui-preview)
  set_tests_properties(ui_preview PROPERTIES FIXTURES_SETUP preview_images)
  add_test(NAME ui_preview_png COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_png_enc.py ${CMAKE_CURRENT_BINARY_DIR}/ui-preview "*.fw.png")
  set_tests_properties(ui_preview_png PROPERTIES FIXTURES_REQUIRED preview_images)
endif()

# power_ui.c and gen_ui.c: releasing the power key leaves a number edit on the generator screen open (C7)
add_executable(test_power_ui test_power_ui.c ../src/power_ui.c ../src/gen_ui.c ${UI_SOURCES})
target_include_directories(test_power_ui PRIVATE ../src)
target_compile_options(test_power_ui PRIVATE ${HOST_FLAGS})
target_link_options(test_power_ui PRIVATE -fsanitize=address,undefined)
set_target_properties(test_power_ui PROPERTIES C_STANDARD 11)
add_test(NAME power_ui COMMAND test_power_ui)

# scope_keys.c (F1-F3 modes, arrows, holds) on scope.c with a fake FPGA; the UI sources give the names and number formats
add_executable(test_scope_keys test_scope_keys.c ../src/scope_keys.c ../src/scope.c ../src/cal.c ../src/timebase.c
  ../src/oscfmt.c ../src/scpi.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c ${UI_SOURCES})
target_include_directories(test_scope_keys PRIVATE ../src)
target_compile_options(test_scope_keys PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_link_options(test_scope_keys PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scope_keys PROPERTIES C_STANDARD 11)
add_test(NAME scope_keys COMMAND test_scope_keys)

# keyev.c: press, hold, repeat, release, injection
add_executable(test_keyev test_keyev.c ../src/keyev.c)
target_include_directories(test_keyev PRIVATE ../src)
target_compile_options(test_keyev PRIVATE ${HOST_FLAGS})
target_link_options(test_keyev PRIVATE -fsanitize=address,undefined)
set_target_properties(test_keyev PROPERTIES C_STANDARD 11)
add_test(NAME keyev COMMAND test_keyev)

# screenfreq.c: the period of synthetic screens
add_executable(test_screenfreq test_screenfreq.c ../src/screenfreq.c)
target_include_directories(test_screenfreq PRIVATE ../src)
target_compile_options(test_screenfreq PRIVATE ${HOST_FLAGS})
target_link_options(test_screenfreq PRIVATE -fsanitize=address,undefined)
set_target_properties(test_screenfreq PROPERTIES C_STANDARD 11)
add_test(NAME screenfreq COMMAND test_screenfreq)

# autoset.c on scope.c with a fake FPGA reporting a synthetic signal
add_executable(test_autoset test_autoset.c ../src/autoset.c ../src/scope_keys.c ../src/scope.c ../src/cal.c ../src/timebase.c
  ../src/oscfmt.c ../src/scpi.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c ${UI_SOURCES})
target_include_directories(test_autoset PRIVATE ../src)
target_compile_options(test_autoset PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_link_options(test_autoset PRIVATE -fsanitize=address,undefined)
set_target_properties(test_autoset PROPERTIES C_STANDARD 11)
add_test(NAME autoset COMMAND test_autoset)

# ilv.c: which interleave trims are valid
add_executable(test_ilv test_ilv.c ../src/ilv.c ../src/settings_log.c ../src/crc32.c)
target_include_directories(test_ilv PRIVATE ../src)
target_compile_options(test_ilv PRIVATE ${HOST_FLAGS})
target_link_options(test_ilv PRIVATE -fsanitize=address,undefined)
set_target_properties(test_ilv PROPERTIES C_STANDARD 11)
add_test(NAME ilv COMMAND test_ilv)

# busy_wait.h: the wait of a settings save on a running erase (C2: an even start time failed at once)
add_executable(test_busy_wait test_busy_wait.c)
target_include_directories(test_busy_wait PRIVATE ../src)
target_compile_options(test_busy_wait PRIVATE ${HOST_FLAGS})
target_link_options(test_busy_wait PRIVATE -fsanitize=address,undefined)
set_target_properties(test_busy_wait PROPERTIES C_STANDARD 11)
add_test(NAME busy_wait COMMAND test_busy_wait)

# The settings record loaded through settings.c's real block table (settings_record.c): every length an earlier build wrote
add_executable(test_record test_record.c ../src/settings_record.c ../src/settings_level.c ../src/ilv.c ../src/tcmeter.c ../src/tc.c ../src/meterfmt.c ../src/battery.c
  ../src/settings_log.c ../src/crc32.c)
target_include_directories(test_record PRIVATE ../src)
target_compile_options(test_record PRIVATE ${HOST_FLAGS})
target_compile_definitions(test_record PRIVATE BATTERY_HOST_TEST)
target_link_options(test_record PRIVATE -fsanitize=address,undefined)
set_target_properties(test_record PROPERTIES C_STANDARD 11)
add_test(NAME record COMMAND test_record)

# scope.c's interleave trims (B3, B4-B7, 5A, D0) on a fake FPGA
add_executable(test_scope_ilv test_scope_ilv.c ../src/scope.c ../src/cal.c ../src/timebase.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c)
target_include_directories(test_scope_ilv PRIVATE ../src)
target_compile_options(test_scope_ilv PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_link_options(test_scope_ilv PRIVATE -fsanitize=address,undefined)
set_target_properties(test_scope_ilv PROPERTIES C_STANDARD 11)
add_test(NAME scope_ilv COMMAND test_scope_ilv)

# selfcal.c on a model of the scope's two ADC halves and position DAC: the zero and image steps, refusals, restore
add_executable(test_selfcal test_selfcal.c ../src/selfcal.c ../src/ilv.c)
target_include_directories(test_selfcal PRIVATE ../src)
target_compile_options(test_selfcal PRIVATE ${HOST_FLAGS})
target_link_options(test_selfcal PRIVATE -fsanitize=address,undefined)
set_target_properties(test_selfcal PROPERTIES C_STANDARD 11)
add_test(NAME selfcal COMMAND test_selfcal)

# :SYSTem:TRIM through scpi.c over selfcal.c on a flat 0 V model
add_executable(test_selfcal_scpi test_selfcal_scpi.c ../src/selfcal_scpi.c ../src/selfcal.c ../src/scpi.c ../src/ilv.c)
target_include_directories(test_selfcal_scpi PRIVATE ../src)
target_compile_options(test_selfcal_scpi PRIVATE ${HOST_FLAGS})
target_link_options(test_selfcal_scpi PRIVATE -fsanitize=address,undefined)
set_target_properties(test_selfcal_scpi PROPERTIES C_STANDARD 11)
add_test(NAME selfcal_scpi COMMAND test_selfcal_scpi)

# The same with the real scope.c, deepread.c and gen.c on a fake FPGA and this unit's record (skipped without the dump):
# every setting back after a run, a refusal and a cancel
add_executable(test_selfcal_hw test_selfcal_hw.c ../src/selfcal_hw.c ../src/selfcal.c ../src/scope.c ../src/deepread.c
  ../src/gen.c ../src/cal.c ../src/timebase.c ../src/screenfreq.c ../src/ilv.c ../src/ctrfilter.c)
target_include_directories(test_selfcal_hw PRIVATE ../src)
target_compile_options(test_selfcal_hw PRIVATE ${HOST_FLAGS} "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_fpga.h"
  "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/fake_scope_env.h")
target_compile_definitions(test_selfcal_hw PRIVATE FLASH_DUMP="${FLASH_DUMP}")
target_link_options(test_selfcal_hw PRIVATE -fsanitize=address,undefined)
set_target_properties(test_selfcal_hw PROPERTIES C_STANDARD 11)
add_test(NAME selfcal_hw COMMAND test_selfcal_hw)
set_tests_properties(selfcal_hw PROPERTIES SKIP_RETURN_CODE 77)

# ctrfilter.c: which counter read to believe
add_executable(test_ctrfilter test_ctrfilter.c ../src/ctrfilter.c)
target_include_directories(test_ctrfilter PRIVATE ../src)
target_compile_options(test_ctrfilter PRIVATE ${HOST_FLAGS})
target_link_options(test_ctrfilter PRIVATE -fsanitize=address,undefined)
set_target_properties(test_ctrfilter PROPERTIES C_STANDARD 11)
add_test(NAME ctrfilter COMMAND test_ctrfilter)

# docs/keys-*.svg against tools/gen_key_svg.py's data (full: a doc check, not a firmware one)
add_test(NAME keys_svg COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_keys_svg.py)

# The scope's flow control against the BLE bridge's real flow.h and fifo.h (Tools-Bench beside this repo), on a model of the wire
# and a slow radio: a screenshot reply whole, nothing lost at the bridge (label "full": needs Tools-Bench)
set(BENCH_BRIDGE ${CMAKE_CURRENT_SOURCE_DIR}/../../Tools-Bench/hds25s/firmware/ble_bridge/main CACHE PATH "Tools-Bench ble_bridge/main (flow.h, fifo.h)")
if(EXISTS ${BENCH_BRIDGE}/flow.h)
  add_executable(test_flow_link test_flow_link.c ../src/uart_scpi.c ../src/uart_rx.c ../src/uart_flow.c ../src/line_rx.c ../src/log.c
    ../src/scpi.c ../src/uart_baud.c)
  target_include_directories(test_flow_link PRIVATE ../src ${BENCH_BRIDGE})
  target_compile_options(test_flow_link PRIVATE ${HOST_FLAGS})
  target_link_options(test_flow_link PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_flow_link PROPERTIES C_STANDARD 11)
  add_test(NAME flow_link COMMAND test_flow_link)
  set_tests_properties(flow_link PROPERTIES LABELS full)
else()
  message(STATUS "flow_link skipped: no Tools-Bench ble_bridge at ${BENCH_BRIDGE}")
endif()

# The composite USB device (docs/internals.md "Composite USB"): descriptors, FAT image, mass-storage state machine
add_executable(test_usb_desc test_usb_desc.c ../src/usb_desc.c)
add_executable(test_vfat test_vfat.c ../src/vfat.c)
add_executable(test_msc test_msc.c ../src/msc.c)
add_executable(test_usb_files test_usb_files.c ../src/usb_files.c ../src/vfat.c ../src/msc.c ../src/textwin.c ../src/log.c ../src/shots.c ../src/scrpng.c
  ../src/png_enc.c ../src/dataflash.c ../src/dataflash_policy.c ../src/settings_log.c ../src/crc32.c)
add_executable(test_scpi_chan test_scpi_chan.c ../src/scpi_chan.c ../src/scpi.c)
add_executable(test_zoyi_scpi test_zoyi_scpi.c ../src/zoyi_scpi.c ../src/wav_calc.c ../src/scpi.c ../src/oscfmt.c)
foreach(t usb_desc vfat msc usb_files scpi_chan zoyi_scpi)
  target_include_directories(test_${t} PRIVATE ../src)
  target_compile_options(test_${t} PRIVATE ${HOST_FLAGS})
  target_link_options(test_${t} PRIVATE -fsanitize=address,undefined)
  set_target_properties(test_${t} PROPERTIES C_STANDARD 11)
  add_test(NAME ${t} COMMAND test_${t})
endforeach()

add_test(NAME vfat_image COMMAND test_vfat ${CMAKE_CURRENT_BINARY_DIR}/vfat-out)
add_test(NAME vfat_read COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/test_vfat.py ${CMAKE_CURRENT_BINARY_DIR}/vfat-out)
set_tests_properties(vfat_image PROPERTIES FIXTURES_SETUP vfat_images)
set_tests_properties(vfat_read PROPERTIES FIXTURES_REQUIRED vfat_images)

# Label "full": slow, or needing the unit's flash dump or Tools-Bench. CI runs `ctest -LE full`;
# tools/release_check.sh runs everything before a release (owner, 2026-11-30).
set(FULL_TESTS shots keys_svg cal layout selfcal_hw loader_update dataflash_store_full settings_import_full migration_flow stage0_update)
foreach(i 0 1 2 3 4 5 levels)
  list(APPEND FULL_TESTS scope_vdiv_${i})
endforeach()
if(TARGET ui_preview)
  list(APPEND FULL_TESTS ui_preview ui_preview_png)
endif()
set_tests_properties(${FULL_TESTS} PROPERTIES LABELS full)
