cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(weecorder)

# Firmware version string reported by BLE STATUS (fw=) and USB INFO (fw=):
# git describe of the working tree at configure time plus the build date.
# A pristine build (or any reconfigure) refreshes it.
execute_process(
  COMMAND git describe --always --dirty --tags
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  OUTPUT_VARIABLE WEE_GIT_DESC
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_QUIET)
if(NOT WEE_GIT_DESC)
  set(WEE_GIT_DESC "unknown")
endif()
string(TIMESTAMP WEE_BUILD_DATE "%Y%m%d")
target_compile_definitions(app PRIVATE
  WEE_FW_VERSION="${WEE_GIT_DESC}-${WEE_BUILD_DATE}")
message(STATUS "Weecorder firmware version: ${WEE_GIT_DESC}-${WEE_BUILD_DATE}")

target_sources(app PRIVATE
  src/main.c
  src/acquisition.c
  src/storage.c
  src/leds.c
  src/usb_offload.c
  src/battery.c
  src/ble_ctrl.c
  src/afe.c
  src/headboard.c
  src/imu.c
  src/gauge.c
  src/stats.c
  src/check.c
)
