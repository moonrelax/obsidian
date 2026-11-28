#include "menu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#if !PLATFORM_PS4
#include <SDL2/SDL.h>
#include <curl/curl.h>
#endif

#define COOKIE_FILE "/tmp/n64emu_cookies.txt"

#include "font8x8.h"

#define FB_W 640
#define FB_H 480

#define COL_BG        0xFF1A1A2E
#define COL_HEADER    0xFF16213E
#define COL_ACCENT    0xFF0F3460
#define COL_HIGHLIGHT 0xFFE94560
#define COL_TEXT      0xFFEEEEEE
#define COL_TEXT_DIM  0xFF888888
#define COL_GREEN     0xFF00C853
#define COL_ORANGE    0xFFFF9800
#define COL_WHITE     0xFFFFFFFF

static void fb_clear(u32 *fb, u32 color) {
    for (int i = 0; i < FB_W * FB_H; i++) fb[i] = color;
}

static void fb_rect(u32 *fb, int x, int y, int w, int h, u32 color) {
    for (int dy = 0; dy < h; dy++) {
        int py = y + dy;
        if (py < 0 || py >= FB_H) continue;
        for (int dx = 0; dx < w; dx++) {
            int px = x + dx;
            if (px < 0 || px >= FB_W) continue;
            fb[py * FB_W + px] = color;
        }
    }
}

static void fb_char(u32 *fb, int x, int y, char c, u32 color, int scale) {
    if (c < 32 || c > 126) return;
    const u8 *glyph = font8x8_basic[c - 32];
    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            if (glyph[row] & (1 << col)) {
                for (int sy = 0; sy < scale; sy++) {
                    for (int sx = 0; sx < scale; sx++) {
                        int px = x + col * scale + sx;
                        int py = y + row * scale + sy;
                        if (px >= 0 && px < FB_W && py >= 0 && py < FB_H)
                            fb[py * FB_W + px] = color;
                    }
                }
            }
        }
    }
}

static void fb_text(u32 *fb, int x, int y, const char *text, u32 color, int scale) {
    while (*text) {
        fb_char(fb, x, y, *text, color, scale);
        x += 8 * scale;
        text++;
    }
}

static int text_width(const char *text, int scale) {
    return (int)strlen(text) * 8 * scale;
}

static void fb_text_centered(u32 *fb, int y, const char *text, u32 color, int scale) {
    int w = text_width(text, scale);
    fb_text(fb, (FB_W - w) / 2, y, text, color, scale);
}

/* ------------------------------------------------------------------ */
/* HTTP download helpers (libcurl)                                     */
/* ------------------------------------------------------------------ */

#if !PLATFORM_PS4

typedef struct {
    char *data;
    size_t size;
} curl_buf_t;

static size_t curl_write_mem(void *ptr, size_t size, size_t nmemb, void *userdata) {
    curl_buf_t *buf = (curl_buf_t *)userdata;
    size_t total = size * nmemb;
    char *tmp = realloc(buf->data, buf->size + total + 1);
    if (!tmp) return 0;
    buf->data = tmp;
    memcpy(buf->data + buf->size, ptr, total);
    buf->size += total;
    buf->data[buf->size] = '\0';
    return total;
}

static size_t curl_write_file(void *ptr, size_t size, size_t nmemb, void *userdata) {
    return fwrite(ptr, size, nmemb, (FILE *)userdata);
}

static char *http_get(const char *url) {
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;
    curl_buf_t buf = {NULL, 0};
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_mem);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT,
        "Mozilla/5.0 (X11; Linux x86_64; rv:131.0) Gecko/20100101 Firefox/131.0");
    curl_easy_setopt(curl, CURLOPT_COOKIEJAR, COOKIE_FILE);
    curl_easy_setopt(curl, CURLOPT_COOKIEFILE, COOKIE_FILE);
    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    if (res != CURLE_OK) { free(buf.data); return NULL; }
    return buf.data;
}

static bool http_download_file(const char *url, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    CURL *curl = curl_easy_init();
    if (!curl) { fclose(fp); return false; }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_file);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 300L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "N64Emu/1.0");
    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    fclose(fp);
    if (res != CURLE_OK) { unlink(path); return false; }
    return true;
}

