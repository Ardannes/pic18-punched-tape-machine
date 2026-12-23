#ifndef OLED_SSD1306_H
#define OLED_SSD1306_H

// ============================================================================
// MSSP1 DONANIMSAL I2C (100 kHz @ 64 MHz) VE YATAY SSD1306 (128x64) OLED MODULU
// ============================================================================
#define OLED_DIRTY_LEFT    0x01
#define OLED_DIRTY_RIGHT   0x02
#define OLED_DIRTY_STATUS  0x01
#define OLED_DIRTY_TAPE    0x02
#define OLED_DIRTY_ALL     0x03

extern int1 g_oled_online;

void i2c_init_custom(void);
int1 oled_init(void);
void oled_apply_flip(int1 flip_180);
void oled_set_figs_mode(unsigned int8 figs_mode);
void oled_sleep(unsigned int8 enable);
void oled_push_tape_byte(unsigned int8 raw_byte);
void oled_push_raw_byte(unsigned int8 raw_byte, unsigned int8 disp_char);
void oled_clear_log(void);
void oled_mark_dirty(unsigned int8 mask);
void process_oled(void);

#endif // OLED_SSD1306_H
