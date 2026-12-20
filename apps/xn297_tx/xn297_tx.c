#include "nrf24_radio.h"
#include "xn297_known_codec.h"

#include <furi.h>
#include <furi_hal_resources.h>

#include <string.h>

#define TAG "Xn297Tx"
#define START_DELAY_MS 10000
#define TEST_CHANNEL   54
#define PACKET_COUNT   10
#define PACKET_PERIOD_MS 46
#define TX_TIMEOUT_MS  2

static const uint8_t address[] = {0x55, 0x55, 0x55, 0x55};
static const uint8_t payload[] = {0xC3, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x05, 0xFA};

static void configure_radio(Nrf24Radio* radio) {
    static const uint8_t preamble[5] = {0x55, 0x0F, 0x71, 0x0C, 0x00};

    nrf24_radio_init(radio);
    nrf24_radio_idle(radio);
    nrf24_radio_write_reg(radio, NRF24_REG_EN_AA, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_EN_RXADDR, 0x01);
    nrf24_radio_write_reg(radio, NRF24_REG_SETUP_RETR, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_DYNPD, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_FEATURE, 0x01);
    nrf24_radio_write_reg(radio, NRF24_REG_RF_SETUP, 0x00); /* 1 Mbps, -12 dBm. */
    nrf24_radio_set_channel(radio, TEST_CHANNEL);
    nrf24_radio_set_address_width(radio, 4);
    nrf24_radio_write_buf(radio, NRF24_REG_TX_ADDR, preamble, sizeof(preamble));
    nrf24_radio_write_reg(radio, NRF24_REG_STATUS, 0x70);
    nrf24_radio_command(radio, NRF24_CMD_FLUSH_TX);
    nrf24_radio_command(radio, NRF24_CMD_FLUSH_RX);
}

static bool send_packet(Nrf24Radio* radio, Xn297KnownConfig* config, uint8_t pid) {
    uint8_t raw[32];
    int raw_length = xn297_known_write_enhanced(
        config, payload, sizeof(payload), pid, false, raw, sizeof(raw));
    if(raw_length != 16) return false;

    nrf24_radio_ce_set(radio, false);
    nrf24_radio_write_reg(radio, NRF24_REG_STATUS, 0x70);
    nrf24_radio_command(radio, NRF24_CMD_FLUSH_TX);
    nrf24_radio_write_reg(radio, NRF24_REG_CONFIG, NRF24_CONFIG_PWR_UP);

    uint8_t tx[17] = {NRF24_CMD_W_TX_PAYLOAD};
    memcpy(&tx[1], raw, 16);
    nrf24_radio_spi_trx(radio, tx, NULL, sizeof(tx));
    furi_delay_us(130);
    nrf24_radio_ce_set(radio, true);

    uint32_t started = furi_get_tick();
    bool sent = false;
    while(furi_get_tick() - started < furi_ms_to_ticks(TX_TIMEOUT_MS)) {
        if(nrf24_radio_read_reg(radio, NRF24_REG_STATUS) & NRF24_STATUS_TX_DS) {
            sent = true;
            break;
        }
    }
    nrf24_radio_ce_set(radio, false);
    nrf24_radio_write_reg(radio, NRF24_REG_CONFIG, 0x00);
    return sent;
}

int32_t xn297_tx_app(void* context) {
    UNUSED(context);
    Nrf24Radio radio = {
        .handle = &furi_hal_spi_bus_handle_external,
        .ce = &gpio_ext_pb2,
    };
    Xn297KnownConfig config;
    xn297_known_init(&config, true, true);
    xn297_known_set_address(&config, address, sizeof(address));

    furi_delay_ms(START_DELAY_MS);
    configure_radio(&radio);
    FURI_LOG_I(
        TAG,
        "TX START ch=%u freq=%u MHz packets=%u period=%ums power=-12dBm payload=C30077C2807F05FA",
        TEST_CHANNEL,
        2400 + TEST_CHANNEL,
        PACKET_COUNT,
        PACKET_PERIOD_MS);

    uint32_t started = furi_get_tick();
    for(uint8_t i = 0; i < PACKET_COUNT; i++) {
        if(!send_packet(&radio, &config, i & 3)) {
            FURI_LOG_W(TAG, "Packet %u was not confirmed", i);
        }
        uint32_t target = started + furi_ms_to_ticks((i + 1) * PACKET_PERIOD_MS);
        while(furi_get_tick() < target) {
        }
    }

    FURI_LOG_I(TAG, "TX STOP ch=%u", TEST_CHANNEL);
    nrf24_radio_deinit(&radio);
    return 0;
}
