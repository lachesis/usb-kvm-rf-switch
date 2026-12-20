#include "nrf24_radio.h"

#include <furi.h>
#include <furi_hal_resources.h>

#include <string.h>

#define SPI_TIMEOUT_MS 100

static void cs_set(Nrf24Radio* radio, bool high) {
    furi_hal_gpio_write(radio->handle->cs, high);
}

void nrf24_radio_spi_trx(
    Nrf24Radio* radio,
    const uint8_t* tx,
    uint8_t* rx,
    size_t size) {
    cs_set(radio, false);
    bool ok = furi_hal_spi_bus_trx(
        radio->handle, (uint8_t*)tx, rx, size, SPI_TIMEOUT_MS);
    cs_set(radio, true);
    if(!ok) FURI_LOG_W("NrfRadio", "SPI transaction failed");
}

uint8_t nrf24_radio_read_reg(Nrf24Radio* radio, uint8_t reg) {
    uint8_t value = 0;
    nrf24_radio_read_buf(radio, reg, &value, 1);
    return value;
}

void nrf24_radio_read_buf(
    Nrf24Radio* radio,
    uint8_t reg,
    uint8_t* data,
    size_t size) {
    furi_check(size > 0 && size <= 32);
    uint8_t tx[33] = {NRF24_CMD_R_REGISTER | (reg & 0x1F)};
    uint8_t rx[33] = {0};
    nrf24_radio_spi_trx(radio, tx, rx, size + 1);
    memcpy(data, &rx[1], size);
}

void nrf24_radio_write_reg(Nrf24Radio* radio, uint8_t reg, uint8_t value) {
    uint8_t tx[2] = {(uint8_t)(NRF24_CMD_W_REGISTER | (reg & 0x1F)), value};
    nrf24_radio_spi_trx(radio, tx, NULL, sizeof(tx));
}

void nrf24_radio_write_buf(
    Nrf24Radio* radio,
    uint8_t reg,
    const uint8_t* data,
    size_t size) {
    furi_check(size > 0 && size <= 32);
    uint8_t tx[33] = {(uint8_t)(NRF24_CMD_W_REGISTER | (reg & 0x1F))};
    memcpy(&tx[1], data, size);
    nrf24_radio_spi_trx(radio, tx, NULL, size + 1);
}

void nrf24_radio_command(Nrf24Radio* radio, uint8_t command) {
    nrf24_radio_spi_trx(radio, &command, NULL, 1);
}

void nrf24_radio_init(Nrf24Radio* radio) {
    furi_hal_gpio_init(radio->ce, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    nrf24_radio_ce_set(radio, false);

    /* The PINGEQUA nRF24-only V1.1 board uses PA4, not the Extra 7/PC3 route. */
    furi_hal_gpio_init(
        &gpio_ext_pc3, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    furi_hal_gpio_write(&gpio_ext_pc3, true);

    furi_hal_spi_bus_handle_init(radio->handle);
    furi_hal_spi_acquire(radio->handle);
    cs_set(radio, true);
    nrf24_radio_idle(radio);
}

void nrf24_radio_deinit(Nrf24Radio* radio) {
    nrf24_radio_idle(radio);
    furi_hal_spi_release(radio->handle);
    furi_hal_spi_bus_handle_deinit(radio->handle);
    furi_hal_gpio_init(radio->ce, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    furi_hal_gpio_init(&gpio_ext_pc3, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
}

void nrf24_radio_ce_set(Nrf24Radio* radio, bool high) {
    furi_hal_gpio_write(radio->ce, high);
}

void nrf24_radio_idle(Nrf24Radio* radio) {
    nrf24_radio_ce_set(radio, false);
    nrf24_radio_write_reg(radio, NRF24_REG_CONFIG, 0x00);
}

void nrf24_radio_set_channel(Nrf24Radio* radio, uint8_t channel) {
    furi_check(channel < 126);
    nrf24_radio_write_reg(radio, NRF24_REG_RF_CH, channel);
}

void nrf24_radio_set_rate(Nrf24Radio* radio, Nrf24Rate rate) {
    uint8_t setup = nrf24_radio_read_reg(radio, NRF24_REG_RF_SETUP);
    setup &= ~0x28;
    if(rate == Nrf24Rate250K) setup |= 0x20;
    if(rate == Nrf24Rate2M) setup |= 0x08;
    nrf24_radio_write_reg(radio, NRF24_REG_RF_SETUP, setup);
}

void nrf24_radio_set_address_width(Nrf24Radio* radio, uint8_t bytes) {
    furi_check(bytes >= 3 && bytes <= 5);
    nrf24_radio_write_reg(radio, NRF24_REG_SETUP_AW, bytes - 2);
}

void nrf24_radio_set_rx_address(
    Nrf24Radio* radio,
    const uint8_t* address,
    uint8_t bytes) {
    nrf24_radio_set_address_width(radio, bytes);
    nrf24_radio_write_buf(radio, NRF24_REG_RX_ADDR_P0, address, bytes);
}

void nrf24_radio_set_tx_address(
    Nrf24Radio* radio,
    const uint8_t* address,
    uint8_t bytes) {
    nrf24_radio_set_address_width(radio, bytes);
    nrf24_radio_write_buf(radio, NRF24_REG_TX_ADDR, address, bytes);
}

void nrf24_radio_read_payload(Nrf24Radio* radio, uint8_t* payload, size_t size) {
    furi_check(size > 0 && size <= 32);
    uint8_t tx[33] = {NRF24_CMD_R_RX_PAYLOAD};
    uint8_t rx[33] = {0};
    nrf24_radio_spi_trx(radio, tx, rx, size + 1);
    memcpy(payload, &rx[1], size);
}
