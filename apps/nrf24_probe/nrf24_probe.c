#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_resources.h>

#include <string.h>

#define TAG "NrfProbe"
#define SPI_TIMEOUT_MS 100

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
#define REG_FIFO_STATUS 0x17
#define REG_DYNPD       0x1C
#define REG_FEATURE     0x1D

#define CMD_R_REGISTER 0x00
#define CMD_W_REGISTER 0x20
#define CMD_NOP        0xFF

typedef struct {
    const char* name;
    const FuriHalSpiBusHandle* handle;
    const GpioPin* other_cs;
} ProbeBus;

static uint8_t spi_trx(
    const FuriHalSpiBusHandle* handle,
    const uint8_t* tx,
    uint8_t* rx,
    size_t size) {
    uint8_t status = 0;
    furi_hal_gpio_write(handle->cs, false);
    bool ok = furi_hal_spi_bus_trx(handle, (uint8_t*)tx, rx, size, SPI_TIMEOUT_MS);
    furi_hal_gpio_write(handle->cs, true);
    if(ok && rx != NULL) status = rx[0];
    return status;
}

static uint8_t read_reg(
    const FuriHalSpiBusHandle* handle,
    uint8_t reg,
    uint8_t* data,
    size_t size) {
    uint8_t tx[6] = {0};
    uint8_t rx[6] = {0};
    furi_check(size <= 5);
    tx[0] = CMD_R_REGISTER | (reg & 0x1F);
    uint8_t status = spi_trx(handle, tx, rx, size + 1);
    if(data != NULL) memcpy(data, &rx[1], size);
    return status;
}

static uint8_t read_byte(const FuriHalSpiBusHandle* handle, uint8_t reg) {
    uint8_t value = 0;
    read_reg(handle, reg, &value, 1);
    return value;
}

static uint8_t write_byte(
    const FuriHalSpiBusHandle* handle,
    uint8_t reg,
    uint8_t value) {
    uint8_t tx[2] = {(uint8_t)(CMD_W_REGISTER | (reg & 0x1F)), value};
    uint8_t rx[2] = {0};
    return spi_trx(handle, tx, rx, sizeof(tx));
}

