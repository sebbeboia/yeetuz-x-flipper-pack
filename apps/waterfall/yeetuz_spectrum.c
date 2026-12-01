/*
 * YEETUZ-X Spectrum — passiv Sub-GHz spektrum-waterfall (intern CC1101).
 * Velg et band; appen sveiper kontinuerlig over det, maaler RSSI i N bins og
 * tegner en rullende "heat-strip" (X = frekvens, Y = tid nedover, styrke = tetthet).
 * OK logger gjeldende topp til SD. KUN mottak, ingen TX.
 *
 * Mønster likt RF Scout: ViewDispatcher + 3 views, worker-traad for sweepen,
 * laast view-modell, SD-logg. CC1101-band: 300-348 / 387-464 / 779-928 MHz.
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

#define TAG "Spectrum"
#define APP_DATA_DIR EXT_PATH("apps_data/yeetuz_spectrum")
#define LOG_PATH APP_DATA_DIR "/spectrum.log"

#define BINS 64 // frekvensbins over bandet (2 px hver -> 128 px)
#define HIST 46 // rader historikk i waterfall
#define WF_TOP 13 // forste waterfall-rad (y)

typedef struct {
    const char* name;
    uint32_t f0;
    uint32_t f1;
} Band;

// Alle innenfor CC1101-bandene (300-348 / 387-464 / 779-928 MHz)
static const Band kBands[] = {
    {"433 ISM", 433050000, 434790000},
    {"315", 314000000, 316000000},
    {"868 ISM", 867000000, 869000000},
    {"915 ISM", 902000000, 928000000},
    {"300-348", 300000000, 348000000},
    {"387-464", 387000000, 464000000},
};
#define BAND_COUNT (sizeof(kBands) / sizeof(kBands[0]))

typedef enum {
    ViewMenu,
    ViewWaterfall,
    ViewAbout,
} SpView;

typedef struct {
    uint8_t cells[HIST][BINS]; // intensitet 0..3, rad 0 = nyeste
    uint32_t f0;
    uint32_t step;
    const char* band_name;
    int peak_rssi;
    uint8_t peak_bin;
    uint32_t rows;
    bool have;
} WfModel;

typedef struct {
    Gui* gui;
    ViewDispatcher* vd;
    Submenu* menu;
    View* wf;
    Widget* about;
    NotificationApp* notif;
    Storage* storage;

    FuriThread* worker;
    volatile bool worker_running;
    uint8_t band_idx;
} App;

/* ---------- intensitet fra RSSI (coarse, 4 nivaa) ---------- */
static uint8_t rssi_level(float r) {
    if(r < -85.0f) return 0;
    if(r < -70.0f) return 1;
    if(r < -55.0f) return 2;
    return 3;
}

/* ---------- worker: sveip bandet, lag en rad, scroll ---------- */
static int32_t sweep_worker(void* ctx) {
    App* app = ctx;
    const Band* band = &kBands[app->band_idx];
    uint32_t step = (band->f1 - band->f0) / BINS;

    furi_hal_subghz_reset();
    furi_hal_subghz_load_custom_preset(subghz_device_cc1101_preset_ook_650khz_async_regs);

    // init modell med valgt band
    with_view_model(
        app->wf,
        WfModel * m,
        {
            memset(m->cells, 0, sizeof(m->cells));
            m->f0 = band->f0;
            m->step = step;
            m->band_name = band->name;
            m->rows = 0;
            m->have = false;
            m->peak_bin = 0;
            m->peak_rssi = -127;
        },
        true);

    uint8_t row[BINS];
    while(app->worker_running) {
        int best = -200;
        uint8_t best_b = 0;
        for(uint8_t b = 0; b < BINS && app->worker_running; b++) {
            uint32_t f = band->f0 + (uint32_t)b * step;
            if(!furi_hal_subghz_is_frequency_valid(f)) {
                row[b] = 0;
                continue;
            }
            furi_hal_subghz_idle();
            furi_hal_subghz_set_frequency_and_path(f);
            furi_hal_subghz_flush_rx();
            furi_hal_subghz_rx();
            furi_delay_ms(2);
            float r = furi_hal_subghz_get_rssi();
            row[b] = rssi_level(r);
            if((int)r > best) {
                best = (int)r;
                best_b = b;
            }
        }
        furi_hal_subghz_idle();

        // scroll inn ny rad paa toppen
        with_view_model(
            app->wf,
            WfModel * m,
            {
                memmove(&m->cells[1], &m->cells[0], (HIST - 1) * BINS);
                memcpy(&m->cells[0], row, BINS);
                m->peak_bin = best_b;
                m->peak_rssi = best;
                m->rows++;
                m->have = true;
            },
            true);

        furi_delay_ms(20);
    }

    furi_hal_subghz_idle();
    furi_hal_subghz_sleep();
    return 0;
}

