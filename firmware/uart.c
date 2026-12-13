#include "registers.h"
#include "config.h"
#include "uart.h"

// ==========================================
// UART TAMPON VE DURUM DEĞİŞKENLERİ
// ==========================================
static volatile unsigned int8 rx_buffer[RX_BUFFER_SIZE];
static volatile unsigned int8 rx_head = 0;
static volatile unsigned int8 rx_tail = 0;

volatile unsigned int8 xoff_sent   = 0;
volatile unsigned int8 pending_cmd = 0;

void uart_init(void) {
    // 9600 Baud @ 16 MHz (BRGH=1, BRG16=0 -> SPBRG1 = 103)
    BRGH1  = 1;
    SYNC1  = 0;
    SPEN1  = 1;
    CREN1  = 1;
    TXEN1  = 1;
    SPBRG1  = 103;
    SPBRGH1 = 0;
}

void uart_send(unsigned int8 data) {
    while (!TX1IF) clear_wdt_custom();
    TXREG1 = data;
}

unsigned int8 uart_buffer_count(void) {
    if (rx_head >= rx_tail) {
        return (rx_head - rx_tail);
    }
    return (RX_BUFFER_SIZE - rx_tail + rx_head);
}

unsigned int8 uart_has_data(void) {
    return (rx_head != rx_tail) ? 1 : 0;
}

unsigned int8 uart_pop_byte(void) {
    unsigned int8 data = rx_buffer[rx_tail];
    rx_tail = (rx_tail + 1) % RX_BUFFER_SIZE;
    return data;
}

void uart_clear_rx(void) {
    rx_head = 0;
    rx_tail = 0;
    if (xoff_sent) {
        uart_send(XON);
        xoff_sent = 0;
    }
}

void uart_check_xon(void) {
    if (xoff_sent && uart_buffer_count() < XON_THRESHOLD) {
        uart_send(XON);
        xoff_sent = 0;
    }
}

// ==========================================
// UART ALMA KESMESİ (RX ISR)
// ==========================================
#INT_RDA
void rx_isr(void) {
    if (OERR1) {
        CREN1 = 0;
        CREN1 = 1;
    }
    if (RC1IF) {
        unsigned int8 data = RCREG1;

        // Bit 5 == 1 -> PC Kontrol Komutu (veri tamponuna girmez)
        if (data & 0x20) {
            pending_cmd = data;
        } else {
            // Bit 5 == 0 -> Zımbalanacak 8-bit şerit çerçevesi
            unsigned int8 next_head = (rx_head + 1) % RX_BUFFER_SIZE;
            if (next_head != rx_tail) {
                rx_buffer[rx_head] = data;
                rx_head = next_head;
            }
            // Tampon dolmaya yaklaştıysa XOFF gönder
            if (uart_buffer_count() > XOFF_THRESHOLD && !xoff_sent) {
                uart_send(XOFF);
                xoff_sent = 1;
            }
        }
        idle_timer = system_tick;
    }
}
