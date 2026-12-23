#include "registers.h"
#include "config.h"
#include "uart.h"
#include "eeprom_hlvd.h"
#include "font5x7.h"
#include "oled_ssd1306.h"

#define TAPE_COLS        16
#define TEXT_COLS        21
#define I2C_WAIT_LIMIT   800

int1 g_oled_online = 0;

static unsigned int8  tape_log_char[TAPE_COLS];
static unsigned int8  tape_log_val[TAPE_COLS];
static unsigned int8  tape_log_valid[TAPE_COLS];
static unsigned int8  display_figs_mode = 0;
static unsigned int8  last_pushed_char  = '-';
static unsigned int8  last_pushed_val   = 0;
static int1           has_pushed_any    = 0;

static unsigned int8  oled_dirty        = OLED_DIRTY_ALL;
static unsigned int8  oled_scan_page    = 0;
static unsigned int8  oled_scan_idx     = 0;
static unsigned int32 oled_last_tick    = 0;

static const unsigned int8 state_labels[7][4] = {
    {'I','D','L','E'},
    {'P','N','C','H'},
    {'R','E','A','D'},
    {'R','W','N','D'},
    {'S','L','P',' '},
    {'M','O','V','E'},
    {'T','E','S','T'}
};

void i2c_init_custom(void) {
    TRISC   |= 0x18;
    SSP1STAT = 0x80;
    SSP1ADD  = 159;
    SSP1CON2 = 0x00;
    SSP1CON1 = 0x28;
    SSP1IF   = 0;
}

static int1 i2c_wait_if(void) {
    unsigned int16 guard = 0;
    while (!SSP1IF) {
        guard++;
        if (guard >= I2C_WAIT_LIMIT) return 0;
    }
    SSP1IF = 0;
    return 1;
}

static int1 i2c_hw_start(void) {
    unsigned int16 guard = 0;
    while ((SSP1CON2 & 0x1F) || (SSP1STAT & 0x04)) {
        guard++;
        if (guard >= I2C_WAIT_LIMIT) return 0;
    }
    SSP1IF = 0;
    SEN    = 1;
    return i2c_wait_if();
}

static int1 i2c_hw_stop(void) {
    SSP1IF = 0;
    PEN    = 1;
    return i2c_wait_if();
}

static int1 i2c_hw_write(unsigned int8 data) {
    SSP1IF  = 0;
    WCOL1   = 0;
    SSP1BUF = data;
    if (!i2c_wait_if()) return 0;
    if (ACKSTAT) return 0;
    return 1;
}

static int1 oled_cmd(unsigned int8 c) {
    if (!i2c_hw_start()) return 0;
    if (!i2c_hw_write(SSD1306_I2C_ADDR)) { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(0x00))             { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(c))                { i2c_hw_stop(); return 0; }
    i2c_hw_stop();
    return 1;
}

static int1 oled_cmd2(unsigned int8 c, unsigned int8 arg) {
    if (!i2c_hw_start()) return 0;
    if (!i2c_hw_write(SSD1306_I2C_ADDR)) { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(0x00))             { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(c))                { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(arg))              { i2c_hw_stop(); return 0; }
    i2c_hw_stop();
    return 1;
}

static int1 oled_set_pos(unsigned int8 page, unsigned int8 col) {
    if (!i2c_hw_start()) return 0;
    if (!i2c_hw_write(SSD1306_I2C_ADDR))           { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(0x00))                       { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(0xB0 | (page & 0x0F)))       { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(0x00 | (col & 0x0F)))        { i2c_hw_stop(); return 0; }
    if (!i2c_hw_write(0x10 | ((col >> 4) & 0x0F))) { i2c_hw_stop(); return 0; }
    i2c_hw_stop();
    return 1;
}

