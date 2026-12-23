#include "registers.h"
#include "config.h"
#include "eeprom_hlvd.h"

// ============================================================================
// BANK-14 NO-INIT SRAM CANLI KURTARMA BLOGU (0xE00..0xE1F - Harici MCLR Koruma)
// Harici MCLR resetinde VDD kesilmedigi icin bu bolge sifirlanmaz; XOR+Rotate
// saglama (CRC) ile dogrulanarak tam kaldigi yarim-adimdan devam saglar.
// ============================================================================
#reserve 0xE00:0xE1F

typedef struct {
    unsigned int8  magic1;
    unsigned int8  magic2;
    unsigned int16 ee_head;
    unsigned int16 ee_tail;
    unsigned int16 s_bytes;
    unsigned int16 s_blocks;
    unsigned int16 s_errors;
    unsigned int8  tape_figs;
    unsigned int8  row_stage;
    unsigned int16 rem_mask;
    unsigned int16 step_rem;
    unsigned int8  step_phase;
    unsigned int8  job_flags;
    unsigned int16 cli_done;
    unsigned int16 cli_total;
    unsigned int8  proc_blk;
    unsigned int8  crc;
} RamCheckpointBox;

RamCheckpointBox g_ram_box;
#locate g_ram_box = 0xE00

#define RAM_MAGIC_1  0xA5
#define RAM_MAGIC_2  0x5C

// ============================================================================
// DAHILI 1 KB EEPROM KUYRUK VE KURTARMA DEGISKENLERI
// ============================================================================
unsigned int16  eeprom_head    = EEPROM_DATA_START;
unsigned int16  eeprom_tail    = EEPROM_DATA_START;
unsigned int16  g_ee_write_cnt = 0;
PunchCheckpoint g_ckpt;

static unsigned int32          hlvd_rearm_tick    = 0;
static int1                    hlvd_cooldown      = 0;
static volatile unsigned int16 hlvd_snap_step_rem = 0;
static volatile unsigned int8  hlvd_snap_phase    = 0;

unsigned int8 eeprom_read_custom(unsigned int16 address) {
    EEADR  = (unsigned int8)(address & 0xFF);
    EEADRH = (unsigned int8)((address >> 8) & 0x03);
    EEPGD  = 0;
    CFGS   = 0;
    RD     = 1;
    return EEDATA;
}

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

static void eeprom_write_u16(unsigned int16 addr_l, unsigned int16 val) {
    eeprom_write_custom(addr_l,     (unsigned int8)(val & 0xFF));
    eeprom_write_custom(addr_l + 1, (unsigned int8)((val >> 8) & 0xFF));
}

static unsigned int16 eeprom_read_u16(unsigned int16 addr_l) {
    unsigned int8 lo = eeprom_read_custom(addr_l);
    unsigned int8 hi = eeprom_read_custom(addr_l + 1);
    return (((unsigned int16)hi) << 8) | lo;
}

// ============================================================================
// NO-INIT RAM CHECKPOINT HESAPLAMA VE SENKRONIZASYON (<4 us, 0 EEPROM Asinmasi)
// ============================================================================
static unsigned int8 calc_ram_box_crc(void) {
    unsigned int8 *p = (unsigned int8 *)&g_ram_box;
    unsigned int8 crc = 0x3D;
    unsigned int8 i;
    // Son bayt olan crc haric tum baytlar uzerinden karistirmali saglama
    for (i = 0; i < (sizeof(RamCheckpointBox) - 1); i++) {
        crc = (unsigned int8)((crc << 1) | (crc >> 7));
        crc ^= p[i];
    }
    return crc;
}

