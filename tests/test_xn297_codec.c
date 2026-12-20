#include "xn297_codec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint16_t crc;
    uint32_t lfsr;
} Encoder;

static void fail(const char* message) {
    fprintf(stderr, "FAIL: %s\n", message);
    exit(1);
}

static void check(bool condition, const char* message) {
    if(!condition) fail(message);
}

static uint8_t enc_scramble_byte(Encoder* enc) {
    uint8_t s = enc->lfsr >> 24;
    uint8_t feedback = (uint8_t)(s ^ (enc->lfsr >> 8));
    enc->lfsr = (enc->lfsr << 8) | ((uint32_t)feedback << 4);
    return s;
}

static void enc_init(Encoder* enc, bool scrambled) {
    enc->crc = 0xFFFF;
    enc->lfsr = scrambled ? XN297_SCRAMBLE_SEED : 0;
}

static uint8_t enc_crc_scramble(Encoder* enc, uint8_t value) {
    xn297_crc16_update(&enc->crc, value, 8);
    return value ^ enc_scramble_byte(enc);
}

static size_t encode_normal(
    uint8_t* raw,
    const uint8_t* address,
    uint8_t address_length,
    const uint8_t* payload,
    uint8_t payload_length,
    bool scrambled) {
    Encoder enc;
    enc_init(&enc, scrambled);
    size_t last = 0;

    for(uint8_t i = 0; i < address_length; i++) {
        raw[last++] = enc_crc_scramble(&enc, address[address_length - i - 1]);
    }
    for(uint8_t i = 0; i < payload_length; i++) {
        raw[last++] = enc_crc_scramble(&enc, xn297_bit_reverse(payload[i]));
    }

    uint16_t crc = (uint16_t)(~enc.crc ^ (enc.lfsr >> 16));
    raw[last++] = crc >> 8;
    raw[last++] = crc & 0xFF;
    return last;
}

static size_t encode_enhanced(
    uint8_t* raw,
    const uint8_t* address,
    uint8_t address_length,
    const uint8_t* payload,
    uint8_t payload_length,
    bool scrambled,
    uint8_t pid,
    bool no_ack) {
    Encoder enc;
    enc_init(&enc, scrambled);
    size_t last = 0;

    for(uint8_t i = 0; i < address_length; i++) {
        raw[last++] = enc_crc_scramble(&enc, address[address_length - i - 1]);
    }

    raw[last++] = enc_crc_scramble(&enc, (payload_length << 1) | (pid >> 1));
    raw[last] = (pid << 7) | (no_ack << 6);
    raw[last] = enc_crc_scramble(
        &enc, raw[last] | (xn297_bit_reverse(payload[0]) >> 2));

    for(uint8_t i = 0; i < payload_length - 1; i++) {
        last++;
        raw[last] = enc_crc_scramble(
            &enc,
            (xn297_bit_reverse(payload[i]) << 6) |
                (xn297_bit_reverse(payload[i + 1]) >> 2));
    }

    last++;
    raw[last] = xn297_bit_reverse(payload[payload_length - 1]) << 6;
    xn297_crc16_update(&enc.crc, raw[last], 2);
    raw[last] ^= (enc.lfsr >> 24) & 0xC0;

    uint16_t crc = (uint16_t)(~enc.crc ^ (enc.lfsr >> 14));
    raw[last++] |= (crc >> 8) >> 2;
    raw[last++] = ((crc >> 8) << 6) | ((crc & 0xFF) >> 2);
    raw[last++] = (crc & 0xFF) << 6;
    return last;
}

static void test_scramble(void) {
    static const uint8_t expected[] = {
        0xE3, 0xB1, 0x4B, 0xEA, 0x85, 0xBC,
        0xE5, 0x66, 0x0D, 0xAE, 0x8C, 0x88,
    };
    uint8_t actual[sizeof(expected)];
    xn297_generate_scramble(actual, sizeof(actual));
    check(memcmp(actual, expected, sizeof(expected)) == 0, "whitening sequence");
}

static void test_normal(void) {
    static const uint8_t address[] = {0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t payload[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF};

    for(uint8_t address_length = 3; address_length <= 5; address_length++) {
        for(uint8_t scrambled = 0; scrambled <= 1; scrambled++) {
            Xn297Packet packet = {0};
            packet.address_length = address_length;
            size_t raw_length = encode_normal(
                packet.raw, address, address_length, payload, sizeof(payload), scrambled);
            check(raw_length == address_length + sizeof(payload) + 2, "normal encoded length");
            check(xn297_process_packet(&packet), "normal packet rejected");
            check(!packet.enhanced, "normal packet marked enhanced");
            check(packet.scrambled == scrambled, "normal scrambling flag");
            check(packet.address_length == address_length, "normal address length");
            check(packet.packet_length == address_length + sizeof(payload), "normal decoded length");
            check(memcmp(packet.decoded, address, address_length) == 0, "normal address");
            check(
                memcmp(packet.decoded + address_length, payload, sizeof(payload)) == 0,
                "normal payload");
        }
    }
}

static void test_enhanced(void) {
    static const uint8_t address[] = {0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t payload[] = {0x01, 0x23, 0x45, 0x67};

    for(uint8_t address_length = 3; address_length <= 5; address_length++) {
        for(uint8_t scrambled = 0; scrambled <= 1; scrambled++) {
            Xn297Packet packet = {0};
            packet.address_length = 5; /* Exercise enhanced address-length correction. */
            size_t raw_length = encode_enhanced(
                packet.raw,
                address,
                address_length,
                payload,
                sizeof(payload),
                scrambled,
                2,
                true);
            check(raw_length == address_length + sizeof(payload) + 4, "enhanced encoded length");
            check(xn297_process_packet(&packet), "enhanced packet rejected");
            check(packet.enhanced, "enhanced packet not detected");
            check(packet.scrambled == scrambled, "enhanced scrambling flag");
            check(packet.address_length == address_length, "enhanced address length");
            check(packet.packet_length == address_length + sizeof(payload), "enhanced decoded length");
            check(packet.pid == 2, "enhanced PID");
            check(packet.no_ack, "enhanced NO_ACK");
            check(memcmp(packet.decoded, address, address_length) == 0, "enhanced address");
            check(
                memcmp(packet.decoded + address_length, payload, sizeof(payload)) == 0,
                "enhanced payload");
        }
    }
}

int main(void) {
    test_scramble();
    test_normal();
    test_enhanced();
    puts("All XN297 codec tests passed");
    return 0;
}