/* POST-based download from francemu.com SOMDN plugin */
static bool somdn_download(const char *product_url, u32 product_id,
                           int file_num, const char *dest_path) {
    FILE *fp = fopen(dest_path, "wb");
    if (!fp) return false;

    CURL *curl = curl_easy_init();
    if (!curl) { fclose(fp); return false; }

    char timestamp[32];
    snprintf(timestamp, sizeof(timestamp), "%ld", (long)time(NULL));

    /* Base64 encode timestamp for somdn_download_key */
    char key_b64[64];
    {
        static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        size_t len = strlen(timestamp);
        int j = 0;
        for (size_t i = 0; i < len; i += 3) {
            u32 n = (u8)timestamp[i] << 16;
            if (i + 1 < len) n |= (u8)timestamp[i + 1] << 8;
            if (i + 2 < len) n |= (u8)timestamp[i + 2];
            key_b64[j++] = b64[(n >> 18) & 0x3F];
            key_b64[j++] = b64[(n >> 12) & 0x3F];
            key_b64[j++] = (i + 1 < len) ? b64[(n >> 6) & 0x3F] : '=';
            key_b64[j++] = (i + 2 < len) ? b64[n & 0x3F] : '=';
        }
        key_b64[j] = '\0';
    }

    char postfields[512];
    snprintf(postfields, sizeof(postfields),
             "action=somdn_download_multi_single&somdn_download_key=%s"
             "&somdn_product=%u&somdn_productfile=%d",
             key_b64, product_id, file_num);

    curl_easy_setopt(curl, CURLOPT_URL, product_url);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, postfields);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_file);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 600L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT,
        "Mozilla/5.0 (X11; Linux x86_64; rv:131.0) Gecko/20100101 Firefox/131.0");
    curl_easy_setopt(curl, CURLOPT_REFERER, product_url);
    curl_easy_setopt(curl, CURLOPT_COOKIEJAR, COOKIE_FILE);
    curl_easy_setopt(curl, CURLOPT_COOKIEFILE, COOKIE_FILE);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);
    fclose(fp);

    if (res != CURLE_OK || http_code != 200) {
        unlink(dest_path);
        return false;
    }

    /* Validate downloaded content is not an HTML error page */
    FILE *check = fopen(dest_path, "rb");
    if (check) {
        unsigned char magic[4] = {0};
        size_t n = fread(magic, 1, 4, check);
        fclose(check);
        if (n >= 1 && magic[0] == '<') {
            unlink(dest_path);
            return false;
        }
    }
    return true;
}

#endif /* !PLATFORM_PS4 */

/* ------------------------------------------------------------------ */
/* HTML parsing helpers (minimal, no external dep)                      */
/* ------------------------------------------------------------------ */

static char *find_str(const char *haystack, const char *needle) {
    return strstr(haystack, needle);
}

static void extract_attr(const char *tag, const char *attr, char *out, int max) {
    out[0] = '\0';
    char search[64];
    snprintf(search, sizeof(search), "%s=\"", attr);
    const char *p = strstr(tag, search);
    if (!p) {
        snprintf(search, sizeof(search), "%s='", attr);
        p = strstr(tag, search);
        if (!p) return;
    }
    p += strlen(search);
    char quote = *(p - 1);
    int i = 0;
    while (*p && *p != quote && i < max - 1) {
        out[i++] = *p++;
    }
    out[i] = '\0';
}

static void extract_text(const char *start, const char *end_tag, char *out, int max) {
    out[0] = '\0';
    const char *gt = strchr(start, '>');
    if (!gt) return;
    gt++;
    const char *end = strstr(gt, end_tag);
    if (!end) end = gt + strlen(gt);
    int i = 0;
    while (gt < end && i < max - 1) {
        if (*gt == '<') {
            while (gt < end && *gt != '>') gt++;
            if (gt < end) gt++;
            continue;
        }
        if (*gt == '&') {
            if (strncmp(gt, "&amp;", 5) == 0) { out[i++] = '&'; gt += 5; continue; }
            if (strncmp(gt, "&#8211;", 7) == 0) { out[i++] = '-'; gt += 7; continue; }
            if (strncmp(gt, "&lt;", 4) == 0) { out[i++] = '<'; gt += 4; continue; }
            if (strncmp(gt, "&gt;", 4) == 0) { out[i++] = '>'; gt += 4; continue; }
            if (strncmp(gt, "&#039;", 6) == 0) { out[i++] = '\''; gt += 6; continue; }
            if (strncmp(gt, "&quot;", 6) == 0) { out[i++] = '"'; gt += 6; continue; }
        }
        out[i++] = *gt++;
    }
    out[i] = '\0';
    /* trim whitespace */
    while (i > 0 && (out[i-1] == ' ' || out[i-1] == '\n' || out[i-1] == '\r' || out[i-1] == '\t'))
        out[--i] = '\0';
}