static unsigned int8 oled_decode_baudot(unsigned int8 code5) {
    code5 &= 0x1F;
    if (code5 == 0) {
        return '_';
    } else if (code5 == 27) {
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

static void reset_tape_buffers(void) {
    unsigned int8 i;
    for (i = 0; i < TAPE_COLS; i++) {
        tape_log_char[i]  = ' ';
        tape_log_val[i]   = 0x00;
        tape_log_valid[i] = 0;
    }
    display_figs_mode = 0;
    last_pushed_char  = '-';
    last_pushed_val   = 0;
    has_pushed_any    = 0;
}

void oled_apply_flip(int1 flip_180) {
    if (!g_oled_online) return;
    if (flip_180) {
        if (!oled_cmd(0xA0) || !oled_cmd(0xC0)) { g_oled_online = 0; return; }
    } else {
        if (!oled_cmd(0xA1) || !oled_cmd(0xC8)) { g_oled_online = 0; return; }
    }
    oled_dirty     = OLED_DIRTY_ALL;
    oled_scan_page = 0;
    oled_scan_idx  = 0;
}

int1 oled_init(void) {
    unsigned int8 page;
    unsigned int8 col;

    reset_tape_buffers();
    i2c_init_custom();

    if (!oled_cmd(0xAE))         { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0xD5, 0x80))  { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0xA8, 0x3F))  { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0xD3, 0x00))  { g_oled_online = 0; return 0; }
    if (!oled_cmd(0x40))         { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0x20, 0x02))  { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0x8D, 0x14))  { g_oled_online = 0; return 0; }
    if (g_cfg.oled_flip_180) {
        if (!oled_cmd(0xA0) || !oled_cmd(0xC0)) { g_oled_online = 0; return 0; }
    } else {
        if (!oled_cmd(0xA1) || !oled_cmd(0xC8)) { g_oled_online = 0; return 0; }
    }
    if (!oled_cmd2(0xDA, 0x12))  { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0x81, 0xCF))  { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0xD9, 0xF1))  { g_oled_online = 0; return 0; }
    if (!oled_cmd2(0xDB, 0x40))  { g_oled_online = 0; return 0; }
    if (!oled_cmd(0xA4))         { g_oled_online = 0; return 0; }
    if (!oled_cmd(0xA6))         { g_oled_online = 0; return 0; }
    if (!oled_cmd(0xAF))         { g_oled_online = 0; return 0; }

    for (page = 0; page < 8; page++) {
        if (!oled_set_pos(page, 0)) { g_oled_online = 0; return 0; }
        if (!i2c_hw_start())        { g_oled_online = 0; return 0; }
        if (!i2c_hw_write(SSD1306_I2C_ADDR) || !i2c_hw_write(0x40)) {
            i2c_hw_stop();
            g_oled_online = 0;
            return 0;
        }
        for (col = 0; col < 128; col++) {
            if (!i2c_hw_write(0x00)) {
                i2c_hw_stop();
                g_oled_online = 0;
                return 0;
            }
        }
        i2c_hw_stop();
    }

    g_oled_online  = 1;
    oled_dirty     = OLED_DIRTY_ALL;
    oled_scan_page = 0;
    oled_scan_idx  = 0;
    return 1;
}

void oled_sleep(unsigned int8 enable) {
    if (!g_oled_online) return;
    if (!oled_cmd(enable ? 0xAE : 0xAF)) {
        g_oled_online = 0;
    }
}

void oled_mark_dirty(unsigned int8 mask) {
    oled_dirty |= mask;
}

static void oled_shift_in_internal(unsigned int8 raw_byte, unsigned int8 disp_char) {
    unsigned int8 i;
    for (i = 0; i < (TAPE_COLS - 1); i++) {
        tape_log_char[i]  = tape_log_char[i + 1];
        tape_log_val[i]   = tape_log_val[i + 1];
        tape_log_valid[i] = tape_log_valid[i + 1];
    }
    tape_log_char[TAPE_COLS - 1]  = disp_char;
    tape_log_val[TAPE_COLS - 1]   = raw_byte;
    tape_log_valid[TAPE_COLS - 1] = 1;

    last_pushed_char = disp_char;
    last_pushed_val  = raw_byte;
    has_pushed_any   = 1;
    oled_dirty      |= OLED_DIRTY_ALL;
}

