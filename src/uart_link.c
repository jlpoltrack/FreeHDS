// USART0 (PA9 TX, PA10 RX, 115200 8N1) on the internal header, where the BLE bridge sits: the interrupt moves
// bytes between the USART and uart_scpi.c's rings; nothing else happens here.
#include "board.h"
#include "hw.h"
#include "uart_scpi.h"

void uart_scpi_kick(void) { USART_CTL0(USART0) |= USART_CTL0_TBEIE; }

void USART0_IRQHandler(void) {
    uint32_t stat = USART_STAT0(USART0);
    if (stat & (USART_STAT0_RBNE | USART_STAT0_ORERR)) {  // reading DATA after STAT0 clears both
        char c = (char)USART_DATA(USART0);
        uart_scpi_rx(c, (stat & (USART_STAT0_ORERR | USART_STAT0_FERR | USART_STAT0_NERR)) != 0);
    }
    if ((USART_CTL0(USART0) & USART_CTL0_TBEIE) && (stat & USART_STAT0_TBE)) {
        uint8_t b;
        if (uart_scpi_tx_pop(&b)) USART_DATA(USART0) = b;
        else USART_CTL0(USART0) &= ~USART_CTL0_TBEIE;
    }
}

void uart_link_init(void) {
    RCU_APB2EN |= RCU_APB2_PA;
    RCU_APB2EN |= RCU_APB2_USART0;
    usart_init(USART0, 115200U);  // RCU reset first: drops whatever the bootloader left
    // TX idles high once the pin is the USART's: the bridge reads a low line as "scope off" and sleeps
    gpio_config(GPIOA, GPIO_PIN_9, GPIO_AF_PP | GPIO_50MHZ);
    gpio_config(GPIOA, GPIO_PIN_10, GPIO_IN_FLOATING);
    NVIC_SetPriority(USART0_IRQn, IRQ_PRIO);
    NVIC_EnableIRQ(USART0_IRQn);
}
