#include "registers.h"
#include "config.h"
#include "uart.h"
#include "eeprom_hlvd.h"
#include "font5x7.h"
#include "oled_ssd1306.h"
#include "tape_mech.h"

#define READ_SETTLE_MS      6
#define SOLTEST_PAUSE_MS    180
#define STEP_EE_CKPT_DELTA  64  // Guc kablosu sokulmesine karsi her 64 yarim-adimda EEPROM yedegi

// ============================================================================
// ZIMBALAMA, OKUMA, TERS SARMA, MANUEL HAREKET VE SOLENOID TEST DEGISKENLERI
// ============================================================================
static unsigned int32 punch_last_tick       = 0;
static unsigned int8  punch_substate        = 0;
static unsigned int8  current_punch_data    = 0;
static unsigned int16 punch_rem_mask        = 0x0000;
static unsigned int8  active_sol_bit        = 0;
static unsigned int16 last_ee_step_ckpt     = 0;
static unsigned int8  processed_block_bytes = 0;

static int1           raw_punch_active      = 0;
static int1           flush_ack_pending     = 0;
static int1           cli_punch_active      = 0;
static unsigned int16 cli_punch_total       = 0;
static unsigned int16 cli_punch_done        = 0;
static unsigned int8  cli_punch_figs        = 0;

static unsigned int8  read_substate         = 0;
static unsigned int32 read_settle_tick      = 0;
static unsigned int8  last_index_ir         = 0;
static unsigned int16 last_hole_odom        = 0;
static int1           read_binary_out       = 0;
static unsigned int8  read_figs_mode        = 0;
static unsigned int16 read_target_rows      = 0;
static unsigned int16 read_done_rows        = 0;

static unsigned int16 rewind_target_holes   = 0;
static unsigned int16 rewind_done_holes     = 0;
static int1           rewind_cli_report     = 0;

static int1           move_cli_report       = 0;
static signed int8    move_last_dir         = 1;

static SystemState    paused_prev_state     = STATE_IDLE;
static unsigned int16 paused_step_remaining = 0;
static signed int8    paused_step_dir       = 1;

static unsigned int8  soltest_ch            = 0;
static unsigned int8  soltest_substate      = 0;
static unsigned int32 soltest_tick          = 0;
static int1           soltest_single_only   = 0;

static unsigned int16 calc_end_of_tape_steps(void) {
    return (g_cfg.steps_per_pitch << 1) + (g_cfg.steps_per_pitch >> 1);
}

static unsigned int8 decode_ita2_stream(unsigned int8 code5, unsigned int8 *figs_state) {
    code5 &= 0x1F;
    if (code5 == 0)  return '_';
    if (code5 == 27) { *figs_state = 1; return '#'; }
    if (code5 == 31) { *figs_state = 0; return '^'; }
    if (*figs_state) return ita2_figs_ascii[code5];
    return ita2_ltrs_ascii[code5];
}

static unsigned int8 pack_job_flags(void) {
    unsigned int8 f = 0;
    if (cli_punch_active)  f |= 0x01;
    if (g_binary_mode)     f |= 0x02;
    if (flush_ack_pending) f |= 0x04;
    return f;
}

static void sync_ckpt_struct(void) {
    g_ckpt.job_flags      = pack_job_flags();
    g_ckpt.cli_done       = cli_punch_done;
    g_ckpt.cli_total      = cli_punch_total;
    g_ckpt.proc_blk_bytes = processed_block_bytes;
    g_ckpt.step_phase     = stepper_get_phase();
    ram_ckpt_sync();
}

// ============================================================================
// AKTUATOR GUVENLI KAPATMA VE DURDURMA
// ============================================================================
void stepper_off(void) {
    stepper_start_steps(0, +1);
}

void solenoids_off(void) {
    TMR2IE        = 0;
    g_sol_fire_ms = 0;
    LATD          = 0x00;
    INDEX_SOL     = 0;
    TMR2IE        = 1;
}

