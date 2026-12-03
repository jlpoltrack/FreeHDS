# ESP32-C3 Super Mini inside the HDS25S: BLE (Nordic UART Service) <-> the scope's internal UART, power-managed.
# Build and flash with ../../tools/idf.sh (ESP-IDF 6.1.1); settings in sdkconfig.defaults.
cmake_minimum_required(VERSION 3.16)
set(COMPONENTS main)  # only main and what it REQUIRES: no Wi-Fi in the build
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ble_bridge)
