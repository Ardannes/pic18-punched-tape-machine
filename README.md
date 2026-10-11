# PIC18 Punched Tape Machine

PIC18F46K22 mikrodenetleyicisi tabanlı, 8-kanallı (5/3 iğneli roller formatı) endüstriyel delikli şerit (punched tape) okuma ve zımbalama kontrol sistemi.

Sistem, CCS C yerleşik kütüphaneleri yerine doğrudan `#byte` ve `#bit` direktifleriyle register seviyesinde (bare-metal) kontrol edilmektedir. Bilgisayar ile seri haberleşme (UART), ITA2 (Baudot/Murray) kodlama, blok bazlı ACK/NACK akış kontrolü ve güç kesintisi koruması (HLVD) içerir.

---

## 📌 Özellikler

- **Mikrodenetleyici:** Microchip PIC18F46K22 (16 MHz Dahili Osilatör)
- **Register Tabanlı Kontrol:** `#byte` / `#bit` ile doğrudan SFR (Special Function Register) yönetimi
- **Aktüatör & Mekanizma:**
  - **8x Solenoid Zımba Başlığı:** PORTD (`RD0-RD7`)
  - **4-Fazlı Step Motor Sürücüsü:** PORTC (`RC0-RC3`) ile 5/3 formatında şerit çekme
  - **Trapezoidal Hız Rampası:** Şeridin yırtılmasını önleyen ivmeli kalkış ve frenleme profili
  - **Mekanik Yerleşme Süresi (Flyback Damping):** Bobin enerjisi kesildikten sonra zımbaların kağıttan çıkması için 20 ms bekleme
- **Sensörler & Geri Besleme:**
  - **8x Fotoresistor (LDR) / LED Okuma Kafası:** PORTB (`RB0-RB7`)
  - **İğneli Roller Optik Encoder:** PORTA (`RA0-RA1`) ile kapalı çevrim hareket doğrulaması
- **Protokol & Kodlama:**
  - **ITA2 (Baudot / Murray) 5-Bit Kodlama:** Python aracı yazılımı ile çift modlu (LTRS/FIGS) dönüştürme
  - **3-Bit Stratejik Çerçeve:**
    - **Bit 7 (Parity):** Çift eşlik (Even parity) hata tespiti
    - **Bit 6 (Sync):** Her 32 baytlık bloğun başında senkronizasyon bayrağı
    - **Bit 5 (Processed):** Yazma/okuma durumu bayrağı
- **İletişim & Akış Kontrolü (Flow Control):**
  - **UART (9600 Baud):** Donanımsal kesme (`#INT_RDA`) ve 128 bayt dairesel tampon (Ring Buffer)
  - **Yazılımsal Akış Kontrolü:** XON (`0x11`) / XOFF (`0x13`) desteği
  - **Güvenli Blok Protokolü:** 32 baytlık bloklar halinde aktarım ve onay (ACK `'A'` / NACK `'E'`)
  - **Hata Kurtarma (Rollback):** Parite hatasında EEPROM işaretçilerinin otomatik blok başına çekilmesi ve bloğun yeniden iletimi
- **Güvenilirlik & Güç Yönetimi:**
  - **Zamanlayıcı (Timer0):** 1 ms gerçek zamanlı sistem tiki (`system_tick`)
  - **Watchdog Timer (WDT):** Donanımsal kilitlenmelere karşı WDT denetimi
  - **Uyku Modu (Sleep):** 10 saniye boşta kalındığında ultra düşük güç tüketimi, UART RX aktivitesi (EUSART Auto-Wake-Up) veya buton kesmesi ile uyanma
  - **Elektrik Kesintisi Koruması (HLVD):** ~4.5V eşik seviyesinde High/Low-Voltage Detect kesmesi ile durumun son anda EEPROM'a yedeklenmesi
  - **EEPROM Aşınma Önleme (Wear Leveling):** İşaretçilerin gereksiz yazılmasını önleyerek sadece uyku veya güç kesintisinde kalıcı hafızaya alma

---

## 📂 Proje Yapısı

```text
.
├── punched_tape.c    # PIC18F46K22 C firmware (Register tabanlı kontrol yazılımı)
├── pc_to_tape.py     # PC aracı yazılımı (Metin -> Baudot dönüştürücü ve güvenli UART aktarımı)
├── fyi.md            # Mühendislik risk analizi ve potansiyel aksaklıklar raporu
└── README.md         # Proje dokümantasyonu
```

---

## 🛠 Donanım Pin Haritası

| Port / Pin | İşlev | Açıklama |
|---|---|---|
| **PORTD (`RD0-RD7`)** | Çıkış | 8x Zımba Solenoid Sürücüsü |
| **PORTB (`RB0-RB7`)** | Giriş | 8x LDR Okuma Sensörleri |
| **PORTC (`RC0-RC3`)** | Çıkış | Step Motor Sürücüsü (IN1-IN4) |
| **PORTC (`RC6-RC7`)** | İletişim | EUSART TX / RX (9600 Baud) |
| **PORTA (`RA0-RA1`)** | Giriş | İğneli Roller Encoder Faz A / Faz B |
| **PORTA (`RA2`)** | Giriş | Mod Seçim / Başlat-Durdur Butonu |

---

## 🚀 Kullanım

### 1. Firmware Derleme ve Yükleme
`punched_tape.c` dosyası CCS C Compiler veya PIC18 uyumlu C derleyicileri ile derlenip PICkit veya benzeri bir programlayıcı ile mikrodenetleyiciye yüklenir.

### 2. PC Yazılımını Çalıştırma
Python 3 ve `pyserial` kütüphanesi gereklidir:

```bash
pip install pyserial
python pc_to_tape.py
```

`pc_to_tape.py` içerisindeki `com_port` değişkenini sisteminize göre ayarlayınız (örn. Linux için `/dev/ttyUSB0`, Windows için `COM3`).
