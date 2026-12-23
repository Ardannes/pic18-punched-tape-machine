#include "registers.h"
#include "config.h"
#include "uart.h"
#include "eeprom_hlvd.h"
#include "font5x7.h"
#include "oled_ssd1306.h"
#include "tape_mech.h"
#include "cli.h"

#define CLI_LINE_MAX        52
#define CLI_TURNAROUND_MS   3   // CR+LF'nin LF bayti bitmeden TX baslatmamak icin 3 ms sessizlik
#define BIN_DETECT_MS       20  // Tek harf ('p','r','w','s','c','f') sonrasi 20 ms sessizlik = pc_to_tape.py

static char           cli_line[CLI_LINE_MAX + 1];
static unsigned int8  cli_pos          = 0;
static int1           cli_ready        = 0;
static int1           cli_discard      = 0;
static int1           cli_overflow_err = 0;

static unsigned int8  csv_rem_rows     = 0;
static unsigned int32 csv_last_ms      = 0;

// ITA2 (Baudot) FIGS Sembol -> 5-Bit Kod Tablosu (pc_to_tape.py ile Birebir Uyumlu)
#define FIGS_MAP_LEN  25
static const unsigned int8 figs_chars[FIGS_MAP_LEN] = {
    '-', '?', ':', '$', '3', '!', '&', 0x23, '8', 0x27,
    '(', ')', '.', ',', '9', '0', '1', '4', ';', '5',
    '7', '2', '/', '6', 0x22
};
static const unsigned int8 figs_codes[FIGS_MAP_LEN] = {
    24,  19,  14,  18,  16,  22,  11,   5,  12,  26,
    30,   9,   7,   6,   3,  13,  29,  10,  15,   1,
    28,  25,  23,  21,  17
};

static const unsigned int8 ltrs_chars[26] = {
    'A','B','C','D','E','F','G','H','I','J','K','L','M',
    'N','O','P','Q','R','S','T','U','V','W','X','Y','Z'
};
static const unsigned int8 ltrs_codes[26] = {
    24, 19, 14, 18, 16, 22, 11,  5, 12, 26, 30,  9,  7,
     6,  3, 13, 29, 10, 20,  1, 28, 15, 25, 23, 21, 17
};

// ============================================================================
// METIN VE TAM SAYI AYRISTIRMA YARDIMCILARI
// ============================================================================
static void str_upper_trim(char *s) {
    unsigned int8 i = 0;
    unsigned int8 len;
    while (s[i] != '\0') {
        if (s[i] >= 'a' && s[i] <= 'z') {
            s[i] = s[i] - 32;
        }
        i++;
    }
    len = i;
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[len - 1] = '\0';
        len--;
    }
}

static int1 str_eq(char *a, char *b) {
    unsigned int8 i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        if (a[i] != b[i]) return 0;
        i++;
    }
    return (a[i] == '\0' && b[i] == '\0');
}

static int1 str_starts(char *s, char *prefix) {
    unsigned int8 i = 0;
    while (prefix[i] != '\0') {
        if (s[i] != prefix[i]) return 0;
        i++;
    }
    return 1;
}

static int1 parse_s32_checked(char *str, signed int32 min_v, signed int32 max_v, signed int32 *out_v) {
    unsigned int8 i = 0;
    unsigned int8 digits = 0;
    int1 neg = 0;
    signed int32 acc = 0;

    while (str[i] == ' ' || str[i] == '\t') i++;
    if (str[i] == '-')      { neg = 1; i++; }
    else if (str[i] == '+') { i++; }

    while (str[i] >= '0' && str[i] <= '9') {
        acc = (acc * 10) + (signed int32)(str[i] - '0');
        digits++;
        if (digits > 7) return 0;
        i++;
    }
    while (str[i] == ' ' || str[i] == '\t') i++;
    if (digits == 0 || str[i] != '\0') return 0;

    if (neg) acc = -acc;
    if (acc < min_v || acc > max_v) return 0;
    *out_v = acc;
    return 1;
}

