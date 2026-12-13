#include <18F46K22.h>
#fuses INTRC_IO, WDT, WDT1024, PUT, NOPROTECT, BROWNOUT, MCLR, NOLVP
#use delay(clock=16000000)

// ==========================================
// BAŞLIK DOSYALARI
// ==========================================
#include "registers.h"
#include "config.h"
#include "uart.h"
#include "eeprom_hlvd.h"
#include "oled_ssd1309.h"
#include "tape_mech.h"

// ==========================================
// ORTAK SİSTEM DURUMU VE SAYAÇLAR
// ==========================================
volatile SystemState    current_state = STATE_IDLE;
volatile unsigned int32 system_tick   = 0;
volatile unsigned int32 idle_timer    = 0;

unsigned int16 stat_blocks = 0;
unsigned int16 stat_bytes  = 0;
unsigned int16 stat_errors = 0;

// ==========================================
// ÇEKİRDEK YARDIMCI FONKSİYONLAR
// ==========================================
void clear_wdt_custom(void) {
    #asm
    clrwdt
    #endasm
}

void sleep_mcu_custom(void) {
    #asm
    sleep
    #endasm
}

unsigned int8 read_ir_data(void) {
#if IR_ACTIVE_HIGH
    return PORTB;
#else
    return ~PORTB;
#endif
}

unsigned int8 read_ir_index(void) {
#if IR_ACTIVE_HIGH
    return INDEX_IR ? 1 : 0;
#else
    return INDEX_IR ? 0 : 1;
#endif
}

unsigned int8 check_even_parity(unsigned int8 frame) {
    unsigned int8 ones = 0;
    unsigned int8 i;
    for (i = 0; i < 5; i++) {
        if ((frame >> i) & 1) ones++;
    }
    return ((ones & 1) == ((frame >> 7) & 1)) ? 1 : 0;
}

// ==========================================
// CCS C TEK-BİRİM DERLEME MODÜLLERİ
// ==========================================
#include "uart.c"
#include "eeprom_hlvd.c"
#include "oled_ssd1309.c"
#include "tape_mech.c"

// ==========================================
// ZAMANLAYICI KESMESİ (TIMER0 - 1 ms TICK)
// ==========================================
#INT_TIMER0
void timer0_isr(void) {
    TMR0IF = 0;
    TMR0L  = 225;   // 16 MHz, 1:128 prescaler -> ~1 ms tick
    system_tick++;
}

// ==========================================
// DONANIM BAŞLATMA (OSİLATÖR, GPIO, ÇEVRE BİRİMLERİ)
// ==========================================
static void system_init(void) {
    OSCCON = 0x72;  // 16 MHz Dahili Osilatör

    // Tüm portlar dijital
    ANSELA = 0x00; ANSELB = 0x00; ANSELC = 0x00; ANSELD = 0x00; ANSELE = 0x00;
    RBPU   = 1;     // PORTB dahili pull-up kapalı (Active-High IR)

#if ENABLE_HW_BUTTONS
    TRISA = 0x07;   // İleride RA0-RA2 fiziksel butonlar için giriş
#else
    TRISA = 0x00;   // Boşta pinler düşük güç tüketimi için çıkış LOW
#endif
    TRISB = 0xFF;   // RB0-RB7: 8-bit IR Fototransistör girişi
    TRISC = 0xD8;   // RC0,1,2,5 Çıkış (Step); RC3,4 Giriş (I2C); RC6,7 Giriş (UART)
    TRISD = 0x00;   // RD0-RD7: 8 Veri Solenoidi
    TRISE = 0x04;   // RE0 Çıkış (9. İndeks Sol.), RE1 Çıkış, RE2 Giriş (9. İndeks IR), RE3 MCLR

    LATA = 0x00; LATB = 0x00; LATC = 0x00; LATD = 0x00; LATE = 0x00;

    // Timer0: 1 ms sistem zamanlayıcısı
    T0CON = 0xC6;
    TMR0L = 225;

    // Çevre birimleri
    uart_init();
    i2c_init_custom();
    oled_init();
    hlvd_init();

    // Kesmeleri aktif et
    RC1IE  = 1;
    TMR0IE = 1;
    HLVDIE = 1;
    PEIE   = 1;
    GIE    = 1;
}

// ==========================================
// ANA PROGRAM DÖNGÜSÜ
// ==========================================
void main(void) {
    system_init();
    load_state_and_sync();
    idle_timer = system_tick;

    while (TRUE) {
        clear_wdt_custom();

        // 1. UART komutları ve gelen veri tamponunu EEPROM'a aktar
        process_commands();
        process_ram_to_eeprom();

        // 2. Boştayken EEPROM'da veri varsa zımbalamaya geç
        if (current_state == STATE_IDLE && eeprom_head != eeprom_tail) {
            current_state = STATE_PUNCHING;
            oled_mark_dirty(OLED_DIRTY_LEFT);
        }

        // 3. Boşta bekleme süresi dolduysa uyku moduna geç
        if (current_state == STATE_IDLE) {
            if ((system_tick - idle_timer) >= IDLE_SLEEP_TIMEOUT_MS) {
                current_state = STATE_SLEEP;
                save_pointers();
            }
        } else {
            idle_timer = system_tick;
        }

        // 4. Ana Durum Makinesi
        switch (current_state) {
            case STATE_PUNCHING:
                process_punch();
                break;

            case STATE_READING:
                process_read();
                break;

            case STATE_REWINDING:
                process_rewind();
                break;

            case STATE_SLEEP:
                solenoids_off();
                stepper_off();
                oled_sleep(1);
                WUE = 1;            // UART RX ile otomatik uyanma
                sleep_mcu_custom();
                WUE = 0;
                clear_wdt_custom();
                oled_sleep(0);
                current_state = STATE_IDLE;
                idle_timer    = system_tick;
                oled_mark_dirty(OLED_DIRTY_ALL);
                break;

            case STATE_IDLE:
            default:
                break;
        }

        // 5. Artımlı (Non-Blocking) Dikey OLED Ekran Yenileme
        process_oled();
    }
}