void oled_push_raw_byte(unsigned int8 raw_byte, unsigned int8 disp_char) {
    if (g_oled_hist_cnt < TAPE_COLS) {
        g_oled_hist_cnt++;
    }
    oled_shift_in_internal(raw_byte, disp_char);
}

void oled_push_tape_byte(unsigned int8 raw_byte) {
    unsigned int8 dec = oled_decode_baudot(raw_byte & 0x1F);
    oled_push_raw_byte(raw_byte, dec);
}

// Reset veya enerji kesintisi sonrasinda eeprom_tail oncesindeki son delinmis
// satirlari okuyarak yatay OLED serit grafigini ve SON:'X' bilgisini aynen geri yukler!
void oled_restore_history_from_eeprom(void) {
    unsigned int8  saved_cnt = g_oled_hist_cnt;
    unsigned int16 ptr;
    unsigned int8  k;
    unsigned int8  hist_buf[TAPE_COLS];
    unsigned int8  valid_cnt = 0;

    if (saved_cnt == 0) return;
    if (saved_cnt > TAPE_COLS) saved_cnt = TAPE_COLS;

    ptr = eeprom_tail;
    for (k = 0; k < saved_cnt; k++) {
        unsigned int8 b;
        if (ptr == EEPROM_DATA_START) ptr = EEPROM_DATA_END;
        else                          ptr--;
        b = eeprom_read_custom(ptr);
        if (!(b & 0x20)) {
            break;
        }
        hist_buf[valid_cnt++] = b;
    }

    // Yalnizca gercekten delinmis daha eski satirlar varsa LTRS/FIGS shift modunu yakala
    if (stat_bytes > valid_cnt) {
        unsigned int16 older = stat_bytes - valid_cnt;
        if (older > 16) older = 16;
        for (k = 0; k < (unsigned int8)older; k++) {
            unsigned int8 b;
            unsigned int8 c5;
            if (ptr == EEPROM_DATA_START) ptr = EEPROM_DATA_END;
            else                          ptr--;
            b = eeprom_read_custom(ptr);
            if (!(b & 0x20)) break;
            c5 = b & 0x1F;
            if (c5 == 27) { display_figs_mode = 1; break; }
            if (c5 == 31) { display_figs_mode = 0; break; }
        }
    }

    while (valid_cnt > 0) {
        unsigned int8 b;
        unsigned int8 dec;
        valid_cnt--;
        b   = hist_buf[valid_cnt];
        dec = oled_decode_baudot(b & 0x1F);
        oled_shift_in_internal(b, dec);
    }
    oled_dirty = OLED_DIRTY_ALL;
}

void oled_clear_log(void) {
    reset_tape_buffers();
    eeprom_reset_stats();   // CLEAR komutu hem RAM hem EEPROM'daki B:, K:, E: sayaclarini sifirlar
    if (!g_oled_online) {
        oled_init();
    }
    oled_dirty = OLED_DIRTY_ALL;
}

static unsigned int8 digit_at(unsigned int16 val, unsigned int16 div) {
    return '0' + (unsigned int8)((val / div) % 10);
}

static unsigned int8 get_top_row0_char(unsigned int8 col) {
    unsigned int8 st = (unsigned int8)current_state;
    if (st > 6) st = 0;

    switch (col) {
        case 0:  return 'M';
        case 1:  return 'O';
        case 2:  return 'D';
        case 3:  return ':';
        case 4:  return state_labels[st][0];
        case 5:  return state_labels[st][1];
        case 6:  return state_labels[st][2];
        case 7:  return state_labels[st][3];
        case 8:  return ' ';
        case 9:  return 'B';
        case 10: return ':';
        case 11: return digit_at(stat_bytes, 1000);
        case 12: return digit_at(stat_bytes, 100);
        case 13: return digit_at(stat_bytes, 10);
        case 14: return digit_at(stat_bytes, 1);
        case 15: return ' ';
        case 16: return 'E';
        case 17: return ':';
        case 18: return digit_at(stat_errors, 10);
        case 19: return digit_at(stat_errors, 1);
        case 20: return g_binary_mode ? '*' : ' ';
        default: return ' ';
    }
}

