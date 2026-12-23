#ifndef TAPE_MECH_H
#define TAPE_MECH_H

// ============================================================================
// MEKANIK ALT SISTEMLER, KESINTI KURTARMALI ZIMBALAMA VE OKUMA/SARMA FSM
// ============================================================================
void stepper_off(void);
void solenoids_off(void);
void stop_all_operations(int1 clear_queue);
int1 tape_pause_job(void);
int1 tape_resume_job(void);
SystemState tape_get_paused_prev_state(void);

void tape_restore_recovered_job(int1 announce_uart);
int1 tape_enqueue_eeprom_byte(unsigned int8 frame_byte);
void tape_start_cli_punch_job(unsigned int16 total_frames);
void tape_start_raw_punch(unsigned int8 raw_8bit);
void tape_fire_single_solenoid(unsigned int8 ch_1_to_9);
void tape_start_solenoid_test(void);
void tape_start_manual_steps(signed int32 steps);
void tape_start_read(unsigned int16 target_rows, int1 binary_raw_out);
void tape_start_rewind(unsigned int16 target_holes, int1 cli_report);

void process_binary_commands(void);
void process_hw_button(int1 btn_pressed);
void process_ram_to_eeprom(void);
void process_punch(void);
void process_read(void);
void process_rewind(void);
void process_moving(void);
void process_soltest(void);

#endif // TAPE_MECH_H