static void worker_start(App* app) {
    if(app->worker_running) return;
    app->worker_running = true;
    app->worker = furi_thread_alloc_ex("SpectrumWorker", 2048, sweep_worker, app);
    furi_thread_start(app->worker);
}
static void worker_stop(App* app) {
    if(!app->worker_running) return;
    app->worker_running = false;
    furi_thread_join(app->worker);
    furi_thread_free(app->worker);
    app->worker = NULL;
}

/* ---------- SD-logg ---------- */
static void log_peak(App* app) {
    WfModel snap;
    with_view_model(app->wf, WfModel * m, { snap = *m; }, false);
    if(!snap.have) return;

    storage_common_mkdir(app->storage, EXT_PATH("apps_data"));
    storage_common_mkdir(app->storage, APP_DATA_DIR);
    File* f = storage_file_alloc(app->storage);
    bool ok = false;
    if(storage_file_open(f, LOG_PATH, FSAM_WRITE, FSOM_OPEN_APPEND)) {
        DateTime dt;
        furi_hal_rtc_get_datetime(&dt);
        uint32_t fhz = snap.f0 + (uint32_t)snap.peak_bin * snap.step;
        int mhz = (int)(fhz / 1000000);
        int khz = (int)((fhz % 1000000) / 1000);
        FuriString* line = furi_string_alloc_printf(
            "%04u-%02u-%02u %02u:%02u:%02u  band %s  peak %d.%03d MHz  rssi %d dBm\n",
            dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second,
            snap.band_name, mhz, khz, snap.peak_rssi);
        storage_file_write(f, furi_string_get_cstr(line), furi_string_size(line));
        furi_string_free(line);
        ok = true;
    }
    storage_file_close(f);
    storage_file_free(f);
    notification_message(app->notif, ok ? &sequence_success : &sequence_error);
}

/* ---------- waterfall draw / input / enter / exit ---------- */
static void wf_draw(Canvas* canvas, void* model) {
    WfModel* m = model;
    canvas_clear(canvas);

    canvas_set_font(canvas, FontSecondary);
    canvas_draw_str(canvas, 2, 8, "SPECTRUM");
    if(m->band_name) canvas_draw_str(canvas, 52, 8, m->band_name);
    canvas_draw_str(canvas, 112, 8, "RX");
    canvas_draw_line(canvas, 0, 10, 127, 10);

    if(!m->have) {
        canvas_set_font(canvas, FontPrimary);
        canvas_draw_str(canvas, 16, 36, "Sveiper band...");
        return;
    }

    // waterfall: rad r (0 = nyeste) ved y = WF_TOP + r
    for(uint8_t r = 0; r < HIST; r++) {
        uint8_t y = WF_TOP + r;
        for(uint8_t b = 0; b < BINS; b++) {
            uint8_t x = b * 2;
            switch(m->cells[r][b]) {
            case 3:
                canvas_draw_box(canvas, x, y, 2, 1);
                break;
            case 2:
                canvas_draw_dot(canvas, x, y);
                break;
            case 1:
                if(((x + r) & 1) == 0) canvas_draw_dot(canvas, x, y); // sparse dither
                break;
            default:
                break;
            }
        }
    }

    // topplinje nederst
    uint32_t fhz = m->f0 + (uint32_t)m->peak_bin * m->step;
    int mhz = (int)(fhz / 1000000);
    int khz = (int)((fhz % 1000000) / 1000);
    canvas_set_font(canvas, FontSecondary);
    FuriString* s = furi_string_alloc_printf("^%d.%03d %ddBm", mhz, khz, m->peak_rssi);
    canvas_draw_str(canvas, 2, 63, furi_string_get_cstr(s));
    furi_string_free(s);
    canvas_draw_str(canvas, 92, 63, "OK:log");
}