static unsigned int8 get_top_row1_char(unsigned int8 col) {
    unsigned int16 adc = get_ir_index_adc();

    switch (col) {
        case 0:  return 'A';
        case 1:  return 'N';
        case 2:  return '6';
        case 3:  return ':';
        case 4:  return digit_at(adc, 1000);
        case 5:  return digit_at(adc, 100);
        case 6:  return digit_at(adc, 10);
        case 7:  return digit_at(adc, 1);
        case 8:  return ' ';
        case 9:  return 'S';
        case 10: return ':';
        case 11: return read_ir_index() ? '1' : '0';
        case 12: return ' ';
        case 13: return 'K';
        case 14: return ':';
        case 15: return digit_at(stat_blocks, 100);
        case 16: return digit_at(stat_blocks, 10);
        case 17: return digit_at(stat_blocks, 1);
        case 18: return ' ';
        case 19: return xoff_sent ? 'X' : 'O';
        case 20: return xoff_sent ? 'F' : 'K';
        default: return ' ';
    }
}

static unsigned int8 get_bot_row7_char(unsigned int8 col) {
    unsigned int8 buf_cnt = uart_buffer_count();
    if (buf_cnt > 99) buf_cnt = 99;

    switch (col) {
        case 0:  return 'S';
        case 1:  return 'O';
        case 2:  return 'N';
        case 3:  return ':';
        case 4:  return '\'';
        case 5:  return has_pushed_any ? last_pushed_char : '-';
        case 6:  return '\'';
        case 7:  return ' ';
        case 8:  return 'H';
        case 9:  return 'E';
        case 10: return 'X';
        case 11: return ':';
        case 12: return has_pushed_any ? hex_nibble(last_pushed_val >> 4) : '-';
        case 13: return has_pushed_any ? hex_nibble(last_pushed_val) : '-';
        case 14: return ' ';
        case 15: return 'B';
        case 16: return 'U';
        case 17: return 'F';
        case 18: return ':';
        case 19: return '0' + (buf_cnt / 10);
        case 20: return '0' + (buf_cnt % 10);
        default: return ' ';
    }
}

static unsigned int8 get_tape_graphic_col_byte(unsigned int8 page, unsigned int8 slot, unsigned int8 dx) {
    unsigned int8 pix   = 0x00;
    unsigned int8 valid = tape_log_valid[slot];
    unsigned int8 val   = tape_log_val[slot];
    int1 in_hole_x      = (dx >= 2 && dx <= 4);

    if (page == 2) {
        pix = 0x02;
        if (slot == (TAPE_COLS - 1) && dx == 7) pix |= 0x01;
        if (valid && in_hole_x) {
            if (val & 0x01) pix |= 0x18;
            if (val & 0x02) pix |= 0xC0;
        }
    } else if (page == 3) {
        if (valid) {
            if (in_hole_x) {
                if (val & 0x04) pix |= 0x06;
                if (val & 0x08) pix |= 0x80;
            }
            if (dx == 3) {
                pix |= 0x30;
            }
        }
    } else if (page == 4) {
        if (valid && in_hole_x) {
            if (val & 0x08) pix |= 0x01;
            if (val & 0x10) pix |= 0x0C;
            if (val & 0x20) pix |= 0x60;
        }
    } else if (page == 5) {
        pix = 0x40;
        if (slot == (TAPE_COLS - 1) && dx == 7) pix |= 0x80;
        if (valid && in_hole_x) {
            if (val & 0x40) pix |= 0x03;
            if (val & 0x80) pix |= 0x18;
        }
    } else if (page == 6) {
        unsigned int8 ch = valid ? tape_log_char[slot] : ' ';
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 95) ch = '?';
        if (dx >= 1 && dx <= 5) {
            pix = font5x7[ch - 32][dx - 1];
        }
    }
    return pix;
}

