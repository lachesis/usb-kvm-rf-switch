#include <Arduino.h>

#include "nrf24_radio.h"
#include "xn297_known_codec.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_VERSION "0.2.0"

static const uint8_t DEFAULT_CHANNEL = 54;
static const uint8_t DEFAULT_POWER_LEVEL = 1; // -12 dBm on nRF24L01+; level 0 was unreliable.
static const uint8_t INITIAL_SEQUENCE = 0xC3;
static const uint32_t TX_TIMEOUT_US = 2000;
static const uint32_t TX_STARTUP_US = 5000;
static const uint8_t TX_REPEAT_COUNT = 6;
static const uint32_t TX_REPEAT_PERIOD_US = 46000;
static const uint32_t TX_HOP_GAP_US = 4000;
static const uint32_t TX_SELECTION_WINDOW_US = TX_REPEAT_COUNT * TX_REPEAT_PERIOD_US;
static const uint8_t TX_HOP_COUNT = 4;
static const size_t INPUT_CAPACITY = 96;

static const uint8_t address[] = {0x55, 0x55, 0x55, 0x55};
static const uint8_t preamble[] = {0x55, 0x0F, 0x71, 0x0C, 0x00};
static const uint8_t payload_templates[4][8] = {
    {0xC3, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x05, 0xFA},
    {0x73, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x08, 0xF7},
    {0xC3, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x04, 0xFB},
    {0x13, 0x00, 0x77, 0xC2, 0x80, 0x7F, 0x07, 0xF8},
};

/* Within-pair order is measured. The uniform inter-pair gaps are an assumption. */
static const uint8_t hop_channels[TX_HOP_COUNT] = {4, 19, 69, 54};
static const uint8_t hop_pids[TX_HOP_COUNT] = {1, 3, 2, 0};

typedef struct {
    Nrf24Radio radio;
    Xn297KnownConfig config;
    uint8_t selected;
    uint8_t channel;
    uint8_t pid;
    uint8_t power_level;
    uint8_t sequence;
    uint8_t last_sequence;
    uint8_t last_burst_sent;
    uint32_t sent_count;
    bool hopping;
    bool last_sent;
    bool radio_ready;
} PcSwitchApp;

static PcSwitchApp app;
static char input_line[INPUT_CAPACITY];
static size_t input_length = 0;
static bool input_overflow = false;

static uint8_t expected_packet_count() {
    return app.hopping ? TX_REPEAT_COUNT * TX_HOP_COUNT : TX_REPEAT_COUNT;
}

static bool verify_radio() {
    uint8_t tx_addr[sizeof(preamble)];
    app.radio.readBuf(NRF24_REG_TX_ADDR, tx_addr, sizeof(tx_addr));

    return app.radio.readReg(NRF24_REG_CONFIG) == NRF24_CONFIG_PWR_UP &&
           app.radio.readReg(NRF24_REG_EN_AA) == 0x00 &&
           app.radio.readReg(NRF24_REG_EN_RXADDR) == 0x01 &&
           app.radio.readReg(NRF24_REG_SETUP_AW) == 0x02 &&
           app.radio.readReg(NRF24_REG_SETUP_RETR) == 0x00 &&
           app.radio.readReg(NRF24_REG_RF_CH) == app.channel &&
           app.radio.readReg(NRF24_REG_RF_SETUP) == (uint8_t)(app.power_level << 1) &&
           app.radio.readReg(NRF24_REG_DYNPD) == 0x00 &&
           app.radio.readReg(NRF24_REG_FEATURE) == 0x01 &&
           memcmp(tx_addr, preamble, sizeof(preamble)) == 0;
}

