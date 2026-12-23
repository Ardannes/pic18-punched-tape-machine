#include "registers.h"
#include "config.h"
#include "uart.h"

static volatile unsigned int8 rx_buffer[RX_BUFFER_SIZE];
static volatile unsigned int8 rx_head  = 0;
static volatile unsigned int8 rx_tail  = 0;
static volatile int1          xoff_req = 0;

volatile unsigned int8 xoff_sent       = 0;
volatile unsigned int8 pending_cmd     = 0;
volatile int1          rx_activity_evt = 0;

void uart_init(void) {
    // 9600 Baud @ 64 MHz: BRGH1=1, BRG16_1=1 -> SPBRG = 1666 (0x0682) -> 9598.08 baud
    BRG16_1 = 1;
    BRGH1   = 1;
    SYNC1   = 0;
    SPBRG1  = 0x82;
    SPBRGH1 = 0x06;
    TXEN1   = 1;
    CREN1   = 1;
    SPEN1   = 1;
}

void uart_send(unsigned int8 data) {
    while (!TX1IF) { }
    TXREG1 = data;
}

void uart_puts(char *s) {
    unsigned int8 i = 0;
    while (s[i] != '\0') {
        uart_send((unsigned int8)s[i]);
        i++;
    }
}

void uart_crlf(void) {
    uart_send('\r');
    uart_send('\n');
}

void uart_put_u32(unsigned int32 val) {
    char buf[11];
    unsigned int8 n = 0;

    if (val == 0) {
        uart_send('0');
        return;
    }
    while (val > 0 && n < 10) {
        buf[n++] = '0' + (unsigned int8)(val % 10);
        val = val / 10;
    }
    while (n > 0) {
        n--;
        uart_send((unsigned int8)buf[n]);
    }
}

void uart_put_u16(unsigned int16 val) {
    uart_put_u32((unsigned int32)val);
}

void uart_put_s32(signed int32 val) {
    if (val < 0) {
        uart_send('-');
        uart_put_u32((unsigned int32)(-val));
    } else {
        uart_put_u32((unsigned int32)val);
    }
}

void uart_put_hex8(unsigned int8 val) {
    unsigned int8 hi = (val >> 4) & 0x0F;
    unsigned int8 lo = val & 0x0F;
    uart_send((hi < 10) ? ('0' + hi) : ('A' + (hi - 10)));
    uart_send((lo < 10) ? ('0' + lo) : ('A' + (lo - 10)));
}

void uart_put_bin8(unsigned int8 val) {
    unsigned int8 b;
    for (b = 8; b > 0; b--) {
        uart_send(((val >> (b - 1)) & 0x01) ? '1' : '0');
    }
}

unsigned int8 uart_buffer_count(void) {
    unsigned int8 h;
    unsigned int8 t;
    RC1IE = 0;
    h = rx_head;
    t = rx_tail;
    RC1IE = 1;
    return (h - t) & RX_BUFFER_MASK;
}

unsigned int8 uart_has_data(void) {
    return (rx_head != rx_tail) ? 1 : 0;
}

unsigned int8 uart_pop_byte(void) {
    unsigned int8 data = rx_buffer[rx_tail];
    rx_tail = (rx_tail + 1) & RX_BUFFER_MASK;
    return data;
}

unsigned int32 uart_last_rx_millis(void) {
    unsigned int32 snap;
    RC1IE = 0;
    snap  = g_last_rx_tick;
    RC1IE = 1;
    return snap;
}

void uart_clear_rx(void) {
    RC1IE    = 0;
    rx_head  = 0;
    rx_tail  = 0;
    xoff_req = 0;
    RC1IE    = 1;
    if (xoff_sent) {
        uart_send(XON);
        xoff_sent = 0;
    }
}

void uart_service_flow(void) {
    if (xoff_req && !xoff_sent) {
        xoff_req  = 0;
        xoff_sent = 1;
        uart_send(XOFF);
    } else if (xoff_sent && (uart_buffer_count() < XON_THRESHOLD)) {
        xoff_sent = 0;
        uart_send(XON);
    }
}

// ============================================================================
// EUSART1 ALMA KESMESI (#INT_RDA - Hibrit: Binary Akis & ASCII CLI Tamponu)
// ============================================================================
#INT_RDA
void rx_isr(void) {
    unsigned int8 data;
    unsigned int8 next_head;
    unsigned int8 used;

    if (OERR1) {
        CREN1 = 0;
        CREN1 = 1;
    }

    while (RC1IF) {
        if (FERR1) {
            data = RCREG1;  // Framing hatali / break darbesini yut
            continue;
        }
        data = RCREG1;
        g_last_rx_tick  = system_tick;
        rx_activity_evt = 1;

        if (g_binary_mode) {
            // Binary moddayken Bit 5 == 1 olan baytlar ('p','r','w','s','c','f') anlik kontrol komutudur
            if (data & 0x20) {
                if (data >= 'A' && data <= 'Z') {
                    data = data + 32;
                }
                pending_cmd = data;
                if (data == CMD_STOP || data == CMD_READ || data == CMD_REWIND) {
                    g_binary_mode = 0;
                }
            } else {
                next_head = (rx_head + 1) & RX_BUFFER_MASK;
                if (next_head != rx_tail) {
                    rx_buffer[rx_head] = data;
                    rx_head = next_head;
                }
                used = (rx_head - rx_tail) & RX_BUFFER_MASK;
                if ((used >= XOFF_THRESHOLD) && !xoff_sent) {
                    xoff_req = 1;
                }
            }
        } else {
            // ASCII CLI modunda tum baytlar ana dongudeki cli_task() yorumlayicisina girer
            next_head = (rx_head + 1) & RX_BUFFER_MASK;
            if (next_head != rx_tail) {
                rx_buffer[rx_head] = data;
                rx_head = next_head;
            }
        }
    }
}
