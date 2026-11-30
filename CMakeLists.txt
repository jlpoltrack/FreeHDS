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

add_executable(app src/startup.c src/main.c src/modes.c src/board.c src/fpga.c src/lcd.c src/keys.c src/log.c
  src/meter.c src/scope.c src/gen.c src/scope_ui.c src/gen_ui.c src/battery.c src/power_ui.c)
target_sources(app PRIVATE src/hw.c src/usb.c src/scpi.c src/oscfmt.c src/osc_scpi.c src/cal.c src/timebase.c)  # these 4: host-tested
target_sources(app PRIVATE src/ui/gfx.c src/ui/fonts.c src/ui/widgets.c src/ui/menu.c src/ui/menu_scope.c
  src/ui/scope_screen.c src/ui/meter_screen.c src/ui/gen_screen.c)  # UI toolkit, host-tested
target_sources(app PRIVATE src/meterfmt.c src/meter_scpi.c src/meter_ui.c)  # meterfmt, meter_scpi: host-tested
target_sources(app PRIVATE src/deepread.c src/decode_scpi.c src/decode/decode.c src/decode/uart.c src/decode/i2c.c
  src/decode/spi.c)  # deep read and serial decode; deepread, decode_scpi, decode/: host-tested
if(BOOT_MODE)  # the first screen: MODE_SCOPE (default), MODE_METER or MODE_GEN
  target_compile_definitions(app PRIVATE BOOT_MODE=${BOOT_MODE})
endif()
target_compile_options(app PRIVATE -fstack-usage)  # .su files beside the objects, for the stack check
target_include_directories(app SYSTEM PRIVATE ${CMSIS_DIR}/CMSIS/Core/Include)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)
target_link_options(app PRIVATE -T${CMAKE_CURRENT_SOURCE_DIR}/ld/app.ld -Wl,-Map=app.map -Wl,--gc-sections
  -nostartfiles --specs=nano.specs --specs=nosys.specs)
set_target_properties(app PROPERTIES SUFFIX .elf LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ld/app.ld)
add_custom_command(TARGET app POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O binary app.elf app.bin
  COMMAND ${CMAKE_SIZE} app.elf)