// ============================================================================
// DAHILI ITA2 (BAUDOT 5/3 CERCEVE) KODLAYICI (PUNCH <METIN> Komutu Icin)
// ============================================================================
static unsigned int8 build_ita2_frame(unsigned int8 code5, int1 sync_bit) {
    unsigned int8 ones = 0;
    unsigned int8 b;
    unsigned int8 frame;

    code5 &= 0x1F;
    for (b = 0; b < 5; b++) {
        if ((code5 >> b) & 1) ones++;
    }
    frame = code5;
    if (sync_bit)   frame |= 0x40;  // Bit 6: Blok Sync
    if (ones & 0x1) frame |= 0x80;  // Bit 7: Even Parity
    return frame;                   // Bit 5: Processed = 0 (delinirken 1 olur)
}

static unsigned int8 encode_text_to_frames(char *txt, unsigned int8 *out_frames, unsigned int8 max_frames, int1 start_in_figs) {
    unsigned int8 i = 0;
    unsigned int8 k;
    unsigned int8 cnt = 0;
    int1 cur_figs = start_in_figs;

    while (txt[i] != '\0') {
        unsigned int8 ch = (unsigned int8)txt[i];
        unsigned int8 code5 = 0;
        int1 found_ltr = 0;
        int1 found_fig = 0;

        if (ch >= 'a' && ch <= 'z') ch -= 32;

        if (ch == ' ') {
            if (cnt >= max_frames) return 0;
            out_frames[cnt] = build_ita2_frame(4, (cnt % TAPE_BLOCK_SIZE) == 0);
            cnt++;
            i++;
            continue;
        }

        for (k = 0; k < 26; k++) {
            if (ltrs_chars[k] == ch) {
                code5 = ltrs_codes[k];
                found_ltr = 1;
                break;
            }
        }

        if (found_ltr) {
            if (cur_figs) {
                if (cnt >= max_frames) return 0;
                out_frames[cnt] = build_ita2_frame(31, (cnt % TAPE_BLOCK_SIZE) == 0); // SHIFT_LTRS
                cnt++;
                cur_figs = 0;
            }
            if (cnt >= max_frames) return 0;
            out_frames[cnt] = build_ita2_frame(code5, (cnt % TAPE_BLOCK_SIZE) == 0);
            cnt++;
        } else {
            for (k = 0; k < FIGS_MAP_LEN; k++) {
                if (figs_chars[k] == ch) {
                    code5 = figs_codes[k];
                    found_fig = 1;
                    break;
                }
            }
            if (found_fig) {
                if (!cur_figs) {
                    if (cnt >= max_frames) return 0;
                    out_frames[cnt] = build_ita2_frame(27, (cnt % TAPE_BLOCK_SIZE) == 0); // SHIFT_FIGS
                    cnt++;
                    cur_figs = 1;
                }
                if (cnt >= max_frames) return 0;
                out_frames[cnt] = build_ita2_frame(code5, (cnt % TAPE_BLOCK_SIZE) == 0);
                cnt++;
            }
        }
        i++;
    }
    return cnt;
}

// ============================================================================
// DURUM, ACILIS BANNER VE YARDIM CIKTILARI
// ============================================================================
static void print_state_name(SystemState st) {
    switch (st) {
        case STATE_IDLE:      uart_puts("IDLE"); break;
        case STATE_PUNCHING:  uart_puts("PUNCH"); break;
        case STATE_READING:   uart_puts("READ"); break;
        case STATE_REWINDING: uart_puts("REWIND"); break;
        case STATE_SLEEP:     uart_puts("SLEEP"); break;
        case STATE_MOVING:    uart_puts("MOVE"); break;
        case STATE_SOLTEST:   uart_puts("SOLTEST"); break;
        case STATE_PAUSED:    uart_puts("PAUSED"); break;
        default:              uart_puts("IDLE"); break;
    }
}

