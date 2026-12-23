#ifndef CLI_H
#define CLI_H

// ============================================================================
// HIBRIT ASCII KOMUT SATIRI (CLI), DAHILI BAUDOT KODLAYICI VE CSV AKIS MODULU
// - Docklight CR+LF (0D 0A) cakisma onleyici 3 ms RX sessizlik korumasi
// - Klavye Backspace (0x08 / 0x7F) destegi
// - pc_to_tape.py tek-bayt ('p','r','w','s','c','f') 20 ms otomatik algilama
// ============================================================================
void cli_print_boot_banner(int1 cfg_loaded_from_ee);
void cli_stop_streams(void);
int1 cli_is_streaming_csv(void);
void cli_task(void);

#endif // CLI_H
