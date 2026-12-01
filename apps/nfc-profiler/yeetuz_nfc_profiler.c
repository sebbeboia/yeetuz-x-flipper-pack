/*
 * YEETUZ-X NFC Profiler
 * Passive 13.56 MHz card profiler for authorized access-control recon.
 *
 * Passive by design: it only READS. It runs the firmware NfcScanner to auto-detect
 * every protocol the card speaks, then (for ISO14443-3A cards) reads the UID, ATQA,
 * SAK and ISO14443-4 support, classifies the card family and memory layout, and
 * writes a timestamped report + an action-log line under /ext/apps_data/. No writing,
 * no emulation, no cloning.
 *
 * Scope: only for cards you own or are contracted to assess.
 *
 * Built against Momentum / official SDK API 87.1.
 */

#include <furi.h>
#include <furi_hal.h>
#include <gui/gui.h>
#include <input/input.h>
#include <notification/notification.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#include <nfc/nfc.h>
#include <nfc/nfc_scanner.h>
#include <nfc/protocols/nfc_protocol.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a.h>
#include <nfc/protocols/iso14443_3a/iso14443_3a_poller_sync.h>
#include <nfc/protocols/mf_classic/mf_classic.h>
#include <nfc/protocols/mf_classic/mf_classic_poller_sync.h>

#define APPID "yeetuz_nfc_profiler"
#define DATA_DIR "/ext/apps_data/" APPID
#define MAX_UID 10

typedef enum {
    StateIdle,
    StateWaitCard,
    StateReading,
    StateDone,
    StateError,
} AppStatePhase;

typedef struct {
    // GUI / system
    FuriMessageQueue* input_queue;
    FuriMutex* mutex;
    NotificationApp* notifications;
    Storage* storage;

    // worker
    FuriThread* worker;
    volatile bool worker_running;
    bool worker_active;

    // detection handshake (worker <- scanner callback)
    volatile bool scan_detected;
    NfcProtocol detected[NfcProtocolNum];
    size_t detected_num;

    // profiled result (guarded by mutex)
    AppStatePhase phase;
    char error_msg[48];

    char family[32]; // human card-family guess
    uint8_t uid[MAX_UID];
    uint8_t uid_len;
    uint8_t atqa[2];
    uint8_t sak;
    bool have_3a; // UID/ATQA/SAK valid
    bool iso4; // card supports ISO14443-4

    bool is_classic;
    char classic_type[8]; // "MINI"/"1K"/"4K"
    uint8_t classic_sectors;

    int scroll; // report scroll (lines)
} App;

/* ---- helpers -------------------------------------------------------------- */

static const char* protocol_name(NfcProtocol p) {
    switch(p) {
    case NfcProtocolIso14443_3a:
        return "ISO14443-3A";
    case NfcProtocolIso14443_3b:
        return "ISO14443-3B";
    case NfcProtocolIso14443_4a:
        return "ISO14443-4A";
    case NfcProtocolIso14443_4b:
        return "ISO14443-4B";
    case NfcProtocolIso15693_3:
        return "ISO15693-3";
    case NfcProtocolFelica:
        return "FeliCa";
    case NfcProtocolMfUltralight:
        return "MF Ultralight/NTAG";
    case NfcProtocolMfClassic:
        return "MIFARE Classic";
    case NfcProtocolMfPlus:
        return "MIFARE Plus";
    case NfcProtocolMfDesfire:
        return "MIFARE DESFire";
    case NfcProtocolSlix:
        return "NXP SLIX";
    case NfcProtocolSt25tb:
        return "ST25TB";
    default:
        return "?";
    }
}

static bool has_protocol(App* app, NfcProtocol p) {
    for(size_t i = 0; i < app->detected_num; i++) {
        if(app->detected[i] == p) return true;
    }
    return false;
}

// Pick the most specific (most useful) detected protocol for the family label.
static void classify_family(App* app) {
    const NfcProtocol order[] = {
        NfcProtocolMfClassic,
        NfcProtocolMfUltralight,
        NfcProtocolMfDesfire,
        NfcProtocolMfPlus,
        NfcProtocolFelica,
        NfcProtocolSlix,
        NfcProtocolSt25tb,
        NfcProtocolIso15693_3,
        NfcProtocolIso14443_4a,
        NfcProtocolIso14443_4b,
        NfcProtocolIso14443_3a,
        NfcProtocolIso14443_3b,
    };
    for(size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        if(has_protocol(app, order[i])) {
            strncpy(app->family, protocol_name(order[i]), sizeof(app->family) - 1);
            app->family[sizeof(app->family) - 1] = '\0';
            return;
        }
    }
    strncpy(app->family, "Unknown", sizeof(app->family) - 1);
}

