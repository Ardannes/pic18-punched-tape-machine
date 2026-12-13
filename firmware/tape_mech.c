#include "registers.h"
#include "config.h"
#include "uart.h"
#include "eeprom_hlvd.h"
#include "oled_ssd1309.h"
#include "tape_mech.h"

// ==========================================
// STEP MOTOR VE ZIMBA / OKUMA DEĞİŞKENLERİ
// ==========================================
static const unsigned int8 stepper_phases[4]  = {0x01, 0x02, 0x04, 0x20};
static const unsigned int8 motor_ramp[4]      = {25, 12, 12, 25};
static const unsigned int8 continuous_ramp[4] = {25, 18, 14, 12};

static unsigned int8  motor_step = 0;

// Zımbalama alt durum makinesi
static unsigned int32 punch_last_tick        = 0;
static unsigned int8  punch_substate         = 0;
static unsigned int8  current_punch_data     = 0;
static unsigned int8  processed_block_bytes  = 0;
static unsigned int8  current_motor_step_idx = 0;

// Okuma ve ters sarma hareket durumu
static unsigned int32 motion_last_tick = 0;
static unsigned int8  motion_ramp_idx  = 0;
static unsigned int8  last_index_ir    = 0;
static unsigned int16 no_index_steps   = 0;

// ==========================================
// AKTÜATÖR KONTROL FONKSİYONLARI
// ==========================================
void stepper_off(void) {
    LATC &= STEPPER_KEEP_MASK;
}

void solenoids_off(void) {
    LATD      = 0x00;
    INDEX_SOL = 0;
}

void step_motor_forward(void) {
    motor_step = (motor_step + 1) & 0x03;
    LATC = (LATC & STEPPER_KEEP_MASK) | stepper_phases[motor_step];
}

void step_motor_backward(void) {
    motor_step = (motor_step - 1) & 0x03;
    LATC = (LATC & STEPPER_KEEP_MASK) | stepper_phases[motor_step];
}

void stop_all_operations(void) {
    solenoids_off();
    stepper_off();
    punch_substate  = 0;
    motion_ramp_idx = 0;
    no_index_steps  = 0;
    current_state   = STATE_IDLE;
    save_pointers();
    oled_mark_dirty(OLED_DIRTY_LEFT);
}

// ==========================================
// PC UART KOMUT İŞLEYİCİSİ VE TAMPON AKTARIMI
// ==========================================
void process_commands(void) {
    unsigned int8 cmd;
    if (pending_cmd == 0) return;

    cmd = pending_cmd;
    pending_cmd = 0;

    if (cmd == CMD_STOP) {
        stop_all_operations();
        uart_send('S');
    } else if (cmd == CMD_READ) {
        solenoids_off();
        punch_substate   = 0;
        motion_ramp_idx  = 0;
        no_index_steps   = 0;
        last_index_ir    = read_ir_index();
        motion_last_tick = system_tick;
        current_state    = STATE_READING;
        oled_mark_dirty(OLED_DIRTY_LEFT);
    } else if (cmd == CMD_REWIND) {
        solenoids_off();
        punch_substate   = 0;
        motion_ramp_idx  = 0;
        no_index_steps   = 0;
        last_index_ir    = read_ir_index();
        motion_last_tick = system_tick;
        current_state    = STATE_REWINDING;
        oled_mark_dirty(OLED_DIRTY_LEFT);
    } else if (cmd == CMD_PUNCH) {
        solenoids_off();
        stepper_off();
        punch_substate = 0;
        current_state  = STATE_IDLE;
        oled_mark_dirty(OLED_DIRTY_LEFT);
        uart_send('P');
    } else if (cmd == CMD_CLEAR) {
        oled_clear_log();
    }
}

void process_ram_to_eeprom(void) {
    if (uart_has_data()) {
        unsigned int8 data = uart_pop_byte();
        data &= ~(1 << 5); // Processed = 0
        eeprom_write_custom(eeprom_head, data);
        eeprom_head++;
        if (eeprom_head > EEPROM_DATA_END) eeprom_head = EEPROM_DATA_START;
        uart_check_xon();
    }
}