/* ------------------------------------------------------------------ */
/* Catalog: parse francemu.com listing page                            */
/* ------------------------------------------------------------------ */

static int parse_catalog_page(const char *html, catalog_entry_t *entries, int max_entries) {
    int count = 0;
    const char *pos = html;

    while (count < max_entries) {
        pos = find_str(pos, "woocommerce-loop-product__link");
        if (!pos) break;

        /* Find the <a> tag start */
        const char *a_start = pos;
        while (a_start > html && *a_start != '<') a_start--;

        char url[MENU_MAX_URL_LEN];
        extract_attr(a_start, "href", url, MENU_MAX_URL_LEN);

        /* Find thumbnail */
        const char *img = find_str(pos, "<img");
        char thumb[MENU_MAX_URL_LEN] = "";
        if (img) {
            extract_attr(img, "src", thumb, MENU_MAX_URL_LEN);
        }

        /* Find title */
        const char *title_tag = find_str(pos, "woocommerce-loop-product__title");
        char name[MENU_MAX_NAME_LEN] = "";
        if (title_tag) {
            extract_text(title_tag, "</h2>", name, MENU_MAX_NAME_LEN);
        }

        if (name[0] && url[0]) {
            strncpy(entries[count].name, name, MENU_MAX_NAME_LEN - 1);
            strncpy(entries[count].url, url, MENU_MAX_URL_LEN - 1);
            strncpy(entries[count].thumb_url, thumb, MENU_MAX_URL_LEN - 1);

            /* Extract product ID from URL slug if possible */
            entries[count].product_id = 0;
            count++;
        }

        pos = title_tag ? title_tag + 1 : pos + 1;
    }
    return count;
}

/* Get product ID and file count from individual product page */
static bool get_product_download_info(const char *product_url, u32 *product_id) {
#if !PLATFORM_PS4
    char *html = http_get(product_url);
    if (!html) return false;

    const char *pid = find_str(html, "somdn_product");
    if (pid) {
        pid = find_str(pid, "value=\"");
        if (pid) {
            pid += 7;
            *product_id = (u32)atoi(pid);
            free(html);
            return true;
        }
    }
    free(html);
#endif
    return false;
}

/* ------------------------------------------------------------------ */
/* Library: scan local ROM directory                                    */
/* ------------------------------------------------------------------ */

static void scan_library(menu_t *menu) {
    menu->library_count = 0;

    mkdir(MENU_ROMS_DIR, 0755);

    DIR *dir = opendir(MENU_ROMS_DIR);
    if (!dir) return;

    struct dirent *ent;
    while ((ent = readdir(dir)) && menu->library_count < MENU_MAX_ENTRIES) {
        const char *name = ent->d_name;
        size_t len = strlen(name);

        /* Accept .z64, .v64, .n64, .zip */
        bool valid = false;
        if (len > 4) {
            const char *ext = name + len - 4;
            valid = (strcasecmp(ext, ".z64") == 0 ||
                     strcasecmp(ext, ".v64") == 0 ||
                     strcasecmp(ext, ".n64") == 0 ||
                     strcasecmp(ext, ".zip") == 0);
        }
        if (!valid) continue;

        library_entry_t *e = &menu->library[menu->library_count];
        strncpy(e->name, name, MENU_MAX_NAME_LEN - 1);
        snprintf(e->path, MENU_MAX_PATH_LEN, "%s/%s", MENU_ROMS_DIR, name);

        struct stat st;
        if (stat(e->path, &st) == 0)
            e->size_bytes = (u32)st.st_size;
        else
            e->size_bytes = 0;

        menu->library_count++;
    }
    closedir(dir);
}

