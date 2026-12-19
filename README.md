# PIC18 Punched Tape Machine

PIC18F46K22 mikrodenetleyicisi tabanlı, 8 veri + 1 indeks kanallı (5/3 formatı) delikli şerit (punched tape) zımbalama, IR fototransistör ile okuma, ters sarma ve dikey SSD1309 OLED göstergeli kontrol sistemi.

Sistem, CCS C yerleşik kütüphaneleri yerine doğrudan `#byte` ve `#bit` direktifleriyle register seviyesinde (bare-metal) kontrol edilmektedir. İlk aşamada tüm kontrol (zımbalama, okuma, ters sarma, durdurma, temizleme) UART üzerinden PC ile yapılır; ileride eklenecek fiziksel butonlar için `PORTA` rezerve edilmiştir.

---

## 📌 Özellikler

- **Mikrodenetleyici:** Microchip PIC18F46K22 (16 MHz Dahili Osilatör, `MCLR` aktif)
- **Register Tabanlı Kontrol:** `#byte` / `#bit` ile doğrudan SFR (Special Function Register) yönetimi (EUSART1, MSSP1 I2C, Timer0, EEPROM, HLVD)
- **Aktüatör & Mekanizma:**
  - **8x Veri Zımba Solenoidi:** PORTD (`RD0–RD7`)
  - **9. İndeks (Sprocket) Zımba Solenoidi:** PORTE (`RE0`)
  - **4-Fazlı Step Motor Sürücüsü:** PORTC (`RC0, RC1, RC2, RC5`) — I2C (`RC3/RC4`) ve UART (`RC6/RC7`) pinleri maskeleme ile korunur
  - **Trapezoidal Hız Rampası:** Şeridin yırtılmasını önleyen ivmeli ileri/geri hareket profili
  - **Mekanik Yerleşme Süresi (Flyback Settling):** 9 solenoid enerjisi kesildikten sonra zımbaların kağıttan tamamen çıkması için 20 ms bekleme
- **Optik Okuma (IR Fototransistör):**
  - **8-Bit Veri Okuma:** PORTB (`RB0–RB7`), delik = `HIGH (1)` olacak şekilde tek baytlık paralel okuma
  - **9. İndeks Okuma (Strobe):** PORTE (`RE2`), yükselen kenar (`0 -> 1`) hizalama tetiklemesi
- **Dikey (Portrait) OLED Ekran — SSD1309 (128×64, I2C):**
  - **I2C Bağlantısı:** `RC3 (SCL1)` / `RC4 (SDA1)`, 400 kHz donanımsal MSSP1, adres `SA0=GND` için 7-bit `0x3C` (`0b0111100`), 8-bit yazma baytı `0x78`
  - **Ortadan Bölünmüş Dikey Düzen (64×128):**
    - **Sol Yarı (`Pages 0..3`):** Cihaz modu (`IDLE`, `PNCH`, `READ`, `RWND`, `SLP`), blok/bayt/hata sayaçları, RAM tampon doluluğu, canlı indeks sensörü (`IDX`) ve akış durumu
    - **Sağ Yarı (`Pages 4..7`):** Zımbalanan veya okunan karakterlerin çözülmüş ASCII karşılığı ve hex değeriyle birlikte dikey olarak akan canlı şerit görünümü
  - **Non-Blocking Yenileme:** Her döngüde yalnızca tek bir 8-baytlık hücre (~0.28 ms) gönderilerek gerçek zamanlı motor ve UART zamanlaması korunur
- **Protokol, Kodlama ve Kontrol:**
  - **ITA2 (Baudot / Murray) 5-Bit Kodlama:** Python aracı yazılımı ile çift modlu (`LTRS`/`FIGS`) kodlama ve çözme
  - **3-Bit Stratejik Çerçeve:**
    - **Bit 7 (Parity):** Alt 5 bit üzerinden çift eşlik (Even Parity) hata tespiti
    - **Bit 6 (Sync):** Her 32 baytlık bloğun ilk baytında senkronizasyon işareti
    - **Bit 5 (Processed):** İşlem bayrağı (PC -> PIC veri akışında `0`; şeride işlendiğinde `1`)
  - **Çakışmasız UART Komut Katmanı (`Bit 5 = 1`):**
    - `'p'` (`0x70`): Zımbalama hazır / onay
    - `'r'` (`0x72`): IR okuma modunu başlat
    - `'w'` (`0x77`): Bandı ters sar (Rewind)
    - `'s'` (`0x73`): Tüm mekanizmayı anında durdur (Stop)
    - `'c'` (`0x63`): OLED akışını ve sayaçları sıfırla
  - **Akış Kontrolü & Hata Kurtarma:** XON/XOFF, 32 baytlık blok ACK (`'A'`) / NACK (`'E'`) ve parite hatasında sınırlı (max 32 bayt) EEPROM rollback
