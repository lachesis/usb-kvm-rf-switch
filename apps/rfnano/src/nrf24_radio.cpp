#include "nrf24_radio.h"

#include <Arduino.h>
#include <SPI.h>

void Nrf24Radio::begin() {
    pinMode(CE_PIN, OUTPUT);
    pinMode(CSN_PIN, OUTPUT);
    setCe(false);
    setCsn(true);

    SPI.begin();
    SPI.setBitOrder(MSBFIRST);
    SPI.setDataMode(SPI_MODE0);
    SPI.setClockDivider(SPI_CLOCK_DIV2); // 8 MHz at F_CPU=16 MHz; radio maximum is 10 MHz.
}

void Nrf24Radio::setCe(bool high) {
    digitalWrite(CE_PIN, high ? HIGH : LOW);
}

void Nrf24Radio::setCsn(bool high) {
    digitalWrite(CSN_PIN, high ? HIGH : LOW);
}

void Nrf24Radio::transfer(const uint8_t* tx, uint8_t* rx, size_t size) {
    setCsn(false);
    for(size_t i = 0; i < size; i++) {
        uint8_t value = SPI.transfer(tx == NULL ? NRF24_CMD_NOP : tx[i]);
        if(rx != NULL) rx[i] = value;
    }
    setCsn(true);
}

uint8_t Nrf24Radio::readReg(uint8_t reg) {
    uint8_t value = 0;
    readBuf(reg, &value, 1);
    return value;
}

void Nrf24Radio::readBuf(uint8_t reg, uint8_t* data, size_t size) {
    setCsn(false);
    SPI.transfer(NRF24_CMD_R_REGISTER | (reg & 0x1F));
    for(size_t i = 0; i < size; i++) data[i] = SPI.transfer(NRF24_CMD_NOP);
    setCsn(true);
}

void Nrf24Radio::writeReg(uint8_t reg, uint8_t value) {
    uint8_t tx[] = {(uint8_t)(NRF24_CMD_W_REGISTER | (reg & 0x1F)), value};
    transfer(tx, NULL, sizeof(tx));
}

void Nrf24Radio::writeBuf(uint8_t reg, const uint8_t* data, size_t size) {
    setCsn(false);
    SPI.transfer(NRF24_CMD_W_REGISTER | (reg & 0x1F));
    for(size_t i = 0; i < size; i++) SPI.transfer(data[i]);
    setCsn(true);
}

void Nrf24Radio::command(uint8_t value) {
    transfer(&value, NULL, 1);
}