static void configure_radio() {
    app.radio.setCe(false);
    app.radio.writeReg(NRF24_REG_CONFIG, 0x00);
    app.radio.writeReg(NRF24_REG_EN_AA, 0x00);
    app.radio.writeReg(NRF24_REG_EN_RXADDR, 0x01);
    app.radio.writeReg(NRF24_REG_SETUP_RETR, 0x00);
    app.radio.writeReg(NRF24_REG_DYNPD, 0x00);
    app.radio.writeReg(NRF24_REG_FEATURE, 0x01);
    /* 1 Mbps; RF_PWR occupies bits 2:1. Level zero is minimum power. */
    app.radio.writeReg(NRF24_REG_RF_SETUP, (uint8_t)(app.power_level << 1));
    app.radio.writeReg(NRF24_REG_RF_CH, app.channel);
    app.radio.writeReg(NRF24_REG_SETUP_AW, 0x02); // Four-byte logical address.
    app.radio.writeBuf(NRF24_REG_TX_ADDR, preamble, sizeof(preamble));
    app.radio.writeReg(NRF24_REG_STATUS, 0x70);
    app.radio.command(NRF24_CMD_FLUSH_TX);
    app.radio.command(NRF24_CMD_FLUSH_RX);

    /* Stay powered in standby with CE low between selections. */
    app.radio.writeReg(NRF24_REG_CONFIG, NRF24_CONFIG_PWR_UP);
    delayMicroseconds(TX_STARTUP_US);
    app.radio_ready = verify_radio();
}

static bool send_packet(const uint8_t* payload, uint8_t channel, uint8_t pid) {
    uint8_t raw[32];
    int raw_length = xn297_known_write_enhanced(
        &app.config, payload, 8, pid, false, raw, sizeof(raw));
    if(raw_length != 16) return false;

    app.radio.setCe(false);
    app.radio.writeReg(NRF24_REG_RF_CH, channel);
    app.radio.writeReg(NRF24_REG_STATUS, 0x70);
    app.radio.command(NRF24_CMD_FLUSH_TX);

    uint8_t tx[17] = {NRF24_CMD_W_TX_PAYLOAD};
    memcpy(&tx[1], raw, 16);
    app.radio.transfer(tx, NULL, sizeof(tx));
    delayMicroseconds(130);
    app.radio.setCe(true);

    uint32_t started = micros();
    bool sent = false;
    while((uint32_t)(micros() - started) < TX_TIMEOUT_US) {
        uint8_t status = app.radio.readReg(NRF24_REG_STATUS);
        if(status & NRF24_STATUS_TX_DS) {
            sent = true;
            break;
        }
        if(status & NRF24_STATUS_MAX_RT) break;
    }
    app.radio.setCe(false);
    return sent;
}

static void transmit_one(const uint8_t* payload, uint8_t channel, uint8_t pid) {
    if(send_packet(payload, channel, pid)) {
        app.sent_count++;
        app.last_burst_sent++;
    } else {
        app.last_sent = false;
    }
}

static void wait_until(uint32_t deadline) {
    while((int32_t)(micros() - deadline) < 0) {
    }
}

static void transmit(const uint8_t* payload, bool advance_counter) {
    uint8_t local_payload[8];
    memcpy(local_payload, payload, sizeof(local_payload));
    if(advance_counter) local_payload[0] = app.sequence;

    app.last_sent = true;
    app.last_burst_sent = 0;
    uint32_t started = micros();

    if(app.hopping) {
        for(uint8_t repeat = 0; repeat < TX_REPEAT_COUNT; repeat++) {
            for(uint8_t hop = 0; hop < TX_HOP_COUNT; hop++) {
                uint32_t offset_us = repeat * TX_REPEAT_PERIOD_US + hop * TX_HOP_GAP_US;
                wait_until(started + offset_us);
                transmit_one(local_payload, hop_channels[hop], hop_pids[hop]);
            }
        }
    } else {
        for(uint8_t repeat = 0; repeat < TX_REPEAT_COUNT; repeat++) {
            wait_until(started + repeat * TX_REPEAT_PERIOD_US);
            transmit_one(local_payload, app.channel, app.pid);
            app.pid = (app.pid + 1) & 3;
        }
    }

    /* Keep back-to-back selections on the same 46 ms repeat schedule. */
    wait_until(started + TX_SELECTION_WINDOW_US);

    if(advance_counter) {
        app.last_sequence = app.sequence;
        app.sequence = (uint8_t)(app.sequence + 0x10);
    }
}

