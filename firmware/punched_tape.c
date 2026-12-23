#include <18F46K22.h>
#device PASS_STRINGS = IN_RAM

// ============================================================================
// KONFIGURASYON SIGORTALARI (Basili PCB & Arduino 5V LVP Programlayici Uyumlu)
// ============================================================================
#fuses INTRC_IO, PLLEN, WDT_SW, WDT512, PUT, BROWNOUT, BORV29, MCLR
#fuses NOIESO, NOFCMEN, STVREN, NOPBADEN, HFOFST, NOXINST, LVP
#use delay(internal = 64MHz)

// ============================================================================
// BASLIK DOSYALARI
// ============================================================================
#include "registers.h"
#include "config.h"
#include "uart.h"
#include "eeprom_hlvd.h"
#include "oled_ssd1306.h"
#include "tape_mech.h"
#include "cli.h"

// ============================================================================
// ORTAK SISTEM DURUMU, AYARLAR, ISR PAYLASIMLI DEGISKENLER VE SAYACLAR
// ============================================================================
SysConfig               g_cfg;
volatile SystemState    current_state    = STATE_IDLE;
volatile unsigned int32 system_tick      = 0;
volatile unsigned int32 g_last_rx_tick   = 0;
volatile unsigned int16 g_sol_fire_ms    = 0;
volatile int1           g_power_fail_evt = 0;
volatile int1           g_binary_mode    = 0;
volatile int1           g_warm_reset     = 0;

unsigned int16 stat_blocks      = 0;
unsigned int16 stat_bytes       = 0;
unsigned int16 stat_errors      = 0;
unsigned int8  g_tape_head_figs = 0;

static unsigned int32          idle_timer   = 0;
static volatile unsigned int16 g_uptime_sec = 0;
static volatile unsigned int16 g_ms_in_sec  = 0;
static int1                    g_sleep_now  = 0;

// 28BYJ-48 8-Adimli Yarim-Adim (Half-Step) Faz Tablosu (RC0, RC1, RC2, RC5)
static const unsigned int8 STEP_HALF_TABLE[8] = {
    0x01, 0x03, 0x02, 0x06, 0x04, 0x0C, 0x08, 0x09
};

volatile unsigned int16 g_step_remaining = 0;
static volatile unsigned int16 g_step_odometer  = 0;
static volatile signed int8    g_step_dir       = 1;
volatile unsigned int8         g_step_phase     = 0;
static volatile unsigned int8  g_step_target_ms = DEF_STEP_MS;
static volatile unsigned int8  g_step_cur_ms    = DEF_STEP_MS;
static volatile unsigned int8  g_step_tick_cnt  = 0;
static volatile unsigned int8  g_step_ramp_div  = 0;

// RE1 / AN6 (Pin 9) 10-Bit ADC Kesmesi ve 4-Ornekli Schmitt Histerezis Filtresi
static volatile unsigned int16 g_adc_isr_val    = DEF_ADC_THRESH;
static volatile int1           g_adc_sample_rdy = 0;
static unsigned int16          g_adc_raw_latest = DEF_ADC_THRESH;
static unsigned int16          g_adc_hist[4];
static unsigned int8           g_adc_hist_idx   = 0;
static unsigned int16          g_adc_filtered   = DEF_ADC_THRESH;
static int1                    g_sprocket_hole  = 0;
static unsigned int32          g_last_adc_ms    = 0;

// RA2 (Pin 4) Fiziksel Buton 25 ms Silahlanma + 20 ms Titreme Onleme (Debounce)
static volatile unsigned int8  g_btn_deb_cnt     = 0;
static volatile int1           g_btn_stable      = 1;
static volatile int1           g_btn_armed       = 0;
static volatile int1           g_btn_pressed_evt = 0;

// ============================================================================
// CEKIRDEK DONANIM VE ATOMIK ZAMAN YARDIMCILARI
// ============================================================================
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

void request_immediate_sleep(void) {
    g_sleep_now = 1;
}

unsigned int32 sys_millis(void) {
    unsigned int32 snap;
    int1 prev_ie = TMR2IE;
    TMR2IE = 0;
    snap   = system_tick;
    TMR2IE = prev_ie;
    return snap;
}