// ==========================================
// ZIMBALAMA DURUM MAKİNESİ (STATE_PUNCHING)
// ==========================================
void process_punch(void) {
    if (punch_substate == 0) {
        if (eeprom_head != eeprom_tail) {
            current_punch_data = eeprom_read_custom(eeprom_tail);

            // 1. ADIM: Parite Kontrolü & Sınırlı Blok Geri Sarma (Rollback)
            if (!check_even_parity(current_punch_data)) {
                unsigned int16 scan_ptr = eeprom_tail;
                unsigned int8  limit    = TAPE_BLOCK_SIZE;

                stat_errors++;
                uart_send('E'); // NACK

                while (limit > 0) {
                    if (eeprom_read_custom(scan_ptr) & (1 << 6)) {
                        eeprom_tail = scan_ptr;
                        break;
                    }
                    if (scan_ptr == EEPROM_DATA_START) scan_ptr = EEPROM_DATA_END;
                    else scan_ptr--;
                    limit--;
                }
                eeprom_head = eeprom_tail;
                uart_clear_rx();
                processed_block_bytes = 0;
                stepper_off();
                current_state = STATE_IDLE;
                oled_mark_dirty(OLED_DIRTY_LEFT);
                return;
            }

            // 2. ADIM: 8 Veri Solenoidi (PORTD) + 9. İndeks Solenoidi (RE0)
            LATD      = current_punch_data | (1 << 5);
            INDEX_SOL = 1;
            punch_last_tick = system_tick;
            punch_substate  = 1;
        } else {
            stepper_off();
            current_state = STATE_IDLE;
            oled_mark_dirty(OLED_DIRTY_LEFT);
        }
    } else if (punch_substate == 1) {
        // Zımba vuruş süresi (40 ms)
        if ((system_tick - punch_last_tick) >= PUNCH_PULSE_MS) {
            solenoids_off();
            punch_last_tick = system_tick;
            punch_substate  = 2;
        }
    } else if (punch_substate == 2) {
        // 3. ADIM: Flyback & Mekanik Yerleşme Süresi (20 ms)
        if ((system_tick - punch_last_tick) >= SOLENOID_SETTLE_MS) {
            punch_last_tick        = system_tick;
            current_motor_step_idx = 0;
            punch_substate         = 3;
        }
    } else if (punch_substate >= 3 && punch_substate <= 6) {
        // 4. ADIM: Trapezoidal İvmeli Step Motor Rampası (4 adım)
        if ((system_tick - punch_last_tick) >= motor_ramp[current_motor_step_idx]) {
            punch_last_tick = system_tick;
            step_motor_forward();
            current_motor_step_idx++;
            punch_substate++;

            if (punch_substate > 6) {
                current_punch_data |= (1 << 5); // Processed = 1
                eeprom_write_custom(eeprom_tail, current_punch_data);

                eeprom_tail++;
                if (eeprom_tail > EEPROM_DATA_END) eeprom_tail = EEPROM_DATA_START;

                stat_bytes++;
                oled_push_tape_byte(current_punch_data);

                processed_block_bytes++;
                if (processed_block_bytes >= TAPE_BLOCK_SIZE) {
                    uart_send('A'); // ACK
                    stat_blocks++;
                    processed_block_bytes = 0;
                }

                punch_substate = 0;
            }
        }
    }
}

// ==========================================
// IR FOTOTRANSİSTÖR OKUMA (STATE_READING)
// ==========================================
void process_read(void) {
    unsigned int8 step_delay = continuous_ramp[motion_ramp_idx];

    if ((system_tick - motion_last_tick) >= step_delay) {
        unsigned int8 idx_now;

        motion_last_tick = system_tick;
        step_motor_forward();
        if (motion_ramp_idx < 3) motion_ramp_idx++;

        // 9. İndeks IR (RE2) yükselen kenarında 8-bit PORTB'yi örnekle
        idx_now = read_ir_index();
        if (idx_now == 1 && last_index_ir == 0) {
            unsigned int8 sample = read_ir_data();
            if (!check_even_parity(sample)) {
                stat_errors++;
            }
            uart_send(sample);
            stat_bytes++;
            oled_push_tape_byte(sample);
            no_index_steps = 0;
        } else {
            no_index_steps++;
            if (no_index_steps >= END_OF_TAPE_STEPS) {
                stop_all_operations();
            }
        }
        last_index_ir = idx_now;
    }
}

// ==========================================
// BANDI TERS SARMA (STATE_REWINDING)
// ==========================================
void process_rewind(void) {
    unsigned int8 step_delay = continuous_ramp[motion_ramp_idx];

    if ((system_tick - motion_last_tick) >= step_delay) {
        unsigned int8 idx_now;

        motion_last_tick = system_tick;
        step_motor_backward();
        if (motion_ramp_idx < 3) motion_ramp_idx++;

        idx_now = read_ir_index();
        if (idx_now == 1 && last_index_ir == 0) {
            if (stat_bytes > 0) stat_bytes--;
            oled_mark_dirty(OLED_DIRTY_LEFT);
            no_index_steps = 0;
        } else {
            no_index_steps++;
            if (no_index_steps >= END_OF_TAPE_STEPS) {
                stop_all_operations();
            }
        }
        last_index_ir = idx_now;
    }
}