static bool radio_error() {
    Serial.println(F("ERR RADIO not ready; reset the board or check CE=D7 CSN=D8 SPI wiring"));
    return false;
}

static bool select_and_send(uint8_t selected) {
    if(!app.radio_ready) return radio_error();
    app.selected = selected;
    transmit(payload_templates[app.selected], true);
    return true;
}

static bool send_custom(const uint8_t* payload) {
    if(!app.radio_ready) return radio_error();
    transmit(payload, false);
    return true;
}

static void print_selection_result() {
    char output[160];
    snprintf(
        output,
        sizeof(output),
        "OK VER=%s PC=%u SEQ=%02X SENT=%u/%u TOTAL=%lu LAST=%s",
        APP_VERSION,
        app.selected + 1,
        app.last_sequence,
        (unsigned)app.last_burst_sent,
        (unsigned)expected_packet_count(),
        (unsigned long)app.sent_count,
        app.last_sent ? "OK" : "--");
    Serial.println(output);
}

static void print_status() {
    char output[192];
    snprintf(
        output,
        sizeof(output),
        "OK VER=%s BOARD=RFNANO PC=%u MODE=%s CH=%u NEXT=%02X LAST_SENT=%u/%u TOTAL=%lu LAST=%s RADIO=%s PWR=%u",
        APP_VERSION,
        app.selected + 1,
        app.hopping ? "HOP" : "SINGLE",
        app.channel,
        app.sequence,
        (unsigned)app.last_burst_sent,
        (unsigned)expected_packet_count(),
        (unsigned long)app.sent_count,
        app.last_sent ? "OK" : "--",
        app.radio_ready ? "OK" : "FAIL",
        app.power_level);
    Serial.println(output);
}

static void print_radio() {
    uint8_t tx_addr[sizeof(preamble)];
    app.radio.readBuf(NRF24_REG_TX_ADDR, tx_addr, sizeof(tx_addr));
    char output[192];
    snprintf(
        output,
        sizeof(output),
        "OK RADIO=%s CONFIG=%02X EN_AA=%02X EN_RXADDR=%02X AW=%02X RETR=%02X CH=%02X RF_SETUP=%02X DYNPD=%02X FEATURE=%02X",
        app.radio_ready ? "OK" : "FAIL",
        app.radio.readReg(NRF24_REG_CONFIG),
        app.radio.readReg(NRF24_REG_EN_AA),
        app.radio.readReg(NRF24_REG_EN_RXADDR),
        app.radio.readReg(NRF24_REG_SETUP_AW),
        app.radio.readReg(NRF24_REG_SETUP_RETR),
        app.radio.readReg(NRF24_REG_RF_CH),
        app.radio.readReg(NRF24_REG_RF_SETUP),
        app.radio.readReg(NRF24_REG_DYNPD),
        app.radio.readReg(NRF24_REG_FEATURE));
    Serial.println(output);
    snprintf(
        output,
        sizeof(output),
        "OK TX_ADDR=%02X%02X%02X%02X%02X STATUS=%02X FIFO=%02X CE=D7 CSN=D8",
        tx_addr[0],
        tx_addr[1],
        tx_addr[2],
        tx_addr[3],
        tx_addr[4],
        app.radio.readReg(NRF24_REG_STATUS),
        app.radio.readReg(NRF24_REG_FIFO_STATUS));
    Serial.println(output);
}

static void bytes_to_hex(const uint8_t* data, size_t size, char* output) {
    static const char digits[] = "0123456789ABCDEF";
    for(size_t i = 0; i < size; i++) {
        output[i * 2] = digits[data[i] >> 4];
        output[i * 2 + 1] = digits[data[i] & 0x0F];
    }
    output[size * 2] = '\0';
}

