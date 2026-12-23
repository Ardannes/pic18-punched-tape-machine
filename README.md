# PIC18 Punched Tape Machine (64 MHz PCB — FW 3.0 Hibrit CLI + Baudot)

PIC18F46K22 mikrodenetleyicisi tabanlı, 8 veri + 1 indeks kanallı (5/3 ITA2 Baudot formatı) delikli şerit zımbalama, IR fototransistör ile okuma, ters sarma ve **yatay SSD1306 (128×64) akan şerit OLED göstergeli** kontrol sistemi.

**FW 3.0 Hibrit UART Mimarisi:** Hem Arduino Serial Monitor / Docklight üzerinden tam hakimiyet veren **ASCII Komut Satırı (CLI)** (`CR`, `LF` ve `CR+LF` çakışma korumalı) hem de `pc_to_tape.py` için **5/3 Baudot Binary Akış** protokolü aynı yazılımda birlikte çalışır.

---

## 📌 UART Terminal (CLI) Komut Özeti (`9600 8N1`)

| Komut | İşlev |
|---|---|
| `*IDN?` / `HELP` / `STATUS` | Cihaz kimliği, komut yardımı ve tüm sensör/kalibrasyon/sayaç röntgeni |
| `READNOW` / `CSV <0..200>` | 8-bit optik veri (`BIN` + `HEX`) ve `AN6` sprocket anlık okuma / 50 ms canlı CSV akışı |
| `PUNCH <METIN>` | ASCII metni PIC içinde otomatik **ITA2 Baudot + Even Parity** kodlayıp **32B dolgu eklemeden** tek tek deler |
| `PUNCHRAW <0..255>` | Tek satır 8-bit ham delik deseni + 9. kanal sprocket deler |
| `READ [1..255]` | Optik okuma (`READ`: şerit sonuna kadar, `READ N`: tam `N` satır okuyup durur) |
| `REWIND [1..255]` | Ters sarma (`REWIND`: şerit başına kadar, `REWIND N`: tam `N` delik geri sarar) |
| `STEP <-2000..2000>` | Step motoru serbest yarım-adım ileri (`+`) veya geri (`-`) sürer |
| `PITCH [-20..20]` | Kağıdı tam `N` satır (`N × STEPS_PER_PITCH`, varsayılan `1` satır = `2.54 mm`) kaydırır |
| `SOL <1..9>` / `SOLTEST` | Tek bir solenoidi (`1..8` = `RD0..7`, `9` = `RE0`) veya 1'den 9'a tümünü sırayla ateşler |
| `STOP` / `CLEAR` / `SLEEP` | Tüm mekanizmayı anında durdurur / OLED & sayaçları sıfırlar / Uyku moduna alır |
| `SET STEPS <50..1000>` | 1 satır (`2.54 mm`) başına yarım-adım kalibrasyonu (varsayılan `341`) |
| `SET SPEED <2..20>` | Step motor yarım-adım periyodu (`ms`, varsayılan `3`) |
| `SET PULSE <10..200>` | Tekil solenoid darbe süresi (`ms`, varsayılan `45`) |
| `SET SETTLE <10..200>` | Tekil solenoidler arası iğne geri çekilme süresi (`ms`, varsayılan `25`) |
| `SET THRESH <100..950>` | `RE1/AN6` optik sprocket ADC eşiği (varsayılan `450`) |
| `SET DIR <0\|1>` / `SET INV <0\|1>` | Motor yönü tersleme / Optik polarite (`1` = PCB standart `LOW=Delik`) |
| `SET FLIP <0\|1>` | Yatay SSD1306 OLED ekran yönünü canlı olarak `180°` çevirir |
| `SET SLEEP <0..240>` | Otomatik uyku süresi (`sn`, `0` = masaüstü kalibrasyonda otomatik uyku kapalı) |
| `SAVE` / `LOAD` / `FACTORY` | Kalibrasyonu CRC korumalı olarak EEPROM'a kaydeder / yükler / sıfırlar |
