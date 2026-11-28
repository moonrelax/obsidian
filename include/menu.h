#ifndef N64EMU_MENU_H
#define N64EMU_MENU_H

#include "types.h"

#define MENU_MAX_ENTRIES   256
#define MENU_MAX_NAME_LEN  128
#define MENU_MAX_URL_LEN   512
#define MENU_MAX_PATH_LEN  512
#define MENU_ROMS_DIR      "roms"

typedef enum {
    MENU_STATE_MAIN,
    MENU_STATE_LIBRARY,
    MENU_STATE_CATALOG,
    MENU_STATE_DOWNLOADING,
    MENU_STATE_LAUNCH,
    MENU_STATE_QUIT
} menu_state_t;

typedef struct {
    char name[MENU_MAX_NAME_LEN];
    char url[MENU_MAX_URL_LEN];
    char thumb_url[MENU_MAX_URL_LEN];
    u32  product_id;
} catalog_entry_t;

typedef struct {
    char name[MENU_MAX_NAME_LEN];
    char path[MENU_MAX_PATH_LEN];
    u32  size_bytes;
} library_entry_t;

typedef struct {
    menu_state_t state;

    catalog_entry_t catalog[MENU_MAX_ENTRIES];
    int catalog_count;
    int catalog_scroll;
    int catalog_cursor;
    bool catalog_loaded;
    int catalog_page;

    library_entry_t library[MENU_MAX_ENTRIES];
    int library_count;
    int library_scroll;
    int library_cursor;

    char selected_rom[MENU_MAX_PATH_LEN];
    char status_msg[256];
    float download_progress;

    int main_cursor;

    u32 *framebuffer;
    int fb_width;
    int fb_height;
} menu_t;

bool menu_init(menu_t *menu);
void menu_shutdown(menu_t *menu);

/* Returns true when a ROM is selected and ready to launch */
bool menu_update(menu_t *menu);

/* Run the full menu loop (creates its own window). Returns true if ROM selected. */
bool menu_run(menu_t *menu);

/* Get the path of the selected ROM */
const char *menu_get_selected_rom(menu_t *menu);

/* Returns true if user wants to quit */
bool menu_should_quit(menu_t *menu);

#endif
