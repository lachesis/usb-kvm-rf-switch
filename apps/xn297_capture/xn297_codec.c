/*
 * XN297 packet decoding derived from DIY-Multiprotocol-TX-Module:
 * XN297Dump_nrf24l01.ino and XN297_EMU.ino (GPL-3.0-or-later).
 */
#include "xn297_codec.h"

#include <string.h>

uint8_t xn297_bit_reverse(uint8_t value) {
    uint8_t result = 0;
    for(uint8_t i = 0; i < 8; i++) {
        result = (result << 1) | (value & 1);
        value >>= 1;
    }
    return result;
}

void xn297_crc16_update(uint16_t* crc, uint8_t value, uint8_t bits) {
    *crc ^= (uint16_t)value << 8;
    while(bits--) {
        if(*crc & 0x8000) {
            *crc = (uint16_t)((*crc << 1) ^ 0x1021);
        } else {
            *crc = (uint16_t)(*crc << 1);
        }
    }
}

#define XOROUT_MAX_BITS 242

static uint16_t compute_crc_xorout(bool scramble, uint16_t bits) {
    uint16_t xorout = 0xFFFF ^ 0xB5D2;
    uint8_t lfsr = 0x71;
    uint8_t s;

    for(uint16_t i = 0; i < bits + 16; i++) {
        s = scramble ? (lfsr >> 6) : 0;
        lfsr = ((lfsr << 1) | (((lfsr >> 6) ^ (lfsr >> 2)) & 1)) & 0x7F;
        if(i < bits) {
            if((xorout >> 15) ^ s) {
                xorout = (xorout << 1) ^ 0x1021;
            } else {
                xorout <<= 1;
            }
        } else {
            xorout ^= (uint16_t)s << (bits + 15 - i);
        }
    }
    return ~xorout;
}

uint16_t xn297_crc_xorout(bool scramble, uint16_t bits) {
    static uint16_t table[2][XOROUT_MAX_BITS + 1];
    static bool table_ready = false;

    if(!table_ready) {
        for(uint8_t scrambled = 0; scrambled <= 1; scrambled++) {
            for(uint16_t bit = 0; bit <= XOROUT_MAX_BITS; bit++) {
                table[scrambled][bit] = compute_crc_xorout(scrambled, bit);
            }
        }
        table_ready = true;
    }

    if(bits <= XOROUT_MAX_BITS) return table[scramble ? 1 : 0][bits];
    return compute_crc_xorout(scramble, bits);
}

void xn297_generate_scramble(uint8_t* output, size_t size) {
    uint32_t lfsr = XN297_SCRAMBLE_SEED;
    for(size_t i = 0; i < size; i++) {
        uint8_t s = lfsr >> 24;
        uint8_t feedback = (uint8_t)(s ^ (lfsr >> 8));
        lfsr = (lfsr << 8) | ((uint32_t)feedback << 4);
        output[i] = s;
    }
}

static uint8_t raw_at(const Xn297Packet* packet, size_t index) {
    return index < XN297_MAX_PACKET_LEN ? packet->raw[index] : 0;
}

static bool process_normal(Xn297Packet* packet, const uint8_t* scramble) {
    uint8_t unscrambled[XN297_MAX_PACKET_LEN] = {0};
    uint8_t descrambled[XN297_MAX_PACKET_LEN] = {0};
    uint16_t crc = 0xB5D2;
    uint8_t address_length = packet->address_length;

    for(uint8_t i = 0; i < address_length; i++) {
        xn297_crc16_update(&crc, packet->raw[i], 8);
        unscrambled[address_length - 1 - i] = packet->raw[i];
        descrambled[address_length - 1 - i] = packet->raw[i] ^ scramble[i];
    }

    for(uint8_t i = address_length; i < XN297_MAX_PACKET_LEN - 2; i++) {
        xn297_crc16_update(&crc, packet->raw[i], 8);
        descrambled[i] = xn297_bit_reverse(packet->raw[i] ^ scramble[i]);
        unscrambled[i] = xn297_bit_reverse(packet->raw[i]);

        uint16_t crcxored = crc ^ xn297_crc_xorout(false, 8 * (i + 1));
        if((crcxored >> 8) == packet->raw[i + 1] &&
           (crcxored & 0xFF) == packet->raw[i + 2]) {
            packet->packet_length = i + 1;
            memcpy(packet->decoded, unscrambled, packet->packet_length);
            packet->scrambled = false;
            packet->enhanced = false;
            return true;
        }

        crcxored = crc ^ xn297_crc_xorout(true, 8 * (i + 1));
        if((crcxored >> 8) == packet->raw[i + 1] &&
           (crcxored & 0xFF) == packet->raw[i + 2]) {
            packet->packet_length = i + 1;
            memcpy(packet->decoded, descrambled, packet->packet_length);
            packet->scrambled = true;
            packet->enhanced = false;
            return true;
        }
    }
    return false;
}

