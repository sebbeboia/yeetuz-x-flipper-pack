/*
 * YEETUZ-X RF Scout — passiv Sub-GHz RSSI-skanner (intern CC1101).
 * Kun MOTTAK: sweeper en liste av vanlige frekvenser, viser live RSSI-stolper,
 * markerer sterkeste. OK logger gjeldende topp til SD med tidsstempel. Ingen TX.
 *
 * Mønster: ViewDispatcher + 3 views (meny / skanner / om), egen worker-tråd for
 * sweepen, SD-logg under /ext/apps_data/yeetuz_rfscout/.  fap_author: yeetuz-x
 */
#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_subghz.h>
#include <lib/subghz/devices/cc1101_configs.h>
#include <furi_hal_rtc.h>
#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/view.h>
#include <gui/modules/submenu.h>
#include <gui/modules/widget.h>
#include <gui/elements.h>
#include <notification/notification.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#define TAG "RFScout"
#define APP_DATA_DIR EXT_PATH("apps_data/yeetuz_rfscout")
#define LOG_PATH APP_DATA_DIR "/scan.log"

// Vanlige Sub-GHz-frekvenser (Hz). Ugyldige for regionen hoppes over ved kjoretid.
static const uint32_t kFreqs[] = {
    300000000, 303875000, 310000000, 315000000, 318000000,
    390000000, 418000000, 433075000, 433920000, 434420000,
    438900000, 868350000, 915000000, 925000000,
};
#define FREQ_COUNT (sizeof(kFreqs) / sizeof(kFreqs[0]))

// RSSI-vindu for stolpehoyde (dBm)
#define RSSI_FLOOR (-95.0f)
#define RSSI_CEIL (-30.0f)

typedef enum {
    ViewMenu,
    ViewScan,
    ViewAbout,
} RfView;

typedef enum {
    SubmenuScan,
    SubmenuAbout,
} MenuIndex;

// Delt modell for skanner-viewet (laast av view-systemet)
typedef struct {
    float rssi[FREQ_COUNT];
    uint8_t peak_idx;
    uint32_t sweeps;
    bool have_data;
} ScanModel;

typedef struct {
    Gui* gui;
    ViewDispatcher* vd;
    Submenu* menu;
    View* scan;
    Widget* about;
    NotificationApp* notif;
    Storage* storage;

    FuriThread* worker;
    volatile bool worker_running;
} App;

/* ---------------- Sub-GHz worker ---------------- */

static int32_t scout_worker(void* ctx) {
    App* app = ctx;

    furi_hal_subghz_reset();
    furi_hal_subghz_load_custom_preset(subghz_device_cc1101_preset_ook_650khz_async_regs);

    while(app->worker_running) {
        float local[FREQ_COUNT];
        float best = -200.0f;
        uint8_t best_i = 0;

        for(size_t i = 0; i < FREQ_COUNT && app->worker_running; i++) {
            uint32_t f = kFreqs[i];
            if(!furi_hal_subghz_is_frequency_valid(f)) {
                local[i] = RSSI_FLOOR;
                continue;
            }
            furi_hal_subghz_idle();
            furi_hal_subghz_set_frequency_and_path(f);
            furi_hal_subghz_flush_rx();
            furi_hal_subghz_rx();
            furi_delay_ms(3); // la RSSI-maaleren sette seg
            float r = furi_hal_subghz_get_rssi();
            local[i] = r;
            if(r > best) {
                best = r;
                best_i = (uint8_t)i;
            }
        }
        furi_hal_subghz_idle();

        // publiser til modellen (traadssikkert via view-modellen)
        with_view_model(
            app->scan,
            ScanModel * m,
            {
                for(size_t i = 0; i < FREQ_COUNT; i++) m->rssi[i] = local[i];
                m->peak_idx = best_i;
                m->sweeps++;
                m->have_data = true;
            },
            true);

        furi_delay_ms(60);
    }

    furi_hal_subghz_idle();
    furi_hal_subghz_sleep();
    return 0;
}

