#ifndef CONFIG_H
#define CONFIG_H

// ==========================================
// DONANIM AYAR MAKROLARI
// ==========================================
// IR fototransistör polaritesi: 1 = Delik varken HIGH (1), 0 = Delik varken LOW (0)
#define IR_ACTIVE_HIGH       1

// SSD1309 I2C Adresi: SA0=GND -> 7-bit 0b0111100 (0x3C), 8-bit Yazma = 0x78
#define SSD1309_I2C_ADDR     0x78

// Dikey (Portrait) OLED montaj yönü: 0 = 90° CCW, 1 = 90° CW
#define OLED_ROTATION_CW     0

// İleride PORTA'ya (RA0-RA2) eklenecek fiziksel butonlar (0 = Sadece UART kontrol)
#define ENABLE_HW_BUTTONS    0

// ==========================================
// ZAMANLAMA, TAMPON VE DONANIM SABİTLERİ
// ==========================================
#define IDLE_SLEEP_TIMEOUT_MS   10000
#define PUNCH_PULSE_MS          40
#define SOLENOID_SETTLE_MS      20
#define END_OF_TAPE_STEPS       200

// UART Dairesel Tampon ve Yazılımsal Akış Kontrolü
#define RX_BUFFER_SIZE          128
#define XOFF_THRESHOLD          100
#define XON_THRESHOLD           30
#define XON                     0x11
#define XOFF                    0x13

// PC -> PIC UART Kontrol Komutları (Bit 5 = 1, şerit verileriyle asla çakışmaz)
#define CMD_PUNCH               'p'   // 0x70: Zımbalama hazır
#define CMD_READ                'r'   // 0x72: IR okuma başlat
#define CMD_REWIND              'w'   // 0x77: Bandı ters sar
#define CMD_STOP                's'   // 0x73: Acil / normal durdur
#define CMD_CLEAR               'c'   // 0x63: Ekran akışı ve sayaçları sıfırla

// Blok boyutu ve EEPROM Adres Haritası (1 KB: 0x000 - 0x3FF)
#define TAPE_BLOCK_SIZE         32
#define EEPROM_ADDR_STATE       0x000
#define EEPROM_ADDR_HEAD_L      0x001
#define EEPROM_ADDR_HEAD_H      0x002
#define EEPROM_ADDR_TAIL_L      0x003
#define EEPROM_ADDR_TAIL_H      0x004
#define EEPROM_DATA_START       0x010
#define EEPROM_DATA_END         0x3FF

// Step Motor Pin Maskesi: RC0, RC1, RC2, RC5 (I2C RC3/4 ve UART RC6/7 korunur)
#define STEPPER_KEEP_MASK       0xD8  // 0b11011000

// ==========================================
// SİSTEM DURUM TİPLERİ VE ORTAK DEĞİŞKENLER
// ==========================================
typedef enum {
    STATE_IDLE      = 0,
    STATE_PUNCHING  = 1,
    STATE_READING   = 2,
    STATE_REWINDING = 3,
    STATE_SLEEP     = 4
} SystemState;

extern volatile SystemState    current_state;
extern volatile unsigned int32 system_tick;
extern volatile unsigned int32 idle_timer;

extern unsigned int16 stat_blocks;
extern unsigned int16 stat_bytes;
extern unsigned int16 stat_errors;

// ==========================================
// ÇEKİRDEK YARDIMCI FONKSİYON PROTOTİPLERİ
// ==========================================
void clear_wdt_custom(void);
void sleep_mcu_custom(void);
unsigned int8 read_ir_data(void);
unsigned int8 read_ir_index(void);
unsigned int8 check_even_parity(unsigned int8 frame);

#endif // CONFIG_H