void cli_print_boot_banner(int1 cfg_loaded_from_ee) {
    uart_puts("\r\n========================================================\r\n");
    uart_puts(" KOU MKT-308 PIC18 DELIKLI SERIT MAKINESI (64MHz FW-3.0)\r\n");
    uart_puts(" Mod: Hibrit (ASCII Terminal CLI + Baudot 5/3 Binary)\r\n");
    uart_puts(" [BOOT] CFG:");
    uart_puts(cfg_loaded_from_ee ? "EEPROM_OK" : "FABRIKA");
    uart_puts(" | OLED:");
    uart_puts(g_oled_online ? "OK(0x3C)" : "YOK");
    uart_puts(" | AN6:");
    uart_put_u16(get_ir_index_adc());
    uart_puts(" | SPR:");
    uart_send(read_ir_index() ? '1' : '0');
    uart_puts("\r\n Komut listesi icin 'HELP' yazin.\r\n");
    uart_puts("========================================================\r\n");
}

static void cli_print_status(void) {
    unsigned int8 ir8 = read_ir_data();
    uart_puts("+STATUS,MOD=");
    print_state_name(current_state);
    uart_puts(",AN6_RAW=");
    uart_put_u16(get_ir_index_raw_adc());
    uart_puts(",AN6_FILT=");
    uart_put_u16(get_ir_index_adc());
    uart_puts(",SPR=");
    uart_send(read_ir_index() ? '1' : '0');
    uart_puts(",IR=0x");
    uart_put_hex8(ir8);
    uart_send('(');
    uart_put_bin8(ir8);
    uart_puts("),STEPS=");
    uart_put_u16(g_cfg.steps_per_pitch);
    uart_puts(",SPD=");
    uart_put_u16(g_cfg.step_ms);
    uart_puts("ms,PLS=");
    uart_put_u16(g_cfg.pulse_ms);
    uart_puts("ms,STL=");
    uart_put_u16(g_cfg.settle_ms);
    uart_puts("ms,THR=");
    uart_put_u16(g_cfg.adc_thresh);
    uart_puts(",DIR=");
    uart_send(g_cfg.dir_invert ? '1' : '0');
    uart_puts(",INV=");
    uart_send(g_cfg.ir_active_high ? '0' : '1');
    uart_puts(",FLIP=");
    uart_send(g_cfg.oled_flip_180 ? '1' : '0');
    uart_puts(",SLP=");
    uart_put_u16(g_cfg.sleep_sec);
    uart_puts("s,Q_EE=");
    uart_put_u16(eeprom_queue_count());
    uart_puts(",BLK=");
    uart_put_u16(stat_blocks);
    uart_puts(",BYT=");
    uart_put_u16(stat_bytes);
    uart_puts(",ERR=");
    uart_put_u16(stat_errors);
    uart_puts(",MODE5=");
    uart_puts(g_tape_head_figs ? "FIGS" : "LTRS");
    uart_puts(",OLED=");
    uart_send(g_oled_online ? '1' : '0');
    uart_puts(",UP=");
    uart_put_u16(sys_seconds());
    uart_puts("s\r\n");
}

static void cli_print_help(void) {
    uart_puts("KOMUTLAR (Docklight CR/LF/CRLF ve Serial Monitor uyumlu):\r\n");
    uart_puts("  *IDN? | HELP | STATUS | READNOW | CSV <0..200> | CLEAR\r\n");
    uart_puts("  PAUSE | RESUME | STOP | SLEEP\r\n");
    uart_puts("  PUNCH <METIN>      : Metni ITA2 Baudot+Parite kodlayip tek tek deler (dolgusuz)\r\n");
    uart_puts("  PUNCHRAW <0..255>  : Tek satir 8-bit ham delik deseni + sprocket deler\r\n");
    uart_puts("  READ [1..255]      : Optik okuma (parametresiz: serit sonuna dek, N: N satir)\r\n");
    uart_puts("  REWIND [1..255]    : Ters sarma (parametresiz: serit basina dek, N: N satir)\r\n");
    uart_puts("  STEP <-2000..2000> : Step motor serbest yarim-adim ileri(+)/geri(-) jog\r\n");
    uart_puts("  PITCH [-20..20]    : Tam N satir (N x STEPS_PER_PITCH, varsayilan 1) kaydir\r\n");
    uart_puts("  SOL <1..9>         : Tekil solenoid vurusu (1..8=RD0..7, 9=RE0 Sprocket)\r\n");
    uart_puts("  SOLTEST            : 1'den 9'a tum solenoidleri sirayla tek tek test eder\r\n");
    uart_puts("  SET STEPS <50..1000> | SET SPEED <2..20>   | SET PULSE <10..200>\r\n");
    uart_puts("  SET SETTLE <10..200> | SET THRESH <100..1015> | SET SLEEP <0..240>\r\n");
    uart_puts("  SET DIR <0|1> | SET INV <0|1> (1=LOW_DELIK) | SET FLIP <0|1> | SET VERBOSE <0|1>\r\n");
    uart_puts("  SAVE | LOAD | FACTORY  (pc_to_tape.py tek-harf p/r/w/s/c/f otomatik calisir)\r\n");
}

