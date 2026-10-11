import serial
import time
import sys

# ==========================================
# BAUDOT KODU (ITA2)
# ==========================================
ITA2_LTRS = {
    'A': 24, 'B': 19, 'C': 14, 'D': 18, 'E': 16, 'F': 22, 'G': 11, 'H': 5,
    'I': 12, 'J': 26, 'K': 30, 'L': 9,  'M': 7,  'N': 6,  'O': 3,  'P': 13,
    'Q': 29, 'R': 10, 'S': 20, 'T': 1,  'U': 28, 'V': 15, 'W': 25, 'X': 23,
    'Y': 21, 'Z': 17, '\r': 2, '\n': 8, ' ': 4
}
ITA2_FIGS = {
    '-': 24, '?': 19, ':': 14, '$': 18, '3': 16, '!': 22, '&': 11, '#': 5,
    '8': 12, '\'': 26,'(': 30, ')': 9,  '.': 7,  ',': 6,  '9': 3,  '0': 13,
    '1': 29, '4': 10, '\'': 20,'5': 1,  '7': 28, ';': 15, '2': 25, '/': 23,
    '6': 21, '"': 17, '\r': 2, '\n': 8, ' ': 4
}
SHIFT_LTRS = 31
SHIFT_FIGS = 27

def encode_to_baudot(text):
    text = text.upper()
    baudot_stream = []
    current_mode = 'LTRS'
    for char in text:
        if char in ITA2_LTRS and char not in ['\r', '\n', ' ']:
            if current_mode != 'LTRS':
                baudot_stream.append(SHIFT_LTRS)
                current_mode = 'LTRS'
            baudot_stream.append(ITA2_LTRS[char])
        elif char in ITA2_FIGS:
            if current_mode != 'FIGS':
                baudot_stream.append(SHIFT_FIGS)
                current_mode = 'FIGS'
            baudot_stream.append(ITA2_FIGS[char])
        elif char in ['\r', '\n', ' ']:
            baudot_stream.append(ITA2_LTRS[char])
    return baudot_stream

def create_tape_packet(baudot_data):
    tape_bytes = bytearray()
    for i, b_code in enumerate(baudot_data):
        data_5bit = b_code & 0x1F
        ones_count = bin(data_5bit).count('1')
        parity_bit = 1 if (ones_count % 2) != 0 else 0
        sync_bit = 1 if (i % 32 == 0) else 0 # 32 baytlık senkronizasyon bloğu
        processed_bit = 0
        
        tape_byte = data_5bit
        tape_byte |= (processed_bit << 5)
        tape_byte |= (sync_bit << 6)
        tape_byte |= (parity_bit << 7)
        tape_bytes.append(tape_byte)
    return tape_bytes

# ==========================================
# GÜVENLİ HABERLEŞME (ACK/NACK & XON/XOFF)
# ==========================================
def send_to_machine_secure(com_port, tape_packet):
    XON = b'\x11'
    XOFF = b'\x13'
    BLOCK_SIZE = 32
    
    try:
        with serial.Serial(com_port, 9600, timeout=1) as ser:
            print(f"[BAĞLANTI] {com_port} portuna bağlanıldı.")
            time.sleep(2) # Cihazın uyanması için bekle
            
            total_blocks = (len(tape_packet) + BLOCK_SIZE - 1) // BLOCK_SIZE
            print(f"[AKTARIM] Toplam {len(tape_packet)} bayt, {total_blocks} blok halinde gönderilecek.")
            
            block_idx = 0
            while block_idx < total_blocks:
                start = block_idx * BLOCK_SIZE
                end = min(start + BLOCK_SIZE, len(tape_packet))
                block_data = tape_packet[start:end]
                
                print(f" -> Blok {block_idx+1}/{total_blocks} gönderiliyor... ", end='', flush=True)
                
                # Bloğu gönder (XON/XOFF akış kontrolü ile karakter bazlı)
                for byte_val in block_data:
                    # Gelen kontrol karakteri var mı bak
                    if ser.in_waiting > 0:
                        ctrl = ser.read(1)
                        if ctrl == XOFF:
                            print("\n[AKIŞ] Cihaz tamponu doldu (XOFF). Bekleniyor...", end='', flush=True)
                            while True:
                                ctrl_wait = ser.read(1)
                                if ctrl_wait == XON:
                                    print(" Devam (XON).", end='', flush=True)
                                    break
                                time.sleep(0.1)
                                
                    ser.write(bytes([byte_val]))
                    # Bilerek çok hafif bir gecikme ekliyoruz UART tıkanmasın
                    time.sleep(0.005) 
                
                # Blok bittikten sonra ACK ('A') veya NACK ('E') bekle
                ack_received = False
                while not ack_received:
                    resp = ser.read(1)
                    if resp == b'A':
                        print("[OK] (ACK Alındı)")
                        block_idx += 1 # Sonraki bloğa geç
                        ack_received = True
                    elif resp == b'E':
                        print("[HATA] (NACK Alındı - Parite Hatası!) Blok baştan gönderilecek...")
                        # Blok index'i artmaz, aynı blok tekrar gönderilir
                        ack_received = True
                    elif resp == XOFF:
                        # Bekle
                        pass
                    elif resp == XON:
                        pass
                    
            print("\n[BAŞARILI] Tüm veriler güvenli bir şekilde cihaza aktarıldı ve doğrulandı!")
            
    except Exception as e:
        print(f"[HATA] Seri port hatası: {e}")

if __name__ == "__main__":
    com_port = "COM3" 
    
    # Test için uzun bir metin (Birden fazla 32 baytlık bloğa sığması için)
    sample_text = "MÜHENDİSLİK AÇIKLARI KAPATILDI. DONANIM YAZILIM ENTEGRASYONU TAMAMLANDI. " * 3
    
    print("Orijinal Metin Uzunluğu:", len(sample_text))
    baudot_array = encode_to_baudot(sample_text)
    packet = create_tape_packet(baudot_array)
    
    # Cihaza göndermek için aşağıdaki satırın yorumunu kaldırın
    # send_to_machine_secure(com_port, packet)
    print("Simülasyon Bitti. (PC Aracı Yazılımı Gönderim İçin Hazır)")
