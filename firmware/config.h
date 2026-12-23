#ifndef CONFIG_H
#define CONFIG_H

// ============================================================================
// BASILI PCB FABRIKA VARSAYILAN DONANIM SABITLERI (EEPROM Ile Canli Degistirilebilir)
// ============================================================================
#define DEF_IR_ACTIVE_HIGH      0       // 0 = PCB 10k pull-up (LOW=Delik), 1 = HIGH=Delik
#define DEF_OLED_FLIP_180       0       // 0 = Standart yatay (A1/C8), 1 = 180 derece ters
#define DEF_STEP_DIR_INVERT     0       // 0 = Normal step yonu, 1 = Ters yon
#define DEF_VERBOSE_CLI         1       // 1 = CLI islerinde satir bazli canli UART raporu
#define DEF_SLEEP_SEC           30      // 30 sn hareketsizlikte SLEEP (0 = Uyku kapali)

#define SSD1306_I2C_ADDR        0x78    // 7-bit 0x3C -> 8-bit Yazma = 0x78
#define ENABLE_HW_BUTTONS       1       // RA2 (Pin 4) fiziksel buton aktif

// Solenoid Tekil (Birer Birer) Vurus Varsayilanlari ve Guvenlik Sinirlari
#define DEF_PULSE_MS            45      // Tek bobin darbe suresi (ms)
#define MIN_PULSE_MS            10
#define MAX_PULSE_MS            200

#define DEF_SETTLE_MS           25      // Tekil bobinler arasi igne geri cekilme suresi (ms)
#define MIN_SETTLE_MS           10
#define MAX_SETTLE_MS           200

// 28BYJ-48 8-Faz Yarim-Adim (Half-Step) Step Motor Varsayilanlari ve Sinirlari
#define DEF_STEP_MS             3       // Yarim-adim hedef periyodu (ms)
#define MIN_STEP_MS             2
#define MAX_STEP_MS             20

#define DEF_STEPS_PER_PITCH     341     // 2.54 mm (1 satir) basina yarim-adim sayisi
#define MIN_STEPS_PER_PITCH     50
#define MAX_STEPS_PER_PITCH     1000

// RE1 / AN6 (Pin 9) 10-Bit ADC Optik Sprocket Esik ve Schmitt Histerezis
// PCB Kalibrasyonu: < 990 = Delik VAR (SPR=1), > 1000 = Delik YOK (SPR=0)
#define DEF_ADC_THRESH          995
#define MIN_ADC_THRESH          100
#define MAX_ADC_THRESH          1015
#define ADC_HYSTERESIS          5

// UART Dairesel Tampon (2'nin kuvveti) ve Yazilimsal Akis Kontrolu
#define RX_BUFFER_SIZE          128
#define RX_BUFFER_MASK          0x7F
#define XOFF_THRESHOLD          100
#define XON_THRESHOLD           30
#define XON                     0x11
#define XOFF                    0x13

// PC -> PIC Binary Akis Tek-Harf Kontrol Komutlari (Bit 5 = 1)
#define CMD_PUNCH               'p'     // 0x70: Binary zimbalama modunu ac ('P')
#define CMD_READ                'r'     // 0x72: Binary IR okuma baslat
#define CMD_REWIND              'w'     // 0x77: Bandi ters sar
#define CMD_STOP                's'     // 0x73: Acil / normal durdur ('S')
#define CMD_CLEAR               'c'     // 0x63: OLED serit akisi ve sayaclari sifirla
#define CMD_FLUSH               'f'     // 0x66: 32 bayttan kisa son blogu tamamla ve ACK don

// ============================================================================
// DAHILI 1 KB EEPROM BELLEK HARITASI (0x000 - 0x3FF)
// ============================================================================
#define TAPE_BLOCK_SIZE         32

// 1) Kuyruk Isaretcileri ve Durum (0x000 - 0x005)
#define EEPROM_ADDR_STATE       0x000
#define EEPROM_ADDR_HEAD_L      0x001
#define EEPROM_ADDR_HEAD_H      0x002
#define EEPROM_ADDR_TAIL_L      0x003
#define EEPROM_ADDR_TAIL_H      0x004
#define EEPROM_ADDR_MAGIC       0x005
#define EEPROM_MAGIC_VAL        0xA8

// 2) Canli Kalibrasyon Ayarlari Blogu (0x006 - 0x010, XOR CRC Korumali)
#define EEPROM_ADDR_CFG_MAGIC   0x006
#define EEPROM_CFG_MAGIC_VAL    0x5D
#define EEPROM_ADDR_STEP_MS     0x007
#define EEPROM_ADDR_PULSE_MS    0x008
#define EEPROM_ADDR_SETTLE_MS   0x009
#define EEPROM_ADDR_STEPS_L     0x00A
#define EEPROM_ADDR_STEPS_H     0x00B
#define EEPROM_ADDR_THRESH_L    0x00C
#define EEPROM_ADDR_THRESH_H    0x00D
#define EEPROM_ADDR_FLAGS       0x00E   // Bit0:dir_inv, Bit1:ir_high, Bit2:flip180, Bit3:verbose
#define EEPROM_ADDR_SLEEP_SEC   0x00F
#define EEPROM_ADDR_CFG_CRC     0x010