static void print_encoded(uint8_t selected) {
    uint8_t payload[8];
    memcpy(payload, payload_templates[selected], sizeof(payload));
    payload[0] = app.sequence;

    char payload_hex[17];
    bytes_to_hex(payload, sizeof(payload), payload_hex);
    for(uint8_t pid = 0; pid < 4; pid++) {
        uint8_t raw[32];
        int raw_length = xn297_known_write_enhanced(
            &app.config, payload, sizeof(payload), pid, false, raw, sizeof(raw));
        if(raw_length != 16) {
            Serial.println(F("ERR encoder failed"));
            return;
        }
        char raw_hex[33];
        bytes_to_hex(raw, (size_t)raw_length, raw_hex);
        char output[128];
        snprintf(
            output,
            sizeof(output),
            "OK ENCODE PC=%u SEQ=%02X PID=%u PAYLOAD=%s RAW=%s",
            selected + 1,
            app.sequence,
            pid,
            payload_hex,
            raw_hex);
        Serial.println(output);
    }
}

static void print_usage() {
    Serial.println(F("OK commands: 1..4 | status | payload <16hex> | channel <0-125> | hops | power <0-3> | encode <1-4> | radio | help"));
    Serial.println(F("OK optional prefix: pc <command>; selections take 276 ms"));
}

static char* skip_spaces(char* text) {
    while(isspace((unsigned char)*text)) text++;
    return text;
}

static void trim_trailing_spaces(char* text) {
    size_t length = strlen(text);
    while(length > 0 && isspace((unsigned char)text[length - 1])) {
        text[--length] = '\0';
    }
}

static char* command_value(char* command, const char* name) {
    size_t length = strlen(name);
    if(strncmp(command, name, length) != 0 || !isspace((unsigned char)command[length])) {
        return NULL;
    }
    return skip_spaces(command + length);
}

static bool parse_u8(const char* text, uint8_t maximum, uint8_t* value) {
    if(*text == '\0') return false;
    char* end = NULL;
    unsigned long parsed = strtoul(text, &end, 10);
    if(end == text || *end != '\0' || parsed > maximum) return false;
    *value = (uint8_t)parsed;
    return true;
}

