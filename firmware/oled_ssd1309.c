#include "registers.h"
#include "config.h"
#include "uart.h"
#include "font5x7.h"
#include "oled_ssd1309.h"

#define OLED_ROWS 16

// ==========================================
// OLED DURUM VE SAĞ PANEL AKIŞ DEĞİŞKENLERİ
// ==========================================
static unsigned int8 tape_log_char[OLED_ROWS];
static unsigned int8 tape_log_val[OLED_ROWS];
static unsigned int8 display_figs_mode = 0;

static unsigned int8  oled_dirty     = OLED_DIRTY_ALL;
static unsigned int8  oled_scan_row  = 0;
static unsigned int8  oled_scan_page = 0;
static unsigned int32 oled_last_tick = 0;

// Sol panel sabit etiketleri (ROM - CCS C uyumlu)
static const unsigned int8 lbl_mode[4] = {'M','O','D','E'};
static const unsigned int8 lbl_blk[4]  = {'B','L','K',' '};
static const unsigned int8 lbl_byte[4] = {'B','Y','T','E'};
static const unsigned int8 lbl_buf[4]  = {'B','U','F',' '};
static const unsigned int8 lbl_err[4]  = {'E','R','R',' '};
static const unsigned int8 lbl_idx[4]  = {'I','D','X',' '};
static const unsigned int8 lbl_uart[4] = {'U','A','R','T'};

static const unsigned int8 state_labels[5][4] = {
    {'I','D','L','E'},
    {'P','N','C','H'},
    {'R','E','A','D'},
    {'R','W','N','D'},
    {'S','L','P',' '}
};

// ==========================================
// DONANIMSAL MSSP1 I2C ALT KATMANI
// ==========================================
void i2c_init_custom(void) {
    SSP1STAT = 0x00;  // 400 kHz slew rate aktif (100 kHz için 0x80)
    SSP1ADD  = 9;     // 16 MHz / (4 * (9 + 1)) = 400 kHz (100 kHz için 39)
    SSP1CON2 = 0x00;
    SSP1CON1 = 0x28;  // I2C Master Modu, SSPEN = 1
}

static void i2c_hw_wait_idle(void) {
    unsigned int16 timeout = 1500;
    while (((SSP1STAT & 0x04) || (SSP1CON2 & 0x1F)) && timeout > 0) {
        timeout--;
    }
}

static void i2c_hw_start(void) {
    unsigned int16 timeout = 1500;
    i2c_hw_wait_idle();
    SEN = 1;
    while (SEN && timeout > 0) timeout--;
}

static void i2c_hw_stop(void) {
    unsigned int16 timeout = 1500;
    i2c_hw_wait_idle();
    PEN = 1;
    while (PEN && timeout > 0) timeout--;
}

static void i2c_hw_write(unsigned int8 data) {
    unsigned int16 timeout = 1500;
    i2c_hw_wait_idle();
    SSP1BUF = data;
    while (SSP1_BF && timeout > 0) timeout--;
    i2c_hw_wait_idle();
}

// ==========================================
// SSD1309 KOMUT VE KONUMLANDIRMA
// ==========================================
static void oled_cmd(unsigned int8 c) {
    i2c_hw_start();
    i2c_hw_write(SSD1309_I2C_ADDR);
    i2c_hw_write(0x00); // Control byte: Command
    i2c_hw_write(c);
    i2c_hw_stop();
}

static void oled_set_pos(unsigned int8 page, unsigned int8 col) {
    i2c_hw_start();
    i2c_hw_write(SSD1309_I2C_ADDR);
    i2c_hw_write(0x00);
    i2c_hw_write(0xB0 | (page & 0x07));
    i2c_hw_write(0x00 | (col & 0x0F));
    i2c_hw_write(0x10 | ((col >> 4) & 0x0F));
    i2c_hw_stop();
}

static unsigned int8 decode_baudot_for_display(unsigned int8 code5) {
    code5 &= 0x1F;
    if (code5 == 27) {
        display_figs_mode = 1;
        return '#';
    } else if (code5 == 31) {
        display_figs_mode = 0;
        return '^';
    }
    if (display_figs_mode) return ita2_figs_ascii[code5];
    return ita2_ltrs_ascii[code5];
}

static unsigned int8 hex_nibble(unsigned int8 n) {
    n &= 0x0F;
    return (n < 10) ? ('0' + n) : ('A' + (n - 10));
}

void oled_init(void) {
    unsigned int8 i;
    for (i = 0; i < OLED_ROWS; i++) {
        tape_log_char[i] = ' ';
        tape_log_val[i]  = 0xFF;
    }

    oled_cmd(0xFD); oled_cmd(0x12); // SSD1309 Command Lock: Unlock
    oled_cmd(0xAE);                 // Display OFF
    oled_cmd(0xD5); oled_cmd(0xA0); // Display Clock Divide / Osc Freq
    oled_cmd(0xA8); oled_cmd(0x3F); // Multiplex Ratio = 64
    oled_cmd(0xD3); oled_cmd(0x00); // Display Offset = 0
    oled_cmd(0x40);                 // Start Line = 0
    oled_cmd(0x20); oled_cmd(0x02); // Page Addressing Mode
#if OLED_ROTATION_CW
    oled_cmd(0xA0);                 // Segment Re-map Normal (Y=0 üst)
    oled_cmd(0xC8);                 // COM Remapped (Page 0 sol)
#else
    oled_cmd(0xA1);                 // Segment Re-map Flipped (Y=0 üst)
    oled_cmd(0xC0);                 // COM Normal (Page 0 sol)
#endif
    oled_cmd(0xDA); oled_cmd(0x12); // COM Pins Hardware Config
    oled_cmd(0x81); oled_cmd(0x9F); // Kontrast
    oled_cmd(0xD9); oled_cmd(0x25); // Pre-charge Period
    oled_cmd(0xDB); oled_cmd(0x34); // VCOMH Deselect Level
    oled_cmd(0xA4);                 // RAM içeriğini göster
    oled_cmd(0xA6);                 // Normal display
    oled_cmd(0xAF);                 // Display ON

    oled_dirty     = OLED_DIRTY_ALL;
    oled_scan_row  = 0;
    oled_scan_page = 0;
}