/* ------------------------------------------------------------------ */
/* Menu init / shutdown                                                */
/* ------------------------------------------------------------------ */

bool menu_init(menu_t *menu) {
    memset(menu, 0, sizeof(*menu));
    menu->state = MENU_STATE_MAIN;
    menu->fb_width = FB_W;
    menu->fb_height = FB_H;
    menu->framebuffer = (u32 *)calloc(FB_W * FB_H, sizeof(u32));
    if (!menu->framebuffer) return false;

#if !PLATFORM_PS4
    curl_global_init(CURL_GLOBAL_DEFAULT);
#endif

    scan_library(menu);
    snprintf(menu->status_msg, sizeof(menu->status_msg), "Ready");
    return true;
}

void menu_shutdown(menu_t *menu) {
#if !PLATFORM_PS4
    curl_global_cleanup();
#endif
    free(menu->framebuffer);
    menu->framebuffer = NULL;
}

/* ------------------------------------------------------------------ */
/* Catalog loading                                                     */
/* ------------------------------------------------------------------ */

static void load_catalog(menu_t *menu, int page) {
#if !PLATFORM_PS4
    snprintf(menu->status_msg, sizeof(menu->status_msg), "Loading catalog page %d...", page);

    char url[512];
    if (page <= 1)
        snprintf(url, sizeof(url), "https://www.francemu.com/roms-nintendo-64/");
    else
        snprintf(url, sizeof(url), "https://www.francemu.com/roms-nintendo-64/page/%d/", page);

    char *html = http_get(url);
    if (!html) {
        snprintf(menu->status_msg, sizeof(menu->status_msg), "Failed to load catalog");
        return;
    }

    menu->catalog_count = parse_catalog_page(html, menu->catalog, MENU_MAX_ENTRIES);
    menu->catalog_page = page;
    menu->catalog_loaded = true;
    menu->catalog_cursor = 0;
    menu->catalog_scroll = 0;

    snprintf(menu->status_msg, sizeof(menu->status_msg),
             "Loaded %d games (page %d)", menu->catalog_count, page);
    free(html);
#else
    snprintf(menu->status_msg, sizeof(menu->status_msg), "Network not available on PS4");
#endif
}

/* ------------------------------------------------------------------ */
/* Download a ROM from catalog                                         */
/* ------------------------------------------------------------------ */

static void download_rom(menu_t *menu, int catalog_idx) {
#if !PLATFORM_PS4
    if (catalog_idx < 0 || catalog_idx >= menu->catalog_count) return;

    catalog_entry_t *entry = &menu->catalog[catalog_idx];
    snprintf(menu->status_msg, sizeof(menu->status_msg),
             "Fetching info for %s...", entry->name);

    menu->state = MENU_STATE_DOWNLOADING;

    u32 pid = 0;
    if (!get_product_download_info(entry->url, &pid)) {
        snprintf(menu->status_msg, sizeof(menu->status_msg),
                 "Failed to get download info");
        menu->state = MENU_STATE_CATALOG;
        return;
    }
    entry->product_id = pid;

    /* Build destination filename from game name */
    char filename[256];
    snprintf(filename, sizeof(filename), "%s", entry->name);
    /* Sanitize filename */
    for (char *p = filename; *p; p++) {
        if (*p == '/' || *p == '\\' || *p == ':' || *p == '*' ||
            *p == '?' || *p == '"' || *p == '<' || *p == '>' || *p == '|')
            *p = '_';
    }

    char dest[MENU_MAX_PATH_LEN];
    snprintf(dest, sizeof(dest), "%s/%s.zip", MENU_ROMS_DIR, filename);

    snprintf(menu->status_msg, sizeof(menu->status_msg),
             "Downloading %s...", entry->name);

    mkdir(MENU_ROMS_DIR, 0755);

    if (somdn_download(entry->url, pid, 1, dest)) {
        snprintf(menu->status_msg, sizeof(menu->status_msg),
                 "Downloaded: %s", filename);

        /* Try to unzip */
        char cmd[1024];
        snprintf(cmd, sizeof(cmd), "cd '%s' && unzip -o '%s.zip' 2>/dev/null && rm -f '%s.zip'",
                 MENU_ROMS_DIR, filename, filename);
        system(cmd);

        scan_library(menu);
    } else {
        snprintf(menu->status_msg, sizeof(menu->status_msg),
                 "Download failed for %s", entry->name);
    }

    menu->state = MENU_STATE_CATALOG;
#endif
}

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