static void worker_start(App* app) {
    if(app->worker_running) return;
    app->worker_running = true;
    app->worker = furi_thread_alloc_ex("RFScoutWorker", 2048, scout_worker, app);
    furi_thread_start(app->worker);
}

static void worker_stop(App* app) {
    if(!app->worker_running) return;
    app->worker_running = false;
    furi_thread_join(app->worker);
    furi_thread_free(app->worker);
    app->worker = NULL;
}

/* ---------------- SD-logg ---------------- */

static void log_peak(App* app, const ScanModel* m) {
    if(!m->have_data) return;
    storage_common_mkdir(app->storage, EXT_PATH("apps_data"));
    storage_common_mkdir(app->storage, APP_DATA_DIR);

    File* f = storage_file_alloc(app->storage);
    bool ok = false;
    if(storage_file_open(f, LOG_PATH, FSAM_WRITE, FSOM_OPEN_APPEND)) {
        DateTime dt;
        furi_hal_rtc_get_datetime(&dt);
        uint32_t fhz = kFreqs[m->peak_idx];
        int mhz = (int)(fhz / 1000000);
        int khz = (int)((fhz % 1000000) / 1000);
        int rssi = (int)m->rssi[m->peak_idx];
        FuriString* line = furi_string_alloc_printf(
            "%04u-%02u-%02u %02u:%02u:%02u  peak %d.%03d MHz  rssi %d dBm  sweep %lu\n",
            dt.year,
            dt.month,
            dt.day,
            dt.hour,
            dt.minute,
            dt.second,
            mhz,
            khz,
            rssi,
            (unsigned long)m->sweeps);
        storage_file_write(f, furi_string_get_cstr(line), furi_string_size(line));
        furi_string_free(line);
        ok = true;
    }
    storage_file_close(f);
    storage_file_free(f);

    notification_message(app->notif, ok ? &sequence_success : &sequence_error);
}

/* ---------------- Skanner-view: draw / input / enter / exit ---------------- */

static uint8_t bar_height(float rssi, uint8_t maxh) {
    if(rssi <= RSSI_FLOOR) return 0;
    if(rssi >= RSSI_CEIL) return maxh;
    float frac = (rssi - RSSI_FLOOR) / (RSSI_CEIL - RSSI_FLOOR);
    return (uint8_t)(frac * maxh);
}

static void scan_draw(Canvas* canvas, void* model) {
    ScanModel* m = model;
    canvas_clear(canvas);

    // tittel
    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str(canvas, 2, 8, "RF SCOUT");
    canvas_draw_str(canvas, 92, 8, "RX only");
    canvas_draw_line(canvas, 0, 10, 127, 10);

    if(!m->have_data) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, 20, 36, "Skanner...");
        return;
    }

    // stolper
    const uint8_t base_y = 52;
    const uint8_t maxh = 36;
    const uint8_t bw = 128 / FREQ_COUNT; // ~9 px
    for(size_t i = 0; i < FREQ_COUNT; i++) {
        uint8_t x = (uint8_t)(i * bw) + 1;
        uint8_t h = bar_height(m->rssi[i], maxh);
        if(i == m->peak_idx) {
            canvas_draw_box(canvas, x, base_y - h, bw - 2, h); // topp = fylt
        } else {
            canvas_draw_frame(canvas, x, base_y - h, bw - 2, (h < 1 ? 1 : h));
        }
    }
    canvas_draw_line(canvas, 0, base_y + 1, 127, base_y + 1);

    // topp-tekst nederst
    canvas_set_font(canvas, FontSecondary);
    uint32_t fhz = kFreqs[m->peak_idx];
    int mhz = (int)(fhz / 1000000);
    int khz = (int)((fhz % 1000000) / 1000);
    int rssi = (int)m->rssi[m->peak_idx];
    FuriString* s = furi_string_alloc_printf(
        "%d.%03d MHz  %d dBm", mhz, khz, rssi);
    canvas_draw_str(canvas, 2, 63, furi_string_get_cstr(s));
    furi_string_free(s);
    elements_button_center(canvas, "LOG");
}

