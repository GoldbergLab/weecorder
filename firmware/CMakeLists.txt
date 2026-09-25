cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(weecorder)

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