static void render_header(u32 *fb, const char *title) {
    fb_rect(fb, 0, 0, FB_W, 40, COL_HEADER);
    fb_text(fb, 16, 12, "N64 EMU", COL_HIGHLIGHT, 2);
    fb_text_centered(fb, 14, title, COL_WHITE, 2);
}

static void render_footer(u32 *fb, const char *status) {
    fb_rect(fb, 0, FB_H - 30, FB_W, 30, COL_HEADER);
    fb_text(fb, 16, FB_H - 22, status, COL_TEXT_DIM, 1);

    const char *controls = "[UP/DOWN] Navigate  [ENTER] Select  [ESC] Back";
    int cw = text_width(controls, 1);
    fb_text(fb, FB_W - cw - 16, FB_H - 22, controls, COL_TEXT_DIM, 1);
}

static void render_main_menu(menu_t *menu) {
    u32 *fb = menu->framebuffer;
    fb_clear(fb, COL_BG);
    render_header(fb, "MAIN MENU");

    const char *items[] = {
        "Library   - Your installed ROMs",
        "Catalog   - Browse & download ROMs",
        "Quit"
    };
    int n_items = 3;

    int y = 120;
    for (int i = 0; i < n_items; i++) {
        if (i == menu->main_cursor) {
            fb_rect(fb, 40, y - 4, FB_W - 80, 32, COL_ACCENT);
            fb_rect(fb, 40, y - 4, 4, 32, COL_HIGHLIGHT);
            fb_text(fb, 56, y + 4, items[i], COL_WHITE, 2);
        } else {
            fb_text(fb, 56, y + 4, items[i], COL_TEXT_DIM, 2);
        }
        y += 48;
    }

    /* Stats */
    char stats[128];
    snprintf(stats, sizeof(stats), "Library: %d ROM(s)", menu->library_count);
    fb_text_centered(fb, 320, stats, COL_TEXT_DIM, 1);

    render_footer(fb, menu->status_msg);
}

static void render_library(menu_t *menu) {
    u32 *fb = menu->framebuffer;
    fb_clear(fb, COL_BG);
    render_header(fb, "LIBRARY");

    if (menu->library_count == 0) {
        fb_text_centered(fb, 200, "No ROMs found", COL_TEXT_DIM, 2);
        fb_text_centered(fb, 240, "Download games from the Catalog", COL_TEXT_DIM, 1);
        render_footer(fb, "[ESC] Back");
        return;
    }

    int visible = 14;
    int y = 50;

    for (int i = menu->library_scroll; i < menu->library_count && i < menu->library_scroll + visible; i++) {
        library_entry_t *e = &menu->library[i];

        if (i == menu->library_cursor) {
            fb_rect(fb, 20, y - 2, FB_W - 40, 26, COL_ACCENT);
            fb_rect(fb, 20, y - 2, 3, 26, COL_GREEN);
        }

        u32 col = (i == menu->library_cursor) ? COL_WHITE : COL_TEXT;

        /* Truncate name to fit */
        char display[64];
        snprintf(display, sizeof(display), "%.50s", e->name);
        fb_text(fb, 32, y + 4, display, col, 2);

        /* Show file size */
        char size[32];
        if (e->size_bytes > 1024 * 1024)
            snprintf(size, sizeof(size), "%.1f MB", e->size_bytes / (1024.0 * 1024.0));
        else
            snprintf(size, sizeof(size), "%.0f KB", e->size_bytes / 1024.0);
        fb_text(fb, FB_W - 120, y + 6, size, COL_TEXT_DIM, 1);

        y += 28;
    }

    /* Scrollbar */
    if (menu->library_count > visible) {
        int bar_h = (visible * (FB_H - 80)) / menu->library_count;
        int bar_y = 50 + (menu->library_scroll * (FB_H - 80 - bar_h)) /
                    (menu->library_count - visible);
        fb_rect(fb, FB_W - 8, bar_y, 4, bar_h, COL_ACCENT);
    }

    render_footer(fb, "[ENTER] Launch  [ESC] Back");
}

