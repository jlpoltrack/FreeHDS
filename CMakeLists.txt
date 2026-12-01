cmake_minimum_required(VERSION 3.25)
set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/arm-none-eabi.cmake)
project(openscopemeter C ASM)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ARM CMSIS 5.9.0 Core headers (Apache-2.0), from ARM's own repository: only the files core_cm4.h needs,
# each pinned by hash (the whole repository is 260 MB). No GigaDevice code: see AGENTS.md.
set(CMSIS_REV 5.9.0)
set(CMSIS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/CMSIS_5-${CMSIS_REV})
set(CMSIS_FILES
  CMSIS/Core/Include/core_cm4.h f5b63d52dd1557b15ca414cb59c264f595a7b5669db2a5878dffe22f4caedc8c
  CMSIS/Core/Include/cmsis_version.h 184c19fd3ee73632edf35a0b4d49cd48be75fbf49e6ccb19d9db05fa83bea4b3
  CMSIS/Core/Include/cmsis_compiler.h b51963d271c1571ca3463654c76aa7ea50c4eac5d0a2710df10414ac64d9e0f8
  CMSIS/Core/Include/cmsis_gcc.h 43bfd1fe69fbbc2ca70aaf7d43cc3e20f16e0c7f66e1bdef9b51af6dc14b2617
  CMSIS/Core/Include/mpu_armv7.h 29206b52ee02290ed6f5a5415ebd4187de802cf176d9b3cb844390d8e5571372
  LICENSE.txt b40930bbcf80744c86c46a12bc9da056641d722716c378f5659b9e555ef833e1)
while(CMSIS_FILES)
  list(POP_FRONT CMSIS_FILES file hash)
  if(NOT EXISTS ${CMSIS_DIR}/${file})
    file(DOWNLOAD https://raw.githubusercontent.com/ARM-software/CMSIS_5/${CMSIS_REV}/${file} ${CMSIS_DIR}/${file}
      EXPECTED_HASH SHA256=${hash} TLS_VERIFY ON)
  endif()
  file(SHA256 ${CMSIS_DIR}/${file} got)
  if(NOT got STREQUAL hash)
    message(FATAL_ERROR "${CMSIS_DIR}/${file}: hash ${got}, expected ${hash}")
  endif()
endwhile()

# The firmware's sources, shared by the main image (app, layout V2) and the migration image (migrate: the same code
# linked at the V1 address, docs/plan-layout.md 3.1). Host-tested ones: see tests/CMakeLists.txt.
set(APP_SOURCES src/startup.c src/main.c src/modes.c src/board.c src/fpga.c src/lcd.c src/lcd_stream.c src/ui_time.c src/keys.c
  src/meter.c src/scope.c src/gen.c src/scope_ui.c src/scope_keys.c src/keyev.c src/autoset.c src/selfcal.c src/selfcal_hw.c src/selfcal_scpi.c src/gen_ui.c src/battery.c src/power_ui.c src/debug_scpi.c src/handoff.c
  src/powermgr.c src/settings.c src/settings_record.c src/settings_level.c src/flash.c
  src/flash_policy.c src/slots.c src/loader_update.c src/loader_mgr.c
  src/settings_log.c src/crc32.c src/log.c src/line_rx.c src/uart_scpi.c src/uart_baud.c src/uart_rx.c src/uart_dma.c src/uart_flow.c
  src/dataflash.c src/dataflash_policy.c src/settings_import.c src/dflash_report.c src/dflash_etest.c  # the data flash's settings ring
  src/zoyi_scpi.c src/wav_calc.c src/shots.c src/shots_scpi.c src/scrpng.c src/png_enc.c  # the Save key's screenshots (PNG) in the data flash
  src/spi_hw.c  # SPI0 and its pins
  src/uart_link.c  # USART0's interrupt and pins
  src/textwin.c src/fastmem.c src/hw.c src/usb.c src/scpi.c src/oscfmt.c src/osc_scpi.c src/cal.c src/timebase.c src/screenfreq.c src/ilv.c src/ctrfilter.c
  src/ui/gfx.c src/ui/fonts.c src/ui/widgets.c src/ui/menu.c src/ui/menu_scope.c
  src/ui/scope_screen.c src/ui/meter_screen.c src/ui/gen_screen.c  # UI toolkit, host-tested
  src/meterfmt.c src/meter_scpi.c src/meter_ui.c src/tc.c src/tcmeter.c
  src/deepread.c src/decode_scpi.c src/decode/decode.c src/decode/uart.c src/decode/i2c.c src/decode/spi.c)
