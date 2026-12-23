#ifndef REGISTERS_H
#define REGISTERS_H

// ============================================================================
// PIC18F46K22 SFR REGISTER TANIMLAMALARI (#byte / #bit - Bare-Metal Kontrol)
// Basili PCB (main_mkt308_papertape) Pin Haritasi ve 64 MHz Saat ile %100 Uyumlu
// ============================================================================

// Osilator, Reset Durumu (RCON) ve 4x PLL Kontrolu (16 MHz HFINTOSC x 4 = 64 MHz)
#byte OSCTUNE         = 0xF9B
#bit  PLLEN_BIT       = OSCTUNE.6
#byte RCON            = 0xFD0
#bit  BOR_BIT         = RCON.0
#bit  POR_BIT         = RCON.1
#byte WDTCON          = 0xFD1
#bit  SWDTEN          = WDTCON.0
#byte OSCCON          = 0xFD3
#bit  IDLEN_BIT       = OSCCON.7

// Bank 15 Analog/Dijital Pin Secimi (0 = Dijital, 1 = Analog)
#byte ANSELA          = 0xF38
#byte ANSELB          = 0xF39
#byte ANSELC          = 0xF3A
#byte ANSELD          = 0xF3B
#byte ANSELE          = 0xF3C

// Dijital I/O Portlari, Yon (TRIS) ve Cikis Mandal (LAT) Yazmaclari
#byte PORTA           = 0xF80
#byte PORTB           = 0xF81
#byte PORTC           = 0xF82
#byte PORTD           = 0xF83
#byte PORTE           = 0xF84

#byte LATA            = 0xF89
#byte LATB            = 0xF8A
#byte LATC            = 0xF8B
#byte LATD            = 0xF8C
#byte LATE            = 0xF8D

#byte TRISA           = 0xF92
#byte TRISB           = 0xF93
#byte TRISC           = 0xF94
#byte TRISD           = 0xF95
#byte TRISE           = 0xF96

// Basili PCB Ozel Pin Tanimlari:
// Pin 2  (RA0)     : 1.000 ms Zaman Tabani (500 Hz Osiloskop Cikis)
// Pin 3  (RA1)     : ISR Sure Olcum (Osiloskop Profiler Cikis)
// Pin 4  (RA2)     : Fiziksel Test / Durdur Butonu (Aktif-LOW Giris)
// Pin 8  (RE0)     : 9. Kanal Sprocket/Indeks Solenoid MOSFET Cikis
// Pin 9  (RE1/AN6) : 9. Kanal Sprocket/Indeks Optik Fototransistor (10-bit ADC)
// Pin 15 (RC0)     : ULN2003A Step Motor Bobin 1
// Pin 16 (RC1)     : ULN2003A Step Motor Bobin 2
// Pin 17 (RC2)     : ULN2003A Step Motor Bobin 3
// Pin 24 (RC5)     : ULN2003A Step Motor Bobin 4
#bit  PIN_TIMEBASE_OUT = LATA.0
#bit  PIN_ISR_PROFILER = LATA.1
#bit  PIN_TEST_BTN_IN  = PORTA.2

#bit  INDEX_SOL        = LATE.0
#bit  INDEX_IR_DIG     = PORTE.1

#bit  STEP_COIL1_LAT   = LATC.0
#bit  STEP_COIL2_LAT   = LATC.1
#bit  STEP_COIL3_LAT   = LATC.2
#bit  STEP_COIL4_LAT   = LATC.5

// Kesme (Interrupt) Kontrol Yazmaclari
#byte INTCON          = 0xFF2
#bit  GIE             = INTCON.7
#bit  PEIE            = INTCON.6

#byte INTCON2         = 0xFF1
#bit  RBPU            = INTCON2.7

#byte PIE1            = 0xF9D
#bit  ADIE            = PIE1.6
#bit  RC1IE           = PIE1.5
#bit  SSP1IE          = PIE1.3
#bit  TMR2IE          = PIE1.1

#byte PIR1            = 0xF9E
#bit  ADIF            = PIR1.6
#bit  RC1IF           = PIR1.5
#bit  TX1IF           = PIR1.4
#bit  SSP1IF          = PIR1.3
#bit  TMR2IF          = PIR1.1

#byte PIE2            = 0xFA0
#bit  HLVDIE          = PIE2.2

#byte PIR2            = 0xFA1
#bit  HLVDIF          = PIR2.2

// Timer2 Yazmaclari (64 MHz'de tam 1.0000 ms Sabit Zaman Tabani)
#byte T2CON           = 0xFBA
#byte PR2             = 0xFBB
#byte TMR2            = 0xFBC

// 10-Bit ADC Yazmaclari (RE1 / AN6 Optik Sprocket Kanali)
#byte ADCON2          = 0xFC0
#byte ADCON1          = 0xFC1
#byte ADCON0          = 0xFC2
#bit  ADGO_BIT        = ADCON0.1
#byte ADRESL          = 0xFC3
#byte ADRESH          = 0xFC4

// Dahili EEPROM Yazmaclari (1 KB: 0x000 - 0x3FF)
#byte EECON1          = 0xFA6
#bit  EEPGD           = EECON1.7
#bit  CFGS            = EECON1.6
#bit  WREN            = EECON1.2
#bit  WR              = EECON1.1
#bit  RD              = EECON1.0
#byte EECON2          = 0xFA7
#byte EEDATA          = 0xFA8
#byte EEADR           = 0xFA9
#byte EEADRH          = 0xFAA

// EUSART1 Yazmaclari (RC6=TX1 Pin 25, RC7=RX1 Pin 26 @ 9600 Baud)
#byte RCSTA1          = 0xFAB
#bit  SPEN1           = RCSTA1.7
#bit  CREN1           = RCSTA1.4
#bit  FERR1           = RCSTA1.2
#bit  OERR1           = RCSTA1.1

#byte TXSTA1          = 0xFAC
#bit  TXEN1           = TXSTA1.5
#bit  SYNC1           = TXSTA1.4
#bit  BRGH1           = TXSTA1.2
#bit  TRMT1           = TXSTA1.1

#byte TXREG1          = 0xFAD
#byte RCREG1          = 0xFAE
#byte SPBRG1          = 0xFAF
#byte SPBRGH1         = 0xFB0

#byte BAUDCON1        = 0xFB8
#bit  BRG16_1         = BAUDCON1.3
#bit  WUE             = BAUDCON1.1

// MSSP1 Donanimsal I2C Yazmaclari (RC3=SCL1 Pin 18, RC4=SDA1 Pin 23 -> SSD1306 OLED)
#byte SSP1CON2        = 0xFC5
#bit  SEN             = SSP1CON2.0
#bit  RSEN            = SSP1CON2.1
#bit  PEN             = SSP1CON2.2
#bit  ACKSTAT         = SSP1CON2.6

#byte SSP1CON1        = 0xFC6
#bit  SSPEN           = SSP1CON1.5
#bit  WCOL1           = SSP1CON1.7

#byte SSP1STAT        = 0xFC7
#bit  SSP1_BF         = SSP1STAT.0
#bit  SSP1_RW         = SSP1STAT.2

#byte SSP1ADD         = 0xFC8
#byte SSP1BUF         = 0xFC9

// HLVD (High/Low-Voltage Detect) Yazmaclari
#byte HLVDCON         = 0xFA2
#bit  IRVST           = HLVDCON.5
#bit  HLVDEN          = HLVDCON.4

#endif // REGISTERS_H
