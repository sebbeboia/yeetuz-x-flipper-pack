/*
 * YEETUZ-X UART Term
 * A serial console bridge: turns the Flipper into a UART terminal you wire to a
 * target device's console header (pin 13 TX, pin 14 RX, pin 11 GND, 3.3V logic).
 *
 * Use for embedded bring-up / router & IoT console access on hardware you own or
 * are contracted to assess. It is a terminal, not an attack tool: it shows what
 * the target prints and lets you type lines back. Optional session logging writes
 * the target's output to SD as evidence; an action log records connect/disconnect
 * and every line you send.
 *
 *   TX (pin 13) -> target RX
 *   RX (pin 14) <- target TX
 *   GND (pin 11) -> target GND
 *   WARNING: Flipper GPIO is 3.3V. Never feed 5V into pin 13/14.
 *
 * Built against Momentum / official SDK API 87.1 (ufbt release 1.4.3).
 */

#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_serial.h>
#include <furi_hal_serial_control.h>

#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/view.h>
#include <gui/modules/variable_item_list.h>
#include <gui/modules/text_input.h>
#include <input/input.h>
#include <notification/notification.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#define APPID "yeetuz_uart_term"
#define DATA_DIR "/ext/apps_data/" APPID

typedef enum {
    ViewConfig,
    ViewTerm,
    ViewText,
} AppViewId;

// --- terminal line ring -----------------------------------------------------
#define TERM_COLS 21
#define TERM_ROWS 120
#define VISIBLE_ROWS 7

static const uint32_t baud_values[] = {9600, 19200, 38400, 57600, 115200, 230400};
static const char* const baud_names[] = {"9600", "19200", "38400", "57600", "115200", "230400"};
#define NUM_BAUDS (sizeof(baud_values) / sizeof(baud_values[0]))
#define DEFAULT_BAUD_IDX 4 // 115200

// line-ending choices
static const char* const lineend_names[] = {"CRLF", "LF", "CR", "None"};
#define NUM_LINEENDS 4

typedef struct {
    Gui* gui;
    ViewDispatcher* vd;
    NotificationApp* notif;
    Storage* storage;

    VariableItemList* config_list;
    View* term_view;
    TextInput* text_input;

    FuriMutex* mutex;

    // config
    uint8_t baud_idx;
    uint8_t lineend_idx;
    bool log_enabled;

    // serial + rx
    FuriHalSerialHandle* serial;
    bool connected;
    FuriStreamBuffer* rx_stream;
    FuriThread* worker;
    volatile bool worker_running;
    File* logfile;

    // console ring (guarded by mutex)
    char lines[TERM_ROWS][TERM_COLS + 1];
    int line_head; // slot of oldest logical line
    int line_count; // logical lines in use (>=1)
    int cur_col; // column in current (last) line
    uint32_t rx_count;
    int scroll; // lines scrolled up from bottom
    bool live; // auto-follow bottom

    char text_buf[128];
} App;

// --- terminal ring helpers (caller holds app->mutex) ------------------------

static int term_slot(App* app, int logical) {
    return (app->line_head + logical) % TERM_ROWS;
}

static void term_reset(App* app) {
    app->line_head = 0;
    app->line_count = 1;
    app->cur_col = 0;
    memset(app->lines[0], 0, TERM_COLS + 1);
    app->scroll = 0;
    app->live = true;
}

static void term_newline(App* app) {
    if(app->line_count < TERM_ROWS) {
        app->line_count++;
    } else {
        app->line_head = (app->line_head + 1) % TERM_ROWS; // drop oldest
    }
    int cur = term_slot(app, app->line_count - 1);
    memset(app->lines[cur], 0, TERM_COLS + 1);
    app->cur_col = 0;
}

static void term_putc(App* app, char c) {
    if(c == '\n') {
        term_newline(app);
        return;
    }
    if(c == '\r') {
        app->cur_col = 0; // carriage return: overwrite current line
        return;
    }
    if(c == '\t') c = ' ';
    if(c < 0x20 || c > 0x7E) c = '.'; // render non-printable as a dot

    if(app->cur_col >= TERM_COLS) term_newline(app);
    int cur = term_slot(app, app->line_count - 1);
    app->lines[cur][app->cur_col] = c;
    app->cur_col++;
    if(app->cur_col <= TERM_COLS) app->lines[cur][app->cur_col] = '\0';
}

// --- SD logging -------------------------------------------------------------

