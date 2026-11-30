// SPI0 as master on PA4 (CS), PA5 (SCK), PA6 (MISO), PA7 (MOSI): the bus of the data flash. Polled, main loop only.
#ifndef SPI_HW_H
#define SPI_HW_H

#include <stdint.h>

#include "dataflash.h"

#define SPI_HW_PRESCALER 8U  // SCK = PCLK2 / 8, as the SWD tools proved on the chip (tools/re/spi_xfer.S)

void spi_hw_init(void);                   // clocks, pins, SPI0; CS high
uint32_t spi_hw_hz(void);                 // SCK as configured
extern const struct df_bus spi_hw_bus;  // for df_init

#endif