void cli_stop_streams(void) {
    csv_rem_rows = 0;
}

int1 cli_is_streaming_csv(void) {
    return (csv_rem_rows > 0) ? 1 : 0;
}

// ============================================================================
// KOMUT SATIRI CALISTIRICISI
// ============================================================================
static void cli_execute_line(char *raw_line) {
    char upper[CLI_LINE_MAX + 1];
    unsigned int8 start = 0;
    unsigned int8 i = 0;
    signed int32 val;

    while (raw_line[start] == ' ' || raw_line[start] == '\t') start++;
    if (raw_line[start] == '\0') return;

    while (raw_line[start + i] != '\0' && i < CLI_LINE_MAX) {
        upper[i] = raw_line[start + i];
        i++;
    }
    upper[i] = '\0';
    str_upper_trim(upper);

    if (str_eq(upper, "*IDN?")) {
        uart_puts("KOU-MKT308,PIC18-PUNCHED-TAPE-MACHINE,PIC18F46K22,64MHZ,FW-3.0\r\n");
    } else if (str_eq(upper, "HELP") || str_eq(upper, "?")) {
        cli_print_help();
    } else if (str_eq(upper, "STATUS")) {
        cli_print_status();
    } else if (str_eq(upper, "PAUSE")) {
        if (current_state == STATE_PAUSED) {
            uart_puts("+OK,ZATEN_DURAKLATILMIS\r\n");
        } else if (tape_pause_job()) {
            uart_puts("+OK,DURAKLATILDI,ONCEKI_MOD=");
            print_state_name(tape_get_paused_prev_state());
            uart_crlf();
        } else {
            uart_puts("!ERR,DURAKLATILACAK_AKTIF_IS_YOK\r\n");
        }
    } else if (str_eq(upper, "RESUME")) {
        if (tape_resume_job()) {
            uart_puts("+OK,DEVAM_EDIYOR,MOD=");
            print_state_name(current_state);
            uart_crlf();
        } else {
            uart_puts("!ERR,SISTEM_DURAKLATILMIS_DEGIL\r\n");
        }
    } else if (str_eq(upper, "STOP") || str_eq(upper, "ABORT") || str_eq(upper, "S")) {
        csv_rem_rows = 0;
        stop_all_operations(1);
        uart_puts("+OK,DURDURULDU_VE_KUYRUK_TEMIZLENDI\r\n");
    } else if (str_eq(upper, "CLEAR") || str_eq(upper, "C")) {
        oled_clear_log();
        save_counters_and_figs();
        uart_puts("+OK,EKRAN_VE_SAYACLAR_SIFIRLANDI (Mod=LTRS)\r\n");
    } else if (str_eq(upper, "READNOW")) {
        unsigned int8 d8 = read_ir_data();
        uart_puts("[READNOW] D7..D0=");
        uart_put_bin8(d8);
        uart_puts(" (0x");
        uart_put_hex8(d8);
        uart_puts(") RAW_PB=0x");
        uart_put_hex8(PORTB);
        uart_puts(" | AN6_RAW=");
        uart_put_u16(get_ir_index_raw_adc());
        uart_puts(" AN6_FILT=");
        uart_put_u16(get_ir_index_adc());
        uart_puts(" THR=");
        uart_put_u16(g_cfg.adc_thresh);
        uart_puts(" SPR=");
        uart_send(read_ir_index() ? '1' : '0');
        uart_crlf();
    } else if (str_starts(upper, "CSV ")) {
        if (parse_s32_checked(&upper[4], 0, 200, &val)) {
            csv_rem_rows = (unsigned int8)val;
            csv_last_ms  = sys_millis();
            if (csv_rem_rows > 0) {
                uart_puts("ms,an6_raw,an6_filt,spr,ir_hex,ir_bin\r\n");
            } else {
                uart_puts("+OK,CSV_DURDURULDU\r\n");
            }
        } else {
            uart_puts("!ERR,CSV_ARALIK_DISI (0..200)\r\n");
        }
    } else if (str_starts(upper, "PUNCH ")) {
        unsigned int8 frames[64];
        unsigned int8 cnt;
        unsigned int8 k;
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL (Once STOP gonderin)\r\n");
            return;
        }
        // Kagittaki son fiziksel Baudot modundan (g_tape_head_figs: 0=LTRS, 1=FIGS) basla!
        // Boylece sayi sonrasi harf geldiginde otomatik SHIFT_LTRS ('^', 31) basilir.
        cnt = encode_text_to_frames(&raw_line[start + 6], frames, 64, g_tape_head_figs ? 1 : 0);
        if (cnt == 0) {
            uart_puts("!ERR,GECERSIZ_VEYA_COK_UZUN_METIN (Max 64 Baudot cerceve)\r\n");
            return;
        }
        if ((eeprom_queue_count() + cnt) >= 950) {
            uart_puts("!ERR,EEPROM_KUYRUGU_DOLU\r\n");
            return;
        }
        for (k = 0; k < cnt; k++) {
            tape_enqueue_eeprom_byte(frames[k]);
        }
        uart_puts("+OK,PUNCH_BASLADI,BAUDOT_SATIR=");
        uart_put_u16(cnt);
        uart_crlf();
        tape_start_cli_punch_job(cnt);
    } else if (str_starts(upper, "PUNCHRAW ") || str_starts(upper, "PUNCHBYTE ")) {
        unsigned int8 off = str_starts(upper, "PUNCHBYTE ") ? 10 : 9;
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        if (parse_s32_checked(&upper[off], 0, 255, &val)) {
            uart_puts("+OK,PUNCHRAW_BASLADI,HEX=0x");
            uart_put_hex8((unsigned int8)val);
            uart_crlf();
            tape_start_raw_punch((unsigned int8)val);
        } else {
            uart_puts("!ERR,DEGER_0_255_OLMALI\r\n");
        }
    } else if (str_eq(upper, "READ") || str_eq(upper, "R")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        uart_puts("+OK,OKUMA_BASLADI (Durdurmak icin STOP)\r\n");
        tape_start_read(0, 0);
    } else if (str_starts(upper, "READ ")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        if (parse_s32_checked(&upper[5], 1, 255, &val)) {
            uart_puts("+OK,OKUMA_BASLADI,HEDEF=");
            uart_put_u16((unsigned int16)val);
            uart_crlf();
            tape_start_read((unsigned int16)val, 0);
        } else {
            uart_puts("!ERR,READ_ARALIK_DISI (1..255)\r\n");
        }
    } else if (str_eq(upper, "REWIND") || str_eq(upper, "W")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        uart_puts("+OK,REWIND_BASLADI (Durdurmak icin STOP)\r\n");
        tape_start_rewind(0, 1);
    } else if (str_starts(upper, "REWIND ")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        if (parse_s32_checked(&upper[7], 1, 255, &val)) {
            uart_puts("+OK,REWIND_BASLADI,HEDEF=");
            uart_put_u16((unsigned int16)val);
            uart_crlf();
            tape_start_rewind((unsigned int16)val, 1);
        } else {
            uart_puts("!ERR,REWIND_ARALIK_DISI (1..255)\r\n");
        }
    } else if (str_starts(upper, "STEP ")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        if (parse_s32_checked(&upper[5], -2000, 2000, &val) && val != 0) {
            uart_puts("+OK,STEP_BASLADI,ADIM=");
            uart_put_s32(val);
            uart_crlf();
            tape_start_manual_steps(val);
        } else {
            uart_puts("!ERR,STEP_ARALIK_DISI (-2000..2000, 0 haric)\r\n");
        }
    } else if (str_eq(upper, "PITCH")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        uart_puts("+OK,PITCH_1_SATIR,ADIM=");
        uart_put_u16(g_cfg.steps_per_pitch);
        uart_crlf();
        tape_start_manual_steps((signed int32)g_cfg.steps_per_pitch);
    } else if (str_starts(upper, "PITCH ")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        if (parse_s32_checked(&upper[6], -20, 20, &val) && val != 0) {
            signed int32 total_st = val * (signed int32)g_cfg.steps_per_pitch;
            uart_puts("+OK,PITCH_HAREKET,SATIR=");
            uart_put_s32(val);
            uart_puts(",ADIM=");
            uart_put_s32(total_st);
            uart_crlf();
            tape_start_manual_steps(total_st);
        } else {
            uart_puts("!ERR,PITCH_ARALIK_DISI (-20..20, 0 haric)\r\n");
        }
    } else if (str_starts(upper, "SOL ")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        if (parse_s32_checked(&upper[4], 1, 9, &val)) {
            tape_fire_single_solenoid((unsigned int8)val);
        } else {
            uart_puts("!ERR,SOL_KANAL_1_9_OLMALI (1..8=RD0..7, 9=RE0)\r\n");
        }
    } else if (str_eq(upper, "SOLTEST") || str_eq(upper, "LEDTEST")) {
        if (current_state != STATE_IDLE) {
            uart_puts("!ERR,SISTEM_MESGUL\r\n");
            return;
        }
        uart_puts("+OK,SOLTEST_BASLADI (9 Kanal tek tek atesleniyor)\r\n");
        tape_start_solenoid_test();
    } else if (str_starts(upper, "SET STEPS ")) {
        if (parse_s32_checked(&upper[10], MIN_STEPS_PER_PITCH, MAX_STEPS_PER_PITCH, &val)) {
            g_cfg.steps_per_pitch = (unsigned int16)val;
            uart_puts("+OK,STEPS_PER_PITCH=");
            uart_put_u16(g_cfg.steps_per_pitch);
            uart_puts(" (Kalici icin SAVE)\r\n");
        } else {
            uart_puts("!ERR,STEPS_ARALIK_DISI (50..1000)\r\n");
        }
    } else if (str_starts(upper, "SET SPEED ")) {
        if (parse_s32_checked(&upper[10], MIN_STEP_MS, MAX_STEP_MS, &val)) {
            g_cfg.step_ms = (unsigned int8)val;
            uart_puts("+OK,STEP_SPEED=");
            uart_put_u16(g_cfg.step_ms);
            uart_puts("ms (Kalici icin SAVE)\r\n");
        } else {
            uart_puts("!ERR,SPEED_ARALIK_DISI (2..20 ms)\r\n");
        }
    } else if (str_starts(upper, "SET PULSE ")) {
        if (parse_s32_checked(&upper[10], MIN_PULSE_MS, MAX_PULSE_MS, &val)) {
            g_cfg.pulse_ms = (unsigned int8)val;
            uart_puts("+OK,SOL_PULSE=");
            uart_put_u16(g_cfg.pulse_ms);
            uart_puts("ms (Kalici icin SAVE)\r\n");
        } else {
            uart_puts("!ERR,PULSE_ARALIK_DISI (10..200 ms)\r\n");
        }
    } else if (str_starts(upper, "SET SETTLE ")) {
        if (parse_s32_checked(&upper[11], MIN_SETTLE_MS, MAX_SETTLE_MS, &val)) {
            g_cfg.settle_ms = (unsigned int8)val;
            uart_puts("+OK,SOL_SETTLE=");
            uart_put_u16(g_cfg.settle_ms);
            uart_puts("ms (Kalici icin SAVE)\r\n");
        } else {
            uart_puts("!ERR,SETTLE_ARALIK_DISI (10..200 ms)\r\n");
        }
    } else if (str_starts(upper, "SET THRESH ")) {
        if (parse_s32_checked(&upper[11], MIN_ADC_THRESH, MAX_ADC_THRESH, &val)) {
            g_cfg.adc_thresh = (unsigned int16)val;
            refresh_sprocket_state();
            oled_mark_dirty(OLED_DIRTY_STATUS);
            uart_puts("+OK,ADC_THRESH=");
            uart_put_u16(g_cfg.adc_thresh);
            uart_puts(" (Kalici icin SAVE)\r\n");
        } else {
            uart_puts("!ERR,THRESH_ARALIK_DISI (100..1015)\r\n");
        }
    } else if (str_starts(upper, "SET DIR ")) {
        if (parse_s32_checked(&upper[8], 0, 1, &val)) {
            g_cfg.dir_invert = (val == 1) ? 1 : 0;
            uart_puts("+OK,DIR_INVERT=");
            uart_send(g_cfg.dir_invert ? '1' : '0');
            uart_crlf();
        } else {
            uart_puts("!ERR,0_VEYA_1_OLMALI\r\n");
        }
    } else if (str_starts(upper, "SET INV ")) {
        if (parse_s32_checked(&upper[8], 0, 1, &val)) {
            // INV=1 -> PCB standart 10k pull-up (LOW=Delik -> ir_active_high=0)
            g_cfg.ir_active_high = (val == 1) ? 0 : 1;
            refresh_sprocket_state();
            oled_mark_dirty(OLED_DIRTY_STATUS);
            uart_puts("+OK,OPT_INVERT=");
            uart_send((val == 1) ? '1' : '0');
            uart_puts(val == 1 ? " (LOW=DELIK)\r\n" : " (HIGH=DELIK)\r\n");
        } else {
            uart_puts("!ERR,0_VEYA_1_OLMALI\r\n");
        }
    } else if (str_starts(upper, "SET FLIP ")) {
        if (parse_s32_checked(&upper[9], 0, 1, &val)) {
            g_cfg.oled_flip_180 = (val == 1) ? 1 : 0;
            oled_apply_flip(g_cfg.oled_flip_180);
            uart_puts("+OK,OLED_FLIP=");
            uart_send(g_cfg.oled_flip_180 ? '1' : '0');
            uart_crlf();
        } else {
            uart_puts("!ERR,0_VEYA_1_OLMALI\r\n");
        }
    } else if (str_starts(upper, "SET VERBOSE ")) {
        if (parse_s32_checked(&upper[12], 0, 1, &val)) {
            g_cfg.verbose_cli = (val == 1) ? 1 : 0;
            uart_puts("+OK,VERBOSE=");
            uart_send(g_cfg.verbose_cli ? '1' : '0');
            uart_crlf();
        } else {
            uart_puts("!ERR,0_VEYA_1_OLMALI\r\n");
        }
    } else if (str_starts(upper, "SET SLEEP ")) {
        if (parse_s32_checked(&upper[10], 0, 240, &val)) {
            g_cfg.sleep_sec = (unsigned int8)val;
            uart_puts("+OK,SLEEP_SEC=");
            uart_put_u16(g_cfg.sleep_sec);
            uart_puts(val == 0 ? "s (Otomatik uyku KAPALI)\r\n" : "s\r\n");
        } else {
            uart_puts("!ERR,SLEEP_ARALIK_DISI (0..240 sn)\r\n");
        }
    } else if (str_eq(upper, "SAVE")) {
        config_save_eeprom();
        uart_puts("+OK,AYARLAR_EEPROMA_KAYDEDILDI,YAZMA_SAYISI=");
        uart_put_u16(g_ee_write_cnt);
        uart_crlf();
    } else if (str_eq(upper, "LOAD")) {
        int1 ok = config_load_eeprom();
        refresh_sprocket_state();
        oled_apply_flip(g_cfg.oled_flip_180);
        uart_puts(ok ? "+OK,AYARLAR_YUKLENDI\r\n" : "+OK,FABRIKA_AYARLARI_YUKLENDI\r\n");
    } else if (str_eq(upper, "FACTORY")) {
        config_set_defaults();
        config_save_eeprom();
        refresh_sprocket_state();
        oled_apply_flip(g_cfg.oled_flip_180);
        uart_puts("+OK,FABRIKA_AYARLARINA_DONULDU\r\n");
    } else if (str_eq(upper, "SLEEP")) {
        if (current_state == STATE_IDLE) {
            csv_rem_rows = 0;
            uart_puts("[SLEEP] Uyku moduna geciliyor (UART komutu gelince uyanir)...\r\n");
            request_immediate_sleep();
        } else {
            uart_puts("!ERR,SLEEP_ICIN_ONCE_STOP_GONDERIN\r\n");
        }
    } else {
        uart_puts("!ERR,TANIMSIZ_KOMUT:'");
        uart_puts(upper);
        uart_puts("' (Yardim: HELP)\r\n");
    }
}

