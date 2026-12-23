#include "registers.h"
#include "config.h"
#include "uart.h"
#include "eeprom_hlvd.h"
#include "font5x7.h"
#include "oled_ssd1306.h"
#include "tape_mech.h"

#define READ_SETTLE_MS      6
#define SOLTEST_PAUSE_MS    180

// ============================================================================
// ZIMBALAMA, ALT-ADIM CHECKPOINT, OKUMA, TERS SARMA VE TEST DEGISKENLERI
// ============================================================================
static unsigned int32 punch_last_tick       = 0;
static unsigned int8  punch_substate        = 0;
static unsigned int8  current_punch_data    = 0;
static unsigned int16 punch_rem_mask        = 0x0000;
static unsigned int8  active_sol_bit        = 0;
static unsigned int8  active_step_slot      = 0;
static unsigned int8  last_saved_rem4       = 0;
static unsigned int8  processed_block_bytes = 0;

static int1           raw_punch_active      = 0;
static int1           flush_ack_pending     = 0;
static int1           cli_punch_active      = 0;
static int1           ram_to_ee_dirty       = 0;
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

static void save_job_meta_to_eeprom(void) {
    unsigned int8 meta = 0;
    if (cli_punch_active) meta |= 0x01;
    if (cli_punch_figs)   meta |= 0x02;
    meta |= ((processed_block_bytes & 0x1F) << 2);

    eeprom_write_custom(EEPROM_ADDR_JOB_META,  meta);
    eeprom_write_custom(EEPROM_ADDR_CLI_DONE,  (unsigned int8)(cli_punch_done & 0xFF));
    eeprom_write_custom(EEPROM_ADDR_CLI_TOTAL, (unsigned int8)(cli_punch_total & 0xFF));
}

static void start_tracked_pitch_advance(void) {
    unsigned int8 cur_ph   = stepper_get_phase();
    unsigned int8 pitch_m8 = (unsigned int8)(g_cfg.steps_per_pitch & 0x07);
    unsigned int8 end_ph;
    unsigned int8 init_rem4;

    if (!g_cfg.dir_invert) {
        end_ph = (cur_ph + pitch_m8) & 0x07;
    } else {
        end_ph = (cur_ph - pitch_m8) & 0x07;
    }

    active_step_slot = (unsigned int8)(stat_bytes & 0x07);
    init_rem4        = (unsigned int8)((g_cfg.steps_per_pitch + 2) >> 2);
    last_saved_rem4  = init_rem4;

    // Step hareketi baslamadan once atomik checkpoint yaz:
    // Reset atilirsa bu satirin solenoidleri BIR DAHA VURMAZ, yalniz kalan step tamamlanir!
    eeprom_write_custom(EEPROM_ADDR_STEP_RING + active_step_slot, init_rem4);
    eeprom_write_custom(EEPROM_ADDR_STEP_META, (active_step_slot << 4) | end_ph);
    eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_STEPPING);

    stepper_start_steps(g_cfg.steps_per_pitch, +1);
}

