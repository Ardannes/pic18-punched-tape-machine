#ifndef EEPROM_HLVD_H
#define EEPROM_HLVD_H

// ============================================================================
// EEPROM DAIRESEL KUYRUK, KALICI SAYACLAR, ALT-ADIM KURTARMA VE HLVD KORUMASI
// ============================================================================
extern unsigned int16 eeprom_head;
extern unsigned int16 eeprom_tail;
extern unsigned int16 g_ee_write_cnt;
extern unsigned int8  g_oled_hist_cnt;

unsigned int8 eeprom_read_custom(unsigned int16 address);
void eeprom_write_custom(unsigned int16 address, unsigned int8 data);

void config_set_defaults(void);
void config_save_eeprom(void);
int1 config_load_eeprom(void);

unsigned int16 eeprom_queue_count(void);
void eeprom_save_head(void);
void eeprom_save_stats(void);
void eeprom_reset_stats(void);
void save_pointers(void);
void load_state_and_sync(void);

void hlvd_init(void);
void process_hlvd_event(void);

#endif // EEPROM_HLVD_H
