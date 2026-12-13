#ifndef TAPE_MECH_H
#define TAPE_MECH_H

// ==========================================
// MEKANİK ALT SİSTEMLER VE DURUM MAKİNELERİ
// Step Motor (RC0,1,2,5), 9 Solenoid (PORTD + RE0), IR Okuma (PORTB + RE2)
// ==========================================
void stepper_off(void);
void solenoids_off(void);
void step_motor_forward(void);
void step_motor_backward(void);
void stop_all_operations(void);

void process_commands(void);
void process_ram_to_eeprom(void);
void process_punch(void);
void process_read(void);
void process_rewind(void);

#endif // TAPE_MECH_H
