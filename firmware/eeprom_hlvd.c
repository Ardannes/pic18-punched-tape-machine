#include "registers.h"
#include "config.h"
#include "eeprom_hlvd.h"

// ==========================================
// EEPROM İŞARETÇİLERİ
// ==========================================
unsigned int16 eeprom_head = EEPROM_DATA_START;
unsigned int16 eeprom_tail = EEPROM_DATA_START;

unsigned int8 eeprom_read_custom(unsigned int16 address) {
    EEADR  = (address & 0xFF);
    EEADRH = (address >> 8) & 0xFF;
    EEPGD  = 0;
    CFGS   = 0;
    RD     = 1;
    return EEDATA;
}

void eeprom_write_custom(unsigned int16 address, unsigned int8 data) {
    unsigned int8 gie_status;

    EEADR  = (address & 0xFF);
    EEADRH = (address >> 8) & 0xFF;
    EEDATA = data;
    EEPGD  = 0;
    CFGS   = 0;
    WREN   = 1;

    gie_status = GIE;
    GIE    = 0;
    EECON2 = 0x55;
    EECON2 = 0xAA;
    WR     = 1;
    GIE    = gie_status;

    while (WR) clear_wdt_custom();
    WREN   = 0;
}

// Wear Leveling: Sadece durdurma, uyku ve ani güç kesintisinde çağrılır
void save_pointers(void) {
    eeprom_write_custom(EEPROM_ADDR_STATE,  (unsigned int8)current_state);
    eeprom_write_custom(EEPROM_ADDR_HEAD_L, eeprom_head & 0xFF);
    eeprom_write_custom(EEPROM_ADDR_HEAD_H, (eeprom_head >> 8) & 0xFF);
    eeprom_write_custom(EEPROM_ADDR_TAIL_L, eeprom_tail & 0xFF);
    eeprom_write_custom(EEPROM_ADDR_TAIL_H, (eeprom_tail >> 8) & 0xFF);
}

void load_state_and_sync(void) {
    unsigned int8 state_val = eeprom_read_custom(EEPROM_ADDR_STATE);
    unsigned int8 hl, hh, tl, th;

    if (state_val <= STATE_SLEEP) current_state = (SystemState)state_val;
    else current_state = STATE_IDLE;
    if (current_state == STATE_SLEEP) current_state = STATE_IDLE;

    hl = eeprom_read_custom(EEPROM_ADDR_HEAD_L);
    hh = eeprom_read_custom(EEPROM_ADDR_HEAD_H);
    if (hl != 0xFF || hh != 0xFF) eeprom_head = ((unsigned int16)hh << 8) | hl;
    else eeprom_head = EEPROM_DATA_START;
    if (eeprom_head < EEPROM_DATA_START || eeprom_head > EEPROM_DATA_END) {
        eeprom_head = EEPROM_DATA_START;
    }

    tl = eeprom_read_custom(EEPROM_ADDR_TAIL_L);
    th = eeprom_read_custom(EEPROM_ADDR_TAIL_H);
    if (tl != 0xFF || th != 0xFF) eeprom_tail = ((unsigned int16)th << 8) | tl;
    else eeprom_tail = EEPROM_DATA_START;
    if (eeprom_tail < EEPROM_DATA_START || eeprom_tail > EEPROM_DATA_END) {
        eeprom_tail = EEPROM_DATA_START;
    }

    // Güç kesintisi sonrası geriye dönük sınırlı SYNC (Bit 6) taraması
    if (current_state == STATE_PUNCHING || current_state == STATE_IDLE) {
        unsigned int16 scan_ptr = eeprom_tail;
        unsigned int8 search_limit = TAPE_BLOCK_SIZE;
        while (search_limit > 0) {
            if (eeprom_read_custom(scan_ptr) & (1 << 6)) {
                eeprom_tail = scan_ptr;
                break;
            }
            if (scan_ptr == EEPROM_DATA_START) scan_ptr = EEPROM_DATA_END;
            else scan_ptr--;
            if (scan_ptr == eeprom_head) break;
            search_limit--;
        }
    }
}

void hlvd_init(void) {
    // ~4.1V düşük voltaj tetikleme seviyesi (18F46K22.h: LVD_41 = 0x1C)
    HLVDCON = 0x1C;
    HLVDEN  = 1;
    while (!IRVST) clear_wdt_custom();
    HLVDIF  = 0;
}

// ==========================================
// YÜKSEK/DÜŞÜK VOLTAJ KESMESİ (HLVD ISR)
// ==========================================
#INT_HLVD
void hlvd_isr(void) {
    HLVDIF    = 0;
    LATD      = 0x00;               // 8 veri solenoidini anında kes
    INDEX_SOL = 0;                  // 9. indeks solenoidini anında kes
    LATC     &= STEPPER_KEEP_MASK;  // Step motor fazlarını kes
    save_pointers();                // Kalan kapasitör enerjisiyle durumu yedekle
    while (1) clear_wdt_custom();
}
