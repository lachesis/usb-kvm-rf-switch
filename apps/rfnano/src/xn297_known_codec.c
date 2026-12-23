/* Known-configuration XN297 enhanced receiver, derived from XN297_EMU.ino (GPL-3.0+). */
#include "xn297_known_codec.h"

#include <string.h>

static uint8_t bit_reverse(uint8_t value) {
    uint8_t result = 0;
    for(uint8_t i = 0; i < 8; i++) {
        result = (result << 1) | (value & 1);
        value >>= 1;
    }
    return result;
}

static void crc16_update(Xn297KnownConfig* config, uint8_t value, uint8_t bits) {
    config->crc ^= (uint16_t)value << 8;
    while(bits--) {
        if(config->crc & 0x8000) {
            config->crc = (uint16_t)((config->crc << 1) ^ 0x1021);
        } else {
            config->crc = (uint16_t)(config->crc << 1);
        }
    }
}

static uint8_t scramble_byte(Xn297KnownConfig* config) {
    uint8_t s = config->lfsr >> 24;
    uint8_t feedback = (uint8_t)(s ^ (config->lfsr >> 8));
    config->lfsr = (config->lfsr << 8) | ((uint32_t)feedback << 4);
    return s;
}

static uint8_t unscramble_crc(Xn297KnownConfig* config, uint8_t value) {
    value ^= scramble_byte(config);
    crc16_update(config, value, 8);
    return value;
}

static uint8_t crc_scramble(Xn297KnownConfig* config, uint8_t value) {
    crc16_update(config, value, 8);
    return value ^ scramble_byte(config);
}

void xn297_known_init(Xn297KnownConfig* config, bool scrambled, bool crc_enabled) {
    memset(config, 0, sizeof(*config));
    config->scrambled = scrambled;
    config->crc_enabled = crc_enabled;
    config->lfsr = scrambled ? XN297_KNOWN_SCRAMBLE_SEED : 0;
    config->crc = 0xFFFF;
}

void xn297_known_set_address(
    Xn297KnownConfig* config,
    const uint8_t* address,
    uint8_t address_length) {
    if(address_length < 3 || address_length > 5) return;
    config->address_length = address_length;
    memcpy(config->tx_addr, address, address_length);
    config->lfsr = config->scrambled ? XN297_KNOWN_SCRAMBLE_SEED : 0;
    for(uint8_t i = address_length; i-- > 0;) {
        config->rx_addr[i] = address[i] ^ scramble_byte(config);
    }
}

int xn297_known_read_enhanced(
    Xn297KnownConfig* config,
    const uint8_t* buffer,
    size_t buffer_length,
    Xn297KnownPacket* packet) {
    if(config->address_length < 3 || config->address_length > 5) return -1;
    if(buffer_length < 4 || packet == NULL) return -1;

    memset(packet, 0, sizeof(*packet));
    config->crc = 0xFFFF;
    config->lfsr = config->scrambled ? XN297_KNOWN_SCRAMBLE_SEED : 0;

    for(uint8_t i = 0; i < config->address_length; i++) {
        unscramble_crc(config, config->rx_addr[config->address_length - i - 1]);
    }

    uint8_t pcf0 = unscramble_crc(config, buffer[0]);
    uint8_t payload_length = pcf0 >> 1;
    if(payload_length > XN297_KNOWN_MAX_PAYLOAD) return -1;
    if(buffer_length < (size_t)payload_length + 4) return -1;
    packet->payload_length = payload_length;
    packet->pid = (pcf0 & 1) << 1;

    for(uint8_t i = 0; i < payload_length; i++) {
        packet->payload[i] = bit_reverse(
            (uint8_t)((buffer[i + 1] << 2) | (buffer[i + 2] >> 6)) ^
            (uint8_t)(config->lfsr >> 22));
        uint8_t unscrambled = unscramble_crc(config, buffer[i + 1]);
        if(i == 0) {
            packet->pid |= unscrambled >> 7;
            packet->no_ack = (unscrambled & 0x7F) >> 6;
        }
    }

    crc16_update(
        config,
        (buffer[payload_length + 1] ^ (config->lfsr >> 24)) & 0xC0,
        2);

    if(!config->crc_enabled) return payload_length;

    config->crc = (uint16_t)(~config->crc ^ (config->lfsr >> 14));
    uint16_t crcxored =
        (buffer[payload_length + 1] << 10) |
        (buffer[payload_length + 2] << 2) |
        (buffer[payload_length + 3] >> 6);
    return config->crc == crcxored ? payload_length : -1;
}

int xn297_known_write_enhanced(
    Xn297KnownConfig* config,
    const uint8_t* payload,
    uint8_t payload_length,
    uint8_t pid,
    bool no_ack,
    uint8_t* output,
    size_t output_capacity) {
    if(config->address_length < 3 || config->address_length > 5) return -1;
    if(payload_length > XN297_KNOWN_MAX_PAYLOAD) return -1;
    if(payload_length > 0 && payload == NULL) return -1;
    if(output == NULL || output_capacity < 32) return -1;

    uint8_t buffer[32] = {0};
    size_t last = 0;
    config->crc = 0xFFFF;
    config->lfsr = config->scrambled ? XN297_KNOWN_SCRAMBLE_SEED : 0;

    for(uint8_t i = 0; i < config->address_length; i++) {
        buffer[last++] = crc_scramble(
            config, config->tx_addr[config->address_length - i - 1]);
    }

    buffer[last++] = crc_scramble(config, (payload_length << 1) | (pid >> 1));
    buffer[last] = (pid << 7) | (no_ack << 6);

    if(payload_length > 0) {
        buffer[last] = crc_scramble(
            config, buffer[last] | (bit_reverse(payload[0]) >> 2));
        for(uint8_t i = 0; i < payload_length - 1; i++) {
            last++;
            buffer[last] = crc_scramble(
                config,
                (bit_reverse(payload[i]) << 6) |
                (bit_reverse(payload[i + 1]) >> 2));
        }
        last++;
        buffer[last] = bit_reverse(payload[payload_length - 1]) << 6;
    }

    crc16_update(config, buffer[last], 2);
    buffer[last] ^= (config->lfsr >> 24) & 0xC0;

    if(config->crc_enabled) {
        config->crc = (uint16_t)(~config->crc ^ (config->lfsr >> 14));
        buffer[last++] |= (config->crc >> 8) >> 2;
        buffer[last++] = ((config->crc >> 8) << 6) | ((config->crc & 0xFF) >> 2);
        buffer[last++] = (config->crc & 0xFF) << 6;
    }

    if(last > output_capacity) return -1;
    memcpy(output, buffer, last);
    return (int)last;
}
