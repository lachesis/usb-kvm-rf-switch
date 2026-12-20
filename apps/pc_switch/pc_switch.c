#include "nrf24_radio.h"
#include "xn297_known_codec.h"

#include <furi.h>
#include <furi_hal_resources.h>
#include <furi_hal_cortex.h>
#include <applications/services/cli/cli.h>
#include <gui/gui.h>
#include <gui/view_port.h>
#include <gui/canvas.h>
#include <input/input.h>
#include <lib/toolbox/cli/cli_registry.h>
#include <toolbox/pipe.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "PcSwitch"
#define APP_VERSION "0.3.0"
#define DEFAULT_CHANNEL 54
#define INITIAL_SEQUENCE 0xC3
#define TX_TIMEOUT_US 2000
#define TX_STARTUP_US 5000
#define TX_REPEAT_COUNT 6
#define TX_REPEAT_PERIOD_US 46000
#define TX_HOP_GAP_US 4000
#define TX_SELECTION_WINDOW_US (TX_REPEAT_COUNT * TX_REPEAT_PERIOD_US)
#define TX_HOP_COUNT 4

static const uint8_t address[] = {0x55, 0x55, 0x55, 0x55};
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
    FuriMutex* mutex;
    Gui* gui;
    ViewPort* view_port;
    CliRegistry* cli;
    uint8_t selected;
    uint8_t channel;
    uint8_t pid;
    uint8_t sequence;
    uint8_t last_sequence;
    uint8_t last_burst_sent;
    uint32_t sent_count;
    bool hopping;
    bool last_sent;
    volatile bool running;
} PcSwitchApp;

static unsigned expected_packet_count(const PcSwitchApp* app) {
    return app->hopping ? TX_REPEAT_COUNT * TX_HOP_COUNT : TX_REPEAT_COUNT;
}

static void configure_radio(PcSwitchApp* app) {
    static const uint8_t preamble[5] = {0x55, 0x0F, 0x71, 0x0C, 0x00};

    nrf24_radio_init(&app->radio);
    nrf24_radio_idle(&app->radio);
    nrf24_radio_write_reg(&app->radio, NRF24_REG_EN_AA, 0x00);
    nrf24_radio_write_reg(&app->radio, NRF24_REG_EN_RXADDR, 0x01);
    nrf24_radio_write_reg(&app->radio, NRF24_REG_SETUP_RETR, 0x00);
    nrf24_radio_write_reg(&app->radio, NRF24_REG_DYNPD, 0x00);
    nrf24_radio_write_reg(&app->radio, NRF24_REG_FEATURE, 0x01);
    nrf24_radio_write_reg(&app->radio, NRF24_REG_RF_SETUP, 0x00); /* 1 Mbps, -12 dBm. */
    nrf24_radio_set_channel(&app->radio, app->channel);
    nrf24_radio_set_address_width(&app->radio, 4);
    nrf24_radio_write_buf(&app->radio, NRF24_REG_TX_ADDR, preamble, sizeof(preamble));
    nrf24_radio_write_reg(&app->radio, NRF24_REG_STATUS, 0x70);
    nrf24_radio_command(&app->radio, NRF24_CMD_FLUSH_TX);
    nrf24_radio_command(&app->radio, NRF24_CMD_FLUSH_RX);

    /* Stay powered in standby (CE low) until app_free(); avoid repeated PLL startup. */
    nrf24_radio_write_reg(&app->radio, NRF24_REG_CONFIG, NRF24_CONFIG_PWR_UP);
    furi_delay_us(TX_STARTUP_US);
}

static bool send_packet(
    PcSwitchApp* app,
    const uint8_t* payload,
    uint8_t channel,
    uint8_t pid) {
    uint8_t raw[32];
    int raw_length = xn297_known_write_enhanced(
        &app->config, payload, 8, pid, false, raw, sizeof(raw));
    if(raw_length != 16) return false;

    nrf24_radio_ce_set(&app->radio, false);
    nrf24_radio_set_channel(&app->radio, channel);
    nrf24_radio_write_reg(&app->radio, NRF24_REG_STATUS, 0x70);
    nrf24_radio_command(&app->radio, NRF24_CMD_FLUSH_TX);

    uint8_t tx[17] = {NRF24_CMD_W_TX_PAYLOAD};
    memcpy(&tx[1], raw, 16);
    nrf24_radio_spi_trx(&app->radio, tx, NULL, sizeof(tx));
    furi_delay_us(130);
    nrf24_radio_ce_set(&app->radio, true);

    FuriHalCortexTimer timeout = furi_hal_cortex_timer_get(TX_TIMEOUT_US);
    bool sent = false;
    while(!furi_hal_cortex_timer_is_expired(timeout)) {
        if(nrf24_radio_read_reg(&app->radio, NRF24_REG_STATUS) & NRF24_STATUS_TX_DS) {
            sent = true;
            break;
        }
    }
    nrf24_radio_ce_set(&app->radio, false);
    return sent;
}