static void log_action(App* app, const char* fmt, ...) {
    storage_common_mkdir(app->storage, DATA_DIR);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, DATA_DIR "/actions.log", FSAM_WRITE, FSOM_OPEN_APPEND)) {
        DateTime dt;
        furi_hal_rtc_get_datetime(&dt);
        FuriString* body = furi_string_alloc();
        va_list args;
        va_start(args, fmt);
        furi_string_vprintf(body, fmt, args);
        va_end(args);
        FuriString* line = furi_string_alloc_printf(
            "%04u-%02u-%02u %02u:%02u:%02u  %s\n",
            dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second,
            furi_string_get_cstr(body));
        storage_file_write(f, furi_string_get_cstr(line), furi_string_size(line));
        furi_string_free(line);
        furi_string_free(body);
    }
    storage_file_close(f);
    storage_file_free(f);
}

// --- serial -----------------------------------------------------------------

static void lineend_bytes(uint8_t idx, const char** out, size_t* len) {
    switch(idx) {
    case 0:
        *out = "\r\n";
        *len = 2;
        break;
    case 1:
        *out = "\n";
        *len = 1;
        break;
    case 2:
        *out = "\r";
        *len = 1;
        break;
    default:
        *out = "";
        *len = 0;
        break;
    }
}

// ISR context: drain all available bytes into the stream buffer.
static void uart_rx_cb(FuriHalSerialHandle* handle, FuriHalSerialRxEvent event, void* ctx) {
    App* app = ctx;
    if(event & FuriHalSerialRxEventData) {
        while(furi_hal_serial_async_rx_available(handle)) {
            uint8_t b = furi_hal_serial_async_rx(handle);
            furi_stream_buffer_send(app->rx_stream, &b, 1, 0);
        }
    }
}

static int32_t rx_worker(void* context) {
    App* app = context;
    uint8_t buf[128];
    while(app->worker_running) {
        size_t n = furi_stream_buffer_receive(app->rx_stream, buf, sizeof(buf), 50);
        if(n == 0) continue;

        furi_mutex_acquire(app->mutex, FuriWaitForever);
        for(size_t i = 0; i < n; i++) {
            term_putc(app, (char)buf[i]);
            app->rx_count++;
        }
        furi_mutex_release(app->mutex);

        if(app->log_enabled && app->logfile) {
            storage_file_write(app->logfile, buf, n);
        }
    }
    return 0;
}