// Secondary hint from SAK, useful when only generic 14443-3A is reported.
static const char* sak_hint(uint8_t sak) {
    switch(sak) {
    case 0x00:
        return "Ultralight/NTAG";
    case 0x08:
        return "Classic 1K (SAK)";
    case 0x09:
        return "Classic Mini (SAK)";
    case 0x18:
        return "Classic 4K (SAK)";
    case 0x20:
        return "ISO14443-4 smartcard";
    case 0x28:
        return "SmartMX / JCOP";
    default:
        return "";
    }
}

static void uid_to_hex(const uint8_t* uid, uint8_t len, char* out, size_t out_sz) {
    size_t pos = 0;
    for(uint8_t i = 0; i < len && pos + 2 < out_sz; i++) {
        snprintf(out + pos, out_sz - pos, "%02X", uid[i]);
        pos += 2;
    }
    out[pos] = '\0';
}

// Append a timestamped line to the action log (intent + target, never secrets).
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
            dt.year,
            dt.month,
            dt.day,
            dt.hour,
            dt.minute,
            dt.second,
            furi_string_get_cstr(body));
        storage_file_write(f, furi_string_get_cstr(line), furi_string_size(line));
        furi_string_free(line);
        furi_string_free(body);
    }
    storage_file_close(f);
    storage_file_free(f);
}

// Write the full human-readable profile as its own artifact file.
static void write_report(App* app) {
    storage_common_mkdir(app->storage, DATA_DIR);
    DateTime dt;
    furi_hal_rtc_get_datetime(&dt);
    FuriString* path = furi_string_alloc_printf(
        DATA_DIR "/profile_%04u%02u%02u_%02u%02u%02u.txt",
        dt.year,
        dt.month,
        dt.day,
        dt.hour,
        dt.minute,
        dt.second);

    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, furi_string_get_cstr(path), FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        FuriString* r = furi_string_alloc();
        furi_string_cat_printf(r, "YEETUZ-X NFC Profiler report\n");
        furi_string_cat_printf(
            r,
            "%04u-%02u-%02u %02u:%02u:%02u\n\n",
            dt.year,
            dt.month,
            dt.day,
            dt.hour,
            dt.minute,
            dt.second);

        furi_string_cat_printf(r, "Card family : %s\n", app->family);
        furi_string_cat_printf(r, "Protocols   : ");
        for(size_t i = 0; i < app->detected_num; i++) {
            furi_string_cat_printf(
                r, "%s%s", protocol_name(app->detected[i]), (i + 1 < app->detected_num) ? ", " : "");
        }
        furi_string_cat_printf(r, "\n");

        if(app->have_3a) {
            char hx[MAX_UID * 2 + 1];
            uid_to_hex(app->uid, app->uid_len, hx, sizeof(hx));
            furi_string_cat_printf(r, "UID         : %s (%u bytes)\n", hx, app->uid_len);
            furi_string_cat_printf(r, "ATQA        : %02X %02X\n", app->atqa[1], app->atqa[0]);
            furi_string_cat_printf(r, "SAK         : %02X", app->sak);
            const char* hint = sak_hint(app->sak);
            if(hint[0]) furi_string_cat_printf(r, "  (%s)", hint);
            furi_string_cat_printf(r, "\n");
            furi_string_cat_printf(r, "ISO14443-4  : %s\n", app->iso4 ? "yes" : "no");
        } else {
            furi_string_cat_printf(
                r, "UID         : not read (v1 reads full details for ISO14443-3A cards)\n");
        }

        if(app->is_classic) {
            furi_string_cat_printf(
                r,
                "Classic     : %s, %u sectors\n",
                app->classic_type,
                app->classic_sectors);
            furi_string_cat_printf(
                r,
                "Tip         : run NFC Audit to test default keys on this card.\n");
        }

        furi_string_cat_printf(r, "\nPassive read only. No write, no emulation.\n");

        storage_file_write(f, furi_string_get_cstr(r), furi_string_size(r));
        furi_string_free(r);
    }
    storage_file_close(f);
    storage_file_free(f);
    furi_string_free(path);
}