// ============================================================================
// RESET / GUC KESINTISI SONRASI TAM KALDIGI ALT-ADIMDAN DEVAM ETME KURTARICISI
// ============================================================================
void tape_restore_and_report_resume(void) {
    unsigned int8 meta;
    unsigned int8 stage;

    if (current_state != STATE_PUNCHING || eeprom_head == eeprom_tail) {
        return;
    }

    meta                  = eeprom_read_custom(EEPROM_ADDR_JOB_META);
    cli_punch_active      = (meta & 0x01) ? 1 : 0;
    cli_punch_figs        = (meta & 0x02) ? 1 : 0;
    processed_block_bytes = (meta >> 2) & 0x1F;
    cli_punch_done        = eeprom_read_custom(EEPROM_ADDR_CLI_DONE);
    cli_punch_total       = eeprom_read_custom(EEPROM_ADDR_CLI_TOTAL);

    stage              = eeprom_read_custom(EEPROM_ADDR_ROW_STAGE);
    current_punch_data = eeprom_read_custom(eeprom_tail);

    if (stage == ROW_STAGE_STEPPING) {
        // Bu satirin tum delikleri kesintiden once ZATEN delinmisti!
        // Solenoidleri hic vurmadan yalnizca kalan yarim-adimi ve motor bobin fazini tamamla!
        unsigned int8  smeta     = eeprom_read_custom(EEPROM_ADDR_STEP_META);
        unsigned int8  end_ph    = smeta & 0x07;
        unsigned int8  rem4;
        unsigned int16 rem_steps;
        unsigned int8  rem_m8;
        unsigned int8  start_ph;

        active_step_slot = (smeta >> 4) & 0x07;
        rem4             = eeprom_read_custom(EEPROM_ADDR_STEP_RING + active_step_slot);
        rem_steps        = ((unsigned int16)rem4) << 2;
        if (rem_steps > g_cfg.steps_per_pitch) {
            rem_steps = g_cfg.steps_per_pitch;
        }
        rem_m8 = (unsigned int8)(rem_steps & 0x07);
        if (!g_cfg.dir_invert) {
            start_ph = (end_ph - rem_m8) & 0x07;
        } else {
            start_ph = (end_ph + rem_m8) & 0x07;
        }

        last_saved_rem4 = rem4;
        punch_rem_mask  = 0;
        punch_substate  = 4;
        if (rem_steps > 0) {
            stepper_resume_steps(rem_steps, +1, start_ph);
        }

        uart_puts("[RESUME] Yarim kalan satir adimi tamamlaniyor (Kalan Adim=");
        uart_put_u16(rem_steps);
        uart_send('/');
        uart_put_u16(g_cfg.steps_per_pitch);
        uart_puts(")\r\n");
    } else if (stage == ROW_STAGE_SOLENOIDS) {
        // Satirin yalnizca bir kismi delinmisti; vurulmus delikleri atla, kalan bitlerden devam et!
        unsigned int8 ml = eeprom_read_custom(EEPROM_ADDR_REM_MASK_L);
        unsigned int8 mh = eeprom_read_custom(EEPROM_ADDR_REM_MASK_H) & 0x01;
        punch_rem_mask   = (((unsigned int16)mh) << 8) | ml;

        uart_puts("[RESUME] Yarim kalan satir delikleri tamamlaniyor (Maske=0x0");
        uart_send(mh ? '1' : '0');
        uart_put_hex8(ml);
        uart_puts(")\r\n");

        if (punch_rem_mask == 0) {
            start_tracked_pitch_advance();
            punch_substate = 4;
        } else {
            punch_substate = 1;
        }
    } else {
        punch_substate = 0;
        uart_puts("[RESUME] Kuyruktaki is kaldigi satirdan devam ediyor (Bekleyen=");
        uart_put_u16(eeprom_queue_count());
        uart_puts(")\r\n");
    }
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
    ram_to_ee_dirty   = 0;
    read_substate     = 0;
    move_cli_report   = 0;
    soltest_substate  = 0;
    g_binary_mode     = 0;
    if (clear_queue) {
        eeprom_tail           = eeprom_head;
        processed_block_bytes = 0;
        cli_punch_active      = 0;
        eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
        save_job_meta_to_eeprom();
    }
    current_state = STATE_IDLE;
    save_pointers();
    oled_mark_dirty(OLED_DIRTY_STATUS);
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
    return 1;
}