# U15 command 05 (AC V as frequency) and PB0 as the charger input, both checked on the scope 2026-11-30
# (docs/re/hds2102s-custom-firmware.md, bringup-notes.md section 9); OFF compiles them out
option(METER_FREQ "Build with U15 command 05 (frequency on AC V)" ON)
option(METER_NOTES "Show the meter's SETTLING, FAILED and MISMATCH notes (off: no use to the user)" OFF)
option(BATTERY_PB0 "Build with PB0 read as the charger input" ON)
# SPI0 (data flash) clock divider: 4 = 30 MHz (default), 8 = 15 MHz, the fallback (src/spi_hw.h)
set(DATAFLASH_SCK_DIV 4 CACHE STRING "SPI0 prescaler of the data flash: 4 (30 MHz) or 8 (15 MHz)")
# The frame goes to the FPGA by DMA (src/lcd_stream.c, docs/internals.md "Frame path"); OFF sends it by the CPU as before
option(LCD_DMA "Stream the frame to the FPGA by DMA" ON)
# Linker scripts are preprocessed with src/layout.h, the one place the flash addresses live
function(preprocess_ld in out)
  cmake_parse_arguments(P "" "" "DEFS" ${ARGN})
  add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/${out}
    COMMAND ${CMAKE_C_COMPILER} -E -P -x c -DLINKER_SCRIPT ${P_DEFS} -I${CMAKE_SOURCE_DIR}/src
      ${CMAKE_SOURCE_DIR}/ld/${in} -o ${CMAKE_BINARY_DIR}/${out}
    DEPENDS ${CMAKE_SOURCE_DIR}/ld/${in} ${CMAKE_SOURCE_DIR}/src/layout.h ${CMAKE_SOURCE_DIR}/src/layout_v1.h VERBATIM)
  add_custom_target(${out}_target DEPENDS ${CMAKE_BINARY_DIR}/${out})
endfunction()

set(LOADER_VERSION "" CACHE STRING "Loader version for this build; empty: layout.h's LOADER_VERSION_DEFAULT")
set(LOADER_DEFS "")
if(LOADER_VERSION)
  set(LOADER_DEFS LOADER_VERSION=${LOADER_VERSION})
endif()
# The USART0 rate of the BLE bridge link (src/uart_baud.h: 460800). 921600 is an experiment: the bridge must be built with the
# same (Tools-Bench hds25s/docs/bridge-ota.md) and tools/check_layout.py then reports the difference from the header's default
set(UART_BAUD "" CACHE STRING "USART0 rate for this build, both images and loaders; empty: uart_baud.h's default")
if(UART_BAUD)
  add_compile_definitions(UART_LINK_BAUD=${UART_BAUD}U)
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Stage 0 (src/stage0/): the page Owon's bootloader jumps to, never updated; it picks a loader slot
preprocess_ld(stage0.ld.in stage0.ld)
add_executable(stage0 src/stage0/stage0.c src/slots.c src/crc32.c)
add_dependencies(stage0 stage0.ld_target)
target_include_directories(stage0 PRIVATE src)
target_include_directories(stage0 SYSTEM PRIVATE ${CMSIS_DIR}/CMSIS/Core/Include)
target_compile_options(stage0 PRIVATE -Wall -Wextra -Werror -ffreestanding)
target_link_options(stage0 PRIVATE -T${CMAKE_BINARY_DIR}/stage0.ld -Wl,-Map=stage0.map -Wl,--gc-sections
  -nostartfiles -nostdlib)
set_target_properties(stage0 PROPERTIES SUFFIX .elf LINK_DEPENDS ${CMAKE_BINARY_DIR}/stage0.ld)
add_custom_command(TARGET stage0 POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary --gap-fill 0xFF stage0.elf stage0.bin
  COMMAND ${CMAKE_SIZE} stage0.elf)

