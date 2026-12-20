#pragma once

#include <furi_hal_spi.h>
#include <furi_hal_gpio.h>

#include <stdbool.h>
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
#define NRF24_REG_RPD         0x09
#define NRF24_REG_RX_ADDR_P0  0x0A
#define NRF24_REG_TX_ADDR     0x10
#define NRF24_REG_RX_PW_P0    0x11
#define NRF24_REG_FIFO_STATUS 0x17
#define NRF24_REG_DYNPD       0x1C
#define NRF24_REG_FEATURE     0x1D

#define NRF24_CMD_R_REGISTER     0x00
#define NRF24_CMD_W_REGISTER     0x20
#define NRF24_CMD_R_RX_PAYLOAD   0x61
#define NRF24_CMD_W_TX_PAYLOAD   0xA0
#define NRF24_CMD_FLUSH_TX       0xE1
#define NRF24_CMD_FLUSH_RX       0xE2
#define NRF24_CMD_NOP            0xFF

#define NRF24_STATUS_RX_DR  0x40
#define NRF24_STATUS_TX_DS  0x20
#define NRF24_STATUS_MAX_RT 0x10

#define NRF24_CONFIG_PRIM_RX  0x01
#define NRF24_CONFIG_PWR_UP   0x02
#define NRF24_CONFIG_CRCO     0x04
#define NRF24_CONFIG_EN_CRC   0x08
#define NRF24_CONFIG_MASK_IRQ 0x70

typedef enum {
    Nrf24Rate250K,
    Nrf24Rate1M,
    Nrf24Rate2M,
} Nrf24Rate;

typedef struct {
    const FuriHalSpiBusHandle* handle;
    const GpioPin* ce;
} Nrf24Radio;

void nrf24_radio_init(Nrf24Radio* radio);
void nrf24_radio_deinit(Nrf24Radio* radio);

void nrf24_radio_spi_trx(
    Nrf24Radio* radio,
    const uint8_t* tx,
    uint8_t* rx,
    size_t size);
uint8_t nrf24_radio_read_reg(Nrf24Radio* radio, uint8_t reg);
void nrf24_radio_read_buf(Nrf24Radio* radio, uint8_t reg, uint8_t* data, size_t size);
void nrf24_radio_write_reg(Nrf24Radio* radio, uint8_t reg, uint8_t value);
void nrf24_radio_write_buf(
    Nrf24Radio* radio,
    uint8_t reg,
    const uint8_t* data,
    size_t size);
void nrf24_radio_command(Nrf24Radio* radio, uint8_t command);

void nrf24_radio_ce_set(Nrf24Radio* radio, bool high);
void nrf24_radio_idle(Nrf24Radio* radio);
void nrf24_radio_set_channel(Nrf24Radio* radio, uint8_t channel);
void nrf24_radio_set_rate(Nrf24Radio* radio, Nrf24Rate rate);
void nrf24_radio_set_address_width(Nrf24Radio* radio, uint8_t bytes);
void nrf24_radio_set_rx_address(Nrf24Radio* radio, const uint8_t* address, uint8_t bytes);
void nrf24_radio_set_tx_address(Nrf24Radio* radio, const uint8_t* address, uint8_t bytes);
void nrf24_radio_read_payload(Nrf24Radio* radio, uint8_t* payload, size_t size);