static bool uart_connect(App* app) {
    app->serial = furi_hal_serial_control_acquire(FuriHalSerialIdUsart);
    if(!app->serial) return false;

    furi_hal_serial_init(app->serial, baud_values[app->baud_idx]);

    furi_mutex_acquire(app->mutex, FuriWaitForever);
    term_reset(app);
    app->rx_count = 0;
    furi_mutex_release(app->mutex);

    app->rx_stream = furi_stream_buffer_alloc(2048, 1);

    if(app->log_enabled) {
        storage_common_mkdir(app->storage, DATA_DIR);
        DateTime dt;
        furi_hal_rtc_get_datetime(&dt);
        FuriString* path = furi_string_alloc_printf(
            DATA_DIR "/session_%04u%02u%02u_%02u%02u%02u.log",
            dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second);
        app->logfile = storage_file_alloc(app->storage);
        if(!storage_file_open(
               app->logfile, furi_string_get_cstr(path), FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
            storage_file_free(app->logfile);
            app->logfile = NULL;
        }
        furi_string_free(path);
    }

    app->worker_running = true;
    app->worker = furi_thread_alloc_ex("UartRxWorker", 2048, rx_worker, app);
    furi_thread_start(app->worker);

    furi_hal_serial_async_rx_start(app->serial, uart_rx_cb, app, false);
    app->connected = true;

    log_action(
        app, "CONNECT baud=%s lineend=%s log=%s",
        baud_names[app->baud_idx], lineend_names[app->lineend_idx],
        app->log_enabled ? "on" : "off");
    return true;
}

static void uart_disconnect(App* app) {
    if(!app->connected) return;

    furi_hal_serial_async_rx_stop(app->serial);

    app->worker_running = false;
    furi_thread_join(app->worker);
    furi_thread_free(app->worker);
    app->worker = NULL;

    furi_hal_serial_deinit(app->serial);
    furi_hal_serial_control_release(app->serial);
    app->serial = NULL;

    if(app->rx_stream) {
        furi_stream_buffer_free(app->rx_stream);
        app->rx_stream = NULL;
    }
    if(app->logfile) {
        storage_file_close(app->logfile);
        storage_file_free(app->logfile);
        app->logfile = NULL;
    }

    log_action(app, "DISCONNECT rx_bytes=%lu", (unsigned long)app->rx_count);
    app->connected = false;
}

static void uart_send(App* app, const char* data, size_t len) {
    if(!app->connected || len == 0) return;
    furi_hal_serial_tx(app->serial, (const uint8_t*)data, len);
}

static void text_input_done_cb(void* context); // fwd decl (used by terminal OK)

// --- terminal view (custom) -------------------------------------------------

static void term_draw_cb(Canvas* canvas, void* model) {
    App* app = *(App**)model;
    furi_mutex_acquire(app->mutex, FuriWaitForever);

    canvas_clear(canvas);

    // header
    canvas_set_font(canvas, FontSecondary);
    char hdr[40];
    snprintf(
        hdr, sizeof(hdr), "%s 8N1  RX:%lu %s",
        baud_names[app->baud_idx], (unsigned long)app->rx_count,
        app->live ? "LIVE" : "SCRL");
    canvas_draw_str(canvas, 0, 7, hdr);
    canvas_draw_line(canvas, 0, 9, 128, 9);

    // console body: VISIBLE_ROWS lines, FontKeyboard (small monospace)
    canvas_set_font(canvas, FontKeyboard);
    int bottom = app->line_count - 1 - app->scroll;
    if(bottom < 0) bottom = 0;
    int top = bottom - (VISIBLE_ROWS - 1);
    if(top < 0) top = 0;

    int y = 18;
    for(int logical = top; logical <= bottom; logical++) {
        int slot = term_slot(app, logical);
        canvas_draw_str(canvas, 0, y, app->lines[slot]);
        y += 7;
    }

    furi_mutex_release(app->mutex);
}

static bool term_input_cb(InputEvent* event, void* context) {
    App* app = context;
    bool handled = true;

    if(event->type == InputTypeShort || event->type == InputTypeRepeat) {
        switch(event->key) {
        case InputKeyBack:
            if(event->type == InputTypeShort) {
                uart_disconnect(app);
                view_dispatcher_switch_to_view(app->vd, ViewConfig);
            }
            break;
        case InputKeyOk:
            if(event->type == InputTypeShort) {
                text_input_reset(app->text_input);
                memset(app->text_buf, 0, sizeof(app->text_buf));
                text_input_set_header_text(app->text_input, "Line to send (OK=send):");
                text_input_set_result_callback(
                    app->text_input,
                    text_input_done_cb,
                    app,
                    app->text_buf,
                    sizeof(app->text_buf),
                    true);
                view_dispatcher_switch_to_view(app->vd, ViewText);
            }
            break;
        case InputKeyLeft:
            if(event->type == InputTypeShort) {
                char c = 0x03; // Ctrl-C
                uart_send(app, &c, 1);
                log_action(app, "TX <Ctrl-C>");
            }
            break;
        case InputKeyRight:
            if(event->type == InputTypeShort) {
                const char* le;
                size_t ll;
                lineend_bytes(app->lineend_idx, &le, &ll);
                uart_send(app, le, ll);
                log_action(app, "TX <Enter>");
            }
            break;
        case InputKeyUp:
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            if(app->scroll < app->line_count - 1) app->scroll++;
            app->live = false;
            furi_mutex_release(app->mutex);
            break;
        case InputKeyDown:
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            if(app->scroll > 0) app->scroll--;
            if(app->scroll == 0) app->live = true;
            furi_mutex_release(app->mutex);
            break;
        default:
            handled = false;
            break;
        }
    } else {
        handled = false;
    }
    return handled;
}

// --- text input callback ----------------------------------------------------

static void text_input_done_cb(void* context) {
    App* app = context;
    size_t tlen = strlen(app->text_buf);
    if(tlen > 0) uart_send(app, app->text_buf, tlen);
    const char* le;
    size_t ll;
    lineend_bytes(app->lineend_idx, &le, &ll);
    uart_send(app, le, ll);
    log_action(app, "TX %s", app->text_buf);
    view_dispatcher_switch_to_view(app->vd, ViewTerm);
}

static uint32_t text_prev_cb(void* context) {
    UNUSED(context);
    return ViewTerm;
}

// --- config view ------------------------------------------------------------

static void cfg_baud_change(VariableItem* item) {
    App* app = variable_item_get_context(item);
    uint8_t idx = variable_item_get_current_value_index(item);
    app->baud_idx = idx;
    variable_item_set_current_value_text(item, baud_names[idx]);
}

static void cfg_lineend_change(VariableItem* item) {
    App* app = variable_item_get_context(item);
    uint8_t idx = variable_item_get_current_value_index(item);
    app->lineend_idx = idx;
    variable_item_set_current_value_text(item, lineend_names[idx]);
}

static void cfg_log_change(VariableItem* item) {
    App* app = variable_item_get_context(item);
    uint8_t idx = variable_item_get_current_value_index(item);
    app->log_enabled = (idx == 1);
    variable_item_set_current_value_text(item, idx == 1 ? "On" : "Off");
}

static void cfg_enter_cb(void* context, uint32_t index) {
    UNUSED(index);
    App* app = context;
    if(uart_connect(app)) {
        notification_message(app->notif, &sequence_blink_blue_100);
        view_dispatcher_switch_to_view(app->vd, ViewTerm);
    } else {
        notification_message(app->notif, &sequence_error);
    }
}

static bool nav_exit_cb(void* context) {
    UNUSED(context);
    return false; // not consumed -> dispatcher stops -> app exits
}

// --- entry point ------------------------------------------------------------

int32_t yeetuz_uart_term_app(void* p) {
    UNUSED(p);
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));
    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->baud_idx = DEFAULT_BAUD_IDX;
    app->lineend_idx = 0; // CRLF
    app->log_enabled = true;
    term_reset(app);

    app->gui = furi_record_open(RECORD_GUI);
    app->notif = furi_record_open(RECORD_NOTIFICATION);
    app->storage = furi_record_open(RECORD_STORAGE);

    app->vd = view_dispatcher_alloc();
    view_dispatcher_attach_to_gui(app->vd, app->gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_set_event_callback_context(app->vd, app);

    // config view
    app->config_list = variable_item_list_alloc();
    VariableItem* it;
    it = variable_item_list_add(app->config_list, "Baud", NUM_BAUDS, cfg_baud_change, app);
    variable_item_set_current_value_index(it, app->baud_idx);
    variable_item_set_current_value_text(it, baud_names[app->baud_idx]);
    it = variable_item_list_add(app->config_list, "Line end", NUM_LINEENDS, cfg_lineend_change, app);
    variable_item_set_current_value_index(it, app->lineend_idx);
    variable_item_set_current_value_text(it, lineend_names[app->lineend_idx]);
    it = variable_item_list_add(app->config_list, "Log to SD", 2, cfg_log_change, app);
    variable_item_set_current_value_index(it, app->log_enabled ? 1 : 0);
    variable_item_set_current_value_text(it, app->log_enabled ? "On" : "Off");
    variable_item_list_set_enter_callback(app->config_list, cfg_enter_cb, app);

    View* cfg_view = variable_item_list_get_view(app->config_list);
    view_dispatcher_add_view(app->vd, ViewConfig, cfg_view);

    // terminal view (custom, model holds App*)
    app->term_view = view_alloc();
    view_set_context(app->term_view, app);
    view_set_draw_callback(app->term_view, term_draw_cb);
    view_set_input_callback(app->term_view, term_input_cb);
    view_allocate_model(app->term_view, ViewModelTypeLocking, sizeof(App*));
    with_view_model(app->term_view, App** m, { *m = app; }, false);
    view_dispatcher_add_view(app->vd, ViewTerm, app->term_view);

    // text input view
    app->text_input = text_input_alloc();
    text_input_set_result_callback(
        app->text_input, text_input_done_cb, app, app->text_buf, sizeof(app->text_buf), true);
    View* text_view = text_input_get_view(app->text_input);
    view_set_previous_callback(text_view, text_prev_cb);
    view_dispatcher_add_view(app->vd, ViewText, text_view);

    view_dispatcher_set_navigation_event_callback(app->vd, nav_exit_cb);

    view_dispatcher_switch_to_view(app->vd, ViewConfig);
    view_dispatcher_run(app->vd);

    // teardown
    uart_disconnect(app);
    view_dispatcher_remove_view(app->vd, ViewConfig);
    view_dispatcher_remove_view(app->vd, ViewTerm);
    view_dispatcher_remove_view(app->vd, ViewText);
    variable_item_list_free(app->config_list);
    view_free(app->term_view);
    text_input_free(app->text_input);
    view_dispatcher_free(app->vd);

    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_GUI);
    furi_mutex_free(app->mutex);
    free(app);
    return 0;
}
