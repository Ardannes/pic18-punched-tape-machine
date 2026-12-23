#ifndef EEPROM_HLVD_H
#define EEPROM_HLVD_H

// ============================================================================
// CIFT KATMANLI (BANK-14 NO-INIT SRAM + EEPROM + HLVD) KESINTI KURTARMA MODULU
// - Harici MCLR Reset'te 1 yarim-adim (3 ms) hassasiyetle sifir kayipli devam
// - Tam guc kesintisinde (0V) bobin/adim asamasindan fazladan delmeden devam
// - Kalici B (stat_bytes), K (stat_blocks), E (stat_errors) ve Baudot FIGS modu
// ============================================================================
typedef struct {
    unsigned int8  row_stage;       // 0=Baslamadi, 1=Bobin, 2=Step
    unsigned int16 rem_mask;        // Kalan 9-bit solenoid maskesi
    unsigned int16 step_rem;        // Mevcut satirda kalan yarim-adim
    unsigned int8  step_phase;      // 0..7 step motor fazi
    unsigned int8  job_flags;       // Bit0:cli_active, Bit1:binary_mode, Bit2:flush_pend
    unsigned int16 cli_done;        // Tamamlanan satir
    unsigned int16 cli_total;       // Toplam satir
    unsigned int8  proc_blk_bytes;  // 32B blok ici sayac
} PunchCheckpoint;

extern unsigned int16  eeprom_head;
extern unsigned int16  eeprom_tail;
extern unsigned int16  g_ee_write_cnt;
extern PunchCheckpoint g_ckpt;

unsigned int8 eeprom_read_custom(unsigned int16 address);
void eeprom_write_custom(unsigned int16 address, unsigned int8 data);

void config_set_defaults(void);
void config_save_eeprom(void);
int1 config_load_eeprom(void);

unsigned int16 eeprom_queue_count(void);
void eeprom_clear_queue(void);

void ram_ckpt_sync(void);
void ram_ckpt_invalidate(void);

void save_counters_and_figs(void);
void save_row_progress_eeprom(void);
void save_job_meta_eeprom(void);
void save_pointers(void);
int1 load_state_and_sync(void);

void hlvd_init(void);
void process_hlvd_event(void);

#endif // EEPROM_HLVD_H
