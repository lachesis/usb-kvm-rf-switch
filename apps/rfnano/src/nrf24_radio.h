#pragma once

#include <stddef.h>
#include <stdint.h>

#define NRF24_REG_CONFIG      0x00
#define NRF24_REG_EN_AA       0x01
#define NRF24_REG_EN_RXADDR   0x02
#define NRF24_REG_SETUP_AW    0x03
#define NRF24_REG_SETUP_RETR  0x04
#define NRF24_REG_RF_CH       0x05
#define NRF24_REG_RF_SETUP    0x06
#define NRF24_REG_STATUS      0x07
#define NRF24_REG_TX_ADDR     0x10
#define NRF24_REG_FIFO_STATUS 0x17
#define NRF24_REG_DYNPD       0x1C
#define NRF24_REG_FEATURE     0x1D

#define NRF24_CMD_R_REGISTER   0x00
#define NRF24_CMD_W_REGISTER   0x20
#define NRF24_CMD_W_TX_PAYLOAD 0xA0
#define NRF24_CMD_FLUSH_TX     0xE1
#define NRF24_CMD_FLUSH_RX     0xE2
#define NRF24_CMD_NOP          0xFF

#define NRF24_STATUS_RX_DR  0x40
#define NRF24_STATUS_TX_DS  0x20
#define NRF24_STATUS_MAX_RT 0x10

#define NRF24_CONFIG_PRIM_RX  0x01
#define NRF24_CONFIG_PWR_UP   0x02
#define NRF24_CONFIG_CRCO     0x04
#define NRF24_CONFIG_EN_CRC   0x08

class Nrf24Radio {
public:
    // RF-Nano Rev V3.0: CE=D7, CSN=D8, SCK=D13, MOSI=D11, MISO=D12.
    static const uint8_t CE_PIN = 7;
    static const uint8_t CSN_PIN = 8;

    void begin();
    void setCe(bool high);
    void transfer(const uint8_t* tx, uint8_t* rx, size_t size);
    uint8_t readReg(uint8_t reg);
    void readBuf(uint8_t reg, uint8_t* data, size_t size);
    void writeReg(uint8_t reg, uint8_t value);
    void writeBuf(uint8_t reg, const uint8_t* data, size_t size);
    void command(uint8_t command);

private:
    void setCsn(bool high);
};
