#include <18F46K22.h>
#fuses INTRC_IO, WDT, WDT1024, PUT, NOPROTECT, BROWNOUT, NOMCLR, LVP
#use delay(clock=16000000)

// ==========================================
// REGISTER TANIMLAMALARI (#byte / #bit)
// ==========================================
#byte OSCCON = 0xFD3

#byte ANSELA = 0xF38; #byte ANSELB = 0xF39; #byte ANSELC = 0xF3A; #byte ANSELD = 0xF3B; #byte ANSELE = 0xF3C
#byte PORTA = 0xF80; #byte TRISA = 0xF92; #byte LATA  = 0xF89
#byte PORTB = 0xF81; #byte TRISB = 0xF93; #byte LATB  = 0xF8A
#byte PORTC = 0xF82; #byte TRISC = 0xF94; #byte LATC  = 0xF8B
#byte PORTD = 0xF83; #byte TRISD = 0xF95; #byte LATD  = 0xF8C

#byte INTCON  = 0xFF2
#bit  GIE     = INTCON.7
#bit  PEIE    = INTCON.6
#bit  TMR0IE  = INTCON.5
#bit  TMR0IF  = INTCON.2

#byte T0CON  = 0xFD5; #byte TMR0L  = 0xFD6

#byte EECON1 = 0xFA6
#bit  EEPGD  = EECON1.7; #bit  CFGS   = EECON1.6; #bit  WREN   = EECON1.2; #bit  WR     = EECON1.1; #bit  RD     = EECON1.0
#byte EECON2 = 0xFA7; #byte EEDATA = 0xFA8; #byte EEADR  = 0xFA9; #byte EEADRH = 0xFAA

#byte SPBRG1   = 0xFAF; #byte SPBRGH1  = 0xFB0; #byte TXSTA1   = 0xFAC
#bit  TXEN1    = TXSTA1.5; #bit  BRGH1    = TXSTA1.2; #bit  SYNC1    = TXSTA1.4
#byte RCSTA1   = 0xFAB
#bit  SPEN1    = RCSTA1.7; #bit  CREN1    = RCSTA1.4
#byte TXREG1   = 0xFAD; #byte RCREG1   = 0xFAE; #byte PIR1     = 0xF9E
#bit  RC1IF    = PIR1.5; #bit  TX1IF    = PIR1.4; #byte PIE1     = 0xF9D; #bit  RC1IE    = PIE1.5
#byte BAUDCON1 = 0xFB8; #bit  WUE      = BAUDCON1.1

// HLVD (High/Low-Voltage Detect) Register'ları
#byte HLVDCON = 0xFA2
#bit  HLVDEN  = HLVDCON.4
#byte PIR2    = 0xFA1
#bit  HLVDIF  = PIR2.2
#byte PIE2    = 0xFA0
#bit  HLVDIE  = PIE2.2

// ==========================================
// DEĞİŞKENLER VE AKIŞ KONTROLÜ
// ==========================================
typedef enum { STATE_IDLE=0, STATE_RECEIVING=1, STATE_PUNCHING=2, STATE_READING=3, STATE_SLEEP=4 } SystemState;
volatile SystemState current_state = STATE_IDLE;
volatile unsigned int32 system_tick = 0;
volatile unsigned int32 idle_timer = 0;

#define RX_BUFFER_SIZE 128
volatile unsigned int8 rx_buffer[RX_BUFFER_SIZE];
volatile unsigned int8 rx_head = 0;
volatile unsigned int8 rx_tail = 0;

#define XON  0x11
#define XOFF 0x13
volatile unsigned int8 xoff_sent = 0;

#define BUFFER_COUNT ((rx_head >= rx_tail) ? (rx_head - rx_tail) : (RX_BUFFER_SIZE - rx_tail + rx_head))

#define EEPROM_DATA_START 0x010
#define EEPROM_DATA_END   0x3FF
unsigned int16 eeprom_head = EEPROM_DATA_START; 
unsigned int16 eeprom_tail = EEPROM_DATA_START; 

