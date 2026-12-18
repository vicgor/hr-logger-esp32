#pragma once

#include <TFT_eSPI.h>

// With TFT_eSPI 2.5.43 the default SPI_PORT can resolve to Arduino's
// logical FSPI index 0, making SPI_USER_REG point at address 0x10.
static_assert(REG_SPI_BASE(SPI_PORT) == DR_REG_SPI2_BASE,
              "ESP32-S3 display requires SPI2 registers (-DUSE_FSPI_PORT)");
