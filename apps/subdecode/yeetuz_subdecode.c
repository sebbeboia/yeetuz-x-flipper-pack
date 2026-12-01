/*
 * YEETUZ-X Sub Decode - passive Sub-GHz OOK protocol decoder dashboard.
 *
 * Receive only. Pick a frequency, and the app live-decodes known OOK protocols
 * (Princeton, CAME, NICE, Keeloq-static, Holtek, etc) coming off the air and
 * shows the protocol + decoded fields of the last catch, with a running count.
 * Each decode is logged to /ext/apps_data/yeetuz_subdecode/actions.log.
 *
 * 100% passive (RX): no transmit. Uses the internal CC1101. OOK preset covers
 * the common remote/sensor protocols; FSK-only signals won't decode here.
 * Built via ufbt, API 87.1.
 */

#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <gui/view.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/modules/text_box.h>
#include <input/input.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#include <subghz/subghz_worker.h>
#include <subghz/receiver.h>
#include <subghz/environment.h>
#include <subghz/subghz_protocol_registry.h>
#include <subghz/types.h>
#include <subghz/protocols/base.h>
#include <lib/subghz/devices/devices.h>
#include <lib/subghz/devices/preset.h>
#include <lib/subghz/devices/cc1101_int/cc1101_int_interconnect.h>

#define APPID "yeetuz_subdecode"

typedef struct {
    const char* label;
    uint32_t freq;
} FreqItem;

static const FreqItem freqs[] = {
    {"433.92 MHz", 433920000},
    {"315.00 MHz", 315000000},
    {"868.35 MHz", 868350000},
    {"390.00 MHz", 390000000},
    {"303.87 MHz", 303875000},
};
#define FREQ_COUNT (sizeof(freqs) / sizeof(freqs[0]))

#define MENU_ABOUT 1000

typedef enum {
    ViewMenu = 0,
    ViewMonitor,
    ViewAbout,
} ViewId;

typedef struct {
    uint32_t freq;
    uint32_t count;
    char text[256]; /* decoded fields of the last catch */
} MonitorModel;

typedef struct {
    Gui* gui;
    ViewDispatcher* vd;
    Submenu* menu;
    View* monitor;
    TextBox* about;

    NotificationApp* notifications;
    Storage* storage;

    const SubGhzDevice* device;
    SubGhzEnvironment* environment;
    SubGhzReceiver* receiver;
    SubGhzWorker* worker;
    bool rx_running;
    uint32_t cur_freq;

    FuriString* about_text;
} SubApp;

/* ============================ logging ============================ */

static void sub_log(SubApp* app, const char* fmt, ...) {
    storage_common_mkdir(app->storage, "/ext/apps_data");
    storage_common_mkdir(app->storage, "/ext/apps_data/" APPID);

    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(
           f, "/ext/apps_data/" APPID "/actions.log", FSAM_WRITE, FSOM_OPEN_APPEND)) {
        DateTime dt;
        furi_hal_rtc_get_datetime(&dt);
        FuriString* msg = furi_string_alloc();
        va_list args;
        va_start(args, fmt);
        furi_string_vprintf(msg, fmt, args);
        va_end(args);
        FuriString* line = furi_string_alloc_printf(
            "%04u-%02u-%02u %02u:%02u:%02u  %s\n",
            dt.year,
            dt.month,
            dt.day,
            dt.hour,
            dt.minute,
            dt.second,
            furi_string_get_cstr(msg));
        storage_file_write(f, furi_string_get_cstr(line), furi_string_size(line));
        furi_string_free(line);
        furi_string_free(msg);
    }
    storage_file_close(f);
    storage_file_free(f);
}

/* ============================ decode callback ============================ */

