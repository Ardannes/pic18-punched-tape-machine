#include "registers.h"
#include "config.h"
#include "eeprom_hlvd.h"

unsigned int16 eeprom_head     = EEPROM_DATA_START;
unsigned int16 eeprom_tail     = EEPROM_DATA_START;
unsigned int16 g_ee_write_cnt  = 0;
unsigned int8  g_oled_hist_cnt = 0;

static unsigned int32 hlvd_rearm_tick = 0;
static int1           hlvd_cooldown   = 0;

unsigned int8 eeprom_read_custom(unsigned int16 address) {
    EEADR  = (unsigned int8)(address & 0xFF);
    EEADRH = (unsigned int8)((address >> 8) & 0x03);
    EEPGD  = 0;
    CFGS   = 0;
    RD     = 1;
    return EEDATA;
}

// Yalnizca deger farkliysa yazar (Wear-Leveling); ~4 ms yazim suresince GIE acik kalir!
void eeprom_write_custom(unsigned int16 address, unsigned int8 data) {
    unsigned int16 guard = 60000;
    int1 gie_prev;

    if (eeprom_read_custom(address) == data) {
        return;
    }

    while (WR && guard > 0) {
        guard--;
    }

    EEADR  = (unsigned int8)(address & 0xFF);
    EEADRH = (unsigned int8)((address >> 8) & 0x03);
    EEDATA = data;
    EEPGD  = 0;
    CFGS   = 0;
    WREN   = 1;

    gie_prev = GIE;
    GIE      = 0;
    EECON2   = 0x55;
    EECON2   = 0xAA;
    WR       = 1;
    GIE      = gie_prev;

    guard = 60000;
    while (WR && guard > 0) {
        guard--;
    }
    WREN = 0;
    g_ee_write_cnt++;
}

// ============================================================================
// CRC KORUMALI CALISMA ZAMANI KALIBRASYON AYARLARI
// ============================================================================
static unsigned int8 config_pack_flags(void) {
    unsigned int8 f = 0;
    if (g_cfg.dir_invert)     f |= 0x01;
    if (g_cfg.ir_active_high) f |= 0x02;
    if (g_cfg.oled_flip_180)  f |= 0x04;
    if (g_cfg.verbose_cli)    f |= 0x08;
    return f;
}

static unsigned int8 config_calc_crc(void) {
    unsigned int8 crc = 0x5A;
    crc ^= g_cfg.step_ms;
    crc ^= g_cfg.pulse_ms;
    crc ^= g_cfg.settle_ms;
    crc ^= (unsigned int8)(g_cfg.steps_per_pitch & 0xFF);
    crc ^= (unsigned int8)((g_cfg.steps_per_pitch >> 8) & 0xFF);
    crc ^= (unsigned int8)(g_cfg.adc_thresh & 0xFF);
    crc ^= (unsigned int8)((g_cfg.adc_thresh >> 8) & 0xFF);
    crc ^= config_pack_flags();
    crc ^= g_cfg.sleep_sec;
    return crc;
}

void config_set_defaults(void) {
    g_cfg.step_ms         = DEF_STEP_MS;
    g_cfg.pulse_ms        = DEF_PULSE_MS;
    g_cfg.settle_ms       = DEF_SETTLE_MS;
    g_cfg.steps_per_pitch = DEF_STEPS_PER_PITCH;
    g_cfg.adc_thresh      = DEF_ADC_THRESH;
    g_cfg.sleep_sec       = DEF_SLEEP_SEC;
    g_cfg.dir_invert      = DEF_STEP_DIR_INVERT;
    g_cfg.ir_active_high  = DEF_IR_ACTIVE_HIGH;
    g_cfg.oled_flip_180   = DEF_OLED_FLIP_180;
    g_cfg.verbose_cli     = DEF_VERBOSE_CLI;
}