static void transmit_one_locked(
    PcSwitchApp* app,
    const uint8_t* payload,
    uint8_t channel,
    uint8_t pid) {
    if(send_packet(app, payload, channel, pid)) {
        app->sent_count++;
        app->last_burst_sent++;
    } else {
        app->last_sent = false;
    }
}

static FuriHalCortexTimer timer_at(FuriHalCortexTimer start, uint32_t offset_us) {
    start.value = offset_us * furi_hal_cortex_instructions_per_microsecond();
    return start;
}

static void transmit_locked(PcSwitchApp* app, const uint8_t* payload, bool advance_counter) {
    uint8_t local_payload[8];
    memcpy(local_payload, payload, sizeof(local_payload));
    if(advance_counter) local_payload[0] = app->sequence;

    app->last_sent = true;
    app->last_burst_sent = 0;
    FuriHalCortexTimer started = furi_hal_cortex_timer_get(0);

    if(app->hopping) {
        for(uint8_t repeat = 0; repeat < TX_REPEAT_COUNT; repeat++) {
            for(uint8_t hop = 0; hop < TX_HOP_COUNT; hop++) {
                uint32_t offset_us = repeat * TX_REPEAT_PERIOD_US + hop * TX_HOP_GAP_US;
                furi_hal_cortex_timer_wait(timer_at(started, offset_us));
                transmit_one_locked(
                    app, local_payload, hop_channels[hop], hop_pids[hop]);
            }
        }
    } else {
        /* Single-channel mode is retained for controlled debugging. */
        for(uint8_t repeat = 0; repeat < TX_REPEAT_COUNT; repeat++) {
            furi_hal_cortex_timer_wait(timer_at(started, repeat * TX_REPEAT_PERIOD_US));
            transmit_one_locked(app, local_payload, app->channel, app->pid);
            app->pid = (app->pid + 1) & 3;
        }
    }

    /* Keep back-to-back selections on the same 46 ms repeat schedule. */
    furi_hal_cortex_timer_wait(timer_at(started, TX_SELECTION_WINDOW_US));

    if(advance_counter) {
        app->last_sequence = app->sequence;
        app->sequence = (uint8_t)(app->sequence + 0x10);
    }
}

static void send_selected(PcSwitchApp* app) {
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    transmit_locked(app, payload_templates[app->selected], true);
    furi_mutex_release(app->mutex);
    view_port_update(app->view_port);
}

static void select_and_send(PcSwitchApp* app, uint8_t selected) {
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    app->selected = selected;
    transmit_locked(app, payload_templates[app->selected], true);
    furi_mutex_release(app->mutex);
    view_port_update(app->view_port);
}

static void send_custom(PcSwitchApp* app, const uint8_t* payload) {
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    transmit_locked(app, payload, false);
    furi_mutex_release(app->mutex);
    view_port_update(app->view_port);
}

static void draw_pc_button(
    Canvas* canvas,
    int32_t x,
    int32_t y,
    uint8_t number,
    bool selected) {
    char label[2] = {(char)('0' + number), '\0'};

    if(selected) {
        canvas_set_color(canvas, ColorBlack);
        canvas_draw_disc(canvas, x, y, 5);
        canvas_set_color(canvas, ColorWhite);
        canvas_draw_str_aligned(canvas, x, y, AlignCenter, AlignCenter, label);
        canvas_set_color(canvas, ColorBlack);
    } else {
        canvas_draw_circle(canvas, x, y, 5);
        canvas_draw_str_aligned(canvas, x, y, AlignCenter, AlignCenter, label);
    }
}

