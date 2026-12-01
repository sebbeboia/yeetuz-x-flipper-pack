/*
 * YEETUZ-X Logbook
 * An append-only engagement logbook. Type timestamped field notes on the device
 * and they are written to SD, so the record of what you did and when lives on the
 * Flipper instead of on a napkin. Notes are never edited or deleted from within
 * the app (that's the point: a trustworthy audit trail).
 *
 * Storage: /ext/apps_data/yeetuz_logbook/logbook.txt  (one line per note)
 *
 * Built against Momentum / official SDK API 87.1 (ufbt release 1.4.3).
 */

#include <furi.h>
#include <furi_hal.h>

#include <gui/gui.h>
#include <gui/view_dispatcher.h>
#include <gui/modules/submenu.h>
#include <gui/modules/text_input.h>
#include <gui/modules/text_box.h>
#include <input/input.h>
#include <notification/notification.h>
#include <notification/notification_messages.h>
#include <storage/storage.h>

#define APPID "yeetuz_logbook"
#define DATA_DIR "/ext/apps_data/" APPID
#define LOG_PATH DATA_DIR "/logbook.txt"
#define TAIL_CAP 8192u // show at most the last ~8 KB when viewing

typedef enum {
    ViewMenu,
    ViewText,
    ViewLog,
} AppViewId;

typedef enum {
    MenuNewNote,
    MenuViewLog,
    MenuMarkSession,
} MenuIndex;

typedef struct {
    Gui* gui;
    ViewDispatcher* vd;
    NotificationApp* notif;
    Storage* storage;

    Submenu* menu;
    TextInput* text_input;
    TextBox* text_box;

    FuriString* log_text; // backing store for the TextBox (must outlive it)
    char note_buf[192];
} App;

static void text_input_done_cb(void* context); // fwd decl

// Append one timestamped line to the logbook file.
static void append_line(App* app, const char* text) {
    storage_common_mkdir(app->storage, DATA_DIR);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, LOG_PATH, FSAM_WRITE, FSOM_OPEN_APPEND)) {
        DateTime dt;
        furi_hal_rtc_get_datetime(&dt);
        FuriString* line = furi_string_alloc_printf(
            "%04u-%02u-%02u %02u:%02u:%02u  %s\n",
            dt.year, dt.month, dt.day, dt.hour, dt.minute, dt.second, text);
        storage_file_write(f, furi_string_get_cstr(line), furi_string_size(line));
        furi_string_free(line);
    }
    storage_file_close(f);
    storage_file_free(f);
}