static void render_catalog(menu_t *menu) {
    u32 *fb = menu->framebuffer;
    fb_clear(fb, COL_BG);

    char title[64];
    snprintf(title, sizeof(title), "CATALOG (Page %d)", menu->catalog_page);
    render_header(fb, title);

    if (!menu->catalog_loaded) {
        fb_text_centered(fb, 200, "Loading...", COL_TEXT_DIM, 2);
        render_footer(fb, menu->status_msg);
        return;
    }

    if (menu->catalog_count == 0) {
        fb_text_centered(fb, 200, "No games found", COL_TEXT_DIM, 2);
        render_footer(fb, "[ESC] Back");
        return;
    }

    int visible = 14;
    int y = 50;

    for (int i = menu->catalog_scroll;
         i < menu->catalog_count && i < menu->catalog_scroll + visible; i++) {
        catalog_entry_t *e = &menu->catalog[i];

        if (i == menu->catalog_cursor) {
            fb_rect(fb, 20, y - 2, FB_W - 40, 26, COL_ACCENT);
            fb_rect(fb, 20, y - 2, 3, 26, COL_ORANGE);
        }

        u32 col = (i == menu->catalog_cursor) ? COL_WHITE : COL_TEXT;

        char display[64];
        snprintf(display, sizeof(display), "%.55s", e->name);
        fb_text(fb, 32, y + 4, display, col, 2);

        y += 28;
    }

    /* Scrollbar */
    if (menu->catalog_count > visible) {
        int bar_h = (visible * (FB_H - 80)) / menu->catalog_count;
        int bar_y = 50 + (menu->catalog_scroll * (FB_H - 80 - bar_h)) /
                    (menu->catalog_count - visible);
        fb_rect(fb, FB_W - 8, bar_y, 4, bar_h, COL_ACCENT);
    }

    char footer[256];
    snprintf(footer, sizeof(footer),
             "[ENTER] Download  [LEFT/RIGHT] Page  [ESC] Back  |  %s",
             menu->status_msg);
    render_footer(fb, footer);
}

static void render_downloading(menu_t *menu) {
    u32 *fb = menu->framebuffer;
    fb_clear(fb, COL_BG);
    render_header(fb, "DOWNLOADING");
    fb_text_centered(fb, 200, menu->status_msg, COL_WHITE, 2);
    fb_text_centered(fb, 260, "Please wait...", COL_TEXT_DIM, 1);
    render_footer(fb, "");
}

/* ------------------------------------------------------------------ */
/* Input + update (SDL2 PC version)                                    */
/* ------------------------------------------------------------------ */

#if !PLATFORM_PS4

typedef enum {
    KEY_NONE, KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
    KEY_ENTER, KEY_ESCAPE, KEY_BACKSPACE
} menu_key_t;

static menu_key_t poll_key(void) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) return KEY_ESCAPE;
        if (ev.type == SDL_KEYDOWN) {
            switch (ev.key.keysym.sym) {
                case SDLK_UP:     return KEY_UP;
                case SDLK_DOWN:   return KEY_DOWN;
                case SDLK_LEFT:   return KEY_LEFT;
                case SDLK_RIGHT:  return KEY_RIGHT;
                case SDLK_RETURN: return KEY_ENTER;
                case SDLK_ESCAPE: return KEY_ESCAPE;
                case SDLK_BACKSPACE: return KEY_BACKSPACE;
                default: break;
            }
        }
    }
    return KEY_NONE;
}

static void present_menu_fb(menu_t *menu, SDL_Renderer *renderer, SDL_Texture *texture) {
    SDL_UpdateTexture(texture, NULL, menu->framebuffer, FB_W * sizeof(u32));
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, NULL, NULL);
    SDL_RenderPresent(renderer);
}

bool menu_update(menu_t *menu) {
    /* Get the SDL renderer/texture from the platform (passed via platform_data) */
    /* For now we render directly — the main loop passes us the SDL objects */
    return false;
}

