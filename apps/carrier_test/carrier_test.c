#include "nrf24_radio.h"

#include <furi.h>
#include <furi_hal_resources.h>

#include <string.h>

#define TAG "CarrierTest"
#define START_DELAY_MS 10000
#define TX_DURATION_MS 500
#define TEST_CHANNEL 54

#define RF_SETUP_CONT_WAVE 0x80
#define RF_SETUP_PLL_LOCK  0x10
#define RF_SETUP_POWER_MIN 0x00 /* Si24R1 RF_PWR=000: -12 dBm, 1 Mbps. */

int32_t carrier_test_app(void* context) {
    UNUSED(context);
    Nrf24Radio radio = {
        .handle = &furi_hal_spi_bus_handle_external,
        .ce = &gpio_ext_pb2,
    };

    furi_delay_ms(START_DELAY_MS);
    nrf24_radio_init(&radio);
    nrf24_radio_idle(&radio);
    nrf24_radio_write_reg(&radio, NRF24_REG_EN_AA, 0x00);
    nrf24_radio_write_reg(&radio, NRF24_REG_EN_RXADDR, 0x00);
    nrf24_radio_write_reg(&radio, NRF24_REG_SETUP_RETR, 0x00);
    nrf24_radio_write_reg(&radio, NRF24_REG_DYNPD, 0x00);
    nrf24_radio_write_reg(&radio, NRF24_REG_FEATURE, 0x00);
    nrf24_radio_set_channel(&radio, TEST_CHANNEL);
    nrf24_radio_write_reg(
        &radio, NRF24_REG_RF_SETUP,
        RF_SETUP_CONT_WAVE | RF_SETUP_PLL_LOCK | RF_SETUP_POWER_MIN);
    nrf24_radio_write_reg(
        &radio, NRF24_REG_CONFIG, NRF24_CONFIG_PWR_UP | NRF24_CONFIG_MASK_IRQ);
    nrf24_radio_command(&radio, NRF24_CMD_FLUSH_TX);

    /* The Si24R1 continuous-carrier path expects a nonempty TX FIFO. */
    uint8_t tx[33] = {NRF24_CMD_W_TX_PAYLOAD};
    memset(&tx[1], 0xFF, 32);
    nrf24_radio_spi_trx(&radio, tx, NULL, sizeof(tx));
    furi_delay_ms(2);

    FURI_LOG_I(TAG, "TX START ch=%u freq=%u MHz power=-12dBm duration=%ums",
               TEST_CHANNEL, 2400 + TEST_CHANNEL, TX_DURATION_MS);
    nrf24_radio_ce_set(&radio, true);
    furi_delay_ms(TX_DURATION_MS);
    nrf24_radio_ce_set(&radio, false);
    FURI_LOG_I(TAG, "TX STOP ch=%u", TEST_CHANNEL);

    nrf24_radio_deinit(&radio);
    return 0;
}
