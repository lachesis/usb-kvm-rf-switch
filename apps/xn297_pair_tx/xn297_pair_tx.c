#include "nrf24_radio.h"
#include "xn297_known_codec.h"

#include <furi.h>
#include <furi_hal_resources.h>

#include <string.h>

#define TAG "Xn297PairTx"
#define START_DELAY_MS 3000
#define CYCLE_COUNT 5
#define CYCLE_PERIOD_MS 46
#define PAIR_GAP_MS 4
#define TX_TIMEOUT_MS 2

static const uint8_t address[] = {0x55, 0x55, 0x55, 0x55};
static const uint8_t payload[] = {0xC3, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x05, 0xFA};
static const uint8_t channels[] = {69, 54};
static const uint8_t pids[] = {2, 0};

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
    nrf24_radio_set_address_width(radio, 4);
    nrf24_radio_write_buf(radio, NRF24_REG_TX_ADDR, preamble, sizeof(preamble));
    nrf24_radio_write_reg(radio, NRF24_REG_STATUS, 0x70);
    nrf24_radio_command(radio, NRF24_CMD_FLUSH_TX);
    nrf24_radio_command(radio, NRF24_CMD_FLUSH_RX);
}

static bool send_packet(
    Nrf24Radio* radio,
    Xn297KnownConfig* config,
    uint8_t channel,
    uint8_t pid) {
    uint8_t raw[32];
    int raw_length = xn297_known_write_enhanced(
        config, payload, sizeof(payload), pid, false, raw, sizeof(raw));
    if(raw_length != 16) return false;

    nrf24_radio_ce_set(radio, false);
    nrf24_radio_set_channel(radio, channel);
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

int32_t xn297_pair_tx_app(void* context) {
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
        "TX START cycles=%u period=%ums pair=69/PID2>54/PID0 gap=%ums power=-12dBm payload=C30077C2807F05FA",
        CYCLE_COUNT,
        CYCLE_PERIOD_MS,
        PAIR_GAP_MS);

    uint32_t started = furi_get_tick();
    for(uint8_t cycle = 0; cycle < CYCLE_COUNT; cycle++) {
        uint32_t cycle_start = started + furi_ms_to_ticks(cycle * CYCLE_PERIOD_MS);
        for(uint8_t hop = 0; hop < 2; hop++) {
            uint32_t target = cycle_start + furi_ms_to_ticks(hop * PAIR_GAP_MS);
            while(furi_get_tick() < target) {
            }
            if(!send_packet(&radio, &config, channels[hop], pids[hop])) {
                FURI_LOG_W(TAG, "Cycle %u channel %u was not confirmed", cycle, channels[hop]);
            }
        }
    }

    FURI_LOG_I(TAG, "TX STOP");
    nrf24_radio_deinit(&radio);
    return 0;
}