void ram_ckpt_sync(void) {
    g_ram_box.magic1     = RAM_MAGIC_1;
    g_ram_box.magic2     = RAM_MAGIC_2;
    g_ram_box.ee_head    = eeprom_head;
    g_ram_box.ee_tail    = eeprom_tail;
    g_ram_box.s_bytes    = stat_bytes;
    g_ram_box.s_blocks   = stat_blocks;
    g_ram_box.s_errors   = stat_errors;
    g_ram_box.tape_figs  = g_tape_head_figs;
    g_ram_box.row_stage  = g_ckpt.row_stage;
    g_ram_box.rem_mask   = g_ckpt.rem_mask;
    g_ram_box.step_rem   = g_ckpt.step_rem;
    g_ram_box.step_phase = g_ckpt.step_phase;
    g_ram_box.job_flags  = g_ckpt.job_flags;
    g_ram_box.cli_done   = g_ckpt.cli_done;
    g_ram_box.cli_total  = g_ckpt.cli_total;
    g_ram_box.proc_blk   = g_ckpt.proc_blk_bytes;
    g_ram_box.crc        = calc_ram_box_crc();
}

void ram_ckpt_invalidate(void) {
    g_ram_box.magic1 = 0x00;
    g_ram_box.magic2 = 0x00;
    g_ram_box.crc    = 0x00;
}