// ============================================================================
// ANA DONGU CLI VE CSV AKIS GOREVI (Sifir Bloklama!)
// ============================================================================
void cli_task(void) {
    unsigned int32 now_ms;

    // 1. Canli CSV Sensor Akisi (50 ms periyotlu)
    if (csv_rem_rows > 0 && !g_binary_mode) {
        now_ms = sys_millis();
        if ((now_ms - csv_last_ms) >= 50) {
            unsigned int8 ir8 = read_ir_data();
            csv_last_ms = now_ms;
            uart_put_u32(now_ms);
            uart_send(',');
            uart_put_u16(get_ir_index_raw_adc());
            uart_send(',');
            uart_put_u16(get_ir_index_adc());
            uart_send(',');
            uart_send(read_ir_index() ? '1' : '0');
            uart_puts(",0x");
            uart_put_hex8(ir8);
            uart_send(',');
            uart_put_bin8(ir8);
            uart_crlf();
            csv_rem_rows--;
        }
    }

    if (g_binary_mode) {
        return;
    }

    // 2. Gelen ASCII RX karakterlerini topla
    while (uart_has_data()) {
        unsigned int8 ch = uart_pop_byte();

        if (cli_ready) {
            // CR+LF'nin pesinden gelen LF/CR baytini sessizce yut;
            // baska bir komutun ilk harfi geldiyse bekleyen komutu hemen calistir!
            if (ch == '\r' || ch == '\n') {
                continue;
            }
            if (cli_overflow_err) {
                cli_overflow_err = 0;
                uart_puts("!ERR,KOMUT_COK_UZUN\r\n");
            } else {
                cli_execute_line(cli_line);
            }
            cli_pos   = 0;
            cli_ready = 0;
            if (g_binary_mode) return;
        }

        if (ch == '\r' || ch == '\n') {
            if (cli_discard) {
                cli_discard      = 0;
                cli_pos          = 0;
                cli_overflow_err = 1;
                cli_ready        = 1;
            } else if (cli_pos > 0) {
                cli_line[cli_pos] = '\0';
                cli_ready         = 1;
            }
        } else if (ch == 0x08 || ch == 0x7F) {
            // Klavye Backspace / Delete destegi
            if (!cli_discard && cli_pos > 0) {
                cli_pos--;
            }
        } else if (ch >= 0x20 && ch <= 0x7E) {
            if (!cli_discard) {
                if (cli_pos < CLI_LINE_MAX) {
                    cli_line[cli_pos++] = (char)ch;
                } else {
                    cli_discard = 1;
                }
            }
        }
    }

    now_ms = sys_millis();

    // 3. Satir sonu alindiysa Docklight CR+LF cakismasini onlemek icin 3 ms RX sessizligi bekle
    if (cli_ready && ((now_ms - uart_last_rx_millis()) >= CLI_TURNAROUND_MS)) {
        cli_ready = 0;
        cli_pos   = 0;
        if (cli_overflow_err) {
            cli_overflow_err = 0;
            uart_puts("!ERR,KOMUT_COK_UZUN\r\n");
        } else {
            cli_execute_line(cli_line);
        }
        return;
    }

    // 4. pc_to_tape.py uyumlulugu: Satir sonu olmadan tek basina gonderilen kucuk harf
    //    'p', 'r', 'w', 's', 'c', 'f' ardindan 20 ms baska bayt gelmezse binary komut calistir!
    if (!cli_ready && !cli_discard && cli_pos == 1) {
        char c0 = cli_line[0];
        if (c0 == 'p' || c0 == 'r' || c0 == 'w' || c0 == 's' || c0 == 'c' || c0 == 'f') {
            if ((now_ms - uart_last_rx_millis()) >= BIN_DETECT_MS) {
                cli_pos     = 0;
                pending_cmd = (unsigned int8)c0;
            }
        }
    }
}
