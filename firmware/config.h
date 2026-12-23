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
#define DEF_ADC_THRESH          450
#define MIN_ADC_THRESH          100
#define MAX_ADC_THRESH          950
#define ADC_HYSTERESIS          35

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
//   0x000..0x005 : Kuyruk isaretcileri ve sistem durumu
//   0x006..0x010 : CRC korumali kalibrasyon ayarlari
//   0x011..0x019 : Kalici OLED sayaclari (B, K, E) ve serit gecmisi sayaci
//   0x01A..0x027 : Reset/Guc kesintisi alt-adim kurtarma blogu (Solenoid maskesi + Step adimi)
//   0x030..0x3FF : 944 baytlik dairesel serit veri kuyrugu
// ============================================================================
#define TAPE_BLOCK_SIZE         32

#define EEPROM_ADDR_STATE       0x000
#define EEPROM_ADDR_HEAD_L      0x001
#define EEPROM_ADDR_HEAD_H      0x002
#define EEPROM_ADDR_TAIL_L      0x003
#define EEPROM_ADDR_TAIL_H      0x004
#define EEPROM_ADDR_MAGIC       0x005
#define EEPROM_MAGIC_VAL        0xA7

// Canli Kalibrasyon Ayarlari EEPROM Blogu (0x006 - 0x010)
#define EEPROM_ADDR_CFG_MAGIC   0x006
#define EEPROM_CFG_MAGIC_VAL    0x5C
#define EEPROM_ADDR_STEP_MS     0x007
#define EEPROM_ADDR_PULSE_MS    0x008
#define EEPROM_ADDR_SETTLE_MS   0x009
#define EEPROM_ADDR_STEPS_L     0x00A
#define EEPROM_ADDR_STEPS_H     0x00B
#define EEPROM_ADDR_THRESH_L    0x00C
#define EEPROM_ADDR_THRESH_H    0x00D
#define EEPROM_ADDR_FLAGS       0x00E
#define EEPROM_ADDR_SLEEP_SEC   0x00F
#define EEPROM_ADDR_CFG_CRC     0x010

// Kalici Sayaclar (Reset sonrasi B:, K:, E: ve OLED seridi korunur; CLEAR sifirlar)
#define EEPROM_ADDR_BYTES_L     0x011
#define EEPROM_ADDR_BYTES_H     0x012
#define EEPROM_ADDR_BLOCKS_L    0x013
#define EEPROM_ADDR_BLOCKS_H    0x014
#define EEPROM_ADDR_ERRORS_L    0x015
#define EEPROM_ADDR_ERRORS_H    0x016
#define EEPROM_ADDR_HIST_CNT    0x017   // OLED serit gecmisi geri yukleme adedi (0..16)
#define EEPROM_ADDR_JOB_META    0x018   // Bit0:cli_active, Bit1:cli_figs, Bit2..6:blk_bytes(0..31)

// Alt-Adim (Mid-Row) Kesintisiz Kurtarma Yazmaclari
#define ROW_STAGE_NONE          0       // Yeni satir baslangici
#define ROW_STAGE_SOLENOIDS     1       // Tekil solenoid delme asamasinda (rem_mask aktif)
#define ROW_STAGE_STEPPING      2       // Delikler bitti, step motor 1 satir (341 adim) ilerliyor

#define EEPROM_ADDR_ROW_STAGE   0x01A   // 0=Yok, 1=Solenoid, 2=Step ilerleme
#define EEPROM_ADDR_REM_MASK_L  0x01B   // Kalan delik maskesi alt 8-bit (RD0..7)
#define EEPROM_ADDR_REM_MASK_H  0x01C   // Kalan delik maskesi ust bit (Bit0 = RE0 Sprocket)
#define EEPROM_ADDR_STEP_META   0x01D   // Ust 4-bit: ring slot (0..7), Alt 3-bit: hedef bitis fazi (0..7)
#define EEPROM_ADDR_CLI_DONE    0x01E   // CLI PUNCH tamamlanan satir sayisi
#define EEPROM_ADDR_CLI_TOTAL   0x01F   // CLI PUNCH toplam satir sayisi
#define EEPROM_ADDR_STEP_RING   0x020   // 0x020..0x027 (8-hucre asinma dengeli kalan_adim/4 halkasi)

// Dairesel Serit Veri Kuyrugu (0x030 - 0x3FF = 944 Bayt)
#define EEPROM_DATA_START       0x030
#define EEPROM_DATA_END         0x3FF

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
    STATE_SOLTEST   = 6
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
extern volatile int1           g_power_fail_evt;
extern volatile int1           g_binary_mode;

extern unsigned int16 stat_blocks;
extern unsigned int16 stat_bytes;
extern unsigned int16 stat_errors;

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
void stepper_resume_steps(unsigned int16 rem_steps, signed int8 dir, unsigned int8 start_phase);
void stepper_keep_moving(signed int8 dir);
unsigned int16 stepper_get_remaining(void);
unsigned int16 stepper_get_odometer(void);
unsigned int8 stepper_get_phase(void);

#endif // CONFIG_H
