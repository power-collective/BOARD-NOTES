// !!IMPORTANT!!: ON SOME BOARDS W/ PLS916H, THE VCC TEST POINT IS
// NOT ACTUALLY CONNECTED TO VCC!!! YOU NEED TO MANUALLY CONNECT 
// 3.0-4.2 VOLTS TO A CAPACITOR NEAR THE CHIP.
// SCK -> CLK
// MOSI -> DIN

// Protocol is generally standard SPI @1mhz w/ a 3uS pulse on clock line to signify end of transmission.

#include <Arduino.h>
#include <SPI.h>

#define PIN_CLK GPIO_NUM_4
#define PIN_DIN GPIO_NUM_3

void setup() {
    SPI.begin(PIN_CLK, 0, PIN_DIN);
}

// 8-bit checksum.
uint8_t chk8_pls916h(uint8_t (&data)[144]) {
    uint8_t b;
    for (int i = 0; i < sizeof(data); i++) {
        b += data[i];
    }
    return b;
};

// Write a 144-byte frame to the PLS916H
void write_pls916h(uint8_t (&data)[144]) {
    static struct {
        // Header is straight from logic an. No idea what each byte is doing.
        uint8_t header[13] = {0x5A, 0xFF, 0x01, 0x5A, 0x24, 0x21, 0x3D, 0x01, 0x83, 0x5A, 0xFF, 0x02, 0x5B};

        uint8_t data[144] = {0};
        uint8_t checksum = 0;

        // Tail is also from logic an. Also no idea what each byte is doing.
        uint8_t tail[4] = {0x5A, 0xFF, 0x04, 0x5D};
    } __attribute__((packed)) pls916h_packet{};

    // Copy data into packet struct
    memcpy(pls916h_packet.data, data, sizeof(pls916h_packet.data));

    // Checksum over data
    pls916h_packet.checksum = chk8_pls916h(data);

    // Send data
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    SPI.transferBytes((uint8_t *)&pls916h_packet, NULL, sizeof(pls916h_packet));
    SPI.endTransaction();

    // Use SPI peripheral to generate 8 ~3uS reset pulses by transfering at a lower
    // frequency. Only 1 pulse is really needed, but this maintains compatibility w/ AVR
    // SPI api.
    SPI.beginTransaction(SPISettings(200000, MSBFIRST, SPI_MODE0));
    SPI.transfer(0);
    SPI.endTransaction();
}


uint8_t frame[144];
void loop() {
    // on
    memset(frame, 0xFF, sizeof(frame));
    write_pls916h(frame);
    delay(1000);

    // off
    memset(frame, 0x00, sizeof(frame));
    write_pls916h(frame);
    delay(1000);
}