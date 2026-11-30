// USART0 (PA9 TX, PA10 RX, 8N1 at UART_LINK_BAUD) on the internal header, where the BLE bridge sits. Reception is DMA
// into a ring (uart_dma.c) that the main loop drains with uart_link_poll(); the transmit interrupt moves bytes from
// uart_scpi.c's ring to the USART, nothing else happens here.
#include "board.h"
#include "hw.h"
#include "uart_baud.h"
#include "uart_dma.h"
#include "uart_scpi.h"

void uart_scpi_kick(void) { USART_CTL0(USART0) |= USART_CTL0_TBEIE; }

void USART0_IRQHandler(void) {  // transmit only: RBNEIE is off
    if ((USART_CTL0(USART0) & USART_CTL0_TBEIE) && (USART_STAT0(USART0) & USART_STAT0_TBE)) {
        uint8_t b;
        if (uart_scpi_tx_pop(&b)) USART_DATA(USART0) = b;
        else USART_CTL0(USART0) &= ~USART_CTL0_TBEIE;
    }
}

void uart_link_poll(void) {
    uart_scpi_flow_tick(board_millis(), uart_dma_stats());
    uart_dma_poll(uart_scpi_rx);
}
const struct uart_stats *uart_link_stats(void) { return uart_dma_stats(); }

void uart_link_init(void) {
    RCU_APB2EN |= RCU_APB2_PA;
    RCU_APB2EN |= RCU_APB2_USART0;
    usart_init(USART0, UART_LINK_BAUD);  // RCU reset first: drops whatever the bootloader left
    // TX idles high once the pin is the USART's: the bridge reads a low line as "scope off" and sleeps
    gpio_config(GPIOA, GPIO_PIN_9, GPIO_AF_PP | GPIO_50MHZ);
    gpio_config(GPIOA, GPIO_PIN_10, GPIO_IN_FLOATING);
    uart_dma_start();
    uart_dma_set_ctl(uart_scpi_flow_ctl);  // XON and XOFF from the bridge
    NVIC_SetPriority(USART0_IRQn, IRQ_PRIO);
    NVIC_EnableIRQ(USART0_IRQn);
}