/* ---- scanner callback ----------------------------------------------------- */

static void scanner_callback(NfcScannerEvent event, void* context) {
    App* app = context;
    if(event.type == NfcScannerEventTypeDetected) {
        size_t n = event.data.protocol_num;
        if(n > NfcProtocolNum) n = NfcProtocolNum;
        furi_mutex_acquire(app->mutex, FuriWaitForever);
        app->detected_num = n;
        for(size_t i = 0; i < n; i++) {
            app->detected[i] = event.data.protocols[i];
        }
        furi_mutex_release(app->mutex);
        app->scan_detected = true;
    }
}

/* ---- worker: the actual profile ------------------------------------------ */

static int32_t profile_worker(void* ctx) {
    App* app = ctx;
    Nfc* nfc = nfc_alloc();
    NfcScanner* scanner = nfc_scanner_alloc(nfc);

    // 1) Auto-detect protocols (abortable).
    app->scan_detected = false;
    nfc_scanner_start(scanner, scanner_callback, app);
    while(app->worker_running && !app->scan_detected) {
        furi_delay_ms(50);
    }
    nfc_scanner_stop(scanner);
    nfc_scanner_free(scanner);

    if(!app->worker_running) { // cancelled before a card was found
        nfc_free(nfc);
        return 0;
    }

    furi_mutex_acquire(app->mutex, FuriWaitForever);
    app->phase = StateReading;
    classify_family(app);
    bool want_3a = has_protocol(app, NfcProtocolIso14443_3a);
    bool want_classic = has_protocol(app, NfcProtocolMfClassic);
    furi_mutex_release(app->mutex);

    // 2) Read ISO14443-3A details (UID / ATQA / SAK / ISO14443-4 support).
    if(want_3a) {
        Iso14443_3aData* data = iso14443_3a_alloc();
        if(iso14443_3a_poller_sync_read(nfc, data) == Iso14443_3aErrorNone) {
            size_t uid_len = 0;
            const uint8_t* uid = iso14443_3a_get_uid(data, &uid_len);
            if(uid_len > MAX_UID) uid_len = MAX_UID;
            uint8_t atqa[2];
            iso14443_3a_get_atqa(data, atqa);
            uint8_t sak = iso14443_3a_get_sak(data);
            bool iso4 = iso14443_3a_supports_iso14443_4(data);

            furi_mutex_acquire(app->mutex, FuriWaitForever);
            app->uid_len = (uint8_t)uid_len;
            memcpy(app->uid, uid, uid_len);
            app->atqa[0] = atqa[0];
            app->atqa[1] = atqa[1];
            app->sak = sak;
            app->iso4 = iso4;
            app->have_3a = true;
            furi_mutex_release(app->mutex);
        }
        iso14443_3a_free(data);
    }

    // 3) For MIFARE Classic, add type + sector count.
    if(want_classic && app->worker_running) {
        MfClassicType type = MfClassicTypeNum;
        if(mf_classic_poller_sync_detect_type(nfc, &type) == MfClassicErrorNone) {
            const char* ts = (type == MfClassicTypeMini) ? "MINI" :
                             (type == MfClassicType1k)   ? "1K" :
                             (type == MfClassicType4k)   ? "4K" :
                                                           "?";
            uint8_t sectors = mf_classic_get_total_sectors_num(type);
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            app->is_classic = true;
            strncpy(app->classic_type, ts, sizeof(app->classic_type) - 1);
            app->classic_sectors = sectors;
            furi_mutex_release(app->mutex);
        }
    }

    if(!app->worker_running) {
        nfc_free(nfc);
        return 0;
    }

    // 4) Persist evidence and finish.
    write_report(app);
    {
        char uidhex[MAX_UID * 2 + 1] = "n/a";
        if(app->have_3a) uid_to_hex(app->uid, app->uid_len, uidhex, sizeof(uidhex));
        log_action(
            app,
            "PROFILE family=%s uid=%s sak=%02X protos=%u",
            app->family,
            uidhex,
            app->sak,
            (unsigned)app->detected_num);
    }

    furi_mutex_acquire(app->mutex, FuriWaitForever);
    app->phase = StateDone;
    app->scroll = 0;
    furi_mutex_release(app->mutex);

    notification_message(app->notifications, &sequence_success);
    nfc_free(nfc);
    return 0;
}

