#ifndef REGISTERS_H
#define REGISTERS_H

// ==========================================
// PIC18F46K22 SFR REGISTER TANIMLAMALARI
// (#byte / #bit - Register Tabanlı Kontrol)
// ==========================================

// Osilatör Kontrolü
#byte OSCCON   = 0xFD3

// Analog/Dijital Pin Seçimi
#byte ANSELA   = 0xF38
#byte ANSELB   = 0xF39
#byte ANSELC   = 0xF3A
#byte ANSELD   = 0xF3B
#byte ANSELE   = 0xF3C

// Dijital I/O Portları, Yön (TRIS) ve Latch (LAT) Register'ları
#byte PORTA    = 0xF80
#byte TRISA    = 0xF92
#byte LATA     = 0xF89

#byte PORTB    = 0xF81
#byte TRISB    = 0xF93
#byte LATB     = 0xF8A

#byte PORTC    = 0xF82
#byte TRISC    = 0xF94
#byte LATC     = 0xF8B

#byte PORTD    = 0xF83
#byte TRISD    = 0xF95
#byte LATD     = 0xF8C

#byte PORTE    = 0xF84
#byte TRISE    = 0xF96
#byte LATE     = 0xF8D

// PORTE Özel Görev Bitleri:
// RE0 = 9. İndeks Solenoidi (Çıkış)
// RE1 = Boşta
// RE2 = 9. İndeks IR Fototransistör (Giriş)
// RE3 = MCLR Reset Pini
#bit  INDEX_SOL = LATE.0
#bit  INDEX_IR  = PORTE.2

// Kesme (Interrupt) Kontrol Register'ları
#byte INTCON   = 0xFF2
#bit  GIE      = INTCON.7
#bit  PEIE     = INTCON.6
#bit  TMR0IE   = INTCON.5
#bit  TMR0IF   = INTCON.2

#byte INTCON2  = 0xFF1
#bit  RBPU     = INTCON2.7

#byte PIE1     = 0xF9D
#bit  RC1IE    = PIE1.5

#byte PIR1     = 0xF9E
#bit  RC1IF    = PIR1.5
#bit  TX1IF    = PIR1.4

#byte PIE2     = 0xFA0
#bit  HLVDIE   = PIE2.2

#byte PIR2     = 0xFA1
#bit  HLVDIF   = PIR2.2

// Timer0 Register'ları
#byte T0CON    = 0xFD5
#byte TMR0L    = 0xFD6

// Dahili EEPROM Register'ları (1 KB: 0x000 - 0x3FF)
#byte EECON1   = 0xFA6
#bit  EEPGD    = EECON1.7
#bit  CFGS     = EECON1.6
#bit  WREN     = EECON1.2
#bit  WR       = EECON1.1
#bit  RD       = EECON1.0
#byte EECON2   = 0xFA7
#byte EEDATA   = 0xFA8
#byte EEADR    = 0xFA9
#byte EEADRH   = 0xFAA

// EUSART1 Register'ları (RC6=TX1, RC7=RX1)
#byte RCSTA1   = 0xFAB
#bit  SPEN1    = RCSTA1.7
#bit  CREN1    = RCSTA1.4
#bit  OERR1    = RCSTA1.1

#byte TXSTA1   = 0xFAC
#bit  TXEN1    = TXSTA1.5
#bit  SYNC1    = TXSTA1.4
#bit  BRGH1    = TXSTA1.2

#byte TXREG1   = 0xFAD
#byte RCREG1   = 0xFAE
#byte SPBRG1   = 0xFAF
#byte SPBRGH1  = 0xFB0

#byte BAUDCON1 = 0xFB8
#bit  WUE      = BAUDCON1.1

// MSSP1 I2C Register'ları (RC3=SCL1, RC4=SDA1 -> SSD1309 OLED)
#byte SSP1CON2 = 0xFC5
#bit  SEN      = SSP1CON2.0
#bit  RSEN     = SSP1CON2.1
#bit  PEN      = SSP1CON2.2
#bit  ACKSTAT  = SSP1CON2.6

#byte SSP1CON1 = 0xFC6
#bit  SSPEN    = SSP1CON1.5

#byte SSP1STAT = 0xFC7
#bit  SSP1_BF  = SSP1STAT.0
#bit  SSP1_RW  = SSP1STAT.2

#byte SSP1ADD  = 0xFC8
#byte SSP1BUF  = 0xFC9

// HLVD (High/Low-Voltage Detect) Register'ları
#byte HLVDCON  = 0xFA2
#bit  IRVST    = HLVDCON.5
#bit  HLVDEN   = HLVDCON.4

#endif // REGISTERS_H