unsigned int16 sys_seconds(void) {
    unsigned int16 snap;
    int1 prev_ie = TMR2IE;
    TMR2IE = 0;
    snap   = g_uptime_sec;
    TMR2IE = prev_ie;
    return snap;
}

#inline
void stepper_apply_mask(unsigned int8 mask) {
    STEP_COIL1_LAT = (mask & 0x01) ? 1 : 0;
    STEP_COIL2_LAT = (mask & 0x02) ? 1 : 0;
    STEP_COIL3_LAT = (mask & 0x04) ? 1 : 0;
    STEP_COIL4_LAT = (mask & 0x08) ? 1 : 0;
}

void stepper_start_steps(unsigned int16 steps, signed int8 dir) {
    signed int8 real_dir = g_cfg.dir_invert ? -dir : dir;
    TMR2IE = 0;
    if (steps == 0) {
        g_step_remaining = 0;
        stepper_apply_mask(0x00);
    } else {
        g_step_dir       = real_dir;
        g_step_target_ms = g_cfg.step_ms;
        g_step_cur_ms    = g_cfg.step_ms + 4;
        g_step_tick_cnt  = 0;
        g_step_ramp_div  = 0;
        g_step_remaining = steps;
    }
    TMR2IE = 1;
}

void stepper_keep_moving(signed int8 dir) {
    signed int8 real_dir = g_cfg.dir_invert ? -dir : dir;
    TMR2IE = 0;
    if (g_step_remaining == 0 || g_step_dir != real_dir) {
        g_step_dir       = real_dir;
        g_step_target_ms = g_cfg.step_ms;
        g_step_cur_ms    = g_cfg.step_ms + 4;
        g_step_tick_cnt  = 0;
        g_step_ramp_div  = 0;
        g_step_remaining = 64;
    } else if (g_step_remaining < 48) {
        g_step_remaining = 64;
    }
    TMR2IE = 1;
}

unsigned int16 stepper_get_remaining(void) {
    unsigned int16 rem;
    TMR2IE = 0;
    rem    = g_step_remaining;
    TMR2IE = 1;
    return rem;
}

unsigned int8 stepper_get_phase(void) {
    return g_step_phase & 0x07;
}

void stepper_set_phase(unsigned int8 phase) {
    TMR2IE       = 0;
    g_step_phase = phase & 0x07;
    TMR2IE       = 1;
}

unsigned int16 stepper_get_odometer(void) {
    unsigned int16 odom;
    TMR2IE = 0;
    odom   = g_step_odometer;
    TMR2IE = 1;
    return odom;
}

unsigned int8 read_ir_data(void) {
    unsigned int8 raw_b = PORTB;
    return g_cfg.ir_active_high ? raw_b : ~raw_b;
}

unsigned int8 read_ir_index(void) {
    return g_sprocket_hole ? 1 : 0;
}

unsigned int16 get_ir_index_adc(void) {
    return g_adc_filtered;
}

unsigned int16 get_ir_index_raw_adc(void) {
    return g_adc_raw_latest;
}

void refresh_sprocket_state(void) {
    if (g_cfg.ir_active_high) {
        if (!g_sprocket_hole && (g_adc_filtered > (g_cfg.adc_thresh + ADC_HYSTERESIS))) {
            g_sprocket_hole = 1;
        } else if (g_sprocket_hole && (g_adc_filtered < (g_cfg.adc_thresh - ADC_HYSTERESIS))) {
            g_sprocket_hole = 0;
        }
    } else {
        if (!g_sprocket_hole && (g_adc_filtered < (g_cfg.adc_thresh - ADC_HYSTERESIS))) {
            g_sprocket_hole = 1;
        } else if (g_sprocket_hole && (g_adc_filtered > (g_cfg.adc_thresh + ADC_HYSTERESIS))) {
            g_sprocket_hole = 0;
        }
    }
}

unsigned int8 check_even_parity(unsigned int8 frame) {
    unsigned int8 ones = 0;
    unsigned int8 i;
    for (i = 0; i < 5; i++) {
        if ((frame >> i) & 1) ones++;
    }
    return ((ones & 1) == ((frame >> 7) & 1)) ? 1 : 0;
}

// ============================================================================
// CCS C TEK-BIRIM DERLEME MODULLERI
// ============================================================================
#include "uart.c"
#include "eeprom_hlvd.c"
#include "oled_ssd1306.c"
#include "tape_mech.c"
#include "cli.c"

