import argparse
import serial
import sys
import time

# ==========================================
# BAUDOT KODU (ITA2) TABLOLARI
# ==========================================
ITA2_LTRS = {
    'A': 24, 'B': 19, 'C': 14, 'D': 18, 'E': 16, 'F': 22, 'G': 11, 'H': 5,
    'I': 12, 'J': 26, 'K': 30, 'L': 9,  'M': 7,  'N': 6,  'O': 3,  'P': 13,
    'Q': 29, 'R': 10, 'S': 20, 'T': 1,  'U': 28, 'V': 15, 'W': 25, 'X': 23,
    'Y': 21, 'Z': 17, '\r': 2, '\n': 8, ' ': 4
}
ITA2_FIGS = {
    '-': 24, '?': 19, ':': 14, '$': 18, '3': 16, '!': 22, '&': 11, '#': 5,
    '8': 12, '\'': 26, '(': 30, ')': 9, '.': 7,  ',': 6,  '9': 3,  '0': 13,
    '1': 29, '4': 10, ';': 15, '5': 1,  '7': 28, '2': 25, '/': 23, '6': 21,
    '"': 17, '\r': 2, '\n': 8, ' ': 4
}

SHIFT_LTRS = 31
SHIFT_FIGS = 27

REV_LTRS = {v: k for k, v in ITA2_LTRS.items()}
REV_FIGS = {v: k for k, v in ITA2_FIGS.items()}

# UART Kontrol Komutları (Bit 5 = 1, şerit verileriyle çakışmaz)
CMD_PUNCH  = b'p'
CMD_READ   = b'r'
CMD_REWIND = b'w'
CMD_STOP   = b's'
CMD_CLEAR  = b'c'

XON  = b'\x11'
XOFF = b'\x13'
BLOCK_SIZE = 32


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


def create_tape_packet(baudot_data, pad_to_block=True):
    stream = list(baudot_data)
    if pad_to_block and len(stream) % BLOCK_SIZE != 0:
        # Son bloğu 32 bayta NULL (0x00) ile tamamla ki PIC kesin ACK ('A') dönsün
        pad_len = BLOCK_SIZE - (len(stream) % BLOCK_SIZE)
        stream.extend([0] * pad_len)

    tape_bytes = bytearray()
    for i, b_code in enumerate(stream):
        data_5bit = b_code & 0x1F
        ones_count = bin(data_5bit).count('1')
        parity_bit = 1 if (ones_count % 2) != 0 else 0
        sync_bit = 1 if (i % BLOCK_SIZE == 0) else 0
        processed_bit = 0  # PC -> PIC veri çerçevelerinde Bit 5 her zaman 0

        tape_byte = data_5bit
        tape_byte |= (processed_bit << 5)
        tape_byte |= (sync_bit << 6)
        tape_byte |= (parity_bit << 7)
        tape_bytes.append(tape_byte)
    return tape_bytes


def verify_frame_parity(frame_byte):
    data_5bit = frame_byte & 0x1F
    expected = bin(data_5bit).count('1') & 1
    actual = (frame_byte >> 7) & 1
    return expected == actual


class BaudotDecoder:
    def __init__(self):
        self.mode = 'LTRS'

    def decode_byte(self, frame_byte):
        code5 = frame_byte & 0x1F
        if code5 == 0:
            return ''
        if code5 == SHIFT_LTRS:
            self.mode = 'LTRS'
            return ''
        if code5 == SHIFT_FIGS:
            self.mode = 'FIGS'
            return ''
        table = REV_FIGS if self.mode == 'FIGS' else REV_LTRS
        return table.get(code5, '?')