static bool scan_input(InputEvent* event, void* ctx) {
    App* app = ctx;
    if(event->type == InputTypeShort && event->key == InputKeyOk) {
        // kopier topp ut av modellen og logg
        ScanModel snap;
        with_view_model(
            app->scan, ScanModel * m, { snap = *m; }, false);
        log_peak(app, &snap);
        return true; // konsumert
    }
    return false; // Back haandteres av previous-callback
}

static void scan_enter(void* ctx) {
    App* app = ctx;
    with_view_model(
        app->scan,
        ScanModel * m,
        {
            m->have_data = false;
            m->sweeps = 0;
            m->peak_idx = 0;
        },
        true);
    worker_start(app);
}

static void scan_exit(void* ctx) {
    App* app = ctx;
    worker_stop(app);
}

static uint32_t to_menu(void* ctx) {
    UNUSED(ctx);
    return ViewMenu;
}

static uint32_t exit_app(void* ctx) {
    UNUSED(ctx);
    return VIEW_NONE;
}

/* ---------------- Meny ---------------- */

static void menu_cb(void* ctx, uint32_t index) {
    App* app = ctx;
    if(index == SubmenuScan) {
        view_dispatcher_switch_to_view(app->vd, ViewScan);
    } else if(index == SubmenuAbout) {
        view_dispatcher_switch_to_view(app->vd, ViewAbout);
    }
}

/* ---------------- App-livssyklus ---------------- */

static App* app_alloc(void) {
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));

    app->gui = furi_record_open(RECORD_GUI);
    app->notif = furi_record_open(RECORD_NOTIFICATION);
    app->storage = furi_record_open(RECORD_STORAGE);

    app->vd = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->vd, app);

    // Meny
    app->menu = submenu_alloc();
    submenu_add_item(app->menu, "Skann RF (passiv)", SubmenuScan, menu_cb, app);
    submenu_add_item(app->menu, "Om", SubmenuAbout, menu_cb, app);
    view_set_previous_callback(submenu_get_view(app->menu), exit_app);
    view_dispatcher_add_view(app->vd, ViewMenu, submenu_get_view(app->menu));

    // Skanner-view
    app->scan = view_alloc();
    view_set_context(app->scan, app);
    view_allocate_model(app->scan, ViewModelTypeLocking, sizeof(ScanModel));
    view_set_draw_callback(app->scan, scan_draw);
    view_set_input_callback(app->scan, scan_input);
    view_set_enter_callback(app->scan, scan_enter);
    view_set_exit_callback(app->scan, scan_exit);
    view_set_previous_callback(app->scan, to_menu);
    view_dispatcher_add_view(app->vd, ViewScan, app->scan);

    // Om
    app->about = widget_alloc();
    widget_add_text_scroll_element(
        app->about,
        0,
        0,
        128,
        64,
        "\e#YEETUZ-X RF Scout\e#\n"
        "Passiv Sub-GHz RSSI-skanner.\n"
        "Intern CC1101, KUN mottak.\n\n"
        "Sweeper vanlige frekvenser,\n"
        "viser live signal, markerer\n"
        "sterkeste. OK = logg topp til\n"
        "/ext/apps_data/yeetuz_rfscout/\n"
        "scan.log med tidsstempel.\n\n"
        "Kun for autorisert testing.");
    view_set_previous_callback(widget_get_view(app->about), to_menu);
    view_dispatcher_add_view(app->vd, ViewAbout, widget_get_view(app->about));

    view_dispatcher_attach_to_gui(app->vd, app->gui, ViewDispatcherTypeFullscreen);
    return app;
}

static void app_free(App* app) {
    worker_stop(app);

    view_dispatcher_remove_view(app->vd, ViewMenu);
    view_dispatcher_remove_view(app->vd, ViewScan);
    view_dispatcher_remove_view(app->vd, ViewAbout);

    submenu_free(app->menu);
    view_free(app->scan);
    widget_free(app->about);
    view_dispatcher_free(app->vd);

    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t yeetuz_rfscout_app(void* p) {
    UNUSED(p);
    App* app = app_alloc();
    view_dispatcher_switch_to_view(app->vd, ViewMenu);
    view_dispatcher_run(app->vd);
    app_free(app);
    return 0;
}