// ============================================================================
// KESME #1: TIMER2 TAM 1.0000 ms SABIT ZAMAN TABANI (@ 64 MHz)
// ============================================================================
#INT_TIMER2
void timer2_1ms_isr(void) {
    unsigned int8 mask;

    PIN_ISR_PROFILER = 1;
    PIN_TIMEBASE_OUT = !PIN_TIMEBASE_OUT;
    TMR2IF = 0;

    system_tick++;
    g_ms_in_sec++;
    if (g_ms_in_sec >= 1000) {
        g_ms_in_sec = 0;
        g_uptime_sec++;
    }

    if (g_sol_fire_ms > 0) {
        g_sol_fire_ms--;
        if (g_sol_fire_ms == 0) {
            LATD      = 0x00;
            INDEX_SOL = 0;
        }
    }

    if (g_step_remaining > 0) {
        g_step_tick_cnt++;
        if (g_step_tick_cnt >= g_step_cur_ms) {
            g_step_tick_cnt = 0;

            if (g_step_dir > 0) {
                g_step_phase = (g_step_phase + 1) & 0x07;
            } else {
                g_step_phase = (g_step_phase - 1) & 0x07;
            }

            mask = STEP_HALF_TABLE[g_step_phase];
            stepper_apply_mask(mask);
            g_step_remaining--;
            g_step_odometer++;

            if (g_step_remaining == 0) {
                // Ana dongu tutma akimini kesecek
            } else if (g_step_remaining < 16) {
                if (g_step_cur_ms < (g_step_target_ms + 3)) {
                    g_step_cur_ms++;
                }
            } else if (g_step_cur_ms > g_step_target_ms) {
                g_step_ramp_div++;
                if (g_step_ramp_div >= 3) {
                    g_step_ramp_div = 0;
                    g_step_cur_ms--;
                }
            }
        }
    }

#if ENABLE_HW_BUTTONS
    if (!g_btn_armed) {
        if (PIN_TEST_BTN_IN) {
            g_btn_deb_cnt++;
            if (g_btn_deb_cnt >= 25) {
                g_btn_deb_cnt = 0;
                g_btn_stable  = 1;
                g_btn_armed   = 1;
            }
        } else {
            g_btn_deb_cnt = 0;
        }
    } else if (PIN_TEST_BTN_IN == g_btn_stable) {
        g_btn_deb_cnt = 0;
    } else {
        g_btn_deb_cnt++;
        if (g_btn_deb_cnt >= 20) {
            g_btn_deb_cnt = 0;
            g_btn_stable  = PIN_TEST_BTN_IN;
            if (g_btn_stable == 0) {
                g_btn_pressed_evt = 1;
            }
        }
    }
#endif

    PIN_ISR_PROFILER = 0;
}

// ============================================================================
// KESME #3: 10-BIT ADC DONUSUM TAMAMLAMA KESMESI (RE1 / AN6 Optik Sprocket)
// ============================================================================
#INT_AD
void adc_complete_isr(void) {
    ADIF = 0;
    g_adc_isr_val    = (((unsigned int16)(ADRESH & 0x03)) << 8) | ADRESL;
    g_adc_sample_rdy = 1;
}

static void process_adc_sensor(void) {
    unsigned int32 now_ms = sys_millis();
    unsigned int16 sample;
    unsigned int16 sum4;

    if (!ADGO_BIT && ((now_ms - g_last_adc_ms) >= 4)) {
        g_last_adc_ms = now_ms;
        ADGO_BIT      = 1;
    }

    if (!g_adc_sample_rdy) return;

    ADIE             = 0;
    sample           = g_adc_isr_val;
    g_adc_sample_rdy = 0;
    ADIE             = 1;

    if (sample == 0) {
        ANSELE = 0x00;
        delay_cycles(2);
        if (INDEX_IR_DIG) sample = 1023;
        ANSELE = 0x02;
    }

    g_adc_raw_latest           = sample;
    g_adc_hist[g_adc_hist_idx] = sample;
    g_adc_hist_idx             = (g_adc_hist_idx + 1) & 0x03;

    sum4           = g_adc_hist[0] + g_adc_hist[1] + g_adc_hist[2] + g_adc_hist[3];
    g_adc_filtered = sum4 >> 2;

    refresh_sprocket_state();
}