/* runs in the worker thread when a protocol is successfully decoded */
static void sub_rx_decoded(SubGhzReceiver* receiver, SubGhzProtocolDecoderBase* base, void* ctx) {
    SubApp* app = ctx;

    FuriString* s = furi_string_alloc();
    if(subghz_protocol_decoder_base_get_string(base, s)) {
        const char* cstr = furi_string_get_cstr(s);

        with_view_model(
            app->monitor,
            MonitorModel * m,
            {
                strncpy(m->text, cstr, sizeof(m->text) - 1);
                m->text[sizeof(m->text) - 1] = '\0';
                m->count++;
            },
            true);

        /* log the first line (protocol summary) as capture evidence */
        FuriString* first = furi_string_alloc();
        size_t nl = 0;
        while(cstr[nl] != '\0' && cstr[nl] != '\n') nl++;
        furi_string_set_strn(first, cstr, nl);
        sub_log(app, "DECODE freq=%lu %s", (unsigned long)app->cur_freq, furi_string_get_cstr(first));
        furi_string_free(first);

        notification_message(app->notifications, &sequence_blink_green_10);
    }
    furi_string_free(s);
    subghz_receiver_reset(receiver);
}

/* ============================ rx control ============================ */

static void sub_rx_start(SubApp* app, uint32_t freq) {
    app->cur_freq = freq;

    with_view_model(
        app->monitor,
        MonitorModel * m,
        {
            m->freq = freq;
            m->count = 0;
            strncpy(m->text, "Listening...", sizeof(m->text) - 1);
            m->text[sizeof(m->text) - 1] = '\0';
        },
        true);

    subghz_receiver_reset(app->receiver);

    subghz_devices_begin(app->device);
    subghz_devices_reset(app->device);
    subghz_devices_load_preset(app->device, FuriHalSubGhzPresetOok650Async, NULL);
    subghz_devices_set_frequency(app->device, freq);

    subghz_worker_start(app->worker);
    subghz_devices_start_async_rx(app->device, subghz_worker_rx_callback, app->worker);
    app->rx_running = true;
    sub_log(app, "RX start freq=%lu", (unsigned long)freq);
}

static void sub_rx_stop(SubApp* app) {
    if(!app->rx_running) return;
    subghz_devices_stop_async_rx(app->device);
    subghz_worker_stop(app->worker);
    subghz_devices_sleep(app->device);
    subghz_devices_end(app->device);
    app->rx_running = false;
    sub_log(app, "RX stop");
}

/* ============================ monitor view ============================ */

static void sub_monitor_draw(Canvas* canvas, void* model) {
    MonitorModel* m = model;
    canvas_clear(canvas);

    canvas_set_font(canvas, FontSecondary);
    char hdr[40];
    snprintf(
        hdr,
        sizeof(hdr),
        "%lu.%02lu MHz   decoded: %lu",
        (unsigned long)(m->freq / 1000000),
        (unsigned long)((m->freq % 1000000) / 10000),
        (unsigned long)m->count);
    canvas_draw_str(canvas, 2, 9, hdr);
    canvas_draw_line(canvas, 0, 12, 128, 12);

    /* draw up to 5 lines of the decoded text, splitting on '\n' */
    const char* p = m->text;
    int y = 23;
    for(int line = 0; line < 5 && *p != '\0'; line++) {
        char buf[24];
        int i = 0;
        while(*p != '\0' && *p != '\n' && i < (int)sizeof(buf) - 1) {
            buf[i++] = *p++;
        }
        buf[i] = '\0';
        canvas_draw_str(canvas, 2, y, buf);
        y += 10;
        if(*p == '\n') p++;
    }
}

static bool sub_monitor_input(InputEvent* event, void* ctx) {
    UNUSED(ctx);
    UNUSED(event);
    return false; /* Back handled by previous-callback (stops RX) */
}

static uint32_t sub_monitor_prev(void* ctx) {
    SubApp* app = ctx;
    sub_rx_stop(app);
    return ViewMenu;
}

/* ============================ menu ============================ */

static void sub_menu_cb(void* ctx, uint32_t index) {
    SubApp* app = ctx;
    if(index == MENU_ABOUT) {
        view_dispatcher_switch_to_view(app->vd, ViewAbout);
        return;
    }
    if(index < FREQ_COUNT) {
        sub_rx_start(app, freqs[index].freq);
        view_dispatcher_switch_to_view(app->vd, ViewMonitor);
    }
}

static uint32_t sub_to_menu(void* ctx) {
    UNUSED(ctx);
    return ViewMenu;
}

static bool sub_back(void* ctx) {
    SubApp* app = ctx;
    view_dispatcher_stop(app->vd);
    return true;
}

/* ============================ setup / teardown ============================ */

