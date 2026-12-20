#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_resources.h>

#include <stdlib.h>
#include <string.h>

#define TAG "NrfRfCheck"
#define SPI_TIMEOUT_MS 100
#define CHANNEL_COUNT  126
#define SWEEP_COUNT    3
#define DWELL_MS       2

#define REG_CONFIG      0x00
#define REG_EN_AA       0x01
#define REG_EN_RXADDR   0x02
#define REG_SETUP_AW    0x03
#define REG_SETUP_RETR  0x04
#define REG_RF_CH       0x05
#define REG_RF_SETUP    0x06
#define REG_STATUS      0x07
#define REG_RPD         0x09
#define REG_RX_ADDR_P0  0x0A
#define REG_TX_ADDR     0x10
#define REG_RX_PW_P0    0x11
#define REG_DYNPD       0x1C
#define REG_FEATURE     0x1D

#define CMD_R_REGISTER     0x00
#define CMD_W_REGISTER     0x20
#define CMD_R_RX_PAYLOAD   0x61
#define CMD_FLUSH_RX       0xE2
#define STATUS_RX_DR       0x40
#define CONFIG_PWR_UP      0x02
#define CONFIG_PRIM_RX     0x01
#define CONFIG_MASK_IRQ    0x70

static const FuriHalSpiBusHandle* bus = &furi_hal_spi_bus_handle_external;

static void spi_trx(const uint8_t* tx, uint8_t* rx, size_t size) {
    furi_hal_gpio_write(bus->cs, false);
    bool ok = furi_hal_spi_bus_trx(bus, (uint8_t*)tx, rx, size, SPI_TIMEOUT_MS);
    furi_hal_gpio_write(bus->cs, true);
    if(!ok) FURI_LOG_W(TAG, "SPI transaction failed");
}

static void write_reg(uint8_t reg, uint8_t value) {
    uint8_t tx[2] = {(uint8_t)(CMD_W_REGISTER | (reg & 0x1F)), value};
    spi_trx(tx, NULL, sizeof(tx));
}

static uint8_t read_reg(uint8_t reg) {
    uint8_t tx[2] = {CMD_R_REGISTER | (reg & 0x1F), 0xFF};
    uint8_t rx[2] = {0};
    spi_trx(tx, rx, sizeof(tx));
    return rx[1];
}

static void write_addr(uint8_t reg, const uint8_t* addr) {
    uint8_t tx[6] = {CMD_W_REGISTER | (reg & 0x1F)};
    memcpy(&tx[1], addr, 5);
    spi_trx(tx, NULL, sizeof(tx));
}

static void command(uint8_t cmd) {
    spi_trx(&cmd, NULL, 1);
}

static void ce_set(bool high) {
    furi_hal_gpio_write(&gpio_ext_pb2, high);
}

static void radio_idle(void) {
    ce_set(false);
    write_reg(REG_CONFIG, 0x00);
}

static void radio_rx_channel(uint8_t channel, uint8_t rf_setup) {
    ce_set(false);
    write_reg(REG_RF_CH, channel);
    write_reg(REG_RF_SETUP, rf_setup);
    write_reg(REG_STATUS, 0x70);
    write_reg(
        REG_CONFIG, CONFIG_PWR_UP | CONFIG_PRIM_RX | CONFIG_MASK_IRQ);
    ce_set(true);
    furi_delay_us(150);
}

static void log_packet(void) {
    uint8_t tx[33] = {CMD_R_RX_PAYLOAD};
    uint8_t rx[33] = {0};
    spi_trx(tx, rx, sizeof(tx));
    FURI_LOG_I(
        TAG,
        "Packet %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
        rx[1], rx[2], rx[3], rx[4], rx[5], rx[6], rx[7], rx[8],
        rx[9], rx[10], rx[11], rx[12], rx[13], rx[14], rx[15], rx[16]);
    write_reg(REG_STATUS, STATUS_RX_DR);
    command(CMD_FLUSH_RX);
}

static void run_sweep(uint8_t rf_setup, const char* rate_name, uint16_t* hits) {
    memset(hits, 0, CHANNEL_COUNT * sizeof(uint16_t));
    uint32_t packet_count = 0;

    for(uint16_t sweep = 0; sweep < SWEEP_COUNT; sweep++) {
        for(uint8_t channel = 0; channel < CHANNEL_COUNT; channel++) {
            radio_rx_channel(channel, rf_setup);
            furi_delay_ms(DWELL_MS);
            if(read_reg(REG_RPD) & 0x01) hits[channel]++;
            if(read_reg(REG_STATUS) & STATUS_RX_DR) {
                packet_count++;
                log_packet();
            }
            ce_set(false);
        }
    }

    FURI_LOG_I(TAG, "%s sweep complete; packets=%lu", rate_name, (unsigned long)packet_count);
    for(uint8_t channel = 0; channel < CHANNEL_COUNT; channel++) {
        if(hits[channel] != 0) {
            FURI_LOG_I(
                TAG,
                "%s RPD ch=%u freq=%uMHz hits=%u/%u",
                rate_name,
                channel,
                2400 + channel,
                hits[channel],
                SWEEP_COUNT);
        }
    }
}

int32_t nrf24_rfcheck_app(void* context) {
    UNUSED(context);
    furi_delay_ms(1000);
    FURI_LOG_I(TAG, "Starting passive RF check; no TX and auto-ACK disabled");

    furi_hal_gpio_init(&gpio_ext_pb2, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    ce_set(false);
    furi_hal_gpio_init(&gpio_ext_pc3, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    furi_hal_gpio_write(&gpio_ext_pc3, true);
    furi_hal_spi_bus_handle_init(bus);
    furi_hal_spi_acquire(bus);
    furi_hal_gpio_write(bus->cs, true);

    static const uint8_t default_addr[5] = {0xE7, 0xE7, 0xE7, 0xE7, 0xE7};
    radio_idle();
    write_reg(REG_EN_AA, 0x00);
    write_reg(REG_EN_RXADDR, 0x01);
    write_reg(REG_SETUP_AW, 0x03);
    write_reg(REG_SETUP_RETR, 0x00);
    write_addr(REG_RX_ADDR_P0, default_addr);
    write_addr(REG_TX_ADDR, default_addr);
    write_reg(REG_RX_PW_P0, 32);
    write_reg(REG_DYNPD, 0x00);
    write_reg(REG_FEATURE, 0x00);
    command(CMD_FLUSH_RX);

    uint16_t* hits = malloc(CHANNEL_COUNT * sizeof(uint16_t));
    furi_check(hits);
    run_sweep(0x0E, "2Mbps", hits); /* 2 Mbps, 0 dBm TX setting (unused in RX). */
    run_sweep(0x06, "1Mbps", hits); /* 1 Mbps, 0 dBm TX setting (unused in RX). */
    free(hits);

    radio_idle();
    furi_hal_spi_release(bus);
    furi_hal_spi_bus_handle_deinit(bus);
    furi_hal_gpio_init(&gpio_ext_pb2, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    furi_hal_gpio_init(&gpio_ext_pc3, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    FURI_LOG_I(TAG, "RF check complete; radio powered down");
    return 0;
}
