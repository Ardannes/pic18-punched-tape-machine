# Basılı PCB Uyarlama ve Mühendislik Risk Analizi Raporu (FYI)


## 1. Giderilen Kritik Uyumsuzluklar ve Yazılım Riskleri

1. **9 Solenoidin Eşzamanlı Akım Çekimi (9A -> <= 1A) — ✅ GİDERİLDİ**
   - 9 bobinin aynı anda enerjilenmesi yerine her satırda yalnızca delinmesi gereken bitler **birer birer** (`45 ms` darbe + `25 ms` yerleşme) ateşlenir.
   - Solenoid darbe kesimi ana döngüden bağımsız olarak **Timer2 1.000 ms ISR** içinde yapılır; EEPROM yazımı veya I2C iletişimi darbeyi uzatamaz.
2. **HLVD Yanlış Tetiklemesi ve Sonsuz Kilitlenme (`while(1)`) — ✅ GİDERİLDİ**
   - Eşik `4.1V` (`0x1C` — USB beslemede yanlış tetiklenebiliyordu) yerine `~3.6V` (`0x1A`) seviyesine çekildi.
   - `hlvd_isr` içindeki `save_pointers()` ve sonsuz `while(1)` döngüsü kaldırıldı; bobinler `<1.5 µs` içinde kesilip EEPROM kaydı ana döngüde yapılır, voltaj toparlanırsa sistem kilitlenmeden devam eder.
3. **CCS Kesme Re-Entrancy (`Warning 216`) ve 5 ms Kesme Kaybı — ✅ GİDERİLDİ**
   - Kesmeler içinden `uart_send()`, `uart_buffer_count()` ve `eeprom_write_custom()` çağrıları tamamen kaldırıldı; artık 4–5 ms süren EEPROM yazımları sırasında `GIE` açık kalır, step motor ve UART bayt kaçırmaz.
4. **Optik Sensör Pini (`RE2` -> `RE1/AN6`) ve Polarite (`LOW = Delik`) — ✅ GİDERİLDİ**
   - Basılı PCB'deki 10k pull-up + fototransistör devresine uygun olarak `IR_ACTIVE_HIGH = 0` yapıldı ve 9. indeks kanalı Pin 9 (`RE1/AN6`) üzerinden 10-bit ADC + Schmitt histerezis (`450 ± 35`) ile okunur.
5. **UART Gürültüsü / Uyanma Darbesiyle Kazara Zımbalama — ✅ GİDERİLDİ**
   - `FERR1` framing hatası filtresi, `GIE=0` kontrollü uykudan uyanma temizliği ve `'p'` (`CMD_PUNCH`) silahlanma kilidi eklendi.

## 2. Basılı PCB Üzerinde Dikkat Edilmesi Gereken Fiziksel Riskler

1. **`RB6 / RB7` Pin Paylaşımı (Optik Kanal 6–7 vs Arduino LVP `PGC / PGD`):**
   - PCB üzerinde Pin 39 (`RB6`) ve Pin 40 (`RB7`) hem 7. ve 8. veri fototransistörlerine hem de ICSP programlama hattına bağlıdır.
   - **Risk:** Arduino üzerinden LVP ile kod yüklenirken optik okuyucu yarığı açıksa ve IR LED'ler yanıyorsa, fototransistörler `RB6/RB7` hattını GND'ye çekerek ICSP sinyallerini bozabilir; tersine programlama bittikten sonra Arduino takılı kalırsa `PGC/PGD` pinleri yüksek empedans (`INPUT`) modunda kalmalıdır (`loader.ino` bunu sağlar).
   - **Önlem:** Kod yüklerken optik yarığa şerit/kağıt kapatmak (ışığı kesmek) LVP yükleme hatalarını önler.
2. **`Bit 5` (Processed) Kanalının Her Satırda Delinmesi (`RD5` Termal Yükü):**
   - 5/3 protokol çerçevesi gereği zımbalanan her satırda `RD5` (`Bit 5 = 1`) ve `RE0` (9. indeks) solenoidleri her karakterde çalışır (32 baytlık blok sonundaki `0x00` dolgu baytları dahil).
   - **Önlem:** Birer birer sürüş ve satır başı ~1.1 sn step motor ilerleme süresi sayesinde `RD5` ve `RE0` görev döngüsü (duty cycle) **<%4** seviyesindedir; yine de çok uzun (yüzlerce baytlık) kesintisiz baskılarda bobin sıcaklığı kontrol edilmelidir.
3. **Ortak GND ve Flyback Gürültüsü:**
   - 12V solenoid kaynağı, 5V lojik besleme ve USB-TTL dönüştürücü GND hatları yıldız (star) noktasında sağlam birleştirilmeli; her solenoid bobininde ters paralel flyback diyotu bulunmalıdır.
4. **Zımba Kafası – Optik Okuma Kafası Fiziksel Mesafe Farkı:**
   - Zımbalama açık çevrim (`341` yarım-adım = `2.54 mm`) çalışır. Dişli/makara çapı toleransı nedeniyle 30–40 satır sonunda delik adımı kayarsa `config.h` içindeki `STEPS_PER_PITCH` (`341`) değeri `±1..3` adım kalibre edilmelidir.