// 3) Kalici OLED Sayaclari (B, K, E) ve Baudot LTRS/FIGS Durumu (0x011 - 0x017)
#define EEPROM_ADDR_BYTES_L     0x011
#define EEPROM_ADDR_BYTES_H     0x012
#define EEPROM_ADDR_BLOCKS_L    0x013
#define EEPROM_ADDR_BLOCKS_H    0x014
#define EEPROM_ADDR_ERRORS_L    0x015
#define EEPROM_ADDR_ERRORS_H    0x016
#define EEPROM_ADDR_TAPE_FIGS   0x017   // 0 = LTRS (Harf), 1 = FIGS (Sayi/Sembol)

// 4) Satir-Ici (Alt-Bobin & Alt-Adim) Kesinti Kurtarma Blogu (0x018 - 0x023)
#define EEPROM_ADDR_ROW_STAGE   0x018   // 0=Baslamadi, 1=BobinVuruyor, 2=StepIlerliyor
#define EEPROM_ADDR_REM_MASK_L  0x019
#define EEPROM_ADDR_REM_MASK_H  0x01A
#define EEPROM_ADDR_STEP_REM_L  0x01B
#define EEPROM_ADDR_STEP_REM_H  0x01C
#define EEPROM_ADDR_STEP_PHASE  0x01D   // 0..7 yarim-adim motor fazi
#define EEPROM_ADDR_JOB_FLAGS   0x01E   // Bit0:cli_active, Bit1:binary_mode, Bit2:flush_pend
#define EEPROM_ADDR_CLI_DONE_L  0x01F
#define EEPROM_ADDR_CLI_DONE_H  0x020
#define EEPROM_ADDR_CLI_TOT_L   0x021
#define EEPROM_ADDR_CLI_TOT_H   0x022
#define EEPROM_ADDR_PROC_BLK    0x023

// 5) Dairesel Serit Veri Kuyrugu (0x030 - 0x3FF = 976 Bayt = 30 Tam Blok)
#define EEPROM_DATA_START       0x030
#define EEPROM_DATA_END         0x3FF

// Satir-Ici Asama Kodlari
#define ROW_STAGE_NONE          0
#define ROW_STAGE_SOLENOIDS     1
#define ROW_STAGE_STEPPER       2

// ============================================================================
// SISTEM DURUM TIPLERI, CALISMA ZAMANI AYAR YAPISI VE PROTOTIPLER
// ============================================================================
typedef enum {
    STATE_IDLE      = 0,
    STATE_PUNCHING  = 1,
    STATE_READING   = 2,
    STATE_REWINDING = 3,
    STATE_SLEEP     = 4,
    STATE_MOVING    = 5,
    STATE_SOLTEST   = 6,
    STATE_PAUSED    = 7
} SystemState;

typedef struct {
    unsigned int8  step_ms;
    unsigned int8  pulse_ms;
    unsigned int8  settle_ms;
    unsigned int16 steps_per_pitch;
    unsigned int16 adc_thresh;
    unsigned int8  sleep_sec;
    int1           dir_invert;
    int1           ir_active_high;
    int1           oled_flip_180;
    int1           verbose_cli;
} SysConfig;

extern SysConfig               g_cfg;
extern volatile SystemState    current_state;
extern volatile unsigned int32 system_tick;
extern volatile unsigned int32 g_last_rx_tick;
extern volatile unsigned int16 g_sol_fire_ms;
extern volatile unsigned int16 g_step_remaining;
extern volatile unsigned int8  g_step_phase;
extern volatile int1           g_power_fail_evt;
extern volatile int1           g_binary_mode;
extern volatile int1           g_warm_reset;

extern unsigned int16 stat_blocks;
extern unsigned int16 stat_bytes;
extern unsigned int16 stat_errors;
extern unsigned int8  g_tape_head_figs; // Kagida fiziksel basilan son Baudot modu (0=LTRS, 1=FIGS)

// Cekirdek Yardimci Fonksiyonlar
void clear_wdt_custom(void);
void sleep_mcu_custom(void);
void request_immediate_sleep(void);
unsigned int32 sys_millis(void);
unsigned int16 sys_seconds(void);
unsigned int8 read_ir_data(void);
unsigned int8 read_ir_index(void);
unsigned int16 get_ir_index_adc(void);
unsigned int16 get_ir_index_raw_adc(void);
void refresh_sprocket_state(void);
unsigned int8 check_even_parity(unsigned int8 frame);

// ISR Tabanli Yarim-Adim Step Motor Arayuzu
void stepper_start_steps(unsigned int16 steps, signed int8 dir);
void stepper_keep_moving(signed int8 dir);
unsigned int16 stepper_get_remaining(void);
unsigned int8 stepper_get_phase(void);
void stepper_set_phase(unsigned int8 phase);
unsigned int16 stepper_get_odometer(void);

#endif // CONFIG_H
