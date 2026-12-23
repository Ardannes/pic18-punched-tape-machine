#ifndef UART_H
#define UART_H

// ============================================================================
// EUSART1 HIBRIT (ASCII CLI + BINARY BAUDOT) HABERLESME MODULU (9600 @ 64 MHz)
// ============================================================================
extern volatile unsigned int8 xoff_sent;
extern volatile unsigned int8 pending_cmd;
extern volatile int1          rx_activity_evt;

void uart_init(void);
void uart_send(unsigned int8 data);
void uart_puts(char *s);
void uart_crlf(void);
void uart_put_u16(unsigned int16 val);
void uart_put_u32(unsigned int32 val);
void uart_put_s32(signed int32 val);
void uart_put_hex8(unsigned int8 val);
void uart_put_bin8(unsigned int8 val);

unsigned int8 uart_buffer_count(void);
unsigned int8 uart_has_data(void);
unsigned int8 uart_pop_byte(void);
unsigned int32 uart_last_rx_millis(void);
void uart_clear_rx(void);
void uart_service_flow(void);

#endif // UART_H