#define EEPROM_ADDR_STATE   0x00
#define EEPROM_ADDR_HEAD_L  0x01
#define EEPROM_ADDR_HEAD_H  0x02
#define EEPROM_ADDR_TAIL_L  0x03
#define EEPROM_ADDR_TAIL_H  0x04

// ==========================================
// TEMEL FONKSİYONLAR VE KESMELER
// ==========================================
void clear_wdt_custom(void) { #asm clrwdt #endasm }
void sleep_mcu_custom(void) { #asm sleep #endasm }

void uart_send(unsigned int8 data) {
    while(!TX1IF) clear_wdt_custom();
    TXREG1 = data;
}

#INT_TIMER0
void timer0_isr(void) {
    TMR0IF = 0; TMR0L = 225; system_tick++;
}

#INT_RDA
void rx_isr(void) {
    if (RC1IF) {
        unsigned int8 data = RCREG1;
        unsigned int8 next_head = (rx_head + 1) % RX_BUFFER_SIZE;
        if (next_head != rx_tail) {
            rx_buffer[rx_head] = data;
            rx_head = next_head;
        }
        
        // Donanımsal Akış Kontrolü (XON/XOFF)
        if (BUFFER_COUNT > 100 && !xoff_sent) {
            uart_send(XOFF);
            xoff_sent = 1;
        }
        idle_timer = system_tick;
    }
}

unsigned int8 eeprom_read_custom(unsigned int16 address) {
    EEADR = (address & 0xFF); EEADRH = (address >> 8) & 0xFF; EEPGD = 0; CFGS = 0; RD = 1; return EEDATA;
}

void eeprom_write_custom(unsigned int16 address, unsigned int8 data) {
    EEADR = (address & 0xFF); EEADRH = (address >> 8) & 0xFF; EEDATA = data; EEPGD = 0; CFGS = 0; WREN = 1;
    unsigned int8 gie_status = GIE; GIE = 0;   
    EECON2 = 0x55; EECON2 = 0xAA; WR = 1;    
    GIE = gie_status;
    while(WR) clear_wdt_custom();
    WREN = 0;
}

// Yıpranma (Wear Leveling) önlemi: Sadece uykuya girerken veya güç kesilince çağrılır.
void save_pointers(void) {
    eeprom_write_custom(EEPROM_ADDR_STATE, current_state);
    eeprom_write_custom(EEPROM_ADDR_HEAD_L, eeprom_head & 0xFF);
    eeprom_write_custom(EEPROM_ADDR_HEAD_H, (eeprom_head >> 8) & 0xFF);
    eeprom_write_custom(EEPROM_ADDR_TAIL_L, eeprom_tail & 0xFF);
    eeprom_write_custom(EEPROM_ADDR_TAIL_H, (eeprom_tail >> 8) & 0xFF);
}

// Yüksek/Düşük Voltaj Tespiti (HLVD) - Ani Güç Kesintisinde Hayat Kurtarır
#INT_LOWVOLT
void hlvd_isr(void) {
    HLVDIF = 0;
    save_pointers(); // Enerji bitmek üzere, hemen durumu kurtar
    while(1) clear_wdt_custom(); // Kapanana kadar bekle
}

void load_state_and_sync(void) {
    unsigned int8 state_val = eeprom_read_custom(EEPROM_ADDR_STATE);
    if (state_val <= STATE_SLEEP) current_state = (SystemState)state_val; else current_state = STATE_IDLE;
    if (current_state == STATE_SLEEP) current_state = STATE_IDLE;
    
    unsigned int8 hl = eeprom_read_custom(EEPROM_ADDR_HEAD_L); unsigned int8 hh = eeprom_read_custom(EEPROM_ADDR_HEAD_H);
    if (hl != 0xFF) eeprom_head = (hh << 8) | hl; else eeprom_head = EEPROM_DATA_START;
    
    unsigned int8 tl = eeprom_read_custom(EEPROM_ADDR_TAIL_L); unsigned int8 th = eeprom_read_custom(EEPROM_ADDR_TAIL_H);
    if (tl != 0xFF) eeprom_tail = (th << 8) | tl; else eeprom_tail = EEPROM_DATA_START;
    
    // Geriye dönük SYNC taraması
    if (current_state == STATE_PUNCHING || current_state == STATE_IDLE) {
        unsigned int16 scan_ptr = eeprom_tail;
        unsigned int16 search_limit = 100; 
        while(search_limit > 0) {
            if (eeprom_read_custom(scan_ptr) & (1 << 6)) { eeprom_tail = scan_ptr; break; }
            if (scan_ptr == EEPROM_DATA_START) scan_ptr = EEPROM_DATA_END; else scan_ptr--;
            if (scan_ptr == eeprom_head) break; 
            search_limit--;
        }
    }
}

// ==========================================
// ALT SİSTEMLER VE STATE MACHINES
// ==========================================
unsigned int8 motor_step = 0;
unsigned int32 punch_last_tick = 0;
unsigned int8 punch_substate = 0;
unsigned int8 current_punch_data = 0;
unsigned int8 processed_block_bytes = 0; 

// İvmeli Rampa Profil (Trapezoidal: Yavaş Kalkış -> Hızlı Seyir -> Yavaş Duruş)
const unsigned int8 motor_ramp[4] = {25, 12, 12, 25}; 
unsigned int8 current_motor_step_idx = 0;

void step_motor_forward() {
    motor_step = (motor_step + 1) % 4;
    unsigned int8 current_latc = LATC & 0xF0; 
    if (motor_step == 0) LATC = current_latc | 0x01;
    else if (motor_step == 1) LATC = current_latc | 0x02;
    else if (motor_step == 2) LATC = current_latc | 0x04;
    else if (motor_step == 3) LATC = current_latc | 0x08;
}

void process_ram_to_eeprom() {
    if (rx_head != rx_tail) {
        unsigned int8 data = rx_buffer[rx_tail];
        rx_tail = (rx_tail + 1) % RX_BUFFER_SIZE;
        data &= ~(1 << 5); 
        eeprom_write_custom(eeprom_head, data);
        eeprom_head++;
        if (eeprom_head > EEPROM_DATA_END) eeprom_head = EEPROM_DATA_START;
        
        // Akış Kontrolü XON (Tampon rahatladıysa PC'ye devam et de)
        if (xoff_sent && BUFFER_COUNT < 30) {
            uart_send(XON);
            xoff_sent = 0;
        }
    }
}

void process_punch(void) {
    if (punch_substate == 0) {
        if (eeprom_head != eeprom_tail) {
            current_punch_data = eeprom_read_custom(eeprom_tail);
            
            // 1. ADIM: PARITY KONTROLÜ (Hata Kurtarma)
            unsigned int8 ones = 0;
            for(int i=0; i<5; i++) { if ((current_punch_data >> i) & 1) ones++; }
            unsigned int8 expected_parity = (ones % 2 != 0) ? 1 : 0;
            unsigned int8 actual_parity = (current_punch_data >> 7) & 1;
            
            if (expected_parity != actual_parity) {
                // HATA TESPİTİ (NACK)
                uart_send('E'); 
                
                // EEPROM'da o anki bloğun en başına (Sync Biti) Rollback yap
                unsigned int16 scan_ptr = eeprom_tail;
                while(1) {
                    if (eeprom_read_custom(scan_ptr) & (1 << 6)) {
                        eeprom_tail = scan_ptr;
                        break;
                    }
                    if (scan_ptr == EEPROM_DATA_START) scan_ptr = EEPROM_DATA_END; else scan_ptr--;
                }
                eeprom_head = eeprom_tail; // Bozuk veriyi PC tekrar yazsın diye head'i geri çek
                rx_head = rx_tail = 0;     // RAM tamponunu temizle
                processed_block_bytes = 0;
                
                current_state = STATE_IDLE; // PC'nin bloğu baştan göndermesini bekle
                return;
            }
            
            // 2. ADIM: ZIMBALAMA
            LATD = current_punch_data | (1 << 5); 
            punch_last_tick = system_tick;
            punch_substate = 1;
        } else {
            current_state = STATE_IDLE;
        }
    } else if (punch_substate == 1) {
        if ((system_tick - punch_last_tick) >= 40) { 
            LATD = 0x00; 
            punch_last_tick = system_tick;
            punch_substate = 2; 
        }
    } else if (punch_substate == 2) {
        // 3. ADIM: FLYBACK / MEKANİK YERLEŞME SÜRESİ
        // Zımbaların yay kuvvetiyle fiziksel olarak kağıttan çıkması için 20ms beklenir
        if ((system_tick - punch_last_tick) >= 20) {
            punch_last_tick = system_tick;
            current_motor_step_idx = 0;
            punch_substate = 3; 
        }
    } else if (punch_substate >= 3 && punch_substate <= 6) {
        // 4. ADIM: İVMELİ STEP MOTOR RAMPASI (Trapezoidal Profil)
        if ((system_tick - punch_last_tick) >= motor_ramp[current_motor_step_idx]) { 
            punch_last_tick = system_tick;
            step_motor_forward(); 
            current_motor_step_idx++;
            punch_substate++;
            
            if (punch_substate > 6) {
                current_punch_data |= (1 << 5); 
                eeprom_write_custom(eeprom_tail, current_punch_data);
                
                eeprom_tail++;
                if (eeprom_tail > EEPROM_DATA_END) eeprom_tail = EEPROM_DATA_START;
                
                // Blok bazlı ACK gönderimi
                processed_block_bytes++;
                if (processed_block_bytes >= 32) {
                    uart_send('A'); // ACK - 32 bayt hatasız basıldı
                    processed_block_bytes = 0;
                }
                
                punch_substate = 0; 
            }
        }
    }
}

// ==========================================
// ANA PROGRAM DÖNGÜSÜ
// ==========================================
void main(void) {
    OSCCON = 0x72; 
    ANSELA = 0x00; ANSELB = 0x00; ANSELC = 0x00; ANSELD = 0x00; ANSELE = 0x00;
    TRISA = 0x07; TRISB = 0xFF; TRISC = 0xC0; TRISD = 0x00; 
    LATA = 0x00; LATB = 0x00; LATC = 0x00; LATD = 0x00;
    
    BRGH1 = 1; SYNC1 = 0; SPEN1 = 1; CREN1 = 1; TXEN1 = 1; SPBRG1 = 103; 
    T0CON = 0xC6; TMR0L = 225;
    
    // HLVD Kurulumu (Güç Kesintisi Koruması) ~4.5V tetikleme noktası
    HLVDCON = 0x1E; 
    HLVDEN = 1;
    delay_ms(1); // İç referans voltajının oturması için 1ms bekle
    HLVDIF = 0;
    
    RC1IE = 1; TMR0IE = 1; HLVDIE = 1; PEIE = 1; GIE = 1;      
    
    load_state_and_sync(); 
    idle_timer = system_tick;
    unsigned int8 last_btn_state = 1;
    
    while(TRUE) {
        clear_wdt_custom();
        process_ram_to_eeprom(); 
        
        unsigned int8 btn_state = (PORTA & 0x04) ? 1 : 0;
        if (btn_state == 0 && last_btn_state == 1) { 
            // Mod Değişimi
            current_state = (current_state == STATE_IDLE) ? STATE_READING : STATE_IDLE;
            if (current_state == STATE_IDLE) { LATC &= 0xF0; LATD = 0x00; save_pointers(); }
            idle_timer = system_tick;
        }
        last_btn_state = btn_state;
        
        if (current_state == STATE_IDLE && eeprom_head != eeprom_tail) {
            current_state = STATE_PUNCHING;
        }
        
        if (current_state == STATE_IDLE) {
            if ((system_tick - idle_timer) >= 10000) {
                current_state = STATE_SLEEP;
                save_pointers(); // Uykuya girerken kaydet (Wear Leveling)
            }
        } else {
            idle_timer = system_tick;
        }
        
        switch (current_state) {
            case STATE_PUNCHING: process_punch(); break;
            case STATE_READING:  /* Okuma fonksiyonu eklenecek */ break;
            case STATE_SLEEP:
                LATD = 0x00; LATC &= 0xF0; 
                WUE = 1; 
                sleep_mcu_custom(); 
                WUE = 0; 
                clear_wdt_custom();
                current_state = STATE_IDLE;
                idle_timer = system_tick;
                break;
            case STATE_IDLE: default: break;
        }
    }
}