# The resident loader (src/loader/, docs/loader-and-updates.md), linked once per slot: loader_a.bin, loader_b.bin
function(add_loader name slot)
  preprocess_ld(loader.ld.in ${name}.ld DEFS -DLOADER_SLOT=${slot})
  add_executable(${name} src/loader/loader.c src/loader/update.c src/line_rx.c src/uart_baud.c src/uart_rx.c src/uart_dma.c src/loader/log_stub.c src/startup.c src/board.c
    src/hw.c src/keys.c src/usb.c src/scpi.c src/flash.c src/flash_policy.c src/crc32.c src/handoff.c src/lcd.c
    src/fpga.c src/ui/gfx.c src/ui/fonts.c src/ui/widgets.c src/ui/loader_screen.c)
  add_dependencies(${name} ${name}.ld_target)
  target_include_directories(${name} PRIVATE src)
  target_compile_definitions(${name} PRIVATE FLASH_FOR_LOADER LOADER_SLOT=${slot} ${LOADER_DEFS})
  target_include_directories(${name} SYSTEM PRIVATE ${CMSIS_DIR}/CMSIS/Core/Include)
  target_compile_options(${name} PRIVATE -Wall -Wextra -Werror -fstack-usage)
  target_link_options(${name} PRIVATE -T${CMAKE_BINARY_DIR}/${name}.ld -Wl,-Map=${name}.map
    -Wl,--gc-sections -nostartfiles --specs=nano.specs --specs=nosys.specs)
  set_target_properties(${name} PROPERTIES SUFFIX .elf LINK_DEPENDS ${CMAKE_BINARY_DIR}/${name}.ld)
  add_custom_command(TARGET ${name} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary ${name}.elf ${name}.bin
    COMMAND ${CMAKE_SIZE} ${name}.elf)
endfunction()
add_loader(loader_a 0)
add_loader(loader_b 1)

# The main image carries both links, to write the slot stage 0 is not using (src/loader_mgr.c)
add_custom_command(OUTPUT loader_blobs.c
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkslots.py loader_a.bin loader_b.bin loader_blobs.c
  DEPENDS loader_a loader_b ${CMAKE_SOURCE_DIR}/tools/mkslots.py ${CMAKE_SOURCE_DIR}/tools/oslayout.py)
add_custom_target(loader_blobs DEPENDS ${CMAKE_BINARY_DIR}/loader_blobs.c)
set_source_files_properties(${CMAKE_BINARY_DIR}/loader_blobs.c PROPERTIES GENERATED TRUE)

# One image from APP_SOURCES: NAME (app or migrate), its linker script and what is defined for it
function(add_app name)
  cmake_parse_arguments(A "COMPOSITE" "" "EXTRA_SOURCES;DEFS" ${ARGN})
  set(sources ${APP_SOURCES})
  if(A_COMPOSITE)  # the vendor interface, a read-only drive and a serial port (usb_comp.c) instead of usb.c, which the loaders keep
    list(REMOVE_ITEM sources src/usb.c)
    list(APPEND sources src/usb_comp.c src/usb_desc.c src/msc.c src/vfat.c src/usb_files.c src/usb_info.c src/scpi_chan.c)
  endif()
  add_executable(${name} ${sources} ${A_EXTRA_SOURCES} ${CMAKE_BINARY_DIR}/loader_blobs.c)
  add_dependencies(${name} loader_blobs)
  target_compile_definitions(${name} PRIVATE FLASH_FOR_APP ${A_DEFS})  # flash.c: one loader slot (dataflash.c: dataflash_policy.c)
  if(BOOT_MODE)  # the first screen: MODE_SCOPE (default), MODE_METER or MODE_GEN
    target_compile_definitions(${name} PRIVATE BOOT_MODE=${BOOT_MODE})
  endif()
  if(LCD_DMA)
    target_compile_definitions(${name} PRIVATE LCD_DMA)
  endif()
  if(A_COMPOSITE)
    target_compile_definitions(${name} PRIVATE USB_COMPOSITE)
  endif()
  target_compile_definitions(${name} PRIVATE SCPI_MAX_TABLES=16)  # 12 on the loaders (their code is unchanged)
  target_compile_definitions(${name} PRIVATE GFX_FAST)  # ui/gfx.c's run-based text and its timing hook; the loaders keep the old code
  if(NOT DATAFLASH_SCK_DIV EQUAL 4)
    target_compile_definitions(${name} PRIVATE SPI_HW_PRESCALER=${DATAFLASH_SCK_DIV}U)
  endif()
  if(NOT METER_FREQ)
    target_compile_definitions(${name} PRIVATE METER_FREQ_ENABLE=0)
  endif()
  if(METER_NOTES)
    target_compile_definitions(${name} PRIVATE METER_NOTES=1)
  endif()
  if(NOT BATTERY_PB0)
    target_compile_definitions(${name} PRIVATE BATTERY_PB0_ENABLE=0)
  endif()
  set(defs "")
  if("MIGRATE_FROM_V1" IN_LIST A_DEFS)
    set(defs DEFS -DMIGRATE_FROM_V1)
  endif()
  preprocess_ld(app.ld.in ${name}.ld ${defs})
  add_dependencies(${name} ${name}.ld_target)
  target_include_directories(${name} PRIVATE src)
  target_compile_options(${name} PRIVATE -fstack-usage)  # .su files beside the objects, for the stack check
  target_include_directories(${name} SYSTEM PRIVATE ${CMSIS_DIR}/CMSIS/Core/Include)
  target_compile_options(${name} PRIVATE -Wall -Wextra -Werror -Wdouble-promotion -fno-merge-constants)  # strings stay in their file's .rodata: ld/app.ld.in places by file
  # Optimisation: CMake adds its own -O3 after the toolchain's flags, so every image was built at -O3. The app is -Os
  # now (a third smaller); the files below, timed by hardware (bus, flash, USB, handoff spin, readouts), stay -O3,
  # and HOT (src/hot.h) keeps single functions of other files there.
  target_compile_options(${name} PRIVATE -Os)
  target_link_options(${name} PRIVATE -T${CMAKE_BINARY_DIR}/${name}.ld -Wl,-Map=${name}.map -Wl,--gc-sections
    -nostartfiles --specs=nano.specs --specs=nosys.specs)
  set_target_properties(${name} PROPERTIES SUFFIX .elf LINK_DEPENDS ${CMAKE_BINARY_DIR}/${name}.ld)
  add_custom_command(TARGET ${name} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary ${name}.elf ${name}.bin
    COMMAND ${CMAKE_SIZE} ${name}.elf)