bool menu_run(menu_t *menu) {
    SDL_Window *win = SDL_CreateWindow("N64 Emulator - Menu",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        FB_W, FB_H, SDL_WINDOW_SHOWN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1,
        SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_Texture *tex = SDL_CreateTexture(ren,
        SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, FB_W, FB_H);

    bool rom_selected = false;

    while (menu->state != MENU_STATE_QUIT && menu->state != MENU_STATE_LAUNCH) {
        menu_key_t key = poll_key();

        switch (menu->state) {
        case MENU_STATE_MAIN:
            if (key == KEY_UP && menu->main_cursor > 0) menu->main_cursor--;
            if (key == KEY_DOWN && menu->main_cursor < 2) menu->main_cursor++;
            if (key == KEY_ESCAPE) menu->state = MENU_STATE_QUIT;
            if (key == KEY_ENTER) {
                switch (menu->main_cursor) {
                case 0:
                    scan_library(menu);
                    menu->library_cursor = 0;
                    menu->library_scroll = 0;
                    menu->state = MENU_STATE_LIBRARY;
                    break;
                case 1:
                    if (!menu->catalog_loaded) load_catalog(menu, 1);
                    menu->state = MENU_STATE_CATALOG;
                    break;
                case 2:
                    menu->state = MENU_STATE_QUIT;
                    break;
                }
            }
            render_main_menu(menu);
            break;

        case MENU_STATE_LIBRARY:
            if (key == KEY_UP && menu->library_cursor > 0) {
                menu->library_cursor--;
                if (menu->library_cursor < menu->library_scroll)
                    menu->library_scroll = menu->library_cursor;
            }
            if (key == KEY_DOWN && menu->library_cursor < menu->library_count - 1) {
                menu->library_cursor++;
                if (menu->library_cursor >= menu->library_scroll + 14)
                    menu->library_scroll = menu->library_cursor - 13;
            }
            if (key == KEY_ESCAPE) menu->state = MENU_STATE_MAIN;
            if (key == KEY_ENTER && menu->library_count > 0) {
                strncpy(menu->selected_rom,
                        menu->library[menu->library_cursor].path,
                        MENU_MAX_PATH_LEN - 1);
                menu->state = MENU_STATE_LAUNCH;
                rom_selected = true;
            }
            render_library(menu);
            break;

        case MENU_STATE_CATALOG:
            if (key == KEY_UP && menu->catalog_cursor > 0) {
                menu->catalog_cursor--;
                if (menu->catalog_cursor < menu->catalog_scroll)
                    menu->catalog_scroll = menu->catalog_cursor;
            }
            if (key == KEY_DOWN && menu->catalog_cursor < menu->catalog_count - 1) {
                menu->catalog_cursor++;
                if (menu->catalog_cursor >= menu->catalog_scroll + 14)
                    menu->catalog_scroll = menu->catalog_cursor - 13;
            }
            if (key == KEY_LEFT && menu->catalog_page > 1) {
                load_catalog(menu, menu->catalog_page - 1);
            }
            if (key == KEY_RIGHT) {
                load_catalog(menu, menu->catalog_page + 1);
            }
            if (key == KEY_ESCAPE) menu->state = MENU_STATE_MAIN;
            if (key == KEY_ENTER && menu->catalog_count > 0) {
                /* Render downloading screen first */
                render_downloading(menu);
                present_menu_fb(menu, ren, tex);
                download_rom(menu, menu->catalog_cursor);
            }
            render_catalog(menu);
            break;

        case MENU_STATE_DOWNLOADING:
            render_downloading(menu);
            break;

        default:
            break;
        }

        present_menu_fb(menu, ren, tex);
        SDL_Delay(16);
    }

    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);

    return rom_selected;
}

#else /* PS4 stub */

bool menu_run(menu_t *menu) {
    /* PS4: for now just return false (no menu, use ROM from argv) */
    return false;
}

#endif

const char *menu_get_selected_rom(menu_t *menu) {
    return menu->selected_rom;
}

bool menu_should_quit(menu_t *menu) {
    return menu->state == MENU_STATE_QUIT;
}
