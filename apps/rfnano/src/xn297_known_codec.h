#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XN297_KNOWN_MAX_PAYLOAD 32
#define XN297_KNOWN_SCRAMBLE_SEED 0xE3B14BE0UL

typedef struct {
    uint8_t rx_addr[5];
    uint8_t tx_addr[5];
    uint8_t address_length;
    bool scrambled;
    bool crc_enabled;
    uint32_t lfsr;
    uint16_t crc;
} Xn297KnownConfig;

typedef struct {
    uint8_t payload[XN297_KNOWN_MAX_PAYLOAD];
    uint8_t payload_length;
    uint8_t pid;
    bool no_ack;
} Xn297KnownPacket;

void xn297_known_init(Xn297KnownConfig* config, bool scrambled, bool crc_enabled);
void xn297_known_set_address(
    Xn297KnownConfig* config,
    const uint8_t* address,
    uint8_t address_length);

/* Returns payload length, or -1 for framing/CRC failure. */
int xn297_known_read_enhanced(
    Xn297KnownConfig* config,
    const uint8_t* buffer,
    size_t buffer_length,
    Xn297KnownPacket* packet);

/* Returns encoded byte count, or -1 for invalid arguments/capacity. */
int xn297_known_write_enhanced(
    Xn297KnownConfig* config,
    const uint8_t* payload,
    uint8_t payload_length,
    uint8_t pid,
    bool no_ack,
    uint8_t* output,
    size_t output_capacity);

#ifdef __cplusplus
}
#endif