# ==========================================
# GÜVENLİ ZIMBALAMA AKTARIMI (ACK/NACK & XON/XOFF)
# ==========================================
def send_to_machine_secure(ser, tape_packet):
    ser.reset_input_buffer()
    ser.write(CMD_PUNCH)
    time.sleep(0.1)
    ser.reset_input_buffer()

    total_blocks = len(tape_packet) // BLOCK_SIZE
    print(f"[ZIMBALAMA] Toplam {len(tape_packet)} bayt ({total_blocks} blok) gönderilecek.")

    block_idx = 0
    while block_idx < total_blocks:
        start = block_idx * BLOCK_SIZE
        block_data = tape_packet[start:start + BLOCK_SIZE]
        print(f" -> Blok {block_idx + 1}/{total_blocks} gönderiliyor... ", end='', flush=True)

        for byte_val in block_data:
            if ser.in_waiting > 0:
                ctrl = ser.read(1)
                if ctrl == XOFF:
                    print("\n[AKIŞ] Tampon dolu (XOFF). Bekleniyor...", end='', flush=True)
                    while True:
                        if ser.read(1) == XON:
                            print(" Devam (XON).", end='', flush=True)
                            break
                        time.sleep(0.05)

            ser.write(bytes([byte_val]))
            time.sleep(0.005)

        ack_received = False
        while not ack_received:
            resp = ser.read(1)
            if resp == b'A':
                print("[OK] (ACK)")
                block_idx += 1
                ack_received = True
            elif resp == b'E':
                print("[HATA] (NACK - Parite Hatası!) Blok tekrar gönderiliyor...")
                ack_received = True
            elif resp in (XOFF, XON, b''):
                continue

    print("[BAŞARILI] Tüm bloklar zımbalandı ve doğrulandı.")


# ==========================================
# IR OKUMA, TERS SARMA VE DURDURMA
# ==========================================
def read_from_machine(ser):
    decoder = BaudotDecoder()
    total = 0
    errors = 0

    ser.reset_input_buffer()
    ser.write(CMD_READ)
    print("[OKUMA] Başlatıldı. Durdurmak için Ctrl+C tuşlarına basın.\n--- ŞERİT VERİSİ ---")

    try:
        while True:
            raw = ser.read(1)
            if not raw:
                continue
            val = raw[0]
            total += 1
            if not verify_frame_parity(val):
                errors += 1
                sys.stdout.write(f"[ERR:0x{val:02X}]")
            else:
                ch = decoder.decode_byte(val)
                sys.stdout.write(ch)
            sys.stdout.flush()
    except KeyboardInterrupt:
        ser.write(CMD_STOP)
        print(f"\n--- OKUMA DURDURULDU (Toplam: {total} bayt, Parite Hatası: {errors}) ---")


def rewind_tape(ser):
    ser.write(CMD_REWIND)
    print("[TERS SARMA] Başlatıldı. Durdurmak için Enter veya Ctrl+C...")
    try:
        input()
    except KeyboardInterrupt:
        pass
    finally:
        ser.write(CMD_STOP)
        print("[DURDURULDU] Ters sarma durduruldu.")


def interactive_console(com_port):
    try:
        with serial.Serial(com_port, 9600, timeout=0.5) as ser:
            print(f"[BAĞLANTI] {com_port} (9600 baud) açıldı.")
            time.sleep(1.5)

            while True:
                print("\nKomutlar: [p] Zımbala | [r] Oku | [w] Ters Sar | [s] Durdur | [c] Ekran Temizle | [q] Çık")
                choice = input("> ").strip().lower()
                if choice == 'p':
                    text = input("Zımbalanacak metin: ")
                    if text:
                        packet = create_tape_packet(encode_to_baudot(text))
                        send_to_machine_secure(ser, packet)
                elif choice == 'r':
                    read_from_machine(ser)
                elif choice == 'w':
                    rewind_tape(ser)
                elif choice == 's':
                    ser.write(CMD_STOP)
                    print("[DURDUR] Stop komutu gönderildi.")
                elif choice == 'c':
                    ser.write(CMD_CLEAR)
                    print("[TEMİZLE] OLED akışı ve sayaçlar sıfırlandı.")
                elif choice == 'q':
                    ser.write(CMD_STOP)
                    break
    except Exception as e:
        print(f"[HATA] Seri port hatası: {e}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="PIC18 Punched Tape Machine PC Kontrol Aracı")
    parser.add_argument("--port", default="/dev/ttyUSB0", help="Seri port (örn. /dev/ttyUSB0 veya COM3)")
    args = parser.parse_args()
    interactive_console(args.port)