static int1 ram_ckpt_is_valid(void) {
    if (!g_warm_reset) return 0;
    if (g_ram_box.magic1 != RAM_MAGIC_1 || g_ram_box.magic2 != RAM_MAGIC_2) return 0;
    if (g_ram_box.crc != calc_ram_box_crc()) return 0;
    if (g_ram_box.ee_head < EEPROM_DATA_START || g_ram_box.ee_head > EEPROM_DATA_END) return 0;
    if (g_ram_box.ee_tail < EEPROM_DATA_START || g_ram_box.ee_tail > EEPROM_DATA_END) return 0;
    if (g_ram_box.row_stage > ROW_STAGE_STEPPER) return 0;
    return 1;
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
    eeprom_write_u16(EEPROM_ADDR_STEPS_L,      g_cfg.steps_per_pitch);
    eeprom_write_u16(EEPROM_ADDR_THRESH_L,     g_cfg.adc_thresh);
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
        g_cfg.steps_per_pitch = eeprom_read_u16(EEPROM_ADDR_STEPS_L);
        g_cfg.adc_thresh      = eeprom_read_u16(EEPROM_ADDR_THRESH_L);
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
// EEPROM KUYRUK, KALICI SAYACLAR (B, K, E), FIGS VE SATIR-ICI CHECKPOINT
// ============================================================================
unsigned int16 eeprom_queue_count(void) {
    unsigned int16 span = (EEPROM_DATA_END - EEPROM_DATA_START) + 1;
    if (eeprom_head >= eeprom_tail) {
        return (eeprom_head - eeprom_tail);
    }
    return (span - (eeprom_tail - eeprom_head));
}

void save_counters_and_figs(void) {
    eeprom_write_u16(EEPROM_ADDR_BYTES_L,  stat_bytes);
    eeprom_write_u16(EEPROM_ADDR_BLOCKS_L, stat_blocks);
    eeprom_write_u16(EEPROM_ADDR_ERRORS_L, stat_errors);
    eeprom_write_custom(EEPROM_ADDR_TAPE_FIGS, g_tape_head_figs ? 1 : 0);
    ram_ckpt_sync();
}

void save_row_progress_eeprom(void) {
    eeprom_write_custom(EEPROM_ADDR_ROW_STAGE,  g_ckpt.row_stage);
    eeprom_write_u16(EEPROM_ADDR_REM_MASK_L,    g_ckpt.rem_mask);
    eeprom_write_u16(EEPROM_ADDR_STEP_REM_L,    g_ckpt.step_rem);
    eeprom_write_custom(EEPROM_ADDR_STEP_PHASE, g_ckpt.step_phase & 0x07);
    ram_ckpt_sync();
}

void save_job_meta_eeprom(void) {
    eeprom_write_custom(EEPROM_ADDR_JOB_FLAGS, g_ckpt.job_flags);
    eeprom_write_u16(EEPROM_ADDR_CLI_DONE_L,   g_ckpt.cli_done);
    eeprom_write_u16(EEPROM_ADDR_CLI_TOT_L,    g_ckpt.cli_total);
    eeprom_write_custom(EEPROM_ADDR_PROC_BLK,  g_ckpt.proc_blk_bytes);
    ram_ckpt_sync();
}

void save_pointers(void) {
    eeprom_write_custom(EEPROM_ADDR_STATE, (unsigned int8)current_state);
    eeprom_write_u16(EEPROM_ADDR_HEAD_L,   eeprom_head);
    eeprom_write_u16(EEPROM_ADDR_TAIL_L,   eeprom_tail);
    save_counters_and_figs();
    save_row_progress_eeprom();
    save_job_meta_eeprom();
    eeprom_write_custom(EEPROM_ADDR_MAGIC, EEPROM_MAGIC_VAL);
}

void eeprom_clear_queue(void) {
    eeprom_tail      = eeprom_head;
    g_ckpt.row_stage = ROW_STAGE_NONE;
    g_ckpt.rem_mask  = 0;
    g_ckpt.step_rem  = 0;
    g_ckpt.job_flags = 0;
    g_ckpt.cli_done  = 0;
    g_ckpt.cli_total = 0;
    save_pointers();
}

// Donus: 1 = Yarim kalan zimbalama isi kurtarildi ve devam edecek, 0 = Bosta hazir
int1 load_state_and_sync(void) {
    unsigned int16 old_tail;

    // 1. Ilk kurulum / yeni bellek haritasi baslangici
    if (eeprom_read_custom(EEPROM_ADDR_MAGIC) != EEPROM_MAGIC_VAL) {
        ram_ckpt_invalidate();
        current_state          = STATE_IDLE;
        eeprom_head            = EEPROM_DATA_START;
        eeprom_tail            = EEPROM_DATA_START;
        stat_bytes             = 0;
        stat_blocks            = 0;
        stat_errors            = 0;
        g_tape_head_figs       = 0;
        g_binary_mode          = 0;
        g_ckpt.row_stage       = ROW_STAGE_NONE;
        g_ckpt.rem_mask        = 0;
        g_ckpt.step_rem        = 0;
        g_ckpt.step_phase      = 0;
        g_ckpt.job_flags       = 0;
        g_ckpt.cli_done        = 0;
        g_ckpt.cli_total       = 0;
        g_ckpt.proc_blk_bytes  = 0;
        save_pointers();
        return 0;
    }

    // 2. Soguk acilis (0V guc kesintisi) temelini EEPROM'dan yukle
    eeprom_head            = eeprom_read_u16(EEPROM_ADDR_HEAD_L);
    eeprom_tail            = eeprom_read_u16(EEPROM_ADDR_TAIL_L);
    stat_bytes             = eeprom_read_u16(EEPROM_ADDR_BYTES_L);
    stat_blocks            = eeprom_read_u16(EEPROM_ADDR_BLOCKS_L);
    stat_errors            = eeprom_read_u16(EEPROM_ADDR_ERRORS_L);
    g_tape_head_figs       = eeprom_read_custom(EEPROM_ADDR_TAPE_FIGS) ? 1 : 0;

    g_ckpt.row_stage       = eeprom_read_custom(EEPROM_ADDR_ROW_STAGE);
    g_ckpt.rem_mask        = eeprom_read_u16(EEPROM_ADDR_REM_MASK_L) & 0x01FF;
    g_ckpt.step_rem        = eeprom_read_u16(EEPROM_ADDR_STEP_REM_L);
    g_ckpt.step_phase      = eeprom_read_custom(EEPROM_ADDR_STEP_PHASE) & 0x07;
    g_ckpt.job_flags       = eeprom_read_custom(EEPROM_ADDR_JOB_FLAGS);
    g_ckpt.cli_done        = eeprom_read_u16(EEPROM_ADDR_CLI_DONE_L);
    g_ckpt.cli_total       = eeprom_read_u16(EEPROM_ADDR_CLI_TOT_L);
    g_ckpt.proc_blk_bytes  = eeprom_read_custom(EEPROM_ADDR_PROC_BLK);

    if (eeprom_head < EEPROM_DATA_START || eeprom_head > EEPROM_DATA_END) eeprom_head = EEPROM_DATA_START;
    if (eeprom_tail < EEPROM_DATA_START || eeprom_tail > EEPROM_DATA_END) eeprom_tail = EEPROM_DATA_START;
    if (g_ckpt.row_stage > ROW_STAGE_STEPPER) g_ckpt.row_stage = ROW_STAGE_NONE;

    // 3. Harici MCLR / WDT Sicak Reset olduysa ve Bank-14 No-Init SRAM gecerliyse
    //    1 yarim-adim (3 ms) hassasiyetindeki canli SRAM verisini ustune uygula!
    if (ram_ckpt_is_valid()) {
        eeprom_head            = g_ram_box.ee_head;
        eeprom_tail            = g_ram_box.ee_tail;
        stat_bytes             = g_ram_box.s_bytes;
        stat_blocks            = g_ram_box.s_blocks;
        stat_errors            = g_ram_box.s_errors;
        g_tape_head_figs       = g_ram_box.tape_figs ? 1 : 0;
        g_ckpt.row_stage       = g_ram_box.row_stage;
        g_ckpt.rem_mask        = g_ram_box.rem_mask & 0x01FF;
        g_ckpt.step_rem        = g_ram_box.step_rem;
        g_ckpt.step_phase      = g_ram_box.step_phase & 0x07;
        g_ckpt.job_flags       = g_ram_box.job_flags;
        g_ckpt.cli_done        = g_ram_box.cli_done;
        g_ckpt.cli_total       = g_ram_box.cli_total;
        g_ckpt.proc_blk_bytes  = g_ram_box.proc_blk;
    }

    // Step motor rotor fazini kesinti oncesi faza oturt
    stepper_set_phase(g_ckpt.step_phase);

    // 4. Kuyrukta zaten tamamlanmis (Bit 5 == 1) satirlar varsa bunlari atla (asla tekrar delme!)
    old_tail = eeprom_tail;
    if (eeprom_head != eeprom_tail) {
        unsigned int16 guard = (EEPROM_DATA_END - EEPROM_DATA_START) + 1;
        while ((eeprom_tail != eeprom_head) && (guard > 0)) {
            unsigned int8 b = eeprom_read_custom(eeprom_tail);
            if (b == 0xFF) {
                eeprom_tail = eeprom_head;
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

    if (eeprom_tail != old_tail) {
        // Eski kuyruk isaretcisi ilerlediyse mevcut yeni satir henuz baslamamistir
        g_ckpt.row_stage = ROW_STAGE_NONE;
        g_ckpt.rem_mask  = 0;
        g_ckpt.step_rem  = 0;
    }

    if (eeprom_head != eeprom_tail) {
        if (g_ckpt.step_rem > g_cfg.steps_per_pitch) {
            g_ckpt.step_rem = g_cfg.steps_per_pitch;
        }
        current_state = STATE_PUNCHING;
        save_pointers();
        return 1;
    }

    g_ckpt.row_stage = ROW_STAGE_NONE;
    g_ckpt.rem_mask  = 0;
    g_ckpt.step_rem  = 0;
    g_ckpt.job_flags = 0;
    g_binary_mode    = 0;
    current_state    = STATE_IDLE;
    save_pointers();
    return 0;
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

// Guc kesilmeye basladigi anda (<1.5 us) bobinleri keser ve step sayacini yakalar
#INT_HLVD
void hlvd_isr(void) {
    HLVDIF             = 0;
    HLVDIE             = 0;
    g_sol_fire_ms      = 0;
    LATD               = 0x00;
    INDEX_SOL          = 0;
    STEP_COIL1_LAT     = 0;
    STEP_COIL2_LAT     = 0;
    STEP_COIL3_LAT     = 0;
    STEP_COIL4_LAT     = 0;
    hlvd_snap_step_rem = g_step_remaining;
    hlvd_snap_phase    = g_step_phase;
    g_power_fail_evt   = 1;
}

void process_hlvd_event(void) {
    if (g_power_fail_evt) {
        g_power_fail_evt = 0;
        if (g_ckpt.row_stage == ROW_STAGE_STEPPER && hlvd_snap_step_rem > 0) {
            g_ckpt.step_rem = hlvd_snap_step_rem;
        }
        g_ckpt.step_phase = hlvd_snap_phase;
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