static void start_worker(App* app) {
    app->worker_running = true;
    app->worker_active = true;
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    app->phase = StateWaitCard;
    app->error_msg[0] = '\0';
    app->detected_num = 0;
    app->have_3a = false;
    app->is_classic = false;
    app->uid_len = 0;
    app->sak = 0;
    app->iso4 = false;
    app->family[0] = '\0';
    furi_mutex_release(app->mutex);
    app->worker = furi_thread_alloc_ex("NfcProfilerWorker", 4096, profile_worker, app);
    furi_thread_start(app->worker);
}

static void stop_worker(App* app) {
    if(!app->worker_active) return;
    app->worker_running = false;
    furi_thread_join(app->worker);
    furi_thread_free(app->worker);
    app->worker = NULL;
    app->worker_active = false;
}

/* ---- GUI ------------------------------------------------------------------ */

// Build the scrollable report lines for the Done screen into a fixed array.
#define MAX_LINES 16
static int build_lines(App* app, char lines[][28]) {
    int n = 0;
    snprintf(lines[n++], 28, "Family: %.19s", app->family);
    // protocols, possibly wrapped across two lines
    {
        char pl[56] = "Proto: ";
        size_t pos = strlen(pl);
        for(size_t i = 0; i < app->detected_num && pos < sizeof(pl) - 1; i++) {
            int w = snprintf(
                pl + pos,
                sizeof(pl) - pos,
                "%s%s",
                protocol_name(app->detected[i]),
                (i + 1 < app->detected_num) ? "," : "");
            if(w > 0) pos += (size_t)w;
        }
        // split into <=27 char chunks
        size_t len = strlen(pl);
        for(size_t s = 0; s < len && n < MAX_LINES; s += 27) {
            snprintf(lines[n++], 28, "%.27s", pl + s);
        }
    }
    if(app->have_3a) {
        char hx[MAX_UID * 2 + 1];
        uid_to_hex(app->uid, app->uid_len, hx, sizeof(hx));
        snprintf(lines[n++], 28, "UID: %s", hx);
        snprintf(lines[n++], 28, "ATQA:%02X%02X SAK:%02X", app->atqa[1], app->atqa[0], app->sak);
        const char* hint = sak_hint(app->sak);
        if(hint[0] && n < MAX_LINES) snprintf(lines[n++], 28, "  (%s)", hint);
        if(n < MAX_LINES) snprintf(lines[n++], 28, "ISO14443-4: %s", app->iso4 ? "yes" : "no");
    } else {
        snprintf(lines[n++], 28, "UID: (non-3A, see report)");
    }
    if(app->is_classic && n < MAX_LINES) {
        snprintf(lines[n++], 28, "Classic %s, %u sect", app->classic_type, app->classic_sectors);
    }
    if(n < MAX_LINES) snprintf(lines[n++], 28, "Report saved to SD");
    return n;
}