static int1 oled_draw_text_slice(unsigned int8 page, unsigned int8 start_col) {
    unsigned int8 chunk;
    unsigned int8 k;
    unsigned int8 ch;
    unsigned int8 col = start_col;

    if (!oled_set_pos(page, col * 6)) return 0;
    if (!i2c_hw_start()) return 0;
    if (!i2c_hw_write(SSD1306_I2C_ADDR) || !i2c_hw_write(0x40)) {
        i2c_hw_stop();
        return 0;
    }

    for (chunk = 0; chunk < 3 && col < TEXT_COLS; chunk++) {
        if (page == 0)      ch = get_top_row0_char(col);
        else if (page == 1) ch = get_top_row1_char(col);
        else                ch = get_bot_row7_char(col);

        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 95) ch = '?';

        for (k = 0; k < 5; k++) {
            if (!i2c_hw_write(font5x7[ch - 32][k])) {
                i2c_hw_stop();
                return 0;
            }
        }
        if (!i2c_hw_write(0x00)) {
            i2c_hw_stop();
            return 0;
        }
        col++;
    }

    if (col >= TEXT_COLS) {
        if (!i2c_hw_write(0x00) || !i2c_hw_write(0x00)) {
            i2c_hw_stop();
            return 0;
        }
    }

    i2c_hw_stop();
    return 1;
}

static int1 oled_draw_tape_slice(unsigned int8 page, unsigned int8 start_slot) {
    unsigned int8 s;
    unsigned int8 dx;
    unsigned int8 slot = start_slot;

    if (!oled_set_pos(page, slot * 8)) return 0;
    if (!i2c_hw_start()) return 0;
    if (!i2c_hw_write(SSD1306_I2C_ADDR) || !i2c_hw_write(0x40)) {
        i2c_hw_stop();
        return 0;
    }

    for (s = 0; s < 2 && slot < TAPE_COLS; s++) {
        for (dx = 0; dx < 8; dx++) {
            if (!i2c_hw_write(get_tape_graphic_col_byte(page, slot, dx))) {
                i2c_hw_stop();
                return 0;
            }
        }
        slot++;
    }

    i2c_hw_stop();
    return 1;
}

void process_oled(void) {
    unsigned int32 now_ms = sys_millis();

    if ((now_ms - oled_last_tick) >= 250) {
        oled_last_tick = now_ms;
        oled_dirty |= OLED_DIRTY_STATUS;
    }

    if (!g_oled_online || oled_dirty == 0) {
        return;
    }

    if (oled_scan_page <= 1 && !(oled_dirty & OLED_DIRTY_STATUS)) {
        oled_scan_page = 2;
        oled_scan_idx  = 0;
    }
    if (oled_scan_page >= 2 && oled_scan_page <= 6 && !(oled_dirty & OLED_DIRTY_TAPE)) {
        oled_scan_page = 7;
        oled_scan_idx  = 0;
    }

    if (oled_scan_page == 0 || oled_scan_page == 1 || oled_scan_page == 7) {
        if (!oled_draw_text_slice(oled_scan_page, oled_scan_idx)) {
            g_oled_online = 0;
            return;
        }
        oled_scan_idx += 3;
        if (oled_scan_idx >= TEXT_COLS) {
            oled_scan_idx = 0;
            oled_scan_page++;
        }
    } else {
        if (!oled_draw_tape_slice(oled_scan_page, oled_scan_idx)) {
            g_oled_online = 0;
            return;
        }
        oled_scan_idx += 2;
        if (oled_scan_idx >= TAPE_COLS) {
            oled_scan_idx = 0;
            oled_scan_page++;
        }
    }

    if (oled_scan_page >= 8) {
        oled_scan_page = 0;
        oled_scan_idx  = 0;
        oled_dirty     = 0;
    }
}