static int hex_nibble(char value) {
    if(value >= '0' && value <= '9') return value - '0';
    if(value >= 'A' && value <= 'F') return value - 'A' + 10;
    if(value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}

static bool parse_payload(const char* text, uint8_t payload[8]) {
    for(size_t i = 0; i < 8; i++) {
        int high = hex_nibble(text[i * 2]);
        int low = hex_nibble(text[i * 2 + 1]);
        if(high < 0 || low < 0) return false;
        payload[i] = (uint8_t)((high << 4) | low);
    }
    return text[16] == '\0';
}

static void handle_command(char* line) {
    trim_trailing_spaces(line);
    char* command = skip_spaces(line);
    if(*command == '\0') return;

    if(strcmp(command, "pc") == 0) {
        print_usage();
        return;
    }
    if(strncmp(command, "pc", 2) == 0 && isspace((unsigned char)command[2])) {
        command = skip_spaces(command + 2);
    }

    if(strcmp(command, "status") == 0) {
        print_status();
        return;
    }
    if(strcmp(command, "radio") == 0) {
        print_radio();
        return;
    }
    if(strcmp(command, "help") == 0) {
        print_usage();
        return;
    }
    if(strcmp(command, "hops") == 0) {
        app.hopping = true;
        app.pid = 0;
        Serial.println(F("OK MODE=HOP ORDER=4/1,19/3,69/2,54/0 REPEATS=6 GAP=4ms PERIOD=46ms"));
        return;
    }

    uint8_t selected = 0;
    if(parse_u8(command, 4, &selected) && selected >= 1) {
        if(select_and_send(selected - 1)) print_selection_result();
        return;
    }

    char* value = command_value(command, "select");
    if(value == NULL) value = command_value(command, "send");
    if(value != NULL) {
        if(parse_u8(value, 4, &selected) && selected >= 1) {
            if(select_and_send(selected - 1)) print_selection_result();
        } else {
            Serial.println(F("ERR expected PC number 1..4"));
        }
        return;
    }

    value = command_value(command, "power");
    if(value != NULL) {
        uint8_t power_level = 0;
        if(!parse_u8(value, 3, &power_level)) {
            Serial.println(F("ERR expected power level 0..3"));
            return;
        }
        if(!app.radio_ready) {
            radio_error();
            return;
        }
        app.power_level = power_level;
        uint8_t setup = app.radio.readReg(NRF24_REG_RF_SETUP);
        setup = (uint8_t)((setup & ~0x06) | (app.power_level << 1));
        app.radio.writeReg(NRF24_REG_RF_SETUP, setup);
        app.radio_ready = verify_radio();
        char output[96];
        snprintf(
            output,
            sizeof(output),
            "OK POWER=%u RF_SETUP=%02X RADIO=%s",
            app.power_level,
            app.radio.readReg(NRF24_REG_RF_SETUP),
            app.radio_ready ? "OK" : "FAIL");
        Serial.println(output);
        return;
    }

    value = command_value(command, "encode");
    if(value != NULL) {
        if(parse_u8(value, 4, &selected) && selected >= 1) {
            print_encoded(selected - 1);
        } else {
            Serial.println(F("ERR expected PC number 1..4"));
        }
        return;
    }

    value = command_value(command, "payload");
    if(value != NULL) {
        uint8_t payload[8];
        if(!parse_payload(value, payload)) {
            Serial.println(F("ERR expected exactly 16 hexadecimal digits"));
            return;
        }
        if(send_custom(payload)) {
            char output[128];
            snprintf(
                output,
                sizeof(output),
                "OK PAYLOAD=%s SENT=%u/%u LAST=%s",
                value,
                (unsigned)app.last_burst_sent,
                (unsigned)expected_packet_count(),
                app.last_sent ? "OK" : "--");
            Serial.println(output);
        }
        return;
    }

    value = command_value(command, "channel");
    if(value != NULL) {
        uint8_t channel = 0;
        if(!parse_u8(value, 125, &channel)) {
            Serial.println(F("ERR expected channel 0..125"));
            return;
        }
        if(!app.radio_ready) {
            radio_error();
            return;
        }
        app.channel = channel;
        app.hopping = false;
        app.pid = 0;
        app.radio.writeReg(NRF24_REG_RF_CH, channel);
        char output[96];
        snprintf(output, sizeof(output), "OK MODE=SINGLE CH=%u REPEATS=6 PERIOD=46ms", channel);
        Serial.println(output);
        return;
    }

    Serial.println(F("ERR unknown command"));
    print_usage();
}

void setup() {
    Serial.begin(115200);
    app.channel = DEFAULT_CHANNEL;
    app.power_level = DEFAULT_POWER_LEVEL;
    app.sequence = INITIAL_SEQUENCE;
    app.last_sequence = INITIAL_SEQUENCE;
    app.hopping = true;

    xn297_known_init(&app.config, true, true);
    xn297_known_set_address(&app.config, address, sizeof(address));

    app.radio.begin();
    delay(100); // Allow the onboard radio's power-on reset to complete.
    configure_radio();

    char output[96];
    snprintf(
        output,
        sizeof(output),
        "OK RFNANO VER=%s SERIAL=115200 RADIO=%s PWR=%u CE=D7 CSN=D8",
        APP_VERSION,
        app.radio_ready ? "OK" : "FAIL",
        app.power_level);
    Serial.println(output);
}

void loop() {
    while(Serial.available() > 0) {
        char value = (char)Serial.read();
        if(value == '\r' || value == '\n') {
            bool overflow = input_overflow;
            size_t length = input_length;
            input_length = 0;
            input_overflow = false;

            if(overflow) {
                Serial.println(F("ERR command line too long"));
            } else if(length > 0) {
                input_line[length] = '\0';
                handle_command(input_line);
            }
        } else if(input_length < INPUT_CAPACITY - 1) {
            input_line[input_length++] = value;
        } else {
            input_overflow = true;
        }
    }
}