static void draw_callback(Canvas* canvas, void* context) {
    PcSwitchApp* app = context;
    furi_mutex_acquire(app->mutex, FuriWaitForever);

    char line[64];
    canvas_set_color(canvas, ColorBlack);
    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 10, "PC Switch");

    canvas_set_font(canvas, FontSecondary);
    if(app->hopping) {
        canvas_draw_str_aligned(canvas, 126, 10, AlignRight, AlignBottom, "HOP");
    } else {
        snprintf(line, sizeof(line), "CH%u", app->channel);
        canvas_draw_str_aligned(canvas, 126, 10, AlignRight, AlignBottom, line);
    }

    /* Momentum-style D-pad: cardinal buttons with a filled hover/selected state. */
    canvas_draw_circle(canvas, 64, 34, 20);
    draw_pc_button(canvas, 64, 20, 1, app->selected == 0); /* Up */
    draw_pc_button(canvas, 78, 34, 2, app->selected == 1); /* Right */
    draw_pc_button(canvas, 64, 48, 3, app->selected == 2); /* Down */
    draw_pc_button(canvas, 50, 34, 4, app->selected == 3); /* Left */

    snprintf(line, sizeof(line), "PC%u", app->selected + 1);
    canvas_draw_str_aligned(canvas, 64, 34, AlignCenter, AlignCenter, line);

    snprintf(
        line,
        sizeof(line),
        "NEXT:%02X  %u/%u %s",
        app->sequence,
        (unsigned)app->last_burst_sent,
        expected_packet_count(app),
        app->last_sent ? "OK" : "--");
    canvas_draw_str(canvas, 2, 63, line);

    furi_mutex_release(app->mutex);
}

static void input_callback(InputEvent* event, void* context) {
    PcSwitchApp* app = context;
    if(event->type == InputTypeLong && event->key == InputKeyBack) {
        app->running = false;
        return;
    }
    if(event->type != InputTypePress) return;

    switch(event->key) {
    case InputKeyUp:
        select_and_send(app, 0);
        break;
    case InputKeyRight:
        select_and_send(app, 1);
        break;
    case InputKeyDown:
        select_and_send(app, 2);
        break;
    case InputKeyLeft:
        select_and_send(app, 3);
        break;
    case InputKeyOk:
        send_selected(app);
        break;
    case InputKeyBack:
        app->running = false;
        break;
    default:
        break;
    }
}

static const char* skip_spaces(const char* text) {
    while(isspace((unsigned char)*text)) text++;
    return text;
}

static bool parse_u8(const char* text, uint8_t maximum, uint8_t* value) {
    char* end = NULL;
    unsigned long parsed = strtoul(text, &end, 10);
    if(end == text || *end != '\0' || parsed > maximum) return false;
    *value = (uint8_t)parsed;
    return true;
}

static bool parse_payload(const char* text, uint8_t payload[8]) {
    for(size_t i = 0; i < 8; i++) {
        if(!isxdigit((unsigned char)text[0]) || !isxdigit((unsigned char)text[1])) return false;
        char byte_text[3] = {text[0], text[1], '\0'};
        payload[i] = (uint8_t)strtoul(byte_text, NULL, 16);
        text += 2;
    }
    return *text == '\0';
}

static void print_usage(void) {
    printf("OK usage: pc <1-4|status|payload <16hex>|channel <0-125>|hops|exit\n");
}

static void print_selection_result(PcSwitchApp* app) {
    printf(
        "OK VER=%s PC=%u SEQ=%02X SENT=%u/%u TOTAL=%lu LAST=%s\n",
        APP_VERSION,
        app->selected + 1,
        app->last_sequence,
        (unsigned)app->last_burst_sent,
        expected_packet_count(app),
        (unsigned long)app->sent_count,
        app->last_sent ? "OK" : "--");
}