void oled_sleep(unsigned int8 enable) {
    oled_cmd(enable ? 0xAE : 0xAF);
}

void oled_mark_dirty(unsigned int8 mask) {
    oled_dirty |= mask;
}

void oled_push_tape_byte(unsigned int8 raw_byte) {
    unsigned int8 i;
    for (i = OLED_ROWS - 1; i > 0; i--) {
        tape_log_char[i] = tape_log_char[i - 1];
        tape_log_val[i]  = tape_log_val[i - 1];
    }
    tape_log_char[0] = decode_baudot_for_display(raw_byte & 0x1F);
    tape_log_val[0]  = raw_byte;
    oled_dirty |= OLED_DIRTY_ALL;
}

void oled_clear_log(void) {
    unsigned int8 i;
    for (i = 0; i < OLED_ROWS; i++) {
        tape_log_char[i] = ' ';
        tape_log_val[i]  = 0xFF;
    }
    stat_blocks       = 0;
    stat_bytes        = 0;
    stat_errors       = 0;
    display_figs_mode = 0;
    oled_dirty        = OLED_DIRTY_ALL;
}

// ==========================================
// SOL DURUM PANELİ VE SAĞ AKAN ŞERİT ÇİZİMİ
// ==========================================
static unsigned int8 get_left_panel_char(unsigned int8 row, unsigned int8 col) {
    unsigned int16 val = 0;
    unsigned int8 st;

    switch (row) {
        case 0:  return lbl_mode[col];
        case 1:
            st = (unsigned int8)current_state;
            if (st > 4) st = 0;
            return state_labels[st][col];
        case 2:  return '-';
        case 3:  return lbl_blk[col];
        case 4:  val = stat_blocks; break;
        case 5:  return lbl_byte[col];
        case 6:  val = stat_bytes;  break;
        case 7:  return '-';
        case 8:  return lbl_buf[col];
        case 9:  val = uart_buffer_count(); break;
        case 10: return lbl_err[col];
        case 11: val = stat_errors; break;
        case 12: return '-';
        case 13: return lbl_idx[col];
        case 14:
            if (col == 0) return read_ir_index() ? '1' : '0';
            if (col == 1) return ' ';
            if (col == 2) return xoff_sent ? 'X' : 'O';
            return xoff_sent ? 'F' : 'K';
        case 15: return lbl_uart[col];
        default: return ' ';
    }

    if (col == 0) return '0' + ((val / 1000) % 10);
    if (col == 1) return '0' + ((val / 100) % 10);
    if (col == 2) return '0' + ((val / 10) % 10);
    return '0' + (val % 10);
}

static unsigned int8 get_right_panel_char(unsigned int8 row, unsigned int8 col) {
    if (tape_log_val[row] == 0xFF) return ' ';
    if (col == 0) return tape_log_char[row];
    if (col == 1) return ' ';
    if (col == 2) return hex_nibble(tape_log_val[row] >> 4);
    return hex_nibble(tape_log_val[row]);
}

static void oled_draw_cell(unsigned int8 row, unsigned int8 page) {
    unsigned int8 ch;
    unsigned int8 idx;
    unsigned int8 k;
    unsigned int8 col_start   = row * 8;
    unsigned int8 add_divider = (page == 3) ? 0x80 : 0x00; // X=31 dikey orta çizgi
    unsigned int8 shift_px    = (page == 4) ? 1 : 0;       // Çizgiden 1px boşluk

    if (page < 4) {
        ch = get_left_panel_char(row, page);
    } else {
        ch = get_right_panel_char(row, page - 4);
    }

    if (ch < 32 || ch > 95) ch = ' ';
    idx = ch - 32;

    oled_set_pos(page, col_start);
    i2c_hw_start();
    i2c_hw_write(SSD1309_I2C_ADDR);
    i2c_hw_write(0x40); // Control byte: Data
    for (k = 0; k < 7; k++) {
        unsigned int8 pix = font5x7[idx][k];
        if (shift_px) pix <<= 1;
        i2c_hw_write(pix | add_divider);
    }
    i2c_hw_write(0x00 | add_divider);
    i2c_hw_stop();
}

// Non-blocking artımlı yenileme: her çağrıda tek hücre (~0.28 ms)
void process_oled(void) {
    if ((system_tick - oled_last_tick) >= 250) {
        oled_last_tick = system_tick;
        oled_dirty |= OLED_DIRTY_LEFT;
    }

    if (oled_dirty == 0) return;

    if ((oled_scan_page < 4) && !(oled_dirty & OLED_DIRTY_LEFT)) {
        oled_scan_page = 4;
    }
    if ((oled_scan_page >= 4) && !(oled_dirty & OLED_DIRTY_RIGHT)) {
        oled_scan_page = 0;
        oled_scan_row++;
        if (oled_scan_row >= OLED_ROWS) {
            oled_scan_row = 0;
            oled_dirty = 0;
        }
        return;
    }

    oled_draw_cell(oled_scan_row, oled_scan_page);

    oled_scan_page++;
    if (oled_scan_page >= 8) {
        oled_scan_page = 0;
        oled_scan_row++;
        if (oled_scan_row >= OLED_ROWS) {
            oled_scan_row = 0;
            oled_dirty = 0;
        }
    }
}