void stop_all_operations(int1 clear_queue) {
    solenoids_off();
    stepper_off();
    punch_substate    = 0;
    punch_rem_mask    = 0;
    raw_punch_active  = 0;
    flush_ack_pending = 0;
    cli_punch_active  = 0;
    read_substate     = 0;
    move_cli_report       = 0;
    soltest_substate      = 0;
    paused_prev_state     = STATE_IDLE;
    paused_step_remaining = 0;
    g_binary_mode         = 0;

    if (clear_queue) {
        eeprom_tail           = eeprom_head;
        processed_block_bytes = 0;
        g_ckpt.row_stage      = ROW_STAGE_NONE;
        g_ckpt.rem_mask       = 0;
        g_ckpt.step_rem       = 0;
        g_ckpt.cli_done       = 0;
        g_ckpt.cli_total      = 0;
    } else if (current_state == STATE_PUNCHING) {
        // Kuyruk temizlenmeden durdurulduysa mevcut adimi koru
        if (g_ckpt.row_stage == ROW_STAGE_STEPPER) {
            g_ckpt.step_rem = stepper_get_remaining();
        }
    }

    current_state = STATE_IDLE;
    sync_ckpt_struct();
    save_pointers();
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

SystemState tape_get_paused_prev_state(void) {
    return paused_prev_state;
}

int1 tape_pause_job(void) {
    unsigned int16 rem_steps;

    if (current_state == STATE_IDLE || current_state == STATE_SLEEP || current_state == STATE_PAUSED) {
        return 0;
    }

    rem_steps             = stepper_get_remaining();
    paused_prev_state     = current_state;
    paused_step_remaining = 0;
    paused_step_dir       = +1;

    solenoids_off();
    stepper_off();

    if (paused_prev_state == STATE_PUNCHING) {
        if (punch_substate == 2) {
            // Yarim kalan solenoid darbesi RESUME'da tam sureyle yeniden vurulsun
            punch_substate = 1;
        } else if (punch_substate == 4) {
            paused_step_remaining = rem_steps;
            g_ckpt.step_rem       = rem_steps;
            g_ckpt.step_phase     = stepper_get_phase();
        }
        sync_ckpt_struct();
        save_row_progress_eeprom();
        save_pointers();
    } else if (paused_prev_state == STATE_MOVING) {
        paused_step_remaining = rem_steps;
        paused_step_dir       = move_last_dir;
    } else if (paused_prev_state == STATE_SOLTEST) {
        if (soltest_substate == 1) {
            soltest_substate = 0;
        }
    }

    current_state = STATE_PAUSED;
    oled_mark_dirty(OLED_DIRTY_STATUS);
    return 1;
}

int1 tape_resume_job(void) {
    SystemState target;

    if (current_state != STATE_PAUSED || paused_prev_state == STATE_IDLE) {
        return 0;
    }

    target            = paused_prev_state;
    paused_prev_state = STATE_IDLE;

    if (target == STATE_PUNCHING) {
        if (punch_substate == 4 && paused_step_remaining > 0) {
            stepper_start_steps(paused_step_remaining, +1);
        }
        paused_step_remaining = 0;
    } else if (target == STATE_READING) {
        last_index_ir  = read_ir_index();
        last_hole_odom = stepper_get_odometer();
        if (read_substate == 1) {
            read_settle_tick = sys_millis();
        }
    } else if (target == STATE_REWINDING) {
        last_index_ir  = read_ir_index();
        last_hole_odom = stepper_get_odometer();
    } else if (target == STATE_MOVING) {
        if (paused_step_remaining > 0) {
            stepper_start_steps(paused_step_remaining, paused_step_dir);
        }
        paused_step_remaining = 0;
    } else if (target == STATE_SOLTEST) {
        if (soltest_substate == 2) {
            soltest_tick = sys_millis();
        }
    }

    current_state = target;
    oled_mark_dirty(OLED_DIRTY_STATUS);
    return 1;
}

// ============================================================================
// RESET / GUC KESINTISI SONRASI TAM KALDIGI BOBIN VE STEP ADIMINDAN KURTARMA
// ============================================================================
void tape_restore_recovered_job(int1 announce_uart) {
    unsigned int16 q_rem = eeprom_queue_count();

    solenoids_off();
    stepper_off();
    raw_punch_active = 0;

    cli_punch_active      = (g_ckpt.job_flags & 0x01) ? 1 : 0;
    g_binary_mode         = (g_ckpt.job_flags & 0x02) ? 1 : 0;
    flush_ack_pending     = (g_ckpt.job_flags & 0x04) ? 1 : 0;
    cli_punch_done        = g_ckpt.cli_done;
    cli_punch_total       = g_ckpt.cli_total;
    processed_block_bytes = g_ckpt.proc_blk_bytes;

    // Eger ne CLI ne binary bayragi kaldiysa kullaniciya ilerleme gostermek icin CLI sayacini kur
    if (!cli_punch_active && !g_binary_mode) {
        cli_punch_active = 1;
        cli_punch_done   = 0;
        cli_punch_total  = q_rem;
    } else if (cli_punch_active && (cli_punch_done + q_rem) != cli_punch_total) {
        cli_punch_total = cli_punch_done + q_rem;
    }

    cli_punch_figs = g_tape_head_figs ? 1 : 0;
    oled_set_figs_mode(g_tape_head_figs);
    stepper_set_phase(g_ckpt.step_phase);

    if (g_ckpt.row_stage == ROW_STAGE_STEPPER) {
        // Bu satirin TUM solenoid delikleri kesintiden once ZATEN delindi!
        // Asla tekrar solenoid vurma; yalnizca kalan yarim-adim kadar kagidi ilerlet!
        current_punch_data = eeprom_read_custom(eeprom_tail);
        punch_rem_mask     = 0;
        if (g_ckpt.step_rem > g_cfg.steps_per_pitch) {
            g_ckpt.step_rem = g_cfg.steps_per_pitch;
        }
        last_ee_step_ckpt = g_ckpt.step_rem;
        if (g_ckpt.step_rem > 0) {
            stepper_start_steps(g_ckpt.step_rem, +1);
        }
        punch_substate = 4;
    } else if (g_ckpt.row_stage == ROW_STAGE_SOLENOIDS) {
        // Bu satirin bazi solenoidleri delindi; yalnizca kalan (1 olan) solenoid bitlerini vur!
        current_punch_data = eeprom_read_custom(eeprom_tail);
        punch_rem_mask     = g_ckpt.rem_mask & 0x01FF;
        if (punch_rem_mask != 0) {
            punch_substate = 1;
        } else {
            g_ckpt.row_stage  = ROW_STAGE_STEPPER;
            g_ckpt.step_rem   = g_cfg.steps_per_pitch;
            last_ee_step_ckpt = g_ckpt.step_rem;
            save_row_progress_eeprom();
            stepper_start_steps(g_ckpt.step_rem, +1);
            punch_substate = 4;
        }
    } else {
        // Satir henuz baslamamisti; bastan temiz basla
        punch_rem_mask = 0;
        punch_substate = 0;
    }

    current_state = STATE_PUNCHING;
    oled_mark_dirty(OLED_DIRTY_ALL);

    if (announce_uart && !g_binary_mode) {
        uart_puts("[KURTARMA] Kaldigi yerden devam ediyor -> Satir ");
        uart_put_u16(cli_punch_done + 1);
        uart_send('/');
        uart_put_u16(cli_punch_total);
        uart_puts(", Asama=");
        if (g_ckpt.row_stage == ROW_STAGE_STEPPER) {
            uart_puts("STEP(KalanAdim=");
            uart_put_u16(g_ckpt.step_rem);
            uart_send(')');
        } else if (g_ckpt.row_stage == ROW_STAGE_SOLENOIDS) {
            uart_puts("SOLENOID(Maske=0x");
            uart_put_hex8((unsigned int8)(punch_rem_mask >> 8));
            uart_put_hex8((unsigned int8)(punch_rem_mask & 0xFF));
            uart_send(')');
        } else {
            uart_puts("YENI_SATIR");
        }
        uart_crlf();
    }
}

// ============================================================================
// DISARIDAN (CLI VE BINARY MOD) IS BASLATMA FONKSIYONLARI
// ============================================================================
int1 tape_enqueue_eeprom_byte(unsigned int8 frame_byte) {
    unsigned int16 next_head = eeprom_head + 1;
    if (next_head > EEPROM_DATA_END) next_head = EEPROM_DATA_START;
    if (next_head == eeprom_tail) {
        return 0;
    }
    frame_byte &= ~(1 << 5);
    eeprom_write_custom(eeprom_head, frame_byte);
    eeprom_head = next_head;
    ram_ckpt_sync();
    return 1;
}

void tape_start_cli_punch_job(unsigned int16 total_frames) {
    solenoids_off();
    stepper_off();
    punch_substate        = 0;
    punch_rem_mask        = 0;
    raw_punch_active      = 0;
    flush_ack_pending     = 0;
    g_binary_mode         = 0;
    cli_punch_active      = 1;
    cli_punch_total       = total_frames;
    cli_punch_done        = 0;
    cli_punch_figs        = g_tape_head_figs ? 1 : 0; // Onceki PUNCH modundan (LTRS/FIGS) devam!
    oled_set_figs_mode(g_tape_head_figs);             // OLED cozucusunu de ayni moda senkronla!
    processed_block_bytes = 0;

    g_ckpt.row_stage      = ROW_STAGE_NONE;
    g_ckpt.rem_mask       = 0;
    g_ckpt.step_rem       = 0;
    current_state         = STATE_PUNCHING;
    sync_ckpt_struct();
    save_pointers();
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

void tape_start_raw_punch(unsigned int8 raw_8bit) {
    solenoids_off();
    stepper_off();
    current_punch_data = raw_8bit;
    punch_rem_mask     = ((unsigned int16)raw_8bit) | 0x0100;
    raw_punch_active   = 1;
    cli_punch_active   = 0;
    punch_substate     = 1;
    current_state      = STATE_PUNCHING;
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

void tape_fire_single_solenoid(unsigned int8 ch_1_to_9) {
    if (ch_1_to_9 < 1 || ch_1_to_9 > 9) return;
    solenoids_off();
    stepper_off();
    soltest_ch          = ch_1_to_9 - 1;
    soltest_single_only = 1;
    soltest_substate    = 0;
    current_state       = STATE_SOLTEST;
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

void tape_start_solenoid_test(void) {
    solenoids_off();
    stepper_off();
    soltest_ch          = 0;
    soltest_single_only = 0;
    soltest_substate    = 0;
    current_state       = STATE_SOLTEST;
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

void tape_start_manual_steps(signed int32 steps) {
    if (steps == 0) return;
    solenoids_off();
    if (steps > 0) {
        move_last_dir = +1;
        stepper_start_steps((unsigned int16)steps, +1);
    } else {
        move_last_dir = -1;
        stepper_start_steps((unsigned int16)(-steps), -1);
    }
    move_cli_report = 1;
    current_state   = STATE_MOVING;
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

void tape_start_read(unsigned int16 target_rows, int1 binary_raw_out) {
    solenoids_off();
    stepper_off();
    read_substate    = 0;
    read_binary_out  = binary_raw_out;
    read_figs_mode   = 0;
    oled_set_figs_mode(0);
    read_target_rows = target_rows;
    read_done_rows   = 0;
    last_index_ir    = read_ir_index();
    last_hole_odom   = stepper_get_odometer();
    current_state    = STATE_READING;
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

void tape_start_rewind(unsigned int16 target_holes, int1 cli_report) {
    solenoids_off();
    stepper_off();
    rewind_target_holes = target_holes;
    rewind_done_holes   = 0;
    rewind_cli_report   = cli_report;
    last_index_ir       = read_ir_index();
    last_hole_odom      = stepper_get_odometer();
    current_state       = STATE_REWINDING;
    oled_mark_dirty(OLED_DIRTY_STATUS);
}

// ============================================================================
// BINARY AKIS TEK-HARF KOMUTLARI (pc_to_tape.py Uyumlu + 'f' Flush)
// ============================================================================
void process_binary_commands(void) {
    unsigned int8 cmd;
    if (pending_cmd == 0) return;

    RC1IE       = 0;
    cmd         = pending_cmd;
    pending_cmd = 0;
    RC1IE       = 1;

    if (cmd == CMD_STOP) {
        stop_all_operations(0);
        uart_send('S');
    } else if (cmd == CMD_READ) {
        g_binary_mode = 0;
        tape_start_read(0, 1);
    } else if (cmd == CMD_REWIND) {
        g_binary_mode = 0;
        tape_start_rewind(0, 0);
    } else if (cmd == CMD_PUNCH) {
        solenoids_off();
        stepper_off();
        punch_substate        = 0;
        punch_rem_mask        = 0;
        raw_punch_active      = 0;
        cli_punch_active      = 0;
        flush_ack_pending     = 0;
        processed_block_bytes = 0;
        g_binary_mode         = 1;
        g_tape_head_figs      = 0;
        oled_set_figs_mode(0);
        g_ckpt.row_stage      = ROW_STAGE_NONE;
        current_state         = STATE_IDLE;
        sync_ckpt_struct();
        save_pointers();
        oled_mark_dirty(OLED_DIRTY_STATUS);
        uart_send('P');
    } else if (cmd == CMD_FLUSH) {
        if (eeprom_head != eeprom_tail || current_state == STATE_PUNCHING) {
            flush_ack_pending = 1;
            sync_ckpt_struct();
            save_job_meta_eeprom();
        } else {
            if (processed_block_bytes > 0) {
                stat_blocks++;
                processed_block_bytes = 0;
            }
            g_binary_mode = 0;
            sync_ckpt_struct();
            save_pointers();
            uart_send('A');
        }
    } else if (cmd == CMD_CLEAR) {
        oled_clear_log();
        save_counters_and_figs();
    }
}

void process_hw_button(int1 btn_pressed) {
    if (!btn_pressed) return;

    if (current_state == STATE_PAUSED) {
        if (tape_resume_job() && !g_binary_mode) {
            uart_puts("[BTN] Is devam ediyor\r\n");
        }
    } else if (current_state != STATE_IDLE) {
        if (tape_pause_job() && !g_binary_mode) {
            uart_puts("[BTN] Duraklatildi (Devam: RESUME veya buton)\r\n");
        }
    } else {
        solenoids_off();
        move_last_dir = +1;
        stepper_start_steps(g_cfg.steps_per_pitch, +1);
        move_cli_report = 1;
        current_state   = STATE_MOVING;
        uart_puts("[BTN] 1 Satir (2.54 mm) ilerletiliyor...\r\n");
        oled_mark_dirty(OLED_DIRTY_STATUS);
    }
}

void process_ram_to_eeprom(void) {
    if (g_binary_mode && uart_has_data()) {
        unsigned int8 data = uart_pop_byte();
        if (tape_enqueue_eeprom_byte(data)) {
            // Binary akista gelen son bayt ise EEPROM HEAD isaretcisini kalici guncelle
            if (!uart_has_data()) {
                eeprom_write_custom(EEPROM_ADDR_HEAD_L, (unsigned int8)(eeprom_head & 0xFF));
                eeprom_write_custom(EEPROM_ADDR_HEAD_H, (unsigned int8)((eeprom_head >> 8) & 0xFF));
                eeprom_write_custom(EEPROM_ADDR_STATE,  (unsigned int8)STATE_PUNCHING);
                ram_ckpt_sync();
            }
        }
    }
}

// ============================================================================
// ZIMBALAMA DURUM MAKINESI (ALT-BOBIN VE ALT-ADIM KESINTI KORUMALI)
// ============================================================================
void process_punch(void) {
    if (punch_substate == 0) {
        if (eeprom_head != eeprom_tail) {
            unsigned int8 punch_byte;
            current_punch_data = eeprom_read_custom(eeprom_tail);

            if (!check_even_parity(current_punch_data)) {
                unsigned int16 scan_ptr = eeprom_tail;
                unsigned int8  limit    = TAPE_BLOCK_SIZE;

                stat_errors++;
                if (g_binary_mode) {
                    uart_send('E');
                } else {
                    uart_puts("!ERR,PARITE_HATASI,FRAME=0x");
                    uart_put_hex8(current_punch_data);
                    uart_crlf();
                }

                while (limit > 0) {
                    if (eeprom_read_custom(scan_ptr) & (1 << 6)) {
                        eeprom_tail = scan_ptr;
                        break;
                    }
                    if (scan_ptr == EEPROM_DATA_START) scan_ptr = EEPROM_DATA_END;
                    else                               scan_ptr--;
                    limit--;
                }
                eeprom_head           = eeprom_tail;
                processed_block_bytes = 0;
                punch_rem_mask        = 0;
                cli_punch_active      = 0;
                flush_ack_pending     = 0;
                g_ckpt.row_stage      = ROW_STAGE_NONE;
                g_ckpt.rem_mask       = 0;
                g_ckpt.step_rem       = 0;
                uart_clear_rx();
                solenoids_off();
                stepper_off();
                current_state = STATE_IDLE;
                sync_ckpt_struct();
                save_pointers();
                oled_mark_dirty(OLED_DIRTY_STATUS);
                return;
            }

            punch_byte     = current_punch_data | (1 << 5);
            punch_rem_mask = ((unsigned int16)punch_byte) | 0x0100;
            stepper_off();

            // Yeni satirin bobin maskesini hem SRAM hem EEPROM'a isaretle
            g_ckpt.row_stage  = ROW_STAGE_SOLENOIDS;
            g_ckpt.rem_mask   = punch_rem_mask;
            g_ckpt.step_rem   = g_cfg.steps_per_pitch;
            g_ckpt.step_phase = stepper_get_phase();
            save_row_progress_eeprom();

            punch_substate = 1;
        } else {
            solenoids_off();
            stepper_off();
            if (flush_ack_pending) {
                flush_ack_pending = 0;
                if (processed_block_bytes > 0) {
                    stat_blocks++;
                    processed_block_bytes = 0;
                }
                g_binary_mode = 0;
                uart_send('A');
            } else if (cli_punch_active) {
                cli_punch_active = 0;
                stat_blocks++;
                uart_puts("+OK,PUNCH_TAMAMLANDI,SATIR=");
                uart_put_u16(cli_punch_done);
                uart_puts(",TOPLAM=");
                uart_put_u16(stat_bytes);
                uart_crlf();
            }
            g_ckpt.row_stage = ROW_STAGE_NONE;
            g_ckpt.rem_mask  = 0;
            g_ckpt.step_rem  = 0;
            current_state    = STATE_IDLE;
            sync_ckpt_struct();
            save_pointers();
            oled_mark_dirty(OLED_DIRTY_STATUS);
        }
    } else if (punch_substate == 1) {
        // Maskeden siradaki tek biti sec; darbe TAMAMLANANA kadar maskeden silme!
        unsigned int8 b;
        int1 found = 0;

        for (b = 0; b < 9; b++) {
            if ((punch_rem_mask >> b) & 0x0001) {
                active_sol_bit = b;
                found = 1;
                break;
            }
        }

        if (found) {
            TMR2IE = 0;
            if (b < 8) {
                LATD      = (unsigned int8)(1 << b);
                INDEX_SOL = 0;
            } else {
                LATD      = 0x00;
                INDEX_SOL = 1;
            }
            g_sol_fire_ms = g_cfg.pulse_ms;
            TMR2IE = 1;
            punch_substate = 2;
        } else {
            if (!raw_punch_active) {
                g_ckpt.row_stage  = ROW_STAGE_STEPPER;
                g_ckpt.rem_mask   = 0;
                g_ckpt.step_rem   = g_cfg.steps_per_pitch;
                g_ckpt.step_phase = stepper_get_phase();
                save_row_progress_eeprom();
            }
            last_ee_step_ckpt = g_cfg.steps_per_pitch;
            stepper_start_steps(g_cfg.steps_per_pitch, +1);
            punch_substate = 4;
        }
    } else if (punch_substate == 2) {
        // Solenoid darbesi tam suresini doldurdugunda biti maskeden dus ve kaydet!
        if (g_sol_fire_ms == 0) {
            punch_last_tick = sys_millis();
            punch_rem_mask &= ~((unsigned int16)1 << active_sol_bit);

            if (!raw_punch_active) {
                g_ckpt.rem_mask = punch_rem_mask;
                if (punch_rem_mask == 0) {
                    // Bu satirin TUM delikleri delindi! Step baslamadan once EEPROM'a isle
                    // ki reset/guc kesintisinde ASLA ayni satira ikinci kez bobin vurmasin!
                    g_ckpt.row_stage = ROW_STAGE_STEPPER;
                    g_ckpt.step_rem  = g_cfg.steps_per_pitch;
                }
                g_ckpt.step_phase = stepper_get_phase();
                save_row_progress_eeprom(); // 25 ms yerlesme suresinin icinde ~4 ms'de tamamlanir
            }

            punch_substate = 3;
        }
    } else if (punch_substate == 3) {
        if ((sys_millis() - punch_last_tick) >= g_cfg.settle_ms) {
            if (punch_rem_mask != 0) {
                punch_substate = 1;
            } else {
                last_ee_step_ckpt = g_cfg.steps_per_pitch;
                stepper_start_steps(g_cfg.steps_per_pitch, +1);
                punch_substate = 4;
            }
        }
    } else if (punch_substate == 4) {
        unsigned int16 rem = stepper_get_remaining();

        // Canli yarim-adim ilerlemesini her dongude No-Init SRAM'a yaz (MCLR'de 1 adim hassasiyeti!)
        if (!raw_punch_active) {
            g_ckpt.step_rem   = rem;
            g_ckpt.step_phase = stepper_get_phase();
            ram_ckpt_sync();

            // Ani 0V kablo cekilmesine karsi her 64 adimda bir EEPROM'u da guncelle (GIE=1, sifir takilma)
            if ((last_ee_step_ckpt > rem) && ((last_ee_step_ckpt - rem) >= STEP_EE_CKPT_DELTA)) {
                last_ee_step_ckpt = rem;
                save_row_progress_eeprom();
            }
        }

        if (rem == 0) {
            unsigned int8 code5;
            stepper_off();

            if (raw_punch_active) {
                unsigned int8 disp = (current_punch_data >= 32 && current_punch_data <= 95)
                                     ? current_punch_data : '*';
                raw_punch_active = 0;
                stat_bytes++;
                save_counters_and_figs();
                oled_push_raw_byte(current_punch_data, disp);
                uart_puts("+OK,PUNCHRAW_TAMAMLANDI,HEX=0x");
                uart_put_hex8(current_punch_data);
                uart_puts(",BIN=");
                uart_put_bin8(current_punch_data);
                uart_crlf();
                punch_substate = 0;
                current_state  = STATE_IDLE;
                oled_mark_dirty(OLED_DIRTY_STATUS);
                return;
            }

            // Kagida fiziksel olarak basilan son Baudot LTRS/FIGS modunu guncelle
            code5 = current_punch_data & 0x1F;
            if (code5 == 27) {
                g_tape_head_figs = 1;
            } else if (code5 == 31) {
                g_tape_head_figs = 0;
            }

            current_punch_data |= (1 << 5);
            eeprom_write_custom(eeprom_tail, current_punch_data);

            eeprom_tail++;
            if (eeprom_tail > EEPROM_DATA_END) eeprom_tail = EEPROM_DATA_START;

            stat_bytes++;
            oled_push_tape_byte(current_punch_data);

            if (cli_punch_active) {
                unsigned int8 dec_ch = decode_ita2_stream(code5, &cli_punch_figs);
                cli_punch_done++;
                if (g_cfg.verbose_cli) {
                    uart_puts("[PUNCH ");
                    uart_put_u16(cli_punch_done);
                    uart_send('/');
                    uart_put_u16(cli_punch_total);
                    uart_puts("] CHAR='");
                    uart_send(dec_ch);
                    uart_puts("' HEX=0x");
                    uart_put_hex8(current_punch_data);
                    uart_puts(" BIN=");
                    uart_put_bin8(current_punch_data);
                    uart_crlf();
                }
            } else {
                processed_block_bytes++;
                if (processed_block_bytes >= TAPE_BLOCK_SIZE) {
                    uart_send('A');
                    stat_blocks++;
                    processed_block_bytes = 0;
                }
            }

            // Tamamlanan satiri, kalici B sayacini, FIGS modunu ve yeni tail'i EEPROM'a muhurle
            g_ckpt.row_stage = ROW_STAGE_NONE;
            g_ckpt.rem_mask  = 0;
            g_ckpt.step_rem  = 0;
            sync_ckpt_struct();
            eeprom_write_custom(EEPROM_ADDR_TAIL_L, (unsigned int8)(eeprom_tail & 0xFF));
            eeprom_write_custom(EEPROM_ADDR_TAIL_H, (unsigned int8)((eeprom_tail >> 8) & 0xFF));
            save_counters_and_figs();
            save_row_progress_eeprom();
            save_job_meta_eeprom();

            punch_substate = 0;
        }
    }
}

// ============================================================================
// IR FOTOTRANSISTOR OKUMA (STATE_READING)
// ============================================================================
void process_read(void) {
    unsigned int8  idx_now   = read_ir_index();
    unsigned int16 max_steps = calc_end_of_tape_steps();

    if (read_substate == 0) {
        stepper_keep_moving(+1);

        if (idx_now == 1 && last_index_ir == 0) {
            read_settle_tick = sys_millis();
            last_hole_odom   = stepper_get_odometer();
            read_substate    = 1;
        } else if ((unsigned int16)(stepper_get_odometer() - last_hole_odom) >= max_steps) {
            int1 was_cli = !read_binary_out;
            unsigned int16 done = read_done_rows;
            stop_all_operations(0);
            if (was_cli) {
                uart_puts("+OK,OKUMA_SERIT_SONU,OKUNAN=");
                uart_put_u16(done);
                uart_crlf();
            }
            return;
        }
    } else {
        stepper_keep_moving(+1);
        if ((sys_millis() - read_settle_tick) >= READ_SETTLE_MS) {
            unsigned int8 sample = read_ir_data();
            int1 par_ok = check_even_parity(sample);
            if (!par_ok) {
                stat_errors++;
            }
            stat_bytes++;
            read_done_rows++;
            ram_ckpt_sync();
            oled_push_tape_byte(sample);
            last_hole_odom = stepper_get_odometer();
            read_substate  = 0;

            if (read_binary_out) {
                uart_send(sample);
            } else {
                unsigned int8 dec_ch = decode_ita2_stream(sample & 0x1F, &read_figs_mode);
                uart_puts("[READ #");
                uart_put_u16(read_done_rows);
                uart_puts("] CHAR='");
                uart_send(dec_ch);
                uart_puts("' HEX=0x");
                uart_put_hex8(sample);
                uart_puts(" BIN=");
                uart_put_bin8(sample);
                uart_puts(par_ok ? " PAR=OK AN6=" : " PAR=ERR AN6=");
                uart_put_u16(get_ir_index_adc());
                uart_crlf();

                if (read_target_rows > 0 && read_done_rows >= read_target_rows) {
                    stop_all_operations(0);
                    uart_puts("+OK,OKUMA_TAMAMLANDI,ADET=");
                    uart_put_u16(read_done_rows);
                    uart_crlf();
                    return;
                }
            }
        }
    }

    last_index_ir = idx_now;
}

// ============================================================================
// BANDI TERS SARMA (STATE_REWINDING)
// ============================================================================
void process_rewind(void) {
    unsigned int8  idx_now   = read_ir_index();
    unsigned int16 max_steps = calc_end_of_tape_steps();

    stepper_keep_moving(-1);

    if (idx_now == 1 && last_index_ir == 0) {
        if (stat_bytes > 0) stat_bytes--;
        rewind_done_holes++;
        ram_ckpt_sync();
        oled_mark_dirty(OLED_DIRTY_STATUS);
        last_hole_odom = stepper_get_odometer();

        if (rewind_target_holes > 0 && rewind_done_holes >= rewind_target_holes) {
            int1 rep = rewind_cli_report;
            unsigned int16 cnt = rewind_done_holes;
            stop_all_operations(0);
            if (rep) {
                uart_puts("+OK,REWIND_TAMAMLANDI,SATIR=");
                uart_put_u16(cnt);
                uart_crlf();
            }
            return;
        }
    } else if ((unsigned int16)(stepper_get_odometer() - last_hole_odom) >= max_steps) {
        int1 rep = rewind_cli_report;
        unsigned int16 cnt = rewind_done_holes;
        stop_all_operations(0);
        if (rep) {
            uart_puts("+OK,REWIND_SERIT_BASI,SATIR=");
            uart_put_u16(cnt);
            uart_crlf();
        }
        return;
    }

    last_index_ir = idx_now;
}

// ============================================================================
// MANUEL SERBEST ADIMLAMA / PITCH TESTI (STATE_MOVING)
// ============================================================================
void process_moving(void) {
    if (stepper_get_remaining() == 0) {
        int1 rep = move_cli_report;
        stepper_off();
        move_cli_report = 0;
        current_state   = STATE_IDLE;
        oled_mark_dirty(OLED_DIRTY_STATUS);
        if (rep) {
            uart_puts("+OK,HAREKET_TAMAMLANDI\r\n");
        }
    }
}

// ============================================================================
// TEKIL VEYA 9-KANAL SIRALI SOLENOID TESTI (STATE_SOLTEST)
// ============================================================================
void process_soltest(void) {
    if (soltest_substate == 0) {
        TMR2IE = 0;
        if (soltest_ch < 8) {
            LATD      = (unsigned int8)(1 << soltest_ch);
            INDEX_SOL = 0;
        } else {
            LATD      = 0x00;
            INDEX_SOL = 1;
        }
        g_sol_fire_ms = g_cfg.pulse_ms;
        TMR2IE = 1;

        uart_puts("  [SOL] Kanal ");
        uart_put_u16((unsigned int16)(soltest_ch + 1));
        uart_puts(soltest_ch < 8 ? "/9 (RD" : "/9 (RE0 Sprocket) -> ");
        if (soltest_ch < 8) {
            uart_send('0' + soltest_ch);
            uart_puts(") -> ");
        }
        uart_put_u16(g_cfg.pulse_ms);
        uart_puts(" ms\r\n");

        soltest_substate = 1;
    } else if (soltest_substate == 1) {
        if (g_sol_fire_ms == 0) {
            if (soltest_single_only) {
                solenoids_off();
                current_state = STATE_IDLE;
                oled_mark_dirty(OLED_DIRTY_STATUS);
                uart_puts("+OK,TEKIL_SOLENOID_TAMAM\r\n");
                return;
            }
            soltest_tick     = sys_millis();
            soltest_substate = 2;
        }
    } else {
        if ((sys_millis() - soltest_tick) >= SOLTEST_PAUSE_MS) {
            soltest_ch++;
            if (soltest_ch >= 9) {
                solenoids_off();
                current_state = STATE_IDLE;
                oled_mark_dirty(OLED_DIRTY_STATUS);
                uart_puts("+OK,SOLTEST_9_KANAL_TAMAMLANDI\r\n");
            } else {
                soltest_substate = 0;
            }
        }
    }
}
