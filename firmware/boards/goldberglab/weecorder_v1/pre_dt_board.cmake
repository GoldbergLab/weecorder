# SPDX-License-Identifier: Apache-2.0
# Same as the Nordic DK boards: the nRF52840 SoC dtsi has overlapping unit
# addresses (power/clock/bprot, acl/flash-controller) by design.
list(APPEND EXTRA_DTC_FLAGS "-Wno-unique_unit_address_if_enabled")