static bool wf_input(InputEvent* event, void* ctx) {
    App* app = ctx;
    if(event->type == InputTypeShort && event->key == InputKeyOk) {
        log_peak(app);
        return true;
    }
    return false;
}

static void wf_enter(void* ctx) {
    worker_start((App*)ctx);
}
static void wf_exit(void* ctx) {
    worker_stop((App*)ctx);
}
static uint32_t to_menu(void* ctx) {
    UNUSED(ctx);
    return ViewMenu;
}
static uint32_t exit_app(void* ctx) {
    UNUSED(ctx);
    return VIEW_NONE;
}

/* ---------- meny: velg band ---------- */
static void menu_cb(void* ctx, uint32_t index) {
    App* app = ctx;
    if(index < BAND_COUNT) {
        app->band_idx = (uint8_t)index;
        view_dispatcher_switch_to_view(app->vd, ViewWaterfall);
    } else {
        view_dispatcher_switch_to_view(app->vd, ViewAbout);
    }
}

/* ---------- app ---------- */
static App* app_alloc(void) {
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));
    app->gui = furi_record_open(RECORD_GUI);
    app->notif = furi_record_open(RECORD_NOTIFICATION);
    app->storage = furi_record_open(RECORD_STORAGE);

    app->vd = view_dispatcher_alloc();
    view_dispatcher_set_event_callback_context(app->vd, app);

    app->menu = submenu_alloc();
    submenu_set_header(app->menu, "Velg band (passiv)");
    for(uint32_t i = 0; i < BAND_COUNT; i++)
        submenu_add_item(app->menu, kBands[i].name, i, menu_cb, app);
    submenu_add_item(app->menu, "Om", BAND_COUNT, menu_cb, app);
    view_set_previous_callback(submenu_get_view(app->menu), exit_app);
    view_dispatcher_add_view(app->vd, ViewMenu, submenu_get_view(app->menu));

    app->wf = view_alloc();
    view_set_context(app->wf, app);
    view_allocate_model(app->wf, ViewModelTypeLocking, sizeof(WfModel));
    view_set_draw_callback(app->wf, wf_draw);
    view_set_input_callback(app->wf, wf_input);
    view_set_enter_callback(app->wf, wf_enter);
    view_set_exit_callback(app->wf, wf_exit);
    view_set_previous_callback(app->wf, to_menu);
    view_dispatcher_add_view(app->vd, ViewWaterfall, app->wf);

    app->about = widget_alloc();
    widget_add_text_scroll_element(
        app->about, 0, 0, 128, 64,
        "\e#YEETUZ-X Spectrum\e#\n"
        "Passiv Sub-GHz waterfall.\n"
        "Intern CC1101, KUN mottak.\n\n"
        "Velg et band -> appen sveiper\n"
        "det i 64 bins og tegner en\n"
        "rullende aktivitetsstripe.\n"
        "Lyse piksler = sterkt signal.\n"
        "OK = logg topp til\n"
        "/ext/apps_data/yeetuz_spectrum/\n\n"
        "CC1101-band: 300-348,\n"
        "387-464, 779-928 MHz.\n"
        "Kun for autorisert testing.");
    view_set_previous_callback(widget_get_view(app->about), to_menu);
    view_dispatcher_add_view(app->vd, ViewAbout, widget_get_view(app->about));

    view_dispatcher_attach_to_gui(app->vd, app->gui, ViewDispatcherTypeFullscreen);
    return app;
}

static void app_free(App* app) {
    worker_stop(app);
    view_dispatcher_remove_view(app->vd, ViewMenu);
    view_dispatcher_remove_view(app->vd, ViewWaterfall);
    view_dispatcher_remove_view(app->vd, ViewAbout);
    submenu_free(app->menu);
    view_free(app->wf);
    widget_free(app->about);
    view_dispatcher_free(app->vd);
    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_GUI);
    free(app);
}

int32_t yeetuz_spectrum_app(void* p) {
    UNUSED(p);
    App* app = app_alloc();
    view_dispatcher_switch_to_view(app->vd, ViewMenu);
    view_dispatcher_run(app->vd);
    app_free(app);
    return 0;
}