void tape_start_cli_punch_job(unsigned int16 total_frames) {
    solenoids_off();
    stepper_off();
    punch_substate        = 0;
    punch_rem_mask        = 0;
    raw_punch_active      = 0;
    flush_ack_pending     = 0;
    cli_punch_active      = 1;
    cli_punch_total       = total_frames;
    cli_punch_done        = 0;
    cli_punch_figs        = 0;
    processed_block_bytes = 0;
    current_state         = STATE_PUNCHING;
    eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
    save_job_meta_to_eeprom();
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
    if (steps > 0) stepper_start_steps((unsigned int16)steps, +1);
    else           stepper_start_steps((unsigned int16)(-steps), -1);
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
// BINARY AKIS TEK-HARF KOMUTLARI (pc_to_tape.py %100 Geriye Uyumlu + 'f' Flush)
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
        current_state         = STATE_IDLE;
        eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
        save_job_meta_to_eeprom();
        oled_mark_dirty(OLED_DIRTY_STATUS);
        uart_send('P');
    } else if (cmd == CMD_FLUSH) {
        if (eeprom_head != eeprom_tail || current_state == STATE_PUNCHING) {
            flush_ack_pending = 1;
        } else {
            if (processed_block_bytes > 0) {
                stat_blocks++;
                processed_block_bytes = 0;
                save_job_meta_to_eeprom();
                eeprom_save_stats();
            }
            g_binary_mode = 0;
            uart_send('A');
        }
    } else if (cmd == CMD_CLEAR) {
        oled_clear_log();
    }
}

void process_hw_button(int1 btn_pressed) {
    if (!btn_pressed) return;

    if (current_state != STATE_IDLE) {
        stop_all_operations(0);
        if (!g_binary_mode) {
            uart_puts("[BTN] Durduruldu -> IDLE\r\n");
        }
    } else {
        solenoids_off();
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
            ram_to_ee_dirty = 1;
        }
    } else if (ram_to_ee_dirty && !uart_has_data()) {
        // Binary blok paketi EEPROM'a tamamen aktarildiginda HEAD isaretcisini kaydet
        ram_to_ee_dirty = 0;
        eeprom_save_head();
        eeprom_write_custom(EEPROM_ADDR_STATE, STATE_PUNCHING);
    }
}

