#include "nrf24_radio.h"
#include "xn297_codec.h"

#include <furi.h>
#include <furi_hal_resources.h>

#include <string.h>

#define TAG "Xn297Promisc"
#define START_DELAY_MS      3000
#define CAPTURE_DURATION_MS 45000
#define CHANNEL_MAX         84
#define DWELL_MS            10
#define RAW_LOG_LIMIT       400

static const Nrf24Rate rates[] = {Nrf24Rate250K, Nrf24Rate1M, Nrf24Rate2M};
static const char* const rate_names[] = {"250K", "1M", "2M"};
static const uint8_t preambles[][2] = {{0xAA, 0x00}, {0x55, 0x00}};
static const char* const preamble_names[] = {"AA", "55"};
static const char* current_preamble = "AA";

static void bytes_to_hex(const uint8_t* data, size_t size, char* output) {
    static const char hex[] = "0123456789ABCDEF";
    for(size_t i = 0; i < size; i++) {
        output[i * 2] = hex[data[i] >> 4];
        output[i * 2 + 1] = hex[data[i] & 0x0F];
    }
    output[size * 2] = '\0';
}

static void configure_common(
    Nrf24Radio* radio,
    Nrf24Rate rate,
    size_t preamble_index) {
    current_preamble = preamble_names[preamble_index];
    nrf24_radio_idle(radio);
    nrf24_radio_write_reg(radio, NRF24_REG_EN_AA, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_EN_RXADDR, 0x01);
    nrf24_radio_write_reg(radio, NRF24_REG_SETUP_RETR, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_DYNPD, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_FEATURE, 0x05);
    nrf24_radio_set_rate(radio, rate);

    /* Travis Goodspeed-style promiscuous receive: illegal 2-byte AW hack. */
    nrf24_radio_write_reg(radio, NRF24_REG_SETUP_AW, 0x00);
    nrf24_radio_write_buf(
        radio, NRF24_REG_RX_ADDR_P0, preambles[preamble_index], 2);
    nrf24_radio_write_reg(radio, NRF24_REG_RX_PW_P0, XN297_MAX_PACKET_LEN);
    nrf24_radio_write_reg(radio, NRF24_REG_STATUS, 0x70);
    nrf24_radio_command(radio, NRF24_CMD_FLUSH_RX);
}

static void restart_rx(Nrf24Radio* radio, uint8_t channel) {
    nrf24_radio_ce_set(radio, false);
    nrf24_radio_set_channel(radio, channel);
    nrf24_radio_write_reg(radio, NRF24_REG_STATUS, 0x70);
    nrf24_radio_command(radio, NRF24_CMD_FLUSH_RX);
    nrf24_radio_write_reg(
        radio, NRF24_REG_CONFIG, NRF24_CONFIG_PWR_UP | NRF24_CONFIG_PRIM_RX);
    furi_delay_us(130);
    nrf24_radio_ce_set(radio, true);
}

static bool log_candidate(
    const uint8_t* raw,
    size_t rate_index,
    uint8_t channel,
    uint8_t address_length) {
    Xn297Packet packet = {0};
    memcpy(packet.raw, raw, XN297_MAX_PACKET_LEN);
    packet.address_length = address_length;
    if(!xn297_process_packet(&packet)) return false;

    char raw_hex[XN297_MAX_PACKET_LEN * 2 + 1];
    char decoded_hex[XN297_MAX_PACKET_LEN * 2 + 1];
    bytes_to_hex(packet.raw, sizeof(packet.raw), raw_hex);
    bytes_to_hex(packet.decoded, packet.packet_length, decoded_hex);
    FURI_LOG_I(
        TAG,
        "VALID rate=%s ch=%u pre=%s AL=%u len=%u scr=%u enh=%u pid=%u noack=%u",
        rate_names[rate_index],
        channel,
        current_preamble,
        packet.address_length,
        packet.packet_length,
        packet.scrambled,
        packet.enhanced,
        packet.pid,
        packet.no_ack);
    FURI_LOG_I(TAG, "RAW %s", raw_hex);
    FURI_LOG_I(TAG, "DEC %s", decoded_hex);
    return true;
}

static bool process_raw(
    const uint8_t* raw,
    size_t rate_index,
    uint8_t channel,
    uint32_t* candidate_count) {
    bool any = false;
    for(uint8_t address_length = 3; address_length <= 5; address_length++) {
        if(log_candidate(raw, rate_index, channel, address_length)) {
            any = true;
            (*candidate_count)++;
        }
    }
    return any;
}

static void log_raw_packet(
    const uint8_t* raw,
    size_t rate_index,
    uint8_t channel,
    uint32_t packet_count) {
    if(packet_count > RAW_LOG_LIMIT) return;
    char raw_hex[XN297_MAX_PACKET_LEN * 2 + 1];
    bytes_to_hex(raw, XN297_MAX_PACKET_LEN, raw_hex);
    FURI_LOG_I(
        TAG,
        "PRAW rate=%s ch=%u pre=%s count=%lu RAW %s",
        rate_names[rate_index],
        channel,
        current_preamble,
        (unsigned long)packet_count,
        raw_hex);
}

int32_t xn297_promisc_app(void* context) {
    UNUSED(context);
    Nrf24Radio radio = {
        .handle = &furi_hal_spi_bus_handle_external,
        .ce = &gpio_ext_pb2,
    };
    uint32_t packet_count = 0;
    uint32_t candidate_count = 0;
    uint32_t bad_count = 0;

    furi_delay_ms(START_DELAY_MS);
    FURI_LOG_I(
        TAG,
        "Starting promiscuous passive capture for %lu ms; no TX",
        (unsigned long)CAPTURE_DURATION_MS);

    nrf24_radio_init(&radio);
    uint32_t started = furi_get_tick();
    uint32_t duration_ticks = furi_ms_to_ticks(CAPTURE_DURATION_MS);
    bool running = true;

    while(running) {
        for(size_t preamble_index = 0;
            preamble_index < COUNT_OF(preambles) && running;
            preamble_index++) {
            for(size_t rate_index = 0; rate_index < COUNT_OF(rates) && running; rate_index++) {
                configure_common(&radio, rates[rate_index], preamble_index);
                FURI_LOG_I(
                    TAG,
                    "Scanning pre=%s rate=%s",
                    preamble_names[preamble_index],
                    rate_names[rate_index]);

                for(uint8_t channel = 0; channel <= CHANNEL_MAX && running; channel++) {
                    restart_rx(&radio, channel);
                    furi_delay_ms(DWELL_MS);

                    uint8_t status = nrf24_radio_read_reg(&radio, NRF24_REG_STATUS);
                    if(status & NRF24_STATUS_RX_DR) {
                        uint8_t raw[XN297_MAX_PACKET_LEN];
                        nrf24_radio_read_payload(&radio, raw, sizeof(raw));
                        packet_count++;
                        log_raw_packet(raw, rate_index, channel, packet_count);
                        restart_rx(&radio, channel);

                        if(!process_raw(raw, rate_index, channel, &candidate_count)) {
                            bad_count++;
                        }
                    }

                    if(furi_get_tick() - started >= duration_ticks) running = false;
                }
            }
        }
    }

    nrf24_radio_deinit(&radio);
    FURI_LOG_I(
        TAG,
        "Capture complete: RX_DR=%lu candidates=%lu bad=%lu raw_logged=%lu",
        (unsigned long)packet_count,
        (unsigned long)candidate_count,
        (unsigned long)bad_count,
        (unsigned long)(packet_count < RAW_LOG_LIMIT ? packet_count : RAW_LOG_LIMIT));
    return 0;
}