// ============================================================================
// GUVENLI DUSUK GUC UYKU MODU (CPU Idle + WDT_SW: Ilk UART Komutu Kaybolmaz!)
// ============================================================================
static void enter_sleep_mode(void) {
    unsigned int16 guard;
    unsigned int32 wake_t0;

    solenoids_off();
    stepper_off();
    oled_sleep(1);

    // Uykuya girmeden once bekleyen son TX karakterinin tamamen gitmesini bekle
    guard = 15000;
    while (!TRMT1 && guard > 0) guard--;

    // Tum diger kesmeleri kapat; yalnizca UART RX (RC1IF) uyandirici olsun
    GIE    = 0;
    TMR2IE = 0;
    ADIE   = 0;
    HLVDIE = 0;
    PIN_TIMEBASE_OUT = 0;
    PIN_ISR_PROFILER = 0;

    if (OERR1) {
        CREN1 = 0;
        CREN1 = 1;
    }

    // WDT_SW ile uyku sirasinda Watchdog'u yazilimsal olarak durdur (2 sn uyanma engeli)
    clear_wdt_custom();
    SWDTEN = 0;

    // CPU Idle modu (IDLEN=1, WUE=0): CPU saati durur ama EUSART1 tam 9600 baud'da
    // dinlemeye devam eder; uykudayken gelen ILK komutun tek bayti bile kaybolmaz!
    WUE       = 0;
    IDLEN_BIT = 1;
    RC1IE     = 1;
    PEIE      = 1;

    while (!uart_has_data() && !RC1IF) {
        sleep_mcu_custom();
        #asm
        nop
        #endasm
    }

    IDLEN_BIT = 0;

    // Watchdog ve kesmeleri hemen geri ac (GIE=1 oldugunda rx_isr ilk bayti RCREG1'den alir)
    clear_wdt_custom();
    SWDTEN = 1;

    ADIF   = 0;
    ADIE   = 1;
    TMR2IF = 0;
    TMR2IE = 1;
    HLVDIF = 0;
    HLVDIE = 1;
    GIE    = 1;

    oled_sleep(0);

    // Uyandiran komutun geri kalan baytlari geliyorsa (or. "STATUS\r\n") 4 ms sessizlik bekle
    wake_t0 = sys_millis();
    while (((sys_millis() - uart_last_rx_millis()) < 4) &&
           ((sys_millis() - wake_t0) < 25)) {
        clear_wdt_custom();
    }

    current_state = STATE_IDLE;
    idle_timer    = sys_millis();
    oled_mark_dirty(OLED_DIRTY_ALL);
    if (!g_binary_mode) {
        uart_puts("\r\n[WAKE] Sistem uyandi ve hazir!\r\n");
    }
}

// ============================================================================
// DONANIM BASLATMA
// ============================================================================
static int1 system_init(void) {
    unsigned int8  i;
    unsigned int8  dummy;
    unsigned int16 init_adc;
    int1           cfg_ok;

    OSCCON    = 0x70;
    PLLEN_BIT = 1;
    clear_wdt_custom();
    SWDTEN    = 1; // Calisma modunda donanimsal 2.048 sn Watchdog aktif

    // Harici MCLR / WDT sicak reset mi (POR=1, BOR=1 -> VDD kesilmedi, SRAM saglam),
    // yoksa soguk enerji acilisi mi (POR=0 veya BOR=0) tespit et ve bayraklari kur.
    if (POR_BIT && BOR_BIT) {
        g_warm_reset = 1;
    } else {
        g_warm_reset = 0;
    }
    POR_BIT = 1;
    BOR_BIT = 1;

    LATA = 0x00; LATB = 0x00; LATC = 0x00; LATD = 0x00; LATE = 0x00;

    ANSELA = 0x00;
    ANSELB = 0x00;
    ANSELC = 0x00;
    ANSELD = 0x00;
    ANSELE = 0x02;
    RBPU   = 1;

    TRISA = 0xFC;
    TRISB = 0xFF;
    TRISC = 0x98;
    TRISD = 0x00;
    TRISE = 0x06;

    ADCON1 = 0x00;
    ADCON2 = 0xAE;
    ADCON0 = 0x19;

    PR2   = 249;
    TMR2  = 0;
    T2CON = 0x1E;

    delay_ms(40);

    cfg_ok = config_load_eeprom();

    ADGO_BIT = 1;
    while (ADGO_BIT) { }
    init_adc = (((unsigned int16)(ADRESH & 0x03)) << 8) | ADRESL;
    if (init_adc == 0) {
        ANSELE = 0x00;
        delay_cycles(2);
        if (INDEX_IR_DIG) init_adc = 1023;
        ANSELE = 0x02;
    }
    for (i = 0; i < 4; i++) {
        g_adc_hist[i] = init_adc;
    }
    g_adc_raw_latest = init_adc;
    g_adc_filtered   = init_adc;
    refresh_sprocket_state();

    uart_init();
    i2c_init_custom();
    oled_init();
    hlvd_init();

    if (RC1IF) dummy = RCREG1;
    TMR2IF = 0;
    ADIF   = 0;
    HLVDIF = 0;

    TMR2IE = 1;
    RC1IE  = 1;
    ADIE   = 1;
    HLVDIE = 1;
    PEIE   = 1;
    GIE    = 1;

    return cfg_ok;
}

