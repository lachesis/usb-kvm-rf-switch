#include "xn297_known_codec.h"

#include <stdio.h>
#include <string.h>

static int failures = 0;

static void check(int condition, const char* message) {
    if(!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        failures++;
    }
}

static void test_packet(const char* name, const uint8_t* raw, uint8_t expected_pid) {
    static const uint8_t address[] = {0x55, 0x55, 0x55, 0x55};
    static const uint8_t expected_payload[] = {0x73, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x08, 0xF7};
    static const uint8_t expected_rx_addr[] = {0xBF, 0x1E, 0xE4, 0xB6};
    Xn297KnownConfig config;
    Xn297KnownPacket packet;

    xn297_known_init(&config, true, true);
    xn297_known_set_address(&config, address, sizeof(address));
    check(config.address_length == 4, "address length");
    check(memcmp(config.rx_addr, expected_rx_addr, 4) == 0, "scrambled RX address");

    int result = xn297_known_read_enhanced(&config, raw, 12, &packet);
    check(result == 8, name);
    check(packet.payload_length == 8, "payload length");
    check(packet.pid == expected_pid, "PID");
    check(!packet.no_ack, "NO_ACK");
    check(memcmp(packet.payload, expected_payload, 8) == 0, "payload bytes");
}

static void test_encoder(const char* name, const uint8_t* expected, uint8_t pid) {
    static const uint8_t address[] = {0x55, 0x55, 0x55, 0x55};
    static const uint8_t payload[] = {0x73, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x08, 0xF7};
    Xn297KnownConfig config;
    Xn297KnownPacket decoded;
    uint8_t output[32];

    xn297_known_init(&config, true, true);
    xn297_known_set_address(&config, address, sizeof(address));
    int length = xn297_known_write_enhanced(&config, payload, sizeof(payload), pid, false, output, sizeof(output));
    check(length == 16, name);
    check(memcmp(output, expected, 15) == 0, "encoder exact significant bytes");
    check((output[15] & 0xC0) == (expected[15] & 0xC0), "encoder final significant bits");

    int result = xn297_known_read_enhanced(&config, output + 4, 12, &decoded);
    check(result == 8, "encoder round-trip length");
    check(decoded.pid == pid, "encoder round-trip PID");
    check(memcmp(decoded.payload, payload, sizeof(payload)) == 0, "encoder round-trip payload");
}

int main(void) {
    static const uint8_t raw2468[] = {
        0x94, 0x8F, 0x65, 0x5D, 0x9D, 0x6E, 0xF3, 0x0C, 0x29, 0xA6, 0xD4, 0x14,
    };
    static const uint8_t raw2453[] = {
        0x95, 0x8F, 0x65, 0x5D, 0x9D, 0x6E, 0xF3, 0x0C, 0x29, 0x81, 0xEF, 0xD4,
    };
    static const uint8_t full2468[] = {
        0xB6, 0xE4, 0x1E, 0xBF, 0x94, 0x8F, 0x65, 0x5D,
        0x9D, 0x6E, 0xF3, 0x0C, 0x29, 0xA6, 0xD4, 0x14,
    };
    static const uint8_t full2453[] = {
        0xB6, 0xE4, 0x1E, 0xBF, 0x95, 0x8F, 0x65, 0x5D,
        0x9D, 0x6E, 0xF3, 0x0C, 0x29, 0x81, 0xEF, 0xD4,
    };
    test_packet("2468 enhanced packet", raw2468, 2);
    test_packet("2453 enhanced packet", raw2453, 0);
    test_encoder("2468 encoder", full2468, 2);
    test_encoder("2453 encoder", full2453, 0);

    if(failures == 0) puts("All known-config XN297 tests passed");
    return failures ? 1 : 0;
}
