#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XN297_MAX_PACKET_LEN 32
#define XN297_SCRAMBLE_SEED  0xE3B14BE0UL

typedef struct {
    /* Input: raw bytes after the correlated XN297 preamble, zero-padded to 32. */
    uint8_t raw[XN297_MAX_PACKET_LEN];
    uint8_t address_length; /* Input hypothesis: 3, 4, or 5; enhanced may correct it. */

    /* Output, valid when xn297_process_packet() returns true. */
    uint8_t decoded[XN297_MAX_PACKET_LEN];
    uint8_t packet_length; /* Address + payload bytes, excluding CRC. */
    bool scrambled;
    bool enhanced;
    bool no_ack;
    uint8_t pid;
} Xn297Packet;

uint8_t xn297_bit_reverse(uint8_t value);
void xn297_crc16_update(uint16_t* crc, uint8_t value, uint8_t bits);
uint16_t xn297_crc_xorout(bool scramble, uint16_t bits);
void xn297_generate_scramble(uint8_t* output, size_t size);

/* Port of XN297Dump_process_packet(), preserving separate raw and decoded buffers. */
bool xn297_process_packet(Xn297Packet* packet);