// ============================================================================
// ANA GERCEK ZAMANLI DONGU (SIFIR BLOKLAYICI DELAY!)
// ============================================================================
void main(void) {
    int1 cfg_ok;
    int1 recovered;
    int1 btn_evt;

    cfg_ok    = system_init();
    recovered = load_state_and_sync();
    oled_set_figs_mode(g_tape_head_figs);
    oled_mark_dirty(OLED_DIRTY_ALL);
    cli_print_boot_banner(cfg_ok);
    if (recovered) {
        tape_restore_recovered_job(1);
    }
    idle_timer = sys_millis();

    while (TRUE) {
        process_hlvd_event();

        if (rx_activity_evt) {
            rx_activity_evt = 0;
            idle_timer      = sys_millis();
        }
        uart_service_flow();
        process_adc_sensor();

        btn_evt = 0;
        if (g_btn_pressed_evt) {
            g_btn_pressed_evt = 0;
            btn_evt           = 1;
            idle_timer        = sys_millis();
        }
        process_hw_button(btn_evt);

        // Hibrit Komut Katmani: Hem ASCII CLI satirlari hem pc_to_tape.py tek-harf komutlari
        cli_task();
        process_binary_commands();
        process_ram_to_eeprom();

        if (current_state == STATE_IDLE && eeprom_head != eeprom_tail) {
            current_state = STATE_PUNCHING;
            oled_mark_dirty(OLED_DIRTY_STATUS);
        }

        // Binary zimbalama bittikten 3 sn sonra otomatik olarak ASCII CLI moduna geri don
        if (g_binary_mode && current_state == STATE_IDLE && eeprom_head == eeprom_tail) {
            if ((sys_millis() - idle_timer) >= 3000UL) {
                g_binary_mode = 0;
                oled_mark_dirty(OLED_DIRTY_STATUS);
            }
        }

        // Otomatik veya manuel uyku kontrolu (g_cfg.sleep_sec == 0 ise otomatik uyku kapali)
        if (g_sleep_now) {
            g_sleep_now   = 0;
            current_state = STATE_SLEEP;
            save_pointers();
        } else if (current_state == STATE_IDLE && !cli_is_streaming_csv() && (g_cfg.sleep_sec > 0)) {
            if ((sys_millis() - idle_timer) >= ((unsigned int32)g_cfg.sleep_sec * 1000UL)) {
                if (!g_binary_mode) {
                    uart_puts("[SLEEP] Hareketsizlik uyku modu (UART komutu gelince uyanir)...\r\n");
                }
                current_state = STATE_SLEEP;
                save_pointers();
            }
        } else if (current_state != STATE_IDLE || cli_is_streaming_csv()) {
            idle_timer = sys_millis();
        }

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

            case STATE_MOVING:
                process_moving();
                break;

            case STATE_SOLTEST:
                process_soltest();
                break;

            case STATE_SLEEP:
                enter_sleep_mode();
                break;

            case STATE_PAUSED:
            case STATE_IDLE:
                break;

            default:
                current_state = STATE_IDLE;
                break;
        }

        process_oled();
        clear_wdt_custom();
    }
}
