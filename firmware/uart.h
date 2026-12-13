#ifndef UART_H
#define UART_H

// ==========================================
// EUSART1 HABERLEŞME VE AKIŞ KONTROL MODÜLÜ
// Pinler: RC6 = TX1, RC7 = RX1 (9600 Baud)
// ==========================================
extern volatile unsigned int8 xoff_sent;
extern volatile unsigned int8 pending_cmd;

void uart_init(void);
void uart_send(unsigned int8 data);
unsigned int8 uart_buffer_count(void);
unsigned int8 uart_has_data(void);
unsigned int8 uart_pop_byte(void);
void uart_clear_rx(void);
void uart_check_xon(void);

#endif // UART_H