endfunction()
set(O3_FILES src/startup.c src/board.c src/keys.c src/fpga.c src/lcd.c src/usb.c src/uart_link.c src/line_rx.c
  src/usb_comp.c src/flash.c src/crc32.c src/handoff.c src/battery.c src/gen.c src/deepread.c src/decode_scpi.c src/screenfreq.c
  src/decode/decode.c src/decode/uart.c src/decode/i2c.c src/decode/spi.c src/ui/gfx.c)
set_source_files_properties(${O3_FILES} PROPERTIES COMPILE_OPTIONS -O3)
# Our own memset (newlib-nano's is a byte loop): not to be turned back into a call to itself
set_source_files_properties(src/fastmem.c PROPERTIES COMPILE_OPTIONS "-O3;-ffreestanding;-fno-tree-loop-distribute-patterns")

add_app(app COMPOSITE)

# The migration image M (docs/plan-layout.md 3.1, docs/install-recovery.md section 7): the same firmware linked at the
# V1 main image address, so an old loader installs it; it writes the V2 loader slots, may rewrite stage 0 on command
# and imports the V1 settings pages. The stage 0 blobs come from tools/mkstage0.py (the new page, the known old ones).
add_custom_command(OUTPUT stage0_blobs.c
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkstage0.py stage0.bin ${CMAKE_SOURCE_DIR}/tools/stage0_old
    stage0_blobs.c
  DEPENDS stage0 ${CMAKE_SOURCE_DIR}/tools/mkstage0.py ${CMAKE_SOURCE_DIR}/tools/oslayout.py)
set_source_files_properties(${CMAKE_BINARY_DIR}/stage0_blobs.c PROPERTIES GENERATED TRUE)
add_app(migrate DEFS MIGRATE_FROM_V1 SETTINGS_IMPORT_V1
  EXTRA_SOURCES src/migrate/migrate.c src/migrate/stage0_update.c src/migrate/bench.c src/slots_v1.c
    ${CMAKE_BINARY_DIR}/stage0_blobs.c)

add_custom_command(OUTPUT install.bin
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkinstall.py stage0.bin loader_a.bin loader_b.bin app.bin
    install.bin
  DEPENDS stage0 loader_a loader_b app ${CMAKE_SOURCE_DIR}/tools/mkinstall.py ${CMAKE_SOURCE_DIR}/tools/oslayout.py)
add_custom_target(install_image ALL DEPENDS install.bin)
add_custom_command(OUTPUT migrate_check.stamp
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/mkmigrate.py migrate.bin stage0.bin loader_a.bin
  COMMAND ${CMAKE_COMMAND} -E touch migrate_check.stamp
  DEPENDS migrate stage0 loader_a ${CMAKE_SOURCE_DIR}/tools/mkmigrate.py ${CMAKE_SOURCE_DIR}/tools/oslayout.py)
add_custom_target(migrate_image ALL DEPENDS migrate_check.stamp)