void config_save_eeprom(void) {
    eeprom_write_custom(EEPROM_ADDR_STEP_MS,   g_cfg.step_ms);
    eeprom_write_custom(EEPROM_ADDR_PULSE_MS,  g_cfg.pulse_ms);
    eeprom_write_custom(EEPROM_ADDR_SETTLE_MS, g_cfg.settle_ms);
    eeprom_write_custom(EEPROM_ADDR_STEPS_L,   (unsigned int8)(g_cfg.steps_per_pitch & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_STEPS_H,   (unsigned int8)((g_cfg.steps_per_pitch >> 8) & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_THRESH_L,  (unsigned int8)(g_cfg.adc_thresh & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_THRESH_H,  (unsigned int8)((g_cfg.adc_thresh >> 8) & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_FLAGS,     config_pack_flags());
    eeprom_write_custom(EEPROM_ADDR_SLEEP_SEC, g_cfg.sleep_sec);
    eeprom_write_custom(EEPROM_ADDR_CFG_CRC,   config_calc_crc());
    eeprom_write_custom(EEPROM_ADDR_CFG_MAGIC, EEPROM_CFG_MAGIC_VAL);
}

int1 config_load_eeprom(void) {
    unsigned int8 flags;
    unsigned int8 stored_crc;

    if (eeprom_read_custom(EEPROM_ADDR_CFG_MAGIC) == EEPROM_CFG_MAGIC_VAL) {
        g_cfg.step_ms         = eeprom_read_custom(EEPROM_ADDR_STEP_MS);
        g_cfg.pulse_ms        = eeprom_read_custom(EEPROM_ADDR_PULSE_MS);
        g_cfg.settle_ms       = eeprom_read_custom(EEPROM_ADDR_SETTLE_MS);
        g_cfg.steps_per_pitch = (((unsigned int16)eeprom_read_custom(EEPROM_ADDR_STEPS_H)) << 8) |
                                eeprom_read_custom(EEPROM_ADDR_STEPS_L);
        g_cfg.adc_thresh      = (((unsigned int16)eeprom_read_custom(EEPROM_ADDR_THRESH_H)) << 8) |
                                eeprom_read_custom(EEPROM_ADDR_THRESH_L);
        flags                 = eeprom_read_custom(EEPROM_ADDR_FLAGS);
        g_cfg.sleep_sec       = eeprom_read_custom(EEPROM_ADDR_SLEEP_SEC);
        stored_crc            = eeprom_read_custom(EEPROM_ADDR_CFG_CRC);

        g_cfg.dir_invert      = (flags & 0x01) ? 1 : 0;
        g_cfg.ir_active_high  = (flags & 0x02) ? 1 : 0;
        g_cfg.oled_flip_180   = (flags & 0x04) ? 1 : 0;
        g_cfg.verbose_cli     = (flags & 0x08) ? 1 : 0;

        if ((stored_crc == config_calc_crc()) &&
            (g_cfg.step_ms >= MIN_STEP_MS && g_cfg.step_ms <= MAX_STEP_MS) &&
            (g_cfg.pulse_ms >= MIN_PULSE_MS && g_cfg.pulse_ms <= MAX_PULSE_MS) &&
            (g_cfg.settle_ms >= MIN_SETTLE_MS && g_cfg.settle_ms <= MAX_SETTLE_MS) &&
            (g_cfg.steps_per_pitch >= MIN_STEPS_PER_PITCH && g_cfg.steps_per_pitch <= MAX_STEPS_PER_PITCH) &&
            (g_cfg.adc_thresh >= MIN_ADC_THRESH && g_cfg.adc_thresh <= MAX_ADC_THRESH) &&
            (g_cfg.sleep_sec <= 240)) {
            return 1;
        }
    }

    config_set_defaults();
    config_save_eeprom();
    return 0;
}

// ============================================================================
// KALICI SAYACLAR (B:, K:, E:) VE SERIT KUYRUGU YONETIMI
// ============================================================================
unsigned int16 eeprom_queue_count(void) {
    unsigned int16 span = (EEPROM_DATA_END - EEPROM_DATA_START) + 1;
    if (eeprom_head >= eeprom_tail) {
        return (eeprom_head - eeprom_tail);
    }
    return (span - (eeprom_tail - eeprom_head));
}

void eeprom_save_head(void) {
    eeprom_write_custom(EEPROM_ADDR_HEAD_L, (unsigned int8)(eeprom_head & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_HEAD_H, (unsigned int8)((eeprom_head >> 8) & 0xFF));
}

void eeprom_save_stats(void) {
    eeprom_write_custom(EEPROM_ADDR_BYTES_L,  (unsigned int8)(stat_bytes & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_BYTES_H,  (unsigned int8)((stat_bytes >> 8) & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_BLOCKS_L, (unsigned int8)(stat_blocks & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_BLOCKS_H, (unsigned int8)((stat_blocks >> 8) & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_ERRORS_L, (unsigned int8)(stat_errors & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_ERRORS_H, (unsigned int8)((stat_errors >> 8) & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_HIST_CNT, g_oled_hist_cnt);
}

void eeprom_reset_stats(void) {
    stat_bytes      = 0;
    stat_blocks     = 0;
    stat_errors     = 0;
    g_oled_hist_cnt = 0;
    eeprom_save_stats();
}

void save_pointers(void) {
    eeprom_write_custom(EEPROM_ADDR_STATE,  (unsigned int8)current_state);
    eeprom_write_custom(EEPROM_ADDR_HEAD_L, (unsigned int8)(eeprom_head & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_HEAD_H, (unsigned int8)((eeprom_head >> 8) & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_TAIL_L, (unsigned int8)(eeprom_tail & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_TAIL_H, (unsigned int8)((eeprom_tail >> 8) & 0xFF));
    eeprom_save_stats();
    eeprom_write_custom(EEPROM_ADDR_MAGIC,  EEPROM_MAGIC_VAL);
}

void load_state_and_sync(void) {
    unsigned int8 hl, hh, tl, th;

    // Ilk programlama sonrasi temiz baslangic
    if (eeprom_read_custom(EEPROM_ADDR_MAGIC) != EEPROM_MAGIC_VAL) {
        current_state   = STATE_IDLE;
        eeprom_head     = EEPROM_DATA_START;
        eeprom_tail     = EEPROM_DATA_START;
        stat_bytes      = 0;
        stat_blocks     = 0;
        stat_errors     = 0;
        g_oled_hist_cnt = 0;
        g_binary_mode   = 0;
        eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
        eeprom_write_custom(EEPROM_ADDR_JOB_META,  0);
        eeprom_write_custom(EEPROM_ADDR_CLI_DONE,  0);
        eeprom_write_custom(EEPROM_ADDR_CLI_TOTAL, 0);
        save_pointers();
        return;
    }

    // 1. Kalici OLED sayaclarini (B:, K:, E:) geri yukle!
    stat_bytes      = (((unsigned int16)eeprom_read_custom(EEPROM_ADDR_BYTES_H)) << 8) |
                      eeprom_read_custom(EEPROM_ADDR_BYTES_L);
    stat_blocks     = (((unsigned int16)eeprom_read_custom(EEPROM_ADDR_BLOCKS_H)) << 8) |
                      eeprom_read_custom(EEPROM_ADDR_BLOCKS_L);
    stat_errors     = (((unsigned int16)eeprom_read_custom(EEPROM_ADDR_ERRORS_H)) << 8) |
                      eeprom_read_custom(EEPROM_ADDR_ERRORS_L);
    g_oled_hist_cnt = eeprom_read_custom(EEPROM_ADDR_HIST_CNT);
    if (g_oled_hist_cnt > 16) g_oled_hist_cnt = 16;

    // 2. Kuyruk isaretcilerini geri yukle
    hl = eeprom_read_custom(EEPROM_ADDR_HEAD_L);
    hh = eeprom_read_custom(EEPROM_ADDR_HEAD_H);
    eeprom_head = (((unsigned int16)hh) << 8) | hl;
    if (eeprom_head < EEPROM_DATA_START || eeprom_head > EEPROM_DATA_END) {
        eeprom_head = EEPROM_DATA_START;
    }

    tl = eeprom_read_custom(EEPROM_ADDR_TAIL_L);
    th = eeprom_read_custom(EEPROM_ADDR_TAIL_H);
    eeprom_tail = (((unsigned int16)th) << 8) | tl;
    if (eeprom_tail < EEPROM_DATA_START || eeprom_tail > EEPROM_DATA_END) {
        eeprom_tail = EEPROM_DATA_START;
    }

    // 3. Zaten tamamen islenmis (Bit 5 == 1) satirlari ileri sar (tekrar delmeyi onle!)
    if (eeprom_head != eeprom_tail) {
        unsigned int16 guard = (EEPROM_DATA_END - EEPROM_DATA_START) + 1;
        while ((eeprom_tail != eeprom_head) && (guard > 0)) {
            unsigned int8 b = eeprom_read_custom(eeprom_tail);
            if (b == 0xFF) {
                eeprom_tail = eeprom_head;
                eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
                break;
            }
            if (b & (1 << 5)) {
                eeprom_tail++;
                if (eeprom_tail > EEPROM_DATA_END) eeprom_tail = EEPROM_DATA_START;
            } else {
                break;
            }
            guard--;
        }
    }

    if (eeprom_head != eeprom_tail) {
        current_state = STATE_PUNCHING;
    } else {
        eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
        current_state = STATE_IDLE;
    }
}

void hlvd_init(void) {
    unsigned int16 guard = 5000;
    HLVDCON = 0x1A;     // ~3.6V dusuk voltaj erken uyari esigi
    HLVDEN  = 1;
    while (!IRVST && guard > 0) {
        guard--;
    }
    HLVDIF = 0;
}

#INT_HLVD
void hlvd_isr(void) {
    HLVDIF           = 0;
    HLVDIE           = 0;
    g_sol_fire_ms    = 0;
    LATD             = 0x00;
    INDEX_SOL        = 0;
    STEP_COIL1_LAT   = 0;
    STEP_COIL2_LAT   = 0;
    STEP_COIL3_LAT   = 0;
    STEP_COIL4_LAT   = 0;
    g_power_fail_evt = 1;
}

void process_hlvd_event(void) {
    if (g_power_fail_evt) {
        g_power_fail_evt = 0;
        // Guc kesilirken step ilerleme asamasindaysa tam o anki kalan adimi da kaydet!
        if (eeprom_read_custom(EEPROM_ADDR_ROW_STAGE) == ROW_STAGE_STEPPING) {
            unsigned int16 rem = stepper_get_remaining();
            unsigned int8 meta = eeprom_read_custom(EEPROM_ADDR_STEP_META);
            unsigned int8 slot = (meta >> 4) & 0x07;
            unsigned int8 rem4 = (unsigned int8)((rem + 2) >> 2);
            eeprom_write_custom(EEPROM_ADDR_STEP_RING + slot, rem4);
        }
        save_pointers();
        hlvd_rearm_tick = sys_millis();
        hlvd_cooldown   = 1;
    } else if (hlvd_cooldown) {
        if ((sys_millis() - hlvd_rearm_tick) >= 150) {
            HLVDIF = 0;
            if (!HLVDIF) {
                hlvd_cooldown = 0;
                HLVDIE = 1;
            } else {
                hlvd_rearm_tick = sys_millis();
            }
        }
    }
}