static void cli_callback(PipeSide* pipe, FuriString* args, void* context) {
    PcSwitchApp* app = context;
    pipe_install_as_stdio(pipe);

    char buffer[96];
    snprintf(buffer, sizeof(buffer), "%s", furi_string_get_cstr(args));
    size_t length = strlen(buffer);
    while(length > 0 && isspace((unsigned char)buffer[length - 1])) {
        buffer[--length] = '\0';
    }
    const char* command = skip_spaces(buffer);

    if(strcmp(command, "status") == 0) {
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        printf(
            "OK VER=%s PC=%u MODE=%s CH=%u NEXT=%02X LAST_SENT=%u/%u TOTAL=%lu LAST=%s\n",
            APP_VERSION,
            app->selected + 1,
            app->hopping ? "HOP" : "SINGLE",
            app->channel,
            app->sequence,
            (unsigned)app->last_burst_sent,
            expected_packet_count(app),
            (unsigned long)app->sent_count,
            app->last_sent ? "OK" : "--");
        furi_mutex_release(app->mutex);
        return;
    }

    if(strcmp(command, "exit") == 0) {
        app->running = false;
        printf("OK exiting\n");
        return;
    }

    if(strcmp(command, "help") == 0 || *command == '\0') {
        print_usage();
        return;
    }

    uint8_t selected = 0;
    if(parse_u8(command, 4, &selected) && selected >= 1) {
        select_and_send(app, selected - 1);
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        print_selection_result(app);
        furi_mutex_release(app->mutex);
        return;
    }

    if(strncmp(command, "select ", 7) == 0 || strncmp(command, "send ", 5) == 0) {
        const char* value = skip_spaces(strchr(command, ' ') + 1);
        if(parse_u8(value, 4, &selected) && selected >= 1) {
            select_and_send(app, selected - 1);
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            print_selection_result(app);
            furi_mutex_release(app->mutex);
            return;
        }
    }

    if(strcmp(command, "hops") == 0) {
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        app->hopping = true;
        app->pid = 0;
        furi_mutex_release(app->mutex);
        printf(
            "OK MODE=HOP ORDER=4/1,19/3,69/2,54/0 REPEATS=%u GAP=4ms PERIOD=46ms\n",
            TX_REPEAT_COUNT);
        view_port_update(app->view_port);
        return;
    }

    if(strncmp(command, "payload ", 8) == 0) {
        uint8_t payload[8];
        const char* value = skip_spaces(command + 8);
        if(parse_payload(value, payload)) {
            send_custom(app, payload);
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            printf(
                "OK PAYLOAD=%s SENT=%u/%u LAST=%s\n",
                value,
                (unsigned)app->last_burst_sent,
                expected_packet_count(app),
                app->last_sent ? "OK" : "--");
            furi_mutex_release(app->mutex);
            return;
        }
    }

    if(strncmp(command, "channel ", 8) == 0) {
        uint8_t channel = 0;
        const char* value = skip_spaces(command + 8);
        if(parse_u8(value, 125, &channel)) {
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            app->channel = channel;
            app->hopping = false;
            app->pid = 0;
            nrf24_radio_set_channel(&app->radio, channel);
            furi_mutex_release(app->mutex);
            printf("OK MODE=SINGLE CH=%u REPEATS=%u PERIOD=46ms\n", channel, TX_REPEAT_COUNT);
            view_port_update(app->view_port);
            return;
        }
    }

    printf("ERR unknown command\n");
    print_usage();
}

static PcSwitchApp* app_alloc(void) {
    PcSwitchApp* app = malloc(sizeof(PcSwitchApp));
    furi_check(app);
    memset(app, 0, sizeof(*app));

    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->radio.handle = &furi_hal_spi_bus_handle_external;
    app->radio.ce = &gpio_ext_pb2;
    app->channel = DEFAULT_CHANNEL;
    app->sequence = INITIAL_SEQUENCE;
    app->last_sequence = INITIAL_SEQUENCE;
    app->hopping = true;
    app->running = true;
    xn297_known_init(&app->config, true, true);
    xn297_known_set_address(&app->config, address, sizeof(address));
    configure_radio(app);

    app->gui = furi_record_open(RECORD_GUI);
    app->view_port = view_port_alloc();
    view_port_draw_callback_set(app->view_port, draw_callback, app);
    view_port_input_callback_set(app->view_port, input_callback, app);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    app->cli = furi_record_open(RECORD_CLI);
    cli_registry_add_command(app->cli, "pc", CliCommandFlagParallelSafe, cli_callback, app);
    return app;
}

static void app_free(PcSwitchApp* app) {
    cli_registry_delete_command(app->cli, "pc");
    furi_record_close(RECORD_CLI);
    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);
    furi_record_close(RECORD_GUI);

    furi_mutex_acquire(app->mutex, FuriWaitForever);
    nrf24_radio_deinit(&app->radio);
    furi_mutex_release(app->mutex);
    furi_mutex_free(app->mutex);
    free(app);
}

int32_t pc_switch_app(void* context) {
    UNUSED(context);
    PcSwitchApp* app = app_alloc();
    FURI_LOG_I(
        TAG,
        "PC Switch " APP_VERSION " ready; %u repeats, shared counter, 4/1>19/3>69/2>54/0",
        TX_REPEAT_COUNT);

    while(app->running) {
        furi_delay_ms(50);
    }

    app_free(app);
    return 0;
}