- **Güvenilirlik & Güç Yönetimi:**
  - **Timer0:** 1 ms gerçek zamanlı sistem tiki (`system_tick`)
  - **Watchdog Timer (WDT) & Sleep Modu:** 10 sn boşta kalındığında OLED ve MCU uykuya geçer; UART RX (`WUE`) ile otomatik uyanır
  - **HLVD Güç Kesintisi Koruması:** ~4.1V (`0x1C` / `LVD_41`) eşiğinde solenoid/motor kesilir ve EEPROM işaretçileri son anda yedeklenir

---

## 📂 Proje Yapısı

```text
.
├── firmware/
│   ├── punched_tape.c    # Ana giriş noktası (main, system_init, Timer0 ISR, ana döngü)
│   ├── registers.h       # PIC18F46K22 #byte / #bit SFR register tanımlamaları
│   ├── config.h          # Donanım ayar makroları, sabitler, enum'lar ve global prototipler
│   ├── font5x7.h         # ROM 5x7 dikey (portrait) font ve ITA2 Baudot ASCII tabloları
│   ├── uart.h / uart.c   # EUSART1 (9600 baud), ring buffer, XON/XOFF ve #INT_RDA kesmesi
│   ├── eeprom_hlvd.h/.c  # EEPROM okuma/yazma, SYNC kurtarma ve #INT_HLVD kesmesi
│   ├── oled_ssd1309.h/.c # Donanımsal MSSP1 I2C ve non-blocking dikey SSD1309 OLED sürücüsü
│   └── tape_mech.h/.c    # Step motor rampası, 9 solenoid, IR okuma, ters sarma ve durum makineleri
├── pc_to_tape.py         # PC kontrol aracı (Zımbalama, canlı IR okuma, ters sarma, durdurma)
├── fyi.md                # Mühendislik risk analizi ve fiziksel/yazılımsal kontrol listesi
└── README.md             # Proje dokümantasyonu
```

---

## 🛠 Donanım Pin Haritası (PIC18F46K22)

| Port / Pin | Yön | İşlev | Açıklama |
|---|---|---|---|
| **PORTA (`RA0–RA7`)** | Boşta | Rezerve | İleride Okuma / Durdurma / Ters Sarma butonları için ayrıldı |
| **PORTB (`RB0–RB7`)** | Giriş | 8-bit IR Fototransistör | Paralel 8-bit veri okuma (`Delik = 1`) |
| **PORTC (`RC0, RC1, RC2, RC5`)** | Çıkış | Step Motor Sürücüsü | 4-faz ileri/geri step kontrolü (`LATC` maskeli) |
| **PORTC (`RC3, RC4`)** | I2C | SSD1309 OLED (`SCL1`/`SDA1`) | 128×64 dikey ekran, adres `0x3C` (`0x78` write) |
| **PORTC (`RC6, RC7`)** | UART | EUSART1 (`TX1`/`RX1`) | 9600 baud PC bağlantısı |
| **PORTD (`RD0–RD7`)** | Çıkış | 8x Veri Solenoidi | 8 kanallı zımba sürücüsü |
| **PORTE (`RE0`)** | Çıkış | 9. İndeks Solenoidi | İndeks (sprocket) deliği zımbası |
| **PORTE (`RE1`)** | Boşta | Rezerve | — |
| **PORTE (`RE2`)** | Giriş | 9. İndeks IR Okuma | Okuma/ters sarma senkronizasyon sensörü (`Delik = 1`) |
| **PORTE (`RE3`)** | Giriş | `MCLR` Reset | Donanımsal reset pini (`#fuses MCLR`) |

---

## 🚀 Kullanım

### 1. Firmware Derleme ve Yükleme
CCS C Compiler'da yalnızca ana dosya olan [firmware/punched_tape.c](file:///home/ardannes/Dev/pic18-punched-tape-machine/firmware/punched_tape.c) dosyasını derleyip PIC18F46K22 mikrodenetleyicisine yükleyin (tüm modüller bu dosya üzerinden tek birim olarak dahil edilir).
- Ekran dikey montaj yönü ters görünürse [firmware/config.h](file:///home/ardannes/Dev/pic18-punched-tape-machine/firmware/config.h) içindeki `OLED_ROTATION_CW` makrosunu `0` ↔ `1` değiştirin.
- IR fototransistör devreniz delikte `LOW (0)` veriyorsa [firmware/config.h](file:///home/ardannes/Dev/pic18-punched-tape-machine/firmware/config.h) içindeki `IR_ACTIVE_HIGH` makrosunu `0` yapın.

### 2. PC Kontrol Yazılımını Çalıştırma
```bash
pip install pyserial
python pc_to_tape.py --port /dev/ttyUSB0
```
*(Windows'ta `--port COM3` şeklinde kullanabilirsiniz.)*