// ============================================================================
// ZIMBALAMA DURUM MAKINESI (KESINTISIZ ALT-ADIM CHECKPOINT KORUMALI!)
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
                uart_clear_rx();
                solenoids_off();
                stepper_off();
                eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
                save_job_meta_to_eeprom();
                current_state = STATE_IDLE;
                save_pointers();
                oled_mark_dirty(OLED_DIRTY_STATUS);
                return;
            }

            punch_byte     = current_punch_data | (1 << 5);
            punch_rem_mask = ((unsigned int16)punch_byte) | 0x0100;

            // Yeni satirin delik maskesini EEPROM'a kaydet (Reset guvencesi)
            eeprom_write_custom(EEPROM_ADDR_REM_MASK_L, punch_byte);
            eeprom_write_custom(EEPROM_ADDR_REM_MASK_H, 0x01);
            eeprom_write_custom(EEPROM_ADDR_ROW_STAGE,  ROW_STAGE_SOLENOIDS);

            stepper_off();
            punch_substate = 1;
        } else {
            solenoids_off();
            stepper_off();
            eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
            if (flush_ack_pending) {
                flush_ack_pending = 0;
                if (processed_block_bytes > 0) {
                    stat_blocks++;
                    processed_block_bytes = 0;
                }
                g_binary_mode = 0;
                save_job_meta_to_eeprom();
                uart_send('A');
            } else if (cli_punch_active) {
                cli_punch_active = 0;
                stat_blocks++;
                save_job_meta_to_eeprom();
                uart_puts("+OK,PUNCH_TAMAMLANDI,SATIR=");
                uart_put_u16(cli_punch_done);
                uart_puts(",TOPLAM=");
                uart_put_u16(stat_bytes);
                uart_crlf();
            }
            current_state = STATE_IDLE;
            save_pointers();
            oled_mark_dirty(OLED_DIRTY_STATUS);
        }
    } else if (punch_substate == 1) {
        // Maskeyi HENUZ silmeden siradaki tek biti bul ve atesle!
        // (Boylece 45 ms darbe tamamlanmadan reset gelirse o delik atlanmaz!)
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
            if (raw_punch_active) {
                stepper_start_steps(g_cfg.steps_per_pitch, +1);
            } else {
                start_tracked_pitch_advance();
            }
            punch_substate = 4;
        }
    } else if (punch_substate == 2) {
        if (g_sol_fire_ms == 0) {
            // 45 ms vurus TAMAMLANDI -> simdi biti maskeden dus ve 25 ms bekleme icinde EEPROM'a kaydet!
            punch_rem_mask &= ~((unsigned int16)1 << active_sol_bit);
            if (!raw_punch_active) {
                eeprom_write_custom(EEPROM_ADDR_REM_MASK_L, (unsigned int8)(punch_rem_mask & 0xFF));
                eeprom_write_custom(EEPROM_ADDR_REM_MASK_H, (unsigned int8)((punch_rem_mask >> 8) & 0x01));
            }
            punch_last_tick = sys_millis();
            punch_substate  = 3;
        }
    } else if (punch_substate == 3) {
        if ((sys_millis() - punch_last_tick) >= g_cfg.settle_ms) {
            if (punch_rem_mask != 0) {
                punch_substate = 1;
            } else {
                if (raw_punch_active) {
                    stepper_start_steps(g_cfg.steps_per_pitch, +1);
                } else {
                    start_tracked_pitch_advance();
                }
                punch_substate = 4;
            }
        }
    } else if (punch_substate == 4) {
        unsigned int16 rem = stepper_get_remaining();

        if (rem > 0) {
            // Step motor ilerlerken her 12 yarim-adimda (~0.09 mm) tek baytlik atomik checkpoint guncelle!
            // (GIE acik kaldigi icin Timer2 ISR step darbesinde sifir titreme olur!)
            if (!raw_punch_active) {
                unsigned int8 cur_rem4 = (unsigned int8)((rem + 2) >> 2);
                if ((cur_rem4 > 0) && (last_saved_rem4 > cur_rem4) && ((last_saved_rem4 - cur_rem4) >= 3)) {
                    last_saved_rem4 = cur_rem4;
                    eeprom_write_custom(EEPROM_ADDR_STEP_RING + active_step_slot, cur_rem4);
                }
            }
        } else {
            stepper_off();

            if (raw_punch_active) {
                unsigned int8 disp = (current_punch_data >= 32 && current_punch_data <= 95)
                                     ? current_punch_data : '*';
                raw_punch_active = 0;
                stat_bytes++;
                oled_push_raw_byte(current_punch_data, disp);
                eeprom_save_stats();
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

            // Satir %100 tamamlandi: Processed=1 isaretle, kuyruk kuyrugunu ve kalici B: sayacini hemen kaydet!
            current_punch_data |= (1 << 5);
            eeprom_write_custom(eeprom_tail, current_punch_data);

            eeprom_tail++;
            if (eeprom_tail > EEPROM_DATA_END) eeprom_tail = EEPROM_DATA_START;

            stat_bytes++;
            oled_push_tape_byte(current_punch_data);

            if (cli_punch_active) {
                unsigned int8 dec_ch = decode_ita2_stream(current_punch_data & 0x1F, &cli_punch_figs);
                cli_punch_done++;
                eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
                eeprom_write_custom(EEPROM_ADDR_TAIL_L, (unsigned int8)(eeprom_tail & 0xFF));
                eeprom_write_custom(EEPROM_ADDR_TAIL_H, (unsigned int8)((eeprom_tail >> 8) & 0xFF));
                save_job_meta_to_eeprom();
                eeprom_save_stats();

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
                    stat_blocks++;
                    processed_block_bytes = 0;
                    eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
                    save_job_meta_to_eeprom();
                    save_pointers();
                    uart_send('A');
                } else {
                    eeprom_write_custom(EEPROM_ADDR_ROW_STAGE, ROW_STAGE_NONE);
                    eeprom_write_custom(EEPROM_ADDR_TAIL_L, (unsigned int8)(eeprom_tail & 0xFF));
                    eeprom_write_custom(EEPROM_ADDR_TAIL_H, (unsigned int8)((eeprom_tail >> 8) & 0xFF));
                    save_job_meta_to_eeprom();
                    eeprom_save_stats();
                }
            }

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