static SubApp* sub_alloc(void) {
    SubApp* app = malloc(sizeof(SubApp));

    app->gui = furi_record_open(RECORD_GUI);
    app->notifications = furi_record_open(RECORD_NOTIFICATION);
    app->storage = furi_record_open(RECORD_STORAGE);

    app->rx_running = false;
    app->cur_freq = 0;

    subghz_devices_init();
    app->device = subghz_devices_get_by_name(SUBGHZ_DEVICE_CC1101_INT_NAME);

    app->environment = subghz_environment_alloc();
    subghz_environment_set_protocol_registry(
        app->environment, (void*)&subghz_protocol_registry);

    app->receiver = subghz_receiver_alloc_init(app->environment);
    subghz_receiver_set_filter(app->receiver, SubGhzProtocolFlag_Decodable);
    subghz_receiver_set_rx_callback(app->receiver, sub_rx_decoded, app);

    app->worker = subghz_worker_alloc();
    subghz_worker_set_overrun_callback(
        app->worker, (SubGhzWorkerOverrunCallback)subghz_receiver_reset);
    subghz_worker_set_pair_callback(
        app->worker, (SubGhzWorkerPairCallback)subghz_receiver_decode);
    subghz_worker_set_context(app->worker, app->receiver);

    app->about_text = furi_string_alloc_set(
        "YEETUZ-X Sub Decode\n"
        "Passive Sub-GHz OOK decoder.\n\n"
        "Pick a frequency; the app shows\n"
        "the protocol + fields of each\n"
        "decoded signal (Princeton, CAME,\n"
        "NICE, Keeloq, Holtek, ...).\n\n"
        "RX ONLY - no transmit.\n"
        "OOK preset; FSK-only signals\n"
        "won't decode here.\n\n"
        "Logged to\n"
        "/ext/apps_data/" APPID "/actions.log\n"
        "Author: yeetuz-x");

    app->vd = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->vd, app);
    view_dispatcher_set_navigation_event_callback(app->vd, sub_back);

    app->menu = submenu_alloc();
    submenu_set_header(app->menu, "Sub Decode - pick freq");
    for(uint32_t i = 0; i < FREQ_COUNT; i++) {
        submenu_add_item(app->menu, freqs[i].label, i, sub_menu_cb, app);
    }
    submenu_add_item(app->menu, "About", MENU_ABOUT, sub_menu_cb, app);
    view_dispatcher_add_view(app->vd, ViewMenu, submenu_get_view(app->menu));

    app->monitor = view_alloc();
    view_allocate_model(app->monitor, ViewModelTypeLocking, sizeof(MonitorModel));
    view_set_context(app->monitor, app);
    view_set_draw_callback(app->monitor, sub_monitor_draw);
    view_set_input_callback(app->monitor, sub_monitor_input);
    view_set_previous_callback(app->monitor, sub_monitor_prev);
    view_dispatcher_add_view(app->vd, ViewMonitor, app->monitor);

    app->about = text_box_alloc();
    text_box_set_font(app->about, TextBoxFontText);
    text_box_set_text(app->about, furi_string_get_cstr(app->about_text));
    view_set_previous_callback(text_box_get_view(app->about), sub_to_menu);
    view_dispatcher_add_view(app->vd, ViewAbout, text_box_get_view(app->about));

    view_dispatcher_attach_to_gui(app->vd, app->gui, ViewDispatcherTypeFullscreen);
    return app;
}

static void sub_free(SubApp* app) {
    sub_rx_stop(app);

    view_dispatcher_remove_view(app->vd, ViewMenu);
    view_dispatcher_remove_view(app->vd, ViewMonitor);
    view_dispatcher_remove_view(app->vd, ViewAbout);

    submenu_free(app->menu);
    view_free(app->monitor);
    text_box_free(app->about);
    view_dispatcher_free(app->vd);

    subghz_worker_free(app->worker);
    subghz_receiver_free(app->receiver);
    subghz_environment_free(app->environment);
    subghz_devices_deinit();

    furi_string_free(app->about_text);

    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t yeetuz_subdecode_app(void* p) {
    UNUSED(p);
    SubApp* app = sub_alloc();
    view_dispatcher_switch_to_view(app->vd, ViewMenu);
    view_dispatcher_run(app->vd);
    sub_free(app);
    return 0;
}