static void draw_callback(Canvas* canvas, void* ctx) {
    App* app = ctx;
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    canvas_clear(canvas);

    canvas_set_font(canvas, FontPrimary);
    canvas_draw_str(canvas, 2, 10, "NFC Profiler");
    canvas_draw_line(canvas, 0, 13, 128, 13);
    canvas_set_font(canvas, FontSecondary);

    switch(app->phase) {
    case StateIdle:
        canvas_draw_str(canvas, 2, 26, "Passive card profiler.");
        canvas_draw_str(canvas, 2, 36, "Scope: your own cards.");
        canvas_draw_str(canvas, 2, 50, "OK = read card");
        canvas_draw_str(canvas, 2, 61, "Back = exit");
        break;

    case StateWaitCard:
        canvas_draw_str(canvas, 2, 30, "Place card on the back");
        canvas_draw_str(canvas, 2, 40, "of the Flipper...");
        canvas_draw_str(canvas, 2, 61, "Back = cancel");
        break;

    case StateReading:
        canvas_draw_str(canvas, 2, 34, "Reading card details...");
        break;

    case StateDone: {
        char lines[MAX_LINES][28];
        int total = build_lines(app, lines);
        const int rows = 5;
        int maxfirst = total - rows;
        if(maxfirst < 0) maxfirst = 0;
        int first = app->scroll;
        if(first < 0) first = 0;
        if(first > maxfirst) first = maxfirst;

        int y = 24;
        for(int i = 0; i < rows; i++) {
            int li = first + i;
            if(li >= total) break;
            canvas_draw_str(canvas, 2, y, lines[li]);
            y += 9;
        }
        if(total > rows) {
            uint8_t track_h = 46;
            uint8_t bar_h = (uint8_t)(track_h * rows / total);
            if(bar_h < 4) bar_h = 4;
            uint8_t bar_y = (uint8_t)(16 + (track_h - bar_h) * first / (maxfirst ? maxfirst : 1));
            canvas_draw_frame(canvas, 125, 16, 3, track_h);
            canvas_draw_box(canvas, 125, bar_y, 3, bar_h);
        }
        break;
    }

    case StateError:
        canvas_draw_str(canvas, 2, 30, "Error:");
        canvas_draw_str(canvas, 2, 42, app->error_msg);
        canvas_draw_str(canvas, 2, 61, "Back = retry");
        break;
    }

    furi_mutex_release(app->mutex);
}

static void input_callback(InputEvent* event, void* ctx) {
    App* app = ctx;
    furi_message_queue_put(app->input_queue, event, FuriWaitForever);
}

/* ---- entry point ---------------------------------------------------------- */

int32_t yeetuz_nfc_profiler_app(void* p) {
    UNUSED(p);
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));
    app->input_queue = furi_message_queue_alloc(8, sizeof(InputEvent));
    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->notifications = furi_record_open(RECORD_NOTIFICATION);
    app->storage = furi_record_open(RECORD_STORAGE);
    app->phase = StateIdle;

    ViewPort* vp = view_port_alloc();
    view_port_draw_callback_set(vp, draw_callback, app);
    view_port_input_callback_set(vp, input_callback, app);
    Gui* gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(gui, vp, GuiLayerFullscreen);

    InputEvent event;
    bool running = true;
    while(running) {
        // Reap a finished worker so its handle is freed exactly once.
        if(app->worker_active) {
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            AppStatePhase ph = app->phase;
            furi_mutex_release(app->mutex);
            if(ph == StateDone || ph == StateError) {
                stop_worker(app);
            }
        }

        if(furi_message_queue_get(app->input_queue, &event, 100) == FuriStatusOk) {
            if(event.type == InputTypeShort || event.type == InputTypeRepeat) {
                furi_mutex_acquire(app->mutex, FuriWaitForever);
                AppStatePhase ph = app->phase;
                furi_mutex_release(app->mutex);

                if(event.key == InputKeyBack && event.type == InputTypeShort) {
                    if(ph == StateIdle) {
                        running = false;
                    } else if(ph == StateWaitCard || ph == StateReading) {
                        stop_worker(app); // cancel in progress
                        furi_mutex_acquire(app->mutex, FuriWaitForever);
                        app->phase = StateIdle;
                        furi_mutex_release(app->mutex);
                    } else { // Done / Error
                        furi_mutex_acquire(app->mutex, FuriWaitForever);
                        app->phase = StateIdle;
                        furi_mutex_release(app->mutex);
                    }
                } else if(event.key == InputKeyOk && event.type == InputTypeShort) {
                    if(ph == StateIdle) start_worker(app);
                } else if(event.key == InputKeyDown) {
                    if(ph == StateDone) {
                        furi_mutex_acquire(app->mutex, FuriWaitForever);
                        app->scroll++;
                        furi_mutex_release(app->mutex);
                    }
                } else if(event.key == InputKeyUp) {
                    if(ph == StateDone) {
                        furi_mutex_acquire(app->mutex, FuriWaitForever);
                        if(app->scroll > 0) app->scroll--;
                        furi_mutex_release(app->mutex);
                    }
                }
            }
        }
        view_port_update(vp);
    }

    stop_worker(app);
    gui_remove_view_port(gui, vp);
    furi_record_close(RECORD_GUI);
    view_port_free(vp);
    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_NOTIFICATION);
    furi_message_queue_free(app->input_queue);
    furi_mutex_free(app->mutex);
    free(app);
    return 0;
}
