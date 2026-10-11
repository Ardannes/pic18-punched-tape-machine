# Proje İnceleme ve Risk Analizi Raporu

Bu belge, Punched Tape (Delikli Şerit) Makinesi projesinin mevcut donanım/yazılım mimarisindeki zayıf noktaları, ileride çıkabilecek potansiyel bug'ları ve mekanik/fiziksel riskleri listelemektedir.

## 1. Fiziksel ve Donanımsal Riskler (Physical & Hardware Issues)

### 1.1. Güç Çökmesi (Brown-out) ve HLVD Yanlış Tetiklemesi
- **Sorun:** 8 adet solenoidin (zımba bobini) aynı anda enerjilenmesi, sistemde anlık çok yüksek bir akım çekilmesine (Inrush Current) sebep olacaktır. Bu durum mikrodenetleyicinin besleme hattında (5V) anlık voltaj düşümlerine yol açabilir.
- **Risk:** Yazdığımız HLVD (High/Low-Voltage Detect) kesmesi ~4.5V seviyesine ayarlıdır. Solenoidler her vurduğunda voltaj 4.5V'un altına inerse, sistem bunu "Elektrik Kesildi!" sanarak `#INT_LOWVOLT` kesmesine girecek ve kendini sonsuz döngüde kilitleyecektir (Sistem donacaktır).
- **Çözüm (Fiziksel):** PIC beslemesi ile Solenoid beslemesi fiziksel olarak (Optokuplör + Ayrı Güç Kaynağı veya çok güçlü bypass kapasitörleri ile) kesinlikle izole edilmelidir.

### 1.2. Bobin Yanması (Thermal Thermal Runaway)
- **Sorun:** State Machine (Durum Makinesi) çalışırken `punch_substate == 1` adımında Solenoidler enerjilenir (`LATD = ...`). Eğer bu esnada Timer0 bozulur, durur veya beklenmedik bir yazılım/donanım kilitlemesi yaşanırsa, bobinler açık (enerjili) kalır.
- **Risk:** Solenoid bobinleri %100 duty cycle (sürekli enerji) için tasarlanmamıştır. Saniyeler içinde aşırı ısınıp yanabilir veya yangın çıkarabilir.
- **Çözüm:** Donanımsal bir "Watchdog" devresi veya 555 tabanlı bir "Monostable Multivibrator" ile bobinlere giden sinyal donanımsal olarak maksimum 50ms ile sınırlandırılmalıdır.

### 1.3. Encoder Geri Beslemesi (Closed-Loop) Kopukluğu
- **Sorun:** Kod içerisinde `PORTA` (RA0 ve RA1) üzerinden Encoder pinlerini tanımladık ve okuyoruz, ancak durum makinesi şeridin fiziksel olarak aktığını doğrulamadan (step motora sadece adım at komutu verip) bir sonraki zımbalama işlemine geçiyor.
- **Risk:** Kağıt mekanizmada sıkışırsa veya step motor adım kaçırırsa (Stall), PIC yazılımı motorun ilerlediğini sanıp aynı deliğe defalarca zımba vuracaktır. Bu da şeridin yırtılmasına ve senkronizasyonun (Sync Biti) fiziksel bant üzerinde sonsuza dek kaybolmasına sebep olur.

## 2. Yazılımsal Riskler ve Bug İhtimalleri (Software/Logic Bugs)

### 2.1. Sonsuz Geri Sarma (Infinite Rollback) Bug'ı
- **Sorun:** `process_punch()` içinde Parite Hatası tespit edildiğinde, EEPROM okuma işaretçisi (`eeprom_tail`) geçmişe dönerek `Bit 6 == 1` olan Sync baytını arar.
- **Risk:** Eğer şans eseri manyetik bir EMI dalgası EEPROM'daki Sync bitlerini (`Bit 6`) silmiş veya bozmuşsa, `while(1)` döngüsü bloğun başını bulamayacak ve EEPROM'un tamamını sonsuza kadar tarayarak ana döngüyü (Main Loop) kilitleyecektir.
- **Çözüm:** Rollback döngüsüne `search_limit = 32;` gibi bir sayaç eklenerek maksimum 32 bayt geriye bakması, bulamazsa donanımsal bir hata rutinine (Halt) geçmesi sağlanmalıdır.

### 2.2. XON/XOFF ve Block ACK Çakışması (Race Condition)
- **Sorun:** Sistemi iki katmanlı akış kontrolü ile donattık. Hem `XOFF` (Tampon dolu) hem de `'E'` (NACK - Hata) gönderilebiliyor.
- **Risk:** Python scripti `ser.read(1)` ile seri portu dinlerken eşzamanlı olarak hem `XOFF` hem de `'E'` baytları art arda gelirse, Python betiği birini okuyup diğerini tamponda bekletebilir, bu sırada gönderim senkronizasyonu şaşabilir ve PC yazılımı kilitlenebilir.
- **Not:** Gerçekte PC'nin 32 baytlık blok onayı beklemesi, PIC'in 128 baytlık RAM tamponunun dolmasını imkansız kıldığı için `XON/XOFF` pratikte asla devreye girmeyecektir. Ancak yine de yazılımsal bir "Ölü Kilit" (Deadlock) ihtimali mevcuttur.

### 2.3. EEPROM Yazma Süresi Darboğazı (Write Latency Bottleneck)
- **Sorun:** PIC18 donanımında `EECON` registerları üzerinden EEPROM'a yazmak ortalama **5 milisaniye** sürer.
- **Risk:** `process_ram_to_eeprom()` fonksiyonu tek bir baytı EEPROM'a yazarken 5ms harcar. Bu sırada ana döngü bekler. Seri haberleşme kesmesi (`rx_isr`) arka planda çalışmaya devam ettiği için veri kaybı olmaz, ancak cihazın ana döngüsü (Timer0 dahil olmak üzere) gecikmeli işleyebilir. Özellikle step motor ivmelenme rampası (`motor_ramp`) saniyenin binde biri hassasiyetindeyken, 5ms'lik kesintiler motorda "tıkırdama" (jitter) veya adım atlama sorunları yaşatabilir.
- **Çözüm:** EEPROM'a bayt bayt yazmak yerine, RAM'deki tampon 32 bayt (veya 16 bayt) olduğunda "Page Write" özellikleri (kullanılan PIC modeline göre) veya Motor hareket halinde değilken (`STATE_IDLE` veya zımba bekleme anlarında) fırsatçı (opportunistic) yazma algoritmaları geliştirilmelidir.

---
**Özet:** Mimari şuan endüstriyel standartlara çok yakın. Uygulamaya (gerçek donanıma) geçmeden önce özellikle *Güç İzolasyonu* ve *HLVD Limitlerinin* laboratuvar ortamında osiloskop ile ayarlanması kritik önem taşımaktadır.