// Load (the tail of) the logbook into app->log_text for display.
static void load_log(App* app) {
    furi_string_reset(app->log_text);
    File* f = storage_file_alloc(app->storage);
    if(storage_file_open(f, LOG_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        uint64_t size = storage_file_size(f);
        bool skip_partial = false;
        if(size > TAIL_CAP) {
            storage_file_seek(f, (uint32_t)(size - TAIL_CAP), true);
            skip_partial = true; // first line is likely cut mid-way; drop it
        }
        uint8_t buf[256];
        size_t n;
        bool first_chunk = true;
        while((n = storage_file_read(f, buf, sizeof(buf))) > 0) {
            size_t off = 0;
            if(first_chunk && skip_partial) {
                for(size_t i = 0; i < n; i++) {
                    if(buf[i] == '\n') {
                        off = i + 1;
                        break;
                    }
                }
            }
            first_chunk = false;
            if(off < n) {
                furi_string_cat_printf(app->log_text, "%.*s", (int)(n - off), (char*)(buf + off));
            }
        }
    }
    storage_file_close(f);
    storage_file_free(f);

    if(furi_string_empty(app->log_text)) {
        furi_string_set(app->log_text, "(no entries yet)\n\nMenu > New note to start.");
    }
}

static void text_input_done_cb(void* context) {
    App* app = context;
    if(strlen(app->note_buf) > 0) {
        append_line(app, app->note_buf);
        notification_message(app->notif, &sequence_success);
    }
    submenu_set_selected_item(app->menu, MenuNewNote);
    view_dispatcher_switch_to_view(app->vd, ViewMenu);
}

static uint32_t to_menu_cb(void* context) {
    UNUSED(context);
    return ViewMenu;
}

static bool nav_exit_cb(void* context) {
    UNUSED(context);
    return false; // not consumed -> dispatcher stops -> exit
}

static void menu_cb(void* context, uint32_t index) {
    App* app = context;
    switch(index) {
    case MenuNewNote:
        text_input_reset(app->text_input);
        memset(app->note_buf, 0, sizeof(app->note_buf));
        text_input_set_header_text(app->text_input, "New note (OK=save):");
        text_input_set_result_callback(
            app->text_input, text_input_done_cb, app, app->note_buf, sizeof(app->note_buf), true);
        view_dispatcher_switch_to_view(app->vd, ViewText);
        break;

    case MenuViewLog:
        load_log(app);
        text_box_reset(app->text_box);
        text_box_set_font(app->text_box, TextBoxFontText);
        text_box_set_text(app->text_box, furi_string_get_cstr(app->log_text));
        text_box_set_focus(app->text_box, TextBoxFocusEnd); // jump to newest
        view_dispatcher_switch_to_view(app->vd, ViewLog);
        break;

    case MenuMarkSession:
        append_line(app, "===== SESSION MARK =====");
        notification_message(app->notif, &sequence_success);
        break;

    default:
        break;
    }
}

int32_t yeetuz_logbook_app(void* p) {
    UNUSED(p);
    App* app = malloc(sizeof(App));
    memset(app, 0, sizeof(App));
    app->log_text = furi_string_alloc();

    app->gui = furi_record_open(RECORD_GUI);
    app->notif = furi_record_open(RECORD_NOTIFICATION);
    app->storage = furi_record_open(RECORD_STORAGE);

    app->vd = view_dispatcher_alloc();
    view_dispatcher_attach_to_gui(app->vd, app->gui, ViewDispatcherTypeFullscreen);
    view_dispatcher_set_event_callback_context(app->vd, app);
    view_dispatcher_set_navigation_event_callback(app->vd, nav_exit_cb);

    // menu
    app->menu = submenu_alloc();
    submenu_add_item(app->menu, "New note", MenuNewNote, menu_cb, app);
    submenu_add_item(app->menu, "View log", MenuViewLog, menu_cb, app);
    submenu_add_item(app->menu, "Mark session", MenuMarkSession, menu_cb, app);
    view_dispatcher_add_view(app->vd, ViewMenu, submenu_get_view(app->menu));

    // text input (returns to menu on Back)
    app->text_input = text_input_alloc();
    view_set_previous_callback(text_input_get_view(app->text_input), to_menu_cb);
    view_dispatcher_add_view(app->vd, ViewText, text_input_get_view(app->text_input));

    // log viewer (returns to menu on Back)
    app->text_box = text_box_alloc();
    view_set_previous_callback(text_box_get_view(app->text_box), to_menu_cb);
    view_dispatcher_add_view(app->vd, ViewLog, text_box_get_view(app->text_box));

    view_dispatcher_switch_to_view(app->vd, ViewMenu);
    view_dispatcher_run(app->vd);

    // teardown
    view_dispatcher_remove_view(app->vd, ViewMenu);
    view_dispatcher_remove_view(app->vd, ViewText);
    view_dispatcher_remove_view(app->vd, ViewLog);
    submenu_free(app->menu);
    text_input_free(app->text_input);
    text_box_free(app->text_box);
    view_dispatcher_free(app->vd);

    furi_record_close(RECORD_STORAGE);
    furi_record_close(RECORD_NOTIFICATION);
    furi_record_close(RECORD_GUI);
    furi_string_free(app->log_text);
    free(app);
    return 0;
}
