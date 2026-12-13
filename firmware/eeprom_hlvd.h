#ifndef EEPROM_HLVD_H
#define EEPROM_HLVD_H

// ==========================================
// EEPROM DAİRESEL TAMPON VE HLVD GÜÇ KORUMASI
// ==========================================
extern unsigned int16 eeprom_head;
extern unsigned int16 eeprom_tail;

unsigned int8 eeprom_read_custom(unsigned int16 address);
void eeprom_write_custom(unsigned int16 address, unsigned int8 data);
void save_pointers(void);
void load_state_and_sync(void);
void hlvd_init(void);

#endif // EEPROM_HLVD_H
