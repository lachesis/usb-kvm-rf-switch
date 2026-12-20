#include "nrf24_radio.h"
#include "xn297_known_codec.h"

#include <furi.h>
#include <furi_hal_resources.h>

#define TAG "Xn297Known"
#define START_DELAY_MS      3000
#define CAPTURE_DURATION_MS 45000
#define DWELL_MS            1000
#define RX_PAYLOAD_BYTES    12
#define BAD_LOG_LIMIT       10

static const uint8_t channels[] = {4, 19, 54, 69};

static void bytes_to_hex(const uint8_t* data, size_t size, char* output) {
    static const char hex[] = "0123456789ABCDEF";
    for(size_t i = 0; i < size; i++) {
        output[i * 2] = hex[data[i] >> 4];
        output[i * 2 + 1] = hex[data[i] & 0x0F];
    }
    output[size * 2] = '\0';
}

static void configure_common(Nrf24Radio* radio, const Xn297KnownConfig* config) {
    nrf24_radio_idle(radio);
    nrf24_radio_write_reg(radio, NRF24_REG_EN_AA, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_EN_RXADDR, 0x01);
    nrf24_radio_write_reg(radio, NRF24_REG_SETUP_RETR, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_DYNPD, 0x00);
    nrf24_radio_write_reg(radio, NRF24_REG_FEATURE, 0x01);
    nrf24_radio_set_rate(radio, Nrf24Rate1M);
    nrf24_radio_set_address_width(radio, config->address_length);
    nrf24_radio_write_buf(
        radio, NRF24_REG_RX_ADDR_P0, config->rx_addr, config->address_length);
    nrf24_radio_write_reg(radio, NRF24_REG_RX_PW_P0, RX_PAYLOAD_BYTES);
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

int32_t xn297_known_app(void* context) {
    UNUSED(context);
    static const uint8_t address[] = {0x55, 0x55, 0x55, 0x55};
    Nrf24Radio radio = {
        .handle = &furi_hal_spi_bus_handle_external,
        .ce = &gpio_ext_pb2,
    };
    Xn297KnownConfig config;
    xn297_known_init(&config, true, true);
    xn297_known_set_address(&config, address, sizeof(address));

    uint32_t packet_count = 0;
    uint32_t valid_count = 0;
    uint32_t bad_count = 0;
    furi_delay_ms(START_DELAY_MS);
    FURI_LOG_I(TAG, "Starting known-config enhanced XN297 receiver; no TX");
    FURI_LOG_I(
        TAG,
        "Address %02X%02X%02X%02X RX register %02X%02X%02X%02X",
        address[0], address[1], address[2], address[3],
        config.rx_addr[0], config.rx_addr[1], config.rx_addr[2], config.rx_addr[3]);

    nrf24_radio_init(&radio);
    configure_common(&radio, &config);
    uint32_t started = furi_get_tick();
    uint32_t duration_ticks = furi_ms_to_ticks(CAPTURE_DURATION_MS);
    bool running = true;

    while(running) {
        for(size_t index = 0; index < COUNT_OF(channels) && running; index++) {
            uint8_t channel = channels[index];
            restart_rx(&radio, channel);
            furi_delay_ms(DWELL_MS);
            uint8_t status = nrf24_radio_read_reg(&radio, NRF24_REG_STATUS);
            if(status & NRF24_STATUS_RX_DR) {
                uint8_t raw[RX_PAYLOAD_BYTES];
                nrf24_radio_read_payload(&radio, raw, sizeof(raw));
                packet_count++;
                restart_rx(&radio, channel);

                Xn297KnownPacket packet;
                int result = xn297_known_read_enhanced(&config, raw, sizeof(raw), &packet);
                if(result == 8) {
                    valid_count++;
                    char raw_hex[RX_PAYLOAD_BYTES * 2 + 1];
                    char payload_hex[XN297_KNOWN_MAX_PAYLOAD * 2 + 1];
                    bytes_to_hex(raw, sizeof(raw), raw_hex);
                    bytes_to_hex(packet.payload, packet.payload_length, payload_hex);
                    FURI_LOG_I(
                        TAG,
                        "VALID ch=%u (%u MHz) len=%u pid=%u noack=%u",
                        channel,
                        2400 + channel,
                        packet.payload_length,
                        packet.pid,
                        packet.no_ack);
                    FURI_LOG_I(TAG, "PAYLOAD %s", payload_hex);
                    FURI_LOG_I(TAG, "RAW %s", raw_hex);
                } else if(result >= 0) {
                    FURI_LOG_I(
                        TAG, "OTHER ch=%u len=%d pid=%u noack=%u",
                        channel, result, packet.pid, packet.no_ack);
                } else {
                    bad_count++;
                    if(bad_count <= BAD_LOG_LIMIT) {
                        char raw_hex[RX_PAYLOAD_BYTES * 2 + 1];
                        bytes_to_hex(raw, sizeof(raw), raw_hex);
                        FURI_LOG_I(
                            TAG, "BAD ch=%u count=%lu RAW %s",
                            channel, (unsigned long)bad_count, raw_hex);
                    }
                }
            }
            if(furi_get_tick() - started >= duration_ticks) running = false;
        }
    }

    nrf24_radio_deinit(&radio);
    FURI_LOG_I(
        TAG,
        "Capture complete: RX_DR=%lu valid=%lu bad=%lu; radio powered down",
        (unsigned long)packet_count,
        (unsigned long)valid_count,
        (unsigned long)bad_count);
    return 0;
}
