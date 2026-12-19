# Proje İnceleme ve Risk Analizi Raporu (FYI)

Bu belge, **PIC18F46K22 Punched Tape Machine** projesinin güncel donanım (9 solenoid, 8+1 IR fototransistör, SSD1309 I2C OLED, UART kontrol) ve yazılım mimarisindeki potansiyel riskleri, fiziksel aksaklıkları ve önlemleri listelemektedir.

## 1. Fiziksel ve Donanımsal Riskler

### 1.1. 9 Solenoidin Eşzamanlı Akım Çekimi, Brown-out ve HLVD Yanlış Tetiklemesi
- **Sorun:** 8 veri solenoidi (`PORTD`) ve 9. indeks solenoidinin (`RE0`) aynı anda enerjilenmesi yüksek bir anlık kalkış akımı (Inrush Current) oluşturur.
- **Risk:** HLVD kesmesi ~4.1V (`HLVDCON = 0x1C`, `LVD_41`) seviyesine ayarlıdır. Solenoid vuruşu sırasında PIC'in 5V beslemesi 4.1V'un altına çökerse `#INT_HLVD` tetiklenir ve sistem elektrik kesildi sanarak kendini kilitleyebilir.
- **Çözüm:** PIC + OLED + IR mantık beslemesi (5V/3.3V) ile solenoid/step motor güç hattı ayrı regülatör/kaynak ve optokuplör/MOSFET sürücüleriyle izole edilmeli, solenoid hattında yüksek kapasiteli bulk kondansatör ve her bobinde ters yönlü flyback diyot (örn. 1N5819 / UF4007) kullanılmalıdır.

### 1.2. Solenoid Bobin Yanması (Thermal Runaway)
- **Sorun:** `punch_substate == 1` adımında 9 solenoid 40 ms boyunca enerjilenir. Donanımsal bir kilitlenmede WDT reset atana kadar (~4 saniye, `WDT1024`) bobinler enerjili kalabilir.
- **Risk:** Zımba solenoidleri sürekli çalışma (%100 duty cycle) için tasarlanmadığından ısınabilir.
- **Çözüm:** Sürücü katmanında donanımsal tek-darbe (monostable) zaman sınırı veya seri sigorta/PTC koruması eklenmelidir.

### 1.3. IR Fototransistör Ortam Işığı, Hizalama ve Kenar Zamanlaması
- **Sorun:** `PORTB` (8 veri kanalı) ve `RE2` (9. indeks kanalı) delik varken `HIGH (1)` okuyacak şekilde yapılandırıldı.
- **Riskler:**
  1. Ortam ışığı (özellikle gün ışığı veya akkor/halojen lambalar) IR fototransistörleri yanlış tetikleyebilir.
  2. İndeks deliği veri deliklerinden daha küçük (standart şeritlerde ~1.17 mm vs ~1.83 mm) olduğundan, `RE2` yükselen kenarında (`0 -> 1`) veri deliklerinin tam ortalanmış olması kritiktir; mekanik sensör dizisi eğri monte edilirse bir kanal geç/erken okunabilir.
  3. Fototransistör çıkışının analog ara bölgede (belirsiz voltajda) kalması `PORTB` CMOS girişlerinde titremeye (chatter) yol açabilir.
- **Çözüm:** 940 nm koyu optik filtreli IR fototransistör + ışık tüneli (shroud) ve mümkünse Schmitt Trigger tampon (örn. 74HC14) kullanılması, `RE2` indeks kanalının veri deliklerinin merkezine hizalanması önerilir.

### 1.4. SSD1309 I2C Hattı Gerilim Seviyesi ve EMI Gürültüsü
- **Sorun:** PIC18F46K22 genellikle 5V ile çalışırken birçok SSD1309 OLED modülü **3.3V lojik** gerektirir. Ayrıca solenoid anahtarlama gürültüsü I2C (`RC3/RC4`) hattını bozabilir.
- **Risk:** 5V doğrudan 3.3V SSD1309'a bağlanırsa ekran zarar görebilir; EMI nedeniyle I2C veri yolu kilitlenebilir.
- **Çözüm:** OLED modülünde dahili seviye dönüştürücü yoksa `RC3`/`RC4` hattına çift yönlü I2C level shifter (BSS138 tabanlı) ve 4.7 kΩ pull-up dirençleri eklenmelidir. Yazılım tarafında I2C bekleme döngülerine timeout eklendiği için ekran kopması/gürültüsü MCU'yu kilitlemez; uzun kablo durumunda `SSP1ADD = 39` (100 kHz) tercih edilebilir.

### 1.5. Zımbalama Sırasında Kapalı Çevrim (Encoder) Doğrulaması
- **Sorun:** Okuma ve ters sarma modlarında `RE2` indeks sensörü üzerinden şerit hareketi ve şerit sonu (`no_index_steps >= 200`) izlenmektedir; ancak zımbalama kafası ile okuma kafası fiziksel olarak farklı pozisyondaysa zımbalama esnasında mekanik sıkışma anında algılanamayabilir.
- **Çözüm:** Şerit sıkışmasına karşı zımbalama modunda da `RE2`'den her karakter adımında yeni bir indeks deliği geçişi beklenip zaman aşımında otomatik durdurma (`STATE_IDLE`) eklenebilir.

---

## 2. Yazılımsal Notlar ve İyileştirme Durumu

### 2.1. Sonsuz Geri Sarma (Infinite Rollback) Bug'ı — ✅ GİDERİLDİ
- `process_punch()` ve `load_state_and_sync()` içindeki geriye dönük SYNC (`Bit 6`) taramasına maksimum `32` bayt sınırı eklendi; bozuk EEPROM durumunda sistem artık sonsuz döngüye girmez.

### 2.2. Kısmi Son Blok ACK Bekleme Kilidi — ✅ GİDERİLDİ
- [pc_to_tape.py](file:///home/ardannes/Dev/pic18-punched-tape-machine/pc_to_tape.py) artık son bloğu `0x00` (NULL) ile 32 bayta tamamlayarak gönderiyor; böylece PIC son blokta da kesinlikle `'A'` (ACK) döndürüyor.

### 2.3. EEPROM Yazma Süresi Darboğazı (5 ms Write Latency)
- **Durum:** PIC18 donanımında tek bayt EEPROM yazımı ~5 ms sürer (`while(WR)`). Zımbalama ve step motor rampa gecikmeleri 12–40 ms aralığında olduğu için çoğu durumda tolere edilse de, yüksek hızlı okuma/zımbalama geçişlerinde `process_ram_to_eeprom()` motor adım anına denk gelirse hafif ritim sapması (jitter) yaratabilir.
- **Öneri:** `process_ram_to_eeprom()` yalnızca motor hareket etmiyorken (`punch_substate == 0` veya `STATE_IDLE`) çalıştırılarak adım zamanlaması tamamen pürüzsüz hale getirilebilir.

### 2.4. XON/XOFF ve Blok ACK Etkileşimi
- 32 baytlık blok onay mekanizması 128 baytlık RAM tamponunun normal şartlarda dolmasını önlediği için XON/XOFF ikincil emniyet katmanı olarak çalışır; yine de seri port gürültüsü altında hem `XOFF` hem `'E'` çakışmalarına karşı Python tarafında blok tekrar gönderimi öncesi tampon temizliği yapılması faydalıdır.