static bool process_enhanced(Xn297Packet* packet, const uint8_t* scramble) {
    uint8_t unscrambled[XN297_MAX_PACKET_LEN] = {0};
    uint8_t descrambled[XN297_MAX_PACKET_LEN] = {0};
    uint16_t crc_save = 0xB5D2;
    uint16_t crc = 0;
    uint8_t packet_length = 0;
    bool scrambled = false;

    for(uint8_t i = 0; i < XN297_MAX_PACKET_LEN - 2; i++) {
        descrambled[i] = packet->raw[i] ^ scramble[i];
        crc = crc_save;
        xn297_crc16_update(&crc, packet->raw[i], 8);
        crc_save = crc;
        xn297_crc16_update(&crc, raw_at(packet, i + 1) & 0xC0, 2);

        uint16_t crcxored =
            (raw_at(packet, i + 1) << 10) | (raw_at(packet, i + 2) << 2) |
            (raw_at(packet, i + 3) >> 6);
        if(i >= 3) {
            if((crc ^ xn297_crc_xorout(true, 8 * i + 10)) == crcxored) {
                packet_length = i;
                scrambled = true;
                i++;
                descrambled[i] = packet->raw[i] ^ scramble[i];
                memcpy(unscrambled, descrambled, packet_length + 2);
                break;
            }
            if((crc ^ xn297_crc_xorout(false, 8 * i + 10)) == crcxored) {
                packet_length = i;
                scrambled = false;
                memcpy(unscrambled, packet->raw, packet_length + 2);
                break;
            }
        }
    }

    if(packet_length == 0) return false;

    packet->enhanced = true;
    packet->scrambled = scrambled;
    packet->packet_length = packet_length;

    if((unscrambled[packet->address_length] >> 1) !=
       packet_length - packet->address_length) {
        for(uint8_t i = 3; i <= 5; i++) {
            if((unscrambled[i] >> 1) == packet_length - i) {
                packet->address_length = i;
            }
        }
    }

    packet->pid = ((unscrambled[packet->address_length] & 0x01) << 1) |
                  (unscrambled[packet->address_length + 1] >> 7);
    packet->no_ack = (unscrambled[packet->address_length + 1] >> 6) & 0x01;

    for(uint8_t i = 0; i < packet->address_length; i++) {
        packet->decoded[i] = unscrambled[packet->address_length - 1 - i];
    }
    for(uint8_t i = packet->address_length; i < packet_length; i++) {
        packet->decoded[i] = xn297_bit_reverse(
            (unscrambled[i + 1] << 2) | (unscrambled[i + 2] >> 6));
    }
    return true;
}

bool xn297_process_packet(Xn297Packet* packet) {
    if(packet->address_length < 3 || packet->address_length > 5) return false;

    uint8_t scramble[XN297_MAX_PACKET_LEN];
    xn297_generate_scramble(scramble, sizeof(scramble));

    packet->enhanced = false;
    packet->no_ack = false;
    packet->pid = 0;
    packet->packet_length = 0;
    memset(packet->decoded, 0, sizeof(packet->decoded));

    if(process_normal(packet, scramble)) return true;
    return process_enhanced(packet, scramble);
}
