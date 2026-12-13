#ifndef OLED_SSD1309_H
#define OLED_SSD1309_H

// ==========================================
// MSSP1 I2C VE SSD1309 DİKEY OLED MODÜLÜ
// Pinler: RC3 = SCL1, RC4 = SDA1 (400 kHz)
// Düzen: 64x128 Portrait (Sol: Durum, Sağ: Akan Şerit)
// ==========================================
#define OLED_DIRTY_LEFT   0x01
#define OLED_DIRTY_RIGHT  0x02
#define OLED_DIRTY_ALL    0x03

void i2c_init_custom(void);
void oled_init(void);
void oled_sleep(unsigned int8 enable);
void oled_push_tape_byte(unsigned int8 raw_byte);
void oled_clear_log(void);
void oled_mark_dirty(unsigned int8 mask);
void process_oled(void);

#endif // OLED_SSD1309_H