static void probe_bus(const ProbeBus* bus) {
    FURI_LOG_I(TAG, "--- %s (CS %s) ---", bus->name, bus->handle->cs == &gpio_ext_pa4 ? "PA4" : "PC3");

    furi_hal_spi_bus_handle_init(bus->handle);
    furi_hal_gpio_init(
        bus->other_cs, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    furi_hal_gpio_write(bus->other_cs, true);

    furi_hal_spi_acquire(bus->handle);
    furi_hal_gpio_write(bus->handle->cs, true);
    furi_hal_gpio_write(bus->other_cs, true);

    uint8_t config = read_byte(bus->handle, REG_CONFIG);
    uint8_t en_aa = read_byte(bus->handle, REG_EN_AA);
    uint8_t en_rxaddr = read_byte(bus->handle, REG_EN_RXADDR);
    uint8_t setup_aw = read_byte(bus->handle, REG_SETUP_AW);
    uint8_t setup_retr = read_byte(bus->handle, REG_SETUP_RETR);
    uint8_t rf_ch = read_byte(bus->handle, REG_RF_CH);
    uint8_t rf_setup = read_byte(bus->handle, REG_RF_SETUP);
    uint8_t status = read_byte(bus->handle, REG_STATUS);
    uint8_t rpd = read_byte(bus->handle, REG_RPD);
    uint8_t rx_pw_p0 = read_byte(bus->handle, REG_RX_PW_P0);
    uint8_t fifo = read_byte(bus->handle, REG_FIFO_STATUS);
    uint8_t dynpd = read_byte(bus->handle, REG_DYNPD);
    uint8_t feature = read_byte(bus->handle, REG_FEATURE);
    uint8_t rx_addr[5] = {0};
    uint8_t tx_addr[5] = {0};
    read_reg(bus->handle, REG_RX_ADDR_P0, rx_addr, sizeof(rx_addr));
    read_reg(bus->handle, REG_TX_ADDR, tx_addr, sizeof(tx_addr));

    FURI_LOG_I(
        TAG,
        "%s CFG=%02X AA=%02X RXADDR=%02X AW=%02X RETR=%02X",
        bus->name,
        config,
        en_aa,
        en_rxaddr,
        setup_aw,
        setup_retr);
    FURI_LOG_I(
        TAG,
        "%s CH=%02X RF=%02X STATUS=%02X RPD=%02X PW0=%02X FIFO=%02X DYN=%02X FEAT=%02X",
        bus->name,
        rf_ch,
        rf_setup,
        status,
        rpd,
        rx_pw_p0,
        fifo,
        dynpd,
        feature);
    FURI_LOG_I(
        TAG,
        "%s RX_ADDR=%02X%02X%02X%02X%02X TX_ADDR=%02X%02X%02X%02X%02X",
        bus->name,
        rx_addr[0],
        rx_addr[1],
        rx_addr[2],
        rx_addr[3],
        rx_addr[4],
        tx_addr[0],
        tx_addr[1],
        tx_addr[2],
        tx_addr[3],
        tx_addr[4]);

    /* Verify SPI writes without changing power, channel, payload, or CE state. */
    uint8_t test_aw = (setup_aw == 0x03) ? 0x01 : 0x03;
    write_byte(bus->handle, REG_SETUP_AW, test_aw);
    uint8_t observed_aw = read_byte(bus->handle, REG_SETUP_AW);
    write_byte(bus->handle, REG_SETUP_AW, setup_aw);
    uint8_t restored_aw = read_byte(bus->handle, REG_SETUP_AW);
    bool write_ok = (observed_aw == test_aw) && (restored_aw == setup_aw);

    FURI_LOG_I(
        TAG,
        "%s WRITE_TEST %s: AW %02X->%02X (read %02X), restored %02X (read %02X)",
        bus->name,
        write_ok ? "PASS" : "FAIL",
        setup_aw,
        test_aw,
        observed_aw,
        setup_aw,
        restored_aw);

    furi_hal_spi_release(bus->handle);
    furi_hal_spi_bus_handle_deinit(bus->handle);
}

int32_t nrf24_probe_app(void* context) {
    UNUSED(context);

    /* Give the host time to attach the CLI log subscriber after launching. */
    furi_delay_ms(1000);

    bool otg_was_on = furi_hal_power_is_otg_enabled();
    FURI_LOG_I(TAG, "Starting; OTG 5V initially %s", otg_was_on ? "ON" : "OFF");
    if(!otg_was_on) {
        furi_hal_power_enable_otg();
        furi_delay_ms(100);
    }
    FURI_LOG_I(TAG, "OTG 5V during probe: %s", furi_hal_power_is_otg_enabled() ? "ON" : "OFF");

    furi_hal_gpio_init(&gpio_ext_pb2, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    furi_hal_gpio_write(&gpio_ext_pb2, false); /* CE low: no RX or TX. */
    furi_hal_gpio_init(&gpio_ext_pa4, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    furi_hal_gpio_init(&gpio_ext_pc3, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);
    furi_hal_gpio_write(&gpio_ext_pa4, true);
    furi_hal_gpio_write(&gpio_ext_pc3, true);

    const ProbeBus buses[] = {
        {
            .name = "default",
            .handle = &furi_hal_spi_bus_handle_external,
            .other_cs = &gpio_ext_pc3,
        },
        {
            .name = "extra7",
            .handle = &furi_hal_spi_bus_handle_external_extra,
            .other_cs = &gpio_ext_pa4,
        },
    };

    for(size_t i = 0; i < COUNT_OF(buses); i++) {
        probe_bus(&buses[i]);
    }

    furi_hal_gpio_write(&gpio_ext_pb2, false);
    furi_hal_gpio_write(&gpio_ext_pa4, true);
    furi_hal_gpio_write(&gpio_ext_pc3, true);
    furi_hal_gpio_init(&gpio_ext_pb2, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    furi_hal_gpio_init(&gpio_ext_pa4, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    furi_hal_gpio_init(&gpio_ext_pc3, GpioModeAnalog, GpioPullNo, GpioSpeedLow);

    if(!otg_was_on) furi_hal_power_disable_otg();
    FURI_LOG_I(TAG, "Done; OTG 5V restored to %s", otg_was_on ? "ON" : "OFF");
    return 0;
}
