#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#ifndef CROSS_PLATFORM
#include <dlfcn.h>
#endif
#include <vector>
#include <string>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <map>
#include <cctype>
#include <cstdio>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#ifndef CROSS_PLATFORM
#include <linux/input.h>
#endif
#include <iostream>
#include <set>
#include <climits>

#include <atomic>
#include <thread>
#include <mutex>
#include <queue>
#include <condition_variable>
#include <cmath>

extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

#define LAUNCHER_VERSION "1.7 Stable"

// --- STRUCTURES ---
struct MenuItem {
    std::string name;
    std::string game_id; // Per viste speciali (fav/lp/col): full game_id (sys/path/file.ext); vuoto per viste normali
    bool is_dir;
    bool is_superfolder;
    bool is_collection;
    MenuItem() : is_dir(false), is_superfolder(false), is_collection(false) {}
    MenuItem(const std::string& n, bool d, bool sf = false, bool col = false) : name(n), is_dir(d), is_superfolder(sf), is_collection(col) {}
};
struct SoundSample { Uint8* buffer = NULL; Uint32 length = 0; };

// --- GLOBAL CONFIG ---
std::map<std::string, std::vector<std::string>> system_configs;
std::set<std::string> hidden_dirs; // Cartelle da nascondere (lowercase) - globale
std::map<std::string, std::set<std::string>> system_hidden_dirs; // Cartelle da nascondere per sistema specifico

#ifndef CROSS_PLATFORM
// --- LED BLINK (batteria scarica) ---
std::atomic<bool> led_blink_active{false};
#endif

// --- SUPERFOLDER SUPPORT ---
struct SuperFolderNode {
    std::string name;
    std::vector<SuperFolderNode> sub_folders;
    std::vector<std::string> systems; // leaf: real system folder names
};
std::vector<SuperFolderNode> superfolder_roots;
std::set<std::string>        systems_in_superfolders;
std::set<std::string>        collections_in_superfolders;

#ifdef NATIVE_BASE_PATH
// Runtime: use directory of the executable
static std::string get_native_base_path(const char* argv0) {
    std::string p = argv0;
#ifdef CROSS_PLATFORM
    // Use SDL_GetBasePath() for cross-platform support
    char* sdl_base = SDL_GetBasePath();
    if (sdl_base) { p = sdl_base; SDL_free(sdl_base); return p; }
#else
    // Try /proc/self/exe first (Linux)
    char buf[4096] = {};
    ssize_t len = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (len > 0) p = std::string(buf, len);
#endif
    size_t sl = p.rfind('/');
#ifdef _WIN32
    size_t sl2 = p.rfind('\\'); if (sl2 != std::string::npos && sl2 > sl) sl = sl2;
#endif
    return (sl != std::string::npos ? p.substr(0, sl + 1) : "./");
}
std::string base_p = "./"; // will be set in main()
#else
std::string base_p = "/sdcard/bin/AGSG_CCF_FE/";
#endif
std::string img_p = base_p + "images/";
std::string current_theme = "default"; // tema attivo

// Impostazioni display (visibilità elementi HUD)
bool show_wifi        = true;
// Preferenza utente per il radio WiFi (tab SYSTEM) - persistita per
// sopravvivere al riavvio, dato che lo script di boot della GSG riaccende
// sempre il WiFi di suo, senza saperne nulla.
bool wifi_radio_on    = true;
// Finestra (ms di SDL_GetTicks, 0 = non attiva) entro cui il main loop
// ricontrolla e rispegne il WiFi se torna acceso da solo. Necessaria perché
// sulla GSG reale lo script che lancia questo launcher (S50ui) parte PRIMA
// dello script che riaccende il WiFi (S66load_wifi_modules) - un singolo
// spegnimento fatto all'avvio del launcher viene quindi quasi sempre
// sovrascritto pochi istanti dopo da S66, indipendentemente da quanto
// velocemente il launcher stesso si avvia.
Uint32 wifi_off_enforce_until = 0;
Uint32 wifi_off_next_check = 0;
bool show_battery     = true;
bool show_battery_percent = false;
bool show_clock       = false;
int  clock_format     = 0;   // 0=24H, 1=12H AM/PM
int  date_format      = 0;   // 0=MM/DD/YYYY, 1=DD/MM/YYYY
int  clock_tz_index   = 0;   // indice in clock_tz_list (0=System)
static const int clock_tz_count = 34;
bool show_date        = false;
bool show_system_name = true;
bool show_help_bar    = true;
bool show_system_logo = true;
bool music_enabled    = true;
bool show_gamelist_names = false;    // true = mostra nome da gamelist.xml invece del nome file ROM
bool show_gamelist_both_names = false;   // true = mostra "nome gamelist (nome rom)" nella lista giochi
bool show_gamesearch_names = true;   // true = mostra nome gamelist nella ricerca; false = mostra nome ROM
bool show_gamesearch_both_names = false; // true = mostra "nome gamelist (nome rom)" nel menu ricerca
std::map<std::string, int> names_per_view;   // names shown per list: key -> 1=ROM name, 2=game name, 3=both (saved in launcher_options.txt as "names:<key>=rom|game|both")
std::set<std::string> auto_sort_off_systems;   // systems whose list follows the exact gamelist.xml order (auto sort OFF); saved as "autosort_off:<system>=1"
bool favorites_auto_sort = true;     // true = i Favorites si ordinano da soli (A-Z o come scelto nel menu sort); false = ordine esatto di favorites.txt
bool show_favorites_system_name = true; // true = aggiunge il nome del sistema al nome del gioco in FAVORITES (comportamento preesistente, ora disattivabile)
int  home_mode        = 1;  // 0=disabilitato, 1=esci, 2=torna carousel, 3=torna carousel+Favorites, 4=avvia lo screensaver
int  home_mode_opt    = -1; // scelta fatta dal tab OPTIONS (launcher_options.txt): -1 = mai scelta, vale extensions_cfg.txt (_home_mode)
int  startup_volume     = -1; // -1=disabilitato, 0-100=percentuale volume da impostare all'avvio
int  startup_brightness = -1; // -1=disabilitato, 10-100=percentuale luminosità da impostare all'avvio
int  system_sort_order  =  0; // 0=nome sistema, 1=nome cartella, 2=custom (systems_order.xml)
bool music_autoadvance = false; // true = alla fine di una traccia passa alla successiva
bool music_shuffle = false; // true = l'auto-advance pesca da un ordine casuale (ogni traccia una volta prima di rimescolare)
bool show_empty_systems = true; // false = nascondi sistemi senza ROM
bool video_preview_enabled = true; // false = non mostrare video preview nella gamelist
bool search_direct_enter  = false; // true = dalla ricerca sistemi entra nel sistema senza premere A
bool search_direct_launch = false; // true = dalla ricerca giochi lancia il gioco senza premere A
bool auto_check_updates   = true;  // false = non controllare aggiornamenti all'avvio (il controllo manuale da TOOLS resta sempre disponibile)
bool screensaver_enabled = false;           // true = avvia lo screensaver dopo un periodo di inattività
int  screensaver_wait_sec = 120;            // -1=OFF (gestito da screensaver_enabled), secondi di attesa
int  screensaver_video_duration_sec = 20;   // secondi di riproduzione per ogni video prima di passare al successivo
bool screensaver_launch_on_a = false;       // true = premendo A durante lo screensaver si lancia il gioco mostrato (invece di chiudere soltanto)
bool screensaver_video_sound = true;       // false = i video dello screensaver partono senza audio (solo modalità Video)
bool screensaver_show_info = true;          // true = mostra "Sistema - Nome gioco" sovraimpresso durante lo screensaver
int  screensaver_media_mode = 0;            // 0=Video, 1=Screenshot, 2=Static (dark clock screen, dims backlight), 3=Blank (all black, backlight 0, power LED stays on) - se Video/Screenshot e la cartella preferita non ha nulla, si ricade sull'altra

// true = serve il pool di video/screenshot (screensaver abilitato, oppure tasto HOME = screensaver)
static inline bool screensaver_pool_wanted() { return (screensaver_enabled || home_mode == 4) && screensaver_media_mode < 2; }

// Valori ciclabili per i timer dello screensaver (tab DISPLAY) - stesso stile
// "cycle" già usato per startup_volume/startup_brightness, ma con step non lineari
// (minuti/secondi "comodi") quindi tabellati invece che calcolati con un'aritmetica fissa.
static const int screensaver_wait_vals[] = { -1, 60, 120, 180, 300, 600, 900, 1200, 1800, 2700, 3600 };
static const int screensaver_wait_n = 11;
static const int screensaver_dur_vals[] = { 10, 15, 20, 30, 45, 60, 90, 120, 180 };
static const int screensaver_dur_n = 9;
static int screensaver_cycle_val(const int* vals, int n, int cur, int dir) {
    int idx = 0;
    for (int i = 0; i < n; i++) if (vals[i] == cur) { idx = i; break; }
    idx = (idx + dir + n) % n;
    return vals[idx];
}

// --- CAROUSEL PRELOADER ---
// g_count_mutex: protects game_count_cache (preload thread + main thread)
// g_surf_mutex:  protects g_surf_cache    (IMG_Load is thread-safe; SDL_CreateTexture is not)
static std::mutex                          g_count_mutex;
static std::mutex                          g_surf_mutex;
static std::map<std::string, SDL_Surface*> g_surf_cache; // path → surface (nullptr = not found)
static std::atomic<bool>                   g_preload_stop{false};
static std::thread                         g_preload_th;

// How many systems on each side of the current selection stay preloaded in
// g_surf_cache - RAM for this cache used to scale with the TOTAL number of
// configured systems (every bg/ + systems/ image preloaded at once,
// decompressed, and never trimmed while browsing), which on a device with
// many systems and limited RAM caused OOM crashes just from scrolling the
// carousel (reported directly). Bounding it to a small window around the
// current position instead keeps RAM use constant regardless of how many
// systems are configured, while still preloading far enough ahead/behind
// that fast scrolling never visibly pops in.
static const int CAROUSEL_PRELOAD_MARGIN = 8;

// HDMI detection
bool hdmi_connected = false;

bool detect_hdmi() {
    std::ifstream f("/sys/class/drm/card0-HDMI-A-1/status");
    if (!f) return false;
    std::string s; std::getline(f, s);
    // Trim whitespace/CR
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n'))
        s.pop_back();
    return s == "connected";
}

// Systems supported in HDMI mode — loaded at runtime from /sdcard/start_local_sd_HDMI
// (one folder name per line, case-insensitive; empty file = no systems shown)
std::set<std::string> hdmi_supported_systems;

void load_hdmi_systems() {
    hdmi_supported_systems.clear();
    std::ifstream f("/sdcard/start_local_sd_HDMI.sh");
    if (!f) return;
    // Parse case patterns like:  /sdcard/games/<name>/*) or /sdcard/games/<name>/<sub>/*)
    // Extract the first path component after /sdcard/games/ as the system folder name.
    const std::string marker = "/sdcard/games/";
    std::string line;
    while (std::getline(f, line)) {
        std::string low = line;
        std::transform(low.begin(), low.end(), low.begin(), ::tolower);
        size_t pos = low.find(marker);
        if (pos == std::string::npos) continue;
        pos += marker.size();
        size_t end = low.find('/', pos);
        if (end == std::string::npos) continue;
        std::string sysname = low.substr(pos, end - pos);
        if (!sysname.empty())
            hdmi_supported_systems.insert(sysname);
    }
}

// ===================== PORTRAIT (vertical) MODE =====================
// A theme "<name>_V" (e.g. GSG_V) is the vertical version of theme "<name>". Only the files it contains
// override the main theme; everything else (images, fonts, sounds...) comes from the main theme: at run time
// a merged folder of symlinks is built in /tmp and theme_p() points to it. The launcher then draws everything
// upright on a 600x1024 canvas (an SDL render target) that is rotated 90 degrees clockwise when presented, for a
// GSG physically turned 90 degrees COUNTER-clockwise. The built-in d-pad is remapped accordingly.
// Key 8 cycles horizontal -> vertical -> vertical turned 180 degrees (presented rotated 270 degrees, for a GSG turned
// 90 degrees clockwise, d-pad remapped the opposite way) -> horizontal.
static int  g_orient_pref = 0;        // saved preference: the last orientation chosen (0 horizontal, 1 vertical, 2 vertical turned 180 degrees)
static bool g_port_flip = false;      // vertical mode turned 180 degrees in effect
static bool g_portrait = false;       // vertical mode in effect (pref + theme has a _V version + no HDMI)
static bool g_port_active = false;    // currently rendering to the canvas (false while a game runs)
static int  g_sw = 1024, g_sh = 600;  // size of the current drawing canvas
static SDL_Texture* g_port_tex = nullptr;
static std::string g_overlay_theme, g_overlay_path;
#define PORT_FAKE_MARK 0x5A           // marks the fake joystick events the native (PC) build builds from the keyboard

static bool launcher_dir_exists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }
static bool theme_has_v(const std::string& theme) {
#ifdef _WIN32
    (void)theme; return false;
#else
    return !theme.empty() && launcher_dir_exists(base_p + "themes/" + theme + "_V");
#endif
}
#ifndef _WIN32
static void port_rm_rf(const std::string& p) {
    struct stat st;
    if (lstat(p.c_str(), &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR* d = opendir(p.c_str());
        if (d) { struct dirent* e; while ((e = readdir(d)) != NULL) { std::string n = e->d_name; if (n == "." || n == "..") continue; port_rm_rf(p + "/" + n); } closedir(d); }
        rmdir(p.c_str());
    } else unlink(p.c_str());
}
static std::string port_stem(const std::string& n) { size_t d = n.rfind('.'); std::string s = (d == std::string::npos || d == 0) ? n : n.substr(0, d); for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
// a = main theme folder, b = _V folder (both absolute), dst = folder to fill with symlinks
static void port_merge(const std::string& a, const std::string& b, const std::string& dst) {
    mkdir(dst.c_str(), 0755);
    std::map<std::string, bool> ma, mb;
    auto list = [](const std::string& d, std::map<std::string, bool>& m) {
        DIR* dp = opendir(d.c_str()); if (!dp) return;
        struct dirent* e; while ((e = readdir(dp)) != NULL) { std::string n = e->d_name; if (n == "." || n == "..") continue; m[n] = launcher_dir_exists(d + "/" + n); }
        closedir(dp);
    };
    list(a, ma); list(b, mb);
    std::set<std::string> v_stems; for (auto& kv : mb) if (!kv.second) v_stems.insert(port_stem(kv.first));
    for (auto& kv : ma) {
        const std::string& n = kv.first; auto ib = mb.find(n);
        if (kv.second) {                                   // folder in the main theme
            if (ib == mb.end()) symlink((a + "/" + n).c_str(), (dst + "/" + n).c_str());
            else if (ib->second) port_merge(a + "/" + n, b + "/" + n, dst + "/" + n);
            else symlink((b + "/" + n).c_str(), (dst + "/" + n).c_str());
        } else {                                           // file in the main theme: dropped if _V has the same name or the same name with another extension (png/jpg)
            if (ib != mb.end()) symlink((b + "/" + n).c_str(), (dst + "/" + n).c_str());
            else if (v_stems.count(port_stem(n))) { /* overridden by a _V file with a different extension */ }
            else symlink((a + "/" + n).c_str(), (dst + "/" + n).c_str());
        }
    }
    for (auto& kv : mb) if (!ma.count(kv.first)) symlink((b + "/" + kv.first).c_str(), (dst + "/" + kv.first).c_str());
}
#endif
// Builds /tmp/agsg_theme_v/<theme>/ (main theme + _V overrides). Leaves g_overlay_path empty on failure.
static void portrait_build_overlay(const std::string& theme) {
    g_overlay_theme = theme; g_overlay_path.clear();
#ifndef _WIN32
    char ra[PATH_MAX], rb[PATH_MAX];
    if (!realpath((base_p + "themes/" + theme).c_str(), ra) || !realpath((base_p + "themes/" + theme + "_V").c_str(), rb)) return;
    std::string root = "/tmp/agsg_theme_v";
    mkdir(root.c_str(), 0777);
    std::string dst = root + "/" + theme;
    port_rm_rf(dst);
    port_merge(ra, rb, dst);
    if (launcher_dir_exists(dst)) g_overlay_path = dst + "/";
#endif
}

// Path of the active theme: base_p + "themes/<current_theme>/" (or its vertical merge when vertical mode is on)
std::string theme_p() {
    if (g_portrait) {
        if (g_overlay_theme != current_theme) portrait_build_overlay(current_theme);
        if (!g_overlay_path.empty()) return g_overlay_path;
    }
    return base_p + "themes/" + current_theme + "/";
}

static inline int portrait_dpad(int b) {
    if (g_port_flip) { switch (b) { case 30: return 29; case 32: return 30; case 31: return 32; case 29: return 31; } return b; }
    switch (b) { case 29: return 30; case 30: return 32; case 32: return 31; case 31: return 29; }
    return b;
}
static bool port_joy_is_builtin(SDL_JoystickID id) {
    SDL_Joystick* j = SDL_JoystickFromInstanceID(id);
    if (!j) return false;
    const char* n = SDL_JoystickName(j); std::string s = n ? n : "";
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    if (s.find("gpio") != std::string::npos || s.find("keys") != std::string::npos) return true;
    return SDL_NumJoysticks() == 1;     // the only pad present is the GSG's own
}
// The real SDL calls are used inside these wrappers; every other call in the file goes through them (macros below).
static void launcher_present(SDL_Renderer* r) {
    if (g_port_active && g_port_tex) {
        SDL_SetRenderTarget(r, nullptr);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255); SDL_RenderClear(r);
        SDL_Rect dst = { (1024 - g_sw) / 2, (600 - g_sh) / 2, g_sw, g_sh };
        SDL_RenderCopyEx(r, g_port_tex, nullptr, &dst, g_port_flip ? 270.0 : 90.0, nullptr, SDL_FLIP_NONE);
        SDL_RenderPresent(r);
        SDL_SetRenderTarget(r, g_port_tex);
    } else SDL_RenderPresent(r);
}
static int launcher_get_logical(SDL_Renderer* r, int* w, int* h) {
    if (g_port_active && g_port_tex) { if (w) *w = g_sw; if (h) *h = g_sh; return 0; }
    SDL_RenderGetLogicalSize(r, w, h); return 0;
}
static int launcher_poll(SDL_Event* ev) {
    int r = SDL_PollEvent(ev);
    if (r && g_portrait && (ev->type == SDL_JOYBUTTONDOWN || ev->type == SDL_JOYBUTTONUP) && ev->jbutton.padding1 != PORT_FAKE_MARK) {
        int b = ev->jbutton.button;
        if (b >= 29 && b <= 32 && port_joy_is_builtin(ev->jbutton.which)) ev->jbutton.button = (Uint8)portrait_dpad(b);
    }
    return r;
}
#define SDL_RenderPresent(r)            launcher_present(r)
#define SDL_RenderGetLogicalSize(r,w,h) launcher_get_logical(r,w,h)
#define SDL_PollEvent(e)                launcher_poll(e)

// Draws on the real screen (1024x600, landscape): for the loading image and while a game runs.
static void portrait_suspend(SDL_Renderer* r) {
    if (!g_port_active) return;
    SDL_SetRenderTarget(r, nullptr); g_port_active = false;
}
// Back to the canvas (after a game).
static void portrait_resume(SDL_Renderer* r) {
    if (g_port_active || !g_portrait || !g_port_tex) return;
    SDL_SetRenderTarget(r, g_port_tex); g_port_active = true;
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255); SDL_RenderClear(r);
}
// Recomputes the effective orientation from the preference and the current theme; creates/destroys the canvas.
// Returns true if the effective orientation changed.
static bool portrait_apply(SDL_Renderer* r) {
    bool want = g_orient_pref != 0 && !hdmi_connected && theme_has_v(current_theme);
    g_port_flip = want && g_orient_pref == 2;
    if (want == g_portrait) return false;
    if (want) {
        SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_TARGET, 600, 1024);
        if (!t) return false;
        g_port_tex = t; g_portrait = true; g_sw = 600; g_sh = 1024; g_overlay_theme.clear();
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
        SDL_SetRenderTarget(r, t); g_port_active = true;
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255); SDL_RenderClear(r);
    } else {
        SDL_SetRenderTarget(r, nullptr); g_port_active = false;
        if (g_port_tex) { SDL_DestroyTexture(g_port_tex); g_port_tex = nullptr; }
        g_portrait = false; g_sw = 1024; g_sh = 600; g_overlay_theme.clear(); g_overlay_path.clear();
    }
    return true;
}
// Key LEDs of the launcher: the usual profile, plus the keypad 8 LED when the current theme has a vertical version (_V)
// (key 8 is the horizontal/vertical switch, so its light tells that the switch is available).
static void launcher_leds_profile() {
#ifndef CROSS_PLATFORM
    std::string cmd = "sh /mnt/sdcard/bin/manage_leds.sh -0 all -1 dpad,A,B,X,Y,1,3,7,9,L1,R1";
    if (!hdmi_connected && theme_has_v(current_theme)) cmd += ",8";
    cmd += " >/dev/null 2>&1";
    system(cmd.c_str());
#endif
}
// =====================================================================

std::string get_system_fullname(const std::string& sys_name);

// ---- THEME CONFIG ----
struct ThemeConfig {
    // [carousel]
    int   carousel_device_base_w  = 320;
    int   carousel_device_base_h  = 0;   // 0 = no height limit
    int   carousel_y_center       = 300;
    int   carousel_prev_x         = 145;
    int   carousel_next_x         = 885;
    int   carousel_cur_x          = 515;
    float carousel_side_scale     = 0.6f;
    float carousel_side_alpha     = 0.4f;
    float carousel_slide_speed    = 3600.0f;
    bool  carousel_vertical       = false;  // vertical scroll mode (up/down instead of left/right)
    int   carousel_prev_y         = 150;    // y center for previous item in vertical mode
    int   carousel_next_y         = 450;    // y center for next item in vertical mode
    int   carousel_device_shadow_alpha = 0; // shadow under device images (0 = off)
    // effetti visivi carousel
    bool  carousel_ease_out        = true;   // ease-out sulla transizione slide
    float carousel_ease_out_factor = 10.0f;  // rigidità ease-out (più alto = più veloce)
    bool  carousel_idle_float      = true;   // galleggiamento del device centrale a riposo
    float carousel_idle_float_amp  = 6.0f;   // ampiezza galleggiamento in pixel
    float carousel_idle_float_speed = 0.5f;  // velocità galleggiamento in Hz
    bool  carousel_idle_zoom       = true;   // zoom pulse del device centrale a riposo
    float carousel_idle_zoom_amp   = 0.04f;  // ampiezza zoom (es. 0.04 = ±4% della dimensione)
    float carousel_idle_zoom_speed = 0.35f;  // velocità zoom in Hz
    bool  carousel_vignette        = true;   // vignette scura ai bordi dello schermo
    int   carousel_vignette_alpha  = 130;    // opacità vignette (0-255)
    int   carousel_vignette_w      = 220;    // larghezza vignette in pixel
    int   carousel_sys_name_x     = 10;
    int   carousel_sys_name_y     = 10;
    int   carousel_games_count_y  = 400;
    int   carousel_games_count_x  = -1;  // -1 = auto-center
    // controller image
    bool  carousel_show_controller   = true;
    int   carousel_ctrl_x            = 10;   // -1 = auto-center
    int   carousel_ctrl_y            = 460;
    int   carousel_ctrl_max_w        = 160;
    int   carousel_ctrl_max_h        = 80;
    float carousel_ctrl_alpha        = 0.85f;
    int   carousel_ctrl_shadow_alpha  = 150;
    // system description
    bool  carousel_show_desc         = true;
    int   carousel_desc_x            = 10;
    int   carousel_desc_y            = 480;
    int   carousel_desc_max_w        = 500;
    int   carousel_desc_max_h        = 80;
    int   carousel_desc_line_h       = 18;
    SDL_Color carousel_desc_color    = {200, 200, 200, 255};
    // [list]
    int   list_rows               = 10;
    int   list_row_height         = 48;
    int   list_y_start            = 60;
    int   list_text_x             = 75;
    int   list_text_max_w         = 450;
    int   list_highlight_alpha    = 120;
    int   list_highlight_w        = 455;
    int   list_highlight_h        = 38;
    // [scrollbar]
    int   scrollbar_x             = 10;
    int   scrollbar_w             = 8;
    // [boxart]  — main media area (screenshot/video/no_art)
    int   boxart_area_x           = 640;
    int   boxart_area_y           = 65;
    int   boxart_max_w            = 320;
    int   boxart_max_h            = 240;
    int   boxart_border_padding   = 5;
    bool  boxart_border_enabled   = true;
    // [boxart_overlay]  — boxart thumbnail shown as overlay
    bool  boxart_overlay_enabled      = false;
    int   boxart_overlay_x            = 645;
    int   boxart_overlay_y            = 310;
    bool  boxart_overlay_anchor_center = false; // true = x,y riferiti al centro dell'immagine
    int   boxart_overlay_max_w        = 120;
    int   boxart_overlay_max_h        = 90;
    int   boxart_overlay_alpha        = 220;
    bool  boxart_overlay_shadow       = true;
    int   boxart_overlay_shadow_alpha = 120;
    // [crt_overlay]  -1 = segue automaticamente il rect del media (video/boxart)
    int   crt_overlay_x           = -1;
    int   crt_overlay_y           = -1;
    int   crt_overlay_w           = -1;
    int   crt_overlay_h           = -1;
    // [marquee]
    bool  marquee_enabled         = true;
    int   marquee_x               = 645;
    int   marquee_y               = 10;
    bool  marquee_anchor_center   = false; // true = x,y riferiti al centro dell'immagine
    float marquee_scale           = 0.5f;
    int   marquee_max_w           = 0;   // 0 = no limit
    int   marquee_max_h           = 0;   // 0 = no limit
    int   marquee_alpha           = 255;
    bool  marquee_shadow          = true;
    int   marquee_shadow_alpha    = 150;
    // [game_info]
    int   game_name_x             = 645;
    int   game_name_y             = 315;
    int   desc_x                  = 645;
    int   desc_y                  = 340;
    int   desc_max_w              = 310;
    int   desc_area_h             = 180;
    int   desc_line_h             = 18;
    float desc_scroll_speed       = 0.8f;
    // [game_meta]
    bool      game_meta_enabled     = true;
    bool      game_meta_one_per_row = false; // true = un campo per riga, false = due per riga (default)
    int       game_meta_x           = -1;   // -1 = auto (desc_x)
    int       game_meta_y           = -1;   // -1 = auto (desc_y + desc_area_h + 6)
    int       game_meta_line_h      = 18;
    int       game_meta_font_size   = 16;
    SDL_Color game_meta_color       = {200, 200, 200, 255};
    // [personal_rating]
    bool      personal_rating_enabled   = true;
    int       personal_rating_x         = 645;
    int       personal_rating_y         = 535;
    int       personal_rating_font_size = 18;
    int       personal_rating_star_size = 15;
    SDL_Color personal_rating_color     = {255, 220, 80, 255};
    // [logo]
    int   logo_x                  = 20;
    int   logo_y                  = 5;
    bool  logo_anchor_center      = false; // true = x,y riferiti al centro dell'immagine
    int   logo_max_w              = 300;
    int   logo_max_h              = 40;
    int   logo_shadow_alpha       = 150;
    int   counter_x            = -1;  // -1 = auto-center horizontally
    int   counter_y               = 15;
    // [wifi_icon]
    int   wifi_x                  = 910;
    int   wifi_y                  = 10;
    float wifi_scale              = 0.6f;
    int   wifi_src_w              = 68;
    int   wifi_src_h              = 50;
    // [battery_icon]
    int   battery_x               = 960;
    int   battery_y               = 13;
    float battery_scale           = 0.6f;
    int   battery_src_w           = 83;
    int   battery_src_h           = 45;
    // [helpbar] shared defaults, overridden by [helpbar_game] / [helpbar_menu]
    float helpbar_scale           = 0.8f;
    int   helpbar_bottom_margin   = 5;
    int   helpbar_x               = -1;  // -1 = centered
    // [helpbar_game]
    float helpbar_game_scale      = -1.0f; // -1 = use helpbar_scale
    int   helpbar_game_bottom_margin = -1; // -1 = use helpbar_bottom_margin
    int   helpbar_game_x          = -2;  // -2 = use helpbar_x
    // [helpbar_menu]
    float helpbar_menu_scale      = -1.0f;
    int   helpbar_menu_bottom_margin = -1;
    int   helpbar_menu_x          = -2;
    // [fonts]
    int   font_small              = 16;
    int   font_medium             = 20;
    int   font_large              = 24;
    // [colors] R,G,B,A
    SDL_Color color_text          = {255, 255, 255, 255};
    SDL_Color color_favorite      = {255, 140,   0, 255};
    SDL_Color color_desc          = {200, 200, 200, 255};
    SDL_Color color_highlight     = {255, 255, 255, 120};
    SDL_Color color_scrollbar_bg  = { 40,  40,  40, 255};
    SDL_Color color_scrollbar_thumb = {255, 255, 255, 255};
    SDL_Color color_boxart_border = {255, 255, 255, 255};
    // [misc]
    bool  shadows = true;
    int   shadow_alpha = 150;
    int   shadow_offset_x = 2;
    int   shadow_offset_y = 2;
    SDL_Color shadow_color = {0, 0, 0, 150};
    int   fast_scroll_interval = 80; // ms between steps when L1/R1 held
    // [video]
    int   video_delay_ms = 2000;     // ms to show screenshot before starting video (0 if no screenshot)
    int   art_delay_ms   = -1;       // ms dopo cui appaiono marquee/boxart-overlay (-1 = stesso di video_delay_ms)
    int   video_fade_ms  = 500;      // ms of crossfade from screenshot to video
    // [menu] - theme selector popup
    SDL_Color menu_overlay          = { 10,   8,  35, 190};
    int       menu_box_w            = 500;
    int       menu_box_h            = 380;
    SDL_Color menu_box_bg           = { 30,  30,  50, 230};
    SDL_Color menu_box_border       = {100, 120, 200, 255};
    int       menu_tab_h            = 36;
    int       menu_tab_font_size    = 22;   // theme.cfg [menu] tab_font_size: size of the tab labels (menu tabs and Sort/Filter tabs)
    SDL_Color menu_tab_active_bg    = { 80, 100, 180, 255};
    SDL_Color menu_tab_inactive_bg  = { 40,  40,  70, 255};
    SDL_Color menu_tab_border       = {100, 120, 200, 200};
    SDL_Color menu_tab_label_active = {255, 220,  80, 255};
    SDL_Color menu_tab_label_normal = {160, 160, 180, 255};
    SDL_Color menu_preview_border   = {100, 120, 200, 180};
    SDL_Color menu_preview_bg       = { 50,  50,  70, 255};
    int       menu_preview_h        = 158;
    int       menu_list_row_h       = 34;
    SDL_Color menu_highlight        = { 80, 100, 180, 200};
    SDL_Color menu_item_selected    = {255, 220,  80, 255};
    SDL_Color menu_item_normal      = {200, 200, 220, 255};
    int       menu_disp_row_h       = 56;
    SDL_Color menu_badge_on         = { 80, 220,  80, 255};
    SDL_Color menu_badge_off        = {220,  80,  80, 255};
    SDL_Color menu_hint             = {180, 180, 180, 255};
    // [search] - search popup
    int       search_box_w          = 560;
    int       search_box_h          = 360;
    int       search_letter_bar_h   = 48;
    // [gamelist_3dbox]
    bool      gamelist_3dbox_enabled       = false;
    int       gamelist_3dbox_center_x      = 512;
    int       gamelist_3dbox_center_y      = 280;
    int       gamelist_3dbox_w             = 200;
    int       gamelist_3dbox_h             = 280;
    float     gamelist_3dbox_side_scale    = 0.65f;
    float     gamelist_3dbox_side_alpha    = 0.55f;
    int       gamelist_3dbox_visible_sides = 2;
    int       gamelist_3dbox_spacing       = 20;
    float     gamelist_3dbox_slide_speed   = 3600.0f;
    int       gamelist_3dbox_highlight_alpha = 80;
    bool      gamelist_3dbox_show_name     = true;
    int       gamelist_3dbox_name_y        = -1;  // -1 = auto (center_y + box_h/2 + 15)
    SDL_Color gamelist_3dbox_name_color    = {255, 255, 255, 255};
};

ThemeConfig theme_cfg; // global theme config, reloaded on theme change

static SDL_Color parse_color(const std::string& s) {
    SDL_Color c = {255, 255, 255, 255};
    int r = 255, g = 255, b = 255, a = 255;
    if (sscanf(s.c_str(), "%d,%d,%d,%d", &r, &g, &b, &a) >= 3) {
        c.r = (Uint8)r; c.g = (Uint8)g; c.b = (Uint8)b; c.a = (Uint8)a;
    }
    return c;
}

static std::string trim_ini(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

ThemeConfig load_theme_config(const std::string& path) {
    ThemeConfig cfg;
    std::ifstream f(path);
    if (!f) return cfg;
    std::string line, section;
    while (std::getline(f, line)) {
        line = trim_ini(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line[0] == '[') {
            size_t end = line.find(']');
            if (end != std::string::npos) section = trim_ini(line.substr(1, end - 1));
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim_ini(line.substr(0, eq));
        std::string val = trim_ini(line.substr(eq + 1));
        // Strip inline comments (; ...)
        { size_t sc = val.find(';'); if (sc != std::string::npos) val = trim_ini(val.substr(0, sc)); }
        if (val.empty()) continue;
        try {
            if (section == "carousel") {
                if      (key == "device_base_w")   cfg.carousel_device_base_w = std::stoi(val);
                else if (key == "device_base_h")   cfg.carousel_device_base_h = std::stoi(val);
                else if (key == "y_center")        cfg.carousel_y_center = std::stoi(val);
                else if (key == "prev_x")          cfg.carousel_prev_x = std::stoi(val);
                else if (key == "next_x")          cfg.carousel_next_x = std::stoi(val);
                else if (key == "cur_x")           cfg.carousel_cur_x = std::stoi(val);
                else if (key == "side_scale")      cfg.carousel_side_scale = std::stof(val);
                else if (key == "side_alpha")      cfg.carousel_side_alpha = std::stof(val);
                else if (key == "slide_speed")     cfg.carousel_slide_speed = std::stof(val);
                else if (key == "vertical")        cfg.carousel_vertical = (val != "0" && val != "false");
                else if (key == "prev_y")          cfg.carousel_prev_y = std::stoi(val);
                else if (key == "next_y")          cfg.carousel_next_y = std::stoi(val);
                else if (key == "sys_name_x")      cfg.carousel_sys_name_x = std::stoi(val);
                else if (key == "sys_name_y")      cfg.carousel_sys_name_y = std::stoi(val);
                else if (key == "games_count_y")   cfg.carousel_games_count_y = std::stoi(val);
                else if (key == "games_count_x")   cfg.carousel_games_count_x = std::stoi(val);
                else if (key == "show_controller") cfg.carousel_show_controller = (val != "0" && val != "false");
                else if (key == "ctrl_x")          cfg.carousel_ctrl_x = std::stoi(val);
                else if (key == "ctrl_y")          cfg.carousel_ctrl_y = std::stoi(val);
                else if (key == "ctrl_max_w")      cfg.carousel_ctrl_max_w = std::stoi(val);
                else if (key == "ctrl_max_h")      cfg.carousel_ctrl_max_h = std::stoi(val);
                else if (key == "ctrl_alpha")      cfg.carousel_ctrl_alpha = std::stof(val);
                else if (key == "ctrl_shadow_alpha") cfg.carousel_ctrl_shadow_alpha = std::stoi(val);
                else if (key == "device_shadow_alpha") cfg.carousel_device_shadow_alpha = std::stoi(val);
                else if (key == "show_desc")       cfg.carousel_show_desc = (val != "0" && val != "false");
                else if (key == "desc_x")          cfg.carousel_desc_x = std::stoi(val);
                else if (key == "desc_y")          cfg.carousel_desc_y = std::stoi(val);
                else if (key == "desc_max_w")      cfg.carousel_desc_max_w = std::stoi(val);
                else if (key == "desc_max_h")      cfg.carousel_desc_max_h = std::stoi(val);
                else if (key == "desc_line_h")     cfg.carousel_desc_line_h = std::stoi(val);
                else if (key == "desc_color")      cfg.carousel_desc_color = parse_color(val);
                else if (key == "ease_out")          cfg.carousel_ease_out = (val != "0" && val != "false");
                else if (key == "ease_out_factor")   cfg.carousel_ease_out_factor = std::stof(val);
                else if (key == "idle_float")        cfg.carousel_idle_float = (val != "0" && val != "false");
                else if (key == "idle_float_amp")    cfg.carousel_idle_float_amp = std::stof(val);
                else if (key == "idle_float_speed")  cfg.carousel_idle_float_speed = std::stof(val);
                else if (key == "idle_zoom")         cfg.carousel_idle_zoom = (val != "0" && val != "false");
                else if (key == "idle_zoom_amp")     cfg.carousel_idle_zoom_amp = std::stof(val);
                else if (key == "idle_zoom_speed")   cfg.carousel_idle_zoom_speed = std::stof(val);
                else if (key == "vignette")          cfg.carousel_vignette = (val != "0" && val != "false");
                else if (key == "vignette_alpha")    cfg.carousel_vignette_alpha = std::stoi(val);
                else if (key == "vignette_w")        cfg.carousel_vignette_w = std::stoi(val);
            } else if (section == "list") {
                if      (key == "rows")            cfg.list_rows = std::stoi(val);
                else if (key == "row_height")      cfg.list_row_height = std::stoi(val);
                else if (key == "y_start")         cfg.list_y_start = std::stoi(val);
                else if (key == "text_x")          cfg.list_text_x = std::stoi(val);
                else if (key == "text_max_w")      cfg.list_text_max_w = std::stoi(val);
                else if (key == "highlight_alpha") cfg.list_highlight_alpha = std::stoi(val);
                else if (key == "highlight_w")     cfg.list_highlight_w = std::stoi(val);
                else if (key == "highlight_h")     cfg.list_highlight_h = std::stoi(val);
            } else if (section == "scrollbar") {
                if      (key == "x") cfg.scrollbar_x = std::stoi(val);
                else if (key == "w") cfg.scrollbar_w = std::stoi(val);
            } else if (section == "boxart") {
                if      (key == "area_x")          cfg.boxart_area_x = std::stoi(val);
                else if (key == "area_y")          cfg.boxart_area_y = std::stoi(val);
                else if (key == "max_w")           cfg.boxart_max_w = std::stoi(val);
                else if (key == "max_h")           cfg.boxart_max_h = std::stoi(val);
                else if (key == "border_padding")  cfg.boxart_border_padding = std::stoi(val);
                else if (key == "border_enabled")  cfg.boxart_border_enabled = (val != "0" && val != "false");
            } else if (section == "boxart_overlay") {
                if      (key == "enabled")       cfg.boxart_overlay_enabled = (val != "0" && val != "false");
                else if (key == "x")             cfg.boxart_overlay_x = std::stoi(val);
                else if (key == "y")             cfg.boxart_overlay_y = std::stoi(val);
                else if (key == "anchor")        cfg.boxart_overlay_anchor_center = (val == "center");
                else if (key == "max_w")         cfg.boxart_overlay_max_w = std::stoi(val);
                else if (key == "max_h")         cfg.boxart_overlay_max_h = std::stoi(val);
                else if (key == "alpha")         cfg.boxart_overlay_alpha = std::stoi(val);
                else if (key == "shadow")        cfg.boxart_overlay_shadow = (val != "0" && val != "false");
                else if (key == "shadow_alpha")  cfg.boxart_overlay_shadow_alpha = std::stoi(val);
            } else if (section == "crt_overlay") {
                if      (key == "x") cfg.crt_overlay_x = std::stoi(val);
                else if (key == "y") cfg.crt_overlay_y = std::stoi(val);
                else if (key == "w") cfg.crt_overlay_w = std::stoi(val);
                else if (key == "h") cfg.crt_overlay_h = std::stoi(val);
            } else if (section == "marquee") {
                if      (key == "enabled")        cfg.marquee_enabled = (val != "0" && val != "false");
                else if (key == "x")              cfg.marquee_x = std::stoi(val);
                else if (key == "y")              cfg.marquee_y = std::stoi(val);
                else if (key == "anchor")         cfg.marquee_anchor_center = (val == "center");
                else if (key == "scale")          cfg.marquee_scale = std::stof(val);
                else if (key == "max_w")          cfg.marquee_max_w = std::stoi(val);
                else if (key == "max_h")          cfg.marquee_max_h = std::stoi(val);
                else if (key == "alpha")          cfg.marquee_alpha = std::stoi(val);
                else if (key == "shadow")         cfg.marquee_shadow = (val != "0" && val != "false");
                else if (key == "shadow_alpha")   cfg.marquee_shadow_alpha = std::stoi(val);
            } else if (section == "game_info") {
                if      (key == "name_x")          cfg.game_name_x = std::stoi(val);
                else if (key == "name_y")          cfg.game_name_y = std::stoi(val);
                else if (key == "desc_x")          cfg.desc_x = std::stoi(val);
                else if (key == "desc_y")          cfg.desc_y = std::stoi(val);
                else if (key == "desc_max_w")      cfg.desc_max_w = std::stoi(val);
                else if (key == "desc_area_h")     cfg.desc_area_h = std::stoi(val);
                else if (key == "desc_line_h")     cfg.desc_line_h = std::stoi(val);
                else if (key == "desc_scroll_speed") cfg.desc_scroll_speed = std::stof(val);
            } else if (section == "game_meta") {
                if      (key == "enabled")       cfg.game_meta_enabled = (val != "0" && val != "false");
                else if (key == "one_per_row")   cfg.game_meta_one_per_row = (val == "1" || val == "true");
                else if (key == "x")             cfg.game_meta_x = std::stoi(val);
                else if (key == "y")             cfg.game_meta_y = std::stoi(val);
                else if (key == "line_h")        cfg.game_meta_line_h = std::max(10, std::stoi(val));
                else if (key == "font_size")     cfg.game_meta_font_size = std::max(10, std::stoi(val));
                else if (key == "color")         cfg.game_meta_color = parse_color(val);
            } else if (section == "personal_rating") {
                if      (key == "enabled")   cfg.personal_rating_enabled = (val != "0" && val != "false");
                else if (key == "x")         cfg.personal_rating_x = std::stoi(val);
                else if (key == "y")         cfg.personal_rating_y = std::stoi(val);
                else if (key == "font_size") cfg.personal_rating_font_size = std::max(10, std::stoi(val));
                else if (key == "star_size") cfg.personal_rating_star_size = std::max(8, std::stoi(val));
                else if (key == "color")     cfg.personal_rating_color = parse_color(val);
            } else if (section == "logo") {
                if      (key == "x")               cfg.logo_x = std::stoi(val);
                else if (key == "y")               cfg.logo_y = std::stoi(val);
                else if (key == "anchor")          cfg.logo_anchor_center = (val == "center");
                else if (key == "max_w")           cfg.logo_max_w = std::stoi(val);
                else if (key == "max_h")           cfg.logo_max_h = std::stoi(val);
                else if (key == "shadow_alpha")    cfg.logo_shadow_alpha = std::stoi(val);
                else if (key == "counter_x")        cfg.counter_x = std::stoi(val);
                else if (key == "counter_y")       cfg.counter_y = std::stoi(val);
            } else if (section == "wifi_icon") {
                if      (key == "x")     cfg.wifi_x = std::stoi(val);
                else if (key == "y")     cfg.wifi_y = std::stoi(val);
                else if (key == "scale") cfg.wifi_scale = std::stof(val);
                else if (key == "src_w") cfg.wifi_src_w = std::stoi(val);
                else if (key == "src_h") cfg.wifi_src_h = std::stoi(val);
            } else if (section == "battery_icon") {
                if      (key == "x")     cfg.battery_x = std::stoi(val);
                else if (key == "y")     cfg.battery_y = std::stoi(val);
                else if (key == "scale") cfg.battery_scale = std::stof(val);
                else if (key == "src_w") cfg.battery_src_w = std::stoi(val);
                else if (key == "src_h") cfg.battery_src_h = std::stoi(val);
            } else if (section == "helpbar") {
                if      (key == "scale")          cfg.helpbar_scale = std::stof(val);
                else if (key == "bottom_margin")  cfg.helpbar_bottom_margin = std::stoi(val);
                else if (key == "x")              cfg.helpbar_x = std::stoi(val);
            } else if (section == "helpbar_game") {
                if      (key == "scale")          cfg.helpbar_game_scale = std::stof(val);
                else if (key == "bottom_margin")  cfg.helpbar_game_bottom_margin = std::stoi(val);
                else if (key == "x")              cfg.helpbar_game_x = std::stoi(val);
            } else if (section == "helpbar_menu") {
                if      (key == "scale")          cfg.helpbar_menu_scale = std::stof(val);
                else if (key == "bottom_margin")  cfg.helpbar_menu_bottom_margin = std::stoi(val);
                else if (key == "x")              cfg.helpbar_menu_x = std::stoi(val);
            } else if (section == "fonts") {
                if      (key == "small")  cfg.font_small = std::stoi(val);
                else if (key == "medium") cfg.font_medium = std::stoi(val);
                else if (key == "large")  cfg.font_large = std::stoi(val);
            } else if (section == "colors") {
                if      (key == "text")             cfg.color_text = parse_color(val);
                else if (key == "favorite")         cfg.color_favorite = parse_color(val);
                else if (key == "desc")             cfg.color_desc = parse_color(val);
                else if (key == "highlight")        cfg.color_highlight = parse_color(val);
                else if (key == "scrollbar_bg")     cfg.color_scrollbar_bg = parse_color(val);
                else if (key == "scrollbar_thumb")  cfg.color_scrollbar_thumb = parse_color(val);
                else if (key == "boxart_border")    cfg.color_boxart_border = parse_color(val);
            } else if (section == "misc") {
                if      (key == "shadows")             cfg.shadows = (val != "0" && val != "false");
                else if (key == "shadow_alpha")        cfg.shadow_alpha = std::stoi(val);
                else if (key == "shadow_offset_x")     cfg.shadow_offset_x = std::stoi(val);
                else if (key == "shadow_offset_y")     cfg.shadow_offset_y = std::stoi(val);
                else if (key == "shadow_color")        cfg.shadow_color = parse_color(val);
                else if (key == "fast_scroll_interval") cfg.fast_scroll_interval = std::max(20, std::stoi(val));
            } else if (section == "video") {
                if      (key == "delay_ms")     cfg.video_delay_ms = std::stoi(val);
                else if (key == "art_delay_ms") cfg.art_delay_ms   = std::stoi(val);
                else if (key == "fade_ms")      cfg.video_fade_ms  = std::stoi(val);
            } else if (section == "menu") {
                if      (key == "overlay")           cfg.menu_overlay = parse_color(val);
                else if (key == "box_w")             cfg.menu_box_w = std::stoi(val);
                else if (key == "box_h")             cfg.menu_box_h = std::stoi(val);
                else if (key == "box_bg")            cfg.menu_box_bg = parse_color(val);
                else if (key == "box_border")        cfg.menu_box_border = parse_color(val);
                else if (key == "tab_h")             cfg.menu_tab_h = std::stoi(val);
                else if (key == "tab_font_size")     cfg.menu_tab_font_size = std::max(8, std::min(60, std::stoi(val)));
                else if (key == "tab_active_bg")     cfg.menu_tab_active_bg = parse_color(val);
                else if (key == "tab_inactive_bg")   cfg.menu_tab_inactive_bg = parse_color(val);
                else if (key == "tab_border")        cfg.menu_tab_border = parse_color(val);
                else if (key == "tab_label_active")  cfg.menu_tab_label_active = parse_color(val);
                else if (key == "tab_label_normal")  cfg.menu_tab_label_normal = parse_color(val);
                else if (key == "preview_border")    cfg.menu_preview_border = parse_color(val);
                else if (key == "preview_bg")        cfg.menu_preview_bg = parse_color(val);
                else if (key == "preview_h")         cfg.menu_preview_h = std::stoi(val);
                else if (key == "list_row_h")        cfg.menu_list_row_h = std::stoi(val);
                else if (key == "highlight")         cfg.menu_highlight = parse_color(val);
                else if (key == "item_selected")     cfg.menu_item_selected = parse_color(val);
                else if (key == "item_normal")       cfg.menu_item_normal = parse_color(val);
                else if (key == "disp_row_h")        cfg.menu_disp_row_h = std::stoi(val);
                else if (key == "badge_on")          cfg.menu_badge_on = parse_color(val);
                else if (key == "badge_off")         cfg.menu_badge_off = parse_color(val);
                else if (key == "hint")              cfg.menu_hint = parse_color(val);
            } else if (section == "search") {
                if      (key == "box_w")        cfg.search_box_w = std::stoi(val);
                else if (key == "box_h")        cfg.search_box_h = std::stoi(val);
                else if (key == "letter_bar_h") cfg.search_letter_bar_h = std::stoi(val);
            } else if (section == "gamelist_3dbox") {
                if      (key == "enabled")           cfg.gamelist_3dbox_enabled = (val != "0" && val != "false");
                else if (key == "center_x")          cfg.gamelist_3dbox_center_x = std::stoi(val);
                else if (key == "center_y")          cfg.gamelist_3dbox_center_y = std::stoi(val);
                else if (key == "box_w")             cfg.gamelist_3dbox_w = std::stoi(val);
                else if (key == "box_h")             cfg.gamelist_3dbox_h = std::stoi(val);
                else if (key == "side_scale")        cfg.gamelist_3dbox_side_scale = std::stof(val);
                else if (key == "side_alpha")        cfg.gamelist_3dbox_side_alpha = std::stof(val);
                else if (key == "visible_sides")     cfg.gamelist_3dbox_visible_sides = std::max(1, std::stoi(val));
                else if (key == "spacing")           cfg.gamelist_3dbox_spacing = std::stoi(val);
                else if (key == "slide_speed")       cfg.gamelist_3dbox_slide_speed = std::stof(val);
                else if (key == "highlight_alpha")   cfg.gamelist_3dbox_highlight_alpha = std::stoi(val);
                else if (key == "show_name")         cfg.gamelist_3dbox_show_name = (val != "0" && val != "false");
                else if (key == "name_y")            cfg.gamelist_3dbox_name_y = std::stoi(val);
                else if (key == "name_color")        cfg.gamelist_3dbox_name_color = parse_color(val);
            }
        } catch (...) {} // Ignore malformed values
    }
    return cfg;
}

// --- Per-theme music track persistence ---
static void save_music_track_for_theme(const std::string& theme, const std::string& filename) {
    std::ofstream f(base_p + "themes/" + theme + "/music_last.txt");
    if (f) f << filename;
}
static std::string load_music_track_for_theme(const std::string& theme) {
    std::ifstream f(base_p + "themes/" + theme + "/music_last.txt");
    std::string s;
    if (f) std::getline(f, s);
    return s;
}
static int resolve_music_track_index(const std::vector<std::string>& tracks, const std::string& filename) {
    if (filename.empty()) return 0;
    for (int i = 0; i < (int)tracks.size(); i++) {
        size_t sl = tracks[i].rfind('/');
        std::string fn = (sl != std::string::npos) ? tracks[i].substr(sl+1) : tracks[i];
        if (fn == filename) return i;
    }
    return 0;
}

static void apply_screen_brightness(int percent) {
    const char* bl_path = "/sys/class/backlight/backlight";
    char max_path[256], br_path[256];
    snprintf(max_path, sizeof(max_path), "%s/max_brightness", bl_path);
    snprintf(br_path,  sizeof(br_path),  "%s/brightness",     bl_path);
    int max_val = 255;
    { std::ifstream mf(max_path); if (mf) mf >> max_val; }
    if (max_val <= 0) max_val = 255;
    int val = percent * max_val / 100;
    if (val < 1) val = 1;
    std::ofstream bf(br_path);
    if (bf) bf << val << "\n";
}

// Reads the CURRENT backlight level as a percentage, so the Static
// screensaver can dim it and restore the exact previous level on dismiss
// (rather than guessing/hardcoding what it was before).
static int read_screen_brightness_percent() {
    const char* bl_path = "/sys/class/backlight/backlight";
    char max_path[256], br_path[256];
    snprintf(max_path, sizeof(max_path), "%s/max_brightness", bl_path);
    snprintf(br_path,  sizeof(br_path),  "%s/brightness",     bl_path);
    int max_val = 255, cur_val = 255;
    { std::ifstream mf(max_path); if (mf) mf >> max_val; }
    { std::ifstream cf(br_path); if (cf) cf >> cur_val; }
    if (max_val <= 0) max_val = 255;
    int pct = (cur_val * 100) / max_val;
    return (pct < 0) ? 0 : (pct > 100 ? 100 : pct);
}

// Static screensaver: the real battery saving comes from dimming the
// backlight and not decoding video/loading images while idle, not from the
// screen content itself (LCD power draw is dominated by the backlight).
static int g_pre_screensaver_brightness_pct = -1;
static void screensaver_enter_static() {
    if (g_pre_screensaver_brightness_pct < 0) g_pre_screensaver_brightness_pct = read_screen_brightness_percent();
    apply_screen_brightness(10);
}
// Blank screensaver: everything black, backlight fully OFF (value 0, which
// apply_screen_brightness() deliberately never writes), power LED kept lit.
// screensaver_exit_static() restores the saved brightness for both modes.
static void screensaver_enter_blank() {
    if (g_pre_screensaver_brightness_pct < 0) g_pre_screensaver_brightness_pct = read_screen_brightness_percent();
#ifndef CROSS_PLATFORM
    { std::ofstream bf("/sys/class/backlight/backlight/brightness"); if (bf) bf << 0 << "\n"; }
    // Power LED: untouched by manage_leds.sh (it only drives the key LEDs), but make
    // sure it is lit - unless the charging blink thread owns it right now.
    if (!led_blink_active.load()) { std::ofstream lf("/sys/class/leds/led_pwr/brightness"); if (lf) lf << 1 << "\n"; }
#endif
}
static void screensaver_exit_static() {
    if (g_pre_screensaver_brightness_pct >= 0) {
        apply_screen_brightness(g_pre_screensaver_brightness_pct);
        g_pre_screensaver_brightness_pct = -1;
    }
}

// Button LEDs: turn them off while the screensaver is showing (another small
// battery saving). In Static mode there's no game to launch, so everything
// goes off; in Video/Screenshot mode, leave A lit if "A launches game" is on
// (it's a live control in that case), otherwise off like Static.
static void screensaver_leds_dim() {
#ifndef CROSS_PLATFORM
    if (screensaver_media_mode >= 2 || !screensaver_launch_on_a)
        system("sh /mnt/sdcard/bin/manage_leds.sh -0 all >/dev/null 2>&1");
    else
        system("sh /mnt/sdcard/bin/manage_leds.sh -0 all -1 A >/dev/null 2>&1");
#endif
}
static void screensaver_leds_restore() {
#ifndef CROSS_PLATFORM
    launcher_leds_profile();
#endif
}

void save_options_settings() {
    std::ofstream f(base_p + "launcher_options.txt");
    if (!f) return;
    f << "theme="               <<  current_theme           << "\n";
    f << "show_wifi="             << (show_wifi             ? 1 : 0) << "\n";
    f << "wifi_radio_on="         << (wifi_radio_on         ? 1 : 0) << "\n";
    f << "show_battery="          << (show_battery          ? 1 : 0) << "\n";
    f << "show_battery_percent="  << (show_battery_percent  ? 1 : 0) << "\n";
    f << "show_clock="            << (show_clock            ? 1 : 0) << "\n";
    f << "show_date="             << (show_date             ? 1 : 0) << "\n";
    f << "show_system_name="      << (show_system_name      ? 1 : 0) << "\n";
    f << "show_help_bar="         << (show_help_bar         ? 1 : 0) << "\n";
    f << "show_system_logo="      << (show_system_logo      ? 1 : 0) << "\n";
    f << "music_enabled="         << (music_enabled         ? 1 : 0) << "\n";
    f << "show_gamelist_names="   << (show_gamelist_names   ? 1 : 0) << "\n";
    f << "show_gamelist_both_names="   << (show_gamelist_both_names   ? 1 : 0) << "\n";
    f << "show_gamesearch_names=" << (show_gamesearch_names ? 1 : 0) << "\n";
    f << "show_gamesearch_both_names=" << (show_gamesearch_both_names ? 1 : 0) << "\n";
    f << "show_favorites_system_name=" << (show_favorites_system_name ? 1 : 0) << "\n";
    f << "favorites_auto_sort="   << (favorites_auto_sort   ? 1 : 0) << "\n";
    f << "music_autoadvance="     << (music_autoadvance     ? 1 : 0) << "\n";
    f << "music_shuffle="         << (music_shuffle         ? 1 : 0) << "\n";
    f << "startup_volume="        << startup_volume        << "\n";
    f << "startup_brightness="    << startup_brightness    << "\n";
    f << "system_sort_order="     << system_sort_order     << "\n";
    f << "show_empty_systems="    << (show_empty_systems   ? 1 : 0) << "\n";
    f << "video_preview_enabled=" << (video_preview_enabled ? 1 : 0) << "\n";
    f << "search_direct_enter="   << (search_direct_enter  ? 1 : 0) << "\n";
    f << "search_direct_launch="  << (search_direct_launch ? 1 : 0) << "\n";
    f << "auto_check_updates="    << (auto_check_updates   ? 1 : 0) << "\n";
    f << "clock_format="          << clock_format          << "\n";
    f << "date_format="           << date_format           << "\n";
    f << "clock_tz_index="        << clock_tz_index        << "\n";
    f << "screensaver_enabled="   << (screensaver_enabled  ? 1 : 0) << "\n";
    f << "screensaver_wait_sec="  << screensaver_wait_sec  << "\n";
    f << "screensaver_video_duration_sec=" << screensaver_video_duration_sec << "\n";
    f << "screensaver_launch_on_a=" << (screensaver_launch_on_a ? 1 : 0) << "\n";
    f << "screensaver_show_info=" << (screensaver_show_info ? 1 : 0) << "\n";
    f << "screensaver_video_sound=" << (screensaver_video_sound ? 1 : 0) << "\n";
    f << "orientation=" << g_orient_pref << "\n";
    f << "screensaver_media_mode=" << screensaver_media_mode << "\n";
    if (home_mode_opt >= 0) f << "home_mode=" << home_mode_opt << "\n";
    for (const auto& n : auto_sort_off_systems) f << "autosort_off:" << n << "=1\n";
    for (const auto& kv : names_per_view)
        f << "names:" << kv.first << "=" << (kv.second == 1 ? "rom" : kv.second == 2 ? "game" : "both") << "\n";
}
void load_options_settings() {
    std::ifstream f(base_p + "launcher_options.txt");
    if (!f) return;
    std::string line;
    names_per_view.clear();
    auto_sort_off_systems.clear();
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if      (line.rfind("theme=",                 0) == 0) { std::string v = line.substr(6); if (!v.empty()) current_theme = v; }
        else if (line.rfind("show_wifi=",             0) == 0) show_wifi             = line.substr(10) != "0";
        else if (line.rfind("wifi_radio_on=",         0) == 0) wifi_radio_on         = line.substr(14) != "0";
        else if (line.rfind("show_battery_percent=",  0) == 0) show_battery_percent  = line.substr(20) != "0";
        else if (line.rfind("show_battery=",          0) == 0) show_battery          = line.substr(13) != "0";
        else if (line.rfind("show_clock=",            0) == 0) show_clock            = line.substr(11) != "0";
        else if (line.rfind("show_date=",             0) == 0) show_date             = line.substr(10) != "0";
        else if (line.rfind("show_system_name=",      0) == 0) show_system_name      = line.substr(17) != "0";
        else if (line.rfind("show_help_bar=",         0) == 0) show_help_bar         = line.substr(14) != "0";
        else if (line.rfind("show_system_logo=",      0) == 0) show_system_logo      = line.substr(16) != "0";
        else if (line.rfind("music_enabled=",         0) == 0) music_enabled         = line.substr(14) != "0";
        else if (line.rfind("show_gamelist_names=",   0) == 0) show_gamelist_names   = line.substr(20) != "0";
        else if (line.rfind("show_gamelist_both_names=",   0) == 0) show_gamelist_both_names   = line.substr(25) != "0";
        else if (line.rfind("show_gamesearch_names=", 0) == 0) show_gamesearch_names = line.substr(22) != "0";
        else if (line.rfind("show_gamesearch_both_names=", 0) == 0) show_gamesearch_both_names = line.substr(27) != "0";
        else if (line.rfind("show_favorites_system_name=", 0) == 0) show_favorites_system_name = line.substr(27) != "0";
        else if (line.rfind("favorites_auto_sort=",   0) == 0) favorites_auto_sort   = line.substr(20) != "0";
        else if (line.rfind("music_autoadvance=",     0) == 0) music_autoadvance     = line.substr(18) != "0";
        else if (line.rfind("music_shuffle=",         0) == 0) music_shuffle         = line.substr(14) != "0";
        else if (line.rfind("startup_volume=",        0) == 0) {
            try { int v = std::stoi(line.substr(15)); startup_volume = (v >= 0 && v <= 100) ? v : -1; } catch (...) {}
        }
        else if (line.rfind("startup_brightness=",    0) == 0) {
            try { int v = std::stoi(line.substr(19)); startup_brightness = (v >= 10 && v <= 100) ? v : -1; } catch (...) {}
        }
        else if (line.rfind("system_sort_order=",     0) == 0) {
            try { int v = std::stoi(line.substr(18)); system_sort_order = (v >= 0 && v <= 2) ? v : 0; } catch (...) {}
        }
        else if (line.rfind("show_empty_systems=",    0) == 0) show_empty_systems    = line.substr(19) != "0";
        else if (line.rfind("video_preview_enabled=", 0) == 0) video_preview_enabled = line.substr(22) != "0";
        else if (line.rfind("search_direct_enter=",   0) == 0) search_direct_enter   = line.substr(20) != "0";
        else if (line.rfind("search_direct_launch=",  0) == 0) search_direct_launch  = line.substr(21) != "0";
        else if (line.rfind("auto_check_updates=",    0) == 0) auto_check_updates    = line.substr(19) != "0";
        else if (line.rfind("clock_format=",          0) == 0) {
            try { int v = std::stoi(line.substr(13)); clock_format   = (v == 0 || v == 1) ? v : 0; } catch (...) {}
        }
        else if (line.rfind("date_format=",           0) == 0) {
            try { int v = std::stoi(line.substr(12)); date_format    = (v == 0 || v == 1) ? v : 0; } catch (...) {}
        }
        else if (line.rfind("clock_tz_index=",        0) == 0) {
            try { int v = std::stoi(line.substr(15)); clock_tz_index = (v >= 0 && v < clock_tz_count) ? v : 0; } catch (...) {}
        }
        else if (line.rfind("screensaver_enabled=",   0) == 0) screensaver_enabled = line.substr(20) != "0";
        else if (line.rfind("screensaver_wait_sec=",  0) == 0) {
            try {
                int v = std::stoi(line.substr(21));
                screensaver_wait_sec = -1;
                for (int i = 0; i < screensaver_wait_n; i++) if (screensaver_wait_vals[i] == v) { screensaver_wait_sec = v; break; }
            } catch (...) {}
        }
        else if (line.rfind("screensaver_video_duration_sec=", 0) == 0) {
            try {
                int v = std::stoi(line.substr(31));
                for (int i = 0; i < screensaver_dur_n; i++) if (screensaver_dur_vals[i] == v) { screensaver_video_duration_sec = v; break; }
            } catch (...) {}
        }
        else if (line.rfind("screensaver_launch_on_a=", 0) == 0) screensaver_launch_on_a = line.substr(24) != "0";
        else if (line.rfind("screensaver_show_info=", 0) == 0) screensaver_show_info = line.substr(22) != "0";
        else if (line.rfind("home_mode=", 0) == 0) {
            try { int v = std::stoi(line.substr(10)); if (v >= 0 && v <= 4) { home_mode_opt = v; home_mode = v; } } catch (...) {}
        }
        else if (line.rfind("screensaver_video_sound=", 0) == 0) screensaver_video_sound = line.substr(24) != "0";
        else if (line.rfind("orientation=", 0) == 0) { int o = atoi(line.substr(12).c_str()); g_orient_pref = (o >= 1 && o <= 2) ? o : 0; }
        else if (line.rfind("screensaver_media_mode=", 0) == 0) {
            try { int v = std::stoi(line.substr(23)); screensaver_media_mode = (v >= 0 && v <= 3) ? v : 0; } catch (...) {}
        }
        else if (line.rfind("autosort_off:", 0) == 0) {   // autosort_off:<system>=1
            size_t eq = line.rfind('=');
            if (eq != std::string::npos && eq > 13 && line.substr(eq + 1) != "0") auto_sort_off_systems.insert(line.substr(13, eq - 13));
        }
        else if (line.rfind("names:", 0) == 0) {       // names:<list key>=rom|game|both (the value never contains '=', the key might)
            size_t eq = line.rfind('=');
            if (eq != std::string::npos && eq > 6) {
                std::string v = line.substr(eq + 1);
                int m = (v == "rom") ? 1 : (v == "game") ? 2 : (v == "both") ? 3 : 0;
                if (m) names_per_view[line.substr(6, eq - 6)] = m;
            }
        }
    }
}

static const char* clock_tz_name(int idx) {
    static const char* const tz[34] = {
        "System",                          // usa il fuso del dispositivo
        "UTC",                             // UTC+0 (niente DST)
        "Pacific/Honolulu",                // UTC-10 (niente DST)
        "America/Anchorage",               // UTC-9/-8
        "America/Los_Angeles",             // UTC-8/-7
        "America/Denver",                  // UTC-7/-6
        "America/Chicago",                 // UTC-6/-5
        "America/New_York",                // UTC-5/-4
        "America/Caracas",                 // UTC-4 (niente DST)
        "America/Sao_Paulo",               // UTC-3/-2
        "Atlantic/Azores",                 // UTC-1/0
        "Europe/London",                   // UTC+0/+1
        "Europe/Rome",                     // UTC+1/+2
        "Europe/Paris",                    // UTC+1/+2
        "Europe/Berlin",                   // UTC+1/+2
        "Europe/Helsinki",                 // UTC+2/+3
        "Africa/Cairo",                    // UTC+2 (niente DST)
        "Europe/Moscow",                   // UTC+3 (niente DST)
        "Asia/Riyadh",                     // UTC+3 (niente DST)
        "Asia/Tehran",                     // UTC+3:30/+4:30
        "Asia/Dubai",                      // UTC+4 (niente DST)
        "Asia/Karachi",                    // UTC+5 (niente DST)
        "Asia/Kolkata",                    // UTC+5:30 (niente DST)
        "Asia/Kathmandu",                  // UTC+5:45 (niente DST)
        "Asia/Dhaka",                      // UTC+6
        "Asia/Yangon",                     // UTC+6:30 (niente DST)
        "Asia/Bangkok",                    // UTC+7 (niente DST)
        "Asia/Shanghai",                   // UTC+8 (niente DST)
        "Asia/Singapore",                  // UTC+8 (niente DST)
        "Asia/Tokyo",                      // UTC+9 (niente DST)
        "Asia/Seoul",                      // UTC+9 (niente DST)
        "Australia/Adelaide",              // UTC+9:30/+10:30
        "Australia/Sydney",                // UTC+10/+11
        "Pacific/Auckland"                 // UTC+12/+13
    };
    if (idx < 0 || idx >= clock_tz_count) return tz[0];
    return tz[idx];
}

// --- SUPERFOLDER HELPERS ---
static void sf_add_to_node(SuperFolderNode& node, const std::vector<std::string>& parts, int depth) {
    if (depth == (int)parts.size() - 1) { node.systems.push_back(parts[depth]); return; }
    for (auto& sf : node.sub_folders) {
        if (sf.name == parts[depth]) { sf_add_to_node(sf, parts, depth + 1); return; }
    }
    node.sub_folders.push_back({parts[depth], {}, {}});
    sf_add_to_node(node.sub_folders.back(), parts, depth + 1);
}

std::string find_file_ignore_case(const std::string& folder, const std::string& filename); // forward declaration
void build_screensaver_pool_async(); // forward declaration
extern std::string gamelist_roms_base; // forward declaration (defined later, used by build_screensaver_pool_async)

void load_superfolders() {
    superfolder_roots.clear();
    systems_in_superfolders.clear();
    std::string sf_path = find_file_ignore_case(base_p, "SuperFolders.txt");
    if (sf_path.empty()) return;
    std::ifstream f(sf_path);
    if (!f) return;
    std::string line;
    int cur = -1;
    while (std::getline(f, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
        while (!line.empty() && line.front() == ' ') line = line.substr(1);
        if (line.empty() || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            superfolder_roots.push_back({line.substr(1, line.size() - 2), {}, {}});
            cur = (int)superfolder_roots.size() - 1;
        } else if (cur >= 0) {
            std::vector<std::string> parts;
            std::stringstream ss(line);
            std::string seg;
            while (std::getline(ss, seg, '/')) {
                while (!seg.empty() && seg.back()  == ' ') seg.pop_back();
                while (!seg.empty() && seg.front() == ' ') seg = seg.substr(1);
                if (!seg.empty()) parts.push_back(seg);
            }
            if (parts.empty()) continue;
            sf_add_to_node(superfolder_roots[cur], parts, 0);
            systems_in_superfolders.insert(parts.back());
        }
    }
}

// Forward decl — implementazione dopo load_systems_desc
std::vector<std::string> systems_custom_order;
static bool compare_systems(const MenuItem& a, const MenuItem& b);

std::vector<MenuItem> items_from_sfnode(const SuperFolderNode& node) {
    std::vector<MenuItem> result;
    for (const auto& sf : node.sub_folders) result.push_back({sf.name, true, true});
    std::vector<std::string> systems = node.systems;
    if (system_sort_order == 2 && !systems_custom_order.empty()) {
        // Custom: ordina secondo systems_custom_order, i non trovati vanno in fondo
        std::vector<std::string> ordered, rest;
        for (const auto& s : systems_custom_order)
            for (const auto& sys : systems)
                if (sys == s) { ordered.push_back(sys); break; }
        for (const auto& sys : systems) {
            bool found = std::find(ordered.begin(), ordered.end(), sys) != ordered.end();
            if (!found) rest.push_back(sys);
        }
        systems = ordered;
        systems.insert(systems.end(), rest.begin(), rest.end());
    } else {
        std::sort(systems.begin(), systems.end(), [](const std::string& a, const std::string& b) {
            MenuItem ma{a,true,false}, mb{b,true,false};
            return compare_systems(ma, mb);
        });
    }
    for (const auto& sys : systems) {
        bool is_col = collections_in_superfolders.count(sys) > 0;
        result.push_back({sys, true, false, is_col});
    }
    return result;
}

const SuperFolderNode* find_sfroot(const std::string& name) {
    for (const auto& sf : superfolder_roots) if (sf.name == name) return &sf;
    return nullptr;
}

const SuperFolderNode* find_sfchild(const SuperFolderNode& node, const std::string& name) {
    for (const auto& sf : node.sub_folders) if (sf.name == name) return &sf;
    return nullptr;
}

// --- HELPERS ---

// Cerca una sottocartella per nome (case-insensitive). Ritorna il path reale o "" se non trovata.
std::string find_subdir_ignore_case(const std::string& parent, const std::string& name) {
    DIR* d = opendir(parent.c_str());
    if (!d) return "";
    std::string low_name = name;
    std::transform(low_name.begin(), low_name.end(), low_name.begin(), ::tolower);
    struct dirent* en;
    while ((en = readdir(d)) != NULL) {
        if (en->d_name[0] == '.' && (en->d_name[1] == '\0' || (en->d_name[1] == '.' && en->d_name[2] == '\0'))) continue;
        std::string low_en = en->d_name;
        std::transform(low_en.begin(), low_en.end(), low_en.begin(), ::tolower);
        if (low_en == low_name) {
            std::string result = parent + "/" + en->d_name;
            closedir(d);
            return result;
        }
    }
    closedir(d);
    return "";
}

SDL_Texture* load_texture(SDL_Renderer* renderer, const std::string& path) {
    if (path.empty() || access(path.c_str(), F_OK) == -1) return NULL;
    SDL_Surface* surface = IMG_Load(path.c_str());
    if (!surface) return NULL;
    SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
    SDL_FreeSurface(surface);
    return texture;
}

// Try loading a texture with .png extension first, then .jpg fallback
SDL_Texture* load_texture_png_jpg(SDL_Renderer* renderer, const std::string& path_no_ext) {
    SDL_Texture* t = load_texture(renderer, path_no_ext + ".png");
    if (!t) t = load_texture(renderer, path_no_ext + ".jpg");
    return t;
}

// Shows <system folder>/loading.png (or .jpg), else the default <base>/loading.jpg (skipped if the system folder has a "noloading" file), as the last frame before an emulator starts: the window stays up
// while a slow core boots, so the image stays on screen until the emulator takes over. It is fitted to the
// logical screen on black, drawn twice (both back buffers) and freed at once, so it costs no memory while the game runs.
static bool g_loading_shown = false;   // the loading image is on screen: blank the display as soon as the game ends
static bool g_loading_native = false;  // the system runs a native GSG game (Atari Recharged, Balls of Steel, TI-99): it draws on the same display, so the launcher must NOT blank its window while the game runs
static void blank_if_loading(SDL_Renderer* renderer) { if (!g_loading_shown) return; for (int i = 0; i < 2; i++) { SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255); SDL_RenderClear(renderer); SDL_RenderPresent(renderer); } }
static void portrait_suspend(SDL_Renderer* r);
static void show_loading_image(SDL_Renderer* renderer, const std::string& sys_dir) {
    portrait_suspend(renderer); // vertical mode: the loading image and the game use the real (landscape) screen
    SDL_Texture* t = load_texture_png_jpg(renderer, sys_dir + "/loading");
    if (!t) t = load_texture_png_jpg(renderer, sys_dir + "/Loading");
    // No loading image of its own: fall back to the default <base>/loading.(png|jpg), unless the system folder
    // contains an empty file named "noloading" (for systems where the loading image causes a black screen).
    if (!t && access((sys_dir + "/noloading").c_str(), F_OK) != 0) t = load_texture_png_jpg(renderer, base_p + "loading");
    if (!t) return;
    { std::string sn = sys_dir.substr(sys_dir.find_last_of('/') == std::string::npos ? 0 : sys_dir.find_last_of('/') + 1); { std::string t2; for (char ch : sn) if (isalnum((unsigned char)ch)) t2 += (char)tolower((unsigned char)ch); sn = t2; }
      g_loading_native = (sn == "atarirecharged" || sn == "ballsofsteel" || sn == "ti99sim" || sn == "ti99"); }
    int w = 0, h = 0, lw = 0, lh = 0; SDL_QueryTexture(t, nullptr, nullptr, &w, &h); SDL_RenderGetLogicalSize(renderer, &lw, &lh); if (lw <= 0 || lh <= 0) { lw = 1024; lh = 600; }
    if (w > 0 && h > 0) {
        float sc = std::min((float)lw / w, (float)lh / h); SDL_Rect dst; dst.w = std::max(1, (int)(w * sc)); dst.h = std::max(1, (int)(h * sc)); dst.x = (lw - dst.w) / 2; dst.y = (lh - dst.h) / 2;
        for (int i = 0; i < 2; i++) { SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255); SDL_RenderClear(renderer); SDL_RenderCopy(renderer, t, nullptr, &dst); SDL_RenderPresent(renderer); }
        g_loading_shown = true;
    }
    SDL_DestroyTexture(t);
}

// Runs the launch command. If the loading image is on screen, the game is started with fork/exec instead of system() and,
// after LOADING_BLANK_AFTER_MS (the game is up by then), the launcher blanks its own window to black while the game is in
// front, so that no stale loading frame is left behind when the game exits.
#define LOADING_BLANK_AFTER_MS 6000
void pads_refresh_cfg_for_launch();
static void run_game_cmd_inner(SDL_Renderer* renderer, const std::string& cmd) {
    pads_refresh_cfg_for_launch(); // player order set in TOOLS > Connected Controllers
    if (!g_loading_shown) { system(cmd.c_str()); return; }
    pid_t pid = fork();
    if (pid < 0) { system(cmd.c_str()); return; }
    if (pid == 0) { execl("/bin/sh", "sh", "-c", cmd.c_str(), (char*)nullptr); _exit(127); }
    Uint32 t0 = SDL_GetTicks(); bool blanked = false;
    for (;;) {
        int st = 0; pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR)) break;
        if (!blanked && !g_loading_native && SDL_GetTicks() - t0 >= LOADING_BLANK_AFTER_MS) { blank_if_loading(renderer); blanked = true; }
        usleep(50000);
    }
}

// The boot script leaves the USB key mode it sets for the game (13 when a GSP joystick is connected) active when the game exits, and in
// that mode the Select button of the GSG and of the wireless gamepads does not work in the launcher. Put back the mode the launcher
// was running with (the one launcher.sh set) as soon as the game is over.
static int read_usb_keymode() { std::ifstream f("/sys/devices/platform/usb_control/key_mode"); int v = -1; if (f) f >> v; return v; }
static void run_game_cmd(SDL_Renderer* renderer, const std::string& cmd) {
    int km_before = read_usb_keymode();
    run_game_cmd_inner(renderer, cmd);
    if (km_before >= 0 && read_usb_keymode() != km_before) { std::ofstream f("/sys/devices/platform/usb_control/key_mode"); if (f) f << km_before << "\n"; }
}

// --- Surface cache helpers (for carousel preloader) ---
// Thread-safe: load and cache a surface. IMG_Load is thread-safe.
// Returns the cached SDL_Surface* (don't free it — owned by the cache).
static SDL_Surface* preload_get_surface(const std::string& path) {
    if (path.empty()) return nullptr;
    {
        std::lock_guard<std::mutex> lk(g_surf_mutex);
        auto it = g_surf_cache.find(path);
        if (it != g_surf_cache.end()) return it->second; // cached (may be nullptr = not found)
    }
    // Load outside lock so we don't block other threads during slow I/O
    SDL_Surface* s = (access(path.c_str(), F_OK) == 0) ? IMG_Load(path.c_str()) : nullptr;
    {
        std::lock_guard<std::mutex> lk(g_surf_mutex);
        auto res = g_surf_cache.emplace(path, s);
        if (!res.second && s) { SDL_FreeSurface(s); s = res.first->second; } // lost race: free duplicate
    }
    return s;
}

// Main-thread only: create texture from cached surface (fast), else fall back to load_texture.
static SDL_Texture* load_texture_cached(SDL_Renderer* renderer, const std::string& path) {
    if (path.empty()) return nullptr;
    SDL_Surface* s = preload_get_surface(path);
    if (s) return SDL_CreateTextureFromSurface(renderer, s);
    return nullptr;
}

static SDL_Texture* load_texture_cached_png_jpg(SDL_Renderer* renderer, const std::string& path_no_ext) {
    SDL_Texture* t = load_texture_cached(renderer, path_no_ext + ".png");
    if (!t) t = load_texture_cached(renderer, path_no_ext + ".jpg");
    return t;
}

// Free all preloaded surfaces. Must be called from main thread after stopping the preload thread.
static void clear_surface_cache() {
    std::lock_guard<std::mutex> lk(g_surf_mutex);
    for (auto& kv : g_surf_cache) SDL_FreeSurface(kv.second);
    g_surf_cache.clear();
}

// Lowercased filename (no extension) of a cache path - every g_surf_cache
// key is "<theme>/<bg|systems|controllers>/<item name>.<ext>", found via a
// case-insensitive search (see find_file_ignore_case), so comparing by this
// basename - instead of trying to rebuild the exact resolved path - is what
// lets trimming recognize an entry as belonging to a given item regardless
// of which of those 3 folders it came from or what case its filename used.
static std::string surf_cache_key_basename(const std::string& path) {
    size_t slash = path.find_last_of('/');
    std::string base = (slash == std::string::npos) ? path : path.substr(slash + 1);
    size_t dot = base.find_last_of('.');
    if (dot != std::string::npos) base = base.substr(0, dot);
    std::transform(base.begin(), base.end(), base.begin(), ::tolower);
    return base;
}

// Names (lowercased) of the items within CAROUSEL_PRELOAD_MARGIN of
// `selected`, wrapping around the list - the window that must stay
// preloaded/cached.
static std::set<std::string> carousel_window_lower_names(const std::vector<MenuItem>& items, int selected) {
    std::set<std::string> names;
    names.insert("default");
    int n = (int)items.size();
    if (n == 0) return names;
    int span = std::min(n, CAROUSEL_PRELOAD_MARGIN * 2 + 1);
    for (int k = 0; k < span; k++) {
        int idx = ((selected - CAROUSEL_PRELOAD_MARGIN + k) % n + n) % n;
        std::string lname = items[idx].name;
        std::transform(lname.begin(), lname.end(), lname.begin(), ::tolower);
        names.insert(lname);
    }
    return names;
}

// Frees every cached surface that doesn't belong to an item within the
// current preload window, so RAM stays bounded to a handful of systems'
// worth of images no matter how many are configured in total. Called on
// every carousel selection change (see update_carousel_textures).
static void trim_surface_cache_to_window(const std::vector<MenuItem>& items, int selected) {
    if (items.empty()) return;
    std::set<std::string> keep = carousel_window_lower_names(items, selected);
    std::lock_guard<std::mutex> lk(g_surf_mutex);
    for (auto it = g_surf_cache.begin(); it != g_surf_cache.end(); ) {
        if (keep.count(surf_cache_key_basename(it->first))) { ++it; continue; }
        if (it->second) SDL_FreeSurface(it->second);
        it = g_surf_cache.erase(it);
    }
}

// Real-system names (excludes virtual entries, same filter as
// preload_sys_names) within the preload window around `selected` - used to
// scope the background preloader's image phase instead of loading every
// configured system's art up front.
static std::vector<std::string> carousel_window_names(const std::vector<MenuItem>& items, int selected) {
    std::vector<std::string> out;
    int n = (int)items.size();
    if (n == 0) return out;
    int span = std::min(n, CAROUSEL_PRELOAD_MARGIN * 2 + 1);
    for (int k = 0; k < span; k++) {
        int idx = ((selected - CAROUSEL_PRELOAD_MARGIN + k) % n + n) % n;
        const MenuItem& it = items[idx];
        if (it.is_superfolder || it.is_collection || it.name == "FAVORITES" || it.name == "LAST PLAYED") continue;
        out.push_back(it.name);
    }
    return out;
}

// Stop and join the preload thread (idempotent).
static void preload_stop_join() {
    g_preload_stop.store(true);
    if (g_preload_th.joinable()) g_preload_th.join();
}

// Load an image from the active theme's images/ folder, fallback to default theme
SDL_Texture* load_theme_image(SDL_Renderer* renderer, const std::string& filename) {
    SDL_Texture* t = load_texture(renderer, img_p + filename);
    if (!t && current_theme != "default")
        t = load_texture(renderer, base_p + "themes/default/images/" + filename);
    return t;
}

std::string find_file_ignore_case(const std::string& folder, const std::string& filename) {
    DIR* dir = opendir(folder.c_str());
    if (!dir) return "";
    std::string target = filename;
    std::transform(target.begin(), target.end(), target.begin(), ::tolower);
    struct dirent* entry;
    while ((entry = readdir(dir)) != NULL) {
        std::string current = entry->d_name;
        if (current == "." || current == "..") continue;
        std::string lower_current = current;
        std::transform(lower_current.begin(), lower_current.end(), lower_current.begin(), ::tolower);
        size_t last_dot = lower_current.find_last_of('.');
        std::string name_no_ext = (last_dot == std::string::npos) ? lower_current : lower_current.substr(0, last_dot);
        if (lower_current == target || name_no_ext == target) {
            std::string res = folder + "/" + current;
            closedir(dir);
            return res;
        }
    }
    closedir(dir);
    return "";
}

// Picture of a folder shown in the game list as its screenshot: <folder>/folder.png (or .jpg/.jpeg, any letter case).
// Returns "" if the folder has none. Only these exact names count (a folder.txt is not an image).
static std::string find_folder_image(const std::string& dir_path) {
    static const char* names[] = { "folder.png", "folder.jpg", "folder.jpeg" };
    for (const char* n : names) {
        std::string f = find_file_ignore_case(dir_path, n);
        if (!f.empty()) return f;
    }
    return "";
}

std::string find_font_path() {
    const std::string font_folder = theme_p() + "fonts";
    std::vector<std::string> candidates = {"font.ttf", "font.otf"};
    for (const auto& candidate : candidates) {
        std::string path = find_file_ignore_case(font_folder, candidate);
        if (!path.empty()) return path;
    }
    DIR* dir = opendir(font_folder.c_str());
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            std::string current = entry->d_name;
            if (current == "." || current == "..") continue;
            std::string lower_current = current;
            std::transform(lower_current.begin(), lower_current.end(), lower_current.begin(), ::tolower);
            if (lower_current.size() > 4 && (lower_current.substr(lower_current.size() - 4) == ".ttf" || lower_current.substr(lower_current.size() - 4) == ".otf")) {
                std::string res = font_folder + "/" + current;
                closedir(dir);
                return res;
            }
        }
        closedir(dir);
    }
    return "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
}

// --- TEXT RENDERING (TTF + bitmap fallback) ---
std::map<int, TTF_Font*> font_cache;
// Font for the tab labels of the menus: size from theme.cfg [menu] tab_font_size (22 by default); falls back to `fallback`.
static TTF_Font* menu_tab_font(const std::string& font_path, TTF_Font* fallback);
SDL_Texture* font_tex = nullptr;
SDL_Texture* tex_star_filled = nullptr;
SDL_Texture* tex_star_empty  = nullptr;
bool ttf_available = false;

#ifdef CROSS_PLATFORM
// On non-Linux: link SDL2_ttf directly, no dlopen needed
bool ttf_init()  { return TTF_Init() == 0; }
void ttf_quit()  { TTF_Quit(); }
TTF_Font* ttf_open_font(const std::string& path, int size) { return TTF_OpenFont(path.c_str(), size); }
void ttf_close_font(TTF_Font* font) { if (font) TTF_CloseFont(font); }
SDL_Surface* ttf_render_text_blended(TTF_Font* font, const std::string& text, SDL_Color color) {
    if (!font || text.empty()) return nullptr;
    return TTF_RenderUTF8_Blended(font, text.c_str(), color);
}
int ttf_size_utf8(TTF_Font* font, const char* text, int* w, int* h) {
    if (!font || !text) return -1;
    return TTF_SizeUTF8(font, text, w, h);
}
#else
using TTF_Init_fn = int (*)();
using TTF_Quit_fn = void (*)();
using TTF_OpenFont_fn = TTF_Font* (*)(const char*, int);
using TTF_CloseFont_fn = void (*)(TTF_Font*);
using TTF_RenderText_Blended_fn = SDL_Surface* (*)(TTF_Font*, const char*, SDL_Color);
using TTF_SizeUTF8_fn = int (*)(TTF_Font*, const char*, int*, int*);
using TTF_FontHeight_fn = int (*)(TTF_Font*);

static void* ttf_lib = nullptr;
static TTF_Init_fn pTTF_Init = nullptr;
static TTF_Quit_fn pTTF_Quit = nullptr;
static TTF_OpenFont_fn pTTF_OpenFont = nullptr;
static TTF_CloseFont_fn pTTF_CloseFont = nullptr;
static TTF_RenderText_Blended_fn pTTF_RenderText_Blended = nullptr;
static TTF_SizeUTF8_fn pTTF_SizeUTF8 = nullptr;
static TTF_FontHeight_fn pTTF_FontHeight = nullptr;

bool load_ttf_library() {
    const char* libs[] = {"libSDL2_ttf-2.0.so.0", "libSDL2_ttf.so", "SDL2_ttf"};
    const std::string local_lib_folder = base_p + "libs/";
    for (const char* lib : libs) {
        std::string local_path = local_lib_folder + lib;
        ttf_lib = dlopen(local_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (ttf_lib) {
            std::cerr << "SDL2_ttf loaded from local libs: " << local_path << "\n";
            break;
        }
    }
    if (!ttf_lib) {
        for (const char* lib : libs) {
            ttf_lib = dlopen(lib, RTLD_NOW | RTLD_LOCAL);
            if (ttf_lib) {
                std::cerr << "SDL2_ttf loaded from system library: " << lib << "\n";
                break;
            }
        }
    }
    if (!ttf_lib) return false;
    pTTF_Init = (TTF_Init_fn)dlsym(ttf_lib, "TTF_Init");
    pTTF_Quit = (TTF_Quit_fn)dlsym(ttf_lib, "TTF_Quit");
    pTTF_OpenFont = (TTF_OpenFont_fn)dlsym(ttf_lib, "TTF_OpenFont");
    pTTF_CloseFont = (TTF_CloseFont_fn)dlsym(ttf_lib, "TTF_CloseFont");
    pTTF_RenderText_Blended = (TTF_RenderText_Blended_fn)dlsym(ttf_lib, "TTF_RenderUTF8_Blended");
    pTTF_SizeUTF8 = (TTF_SizeUTF8_fn)dlsym(ttf_lib, "TTF_SizeUTF8");
    pTTF_FontHeight = (TTF_FontHeight_fn)dlsym(ttf_lib, "TTF_FontHeight");
    if (!pTTF_Init || !pTTF_Quit || !pTTF_OpenFont || !pTTF_CloseFont || !pTTF_RenderText_Blended) {
        dlclose(ttf_lib);
        ttf_lib = nullptr;
        return false;
    }
    return true;
}

bool ttf_init() {
    if (!load_ttf_library()) return false;
    return pTTF_Init() == 0;
}

void ttf_quit() {
    if (!ttf_available || !pTTF_Quit) return;
    pTTF_Quit();
    if (ttf_lib) {
        dlclose(ttf_lib);
        ttf_lib = nullptr;
    }
}

TTF_Font* ttf_open_font(const std::string& path, int size) {
    if (!ttf_available || !pTTF_OpenFont) return nullptr;
    return pTTF_OpenFont(path.c_str(), size);
}

void ttf_close_font(TTF_Font* font) {
    if (!ttf_available || !pTTF_CloseFont || !font) return;
    pTTF_CloseFont(font);
}

SDL_Surface* ttf_render_text_blended(TTF_Font* font, const std::string& text, SDL_Color color) {
    if (!ttf_available || !pTTF_RenderText_Blended || !font || text.empty()) return nullptr;
    return pTTF_RenderText_Blended(font, text.c_str(), color);
}
int ttf_size_utf8(TTF_Font* font, const char* text, int* w, int* h) {
    if (!ttf_available || !pTTF_SizeUTF8 || !font || !text) return -1;
    return pTTF_SizeUTF8(font, text, w, h);
}
#endif // CROSS_PLATFORM

void draw_text_bitmap(SDL_Renderer* renderer, SDL_Texture* font_tex, const std::string& text, int x, int y, int size, SDL_Color color, bool shadow = true) {
    if (!font_tex || text.empty()) return;
    SDL_SetTextureBlendMode(font_tex, SDL_BLENDMODE_BLEND);
    int char_step = size - (size / 8);
    auto draw_pass = [&](int ox, int oy, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
        SDL_SetTextureColorMod(font_tex, r, g, b);
        SDL_SetTextureAlphaMod(font_tex, a);
        for (size_t i = 0; i < text.length(); i++) {
            unsigned char ch = (unsigned char)text[i];
            SDL_Rect src = { (ch % 16) * 16, (ch / 16) * 16, 16, 16 };
            SDL_Rect dst = { x + ox + ((int)i * char_step), y + oy, size, size };
            SDL_RenderCopy(renderer, font_tex, &src, &dst);
        }
    };
    if (shadow && theme_cfg.shadows) draw_pass(theme_cfg.shadow_offset_x, theme_cfg.shadow_offset_y, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b, theme_cfg.shadow_color.a);
    draw_pass(0, 0, color.r, color.g, color.b, color.a);
}

void draw_text(SDL_Renderer* renderer, TTF_Font* font, const std::string& text, int x, int y, int size, SDL_Color color, bool shadow = true) {
    if (ttf_available && font) {
        SDL_Surface* surface = ttf_render_text_blended(font, text, color);
        if (surface) {
            SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
            SDL_FreeSurface(surface);
            if (texture) {
                int text_w, text_h;
                SDL_QueryTexture(texture, NULL, NULL, &text_w, &text_h);
                if (shadow && theme_cfg.shadows) {
                    SDL_SetTextureColorMod(texture, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
                    SDL_SetTextureAlphaMod(texture, theme_cfg.shadow_color.a);
                    SDL_Rect shadow_rect = { x + theme_cfg.shadow_offset_x, y + theme_cfg.shadow_offset_y, text_w, text_h };
                    SDL_RenderCopy(renderer, texture, NULL, &shadow_rect);
                    SDL_SetTextureColorMod(texture, 255, 255, 255);
                    SDL_SetTextureAlphaMod(texture, 255);
                }
                SDL_Rect text_rect = { x, y, text_w, text_h };
                SDL_RenderCopy(renderer, texture, NULL, &text_rect);
                SDL_DestroyTexture(texture);
                return;
            }
        }
    }
    draw_text_bitmap(renderer, font_tex, text, x, y, size, color, shadow);
}

// Cerchio pieno (midpoint)
void draw_filled_circle(SDL_Renderer* renderer, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = (int)sqrt((double)(r * r - dy * dy));
        SDL_RenderDrawLine(renderer, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

// Disegna tasto simulato: cerchio bianco con lettera/icona nera centrata
// Ritorna la larghezza occupata (diametro + spacing)
int draw_button(SDL_Renderer* renderer, TTF_Font* font, const std::string& label, int x, int cy, int radius, SDL_Texture* icon = nullptr) {
    // Button shadow circle
    if (theme_cfg.shadows) {
        SDL_SetRenderDrawColor(renderer, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b, theme_cfg.shadow_color.a);
        draw_filled_circle(renderer, x + radius + theme_cfg.shadow_offset_x, cy + theme_cfg.shadow_offset_y, radius);
    }
    // Cerchio bianco
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    draw_filled_circle(renderer, x + radius, cy, radius);
    // Icona o lettera nera centrata (dimensione ridotta)
    if (icon) {
        int iw = radius * 2 - 8, ih = iw;
        SDL_Rect ir = {x + radius - iw/2, cy - ih/2, iw, ih};
        SDL_RenderCopy(renderer, icon, NULL, &ir);
    } else if (ttf_available) {
        // Usa font più piccolo per le lettere nei cerchi
        TTF_Font* btn_font = nullptr;
        for (auto& fc : font_cache) { if (fc.first <= 16 && fc.second) { btn_font = fc.second; break; } }
        if (!btn_font) btn_font = font;
        SDL_Color black = {0, 0, 0, 255};
        SDL_Surface* surf = ttf_render_text_blended(btn_font, label, black);
        if (surf) {
            SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, surf);
            if (tex) {
                int tw = surf->w, th = surf->h;
                int max_w = radius * 2 - 4;
                if (tw > max_w) {
                    float s = (float)max_w / tw;
                    tw = max_w; th = (int)(th * s);
                }
                SDL_Rect r = {x + radius - tw/2, cy - th/2, tw, th};
                SDL_RenderCopy(renderer, tex, NULL, &r);
                SDL_DestroyTexture(tex);
            }
            SDL_FreeSurface(surf);
        }
    }
    return radius * 2 + 6;
}

// Disegna tasto rettangolare (es. HOME) con ombra, ritorna larghezza occupata
int draw_button_rect(SDL_Renderer* renderer, TTF_Font* font, const std::string& label, int x, int cy, int height) {
    int pad = 6;
    int tw = 0, th = 0;
    SDL_Surface* surf = nullptr;
    if (ttf_available && font) {
        SDL_Color black = {0, 0, 0, 255};
        surf = ttf_render_text_blended(font, label, black);
        if (surf) { tw = surf->w; th = surf->h; }
    }
    int rw = tw + pad * 2, rh = height;
    int ry = cy - rh / 2;
    // Button shadow rectangle
    if (theme_cfg.shadows) {
        SDL_SetRenderDrawColor(renderer, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b, theme_cfg.shadow_color.a);
        SDL_Rect sh = {x + theme_cfg.shadow_offset_x, ry + theme_cfg.shadow_offset_y, rw, rh};
        SDL_RenderFillRect(renderer, &sh);
    }
    // Rettangolo bianco
    SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
    SDL_Rect rc = {x, ry, rw, rh};
    SDL_RenderFillRect(renderer, &rc);
    // Testo nero centrato
    if (surf) {
        SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, surf);
        if (tex) {
            SDL_Rect tr = {x + pad, cy - th / 2, tw, th};
            SDL_RenderCopy(renderer, tex, NULL, &tr);
            SDL_DestroyTexture(tex);
        }
        SDL_FreeSurface(surf);
    }
    return rw + 6;
}

// Disegna testo help con ombra, ritorna larghezza
int draw_help_label(SDL_Renderer* renderer, TTF_Font* font, const std::string& text, int x, int cy) {
    if (!ttf_available || !font) return 0;
    SDL_Color white = {255, 255, 255, 255};
    SDL_Surface* surf = ttf_render_text_blended(font, text, white);
    if (!surf) return 0;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, surf);
    int tw = surf->w, th = surf->h;
    SDL_FreeSurface(surf);
    if (!tex) return 0;
    int ty = cy - th / 2;
    // Shadow
    if (theme_cfg.shadows) {
        SDL_SetTextureColorMod(tex, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b); SDL_SetTextureAlphaMod(tex, theme_cfg.shadow_color.a);
        SDL_Rect sr = {x + theme_cfg.shadow_offset_x, ty + theme_cfg.shadow_offset_y, tw, th}; SDL_RenderCopy(renderer, tex, NULL, &sr);
    }
    // Text
    SDL_SetTextureColorMod(tex, 255, 255, 255); SDL_SetTextureAlphaMod(tex, 255);
    SDL_Rect tr = {x, ty, tw, th}; SDL_RenderCopy(renderer, tex, NULL, &tr);
    SDL_DestroyTexture(tex);
    return tw + 4;
}

void draw_text_scissored(SDL_Renderer* renderer, TTF_Font* font, const std::string& text, int x, int y, int size, int max_w, int offset, SDL_Color color) {
    SDL_Rect clip = { x, y - 5, max_w, size + 15 };
    SDL_RenderSetClipRect(renderer, &clip);
    draw_text(renderer, font, text, x - offset, y, size, color, true);
    SDL_RenderSetClipRect(renderer, NULL);
}


// --- THEME SELECTOR ---
// Forward declaration
void update_carousel_textures(SDL_Renderer* renderer, const std::vector<MenuItem>& items, int selected,
                              SDL_Texture** bg_cur, SDL_Texture** dev_cur, SDL_Texture** dev_prev, SDL_Texture** dev_next,
                              SDL_Texture** ctrl_cur = nullptr);
// Scansiona base_p/themes/ e ritorna la lista di cartelle tema (esclude file)
std::vector<std::string> scan_themes() {
    std::vector<std::string> themes;
    std::string theme_dir = base_p + "themes";
    DIR* d = opendir(theme_dir.c_str());
    if (!d) return themes;
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        if (e->d_type == DT_DIR) {
            if (name.size() > 2 && name.compare(name.size() - 2, 2, "_V") == 0 && launcher_dir_exists(theme_dir + "/" + name.substr(0, name.size() - 2))) continue; // vertical version of another theme: not listed
            themes.push_back(name);
        }
    }
    closedir(d);
    std::sort(themes.begin(), themes.end());
    return themes;
}

// Forward declaration (defined after show_theme_selector)
void load_systems_desc();
std::string get_system_fullname(const std::string& sys_name);
// Forward declarations for the SD card update system (defined after show_sort_filter_menu)
void run_update_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex, bool silent_if_none, int retries = 1, int retry_delay_ms = 0);
void run_mame_hotkey_patch_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
void run_view_user_guide_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
void run_joypads_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
void run_file_manager_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
void run_restore_backup_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
void run_wifi_toggle_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
void run_wifi_network_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
void run_retroachievements_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex);
static bool sys_wifi_is_on();
static std::string sys_wifi_current_ssid();
static std::string retroarch_get_cfg_value(const std::string& key);

// Forward declarations for audio (defined later in the file)
extern SoundSample s_click, s_enter, s_back, s_fav;
void play_sound(SoundSample& s);

// Forward declarations for background music functions (defined later)
extern std::vector<std::string> music_tracks;
extern int music_track_index;
void stop_music();
void start_music(const std::string& path);

static TTF_Font* menu_tab_font(const std::string& font_path, TTF_Font* fallback) {
    int sz = theme_cfg.menu_tab_font_size;
    if (font_cache.find(sz) == font_cache.end()) font_cache[sz] = ttf_open_font(font_path, sz);
    TTF_Font* f = font_cache.count(sz) ? font_cache[sz] : nullptr;
    return f ? f : fallback;
}

// Apre la finestra di selezione tema.
// Tasti: su/giù scorrono, A applica, B/SELECT annulla.
// Ritorna true se il tema è stato cambiato.
bool show_theme_selector(SDL_Renderer* renderer, const std::string& font_path,
                         SDL_Texture** bg_cur, SDL_Texture** dev_cur,
                         SDL_Texture** dev_prev, SDL_Texture** dev_next,
                         SDL_Texture** list_bg_tex,
                         SDL_Texture** ctrl_cur,
                         const std::vector<MenuItem>& carousel_items, int carousel_sel,
                         bool* out_refresh_systems = nullptr) {
    std::vector<std::string> themes = scan_themes();
    if (themes.empty()) return false;

    // Ottieni/crea i font necessari (usa font_cache globale)
    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    if (font_cache.find(22) == font_cache.end()) font_cache[22] = ttf_open_font(font_path, 22);
    if (font_cache.find(24) == font_cache.end()) font_cache[24] = ttf_open_font(font_path, 24);
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;
    TTF_Font* f22 = font_cache.count(22) ? font_cache[22] : nullptr;

    int tab = 0; // 0 = TEMA, 1 = DISPLAY, 2 = OPTIONS, 3 = SYSTEM, 4 = TOOLS, 5 = INFO
    int tools_sel = 0;
    const int tools_count = 7; // "Check for Updates", "Download Mame Hotkey Patch", "Refresh System List", "View User Guide", "File Manager", "Connected Controllers", "Restore Custom Settings from Backup"

    // Posizione del tema corrente nella lista
    int sel = 0;
    for (int i = 0; i < (int)themes.size(); i++) {
        if (themes[i] == current_theme) { sel = i; break; }
    }

    // Voci tab DISPLAY
    struct DispItem { const char* label; bool* flag; };
    DispItem disp_items[] = {
        {"Show WiFi icon",              &show_wifi},
        {"Show battery icon",           &show_battery},
        {"Show battery %",              &show_battery_percent},
        {"Show time",                   &show_clock},
        {"Show date",                   &show_date},
        {"Show system name (carousel)", &show_system_name},
        {"Show help bar",               &show_help_bar},
        {"Show system logo (list)",     &show_system_logo},
        {"Screensaver enabled",         &screensaver_enabled},
    };
    const int disp_count = 14; // 9 bool + 3 cycle (clock format, date format, timezone) + 2 cycle (screensaver wait, screensaver video duration)
    int disp_sel = 0, disp_scroll = 0;

    // Voci tab OPTIONS
    // Item 0-2: bool toggle; item 3: startup volume (int, -1=OFF)
    struct OptItem { const char* label; bool* flag; };
    OptItem opt_items[] = {
        {"Show game names (list)",   &show_gamelist_names},
        {"Show ROM+game name (list)",   &show_gamelist_both_names},
        {"Show game names (search)", &show_gamesearch_names},
        {"Show ROM+game name (search)", &show_gamesearch_both_names},
        {"Show system in favorites", &show_favorites_system_name},
        {"Music in carousel",        &music_enabled},
        {"Music auto-advance",       &music_autoadvance},
        {"Music shuffle",            &music_shuffle},
        {"Video preview",            &video_preview_enabled},
        {"Search: open system",      &search_direct_enter},
        {"Search: launch game",      &search_direct_launch},
        {"Screensaver: A launches game", &screensaver_launch_on_a},
        {"Screensaver: show game info", &screensaver_show_info},
        {"Screensaver: video sound", &screensaver_video_sound},
    };
    const int opt_bool_count = 14;
    const int opt_count = 18; // 14 bool + 1 int (screensaver media mode) + 1 int (sort order) + 1 bool (empty systems) + 1 int (HOME button). Startup volume, Screen brightness and Auto-check for updates moved to SYSTEM.
    int opt_sel = 0, opt_scroll = 0;
    const int max_menu_visible = 10; // max righe visibili in ogni tab (DISPLAY, OPTIONS)

    // --- TAB SYSTEM: WiFi radio toggle + current network status/actions ---
    // Unlike the DISPLAY/OPTIONS rows above, these don't flip a stored
    // preference bool - "WiFi" runs real start/stop commands against the
    // live radio, and "Network" opens the scan/connect flow, so they're
    // handled as plain indexed actions rather than an OptItem[] array.
    // "IP Address" (index 2 in the render layout, see sys_visual_row below)
    // is a read-only info row, NOT part of sys_sel/sys_count - it's skipped
    // entirely by navigation, same as it was when it lived alone below the
    // selectable rows.
    int sys_sel = 0, sys_scroll = 0;
    const int sys_count = 6; // 0: WiFi on/off, 1: Network, 2: Startup volume, 3: Screen brightness, 4: Auto-check for updates, 5: RetroAchievements
    Uint32 sys_wifi_next_refresh = 0;
    bool sys_wifi_on_cached = false;
    std::string sys_wifi_ssid_cached;
    std::string sys_ra_username_cached;

    SDL_Texture* preview_tex = nullptr;
    std::string preview_theme = "";
    auto load_preview = [&](const std::string& t) {
        if (t == preview_theme) return;
        preview_theme = t;
        if (preview_tex) { SDL_DestroyTexture(preview_tex); preview_tex = nullptr; }
        preview_tex = load_texture_png_jpg(renderer, base_p + "themes/" + t + "/bg/default");
    };
    load_preview(themes[sel]);

    // --- INFO TAB: system information ---
    struct SysInfo {
        std::string ip, ssid, sd_free, sd_total,
                    battery_level, battery_status, ram_free, uptime,
                    sd_card_version;
    };
    SysInfo sysinfo;
    Uint32 sysinfo_next_refresh = 0;

    auto refresh_sysinfo = [&]() {
        sysinfo_next_refresh = SDL_GetTicks() + 5000;
        auto trim = [](std::string s) -> std::string {
            while (!s.empty() && (s.back()=='\n'||s.back()=='\r'||s.back()==' ')) s.pop_back();
            return s;
        };
        auto rdfile = [&](const char* p) -> std::string {
            FILE* f = fopen(p, "r"); if (!f) return "";
            char buf[256] = {}; fgets(buf, sizeof(buf), f); fclose(f);
            return trim(std::string(buf));
        };
        auto rdcmd = [&](const char* cmd) -> std::string {
            FILE* f = popen(cmd, "r"); if (!f) return "";
            char buf[256] = {}; fgets(buf, sizeof(buf), f); pclose(f);
            return trim(std::string(buf));
        };
#ifndef CROSS_PLATFORM
        sysinfo.ip   = rdcmd("ip route get 1 2>/dev/null | awk '{for(i=1;i<NF;i++) if($i==\"src\") print $(i+1)}' | head -1");
        sysinfo.ssid = rdcmd("iwgetid wlan0 -r 2>/dev/null");
        struct statvfs sv;
        if (statvfs("/sdcard", &sv) == 0) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.1f GB", (double)sv.f_blocks * sv.f_frsize / 1e9);
            sysinfo.sd_total = buf;
            snprintf(buf, sizeof(buf), "%.1f GB", (double)sv.f_bavail * sv.f_frsize / 1e9);
            sysinfo.sd_free = buf;
        } else { sysinfo.sd_total = "N/A"; sysinfo.sd_free = "N/A"; }
        sysinfo.battery_level  = rdfile("/sys/class/power_supply/battery/capacity");
        if (!sysinfo.battery_level.empty()) sysinfo.battery_level += "%"; else sysinfo.battery_level = "N/A";
        sysinfo.battery_status = rdfile("/sys/class/power_supply/battery/status");
        if (sysinfo.battery_status.empty()) sysinfo.battery_status = "N/A";
        FILE* mf = fopen("/proc/meminfo", "r");
        if (mf) {
            long long tot = 0, avail = 0; char line[128];
            while (fgets(line, sizeof(line), mf)) {
                long long v = 0;
                if (sscanf(line, "MemTotal: %lld kB", &v)==1) tot=v;
                else if (sscanf(line, "MemAvailable: %lld kB", &v)==1) avail=v;
            }
            fclose(mf);
            char buf[64]; snprintf(buf, sizeof(buf), "%lld MB / %lld MB", avail/1024, tot/1024);
            sysinfo.ram_free = buf;
        } else sysinfo.ram_free = "N/A";
        FILE* uf = fopen("/proc/uptime", "r");
        if (uf) {
            double up = 0; fscanf(uf, "%lf", &up); fclose(uf);
            int h=(int)(up/3600), m=(int)((up-h*3600)/60);
            char buf[32]; snprintf(buf, sizeof(buf), "%dh %02dm", h, m);
            sysinfo.uptime = buf;
        } else sysinfo.uptime = "N/A";
        sysinfo.sd_card_version = rdfile("/mnt/sdcard/sd_card_version");
        if (sysinfo.sd_card_version.empty()) sysinfo.sd_card_version = "N/A";
#else
        sysinfo.ip              = "192.168.1.100";
        sysinfo.ssid            = "MyWiFi";
        sysinfo.sd_total        = "32.0 GB";
        sysinfo.sd_free         = "18.5 GB";
        sysinfo.battery_level   = "75%";
        sysinfo.battery_status  = "Discharging";
        sysinfo.ram_free        = "256 MB / 512 MB";
        sysinfo.uptime          = "1h 23m";
        sysinfo.sd_card_version = "1.0.0";
#endif
    };
    refresh_sysinfo();

    bool changed = false;
    bool open = true;
    SDL_Event ev;
    Uint32 next_input = SDL_GetTicks() + 200;

    // Auto-grow the menu box width so every tab label fits with at least
    // 10px of padding on each side, regardless of theme/font. Computed once
    // (not per-frame) and never shrinks below the theme's configured width.
    int menu_box_w_adaptive = theme_cfg.menu_box_w;
    {
        static const char* tab_labels_measure[] = {"THEME", "DISPLAY", "OPTIONS", "SYSTEM", "TOOLS", "INFO"};
        const int n_tabs_measure = 6;
        int max_label_w = 0;
        TTF_Font* f_tab_m = menu_tab_font(font_path, f22);
        if (f_tab_m) {
            for (int ti = 0; ti < n_tabs_measure; ti++) {
                int tw = 0, th = 0;
                if (ttf_size_utf8(f_tab_m, tab_labels_measure[ti], &tw, &th) == 0)
                    max_label_w = std::max(max_label_w, tw);
            }
        }
        if (max_label_w > 0) {
            int min_tab_w = max_label_w + 20; // 10px padding left + 10px right
            int min_box_w = min_tab_w * n_tabs_measure;
            menu_box_w_adaptive = std::max(menu_box_w_adaptive, min_box_w);
        }
        int win_w0 = 0, win_h0 = 0;
        SDL_RenderGetLogicalSize(renderer, &win_w0, &win_h0);
        if (win_w0 <= 0 || win_h0 <= 0) SDL_GetRendererOutputSize(renderer, &win_w0, &win_h0);
        if (win_w0 > 0) menu_box_w_adaptive = std::min(menu_box_w_adaptive, win_w0 - 40);
    }

    while (open) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_JOYDEVICEADDED) {
                SDL_JoystickOpen(ev.jdevice.which);
            }
            if (ev.type == SDL_JOYBUTTONDOWN) {
                if (SDL_GetTicks() < next_input) continue;
                int btn = ev.jbutton.button;
                // L1 (btn 2) → prev tab,  R1 (btn 5) → next tab
                if (btn == 2) { tab = (tab + 5) % 6; play_sound(s_click); next_input = SDL_GetTicks() + 200; }
                else if (btn == 5) { tab = (tab + 1) % 6; play_sound(s_click); next_input = SDL_GetTicks() + 200; }
                else if (tab == 0) {
                    if (btn == 29 || btn == 30) {
                        sel = (sel - 1 + (int)themes.size()) % (int)themes.size();
                        load_preview(themes[sel]);
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 32 || btn == 31) {
                        sel = (sel + 1) % (int)themes.size();
                        load_preview(themes[sel]);
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 1) { // A: applica tema
                        play_sound(s_enter);
                        current_theme = themes[sel];
                        portrait_apply(renderer); // vertical mode follows the new theme (it only applies if it has a _V version)
                        launcher_leds_profile();  // key 8 LED on only if the new theme has a _V version
                        save_options_settings();
                        img_p = theme_p() + "images/"; // Update image path to new theme
                        theme_cfg = load_theme_config(theme_p() + "theme.cfg"); // Reload layout config for new theme
                        load_systems_desc(); // Reload system descriptions for new theme
                        if (*list_bg_tex) { SDL_DestroyTexture(*list_bg_tex); *list_bg_tex = nullptr; }
                        *list_bg_tex = load_texture_png_jpg(renderer, theme_p() + "bg/list_bg");
                        if (tex_star_filled) { SDL_DestroyTexture(tex_star_filled); tex_star_filled = nullptr; }
                        if (tex_star_empty)  { SDL_DestroyTexture(tex_star_empty);  tex_star_empty  = nullptr; }
                        tex_star_filled = load_theme_image(renderer, "star_filled.png");
                        tex_star_empty  = load_theme_image(renderer, "star_empty.png");
                        update_carousel_textures(renderer, carousel_items, carousel_sel,
                                                 bg_cur, dev_cur, dev_prev, dev_next, ctrl_cur);
                        changed = true;
                        open = false;
                    } else if (btn == 3 || btn == 6) { play_sound(s_back); open = false; }
                } else if (tab == 1) { // tab == 1: DISPLAY
                    if (btn == 29 || btn == 30) {
                        disp_sel = (disp_sel - 1 + disp_count) % disp_count;
                        if (disp_sel < disp_scroll) disp_scroll = disp_sel;
                        if (disp_sel >= disp_scroll + max_menu_visible) disp_scroll = disp_sel - max_menu_visible + 1;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 32 || btn == 31) {
                        disp_sel = (disp_sel + 1) % disp_count;
                        if (disp_sel < disp_scroll) disp_scroll = 0; // wrap around: torna in cima
                        if (disp_sel >= disp_scroll + max_menu_visible) disp_scroll = disp_sel - max_menu_visible + 1;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 1 || ((disp_sel == 4 || disp_sel == 5 || disp_sel == 6 || disp_sel == 12 || disp_sel == 13) && btn == 31)) { // A o RIGHT sui cycle items
                        if (disp_sel == 4) {
                            clock_format = (clock_format + 1) % 2;
                        } else if (disp_sel == 5) {
                            date_format = (date_format + 1) % 2;
                        } else if (disp_sel == 6) {
                            clock_tz_index = (clock_tz_index + 1) % clock_tz_count;
                        } else if (disp_sel == 12) {
                            screensaver_wait_sec = screensaver_cycle_val(screensaver_wait_vals, screensaver_wait_n, screensaver_wait_sec, 1);
                        } else if (disp_sel == 13) {
                            screensaver_video_duration_sec = screensaver_cycle_val(screensaver_dur_vals, screensaver_dur_n, screensaver_video_duration_sec, 1);
                        } else {
                            bool* flag = (disp_sel < 4) ? disp_items[disp_sel].flag : disp_items[disp_sel - 3].flag;
                            *flag = !*flag;
                            // Appena abilitato: avvia subito la scansione dei video in
                            // background (altrimenti il pool resterebbe vuoto fino al
                            // prossimo riavvio del launcher).
                            if (flag == &screensaver_enabled && screensaver_enabled && screensaver_media_mode < 2) build_screensaver_pool_async();
                        }
                        play_sound(s_click);
                        save_options_settings();
                        next_input = SDL_GetTicks() + 200;
                    } else if ((disp_sel == 4 || disp_sel == 5 || disp_sel == 6 || disp_sel == 12 || disp_sel == 13) && btn == 28) { // LEFT sui cycle items: cicla indietro
                        if (disp_sel == 4) {
                            clock_format = (clock_format + 1) % 2;
                        } else if (disp_sel == 5) {
                            date_format = (date_format + 1) % 2;
                        } else if (disp_sel == 6) {
                            clock_tz_index = (clock_tz_index - 1 + clock_tz_count) % clock_tz_count;
                        } else if (disp_sel == 12) {
                            screensaver_wait_sec = screensaver_cycle_val(screensaver_wait_vals, screensaver_wait_n, screensaver_wait_sec, -1);
                        } else if (disp_sel == 13) {
                            screensaver_video_duration_sec = screensaver_cycle_val(screensaver_dur_vals, screensaver_dur_n, screensaver_video_duration_sec, -1);
                        }
                        play_sound(s_click);
                        save_options_settings();
                        next_input = SDL_GetTicks() + 200;
                    } else if (btn == 3 || btn == 6) { play_sound(s_back); open = false; }
                } else if (tab == 2) { // OPTIONS
                    if (btn == 29 || btn == 30) {
                        opt_sel = (opt_sel - 1 + opt_count) % opt_count;
                        if (opt_sel < opt_scroll) opt_scroll = opt_sel;
                        if (opt_sel >= opt_scroll + max_menu_visible) opt_scroll = opt_sel - max_menu_visible + 1;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 32 || btn == 31) {
                        opt_sel = (opt_sel + 1) % opt_count;
                        if (opt_sel < opt_scroll) opt_scroll = 0; // wrap around: torna in cima
                        if (opt_sel >= opt_scroll + max_menu_visible) opt_scroll = opt_sel - max_menu_visible + 1;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 1) { // A: toggle/cycle
                        if (opt_sel < opt_bool_count) {
                            *opt_items[opt_sel].flag = !*opt_items[opt_sel].flag;
                            if (opt_items[opt_sel].flag == &music_enabled) {
                                if (music_enabled && !music_tracks.empty())
                                    start_music(music_tracks[music_track_index]);
                                else
                                    stop_music();
                            }
                        } else if (opt_sel == opt_bool_count) { // screensaver_media_mode: cycle Video->Screenshot->Static->Blank, re-scan in background (not needed for Static/Blank)
                            screensaver_media_mode = (screensaver_media_mode + 1) % 4;
                            if (screensaver_pool_wanted()) build_screensaver_pool_async();
                        } else if (opt_sel == opt_bool_count + 1) { // system_sort_order: cycle 0→1→2→0
                            system_sort_order = (system_sort_order + 1) % 3;
                            changed = true;
                            open = false;
                        } else if (opt_sel == opt_bool_count + 2) { // display empty systems: toggle + rebuild carousel
                            show_empty_systems = !show_empty_systems;
                            changed = true;
                            open = false;
                        } else { // HOME button function: 0 Disabled, 1 Exit, 2 Back, 3 Favorites, 4 Screensaver
                            home_mode = (home_mode + 1) % 5;
                            home_mode_opt = home_mode;
                            if (home_mode == 4 && screensaver_pool_wanted()) build_screensaver_pool_async();
                        }
                        play_sound(s_click);
                        save_options_settings();
                        next_input = SDL_GetTicks() + 200;
                    } else if (btn == 3 || btn == 6) { play_sound(s_back); open = false; }
                } else if (tab == 3) { // SYSTEM
                    if (btn == 29 || btn == 30) {
                        sys_sel = (sys_sel - 1 + sys_count) % sys_count;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 32 || btn == 31) {
                        sys_sel = (sys_sel + 1) % sys_count;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 1) { // A
                        play_sound(s_enter);
                        if (sys_sel == 0) {
                            run_wifi_toggle_flow(renderer, font_path, *bg_cur);
                            sys_wifi_next_refresh = 0; // force an immediate status re-read next frame
                        } else if (sys_sel == 1) {
                            run_wifi_network_flow(renderer, font_path, *bg_cur);
                            sys_wifi_next_refresh = 0;
                        } else if (sys_sel == 2) { // startup_volume: cycle OFF→5→10→...→100→OFF
                            if (startup_volume < 0) startup_volume = 5;
                            else if (startup_volume >= 100) startup_volume = -1;
                            else startup_volume += 5;
                            save_options_settings();
                        } else if (sys_sel == 3) { // startup_brightness: cycle OFF→10→20→...→100→OFF
                            if (startup_brightness < 0) startup_brightness = 10;
                            else if (startup_brightness >= 100) startup_brightness = -1;
                            else startup_brightness += 10;
                            if (startup_brightness > 0) apply_screen_brightness(startup_brightness);
                            save_options_settings();
                        } else if (sys_sel == 4) { // auto-check for updates: simple toggle, no carousel rebuild needed
                            auto_check_updates = !auto_check_updates;
                            save_options_settings();
                        } else { // RetroAchievements: username + password
                            run_retroachievements_flow(renderer, font_path, *bg_cur);
                        }
                        next_input = SDL_GetTicks() + 300;
                    } else if (btn == 3 || btn == 6) { play_sound(s_back); open = false; }
                } else if (tab == 4) { // TOOLS
                    if (btn == 29 || btn == 30) {
                        tools_sel = (tools_sel - 1 + tools_count) % tools_count;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 32 || btn == 31) {
                        tools_sel = (tools_sel + 1) % tools_count;
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    } else if (btn == 1) { // A: run selected tool
                        play_sound(s_enter);
                        if (tools_sel == 0)
                            run_update_flow(renderer, font_path, *bg_cur, false);
                        else if (tools_sel == 1)
                            run_mame_hotkey_patch_flow(renderer, font_path, *bg_cur);
                        else if (tools_sel == 2) { // Refresh System List: rescan roms folder, close menu, caller rebuilds carousel
                            if (out_refresh_systems) *out_refresh_systems = true;
                            open = false;
                        } else if (tools_sel == 3)
                            run_view_user_guide_flow(renderer, font_path, *bg_cur);
                        else if (tools_sel == 4)
                            run_file_manager_flow(renderer, font_path, *bg_cur);
                        else if (tools_sel == 5)
                            run_joypads_flow(renderer, font_path, *bg_cur);
                        else
                            run_restore_backup_flow(renderer, font_path, *bg_cur);
                        next_input = SDL_GetTicks() + 300;
                    } else if (btn == 3 || btn == 6) { play_sound(s_back); open = false; }
                } else { // tab == 5: INFO (read-only)
                    if (btn == 3 || btn == 6) { play_sound(s_back); open = false; }
                }
            }
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE) open = false;
#ifdef NATIVE_BASE_PATH
            if (ev.type == SDL_KEYDOWN) {
                int vbtn = -1;
                switch (ev.key.keysym.sym) {
                    case SDLK_UP:     vbtn = 29; break;
                    case SDLK_DOWN:   vbtn = 32; break;
                    case SDLK_LEFT:   vbtn = 30; break;
                    case SDLK_RIGHT:  vbtn = 31; break;
                    case SDLK_a:
                    case SDLK_RETURN: vbtn = 1;  break;
                    case SDLK_b:      vbtn = 3;  break;
                    case SDLK_l:      vbtn = 2;  break;
                    case SDLK_r:      vbtn = 5;  break;
                    default: break;
                }
                if (vbtn >= 0 && SDL_GetTicks() >= next_input) {
                    SDL_Event fake;
                    SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN;
                    fake.jbutton.button = (Uint8)vbtn;
                    SDL_PushEvent(&fake);
                }
            }
#endif
        }

        // Central box
        int bw = menu_box_w_adaptive, bh = theme_cfg.menu_box_h;
        int win_w = 0, win_h = 0;
        SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
        if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

        // Redraw carousel background before overlay (so transparent overlay works correctly)
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (*bg_cur) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, *bg_cur, NULL, &bgr); }

        // Dark overlay
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
        SDL_RenderFillRect(renderer, NULL);

        int bx = (win_w - bw) / 2, by = (win_h - bh) / 2;
        SDL_Rect box = {bx, by, bw, bh};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g, theme_cfg.menu_box_bg.b, theme_cfg.menu_box_bg.a);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g, theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawRect(renderer, &box);

        // --- TAB BAR ---
        int tab_h = theme_cfg.menu_tab_h;
        int tab_w = bw / 6;
        const char* tab_labels[] = {"THEME", "DISPLAY", "OPTIONS", "SYSTEM", "TOOLS", "INFO"};
        for (int ti = 0; ti < 6; ti++) {
            SDL_Rect tr = {bx + ti * tab_w, by, tab_w, tab_h};
            if (ti == tab) SDL_SetRenderDrawColor(renderer, theme_cfg.menu_tab_active_bg.r,   theme_cfg.menu_tab_active_bg.g,   theme_cfg.menu_tab_active_bg.b,   theme_cfg.menu_tab_active_bg.a);
            else           SDL_SetRenderDrawColor(renderer, theme_cfg.menu_tab_inactive_bg.r, theme_cfg.menu_tab_inactive_bg.g, theme_cfg.menu_tab_inactive_bg.b, theme_cfg.menu_tab_inactive_bg.a);
            SDL_RenderFillRect(renderer, &tr);
            SDL_SetRenderDrawColor(renderer, theme_cfg.menu_tab_border.r, theme_cfg.menu_tab_border.g, theme_cfg.menu_tab_border.b, theme_cfg.menu_tab_border.a);
            SDL_RenderDrawRect(renderer, &tr);
            TTF_Font* f_tab = menu_tab_font(font_path, f22);
            if (f_tab) {
                SDL_Color tc = (ti == tab) ? theme_cfg.menu_tab_label_active : theme_cfg.menu_tab_label_normal;
                SDL_Surface* s = ttf_render_text_blended(f_tab, tab_labels[ti], tc);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tlr = {bx + ti*tab_w + tab_w/2 - s->w/2, by + tab_h/2 - s->h/2, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tlr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        }

        int cont_y = by + tab_h; // area contenuto sotto il tab bar

        if (tab == 0) {
            // --- TAB TEMA ---
            SDL_Rect pr = {bx + 10, cont_y + 8, bw - 20, theme_cfg.menu_preview_h};
            if (preview_tex) {
                SDL_RenderCopy(renderer, preview_tex, NULL, &pr);
            } else {
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_preview_bg.r, theme_cfg.menu_preview_bg.g, theme_cfg.menu_preview_bg.b, theme_cfg.menu_preview_bg.a);
                SDL_RenderFillRect(renderer, &pr);
            }
            SDL_SetRenderDrawColor(renderer, theme_cfg.menu_preview_border.r, theme_cfg.menu_preview_border.g, theme_cfg.menu_preview_border.b, theme_cfg.menu_preview_border.a);
            SDL_RenderDrawRect(renderer, &pr);

            int list_y = cont_y + theme_cfg.menu_preview_h + 9;
            int row_h = theme_cfg.menu_list_row_h;
            int visible = (bh - tab_h - theme_cfg.menu_preview_h - 24) / row_h;
            int scroll_t = std::max(0, sel - visible / 2);
            scroll_t = std::min(scroll_t, std::max(0, (int)themes.size() - visible));

            for (int i = scroll_t; i < std::min(scroll_t + visible, (int)themes.size()); i++) {
                int ry = list_y + (i - scroll_t) * row_h;
                if (i == sel) {
                    SDL_Rect hl = {bx + 8, ry - 2, bw - 16, row_h};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hl);
                }
                std::string label = (themes[i] == current_theme) ? ("* " + themes[i]) : themes[i];
                SDL_Color col = (i == sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, label, col);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            SDL_Rect tlr = {bx + 20, ry + 4, s->w, s->h};
                            SDL_RenderCopy(renderer, t, NULL, &tlr);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
            }

            // Scrollbar verticale destra (visibile solo se ci sono più temi del visibile)
            if ((int)themes.size() > visible) {
                int sb_w = 5, sb_x = bx + bw - sb_w - 5;
                int sb_y = list_y, sb_h = visible * row_h;
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, 80);
                SDL_Rect sb_track = {sb_x, sb_y, sb_w, sb_h};
                SDL_RenderFillRect(renderer, &sb_track);
                int total_t = (int)themes.size();
                int thumb_h = std::max(14, sb_h * visible / total_t);
                int thumb_y = sb_y + (scroll_t * (sb_h - thumb_h)) / std::max(1, total_t - visible);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_item_selected.r, theme_cfg.menu_item_selected.g, theme_cfg.menu_item_selected.b, 220);
                SDL_Rect sb_thumb = {sb_x, thumb_y, sb_w, thumb_h};
                SDL_RenderFillRect(renderer, &sb_thumb);
            }

            if (f18) {
                SDL_Surface* s = ttf_render_text_blended(f18, "[A] Apply  [B] Close  [R1] Display", theme_cfg.menu_hint);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tlr = {bx + bw/2 - s->w/2, by + bh + 6, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tlr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        } else if (tab == 1) {
            // --- TAB DISPLAY ---
            int row_h = theme_cfg.menu_disp_row_h;
            int start_y = cont_y + 20;
            for (int i = disp_scroll; i < std::min(disp_scroll + max_menu_visible, disp_count); i++) {
                int ry = start_y + (i - disp_scroll) * row_h;
                if (i == disp_sel) {
                    SDL_Rect hl = {bx + 8, ry - 4, bw - 16, row_h - 4};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hl);
                }
                SDL_Color lc = (i == disp_sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                // Ordine: 0-3 bool, 4=Time format, 5=Date format, 6=Timezone, 7-11 bool (disp_items[i-3]),
                // 12=Screensaver wait, 13=Screensaver video duration
                const char* row_label = (i < 4)   ? disp_items[i].label
                                      : (i == 4)   ? "Time format"
                                      : (i == 5)   ? "Date format"
                                      : (i == 6)   ? "Timezone"
                                      : (i == 12)  ? "Screensaver wait time"
                                      : (i == 13)  ? "Screensaver video duration"
                                      :              disp_items[i - 3].label;
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, row_label, lc);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            SDL_Rect tlr = {bx + 20, ry + row_h/2 - s->h/2, s->w, s->h};
                            SDL_RenderCopy(renderer, t, NULL, &tlr);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
                // Badge: ON/OFF per i bool, valore testuale per i cycle
                std::string badge_str_s;
                SDL_Color badge_col;
                if (i == 4) {
                    badge_col = theme_cfg.menu_badge_on;
                    badge_str_s = (clock_format == 0) ? "24H" : "12H AM/PM";
                } else if (i == 5) {
                    badge_col = theme_cfg.menu_badge_on;
                    badge_str_s = (date_format == 0) ? "MM/DD/YYYY" : "DD/MM/YYYY";
                } else if (i == 6) {
                    badge_col = theme_cfg.menu_badge_on;
                    const char* tz = clock_tz_name(clock_tz_index);
                    const char* slash = strrchr(tz, '/');
                    badge_str_s = slash ? (slash + 1) : tz;
                } else if (i == 12) {
                    badge_col = (screensaver_wait_sec < 0) ? theme_cfg.menu_badge_off : theme_cfg.menu_badge_on;
                    if (screensaver_wait_sec < 0) badge_str_s = "OFF";
                    else if (screensaver_wait_sec < 60) badge_str_s = std::to_string(screensaver_wait_sec) + "s";
                    else badge_str_s = std::to_string(screensaver_wait_sec / 60) + "min";
                } else if (i == 13) {
                    badge_col = theme_cfg.menu_badge_on;
                    badge_str_s = std::to_string(screensaver_video_duration_sec) + "s";
                } else {
                    bool* flag = (i < 4) ? disp_items[i].flag : disp_items[i - 3].flag;
                    bool val = *flag;
                    badge_col = val ? theme_cfg.menu_badge_on : theme_cfg.menu_badge_off;
                    badge_str_s = val ? "ON" : "OFF";
                }
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, badge_str_s.c_str(), badge_col);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            SDL_Rect tlr = {bx + bw - s->w - 20, ry + row_h/2 - s->h/2, s->w, s->h};
                            SDL_RenderCopy(renderer, t, NULL, &tlr);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
            }

            // Scrollbar verticale destra (visibile solo se le voci superano il visibile)
            if (disp_count > max_menu_visible) {
                int sb_w = 5, sb_x = bx + bw - sb_w - 5;
                int sb_y = start_y - 2, sb_h = max_menu_visible * row_h;
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, 80);
                SDL_Rect sb_track = {sb_x, sb_y, sb_w, sb_h};
                SDL_RenderFillRect(renderer, &sb_track);
                int thumb_h = std::max(14, sb_h * max_menu_visible / disp_count);
                int thumb_y = sb_y + (disp_scroll * (sb_h - thumb_h)) / std::max(1, disp_count - max_menu_visible);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_item_selected.r, theme_cfg.menu_item_selected.g, theme_cfg.menu_item_selected.b, 220);
                SDL_Rect sb_thumb = {sb_x, thumb_y, sb_w, thumb_h};
                SDL_RenderFillRect(renderer, &sb_thumb);
            }

            if (f18) {
                SDL_Surface* s = ttf_render_text_blended(f18, "[A/►] Toggle/Cycle  [◄] Prev  [B] Close  [L1/R1] Tab", theme_cfg.menu_hint);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tlr = {bx + bw/2 - s->w/2, by + bh + 6, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tlr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        } else if (tab == 2) {
            // --- TAB OPTIONS ---
            int row_h = theme_cfg.menu_disp_row_h;
            int start_y = cont_y + 20;
            for (int i = opt_scroll; i < std::min(opt_scroll + max_menu_visible, opt_count); i++) {
                int ry = start_y + (i - opt_scroll) * row_h;
                if (i == opt_sel) {
                    SDL_Rect hl = {bx + 8, ry - 4, bw - 16, row_h - 4};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hl);
                }
                const char* item_label = (i < opt_bool_count) ? opt_items[i].label
                                        : (i == opt_bool_count)     ? "Screensaver media"
                                        : (i == opt_bool_count + 1) ? "System sort order"
                                        : (i == opt_bool_count + 2) ? "Display empty systems"
                                        : "HOME button";
                SDL_Color lc = (i == opt_sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, item_label, lc);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            SDL_Rect tlr = {bx + 20, ry + row_h/2 - s->h/2, s->w, s->h};
                            SDL_RenderCopy(renderer, t, NULL, &tlr);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
                // Badge: ON/OFF for bool, "OFF"/"XX%" for volume/brightness
                std::string badge_str;
                SDL_Color badge_col;
                if (i < opt_bool_count) {
                    bool val = *opt_items[i].flag;
                    badge_str = val ? "ON" : "OFF";
                    badge_col = val ? theme_cfg.menu_badge_on : theme_cfg.menu_badge_off;
                } else if (i == opt_bool_count) {
                    badge_str = (screensaver_media_mode == 0) ? "Video" : (screensaver_media_mode == 1) ? "Screenshot" : (screensaver_media_mode == 2) ? "Static" : "Blank";
                    badge_col = theme_cfg.menu_badge_on;
                } else if (i == opt_bool_count + 1) {
                    const char* sort_labels[] = { "By name", "By folder", "Custom" };
                    badge_str = sort_labels[system_sort_order];
                    badge_col = theme_cfg.menu_badge_on;
                } else if (i == opt_bool_count + 2) {
                    badge_str = show_empty_systems ? "ON" : "OFF";
                    badge_col = show_empty_systems ? theme_cfg.menu_badge_on : theme_cfg.menu_badge_off;
                } else {
                    static const char* home_labels[] = { "Disabled", "Exit", "Back", "Favorites", "Screensaver" };
                    badge_str = home_labels[(home_mode >= 0 && home_mode <= 4) ? home_mode : 1];
                    badge_col = (home_mode == 0) ? theme_cfg.menu_badge_off : theme_cfg.menu_badge_on;
                }
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, badge_str.c_str(), badge_col);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            SDL_Rect tlr = {bx + bw - s->w - 20, ry + row_h/2 - s->h/2, s->w, s->h};
                            SDL_RenderCopy(renderer, t, NULL, &tlr);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
            }
            // Scrollbar verticale destra (visibile solo se le voci superano il visibile)
            if (opt_count > max_menu_visible) {
                int sb_w = 5, sb_x = bx + bw - sb_w - 5;
                int sb_y = start_y - 2, sb_h = max_menu_visible * row_h;
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, 80);
                SDL_Rect sb_track = {sb_x, sb_y, sb_w, sb_h};
                SDL_RenderFillRect(renderer, &sb_track);
                int thumb_h = std::max(14, sb_h * max_menu_visible / opt_count);
                int thumb_y = sb_y + (opt_scroll * (sb_h - thumb_h)) / std::max(1, opt_count - max_menu_visible);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_item_selected.r, theme_cfg.menu_item_selected.g, theme_cfg.menu_item_selected.b, 220);
                SDL_Rect sb_thumb = {sb_x, thumb_y, sb_w, thumb_h};
                SDL_RenderFillRect(renderer, &sb_thumb);
            }

            if (f18) {
                SDL_Surface* s = ttf_render_text_blended(f18, "[A] Toggle/Cycle  [B] Close  [L1/R1] Tab", theme_cfg.menu_hint);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tlr = {bx + bw/2 - s->w/2, by + bh + 6, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tlr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        } else if (tab == 3) { // SYSTEM
            if (SDL_GetTicks() >= sys_wifi_next_refresh) {
                sys_wifi_on_cached = sys_wifi_is_on();
                sys_wifi_ssid_cached = sys_wifi_on_cached ? sys_wifi_current_ssid() : "";
                sys_ra_username_cached = retroarch_get_cfg_value("cheevos_username");
                sys_wifi_next_refresh = SDL_GetTicks() + 3000;
            }
            if (SDL_GetTicks() >= sysinfo_next_refresh) refresh_sysinfo();
            int row_h = theme_cfg.menu_disp_row_h;
            int start_y = cont_y + 20;
            // IP Address sits at visual row 2 (between Network and Startup
            // volume) but isn't part of sys_sel/sys_count, so every
            // selectable index from 2 onward is pushed down one row to make
            // room for it.
            auto sys_visual_row = [](int i) { return (i < 2) ? i : i + 1; };
            for (int i = 0; i < sys_count; i++) {
                int ry = start_y + sys_visual_row(i) * row_h;
                if (i == sys_sel) {
                    SDL_Rect hl = {bx + 8, ry - 4, bw - 16, row_h - 4};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hl);
                }
                const char* item_label = (i == 0) ? "WiFi"
                                        : (i == 1) ? "Network"
                                        : (i == 2) ? "Startup volume"
                                        : (i == 3) ? "Screen brightness"
                                        : (i == 4) ? "Auto-check for updates"
                                        : "RetroAchievements";
                SDL_Color lc = (i == sys_sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, item_label, lc);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            SDL_Rect tlr = {bx + 20, ry + row_h/2 - s->h/2, s->w, s->h};
                            SDL_RenderCopy(renderer, t, NULL, &tlr);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
                std::string badge_str;
                SDL_Color badge_col;
                if (i == 0) {
                    badge_str = sys_wifi_on_cached ? "ON" : "OFF";
                    badge_col = sys_wifi_on_cached ? theme_cfg.menu_badge_on : theme_cfg.menu_badge_off;
                } else if (i == 1) {
                    if (!sys_wifi_on_cached) { badge_str = "WiFi off"; badge_col = theme_cfg.menu_badge_off; }
                    else if (!sys_wifi_ssid_cached.empty()) { badge_str = sys_wifi_ssid_cached; badge_col = theme_cfg.menu_badge_on; }
                    else { badge_str = "Not connected"; badge_col = theme_cfg.menu_badge_off; }
                } else if (i == 2) {
                    if (startup_volume < 0) { badge_str = "OFF"; badge_col = theme_cfg.menu_badge_off; }
                    else { badge_str = std::to_string(startup_volume) + "%"; badge_col = theme_cfg.menu_badge_on; }
                } else if (i == 3) {
                    if (startup_brightness < 0) { badge_str = "OFF"; badge_col = theme_cfg.menu_badge_off; }
                    else { badge_str = std::to_string(startup_brightness) + "%"; badge_col = theme_cfg.menu_badge_on; }
                } else if (i == 4) {
                    badge_str = auto_check_updates ? "ON" : "OFF";
                    badge_col = auto_check_updates ? theme_cfg.menu_badge_on : theme_cfg.menu_badge_off;
                } else {
                    if (sys_ra_username_cached.empty()) { badge_str = "Not set"; badge_col = theme_cfg.menu_badge_off; }
                    else { badge_str = sys_ra_username_cached; badge_col = theme_cfg.menu_badge_on; }
                }
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, badge_str.c_str(), badge_col);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            SDL_Rect tlr = {bx + bw - s->w - 20, ry + row_h/2 - s->h/2, s->w, s->h};
                            SDL_RenderCopy(renderer, t, NULL, &tlr);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
            }
            // IP Address: plain info row at visual row 2 (between Network
            // and Startup volume), not part of the selectable sys_count
            // list - nothing to toggle or open.
            {
                int ry = start_y + 2 * row_h;
                std::string ip_str = sysinfo.ip.empty() ? "N/A" : sysinfo.ip;
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, "IP Address", theme_cfg.menu_item_normal);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) { SDL_Rect r = {bx+20, ry+row_h/2-s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                        SDL_FreeSurface(s);
                    }
                    s = ttf_render_text_blended(f22, ip_str.c_str(), theme_cfg.menu_badge_on);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) { SDL_Rect r = {bx+bw-s->w-20, ry+row_h/2-s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                        SDL_FreeSurface(s);
                    }
                }
            }
            if (f18) {
                SDL_Surface* s = ttf_render_text_blended(f18, "[A] Toggle/Open  [B] Close  [L1/R1] Tab", theme_cfg.menu_hint);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tlr = {bx + bw/2 - s->w/2, by + bh + 6, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tlr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        } else if (tab == 4) { // TOOLS
            int row_h = theme_cfg.menu_disp_row_h;
            int start_y = cont_y + 20;
            const char* tool_labels[] = { "Check for Updates", "Download Mame Hotkey Patch", "Refresh System List", "View User Guide", "File Manager", "Connected Controllers", "Restore Custom Settings from Backup" };
            for (int i = 0; i < tools_count; i++) {
                int ry = start_y + i * row_h;
                if (i == tools_sel) {
                    SDL_Rect hl = {bx + 8, ry - 4, bw - 16, row_h - 4};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hl);
                }
                SDL_Color lc = (i == tools_sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                if (f22) {
                    SDL_Surface* s = ttf_render_text_blended(f22, tool_labels[i], lc);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) { SDL_Rect r = {bx+20, ry+row_h/2-s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                        SDL_FreeSurface(s);
                    }
                }
            }
            if (f18) {
                SDL_Surface* s = ttf_render_text_blended(f18, "[A] Run  [B] Close  [L1/R1] Tab", theme_cfg.menu_hint);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) { SDL_Rect r = {bx+bw/2-s->w/2, by+bh+6, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                    SDL_FreeSurface(s);
                }
            }
        } else { // tab == 5: INFO
            // Refresh every 5 seconds
            if (SDL_GetTicks() >= sysinfo_next_refresh) refresh_sysinfo();

            int row_h = theme_cfg.menu_disp_row_h;
            int ry = cont_y + 14;
            std::pair<const char*, std::string> info_rows[] = {
                {"Launcher",    LAUNCHER_VERSION},
                {"SD Card",     sysinfo.sd_card_version},
                {"SD Total",    sysinfo.sd_total},
                {"SD Free",     sysinfo.sd_free},
                {"Battery",     sysinfo.battery_level + " (" + sysinfo.battery_status + ")"},
                {"RAM Free",    sysinfo.ram_free},
                {"Uptime",      sysinfo.uptime},
            };
            for (auto& row : info_rows) {
                if (f22) {
                    SDL_Color lc = theme_cfg.menu_item_normal;
                    SDL_Surface* s = ttf_render_text_blended(f22, row.first, lc);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) { SDL_Rect r = {bx+20, ry+row_h/2-s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                        SDL_FreeSurface(s);
                    }
                    SDL_Color vc = theme_cfg.menu_badge_on;
                    s = ttf_render_text_blended(f22, row.second.c_str(), vc);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) { SDL_Rect r = {bx+bw-s->w-20, ry+row_h/2-s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                        SDL_FreeSurface(s);
                    }
                }
                ry += row_h;
            }
            if (f18) {
                SDL_Surface* s = ttf_render_text_blended(f18, "[B] Close  [L1/R1] Tab", theme_cfg.menu_hint);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) { SDL_Rect r = {bx+bw/2-s->w/2, by+bh+6, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                    SDL_FreeSurface(s);
                }
            }
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    if (preview_tex) SDL_DestroyTexture(preview_tex);
    return changed;
}

// GameInfo (forward-declared here for show_search_menu)
struct GameInfo {
    std::string path;
    std::string name;
    std::string desc;
    std::string image;
    std::string video;
    std::string genre;
    std::string developer;
    std::string publisher;
    std::string players;
    std::string rating;
    std::string releasedate;
    bool cheevos = false;
    int order = 0;   // position in gamelist.xml (for "auto sort OFF": exact gamelist.xml order)
};

// --- SEARCH MENU ---
// Mostra un pannello di ricerca alfabetica.
// Restituisce l'indice in `items` da selezionare, oppure -1 se annullato.
static int show_search_menu(SDL_Renderer* renderer, const std::string& font_path,
                            SDL_Texture* bg_tex,
                            const std::vector<MenuItem>& items,
                            const std::map<std::string, GameInfo>* gamelist = nullptr,
                            const std::string& label = "SEARCH",
                            bool allow_delete = false,
                            int* out_delete_item = nullptr) {
    if (items.empty()) return -1;

    // LED key_led11: accendilo quando la ricerca è in modalità giochi con delete abilitato (tasto 0)
#ifndef CROSS_PLATFORM
    if (allow_delete)
        system("sh /mnt/sdcard/bin/manage_leds.sh -1 0 >/dev/null 2>&1");
#endif

    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    if (font_cache.find(22) == font_cache.end()) font_cache[22] = ttf_open_font(font_path, 22);
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;
    TTF_Font* f22 = font_cache.count(22) ? font_cache[22] : nullptr;

    const std::string LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZ#";
    const int N_LETTERS = (int)LETTERS.size(); // 27

    auto get_first_char = [](const std::string& name) -> char {
        if (name.empty()) return '#';
        char c = (char)toupper((unsigned char)name[0]);
        if (c >= 'A' && c <= 'Z') return c;
        return '#';
    };

    // Restituisce il nome visualizzato per l'item i (nome gamelist se disponibile, altrimenti nome ROM senza estensione)
    auto get_display_name = [&](int i) -> std::string {
        std::string disp = items[i].name;
        if (!items[i].is_dir) {
            size_t dot = disp.rfind('.');
            std::string rom_name = (dot != std::string::npos) ? disp.substr(0, dot) : disp;
            if ((show_gamesearch_names || show_gamesearch_both_names) && gamelist) {
                std::string key = rom_name;
                std::transform(key.begin(), key.end(), key.begin(), ::tolower);
                auto git = gamelist->find(key);
                if (git != gamelist->end() && !git->second.name.empty()) {
                    if (show_gamesearch_both_names && git->second.name != rom_name)
                        return git->second.name + " (" + rom_name + ")";
                    return git->second.name;
                }
            }
            return rom_name;
        }
        // In ricerca sistemi (gamelist == nullptr), usa il fullname definito in systems_desc.xml.
        if (!gamelist && !items[i].is_superfolder)
            return get_system_fullname(disp);
        return disp;
    };

    std::set<char> has_items_set;
    for (int i = 0; i < (int)items.size(); i++)
        has_items_set.insert(get_first_char(get_display_name(i)));

    // First letter with matches
    int letter_sel = 0;
    for (int i = 0; i < N_LETTERS; i++) {
        if (has_items_set.count(LETTERS[i])) { letter_sel = i; break; }
    }

    auto build_filtered = [&](int li) -> std::vector<int> {
        std::vector<int> res;
        char ch = LETTERS[li];
        for (int i = 0; i < (int)items.size(); i++)
            if (get_first_char(get_display_name(i)) == ch) res.push_back(i);
        std::sort(res.begin(), res.end(), [&](int a, int b) {
            std::string na = get_display_name(a);
            std::string nb = get_display_name(b);
            std::transform(na.begin(), na.end(), na.begin(), [](unsigned char c){ return std::tolower(c); });
            std::transform(nb.begin(), nb.end(), nb.begin(), [](unsigned char c){ return std::tolower(c); });
            return na < nb;
        });
        return res;
    };

    // Remember the last highlighted entry across menu re-openings (separately for
    // games vs systems search, since the same function serves both - gamelist is
    // only non-null for a games search, see call site). Restored by display name,
    // not by index, since the item set can differ between openings (different
    // system/context, or the game was deleted) - falls back to the normal
    // first-letter/first-item default whenever the name isn't found anymore.
    static std::string last_search_name_games;
    static std::string last_search_name_systems;
    std::string& last_search_name = gamelist ? last_search_name_games : last_search_name_systems;

    std::vector<int> filtered = build_filtered(letter_sel);
    int list_sel = 0, list_scroll = 0;
    if (!last_search_name.empty()) {
        char want_letter = get_first_char(last_search_name);
        for (int li = 0; li < N_LETTERS; li++) {
            if (LETTERS[li] != want_letter || !has_items_set.count(LETTERS[li])) continue;
            std::vector<int> cand = build_filtered(li);
            for (int i = 0; i < (int)cand.size(); i++) {
                if (get_display_name(cand[i]) == last_search_name) {
                    letter_sel = li; filtered = cand; list_sel = i;
                    break;
                }
            }
            break;
        }
    }
    int page_size = 8; // updated each frame in draw section
    bool confirm_open = false; // finestra conferma eliminazione

    bool open = true;
    int result = -1;
    SDL_Event ev;
    Uint32 next_input = SDL_GetTicks() + 200;
    bool up_held = false, down_held = false;
    Uint32 up_hold_start = 0, down_hold_start = 0;
    Uint32 fast_scroll_next = UINT32_MAX;

    int win_w = 0, win_h = 0;
    SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

    // Marquee for the highlighted row's name when it's too long to fit (same idea as
    // the gamelist title marquee): only the selected row scrolls, reset on selection change.
    float search_marquee_pos = -40.0f;
    int search_marquee_last_sel = -1;
    Uint32 search_marquee_last_tick = SDL_GetTicks();

    while (open) {
        Uint32 tick = SDL_GetTicks();
        float search_dt = (tick - search_marquee_last_tick) / 1000.0f;
        search_marquee_last_tick = tick;
        if (!filtered.empty() && tick >= fast_scroll_next) {
            if (up_held && (tick - up_hold_start > 2000)) {
                list_sel = (list_sel - 1 + (int)filtered.size()) % (int)filtered.size();
                play_sound(s_click);
                fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
            } else if (down_held && (tick - down_hold_start > 2000)) {
                list_sel = (list_sel + 1) % (int)filtered.size();
                play_sound(s_click);
                fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
            }
        }
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_JOYDEVICEADDED) SDL_JoystickOpen(ev.jdevice.which);
            if (ev.type == SDL_JOYBUTTONUP) {
                if (ev.jbutton.button == 29) up_held = false;
                if (ev.jbutton.button == 32) down_held = false;
            }
            if (ev.type == SDL_JOYBUTTONDOWN) {
                if (SDL_GetTicks() < next_input) continue;
                int btn = ev.jbutton.button;
                if (confirm_open) {
                    if (btn == 1) { // A: conferma eliminazione
                        if (out_delete_item && !filtered.empty())
                            *out_delete_item = filtered[list_sel];
                        open = false;
                    } else if (btn == 3 || btn == 0) { // B o X: annulla
                        confirm_open = false;
                        next_input = SDL_GetTicks() + 200;
                    }
                    continue;
                }
                if (btn == 30 || btn == 31) { // Left/Right: change letter
                    int dir = (btn == 31) ? 1 : -1;
                    int prev = letter_sel;
                    do {
                        letter_sel = (letter_sel + dir + N_LETTERS) % N_LETTERS;
                    } while (!has_items_set.count(LETTERS[letter_sel]) && letter_sel != prev);
                    filtered = build_filtered(letter_sel);
                    list_sel = 0; list_scroll = 0;
                    play_sound(s_click);
                    next_input = SDL_GetTicks() + 150;
                } else if (btn == 29) { // Up: scroll list
                    if (!up_held) { up_held = true; up_hold_start = SDL_GetTicks(); fast_scroll_next = up_hold_start + 2000; }
                    down_held = false;
                    if (!filtered.empty()) {
                        list_sel = (list_sel - 1 + (int)filtered.size()) % (int)filtered.size();
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    }
                } else if (btn == 32) { // Down: scroll list
                    if (!down_held) { down_held = true; down_hold_start = SDL_GetTicks(); fast_scroll_next = down_hold_start + 2000; }
                    up_held = false;
                    if (!filtered.empty()) {
                        list_sel = (list_sel + 1) % (int)filtered.size();
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 150;
                    }
                } else if (btn == 5) { // R1: page down
                    if (!filtered.empty()) {
                        list_sel = std::min(list_sel + page_size, (int)filtered.size() - 1);
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 200;
                    }
                } else if (btn == 2) { // L1: page up
                    if (!filtered.empty()) {
                        list_sel = std::max(list_sel - page_size, 0);
                        play_sound(s_click);
                        next_input = SDL_GetTicks() + 200;
                    }
                } else if (btn == 1) { // A: confirm
                    if (!filtered.empty()) { play_sound(s_enter); result = filtered[list_sel]; open = false; }
                } else if (btn == 3 || btn == 0) { // B or X: cancel
                    play_sound(s_back); open = false;
                } else if (btn == 23) { // 0: elimina gioco
                    if (allow_delete && !filtered.empty() && !items[filtered[list_sel]].is_dir) {
                        confirm_open = true;
                        next_input = SDL_GetTicks() + 300;
                    }
                }
            }
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE) {
                if (confirm_open) confirm_open = false;
                else open = false;
            }
#ifdef NATIVE_BASE_PATH
            if (ev.type == SDL_KEYDOWN) {
                int vbtn = -1;
                switch (ev.key.keysym.sym) {
                    case SDLK_UP:       vbtn = 29; break;
                    case SDLK_DOWN:     vbtn = 32; break;
                    case SDLK_LEFT:     vbtn = 30; break;
                    case SDLK_RIGHT:    vbtn = 31; break;
                    case SDLK_PAGEDOWN:
                    case SDLK_r:        vbtn = 5;  break; // R1: page down
                    case SDLK_PAGEUP:
                    case SDLK_l:        vbtn = 2;  break; // L1: page up
                    case SDLK_a:
                    case SDLK_RETURN:   vbtn = 1;  break;
                    case SDLK_b:
                    case SDLK_x:        vbtn = 3;  break;
                    case SDLK_0:        vbtn = 23; break; // 0: elimina gioco
                    default: break;
                }
                if (vbtn >= 0 && SDL_GetTicks() >= next_input) {
                    SDL_Event fake; SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN;
                    fake.jbutton.button = (Uint8)vbtn;
                    SDL_PushEvent(&fake);
                }
            }
            if (ev.type == SDL_KEYUP) {
                if (ev.key.keysym.sym == SDLK_UP)   up_held = false;
                if (ev.key.keysym.sym == SDLK_DOWN) down_held = false;
            }
#endif
        }

        // --- DRAW ---
        const int bw    = theme_cfg.search_box_w;
        const int bh    = theme_cfg.search_box_h;
        const int bar_h = theme_cfg.search_letter_bar_h;
        const int bx    = (win_w - bw) / 2;
        const int by    = (win_h - bh) / 2;
        const int title_h = 36;

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }

        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g,
                               theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
        SDL_RenderFillRect(renderer, NULL);

        // Box
        SDL_Rect box = {bx, by, bw, bh};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g,
                               theme_cfg.menu_box_bg.b, theme_cfg.menu_box_bg.a);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g,
                               theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawRect(renderer, &box);

        // Title
        if (f22) {
            SDL_Surface* s = ttf_render_text_blended(f22, label.c_str(), theme_cfg.menu_tab_label_active);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect tr = {bx + bw/2 - s->w/2, by + 8, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &tr); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        // Letter bar background
        const int letter_bar_y = by + title_h;
        SDL_Rect lbr = {bx, letter_bar_y, bw, bar_h};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_tab_inactive_bg.r, theme_cfg.menu_tab_inactive_bg.g,
                               theme_cfg.menu_tab_inactive_bg.b, theme_cfg.menu_tab_inactive_bg.a);
        SDL_RenderFillRect(renderer, &lbr);

        // Letters
        const int cell_w = bw / N_LETTERS;
        for (int i = 0; i < N_LETTERS; i++) {
            int cx = bx + i * cell_w;
            bool active = (i == letter_sel);
            bool avail  = has_items_set.count(LETTERS[i]) > 0;
            if (active) {
                SDL_Rect hl = {cx, letter_bar_y, cell_w, bar_h};
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_tab_active_bg.r, theme_cfg.menu_tab_active_bg.g,
                                       theme_cfg.menu_tab_active_bg.b, theme_cfg.menu_tab_active_bg.a);
                SDL_RenderFillRect(renderer, &hl);
            }
            if (f18) {
                char ch_str[2] = {LETTERS[i], 0};
                SDL_Color lc = active ? theme_cfg.menu_tab_label_active
                             : avail  ? theme_cfg.menu_item_normal
                                      : SDL_Color{80, 80, 100, 160};
                SDL_Surface* s = ttf_render_text_blended(f18, ch_str, lc);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tr = {cx + cell_w/2 - s->w/2, letter_bar_y + bar_h/2 - s->h/2, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        }

        // Separator below letter bar
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g,
                               theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawLine(renderer, bx, letter_bar_y + bar_h, bx + bw, letter_bar_y + bar_h);

        // List area
        const int list_area_y = letter_bar_y + bar_h + 4;
        const int hint_h      = 28;
        const int row_h       = theme_cfg.menu_list_row_h;
        const int list_area_h = bh - title_h - bar_h - hint_h - 8;
        const int visible     = list_area_h / row_h;
        page_size = std::max(visible - 1, 1);

        if (list_sel < list_scroll) list_scroll = list_sel;
        if (list_sel >= list_scroll + visible) list_scroll = list_sel - visible + 1;

        if (filtered.empty()) {
            if (f22) {
                SDL_Color nc = {140, 140, 160, 200};
                SDL_Surface* s = ttf_render_text_blended(f22, "No results", nc);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tr = {bx + bw/2 - s->w/2, list_area_y + list_area_h/2 - s->h/2, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        } else {
            const int total = (int)filtered.size();
            // Scrollbar (solo se la lista non entra tutta)
            if (total > visible) {
                const int sb_x     = bx + bw - 8;
                const int sb_y     = list_area_y;
                const int sb_h     = list_area_h;
                const int thumb_h  = std::max(14, sb_h * visible / total);
                const int thumb_y  = sb_y + (sb_h - thumb_h) * list_scroll / std::max(1, total - visible);
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g,
                                       theme_cfg.menu_highlight.b, 50);
                SDL_Rect sb_track = {sb_x, sb_y, 5, sb_h};
                SDL_RenderFillRect(renderer, &sb_track);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_item_selected.r, theme_cfg.menu_item_selected.g,
                                       theme_cfg.menu_item_selected.b, 200);
                SDL_Rect sb_thumb = {sb_x, thumb_y, 5, thumb_h};
                SDL_RenderFillRect(renderer, &sb_thumb);
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND); // rimane BLEND per l'highlight
            }
            if (list_sel != search_marquee_last_sel) {
                search_marquee_pos = -40.0f;
                search_marquee_last_sel = list_sel;
            }
            for (int i = list_scroll; i < std::min(list_scroll + visible, total); i++) {
                int ry = list_area_y + (i - list_scroll) * row_h;
                bool sel = (i == list_sel);
                if (sel) {
                    SDL_Rect hl = {bx + 8, ry - 2, bw - 16, row_h};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g,
                                           theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hl);
                }
                if (f22) {
                    std::string disp = get_display_name(filtered[i]);
                    SDL_Color col = sel ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                    SDL_Surface* s = ttf_render_text_blended(f22, disp.c_str(), col);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) {
                            int avail_w = bw - 36; // -36 per lasciare spazio alla scrollbar
                            int src_x = 0, tw = std::min(s->w, avail_w);
                            // Only the highlighted row scrolls - same idea as the gamelist
                            // title marquee, so the rest of the list stays calm/scannable.
                            if (sel && s->w > avail_w) {
                                search_marquee_pos += 60.0f * search_dt;
                                if (search_marquee_pos > (float)(s->w - avail_w + 40))
                                    search_marquee_pos = -40.0f;
                                src_x = (int)std::max(0.0f, search_marquee_pos);
                                tw = std::min(avail_w, s->w - src_x);
                            }
                            SDL_Rect src = {src_x, 0, tw, s->h};
                            SDL_Rect dst = {bx + 20, ry + row_h/2 - s->h/2, tw, s->h};
                            SDL_RenderCopy(renderer, t, &src, &dst);
                            SDL_DestroyTexture(t);
                        }
                        SDL_FreeSurface(s);
                    }
                }
            }
        }

        // Hint
        if (f18) {
            const char* hint_str = allow_delete
                ? "[<>] Letter  [^v] Scroll  [A] Go  [B] Close  [0] Del"
                : "[<>] Letter  [^v] Scroll  [A] Go  [B] Close";
            SDL_Surface* s = ttf_render_text_blended(f18, hint_str, theme_cfg.menu_hint);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) {
                    SDL_Rect tr = {bx + bw/2 - s->w/2, by + bh + 6, s->w, s->h};
                    SDL_RenderCopy(renderer, t, NULL, &tr);
                    SDL_DestroyTexture(t);
                }
                SDL_FreeSurface(s);
            }
        }

        // Confirm delete overlay
        if (confirm_open && !filtered.empty() && list_sel < (int)filtered.size()) {
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 160);
            SDL_RenderFillRect(renderer, &box);
            const int cbw = bw - 60, cbh = 100;
            const int cbx = bx + 30, cby = by + bh/2 - cbh/2;
            SDL_Rect cbox = {cbx, cby, cbw, cbh};
            SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g,
                                   theme_cfg.menu_box_bg.b, 245);
            SDL_RenderFillRect(renderer, &cbox);
            SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g,
                                   theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
            SDL_RenderDrawRect(renderer, &cbox);
            if (f22) {
                std::string gn = items[filtered[list_sel]].name;
                size_t dt = gn.rfind('.'); if (dt != std::string::npos) gn = gn.substr(0, dt);
                std::string msg = "Delete: " + gn + "?";
                SDL_Surface* s = ttf_render_text_blended(f22, msg.c_str(), theme_cfg.menu_item_selected);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        int tw = std::min(s->w, cbw - 20);
                        SDL_Rect src = {0, 0, tw, s->h};
                        SDL_Rect dst = {cbx + cbw/2 - tw/2, cby + 20, tw, s->h};
                        SDL_RenderCopy(renderer, t, &src, &dst);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
            if (f18) {
                SDL_Surface* s = ttf_render_text_blended(f18, "[A] Confirm  [B] Cancel", theme_cfg.menu_hint);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) {
                        SDL_Rect tr = {cbx + cbw/2 - s->w/2, cby + cbh - 26, s->w, s->h};
                        SDL_RenderCopy(renderer, t, NULL, &tr);
                        SDL_DestroyTexture(t);
                    }
                    SDL_FreeSurface(s);
                }
            }
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    // Save the highlighted entry for next time this menu opens (see restore logic
    // above) - regardless of how we got here (confirm, cancel, or delete), so the
    // menu always reopens where the user left it.
    if (!filtered.empty() && list_sel >= 0 && list_sel < (int)filtered.size())
        last_search_name = get_display_name(filtered[list_sel]);

#ifndef CROSS_PLATFORM
    if (allow_delete) {
        // Turn key_led11 back off by reasserting the whole launcher LED
        // profile - manage_leds.sh can only turn specific keys on, or
        // everything off, not a single key off in isolation.
        launcher_leds_profile();
    }
#endif
    return result;
}

// --- CAROUSEL UPDATE ---
void update_carousel_textures(SDL_Renderer* renderer, const std::vector<MenuItem>& items, int selected, 
                             SDL_Texture** bg_cur, SDL_Texture** dev_cur, SDL_Texture** dev_prev, SDL_Texture** dev_next,
                             SDL_Texture** ctrl_cur) {
    if (items.empty()) return;
    trim_surface_cache_to_window(items, selected);
    auto safe_release = [](SDL_Texture** t) { if (*t) { SDL_DestroyTexture(*t); *t = nullptr; } };
    safe_release(bg_cur); safe_release(dev_cur); safe_release(dev_prev); safe_release(dev_next);
    if (ctrl_cur) safe_release(ctrl_cur);

    int prev_idx = (selected - 1 + (int)items.size()) % (int)items.size();
    int next_idx = (selected + 1) % (int)items.size();

    *bg_cur = load_texture_cached_png_jpg(renderer, theme_p() + "bg/" + items[selected].name);
    if (!*bg_cur) { std::string p = find_file_ignore_case(theme_p() + "bg", items[selected].name + ".png"); if (!p.empty()) *bg_cur = load_texture_cached(renderer, p); }
    if (!*bg_cur) { std::string p = find_file_ignore_case(theme_p() + "bg", items[selected].name + ".jpg"); if (!p.empty()) *bg_cur = load_texture_cached(renderer, p); }
    if (!*bg_cur) *bg_cur = load_texture_cached_png_jpg(renderer, theme_p() + "bg/default");

    *dev_cur = load_texture_cached(renderer, theme_p() + "systems/" + items[selected].name + ".png");
    if (!*dev_cur) { std::string p = find_file_ignore_case(theme_p() + "systems", items[selected].name + ".png"); if (!p.empty()) *dev_cur = load_texture_cached(renderer, p); }
    if (!*dev_cur) *dev_cur = load_texture_cached(renderer, theme_p() + "systems/default.png");

    *dev_prev = load_texture_cached(renderer, theme_p() + "systems/" + items[prev_idx].name + ".png");
    if (!*dev_prev) { std::string p = find_file_ignore_case(theme_p() + "systems", items[prev_idx].name + ".png"); if (!p.empty()) *dev_prev = load_texture_cached(renderer, p); }
    if (!*dev_prev) *dev_prev = load_texture_cached(renderer, theme_p() + "systems/default.png");

    *dev_next = load_texture_cached(renderer, theme_p() + "systems/" + items[next_idx].name + ".png");
    if (!*dev_next) { std::string p = find_file_ignore_case(theme_p() + "systems", items[next_idx].name + ".png"); if (!p.empty()) *dev_next = load_texture_cached(renderer, p); }
    if (!*dev_next) *dev_next = load_texture_cached(renderer, theme_p() + "systems/default.png");

    if (ctrl_cur) {
        std::string p = find_file_ignore_case(theme_p() + "controllers", items[selected].name + ".png");
        *ctrl_cur = !p.empty() ? load_texture_cached(renderer, p) : nullptr;
        // no default fallback for controller: simply leave null if not found
    }
}

// --- FILE SYSTEM ---
std::map<std::string, int> game_count_cache;

int count_games_recursive_impl(const std::string& path, const std::string& sys_name, const std::vector<std::string>& exts) {
    int count = 0; DIR *dir = opendir(path.c_str()); struct dirent *ev;
    if (!dir) return 0;
    while ((ev = readdir(dir)) != NULL) {
        std::string name = ev->d_name; if (name[0] == '.') continue;
        if (ev->d_type == DT_DIR) {
            std::string low_name = name;
            std::transform(low_name.begin(), low_name.end(), low_name.begin(), ::tolower);
            if (!hidden_dirs.empty() && hidden_dirs.count(low_name)) continue;
            {
                auto sit = system_hidden_dirs.find(sys_name);
                if (sit != system_hidden_dirs.end() && sit->second.count(low_name)) continue;
            }
            count += count_games_recursive_impl(path + "/" + name, sys_name, exts);
        } else {
            std::string ln = name; std::transform(ln.begin(), ln.end(), ln.begin(), ::tolower);
            for(const auto& ext : exts) {
                if(ln.size() > ext.size() && ln.compare(ln.size()-ext.size(), ext.size(), ext) == 0) { count++; break; }
            }
        }
    }
    closedir(dir); return count;
}

int count_games_recursive(const std::string& path, const std::string& sys_name) {
    {
        std::lock_guard<std::mutex> lk(g_count_mutex);
        auto it = game_count_cache.find(sys_name);
        if (it != game_count_cache.end()) return it->second;
    }
    // Not cached yet — compute (can be slow on large collections, done outside lock)
    auto cfg_it = system_configs.find(sys_name);
    if (cfg_it == system_configs.end()) return 0;
    int count = count_games_recursive_impl(path, sys_name, cfg_it->second);
    {
        std::lock_guard<std::mutex> lk(g_count_mutex);
        game_count_cache[sys_name] = count; // harmless double-write on race
    }
    return count;
}

// The carousel's "N Games" label comes from game_count_cache, which used to be
// filled once and never refreshed: ROMs added/removed while the launcher was
// running only showed up in the game list (rescanned on entry), never in the
// carousel. These two helpers drop stale entries so the next lookup recounts.
void invalidate_game_count(const std::string& sys_name) {
    std::lock_guard<std::mutex> lk(g_count_mutex);
    game_count_cache.erase(sys_name);
}
void invalidate_all_game_counts() {
    std::lock_guard<std::mutex> lk(g_count_mutex);
    game_count_cache.clear();
}
// Recount straight from disk (used when leaving a system's game list).
int count_games_fresh(const std::string& path, const std::string& sys_name) {
    invalidate_game_count(sys_name);
    return count_games_recursive(path, sys_name);
}

std::vector<MenuItem> scan_directory(const std::string& path, bool only_dirs, const std::string& sys_context = "") {
    std::vector<MenuItem> items; items.reserve(256);
    DIR *dir = opendir(path.c_str()); struct dirent *ev;
    if (!dir) return items;
    const auto* exts_ptr = sys_context.empty() ? nullptr : (system_configs.find(sys_context) != system_configs.end() ? &system_configs.at(sys_context) : nullptr);
    while ((ev = readdir(dir)) != NULL) {
        std::string name = ev->d_name; if (name[0] == '.') continue;
        bool is_dir = (ev->d_type == DT_DIR);
        // Filtra cartelle/file nascosti
        {
            std::string low_name = name;
            std::transform(low_name.begin(), low_name.end(), low_name.begin(), ::tolower);
            if (!hidden_dirs.empty() && hidden_dirs.count(low_name)) continue;
            if (!sys_context.empty()) {
                auto sit = system_hidden_dirs.find(sys_context);
                if (sit != system_hidden_dirs.end() && sit->second.count(low_name)) continue;
            }
        }
        if (only_dirs) { if (is_dir) items.push_back({name, true}); }
        else {
            if (is_dir) items.push_back({name, true});
            else if (exts_ptr) {
                std::string ln = name; std::transform(ln.begin(), ln.end(), ln.begin(), ::tolower);
                for(const auto& ext : *exts_ptr) {
                    if(ln.size() > ext.size() && ln.compare(ln.size()-ext.size(), ext.size(), ext) == 0) { items.push_back({name, false}); break; }
                }
            }
        }
    }
    closedir(dir);
    std::sort(items.begin(), items.end(), [](const MenuItem& a, const MenuItem& b) {
        if (a.is_dir != b.is_dir) return a.is_dir;
        std::string s1 = a.name, s2 = b.name;
        std::transform(s1.begin(), s1.end(), s1.begin(), ::tolower); std::transform(s2.begin(), s2.end(), s2.begin(), ::tolower);
        return s1 < s2;
    });
    return items;
}
// fine prima parte



// --- AUDIO HANDLING ---
SoundSample s_click, s_enter, s_back, s_fav;
SDL_AudioDeviceID audio_device = 0;
SDL_AudioSpec target_spec;
void play_sound(SoundSample& s) { if (audio_device && s.buffer) { SDL_ClearQueuedAudio(audio_device); SDL_QueueAudio(audio_device, s.buffer, s.length); SDL_PauseAudioDevice(audio_device, 0); } }
void load_and_convert_sound(const char* path, SoundSample& s) {
    SDL_AudioSpec ws; Uint8* wb; Uint32 wl; if (SDL_LoadWAV(path, &ws, &wb, &wl) == NULL) return;
    SDL_AudioCVT cvt; if (SDL_BuildAudioCVT(&cvt, ws.format, ws.channels, ws.freq, target_spec.format, target_spec.channels, target_spec.freq) > 0) {
        cvt.len = wl; cvt.buf = (Uint8*)SDL_malloc(cvt.len * cvt.len_mult); SDL_memcpy(cvt.buf, wb, wl); SDL_ConvertAudio(&cvt);
        s.buffer = cvt.buf; s.length = cvt.len_cvt; SDL_FreeWAV(wb);
    } else { s.buffer = wb; s.length = wl; }
}

void load_extensions_cfg(const std::string& path) {
    std::ifstream file(path); std::string line; line.reserve(256);
    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') continue;
        size_t sep = line.find(':');
        if (sep != std::string::npos) {
            std::string sys = line.substr(0, sep);
            if (sys == "_hide_dirs") {
                // Cartelle da nascondere: _hide_dirs:boxart,videos,gamelist.xml
                std::stringstream ss(line.substr(sep + 1)); std::string name; name.reserve(32);
                while (std::getline(ss, name, ',')) {
                    // Trim leading/trailing whitespace only, preserve internal spaces
                    size_t s = name.find_first_not_of(" \t\r\n");
                    size_t e = name.find_last_not_of(" \t\r\n");
                    name = (s == std::string::npos) ? "" : name.substr(s, e - s + 1);
                    std::transform(name.begin(), name.end(), name.begin(), ::tolower);
                    if (!name.empty()) hidden_dirs.insert(name);
                }
            } else if (sys.rfind("_hide_dirs_", 0) == 0 && sys.size() > 11) {
                // Cartelle da nascondere per sistema specifico: _hide_dirs_snes:subdir1,subdir2
                std::string target_sys = sys.substr(11);
                auto& sset = system_hidden_dirs[target_sys];
                std::stringstream ss(line.substr(sep + 1)); std::string name; name.reserve(32);
                while (std::getline(ss, name, ',')) {
                    size_t s = name.find_first_not_of(" \t\r\n");
                    size_t e = name.find_last_not_of(" \t\r\n");
                    name = (s == std::string::npos) ? "" : name.substr(s, e - s + 1);
                    std::transform(name.begin(), name.end(), name.begin(), ::tolower);
                    if (!name.empty()) sset.insert(name);
                }
            } else if (sys == "_home_mode") {
                try { int v = std::stoi(line.substr(sep + 1)); if (home_mode_opt < 0) home_mode = v; } catch (...) {}
            } else if (sys == "_show_gamelist_names") {
                std::string val = line.substr(sep + 1);
                val.erase(std::remove_if(val.begin(), val.end(), ::isspace), val.end());
                show_gamelist_names = (val == "1" || val == "true");
            } else if (sys == "_show_gamesearch_names") {
                std::string val = line.substr(sep + 1);
                val.erase(std::remove_if(val.begin(), val.end(), ::isspace), val.end());
                show_gamesearch_names = (val == "1" || val == "true");
            } else if (sys == "_startup_volume") {
                try {
                    int v = std::stoi(line.substr(sep + 1));
                    if (v >= 0 && v <= 100) startup_volume = v;
                    else startup_volume = -1;
                } catch (...) {}
            } else if (sys == "_music_autoadvance") {
                std::string val = line.substr(sep + 1);
                val.erase(std::remove_if(val.begin(), val.end(), ::isspace), val.end());
                music_autoadvance = (val == "1" || val == "true");
            } else {
                auto& exts = system_configs[sys];
                exts.reserve(32);
                std::stringstream ss(line.substr(sep + 1)); std::string ext; ext.reserve(16);
                while (std::getline(ss, ext, ',')) {
                    ext.erase(std::remove_if(ext.begin(), ext.end(), ::isspace), ext.end());
                    exts.push_back("." + ext);
                }
            }
        }
    }
}

// --- VIDEO PREVIEW ---
std::thread video_thread;
std::atomic<bool> video_running(false);
std::mutex video_mutex;
std::vector<uint8_t> video_frame_buffer;
std::atomic<bool> video_frame_ready(false);
int video_frame_w = 0, video_frame_h = 0;
SDL_Texture* video_texture = nullptr;

// Audio del video (SDL_QueueAudio - nessun callback, nessun mutex audio)
SDL_AudioDeviceID video_audio_device = 0;
std::atomic<uint64_t> video_audio_queued_bytes{0}; // totale byte accodati, per fade-in

// --- BACKGROUND MUSIC ---
std::atomic<bool> music_stop_flag{false};
std::atomic<bool> music_track_ended{false}; // segnala al main loop che la traccia è finita (autoadvance)
std::atomic<bool> music_running_flag{false};
std::thread music_thread;
SDL_AudioDeviceID music_audio_device = 0;
std::vector<std::string> music_tracks;
int music_track_index = 0;
std::string music_track_name_overlay;   // displayed as overlay when track changes

// --- MUSIC SHUFFLE (auto-advance only) ---
// "Bag of indices" not yet drawn in the current shuffle cycle - guarantees every
// track plays exactly once before the bag is rebuilt and reshuffled.
std::vector<int> music_shuffle_bag;

static void refill_music_shuffle_bag(int avoid_first = -1) {
    music_shuffle_bag.clear();
    if (music_tracks.empty()) return;
    music_shuffle_bag.reserve(music_tracks.size());
    for (int i = 0; i < (int)music_tracks.size(); i++) music_shuffle_bag.push_back(i);

    static bool seeded = false;
    if (!seeded) { srand((unsigned)SDL_GetTicks()); seeded = true; }
    for (int i = (int)music_shuffle_bag.size() - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        std::swap(music_shuffle_bag[i], music_shuffle_bag[j]);
    }
    // Avoid immediately replaying the track that just finished when the bag wraps.
    if (avoid_first >= 0 && music_shuffle_bag.size() > 1 && music_shuffle_bag.back() == avoid_first)
        std::swap(music_shuffle_bag.back(), music_shuffle_bag[music_shuffle_bag.size() - 2]);
}

static int next_shuffle_track_index() {
    if (music_shuffle_bag.empty()) refill_music_shuffle_bag(music_track_index);
    if (music_shuffle_bag.empty()) return music_track_index; // no tracks at all
    int idx = music_shuffle_bag.back();
    music_shuffle_bag.pop_back();
    return idx;
}
Uint32 music_track_name_until = 0;      // SDL_GetTicks() deadline for overlay

std::vector<std::string> scan_music_tracks(const std::string& theme_name) {
    auto scan_dir = [](const std::string& music_dir) {
        std::vector<std::string> tracks;
        DIR* d = opendir(music_dir.c_str());
        if (!d) return tracks;
        const std::vector<std::string> exts = {".mp3", ".ogg", ".wav", ".flac", ".m4a"};
        struct dirent* en;
        while ((en = readdir(d)) != nullptr) {
            std::string name = en->d_name;
            if (name[0] == '.') continue;
            std::string low = name;
            std::transform(low.begin(), low.end(), low.begin(), ::tolower);
            for (auto& ext : exts) {
                if (low.size() > ext.size() && low.compare(low.size()-ext.size(), ext.size(), ext) == 0) {
                    tracks.push_back(music_dir + "/" + name);
                    break;
                }
            }
        }
        closedir(d);
        std::sort(tracks.begin(), tracks.end());
        return tracks;
    };

    std::vector<std::string> tracks = scan_dir(base_p + "themes/" + theme_name + "/music");
    // Fallback to default theme music if current theme has none
    if (tracks.empty() && theme_name != "default")
        tracks = scan_dir(base_p + "themes/default/music");
    return tracks;
}

void stop_music() {
    music_stop_flag = true;
    if (music_thread.joinable()) music_thread.join();
    if (music_audio_device) {
        SDL_PauseAudioDevice(music_audio_device, 1);
        SDL_ClearQueuedAudio(music_audio_device);
        SDL_CloseAudioDevice(music_audio_device);
        music_audio_device = 0;
    }
    music_running_flag = false;
}

void start_music(const std::string& path) {
    stop_music();
    if (path.empty()) return;
    SDL_AudioSpec spec;
    SDL_zero(spec);
    spec.freq = 44100; spec.format = AUDIO_S16SYS; spec.channels = 2; spec.samples = 4096; spec.callback = nullptr;
    music_audio_device = SDL_OpenAudioDevice(NULL, 0, &spec, NULL, 0);
    if (!music_audio_device) return;
    SDL_PauseAudioDevice(music_audio_device, 0);
    music_stop_flag = false;
    music_running_flag = true;
    music_thread = std::thread([path]() {
        try {
            while (!music_stop_flag) {
                AVFormatContext* fmt = nullptr;
                if (avformat_open_input(&fmt, path.c_str(), nullptr, nullptr) != 0) break;
                if (avformat_find_stream_info(fmt, nullptr) < 0) { avformat_close_input(&fmt); break; }
                int audio_stream = -1;
                for (int i = 0; i < (int)fmt->nb_streams; i++) {
                    if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO &&
                        !(fmt->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
                        audio_stream = i; break;
                    }
                }
                if (audio_stream < 0) { avformat_close_input(&fmt); break; }
                AVCodecContext* codec_ctx = avcodec_alloc_context3(nullptr);
                if (!codec_ctx) { avformat_close_input(&fmt); break; }
                avcodec_parameters_to_context(codec_ctx, fmt->streams[audio_stream]->codecpar);
                const AVCodec* codec = avcodec_find_decoder(codec_ctx->codec_id);
                if (!codec || avcodec_open2(codec_ctx, codec, nullptr) < 0) {
                    avcodec_free_context(&codec_ctx); avformat_close_input(&fmt); break;
                }
                int64_t in_layout = codec_ctx->channel_layout ? codec_ctx->channel_layout : AV_CH_LAYOUT_STEREO;
                SwrContext* swr = swr_alloc_set_opts(nullptr,
                    AV_CH_LAYOUT_STEREO, AV_SAMPLE_FMT_S16, 44100,
                    in_layout, codec_ctx->sample_fmt, codec_ctx->sample_rate, 0, nullptr);
                if (!swr || swr_init(swr) < 0) {
                    if (swr) swr_free(&swr);
                    avcodec_free_context(&codec_ctx); avformat_close_input(&fmt); break;
                }
                AVPacket* pkt = av_packet_alloc();
                AVFrame* frame = av_frame_alloc();
                if (!pkt || !frame) {
                    if (pkt) av_packet_free(&pkt);
                    if (frame) av_frame_free(&frame);
                    swr_free(&swr); avcodec_free_context(&codec_ctx); avformat_close_input(&fmt); break;
                }
                while (!music_stop_flag) {
                    int ret = av_read_frame(fmt, pkt);
                    if (ret < 0) break; // EOF → outer loop will restart (loop track)
                    if (pkt->stream_index != audio_stream) { av_packet_unref(pkt); continue; }
                    if (avcodec_send_packet(codec_ctx, pkt) < 0) { av_packet_unref(pkt); continue; }
                    av_packet_unref(pkt);
                    while (!music_stop_flag && avcodec_receive_frame(codec_ctx, frame) == 0) {
                        int out_samples = (int)av_rescale_rnd(
                            swr_get_delay(swr, codec_ctx->sample_rate) + frame->nb_samples,
                            44100, codec_ctx->sample_rate, AV_ROUND_UP);
                        if (out_samples <= 0 || out_samples > 192000) { av_frame_unref(frame); continue; }
                        std::vector<uint8_t> buf((size_t)(out_samples * 2 * 2));
                        uint8_t* out_ptr = buf.data();
                        int got = swr_convert(swr, &out_ptr, out_samples,
                            (const uint8_t**)frame->data, frame->nb_samples);
                        av_frame_unref(frame);
                        if (got > 0) {
                            while (!music_stop_flag && SDL_GetQueuedAudioSize(music_audio_device) > 44100u * 2u * 2u * 2u)
                                SDL_Delay(10);
                            if (!music_stop_flag)
                                SDL_QueueAudio(music_audio_device, buf.data(), (Uint32)(got * 2 * 2));
                        }
                    }
                }
                av_packet_free(&pkt);
                av_frame_free(&frame);
                swr_free(&swr);
                avcodec_free_context(&codec_ctx);
                avformat_close_input(&fmt);
                // EOF reached naturally (not stopped by stop_music): advance or loop
                if (music_autoadvance && !music_stop_flag) { music_track_ended = true; break; }
                // else: loop the same track (or stop_flag set → outer while exits normally)
            }
        } catch (...) {}
        music_running_flag = false;
    });
}

struct AudioPktQueue {
    std::queue<AVPacket*> pkts;
    std::mutex mtx;
    std::condition_variable cv;
    bool flush_requested = false;
    bool flush_done = false;
    bool done = false;
};

void stop_video_preview() {
    video_running = false;
    if (video_thread.joinable()) video_thread.join();
    if (video_audio_device) {
        SDL_PauseAudioDevice(video_audio_device, 1);
        SDL_ClearQueuedAudio(video_audio_device);
        SDL_CloseAudioDevice(video_audio_device);
        video_audio_device = 0;
    }
    std::lock_guard<std::mutex> lock(video_mutex);
    video_frame_buffer.clear();
    video_frame_ready = false;
    video_frame_w = video_frame_h = 0;
    // Destroy the texture so it is recreated with correct dimensions on next video
    if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
}

// Cerca un file video in una cartella (non ricorsivo).
// Restituisce il path completo o "" se non trovato.
static std::string find_video_in_folder(const std::string& folder,
                                         const std::string& game_name) {
    const std::vector<std::string> video_exts = {".mp4", ".avi", ".webm", ".mkv"};
    DIR* vd = opendir(folder.c_str());
    if (!vd) return "";
    std::string low_game = game_name;
    std::transform(low_game.begin(), low_game.end(), low_game.begin(), ::tolower);
    struct dirent* ve;
    while ((ve = readdir(vd)) != NULL) {
        std::string fname = ve->d_name;
        std::string low_fname = fname;
        std::transform(low_fname.begin(), low_fname.end(), low_fname.begin(), ::tolower);
        for (const auto& ext : video_exts) {
            if (low_fname.size() > ext.size() &&
                low_fname.substr(low_fname.size() - ext.size()) == ext) {
                if (low_fname.substr(0, low_fname.size() - ext.size()) == low_game) {
                    closedir(vd);
                    return folder + "/" + fname;
                }
            }
        }
    }
    closedir(vd);
    return "";
}

// Cerca il video di un gioco.
// Se cur_rel punta a una subfolder del sistema, prova prima lì poi ricade
// sulla cartella videos del sistema.
std::string find_video_file(const std::string& roms_base, const std::string& sys_name,
                             const std::string& game_name,
                             const std::string& cur_rel = "") {
    // 1. Prova nella subfolder corrente (se siamo dentro una)
    std::string sys_prefix = "/" + sys_name;
    if (cur_rel.size() > sys_prefix.size() &&
        cur_rel.compare(0, sys_prefix.size(), sys_prefix) == 0) {
        std::string sub_vf = find_subdir_ignore_case(roms_base + cur_rel, "videos");
        if (!sub_vf.empty()) {
            std::string found = find_video_in_folder(sub_vf, game_name);
            if (!found.empty()) return found;
        }
    }
    // 2. Ricade sulla cartella videos del sistema
    std::string sys_folder = find_subdir_ignore_case(roms_base + "/" + sys_name, "videos");
    if (sys_folder.empty()) return "";
    return find_video_in_folder(sys_folder, game_name);
}

// --- SCREENSAVER ---
// Pool di video riproducibili dallo screensaver, costruito scandendo la
// cartella videos/ di ogni sistema (solo root, non le subfolder - feature
// secondaria, non vale la complessità di ricorrere nelle subfolder). Ogni
// video viene associato alla ROM dallo stesso nome file (stesso schema già
// usato altrove per boxart/screenshot/video di un gioco specifico), scartato
// se non c'è una ROM corrispondente (altrimenti "A lancia il gioco" non
// avrebbe nulla da lanciare).
//
// La scansione gira in un thread di background (stesso principio del
// preloader carousel già presente) e viene lanciata SOLO se lo screensaver è
// abilitato - altrimenti chi non usa la feature non deve pagarne il costo.
// Prima versione (sincrona, nel thread principale) rendeva l'avvio
// visibilmente più lento: oltre allo scan vero e proprio, per OGNI video
// veniva ri-scandita per intero la cartella ROM del sistema (find_file_
// ignore_case apre+legge l'intera dir ad ogni chiamata) - O(video×rom) per
// sistema invece di O(video+rom). Ora le ROM di ciascun sistema vengono
// indicizzate una sola volta (stem minuscolo -> nome file) prima di scorrere
// i video di quel sistema.
struct ScreensaverEntry { std::string media_path; std::string system; std::string rom_filename; bool is_video; };
std::vector<ScreensaverEntry> screensaver_pool;
std::vector<int> screensaver_shuffle_bag;
static std::mutex g_screensaver_pool_mutex;
static std::atomic<bool> g_screensaver_scan_running{false};
static std::atomic<bool> g_screensaver_scan_stop{false};
static std::thread g_screensaver_scan_th;

static void screensaver_scan_stop_join() {
    g_screensaver_scan_stop.store(true);
    if (g_screensaver_scan_th.joinable()) g_screensaver_scan_th.join();
}

// Scans <system>/<folder_name>/ across every system, matching each file to a
// ROM by filename stem (same technique regardless of folder - videos or
// screenshots). Returns the entries found; empty if none.
static std::vector<ScreensaverEntry> screensaver_scan_folder(const std::string& roms_base_p,
                                                               const std::string& folder_name,
                                                               bool is_video) {
    std::vector<ScreensaverEntry> found;
    std::vector<MenuItem> all_sys = scan_directory(roms_base_p, true);
    for (const auto& s : all_sys) {
        if (g_screensaver_scan_stop.load()) break;
        std::string mfolder = find_subdir_ignore_case(roms_base_p + "/" + s.name, folder_name);
        if (mfolder.empty()) continue;
        // Indicizza le ROM di questo sistema una sola volta.
        std::map<std::string, std::string> rom_index;
        {
            DIR* rd = opendir((roms_base_p + "/" + s.name).c_str());
            if (rd) {
                struct dirent* re;
                while ((re = readdir(rd)) != NULL) {
                    std::string rn = re->d_name;
                    if (rn.empty() || rn[0] == '.') continue;
                    size_t rdot = rn.find_last_of('.');
                    std::string rstem = (rdot == std::string::npos) ? rn : rn.substr(0, rdot);
                    std::transform(rstem.begin(), rstem.end(), rstem.begin(), ::tolower);
                    rom_index[rstem] = rn;
                }
                closedir(rd);
            }
        }
        if (rom_index.empty()) continue;
        DIR* d = opendir(mfolder.c_str());
        if (!d) continue;
        struct dirent* e;
        while ((e = readdir(d)) != NULL) {
            if (g_screensaver_scan_stop.load()) break;
            std::string name = e->d_name;
            if (name.empty() || name[0] == '.') continue;
            size_t dot = name.find_last_of('.');
            std::string stem = (dot == std::string::npos) ? name : name.substr(0, dot);
            std::transform(stem.begin(), stem.end(), stem.begin(), ::tolower);
            auto it = rom_index.find(stem);
            if (it == rom_index.end()) continue; // nessuna ROM corrispondente: scartato
            found.push_back({ mfolder + "/" + name, s.name, it->second, is_video });
        }
        closedir(d);
    }
    return found;
}

void build_screensaver_pool_async() {
    if (g_screensaver_scan_running.load()) return; // uno scan è già in corso
    screensaver_scan_stop_join();
    g_screensaver_scan_stop.store(false);
    g_screensaver_scan_running.store(true);
    std::string roms_base_p = gamelist_roms_base;
    bool prefer_video = (screensaver_media_mode == 0);
    g_screensaver_scan_th = std::thread([roms_base_p, prefer_video]() {
        // Scansiona prima la cartella preferita dall'utente (video o
        // screenshot); se risulta vuota, ricade sull'altra piuttosto che
        // lasciare lo screensaver permanentemente inerte.
        std::vector<ScreensaverEntry> local_pool = prefer_video
            ? screensaver_scan_folder(roms_base_p, "videos", true)
            : screensaver_scan_folder(roms_base_p, "screenshots", false);
        if (local_pool.empty() && !g_screensaver_scan_stop.load())
            local_pool = prefer_video
                ? screensaver_scan_folder(roms_base_p, "screenshots", false)
                : screensaver_scan_folder(roms_base_p, "videos", true);
        if (!g_screensaver_scan_stop.load()) {
            std::lock_guard<std::mutex> lk(g_screensaver_pool_mutex);
            screensaver_pool = std::move(local_pool);
            screensaver_shuffle_bag.clear();
        }
        g_screensaver_scan_running.store(false);
    });
}

// Stesso pattern "sacchetto" (Fisher-Yates) già usato per music_shuffle: ogni
// video viene riprodotto esattamente una volta prima di rimescolare, evitando
// ripetizioni ravvicinate.
int next_screensaver_index() {
    std::lock_guard<std::mutex> lk(g_screensaver_pool_mutex);
    if (screensaver_pool.empty()) return -1;
    if (screensaver_shuffle_bag.empty()) {
        screensaver_shuffle_bag.resize(screensaver_pool.size());
        for (size_t i = 0; i < screensaver_pool.size(); i++) screensaver_shuffle_bag[i] = (int)i;
        for (size_t i = screensaver_shuffle_bag.size() - 1; i > 0; i--) {
            size_t j = (size_t)rand() % (i + 1);
            std::swap(screensaver_shuffle_bag[i], screensaver_shuffle_bag[j]);
        }
    }
    int idx = screensaver_shuffle_bag.back();
    screensaver_shuffle_bag.pop_back();
    return idx;
}

// Helper thread-safe: il pool viene (ri)popolato dal thread di scansione in
// background, quindi ogni accesso dal thread principale passa da qui invece
// di toccare screensaver_pool direttamente.
static bool screensaver_pool_has_media() {
    std::lock_guard<std::mutex> lk(g_screensaver_pool_mutex);
    return !screensaver_pool.empty();
}
static ScreensaverEntry screensaver_entry_at(int idx) {
    std::lock_guard<std::mutex> lk(g_screensaver_pool_mutex);
    if (idx < 0 || idx >= (int)screensaver_pool.size()) return ScreensaverEntry{};
    return screensaver_pool[idx];
}

// Cerca il file media (boxart/screenshots/marquees/3dboxes/ecc.) per un gioco.
// Se cur_rel punta a una subfolder, prova prima <subfolder>/<categoria>/
// poi ricade su <sistema>/<categoria>/.
// Per favorites/lastplayed cur_rel è "" quindi usa sempre solo la root.
static std::string find_game_media(const std::string& roms_base,
                                    const std::string& sys,
                                    const std::string& cur_rel,
                                    const std::string& category,
                                    const std::string& g_name) {
    std::string sys_prefix = "/" + sys;
    // 1. Prova nella subfolder corrente
    if (cur_rel.size() > sys_prefix.size() &&
        cur_rel.compare(0, sys_prefix.size(), sys_prefix) == 0) {
        std::string sub_media = find_subdir_ignore_case(roms_base + cur_rel, category);
        if (!sub_media.empty()) {
            std::string found = find_file_ignore_case(sub_media, g_name);
            if (!found.empty()) return found;
        }
    }
    // 2. Ricade sulla root del sistema
    std::string root_media = find_subdir_ignore_case(roms_base + "/" + sys, category);
    if (root_media.empty()) return "";
    return find_file_ignore_case(root_media, g_name);
}

void start_video_preview(const std::string& video_path, bool mute = false) {
    stop_video_preview();
    video_running = true;

    // Apri device audio per il video in modalità queue (nessun callback)
    SDL_AudioSpec wanted_spec;
    SDL_zero(wanted_spec);
    wanted_spec.freq = 44100;
    wanted_spec.format = AUDIO_S16SYS;
    wanted_spec.channels = 2;
    wanted_spec.samples = 4096;
    wanted_spec.callback = nullptr;  // SDL_QueueAudio mode
    wanted_spec.userdata = nullptr;
    // mute (screensaver con "video sound" OFF): nessun device audio e nessun decoder audio
    if (!mute) video_audio_device = SDL_OpenAudioDevice(NULL, 0, &wanted_spec, NULL, 0);
    if (video_audio_device) SDL_PauseAudioDevice(video_audio_device, 0);
    video_audio_queued_bytes = 0; // reset contatore per fade-in

    video_thread = std::thread([video_path, mute]() {
      // Declare thread management objects outside try-catch so they are accessible
      // in the catch block and their destructors run only after catch completes
      std::shared_ptr<AudioPktQueue> apq;
      std::shared_ptr<AudioPktQueue> vpq;
      std::thread audio_decode_thread;
      std::thread video_decode_thread;
      try {
        AVFormatContext* fmt_ctx = nullptr;
        if (avformat_open_input(&fmt_ctx, video_path.c_str(), nullptr, nullptr) != 0) return;
        if (avformat_find_stream_info(fmt_ctx, nullptr) < 0) { avformat_close_input(&fmt_ctx); return; }

        // Trova stream video e audio (skip attached pictures / cover art)
        int video_stream = -1, audio_stream = -1;
        for (unsigned i = 0; i < fmt_ctx->nb_streams; i++) {
            if (fmt_ctx->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC) continue;
            if (fmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && video_stream == -1)
                video_stream = i;
            if (fmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && audio_stream == -1)
                audio_stream = i;
        }
        if (video_stream == -1) { avformat_close_input(&fmt_ctx); return; }
        if (mute) audio_stream = -1; // niente audio: i pacchetti audio vengono scartati dal demuxer

        // Setup video decoder
        AVCodecParameters* v_codecpar = fmt_ctx->streams[video_stream]->codecpar;
        const AVCodec* v_codec = avcodec_find_decoder(v_codecpar->codec_id);
        if (!v_codec) { avformat_close_input(&fmt_ctx); return; }
        AVCodecContext* v_codec_ctx = avcodec_alloc_context3(v_codec);
        if (!v_codec_ctx) { avformat_close_input(&fmt_ctx); return; }
        avcodec_parameters_to_context(v_codec_ctx, v_codecpar);
        if (avcodec_open2(v_codec_ctx, v_codec, nullptr) < 0) {
            avcodec_free_context(&v_codec_ctx); avformat_close_input(&fmt_ctx); return;
        }

        // Setup audio decoder (opzionale)
        AVCodecContext* a_codec_ctx = nullptr;
        SwrContext* swr_ctx = nullptr;
        if (audio_stream != -1) {
            AVCodecParameters* a_codecpar = fmt_ctx->streams[audio_stream]->codecpar;
            const AVCodec* a_codec = avcodec_find_decoder(a_codecpar->codec_id);
            if (a_codec) {
                a_codec_ctx = avcodec_alloc_context3(a_codec);
                if (!a_codec_ctx) { /* skip audio, not fatal */ }
                else { avcodec_parameters_to_context(a_codec_ctx, a_codecpar); }
                if (a_codec_ctx && avcodec_open2(a_codec_ctx, a_codec, nullptr) == 0) {
                    // Resample verso S16 stereo 44100Hz
                    swr_ctx = swr_alloc();
                    if (!swr_ctx) {
                        avcodec_free_context(&a_codec_ctx); a_codec_ctx = nullptr;
                    } else {
                        av_opt_set_int(swr_ctx, "in_channel_layout",
                            a_codec_ctx->channel_layout ? a_codec_ctx->channel_layout : av_get_default_channel_layout(a_codec_ctx->channels), 0);
                        av_opt_set_int(swr_ctx, "out_channel_layout", AV_CH_LAYOUT_STEREO, 0);
                        av_opt_set_int(swr_ctx, "in_sample_rate", a_codec_ctx->sample_rate, 0);
                        av_opt_set_int(swr_ctx, "out_sample_rate", 44100, 0);
                        av_opt_set_sample_fmt(swr_ctx, "in_sample_fmt", a_codec_ctx->sample_fmt, 0);
                        av_opt_set_sample_fmt(swr_ctx, "out_sample_fmt", AV_SAMPLE_FMT_S16, 0);
                        if (swr_init(swr_ctx) < 0) {
                            swr_free(&swr_ctx); swr_ctx = nullptr;
                        }
                    }
                } else if (a_codec_ctx) {
                    avcodec_free_context(&a_codec_ctx); a_codec_ctx = nullptr;
                }
            }
        }

        // Verifica dimensioni valide dal decoder
        if (v_codec_ctx->width <= 0 || v_codec_ctx->height <= 0) {
            avcodec_free_context(&v_codec_ctx);
            if (a_codec_ctx) avcodec_free_context(&a_codec_ctx);
            if (swr_ctx) swr_free(&swr_ctx);
            avformat_close_input(&fmt_ctx);
            return;
        }

        // Scala il video se troppo grande (max 480px larghezza)
        int out_w = v_codec_ctx->width;
        int out_h = v_codec_ctx->height;
        if (out_w > 480) {
            out_h = (int)((float)out_h * 480.0f / out_w);
            out_w = 480;
        }
        if (out_h > 360) {
            out_w = (int)((float)out_w * 360.0f / out_h);
            out_h = 360;
        }
        if (out_w < 2) out_w = 2;
        if (out_h < 2) out_h = 2;

        SwsContext* sws_ctx = sws_getContext(
            v_codec_ctx->width, v_codec_ctx->height, v_codec_ctx->pix_fmt,
            out_w, out_h, AV_PIX_FMT_RGBA,
            SWS_BILINEAR, nullptr, nullptr, nullptr);

        if (!sws_ctx) {
            avcodec_free_context(&v_codec_ctx);
            if (a_codec_ctx) avcodec_free_context(&a_codec_ctx);
            if (swr_ctx) swr_free(&swr_ctx);
            avformat_close_input(&fmt_ctx);
            return;
        }

        int num_bytes = av_image_get_buffer_size(AV_PIX_FMT_RGBA, out_w, out_h, 1);
        if (num_bytes <= 0 || num_bytes > 4*1024*1024) {
            sws_freeContext(sws_ctx);
            avcodec_free_context(&v_codec_ctx);
            if (a_codec_ctx) avcodec_free_context(&a_codec_ctx);
            if (swr_ctx) swr_free(&swr_ctx);
            avformat_close_input(&fmt_ctx);
            return;
        }

        {
            std::lock_guard<std::mutex> lock(video_mutex);
            video_frame_buffer.resize(num_bytes);
            video_frame_w = out_w;
            video_frame_h = out_h;
        }

        double fps = 30.0;
        if (fmt_ctx->streams[video_stream]->avg_frame_rate.den > 0) {
            fps = av_q2d(fmt_ctx->streams[video_stream]->avg_frame_rate);
            if (fps <= 0 || fps > 120) fps = 30.0;
        }
        int frame_delay_ms = (int)(1000.0 / fps);

        // --- Architettura a 3 thread: demuxer / video decode / audio decode ---
        //
        // Il demuxer legge pacchetti il più veloce possibile e li smista nelle
        // code rispettive. Audio e video sono completamente disaccoppiati:
        // il sleep del timing video NON blocca mai la lettura dei pacchetti audio.
        //
        //  video_thread (questo) = demuxer
        //  video_decode_thread   = decodifica + scaling + timing presentazione
        //  audio_decode_thread   = decodifica + resample + SDL_QueueAudio

        apq = std::make_shared<AudioPktQueue>(); // coda pacchetti audio
        vpq = std::make_shared<AudioPktQueue>(); // coda pacchetti video

        // --- Thread decodifica audio ---
        if (a_codec_ctx && swr_ctx) {
            audio_decode_thread = std::thread([apq, a_codec_ctx, swr_ctx]() {
              try {
                AVFrame* af = av_frame_alloc();
                if (!af) { apq->done = true; apq->cv.notify_all(); return; }
                while (true) {
                    AVPacket* apkt = nullptr;
                    {
                        std::unique_lock<std::mutex> lk(apq->mtx);
                        apq->cv.wait(lk, [&]{
                            return !apq->pkts.empty() || apq->flush_requested || apq->done;
                        });
                        if (apq->flush_requested) {
                            while (!apq->pkts.empty()) {
                                av_packet_free(&apq->pkts.front());
                                apq->pkts.pop();
                            }
                            apq->flush_requested = false;
                            apq->flush_done = true;
                            apq->cv.notify_all();
                            continue;
                        }
                        if (apq->pkts.empty() && apq->done) break;
                        if (apq->pkts.empty()) continue;
                        apkt = apq->pkts.front();
                        apq->pkts.pop();
                    }
                    if (avcodec_send_packet(a_codec_ctx, apkt) == 0) {
                        while (avcodec_receive_frame(a_codec_ctx, af) == 0) {
                            if (a_codec_ctx->sample_rate <= 0) continue; // Guard against division by zero
                            int out_samples = (int)av_rescale_rnd(
                                swr_get_delay(swr_ctx, a_codec_ctx->sample_rate) + af->nb_samples,
                                44100, a_codec_ctx->sample_rate, AV_ROUND_UP);
                            // Guard against corrupt packet yielding invalid out_samples
                            if (out_samples <= 0 || out_samples > 192000) continue;
                            std::vector<uint8_t> out_buf(out_samples * 2 * 2);
                            uint8_t* out_ptr = out_buf.data();
                            int converted = swr_convert(swr_ctx, &out_ptr, out_samples,
                                (const uint8_t**)af->data, af->nb_samples);
                            if (converted > 0 && video_audio_device) {
                                // Throttle: max 2s di audio pre-bufferato in SDL
                                while (SDL_GetQueuedAudioSize(video_audio_device) > 44100u * 2 * 2 * 2) {
                                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                                }
                                // Fade-in audio sincronizzato al fade visivo (video_fade_ms da theme.cfg)
                                // 44100 Hz stereo S16 = 176400 byte/s = 176.4 byte/ms
                                int fade_ms = (theme_cfg.video_fade_ms > 0) ? theme_cfg.video_fade_ms : 500;
                                uint64_t total_q = video_audio_queued_bytes.load();
                                float fade_end_bytes = (float)fade_ms * 176.4f;
                                if ((float)total_q < fade_end_bytes) {
                                    int16_t* smp = (int16_t*)out_buf.data();
                                    for (int fi = 0; fi < converted; fi++) {
                                        float pos = (float)(total_q + (uint64_t)fi * 4);
                                        if (pos >= fade_end_bytes) break;
                                        float vol = pos / fade_end_bytes;
                                        smp[fi * 2]     = (int16_t)((int)(smp[fi * 2])     * vol);
                                        smp[fi * 2 + 1] = (int16_t)((int)(smp[fi * 2 + 1]) * vol);
                                    }
                                }
                                video_audio_queued_bytes.fetch_add((uint64_t)converted * 4);
                                SDL_QueueAudio(video_audio_device, out_buf.data(), (Uint32)(converted * 2 * 2));
                            }
                        }
                    }
                    av_packet_free(&apkt);
                }
                av_frame_free(&af);
              } catch (...) {
                  // Prevent std::terminate from killing the process on any exception
                  apq->done = true;
                  apq->cv.notify_all();
              }
            });
        }

        // --- Thread decodifica video + timing presentazione ---
        // time_base del video stream: serve per convertire PTS → secondi
        double v_tb = av_q2d(fmt_ctx->streams[video_stream]->time_base);

        video_decode_thread = std::thread([vpq, v_codec_ctx, sws_ctx, out_w, out_h,
                                         fps, num_bytes, v_tb]() {
          try {
            AVFrame* vf  = av_frame_alloc();
            AVFrame* rvf = av_frame_alloc();
            if (!vf || !rvf) {
                av_frame_free(&vf); av_frame_free(&rvf);
                vpq->done = true; vpq->cv.notify_all(); return;
            }
            // Use av_malloc for 32-byte aligned buffer required by NEON sws_scale on ARM
            // (std::vector is not guaranteed to be SIMD-aligned, causing crashes on identity-size conversions)
            uint8_t* lbuf = (uint8_t*)av_malloc(num_bytes);
            if (!lbuf) {
                av_frame_free(&vf); av_frame_free(&rvf);
                vpq->done = true; vpq->cv.notify_all(); return;
            }
            av_image_fill_arrays(rvf->data, rvf->linesize, lbuf,
                AV_PIX_FMT_RGBA, out_w, out_h, 1);

            // Wall-clock sync: il video usa i PTS reali del frame confrontati con
            // un clock di parete (steady_clock). Audio e video partono insieme e
            // il video si sincronizza sul tempo reale trascorso, non sull'audio.
            // Questo elimina l'imprecisione di SDL_GetQueuedAudioSize() come riferimento
            // e il problema di stutter causato dal kernel ARM (HZ=100 → sleep ±10ms).
            std::chrono::steady_clock::time_point wall_start;
            double pts_start       = 0.0;
            bool   first_frame     = true;
            double frame_delay_sec = 1.0 / (fps > 0.0 ? fps : 30.0);

            while (true) {
                AVPacket* vpkt = nullptr;
                {
                    std::unique_lock<std::mutex> lk(vpq->mtx);
                    vpq->cv.wait(lk, [&]{
                        return !vpq->pkts.empty() || vpq->flush_requested || vpq->done;
                    });
                    if (vpq->flush_requested) {
                        while (!vpq->pkts.empty()) {
                            av_packet_free(&vpq->pkts.front());
                            vpq->pkts.pop();
                        }
                        vpq->flush_requested = false;
                        vpq->flush_done = true;
                        vpq->cv.notify_all();
                        first_frame = true; // resetta il timing per il nuovo loop
                        continue;
                    }
                    if (vpq->pkts.empty() && vpq->done) break;
                    if (vpq->pkts.empty()) continue;
                    vpkt = vpq->pkts.front();
                    vpq->pkts.pop();
                    vpq->cv.notify_all(); // sveglia il demuxer se stava aspettando spazio
                }
                if (avcodec_send_packet(v_codec_ctx, vpkt) == 0) {
                    while (avcodec_receive_frame(v_codec_ctx, vf) == 0) {
                        if (!video_running) break;

                        // Ricava PTS del frame in secondi usando il time_base del video stream.
                        // best_effort_timestamp è più affidabile di pts per file con B-frame.
                        int64_t raw_pts = (vf->best_effort_timestamp != AV_NOPTS_VALUE)
                                          ? vf->best_effort_timestamp : vf->pts;
                        double frame_pts;
                        if (raw_pts != AV_NOPTS_VALUE && v_tb > 0.0) {
                            frame_pts = raw_pts * v_tb;
                        } else {
                            // Fallback: stima da frame_delay_sec se il file non ha PTS
                            frame_pts = first_frame ? 0.0 : (pts_start + frame_delay_sec);
                        }

                        if (first_frame) {
                            pts_start  = frame_pts;
                            wall_start = std::chrono::steady_clock::now();
                            first_frame = false;
                        }

                        // Posizione video relativa all'inizio del playback
                        double video_pos = frame_pts - pts_start;

                        // Tempo reale trascorso dall'inizio
                        double elapsed = std::chrono::duration<double>(
                            std::chrono::steady_clock::now() - wall_start).count();

                        double diff = video_pos - elapsed; // >0 video avanti, <0 video indietro

                        if (diff < -0.100) {
                            // Video >100ms in ritardo: salta display per recuperare
                            continue;
                        }

                        sws_scale(sws_ctx, vf->data, vf->linesize, 0,
                                  v_codec_ctx->height, rvf->data, rvf->linesize);
                        {
                            std::lock_guard<std::mutex> lock(video_mutex);
                            memcpy(video_frame_buffer.data(), lbuf, num_bytes);
                            video_frame_ready = true;
                        }

                        // Se video in anticipo: dormi fino al momento giusto.
                        // Ricalcola elapsed dopo sws_scale per includere il tempo di scala.
                        if (diff > 0.002 && !vpq->flush_requested && video_running) {
                            double elapsed2 = std::chrono::duration<double>(
                                std::chrono::steady_clock::now() - wall_start).count();
                            int64_t sleep_us = (int64_t)((video_pos - elapsed2) * 1.0e6);
                            if (sleep_us > 1000 && sleep_us < 500000)
                                std::this_thread::sleep_for(std::chrono::microseconds(sleep_us));
                        }
                    }
                }
                av_packet_free(&vpkt);
            }
            av_free(lbuf);
            av_frame_free(&vf);
            av_frame_free(&rvf);
          } catch (...) {
              // Prevent std::terminate from killing the process on any exception
              vpq->done = true;
              vpq->cv.notify_all();
          }
        });

        // --- Demuxer: legge pacchetti e smista a vpq / apq ---
        AVPacket* pkt = av_packet_alloc();
        if (!pkt) throw std::runtime_error("av_packet_alloc failed");

        while (video_running) {
            av_seek_frame(fmt_ctx, -1, 0, AVSEEK_FLAG_BACKWARD);

            // Flush coda video (attendi conferma dal video decode thread)
            {
                std::unique_lock<std::mutex> lk(vpq->mtx);
                vpq->flush_done = false;
                vpq->flush_requested = true;
                vpq->cv.notify_all();
                vpq->cv.wait(lk, [&]{ return vpq->flush_done || !video_running; });
            }
            avcodec_flush_buffers(v_codec_ctx);

            // Flush coda audio (attendi conferma dall'audio decode thread)
            if (a_codec_ctx) {
                {
                    std::unique_lock<std::mutex> lk(apq->mtx);
                    apq->flush_done = false;
                    apq->flush_requested = true;
                    apq->cv.notify_all();
                    apq->cv.wait(lk, [&]{ return apq->flush_done || !video_running; });
                }
                avcodec_flush_buffers(a_codec_ctx);
            }
            if (video_audio_device) {
                SDL_ClearQueuedAudio(video_audio_device);
                video_audio_queued_bytes = 0; // reset clock per il nuovo loop
            }

            while (video_running) {
                int ret = av_read_frame(fmt_ctx, pkt);
                if (ret < 0) break; // fine file → seek

                if (pkt->stream_index == video_stream) {
                    AVPacket* vpkt = av_packet_alloc();
                    if (vpkt) {
                        av_packet_ref(vpkt, pkt);
                        {
                            // Aspetta spazio nella coda con cv (non polling): reagisce
                            // in <1ms quando il decode thread consuma un pacchetto
                            std::unique_lock<std::mutex> lk(vpq->mtx);
                            vpq->cv.wait(lk, [&]{
                                return vpq->pkts.size() < 256 || !video_running || vpq->flush_requested;
                            });
                            if (video_running && !vpq->flush_requested) {
                                vpq->pkts.push(vpkt);
                                vpq->cv.notify_all();
                            } else {
                                av_packet_free(&vpkt);
                            }
                        }
                    }

                } else if (pkt->stream_index == audio_stream && a_codec_ctx && swr_ctx) {
                    AVPacket* apkt = av_packet_alloc();
                    if (apkt) {
                        av_packet_ref(apkt, pkt);
                        std::unique_lock<std::mutex> lk(apq->mtx);
                        if (apq->pkts.size() < 512) {
                            apq->pkts.push(apkt);
                            apq->cv.notify_one();
                        } else {
                            av_packet_free(&apkt);
                        }
                    }
                }
                av_packet_unref(pkt);
            }
        }

        // Termina il thread video decode
        {
            std::unique_lock<std::mutex> lk(vpq->mtx);
            while (!vpq->pkts.empty()) {
                av_packet_free(&vpq->pkts.front());
                vpq->pkts.pop();
            }
            vpq->done = true;
            vpq->cv.notify_all();
        }
        if (video_decode_thread.joinable()) video_decode_thread.join();

        // Termina il thread audio decode
        {
            std::unique_lock<std::mutex> lk(apq->mtx);
            while (!apq->pkts.empty()) {
                av_packet_free(&apq->pkts.front());
                apq->pkts.pop();
            }
            apq->done = true;
            apq->cv.notify_all();
        }
        if (audio_decode_thread.joinable()) audio_decode_thread.join();

        av_packet_free(&pkt);
        sws_freeContext(sws_ctx);
        if (swr_ctx) swr_free(&swr_ctx);
        avcodec_free_context(&v_codec_ctx);
        if (a_codec_ctx) avcodec_free_context(&a_codec_ctx);
        avformat_close_input(&fmt_ctx);
      } catch (...) {
          // Catch any unhandled exception: signal threads to exit and join them
          // before they go out of scope (avoids std::terminate on joinable std::thread destructor)
          video_running = false;
          if (vpq) { std::lock_guard<std::mutex> lk(vpq->mtx); vpq->done = true; vpq->cv.notify_all(); }
          if (apq) { std::lock_guard<std::mutex> lk(apq->mtx); apq->done = true; apq->cv.notify_all(); }
          if (video_decode_thread.joinable()) video_decode_thread.join();
          if (audio_decode_thread.joinable()) audio_decode_thread.join();
      }
    });
}

// --- GESTIONE PREFERITI CON PERCORSO COMPLETO ---
struct FavoriteGame {
    std::string game_id;        // "sistema/percorso/gioco.ext"
    std::string system;         // Sistema di origine (per boxart)
    std::string display_name;   // Nome gioco senza estensione
};

std::vector<FavoriteGame> favorites_list;

// --- NAMES SHOWN, PER LIST ---
// Which name a list shows for its games: the ROM file name, the game name (from the gamelist) or both.
// One setting per system, plus one each for FAVORITES, LAST PLAYED and every collection.
// Saved in launcher_options.txt ("names:<key>=rom|game|both"); a list without a line uses its default:
//   systems  -> the global options "Show game names (list)" / "Show ROM+game name (list)"
//   FAVORITES, LAST PLAYED, collections -> the game name.
std::string g_names_key;                     // key of the special list (FAVORITES...) being sorted: set by build_sf_aux_*
static bool names_key_special(const std::string& key) {
    return key == "FAVORITES" || key == "LAST PLAYED" || key.rfind("COLLECTION:", 0) == 0;
}
// 1=ROM name, 2=game name, 3=ROM + game name
static int names_eff_mode(const std::string& key) {
    auto it = names_per_view.find(key);
    if (it != names_per_view.end() && it->second >= 1 && it->second <= 3) return it->second;
    if (names_key_special(key)) return 2;
    return show_gamelist_both_names ? 3 : (show_gamelist_names ? 2 : 1);
}
void load_favs() {
    favorites_list.clear();
    favorites_list.reserve(256);
    std::ifstream f(base_p + "favorites.txt");
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty()) {
            // Normalizza il game_id se il sistema è duplicato (retrocompatibilità)
            size_t first_slash = line.find('/');
            if (first_slash != std::string::npos) {
                std::string sys = line.substr(0, first_slash);
                std::string rest = line.substr(first_slash + 1);
                
                // Controlla se il resto inizia con lo stesso sistema (duplicazione)
                std::string sys_with_slash = sys + "/";
                if (rest.find(sys_with_slash) == 0) {
                    // C'è duplicazione! Rimuovila
                    rest = rest.substr(sys_with_slash.length());
                    line = sys + "/" + rest;
                }
                
                // Ora procedi normalmente con il game_id normalizzato
                std::string game_name = line.substr(line.find_last_of('/') + 1);
                std::string display = game_name;
                size_t dot = display.find_last_of(".");
                if (dot != std::string::npos) display = display.substr(0, dot);
                favorites_list.push_back({line, sys, display});
            }
        }
    }
}

void save_favs() {
    std::ofstream f(base_p + "favorites.txt");
    for (const auto& fav : favorites_list) {
        f << fav.game_id << "\n";
    }
}

// --- COLLECTIONS ---
std::vector<std::string> collection_names;
std::map<std::string, std::vector<std::string>> collection_games;

void load_collections() {
    collection_names.clear();
    collection_games.clear();
    std::ifstream f(base_p + "collections.txt");
    if (!f) return;
    std::string line, current;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            current = line.substr(1, line.size() - 2);
            if (!current.empty() && collection_games.find(current) == collection_games.end()) {
                collection_names.push_back(current);
                collection_games[current] = {};
            }
        } else if (!current.empty()) {
            collection_games[current].push_back(line);
        }
    }
}

void save_collections() {
    std::ofstream f(base_p + "collections.txt");
    for (const auto& name : collection_names) {
        f << "[" << name << "]\n";
        for (const auto& gid : collection_games.at(name))
            f << gid << "\n";
    }
}

// Chiamato dopo load_superfolders() e load_collections():
// le collection elencate in SuperFolders.txt vengono nascoste dal carousel
// e rimosse da systems_in_superfolders (per non apparire come sistemi nei SF)
void compute_collections_in_superfolders() {
    collections_in_superfolders.clear();
    for (const auto& cname : collection_names) {
        if (systems_in_superfolders.count(cname)) {
            collections_in_superfolders.insert(cname);
            systems_in_superfolders.erase(cname);
        }
    }
}

std::vector<MenuItem> load_favorites_as_items() {
    std::vector<MenuItem> fav_items;
    fav_items.reserve(favorites_list.size());
    for (const auto& fav : favorites_list) {
        MenuItem m(fav.display_name, false);
        m.game_id = fav.game_id;
        fav_items.push_back(m);
    }
    return fav_items;
}

// --- LAST PLAYED ---
struct LastPlayedEntry {
    std::string game_id;
    std::string system;
    std::string display_name;
};

static const int LP_MAX_ENTRIES = 50;
std::vector<LastPlayedEntry> lastplayed_list;

void load_lastplayed() {
    lastplayed_list.clear();
    std::ifstream f("/sdcard/bin/AGSG_CCF_FE/lastplayed.txt");
    if (!f) return;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;
        std::string gid  = line.substr(0, t1);
        std::string sys  = line.substr(t1 + 1, t2 - t1 - 1);
        std::string disp = line.substr(t2 + 1);
        if (!gid.empty() && !sys.empty())
            lastplayed_list.push_back({gid, sys, disp});
    }
}

void save_lastplayed() {
    std::ofstream f("/sdcard/bin/AGSG_CCF_FE/lastplayed.txt");
    for (const auto& lp : lastplayed_list)
        f << lp.game_id << '\t' << lp.system << '\t' << lp.display_name << '\n';
}

void add_to_lastplayed(const std::string& game_id, const std::string& sys, const std::string& display) {
    lastplayed_list.erase(
        std::remove_if(lastplayed_list.begin(), lastplayed_list.end(),
            [&](const LastPlayedEntry& e){ return e.game_id == game_id; }),
        lastplayed_list.end());
    lastplayed_list.insert(lastplayed_list.begin(), {game_id, sys, display});
    if ((int)lastplayed_list.size() > LP_MAX_ENTRIES)
        lastplayed_list.resize(LP_MAX_ENTRIES);
    save_lastplayed();
}

std::vector<MenuItem> load_lastplayed_as_items() {
    std::vector<MenuItem> lp_items;
    lp_items.reserve(lastplayed_list.size());
    for (const auto& lp : lastplayed_list) {
        MenuItem m(lp.display_name, false);
        m.game_id = lp.game_id;
        lp_items.push_back(m);
    }
    return lp_items;
}

// --- USER PERSONAL RATINGS (separate XML storage) ---
std::map<std::string, int> user_ratings; // game_id -> 1..5, 0 means unset

// --- SORT / FILTER STATE (gamelist) ---
std::vector<MenuItem> gamelist_base_items; // copia originale prima di sort/filter
// Sort modes:
// 0=Name A-Z  1=Name Z-A  2=Year(old)  3=Year(new)
// 4=PersonalRating↓  5=PersonalRating↑  6=GlobalRating↓  7=GlobalRating↑  8=Genre
// 9=Play Order (nessun riordino: preserva l'ordine originale di gamelist_base_items —
//   usato come default per LAST PLAYED per mantenere l'ordine reale di lastplayed_list)
static const int SF_SORT_PLAYORDER = 9;
// 10=System A-Z (then game name): offered only in FAVORITES, where games of different systems are mixed
static const int SF_SORT_SYSTEM = 10;
static const int SF_SORT_SYSTEM_DESC = 11; // 11=System Z-A (then game name A-Z)
int  sf_sort_mode        = 0;
std::string sf_filter_genre;
std::string sf_filter_developer;
std::string sf_filter_publisher;
int  sf_filter_min_rating  = 0;   // 0 = nessun filtro (1..5)
int  sf_filter_min_grating = 0;   // 0 = nessun filtro; 1..5 → 0.2,0.4,0.6,0.8,1.0
bool sf_filter_cheevos     = false;
// Gamelist virtuale per favorites/lastplayed/collection (cross-sistema)
std::map<std::string, GameInfo> sf_aux_gl;
// Mappa lowercase_nome_item → game_id per il lookup rating nelle viste speciali
std::map<std::string, std::string> sf_item_gids;

// Converte la stringa rating della gamelist (es. "0.75") in float; -1 se assente/non parsable
static float parse_grating(const std::string& r) {
    if (r.empty()) return -1.0f;
    try { return std::stof(r); } catch (...) { return -1.0f; }
}

// Restituisce true se sort/filter non è ai valori default
static bool sf_is_active() {
    return sf_sort_mode != 0 || !sf_filter_genre.empty() || !sf_filter_developer.empty()
        || !sf_filter_publisher.empty() || sf_filter_min_rating > 0
        || sf_filter_min_grating > 0 || sf_filter_cheevos;
}
static void sf_reset() {
    sf_sort_mode = 0; sf_filter_genre.clear(); sf_filter_developer.clear();
    sf_filter_publisher.clear(); sf_filter_min_rating = 0;
    sf_filter_min_grating = 0; sf_filter_cheevos = false;
}
// Entering FAVORITES: default sort is A-Z, or the exact order of favorites.txt when auto sort is switched off.
static void sf_reset_favorites() {
    sf_reset();
    if (!favorites_auto_sort) sf_sort_mode = SF_SORT_PLAYORDER;
}
// Entering a system: default sort is A-Z, or the exact gamelist.xml order when auto sort is switched off for that system.
static void sf_reset_system(const std::string& sys) {
    sf_reset();
    if (auto_sort_off_systems.count(sys)) sf_sort_mode = SF_SORT_PLAYORDER;
}

static std::string user_ratings_path() {
    return base_p + "user_ratings.xml";
}

static std::string xml_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out += c; break;
        }
    }
    return out;
}

static std::string extract_attr(const std::string& tag, const std::string& attr) {
    std::string needle = attr + "=\"";
    size_t p = tag.find(needle);
    if (p == std::string::npos) return "";
    p += needle.size();
    size_t e = tag.find('"', p);
    if (e == std::string::npos) return "";
    return tag.substr(p, e - p);
}

static std::string xml_unescape(const std::string& s);

void load_user_ratings() {
    user_ratings.clear();
    std::ifstream f(user_ratings_path());
    if (!f.is_open()) return;
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();

    size_t pos = 0;
    while (pos < content.size()) {
        size_t gs = content.find("<game", pos);
        if (gs == std::string::npos) break;
        size_t ge = content.find('>', gs);
        if (ge == std::string::npos) break;
        std::string tag = content.substr(gs, ge - gs + 1);
        std::string id = xml_unescape(extract_attr(tag, "id"));
        std::string val = extract_attr(tag, "value");
        if (!id.empty() && !val.empty()) {
            try {
                int v = std::stoi(val);
                if (v >= 1 && v <= 5) user_ratings[id] = v;
            } catch (...) {}
        }
        pos = ge + 1;
    }
}

void save_user_ratings() {
    const std::string path = user_ratings_path();
    const std::string tmp = path + ".tmp";
    std::ofstream f(tmp);
    if (!f.is_open()) return;
    f << "<ratings>\n";
    for (const auto& kv : user_ratings) {
        if (kv.second < 1 || kv.second > 5) continue;
        f << "  <game id=\"" << xml_escape(kv.first) << "\" value=\"" << kv.second << "\"/>\n";
    }
    f << "</ratings>\n";
    f.close();
    std::rename(tmp.c_str(), path.c_str());
}

static int get_user_rating(const std::string& game_id) {
    auto it = user_ratings.find(game_id);
    if (it != user_ratings.end()) return it->second;
    // Fallback: prova con solo sistema/nomefile (ignora sottocartelle intermedie)
    // utile quando il game_id in favorites include un subfolder (es. Amiga/0/file.lha)
    // ma il rating era stato impostato con la vista radice (Amiga/file.lha)
    size_t first_slash = game_id.find('/');
    size_t last_slash  = game_id.rfind('/');
    if (first_slash != std::string::npos && last_slash != first_slash) {
        std::string fallback = game_id.substr(0, first_slash + 1) + game_id.substr(last_slash + 1);
        auto it2 = user_ratings.find(fallback);
        if (it2 != user_ratings.end()) return it2->second;
    }
    return 0;
}

static void set_user_rating(const std::string& game_id, int rating) {
    if (game_id.empty()) return;
    if (rating < 0) rating = 0;
    if (rating > 5) rating = 5;
    if (rating == 0) user_ratings.erase(game_id);
    else user_ratings[game_id] = rating;
    save_user_ratings();
}

static std::string build_selected_game_id(const std::vector<MenuItem>& items, int selected,
                                          bool in_favorites, bool in_lastplayed,
                                          const std::string& current_sys, const std::string& current_rel,
                                          bool in_collection = false, const std::string& current_collection_name = "") {
    if (selected < 0 || selected >= (int)items.size()) return "";
    if (items[selected].is_dir) return "";

    // Per viste speciali usa items[selected].game_id (impostato da load_*_as_items e
    // build_collection_items; viaggia con l'item durante sort/filter, evitando
    // la desincronizzazione con favorites_list[selected] / lastplayed_list[selected] / gids[selected]).
    if ((in_favorites || in_lastplayed || in_collection) && !items[selected].game_id.empty())
        return items[selected].game_id;
    if (in_collection) return ""; // item senza game_id (cartella?)


    if (current_sys.empty()) return "";
    std::string rel_path;
    std::string prefix = "/" + current_sys;
    if (current_rel.rfind(prefix, 0) == 0)
        rel_path = current_rel.substr(prefix.length());
    return current_sys + rel_path + "/" + items[selected].name;
}

// Estrae sistema e nome file da un game_id per uso in collezioni/preferiti
static void split_game_id(const std::string& gid, std::string& out_sys, std::string& out_fname) {
    size_t sl = gid.find('/');
    out_sys = (sl != std::string::npos) ? gid.substr(0, sl) : "";
    size_t last_sl = gid.rfind('/');
    out_fname = (last_sl != std::string::npos) ? gid.substr(last_sl + 1) : gid;
}

// Ricava da un game_id il current_rel equivalente da passare a find_game_media.
// "Atari 2600/GSG Atari/game.rom" → "/Atari 2600/GSG Atari"
// "Atari 2600/game.rom"           → "/Atari 2600"  (nessuna subfolder, lookup root)
static std::string game_id_to_cur_rel(const std::string& gid) {
    size_t last_sl = gid.rfind('/');
    if (last_sl == std::string::npos) return "";
    return "/" + gid.substr(0, last_sl);   // tutto tranne il filename
}

static std::string format_release_date(const std::string& raw) {
    std::string d;
    for (char c : raw) if (isdigit((unsigned char)c)) d += c;
    if (d.size() >= 8) {
        return d.substr(0, 4) + "-" + d.substr(4, 2) + "-" + d.substr(6, 2);
    }
    return raw;
}

static std::string format_external_rating(const std::string& raw) {
    if (raw.empty()) return "N/A";
    try {
        double r = std::stod(raw);
        if (r <= 1.0) r *= 5.0;
        else if (r > 5.0 && r <= 100.0) r /= 20.0;
        if (r < 0.0) r = 0.0;
        if (r > 5.0) r = 5.0;
        char buf[32];
        snprintf(buf, sizeof(buf), "%.1f/5", r);
        return std::string(buf);
    } catch (...) {
        return raw;
    }
}

static void draw_star_rating(SDL_Renderer* renderer, int rating, int x, int y, int sz = 15) {
    for (int i = 0; i < 5; i++) {
        SDL_Texture* tex = (i < rating) ? tex_star_filled : tex_star_empty;
        SDL_Rect dst = { x + i * (sz + 2), y, sz, sz };
        if (tex) {
            SDL_RenderCopy(renderer, tex, NULL, &dst);
        } else {
            // fallback testo se le immagini non sono disponibili
            SDL_SetRenderDrawColor(renderer, 255, 220, 80, 255);
            SDL_RenderFillRect(renderer, &dst);
        }
    }
}

// --- GAMELIST.XML PARSER ---
// Mappa: filename (lowercase, senza estensione) -> GameInfo
std::map<std::string, GameInfo> current_gamelist;
// Cache gamelists per sistema
std::map<std::string, std::map<std::string, GameInfo>> gamelist_cache;
std::string gamelist_roms_base; // salvato per uso in find_game_info_for_system

static std::string xml_unescape(const std::string& s) {
    std::string out; out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '&' && i + 1 < s.size()) {
            if (s.compare(i, 5, "&amp;") == 0) { out += '&'; i += 4; }
            else if (s.compare(i, 4, "&lt;") == 0) { out += '<'; i += 3; }
            else if (s.compare(i, 4, "&gt;") == 0) { out += '>'; i += 2; }
            else if (s.compare(i, 6, "&quot;") == 0) { out += '"'; i += 5; }
            else if (s.compare(i, 6, "&apos;") == 0) { out += '\''; i += 5; }
            else out += s[i];
        } else {
            out += s[i];
        }
    }
    return out;
}

static std::string extract_tag(const std::string& xml, const std::string& tag) {
    std::string open = "<" + tag + ">";
    std::string close = "</" + tag + ">";
    size_t start = xml.find(open);
    if (start == std::string::npos) return "";
    start += open.size();
    size_t end = xml.find(close, start);
    if (end == std::string::npos) return "";
    return xml_unescape(xml.substr(start, end - start));
}

// Parsa un gamelist.xml e inserisce le entry nella mappa dest.
// Le entry già presenti in dest non vengono sovrascritte (chiama con la mappa
// vuota per un caricamento da zero; chiamala di nuovo con la mappa già popolata
// per fare un merge dove le nuove entry vincono su quelle esistenti).
static int g_gl_order = 0;   // grows across files: entries of a subfolder gamelist come after the root ones
static void parse_gamelist_into(std::map<std::string, GameInfo>& dest,
                                 const std::string& gl_path) {
    std::ifstream f(gl_path);
    if (!f.is_open()) return;

    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();

    size_t pos = 0;
    while (pos < content.size()) {
        size_t game_start = content.find("<game", pos);
        if (game_start == std::string::npos) break;
        char nc = (game_start + 5 < content.size()) ? content[game_start + 5] : 0;
        if (nc != '>' && nc != ' ' && nc != '\t' && nc != '\n' && nc != '\r')
            { pos = game_start + 5; continue; }
        size_t game_end = content.find("</game>", game_start);
        if (game_end == std::string::npos) break;
        game_end += 7;

        std::string block = content.substr(game_start, game_end - game_start);

        GameInfo gi;
        gi.path        = extract_tag(block, "path");
        gi.name        = extract_tag(block, "name");
        gi.desc        = extract_tag(block, "desc");
        gi.image       = extract_tag(block, "image");
        gi.video       = extract_tag(block, "video");
        gi.genre       = extract_tag(block, "genre");
        gi.developer   = extract_tag(block, "developer");
        gi.publisher   = extract_tag(block, "publisher");
        gi.players     = extract_tag(block, "players");
        gi.rating      = extract_tag(block, "rating");
        gi.releasedate = extract_tag(block, "releasedate");
        gi.cheevos     = (extract_tag(block, "cheevos") == "1");
        gi.order       = g_gl_order++;

        // Chiave: filename senza path e senza estensione, lowercase
        std::string key = gi.path;
        if (key.size() > 2 && key[0] == '.' && key[1] == '/') key = key.substr(2);
        size_t last_slash = key.find_last_of('/');
        if (last_slash != std::string::npos) key = key.substr(last_slash + 1);
        size_t dot = key.find_last_of('.');
        if (dot != std::string::npos) key = key.substr(0, dot);
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);

        if (!key.empty())
            dest[key] = gi;   // le entry più recenti vincono (merge)

        pos = game_end;
    }
}

// Carica il gamelist del sistema e, se current_rel punta a una subfolder,
// fa merge del gamelist di quella subfolder sopra (le sue entry vincono).
// Uso: load_gamelist(roms_base + "/" + sys) oppure
//      load_gamelist(roms_base + "/" + sys, roms_base + current_rel)
void load_gamelist(const std::string& system_path,
                   const std::string& subfolder_path = "") {
    current_gamelist.clear();
    // 1. Carica sempre il gamelist root del sistema
    parse_gamelist_into(current_gamelist, system_path + "/gamelist.xml");
    // 2. Se siamo in una subfolder diversa dalla root, carica anche il suo
    //    gamelist e fa merge sopra (le entry della subfolder hanno priorità)
    if (!subfolder_path.empty() && subfolder_path != system_path) {
        parse_gamelist_into(current_gamelist, subfolder_path + "/gamelist.xml");
    }
}

// Rimuove la voce di un gioco da gamelist.xml (dato il path della cartella sistema e il filename ROM)
static void remove_from_gamelist_xml(const std::string& system_path, const std::string& rom_filename) {
    std::string gl_path = system_path + "/gamelist.xml";
    std::ifstream f(gl_path);
    if (!f.is_open()) return;
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();

    // Match by full filename WITH extension (lowercase) — prevents false matches on shared base names
    std::string key = rom_filename;
    std::transform(key.begin(), key.end(), key.begin(), ::tolower);

    std::string result;
    size_t pos = 0;
    while (pos < content.size()) {
        size_t gs = content.find("<game", pos);
        if (gs == std::string::npos) { result += content.substr(pos); break; }
        char nc = (gs + 5 < content.size()) ? content[gs + 5] : 0;
        if (nc != '>' && nc != ' ' && nc != '\t' && nc != '\n' && nc != '\r')
            { result += content.substr(pos, gs - pos + 5); pos = gs + 5; continue; }
        result += content.substr(pos, gs - pos);
        size_t ge = content.find("</game>", gs);
        if (ge == std::string::npos) { result += content.substr(gs); break; }
        ge += 7;
        std::string block = content.substr(gs, ge - gs);
        std::string path_val = extract_tag(block, "path");
        // Extract just the filename from the path (strip any leading ./ or directory components)
        std::string fname = path_val;
        size_t sl = fname.rfind('/'); if (sl != std::string::npos) fname = fname.substr(sl + 1);
        if (fname.size() > 2 && fname[0] == '.' && fname[1] == '/') fname = fname.substr(2);
        std::transform(fname.begin(), fname.end(), fname.begin(), ::tolower);
        if (fname != key) result += block; // keep; else skip (delete exact match)
        pos = ge;
    }
    std::ofstream out(gl_path);
    if (out.is_open()) out << result;
}

// Carica e mette in cache il gamelist di un sistema specifico.
// Mergia anche i gamelist presenti nelle sottocartelle immediate, così
// find_game_info_for_system trova i giochi dei subfolder senza bisogno
// di conoscere la sottocartella specifica.
const std::map<std::string, GameInfo>& get_system_gamelist(const std::string& system) {
    auto it = gamelist_cache.find(system);
    if (it != gamelist_cache.end()) return it->second;
    // Salva current_gamelist e carica root gamelist
    std::map<std::string, GameInfo> old = current_gamelist;
    std::string sys_path = gamelist_roms_base + "/" + system;
    load_gamelist(sys_path);
    // Mergia anche i gamelist nelle sottocartelle immediate.
    // Usa d_type invece di stat() per evitare una syscall per ogni ROM:
    // su FAT32/ext4/exFAT (tipici della GSG) d_type è sempre valorizzato.
    // stat() viene usato solo come fallback quando d_type == DT_UNKNOWN.
    DIR* dir = opendir(sys_path.c_str());
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            bool is_dir = false;
            if (ent->d_type == DT_DIR) {
                is_dir = true;
            } else if (ent->d_type == DT_UNKNOWN) {
                struct stat st;
                std::string sub_path = sys_path + "/" + ent->d_name;
                if (stat(sub_path.c_str(), &st) == 0 && S_ISDIR(st.st_mode))
                    is_dir = true;
            }
            if (is_dir)
                parse_gamelist_into(current_gamelist, sys_path + "/" + ent->d_name + "/gamelist.xml");
        }
        closedir(dir);
    }
    gamelist_cache[system] = current_gamelist;
    current_gamelist = old;
    return gamelist_cache[system];
}

// --- SYSTEMS_DESC.XML PARSER ---
// Mappa: system name (lowercase) -> description / fullname
std::map<std::string, std::string> systems_desc;
std::map<std::string, std::string> systems_fullname; // folder_name(lower) -> display name

// --- SYSTEMS_ORDER.XML ---

void load_systems_order() {
    systems_custom_order.clear();
    // Cerca nella stessa directory di systems_desc.xml
    std::string path = base_p + "systems_order.xml";
    std::ifstream f(path);
    if (!f.is_open()) return;
    std::string line;
    while (std::getline(f, line)) {
        // Rimuovi spazi/CR
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
        while (!line.empty() && line.front() == ' ') line = line.substr(1);
        if (line.empty() || line[0] == '#') continue;
        // Accetta sia <system>nome</system> che righe plain
        if (line.rfind("<system>", 0) == 0) {
            size_t e = line.find("</system>");
            if (e != std::string::npos)
                line = line.substr(8, e - 8);
            else
                line = line.substr(8);
        }
        if (!line.empty()) systems_custom_order.push_back(line);
    }
}

// Comparatore per l'ordinamento dei sistemi secondo system_sort_order
static bool compare_systems(const MenuItem& a, const MenuItem& b) {
    if (system_sort_order == 1) {
        // Ordine per nome cartella (case-insensitive)
        std::string fa = a.name, fb = b.name;
        std::transform(fa.begin(), fa.end(), fa.begin(), ::tolower);
        std::transform(fb.begin(), fb.end(), fb.begin(), ::tolower);
        return fa < fb;
    }
    // Default (0 o 2 non gestito qui): ordine per nome sistema
    std::string da = get_system_fullname(a.name);
    std::string db = get_system_fullname(b.name);
    std::transform(da.begin(), da.end(), da.begin(), ::tolower);
    std::transform(db.begin(), db.end(), db.begin(), ::tolower);
    return da < db;
}

void load_systems_desc() {
    systems_desc.clear();
    systems_fullname.clear();
    std::string path = theme_p() + "systems_desc.xml";
    std::ifstream f(path);
    if (!f.is_open()) {
        path = base_p + "systems_desc.xml";
        f.open(path);
        if (!f.is_open()) return;
    }
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    size_t pos = 0;
    while (pos < content.size()) {
        size_t gs = content.find("<game", pos);
        if (gs == std::string::npos) break;
        char nc2 = (gs + 5 < content.size()) ? content[gs + 5] : 0;
        if (nc2 != '>' && nc2 != ' ' && nc2 != '\t' && nc2 != '\n' && nc2 != '\r')
            { pos = gs + 5; continue; }
        size_t ge = content.find("</game>", gs);
        if (ge == std::string::npos) break;
        ge += 7;
        std::string block = content.substr(gs, ge - gs);
        std::string name = extract_tag(block, "name");
        std::string desc = extract_tag(block, "desc");
        std::string fullname = extract_tag(block, "fullname");
        if (!name.empty()) {
            std::string key = name;
            std::transform(key.begin(), key.end(), key.begin(), ::tolower);
            systems_desc[key] = desc;
            if (!fullname.empty())
                systems_fullname[key] = fullname;
        }
        pos = ge;
    }
}

std::string get_system_desc(const std::string& sys_name) {
    std::string key = sys_name;
    std::transform(key.begin(), key.end(), key.begin(), ::tolower);
    auto it = systems_desc.find(key);
    return (it != systems_desc.end()) ? it->second : "";
}

// Restituisce il nome visualizzato del sistema: <fullname> se definito, altrimenti il nome cartella
std::string get_system_fullname(const std::string& sys_name) {
    std::string key = sys_name;
    std::transform(key.begin(), key.end(), key.begin(), ::tolower);
    auto it = systems_fullname.find(key);
    return (it != systems_fullname.end()) ? it->second : sys_name;
}

const GameInfo* find_game_info(const std::string& game_name) {
    std::string key = game_name;
    std::transform(key.begin(), key.end(), key.begin(), ::tolower);
    auto it = current_gamelist.find(key);
    if (it != current_gamelist.end()) return &it->second;
    return nullptr;
}

// Cerca info gioco nel gamelist di un sistema specifico (per favoriti)
const GameInfo* find_game_info_for_system(const std::string& system, const std::string& game_name) {
    const auto& gl = get_system_gamelist(system);
    std::string key = game_name;
    std::transform(key.begin(), key.end(), key.begin(), ::tolower);
    auto it = gl.find(key);
    if (it != gl.end()) return &it->second;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Costruisce sf_aux_gl e sf_item_gids per le viste speciali (fav/lp/col).
// Chiave in sf_aux_gl = lowercase del nome visualizzato nell'item
//   Favorites/LastPlayed: display_name (già privo di estensione)
//   Collections:         stem del filename (senza estensione)
// ---------------------------------------------------------------------------
static void build_sf_aux_for_favs() {
    g_names_key = "FAVORITES";
    sf_aux_gl.clear(); sf_item_gids.clear();
    for (const auto& fav : favorites_list) {
        std::string sys, fname;
        split_game_id(fav.game_id, sys, fname);
        std::string stem = fname;
        size_t dot = stem.rfind('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        std::string key = fav.display_name;
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);
        sf_item_gids[key] = fav.game_id;
        const GameInfo* gi = find_game_info_for_system(sys, stem);
        if (gi) sf_aux_gl[key] = *gi;
    }
}

static void build_sf_aux_for_lp() {
    g_names_key = "LAST PLAYED";
    sf_aux_gl.clear(); sf_item_gids.clear();
    for (const auto& lp : lastplayed_list) {
        std::string sys, fname;
        split_game_id(lp.game_id, sys, fname);
        std::string stem = fname;
        size_t dot = stem.rfind('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        std::string key = lp.display_name;
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);
        sf_item_gids[key] = lp.game_id;
        const GameInfo* gi = find_game_info_for_system(sys, stem);
        if (gi) sf_aux_gl[key] = *gi;
    }
}

static void build_sf_aux_for_col(const std::string& col_name) {
    g_names_key = "COLLECTION:" + col_name;
    sf_aux_gl.clear(); sf_item_gids.clear();
    if (!collection_games.count(col_name)) return;
    for (const auto& gid : collection_games.at(col_name)) {
        std::string sys, fname;
        split_game_id(gid, sys, fname);
        std::string stem = fname;
        size_t dot = stem.rfind('.');
        if (dot != std::string::npos) stem = stem.substr(0, dot);
        std::string key = stem;
        std::transform(key.begin(), key.end(), key.begin(), ::tolower);
        sf_item_gids[key] = gid;
        const GameInfo* gi = find_game_info_for_system(sys, stem);
        if (gi) sf_aux_gl[key] = *gi;
    }
}

// Funzione helper per word-wrap di una descrizione
std::vector<std::string> wrap_text(TTF_Font* font, const std::string& text, int max_w) {
    std::vector<std::string> lines;
    if (text.empty()) return lines;

    // Sostituisci newline con spazi per wrapping uniforme
    std::string clean = text;
    for (char& c : clean) { if (c == '\n' || c == '\r') c = ' '; }
    // Rimuovi spazi multipli
    std::string collapsed;
    bool last_space = false;
    for (char c : clean) {
        if (c == ' ') { if (!last_space) { collapsed += c; last_space = true; } }
        else { collapsed += c; last_space = false; }
    }

    std::istringstream iss(collapsed);
    std::string word;
    std::string current_line;
    while (iss >> word) {
        std::string test = current_line.empty() ? word : current_line + " " + word;
        int tw = 0;
        if (font) {
            SDL_Surface* s = ttf_render_text_blended(font, test, {255,255,255,255});
            if (s) { tw = s->w; SDL_FreeSurface(s); }
        } else {
            tw = (int)test.size() * 10;
        }
        if (tw > max_w && !current_line.empty()) {
            lines.push_back(current_line);
            current_line = word;
        } else {
            current_line = test;
        }
    }
    if (!current_line.empty()) lines.push_back(current_line);
    return lines;
}

// Ri-ordina items alfabeticamente per nome visualizzato (gamelist o filename)
// Usata quando show_gamelist_names e' attivo, dopo aver caricato il gamelist
static void sort_items_by_display_name(std::vector<MenuItem>& items,
                                       const std::map<std::string, GameInfo>& gl) {
    std::sort(items.begin(), items.end(), [&gl](const MenuItem& a, const MenuItem& b) {
        if (a.is_dir != b.is_dir) return a.is_dir; // cartelle prima
        auto get_key = [&gl](const MenuItem& m) -> std::string {
            std::string k = m.name;
            if (!m.is_dir) {
                size_t dot = k.find_last_of('.');
                if (dot != std::string::npos) k = k.substr(0, dot);
                std::string low = k;
                std::transform(low.begin(), low.end(), low.begin(), ::tolower);
                auto it = gl.find(low);
                if (it != gl.end() && !it->second.name.empty()) k = it->second.name;
            }
            std::transform(k.begin(), k.end(), k.begin(), ::tolower);
            return k;
        };
        return get_key(a) < get_key(b);
    });
}

// ---------------------------------------------------------------------------
// apply_sort_filter — ricostruisce items da gamelist_base_items applicando
// lo stato corrente di sf_sort_mode e sf_filter_*.
// Chiamare dopo ogni cambio di sort/filter e ogni volta che si entra in un
// sistema (dopo aver impostato gamelist_base_items).
// ---------------------------------------------------------------------------
static void apply_sort_filter(std::vector<MenuItem>& items,
                               const std::map<std::string, GameInfo>& gl,
                               const std::string& cur_sys,
                               const std::string& cur_rel) {
    // Chiave gamelist: stem senza estensione, lowercase
    auto gl_key_fn = [](const std::string& filename) -> std::string {
        std::string k = filename;
        size_t dot = k.find_last_of('.');
        if (dot != std::string::npos) k = k.substr(0, dot);
        std::transform(k.begin(), k.end(), k.begin(), ::tolower);
        return k;
    };

    // Percorso relativo alla root del sistema (es. "" o "/subfolder")
    std::string rel_path;
    if (!cur_sys.empty()) {
        std::string prefix = "/" + cur_sys;
        if (cur_rel.rfind(prefix, 0) == 0)
            rel_path = cur_rel.substr(prefix.length());
    }

    // Recupera GameInfo per un item
    auto get_gi = [&](const MenuItem& m) -> const GameInfo* {
        auto it = gl.find(gl_key_fn(m.name));
        return (it != gl.end()) ? &it->second : nullptr;
    };

    // Ottieni game_id per il lookup rating personale.
    // Viste normali: costruisce "sys/relpath/filename".
    // Viste speciali (cur_sys==""): cerca in sf_item_gids (popolato da build_sf_aux_*).
    auto get_rating_gid = [&](const MenuItem& m) -> std::string {
        if (!cur_sys.empty()) return cur_sys + rel_path + "/" + m.name;
        std::string key = gl_key_fn(m.name);
        auto it2 = sf_item_gids.find(key);
        return (it2 != sf_item_gids.end()) ? it2->second : "";
    };

    // Display name per il sort (gamelist se show_gamelist_names/show_gamelist_both_names, altrimenti stem)
    const int sort_names_mode = names_eff_mode(cur_sys.empty() ? g_names_key : cur_sys);
    auto sort_name = [&](const MenuItem& m) -> std::string {
        if (sort_names_mode != 1) {
            const GameInfo* gi = get_gi(m);
            if (gi && !gi->name.empty()) {
                std::string n = gi->name;
                std::transform(n.begin(), n.end(), n.begin(), ::tolower);
                return n;
            }
        }
        std::string n = m.name;
        size_t dot = n.find_last_of('.');
        if (dot != std::string::npos) n = n.substr(0, dot);
        std::transform(n.begin(), n.end(), n.begin(), ::tolower);
        return n;
    };

    std::vector<MenuItem> dirs, games;
    for (const auto& m : gamelist_base_items) {
        if (m.is_dir) { dirs.push_back(m); continue; }

        const GameInfo* gi = get_gi(m);

        // --- FILTRI ---
        if (!sf_filter_genre.empty()) {
            if (!gi || gi->genre != sf_filter_genre) continue;
        }
        if (!sf_filter_developer.empty()) {
            if (!gi || gi->developer != sf_filter_developer) continue;
        }
        if (!sf_filter_publisher.empty()) {
            if (!gi || gi->publisher != sf_filter_publisher) continue;
        }
        if (sf_filter_min_rating > 0) {
            std::string gid = get_rating_gid(m);
            if (get_user_rating(gid) < sf_filter_min_rating) continue;
        }
        if (sf_filter_min_grating > 0) {
            // Soglie: 1→0.2, 2→0.4, 3→0.6, 4→0.8, 5→1.0
            float thresh = sf_filter_min_grating * 0.2f;
            float gr = gi ? parse_grating(gi->rating) : -1.0f;
            if (gr < thresh) continue;
        }
        if (sf_filter_cheevos) {
            if (!gi || !gi->cheevos) continue;
        }

        games.push_back(m);
    }

    // --- SORT ---
    switch (sf_sort_mode) {
        case 0: // Nome A→Z
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                return sort_name(a) < sort_name(b);
            });
            break;
        case 1: // Nome Z→A
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                return sort_name(a) > sort_name(b);
            });
            break;
        case 2: // Anno ↑
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                const GameInfo* ga = get_gi(a); const GameInfo* gb = get_gi(b);
                std::string ya = (ga && ga->releasedate.size() >= 4) ? ga->releasedate.substr(0, 4) : "0000";
                std::string yb = (gb && gb->releasedate.size() >= 4) ? gb->releasedate.substr(0, 4) : "0000";
                if (ya != yb) return ya < yb;
                return sort_name(a) < sort_name(b);
            });
            break;
        case 3: // Anno ↓
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                const GameInfo* ga = get_gi(a); const GameInfo* gb = get_gi(b);
                std::string ya = (ga && ga->releasedate.size() >= 4) ? ga->releasedate.substr(0, 4) : "0000";
                std::string yb = (gb && gb->releasedate.size() >= 4) ? gb->releasedate.substr(0, 4) : "0000";
                if (ya != yb) return ya > yb;
                return sort_name(a) < sort_name(b);
            });
            break;
        case 4: // Personal Rating ↓
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                int ra = get_user_rating(get_rating_gid(a));
                int rb = get_user_rating(get_rating_gid(b));
                if (ra != rb) return ra > rb;
                return sort_name(a) < sort_name(b);
            });
            break;
        case 5: // Personal Rating ↑
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                int ra = get_user_rating(get_rating_gid(a));
                int rb = get_user_rating(get_rating_gid(b));
                if (ra != rb) return ra < rb;
                return sort_name(a) < sort_name(b);
            });
            break;
        case 6: // Global Rating ↓
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                const GameInfo* ga = get_gi(a); const GameInfo* gb = get_gi(b);
                float ra = ga ? parse_grating(ga->rating) : -1.0f;
                float rb = gb ? parse_grating(gb->rating) : -1.0f;
                if (ra != rb) return ra > rb;
                return sort_name(a) < sort_name(b);
            });
            break;
        case 7: // Global Rating ↑
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                const GameInfo* ga = get_gi(a); const GameInfo* gb = get_gi(b);
                float ra = ga ? parse_grating(ga->rating) : -1.0f;
                float rb = gb ? parse_grating(gb->rating) : -1.0f;
                // Giochi senza rating vanno in fondo anche in ordine ascendente
                if ((ra < 0) != (rb < 0)) return rb < 0;
                if (ra != rb) return ra < rb;
                return sort_name(a) < sort_name(b);
            });
            break;
        case 8: // Genere
            std::sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                const GameInfo* ga = get_gi(a); const GameInfo* gb = get_gi(b);
                std::string sa = ga ? ga->genre : ""; std::string sb = gb ? gb->genre : "";
                if (sa != sb) return sa < sb;
                return sort_name(a) < sort_name(b);
            });
            break;
        case SF_SORT_PLAYORDER: // Play Order — nessun riordino, preserva l'ordine originale
            // In a system's list the "original" order is the one of gamelist.xml (games without an entry go last, in their original order)
            if (!cur_sys.empty())
                std::stable_sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                    const GameInfo* ga = get_gi(a); const GameInfo* gb = get_gi(b);
                    return (ga ? ga->order : INT_MAX) < (gb ? gb->order : INT_MAX);
                });
            break;
        case SF_SORT_SYSTEM:
        case SF_SORT_SYSTEM_DESC: { // Sistema A→Z / Z→A (nome della cartella del sistema), poi nome del gioco (sempre A→Z)
            const bool sys_desc = (sf_sort_mode == SF_SORT_SYSTEM_DESC);
            auto sys_key = [&](const MenuItem& m) -> std::string {
                std::string sy = cur_sys, fn;
                if (!m.game_id.empty()) split_game_id(m.game_id, sy, fn);
                std::transform(sy.begin(), sy.end(), sy.begin(), ::tolower);
                return sy;
            };
            std::stable_sort(games.begin(), games.end(), [&](const MenuItem& a, const MenuItem& b) {
                std::string sa = sys_key(a), sb = sys_key(b);
                if (sa != sb) return sys_desc ? (sa > sb) : (sa < sb);
                return sort_name(a) < sort_name(b);
            });
            break;
        }
    }

    // Cartelle sempre prima, poi giochi ordinati/filtrati
    items.clear();
    items.insert(items.end(), dirs.begin(), dirs.end());
    items.insert(items.end(), games.begin(), games.end());
}

// --- SORT / FILTER MENU ---
// --- SORT / FILTER MENU ---
// Aperto con SETTINGS (btn 13) nella gamelist.
// Ritorna true se l'utente ha modificato sort o filtri.
// Usare current_gamelist per costruire le liste dinamiche di genere/developer/publisher.
static bool show_sort_filter_menu(SDL_Renderer* renderer, const std::string& font_path,
                                   SDL_Texture* bg_tex,
                                   const std::map<std::string, GameInfo>& gl,
                                   bool is_favorites = false,
                                   const std::string& names_key = "") {
    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    if (font_cache.find(22) == font_cache.end()) font_cache[22] = ttf_open_font(font_path, 22);
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;
    TTF_Font* f22 = font_cache.count(22) ? font_cache[22] : nullptr;
    if (!f18 && !f22) return false;
    TTF_Font* fT = f22 ? f22 : f18;
    TTF_Font* fS = f18 ? f18 : f22;

    // --- Costruzione liste dinamiche da gamelist ---
    std::vector<std::string> genres     = {""};  // "" = Tutti
    std::vector<std::string> developers = {""};
    std::vector<std::string> publishers = {""};
    {
        std::set<std::string> gs, ds, ps;
        for (const auto& kv : gl) {
            if (!kv.second.genre.empty())     gs.insert(kv.second.genre);
            if (!kv.second.developer.empty()) ds.insert(kv.second.developer);
            if (!kv.second.publisher.empty()) ps.insert(kv.second.publisher);
        }
        genres.insert(genres.end(), gs.begin(), gs.end());
        developers.insert(developers.end(), ds.begin(), ds.end());
        publishers.insert(publishers.end(), ps.begin(), ps.end());
    }

    // Posizione corrente nei vettori per i filtri
    auto vec_idx = [](const std::vector<std::string>& v, const std::string& s) -> int {
        for (int i = 0; i < (int)v.size(); i++) if (v[i] == s) return i;
        return 0;
    };
    int gi_idx   = vec_idx(genres,     sf_filter_genre);
    int di_idx   = vec_idx(developers, sf_filter_developer);
    int pi_idx   = vec_idx(publishers, sf_filter_publisher);
    int min_rat  = sf_filter_min_rating;
    int min_grat = sf_filter_min_grating;
    bool cheevos_f = sf_filter_cheevos;
    int sort_m   = sf_sort_mode;

    // Labels tab SORT
    static const char* sort_labels[] = {
        "Name A -> Z", "Name Z -> A",
        "Year: Oldest first", "Year: Newest first",
        "Personal Rating (high to low)",
        "Personal Rating (low to high)",
        "Global Rating (high to low)",
        "Global Rating (low to high)",
        "Genre",
        "Play Order (original)",
        "System A -> Z",         // only offered in FAVORITES
        "System Z -> A"          // only offered in FAVORITES
    };
    // Rows of the SORT tab: each one is a sort mode, or ROW_TOGGLE (FAVORITES only: auto sort on/off).
    // In FAVORITES the two System sorts come first, then the on/off switch, then the usual sorts.
    // A system's list has the same switch (off = exact order of gamelist.xml), as its first row.
    const int ROW_TOGGLE = -1;
    const bool is_system_list = !is_favorites && !names_key.empty() && !names_key_special(names_key);
    const bool has_toggle = is_favorites || is_system_list;
    bool auto_on = is_favorites ? favorites_auto_sort : !auto_sort_off_systems.count(names_key);
    std::vector<int> rows;
    if (is_favorites) { rows.push_back(SF_SORT_SYSTEM); rows.push_back(SF_SORT_SYSTEM_DESC); }
    if (has_toggle) rows.push_back(ROW_TOGGLE);
    for (int m = 0; m < 10; m++) rows.push_back(m);
    const int N_SORTS = (int)rows.size();
    bool auto_sort_changed = false;

    // Labels tab FILTER
    const char* filter_labels[] = {
        "Genre", "Developer", "Publisher",
        "Min. Personal Rating", "Min. Global Rating",
        "RetroAchievements only",
        "Names shown (this list)"
    };
    const int N_FILTERS = 7;
    // Names shown in this list: 0=default, 1=ROM name, 2=game name, 3=ROM + game name
    const bool names_special = names_key_special(names_key);
    int nm_val = 0;
    { auto it = names_per_view.find(names_key); if (it != names_per_view.end()) nm_val = it->second; }
    if (names_special && nm_val == 0) nm_val = 2;                    // special lists: the game name is the default
    const std::vector<int> nm_cycle = names_special ? std::vector<int>{2, 1, 3} : std::vector<int>{0, 1, 2, 3};
    auto nm_step = [&](int dir) {
        int k = 0; for (int i = 0; i < (int)nm_cycle.size(); i++) if (nm_cycle[i] == nm_val) k = i;
        nm_val = nm_cycle[(k + dir + (int)nm_cycle.size()) % (int)nm_cycle.size()];
    };
    bool names_changed = false;

    int tab = 0; // 0=ORDINA 1=FILTRA
    int sel = 0; // selezione tab ORDINA (riga del sort corrente)
    for (int i = 0; i < N_SORTS; i++) if (rows[i] == sort_m) { sel = i; break; }
    // FAVORITES with auto sort OFF: open on the on/off row (otherwise the cursor lands on "Play Order", far from it)
    if (has_toggle && !auto_on)
        for (int i = 0; i < N_SORTS; i++) if (rows[i] == ROW_TOGGLE) { sel = i; break; }
    int fsel = 0;     // selezione tab FILTRA
    const int max_vis = 10;
    int scroll = std::max(0, sel - max_vis + 1), fscroll = 0; // (with the current sort possibly past the 10th row)
    bool changed = false;
    bool open = true;
    Uint32 next_input = SDL_GetTicks() + 200;

    // Dimensioni finestra: usa il logical size (come show_search_menu) per centrare il box correttamente
    int win_w = 0, win_h = 0;
    SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);
    if (win_w <= 0) win_w = 1024;
    if (win_h <= 0) win_h = 600;

    // Dimensioni box
    const int bw = 560, bh = 420;
    const int bx = (win_w - bw) / 2, by_box = (win_h - bh) / 2;
    const int tab_h = 36, row_h = 34;
    const int list_y = by_box + tab_h + 10;

    while (open) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { open = false; break; }
            if (ev.type != SDL_JOYBUTTONDOWN && ev.type != SDL_KEYDOWN) continue;
            if (SDL_GetTicks() < next_input) continue;

            int btn = -1;
            if (ev.type == SDL_JOYBUTTONDOWN) {
                btn = ev.jbutton.button;
            } else {
                switch (ev.key.keysym.sym) {
                    case SDLK_UP:       btn = 29; break;
                    case SDLK_DOWN:     btn = 32; break;
                    case SDLK_LEFT:     btn = 30; break;
                    case SDLK_RIGHT:    btn = 31; break;
                    case SDLK_a:
                    case SDLK_RETURN:   btn = 1;  break;
                    case SDLK_b:
                    case SDLK_x:
                    case SDLK_ESCAPE:   btn = 3;  break;
                    case SDLK_l:        btn = 2;  break;
                    case SDLK_r:        btn = 5;  break;
                    case SDLK_TAB:      btn = 2;  break; // Tab = L1 = switch tab
                    default: break;
                }
            }
            if (btn < 0) continue;
            next_input = SDL_GetTicks() + 150;

            // Cambia tab con L1/R1 (o Tab)
            if (btn == 2 || btn == 5) { tab = 1 - tab; continue; }
            // Chiudi con B o SETTINGS
            if (btn == 3 || btn == 13) { open = false; break; }

            if (tab == 0) { // --- TAB ORDINA ---
                if (btn == 29) { sel = std::max(0, sel - 1); if (sel < scroll) scroll = sel; }
                if (btn == 32) { sel = std::min(N_SORTS - 1, sel + 1); if (sel >= scroll + max_vis) scroll = sel - max_vis + 1; }
                if (btn == 1) { // A: applica sort
                    if (rows[sel] == ROW_TOGGLE) {
                        // FAVORITES: auto sort on/off. Off = exact order of favorites.txt. On = A-Z.
                        auto_on = !auto_on;
                        auto_sort_changed = true;
                        sort_m = auto_on ? 0 : SF_SORT_PLAYORDER;
                    } else {
                        sort_m = rows[sel];
                        // choosing a sort means you want sorting: switch auto sort back on
                        if (has_toggle && !auto_on) { auto_on = true; auto_sort_changed = true; }
                    }
                    changed = true; open = false; break;
                }
            } else { // --- TAB FILTRA ---
                if (btn == 29) { fsel = std::max(0, fsel - 1); if (fsel < fscroll) fscroll = fsel; }
                if (btn == 32) { fsel = std::min(N_FILTERS - 1, fsel + 1); if (fsel >= fscroll + max_vis) fscroll = fsel - max_vis + 1; }
                if (btn == 30) { // LEFT
                    if (fsel == 0 && !genres.empty())     { gi_idx = (gi_idx - 1 + (int)genres.size()) % (int)genres.size(); changed = true; }
                    if (fsel == 1 && !developers.empty()) { di_idx = (di_idx - 1 + (int)developers.size()) % (int)developers.size(); changed = true; }
                    if (fsel == 2 && !publishers.empty()) { pi_idx = (pi_idx - 1 + (int)publishers.size()) % (int)publishers.size(); changed = true; }
                    if (fsel == 3) { min_rat  = std::max(0, min_rat  - 1); changed = true; }
                    if (fsel == 4) { min_grat = std::max(0, min_grat - 1); changed = true; }
                    if (fsel == 6) { nm_step(-1); names_changed = true; changed = true; }
                }
                if (btn == 31) { // RIGHT
                    if (fsel == 0 && !genres.empty())     { gi_idx = (gi_idx + 1) % (int)genres.size(); changed = true; }
                    if (fsel == 1 && !developers.empty()) { di_idx = (di_idx + 1) % (int)developers.size(); changed = true; }
                    if (fsel == 2 && !publishers.empty()) { pi_idx = (pi_idx + 1) % (int)publishers.size(); changed = true; }
                    if (fsel == 3) { min_rat  = std::min(5, min_rat  + 1); changed = true; }
                    if (fsel == 4) { min_grat = std::min(5, min_grat + 1); changed = true; }
                    if (fsel == 6) { nm_step(+1); names_changed = true; changed = true; }
                }
                if (btn == 1) { // A
                    if (fsel == 5) { cheevos_f = !cheevos_f; changed = true; } // RetroAchievements ora è indice 5
                }
            }
        }

        // --- RENDER --- (identico a show_search_menu e show_theme_menu)
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }

        // Overlay semi-trasparente (stesso approccio di search/theme)
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g,
                               theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
        SDL_RenderFillRect(renderer, NULL);

        // Box (stessi colori e alpha di search/theme)
        SDL_Rect box = {bx, by_box, bw, bh};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g,
                               theme_cfg.menu_box_bg.b, theme_cfg.menu_box_bg.a);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g,
                               theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawRect(renderer, &box);

        // Tab bar
        const char* tab_names[] = {"SORT", "FILTER & NAMES"};
        int tab_w = bw / 2;
        for (int ti = 0; ti < 2; ti++) {
            SDL_Rect tr = {bx + ti * tab_w, by_box, tab_w, tab_h};
            bool active = (ti == tab);
            SDL_SetRenderDrawColor(renderer,
                active ? theme_cfg.menu_tab_active_bg.r   : theme_cfg.menu_tab_inactive_bg.r,
                active ? theme_cfg.menu_tab_active_bg.g   : theme_cfg.menu_tab_inactive_bg.g,
                active ? theme_cfg.menu_tab_active_bg.b   : theme_cfg.menu_tab_inactive_bg.b,
                active ? theme_cfg.menu_tab_active_bg.a   : theme_cfg.menu_tab_inactive_bg.a);
            SDL_RenderFillRect(renderer, &tr);
            SDL_SetRenderDrawColor(renderer, theme_cfg.menu_tab_border.r, theme_cfg.menu_tab_border.g,
                                   theme_cfg.menu_tab_border.b, theme_cfg.menu_tab_border.a);
            SDL_RenderDrawRect(renderer, &tr);
            SDL_Color tc = active ? theme_cfg.menu_tab_label_active : theme_cfg.menu_tab_label_normal;
            TTF_Font* fTab = menu_tab_font(font_path, fT);   // tab labels only (the items below keep fT)
            if (fTab) {
                SDL_Surface* s = ttf_render_text_blended(fTab, tab_names[ti], tc);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) { SDL_Rect r = {bx + ti*tab_w + tab_w/2 - s->w/2, by_box + tab_h/2 - s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                    SDL_FreeSurface(s);
                }
            }
        }

        int item_x = bx + 16;
        int item_w = bw - 32;

        if (tab == 0) { // --- TAB ORDINA ---
            int vis = std::min(N_SORTS, max_vis);
            for (int i = scroll; i < scroll + vis && i < N_SORTS; i++) {
                int ry = list_y + (i - scroll) * row_h;
                bool is_sel = (i == sel);
                bool is_cur = (rows[i] == sort_m);
                if (is_sel) {
                    SDL_Rect hr = {bx + 2, ry, bw - 4, row_h - 2};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g,
                                          theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hr);
                }
                SDL_Color col = is_sel ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                // Checkmark se è il sort corrente
                std::string lbl = (is_cur ? "\xe2\x96\xb8 " : "  ");
                if (rows[i] == ROW_TOGGLE) lbl += auto_on ? "Auto sort: ON" : (is_favorites ? "Auto sort: OFF (favorites.txt order)" : "Auto sort: OFF (gamelist.xml order)");
                else if (rows[i] == SF_SORT_PLAYORDER && is_system_list) lbl += "Play Order (gamelist.xml)";
                else lbl += sort_labels[rows[i]];
                if (fT) {
                    SDL_Surface* s = ttf_render_text_blended(fT, lbl.c_str(), col);
                    if (s) { SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s); if (t) { SDL_Rect r = {item_x, ry + (row_h - s->h)/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); } SDL_FreeSurface(s); }
                }
            }
            // Scrollbar
            if (N_SORTS > max_vis) {
                int sb_h = (bh - tab_h - 20);
                int thumb_h = std::max(14, sb_h * max_vis / N_SORTS);
                int thumb_y = list_y + ((sb_h - thumb_h) * scroll) / std::max(1, N_SORTS - max_vis);
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, 60);
                SDL_Rect sb_track = {bx + 5, list_y, 4, sb_h}; SDL_RenderFillRect(renderer, &sb_track);
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_item_selected.r, theme_cfg.menu_item_selected.g, theme_cfg.menu_item_selected.b, 220);
                SDL_Rect sb_thumb = {bx + 5, thumb_y, 4, thumb_h}; SDL_RenderFillRect(renderer, &sb_thumb);
            }
        } else { // --- TAB FILTRA ---
            // Descrizioni valori
            const char* filt_values[7];
            std::string gv = genres.empty()     ? "--" : (genres[gi_idx].empty()     ? "All" : genres[gi_idx]);
            std::string dv = developers.empty() ? "--" : (developers[di_idx].empty() ? "All" : developers[di_idx]);
            std::string pv = publishers.empty() ? "--" : (publishers[pi_idx].empty() ? "All" : publishers[pi_idx]);
            static const char* rat_labels[]  = {"All", "1+", "2+", "3+", "4+", "5"};
            static const char* grat_labels[] = {"All", "20%+", "40%+", "60%+", "80%+", "100%"};
            std::string rv  = rat_labels [std::max(0, std::min(5, min_rat))];
            std::string grv = grat_labels[std::max(0, std::min(5, min_grat))];
            std::string cv  = cheevos_f ? "Yes" : "No";
            filt_values[0] = gv.c_str(); filt_values[1] = dv.c_str();
            filt_values[2] = pv.c_str(); filt_values[3] = rv.c_str();
            filt_values[4] = grv.c_str(); filt_values[5] = cv.c_str();
            static const char* nm_labels[] = {"Default (global setting)", "ROM name", "Game name", "ROM + game name"};
            std::string nv = (names_special && nm_val == 2) ? "Game name (default)" : nm_labels[std::max(0, std::min(3, nm_val))];
            filt_values[6] = nv.c_str();

            for (int i = fscroll; i < fscroll + max_vis && i < N_FILTERS; i++) {
                int ry = list_y + (i - fscroll) * row_h;
                bool is_sel = (i == fsel);
                if (is_sel) {
                    SDL_Rect hr = {bx + 2, ry, bw - 4, row_h - 2};
                    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g,
                                          theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                    SDL_RenderFillRect(renderer, &hr);
                }
                SDL_Color col = is_sel ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                // Label a sinistra
                if (fT) {
                    SDL_Surface* s = ttf_render_text_blended(fT, filter_labels[i], col);
                    if (s) { SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s); if (t) { SDL_Rect r = {item_x, ry + (row_h - s->h)/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); } SDL_FreeSurface(s); }
                }
                // Valore a destra
                if (fT) {
                    SDL_Surface* s = ttf_render_text_blended(fT, filt_values[i], col);
                    if (s) { SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s); if (t) { SDL_Rect r = {bx + bw - 16 - s->w, ry + (row_h - s->h)/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); } SDL_FreeSurface(s); }
                }
            }
        }

        // Hint basso
        if (fS) {
            SDL_Surface* s = ttf_render_text_blended(fS,
                tab == 0 ? "A=Select sort   B=Close   L1/R1=Switch tab"
                : (fsel == 5) ? "A=Toggle on/off   B=Close   L1/R1=Switch tab"
                              : "< >=Change value   B=Close   L1/R1=Switch tab",
                theme_cfg.menu_hint);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, by_box + bh - s->h - 8, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        SDL_RenderPresent(renderer);
    }

    if (changed) {
        // Aggiorna stato globale
        sf_sort_mode          = sort_m;
        sf_filter_genre       = genres.empty()     ? "" : genres[gi_idx];
        sf_filter_developer   = developers.empty() ? "" : developers[di_idx];
        sf_filter_publisher   = publishers.empty() ? "" : publishers[pi_idx];
        sf_filter_min_rating  = min_rat;
        sf_filter_min_grating = min_grat;
        sf_filter_cheevos     = cheevos_f;
    }
    if (auto_sort_changed) {
        if (is_favorites) favorites_auto_sort = auto_on;
        else if (auto_on) auto_sort_off_systems.erase(names_key);
        else auto_sort_off_systems.insert(names_key);
        save_options_settings();
    }
    if (names_changed && !names_key.empty()) {
        if (nm_val == 0 || (names_special && nm_val == 2)) names_per_view.erase(names_key);   // back to the default
        else names_per_view[names_key] = nm_val;
        save_options_settings();
    }
    return changed;
}

// ---------------------------------------------------------------------------
// --- SD CARD UPDATE SYSTEM ---
// Integrates the standalone update scripts (bin/download_updates.sh,
// bin/download_*.sh) into the launcher UI: a lightweight
// version check is reimplemented here in C++ (so we can show a Yes/No prompt
// before touching anything), while the actual download/backup/unzip work is
// still delegated to the existing shell scripts, unmodified, exactly as they
// already run when launched manually from the GSG's stock browser — LED
// feedback included.
// ---------------------------------------------------------------------------

// Extracts the first "N.N.N" version pattern found in a string. Mirrors the
// shell scripts' `sed -n -E 's/.*([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' | head -n1`.
static bool parse_semver(const std::string& s, int& maj, int& min_, int& pat) {
    for (size_t i = 0; i < s.size(); i++) {
        if (!isdigit((unsigned char)s[i])) continue;
        size_t p = i;
        std::string a, b, c;
        while (p < s.size() && isdigit((unsigned char)s[p])) a += s[p++];
        if (p >= s.size() || s[p] != '.') continue;
        p++;
        while (p < s.size() && isdigit((unsigned char)s[p])) b += s[p++];
        if (b.empty() || p >= s.size() || s[p] != '.') continue;
        p++;
        while (p < s.size() && isdigit((unsigned char)s[p])) c += s[p++];
        if (c.empty()) continue;
        maj = atoi(a.c_str()); min_ = atoi(b.c_str()); pat = atoi(c.c_str());
        return true;
    }
    return false;
}

// Extracts the Google Drive file ID from a "https://drive.google.com/file/d/<ID>/view..." URL.
static std::string gdrive_file_id(const std::string& url) {
    size_t p = url.find("/d/");
    if (p == std::string::npos) return "";
    p += 3;
    size_t e = url.find('/', p);
    return (e == std::string::npos) ? url.substr(p) : url.substr(p, e - p);
}

// Downloads a small Google Drive file (no "can't scan for viruses" interstitial expected)
// with a short timeout, so a boot-time check never hangs the launcher on flaky/no WiFi.
static bool curl_download_small(const std::string& url, const std::string& out_path) {
    std::string id = gdrive_file_id(url);
    if (id.empty()) return false;
    ::remove(out_path.c_str());
    std::string cmd = "curl -k -L -s --connect-timeout 4 -m 8 \"https://drive.google.com/uc?export=download&id=" +
                       id + "\" -o \"" + out_path + "\" 2>/dev/null";
    system(cmd.c_str());
    std::ifstream f(out_path, std::ios::binary | std::ios::ate);
    return f.good() && f.tellg() > 0;
}

enum class UpdateKind { NONE, FULL, PATCH, ERR };

struct UpdateCheckResult {
    UpdateKind kind = UpdateKind::ERR;
    std::string local_version;
    std::string remote_version;
};

// Reimplements the version-comparison logic of bin/download_updates.sh in C++,
// without downloading/applying anything. Deliberately mirrors the shell script's
// comparison exactly (same quirks included) so behavior stays identical whether
// the update is triggered from the launcher or run standalone from the browser.
static UpdateCheckResult check_for_update() {
    UpdateCheckResult res;
#ifdef NATIVE_BASE_PATH
    return res; // update checks are device-only; native preview build always reports ERR (silently ignored by callers)
#else
    const char* VERSION_CHECK_URL = "https://drive.google.com/file/d/1l21nYLdOAN3M6QrWAyYi_QIah7c5_6yG/view?usp=drive_link";
    const char* LOCAL_VERSION_FILE = "/mnt/sdcard/sd_card_version";
    const char* TMP_VERSION_FILE   = "/tmp/gsg_remote_version.txt";

    std::ifstream lf(LOCAL_VERSION_FILE);
    if (!lf) return res;
    std::string local_content((std::istreambuf_iterator<char>(lf)), std::istreambuf_iterator<char>());
    int lmaj, lmin, lpat;
    if (!parse_semver(local_content, lmaj, lmin, lpat)) return res;

    if (!curl_download_small(VERSION_CHECK_URL, TMP_VERSION_FILE)) return res;
    std::ifstream rf(TMP_VERSION_FILE);
    std::string remote_content((std::istreambuf_iterator<char>(rf)), std::istreambuf_iterator<char>());
    ::remove(TMP_VERSION_FILE);
    int rmaj, rmin, rpat;
    if (!parse_semver(remote_content, rmaj, rmin, rpat)) return res;

    char buf[32];
    snprintf(buf, sizeof(buf), "%d.%d.%d", lmaj, lmin, lpat); res.local_version = buf;
    snprintf(buf, sizeof(buf), "%d.%d.%d", rmaj, rmin, rpat); res.remote_version = buf;

    if (rmaj == lmaj && rmin == lmin && rpat == lpat)      res.kind = UpdateKind::NONE;
    else if (rmin > lmin || rmaj > lmaj)                   res.kind = UpdateKind::FULL;  // full SD card upgrade
    else if (rpat > lpat)                                  res.kind = UpdateKind::PATCH; // partial update
    else                                                    res.kind = UpdateKind::ERR;   // remote older than local (unexpected)
    return res;
#endif
}

// Same /proc/net/wireless parsing as the HUD WiFi icon (ogni 5 secondi, in the main
// loop below) - duplicated rather than shared because that block also derives the
// icon index from the raw level and runs on its own timer, which this doesn't need.
// Here we only care whether the radio has associated with an AP at all (level
// present and non-zero), as a cheap proxy for "the network is probably usable now".
static bool wifi_is_associated() {
#ifdef CROSS_PLATFORM
    return true;
#else
    std::ifstream f_wifi("/proc/net/wireless");
    if (!f_wifi.is_open()) return false;
    std::string line;
    int level = -999;
    while (std::getline(f_wifi, line)) {
        if (line.find(":") != std::string::npos) {
            std::stringstream ss(line);
            std::string iface, status, link, level_str;
            ss >> iface >> status >> link >> level_str;
            try {
                level_str.erase(std::remove(level_str.begin(), level_str.end(), '.'), level_str.end());
                if (!level_str.empty()) level = std::stoi(level_str);
            } catch(...) {}
        }
    }
    return level != -999 && level != 0;
#endif
}

// --- TAB SYSTEM: WiFi radio control, same backing files/commands as the
// standalone wifi_toggle app (/data/wifi_configure.txt for saved
// ssid=/password=, /data/wpa_supplicant.conf written fresh each start), so
// anything saved by either tool keeps working from the other. Guarded with
// NATIVE_BASE_PATH like the patch-script runners above: on the native test
// build these are no-ops that just report nothing is running/configured,
// never touching a real radio or device-only paths.

// "On" here means the wpa_supplicant process exists, i.e. the radio has
// been told to associate - independent of whether it actually succeeded
// (see wifi_is_associated() above for that).
static bool sys_wifi_is_on() {
#ifdef NATIVE_BASE_PATH
    return false;
#else
    return system("pgrep -x wpa_supplicant >/dev/null 2>&1") == 0;
#endif
}

static std::string sys_wifi_current_ssid() {
#ifdef NATIVE_BASE_PATH
    return "";
#else
    FILE* f = popen("iwgetid wlan0 -r 2>/dev/null", "r");
    if (!f) return "";
    char buf[256] = {};
    if (!fgets(buf, sizeof(buf), f)) { pclose(f); return ""; }
    pclose(f);
    std::string s(buf);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
#endif
}

// Stops the radio. Only kills wpa_supplicant and brings the interface down -
// dhcpcd runs as a single system-wide daemon (started independently at boot,
// not per-interface) and must stay alive; it will simply have nothing to
// manage on wlan0 until it comes back up.
static void sys_wifi_stop() {
#ifndef NATIVE_BASE_PATH
    system("killall -9 wpa_supplicant 2>/dev/null");
    system("ifconfig wlan0 down 2>/dev/null");
#endif
}

// Starts the radio the same way the boot script does
// (/etc/init.d/S66load_wifi_modules): wpa_supplicant against the real,
// persistent config at /oem/wpa_supplicant.conf. That file already holds
// whatever networks are known (factory BSSID-pinned entries plus any added
// via wifi_save_credentials) - this never (re)writes it, only launches
// against it. dhcpcd is already running system-wide and picks up wlan0's IP
// on its own once it associates, same as at boot. Returns false only if that
// config file is missing entirely, which the caller treats as "nothing
// saved yet, go scan instead".
static bool sys_wifi_start() {
#ifdef NATIVE_BASE_PATH
    return false;
#else
    std::ifstream cfg("/oem/wpa_supplicant.conf");
    if (!cfg.is_open()) return false;
    cfg.close();

    system("ifconfig wlan0 up 2>/dev/null");
    system("killall -9 wpa_supplicant 2>/dev/null");
    system("wpa_supplicant -B -i wlan0 -c /oem/wpa_supplicant.conf 2>/dev/null");
    return true;
#endif
}

// Free space available at `path`, in GB, or -1.0 if it can't be determined
// (in which case callers should not block on it — an unknown check isn't a
// reason to stop someone who may well have plenty of space).
static double free_space_gb(const char* path) {
    struct statvfs sv;
    if (statvfs(path, &sv) != 0) return -1.0;
    return (double)sv.f_bavail * sv.f_frsize / 1e9;
}

// Battery percentage (0-100), or -1 if it can't be read (native preview, or
// hardware with no battery node) — callers shouldn't block on unknown.
static int read_battery_percent() {
    std::ifstream f("/sys/class/power_supply/battery/capacity");
    if (!f) return -1;
    int pct = -1;
    if (!(f >> pct)) return -1;
    return pct;
}

// True if the battery reports "Charging" or "Full" — on external power a
// low percentage isn't a reason to block an update (same file/paths used
// for the INFO tab's battery readout elsewhere in this file).
static bool battery_is_charging() {
    std::ifstream f("/sys/class/power_supply/battery/status");
    if (!f) return false;
    std::string s; f >> s;
    return s == "Charging" || s == "Full";
}

// Reads /tmp/update/progress, written once a second by download_updates.sh's
// curl_with_progress helper as "downloaded_bytes total_bytes" (total is 0
// when the server didn't report a Content-Length). Leaves downloaded/total
// untouched (caller keeps last-known values) if the file is missing/unreadable.
static void read_update_progress(long long& downloaded, long long& total) {
    std::ifstream f("/tmp/update/progress");
    if (!f) return;
    long long d = 0, t = 0;
    if (f >> d >> t) { downloaded = d; total = t; }
}

// Reads /tmp/update/apply_progress, written every 20 files by
// download_updates.sh's apply_update_zip() as "files_moved files_total".
// Leaves moved/total_files untouched if the file is missing/unreadable —
// briefly the case right when the "applying" phase starts, before the file
// list has been counted yet.
static void read_apply_progress(long long& moved, long long& total_files) {
    std::ifstream f("/tmp/update/apply_progress");
    if (!f) return;
    long long m = 0, t = 0;
    if (f >> m >> t) { moved = m; total_files = t; }
}

// True once download_updates.sh has written "applying" to /tmp/update/phase
// (right before it starts extracting/moving files into place) — that step is
// local mv/unzip work with no further network progress to report, and for a
// full upgrade with many files it can take a while, so the frontend needs a
// different message instead of leaving "Downloading..." frozen at 100%.
static bool update_is_applying() {
    std::ifstream f("/tmp/update/phase");
    if (!f) return false;
    std::string phase;
    f >> phase;
    return phase == "applying";
}

// Like show_wait_screen, but with a progress bar underneath the message.
// When total > 0 the bar fills 0-100%; otherwise (server didn't report a
// size) it just shows the downloaded amount as an indeterminate readout.
static void show_progress_screen(SDL_Renderer* renderer, const std::string& font_path,
                                  SDL_Texture* bg_tex, const std::string& message,
                                  long long downloaded, long long total) {
    if (font_cache.find(24) == font_cache.end()) font_cache[24] = ttf_open_font(font_path, 24);
    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    TTF_Font* f24 = font_cache.count(24) ? font_cache[24] : nullptr;
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;

    int win_w = 0, win_h = 0;
    SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
    SDL_RenderFillRect(renderer, NULL);

    int bar_w = std::min(win_w - 120, 480);
    int bar_h = 22;
    int bar_x = win_w/2 - bar_w/2;
    int text_y = win_h/2 - 40;
    int bar_y = win_h/2;

    if (f24) {
        SDL_Surface* s = ttf_render_text_blended(f24, message, theme_cfg.menu_item_selected);
        if (s) {
            SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
            if (t) { SDL_Rect r = {win_w/2 - s->w/2, text_y, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
            SDL_FreeSurface(s);
        }
    }

    SDL_Rect border = {bar_x, bar_y, bar_w, bar_h};
    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g, theme_cfg.menu_box_border.b, 255);
    SDL_RenderDrawRect(renderer, &border);

    std::string label;
    if (total > 0) {
        int pct = (int)((downloaded * 100) / total);
        if (pct > 100) pct = 100;
        if (pct < 0) pct = 0;
        int fill_w = (bar_w - 4) * pct / 100;
        SDL_Rect fill = {bar_x + 2, bar_y + 2, fill_w, bar_h - 4};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_item_selected.r, theme_cfg.menu_item_selected.g, theme_cfg.menu_item_selected.b, 255);
        SDL_RenderFillRect(renderer, &fill);
        char buf[16]; snprintf(buf, sizeof(buf), "%d%%", pct);
        label = buf;
    } else if (downloaded > 0) {
        char buf[32]; snprintf(buf, sizeof(buf), "%.1f MB", downloaded / 1e6);
        label = buf;
    }

    if (f18 && !label.empty()) {
        SDL_Surface* s = ttf_render_text_blended(f18, label, theme_cfg.menu_hint);
        if (s) {
            SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
            if (t) { SDL_Rect r = {win_w/2 - s->w/2, bar_y + bar_h + 8, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
            SDL_FreeSurface(s);
        }
    }

    SDL_RenderPresent(renderer);
    SDL_PumpEvents();
}

// Screen for the "applying" phase (extracting/moving files after the
// download finished) — no bar here, since progress within this phase is a
// file count rather than bytes, and showing the download bar frozen at
// whatever it last read would look identical to "stuck". Just the message
// plus, once the file list has been counted, a "moved / total" readout.
static void show_applying_screen(SDL_Renderer* renderer, const std::string& font_path,
                                  SDL_Texture* bg_tex, long long moved, long long total_files) {
    if (font_cache.find(24) == font_cache.end()) font_cache[24] = ttf_open_font(font_path, 24);
    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    TTF_Font* f24 = font_cache.count(24) ? font_cache[24] : nullptr;
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;

    int win_w = 0, win_h = 0;
    SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
    SDL_RenderFillRect(renderer, NULL);

    const std::string message = "Applying update, please wait — this can take a few minutes...";
    if (f24) {
        SDL_Surface* s = ttf_render_text_blended(f24, message, theme_cfg.menu_item_selected);
        if (s) {
            SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
            if (t) { SDL_Rect r = {win_w/2 - s->w/2, win_h/2 - 20, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
            SDL_FreeSurface(s);
        }
    }

    // total_files > 0 once the move loop starts (real count, from the
    // extracted file list). Before that — still unzipping — total is 0 and
    // moved instead counts unzip's own "inflating: ..." lines, so there's no
    // known denominator yet; show what we do know rather than nothing.
    std::string sub;
    if (total_files > 0) {
        char buf[48]; snprintf(buf, sizeof(buf), "%lld / %lld files", moved, total_files);
        sub = buf;
    } else if (moved > 0) {
        char buf[48]; snprintf(buf, sizeof(buf), "Extracting... %lld files so far", moved);
        sub = buf;
    }
    if (f18 && !sub.empty()) {
        SDL_Surface* s = ttf_render_text_blended(f18, sub, theme_cfg.menu_hint);
        if (s) {
            SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
            if (t) { SDL_Rect r = {win_w/2 - s->w/2, win_h/2 + 24, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
            SDL_FreeSurface(s);
        }
    }

    SDL_RenderPresent(renderer);
    SDL_PumpEvents();
}

// Runs a shell script in the background (fork+exec) and returns its pid, or
// -1 on failure. Caller polls with waitpid(pid, &status, WNOHANG).
static pid_t spawn_background_sh(const char* script_path) {
    pid_t pid = fork();
    if (pid == 0) {
        // execlp (not execl) to resolve "sh" via PATH, same as system("sh ...")
        // does elsewhere in this file — no assumption that /bin/sh exists.
        execlp("sh", "sh", script_path, (char*)nullptr);
        _exit(127); // exec failed
    }
    return pid;
}

// Runs download_updates.sh in the background while redrawing a progress
// screen once per frame from /tmp/update/progress (written by the script's
// curl_with_progress helper), instead of blocking on system() with a static
// "please wait" screen. Returns true only if the script exited with status 0.
static bool run_update_apply_script_with_progress(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
#ifdef NATIVE_BASE_PATH
    return false;
#else
    ::remove("/tmp/update/progress");
    ::remove("/tmp/update/phase");
    ::remove("/tmp/update/apply_progress");
    pid_t pid = spawn_background_sh("/mnt/sdcard/bin/download_updates.sh");
    if (pid <= 0) return false;

    long long downloaded = 0, total = 0;
    long long files_moved = 0, files_total = 0;
    int status = 0;
    for (;;) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_JOYDEVICEADDED) SDL_JoystickOpen(ev.jdevice.which);
        }
        if (update_is_applying()) {
            read_apply_progress(files_moved, files_total);
            show_applying_screen(renderer, font_path, bg_tex, files_moved, files_total);
        } else {
            read_update_progress(downloaded, total);
            show_progress_screen(renderer, font_path, bg_tex, "Downloading update, please wait...", downloaded, total);
        }

        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) break;
        SDL_Delay(200);
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

// Runs the existing, unmodified MAME hotkey patch script (download a fixed zip, unzip over /mnt/sdcard, exit 0/1).
static bool run_mame_hotkey_patch_script() {
#ifdef NATIVE_BASE_PATH
    return false;
#else
    int rc = system("sh /mnt/sdcard/bin/download_Mame_hotkey_patch.sh");
    return rc == 0;
#endif
}

// Generic modal message/confirm box, styled like the rest of the menu overlays
// (dimmed carousel background + theme-colored panel). has_cancel=true shows
// [A] ok_label / [B] cancel_label and returns true only if A (Yes) was pressed;
// has_cancel=false shows a single dismiss hint and always returns false.
static bool show_message_dialog(SDL_Renderer* renderer, const std::string& font_path,
                                 SDL_Texture* bg_tex,
                                 const std::vector<std::string>& lines,
                                 bool has_cancel,
                                 const char* ok_label = "OK",
                                 const char* cancel_label = "Cancel") {
    if (font_cache.find(20) == font_cache.end()) font_cache[20] = ttf_open_font(font_path, 20);
    if (font_cache.find(24) == font_cache.end()) font_cache[24] = ttf_open_font(font_path, 24);
    TTF_Font* f20 = font_cache.count(20) ? font_cache[20] : nullptr;
    TTF_Font* f24 = font_cache.count(24) ? font_cache[24] : nullptr;
    TTF_Font* fT  = f24 ? f24 : f20;
    if (!fT && !f20) return false;

    bool result = false;
    bool open = true;
    SDL_Event ev;
    Uint32 next_input = SDL_GetTicks() + 250;

    while (open) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { open = false; break; }
            if (ev.type == SDL_JOYDEVICEADDED) SDL_JoystickOpen(ev.jdevice.which);
#ifdef NATIVE_BASE_PATH
            if (ev.type == SDL_KEYDOWN) {
                int vbtn = -1;
                switch (ev.key.keysym.sym) {
                    case SDLK_a: case SDLK_RETURN: vbtn = 1; break;
                    case SDLK_b: case SDLK_ESCAPE: vbtn = 3; break;
                    default: break;
                }
                if (vbtn >= 0 && SDL_GetTicks() >= next_input) {
                    SDL_Event fake; SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN; fake.jbutton.button = (Uint8)vbtn;
                    SDL_PushEvent(&fake);
                }
            }
#endif
            if (ev.type == SDL_JOYBUTTONDOWN) {
                if (SDL_GetTicks() < next_input) continue;
                int btn = ev.jbutton.button;
                if (btn == 1) { result = true; open = false; play_sound(s_enter); }
                else if (btn == 3 || btn == 6) { result = false; open = false; play_sound(s_back); }
            }
        }

        int win_w = 0, win_h = 0;
        SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
        if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
        SDL_RenderFillRect(renderer, NULL);

        int row_h = 34;
        int bw = std::min(win_w - 60, 620);
        int bh = 70 + (int)lines.size() * row_h + 40;
        int bx = (win_w - bw) / 2, by = (win_h - bh) / 2;
        SDL_Rect box = {bx, by, bw, bh};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g, theme_cfg.menu_box_bg.b, theme_cfg.menu_box_bg.a);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g, theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawRect(renderer, &box);

        int ty = by + 24;
        for (const auto& line : lines) {
            if (line.empty()) { ty += row_h / 2; continue; }
            if (fT) {
                SDL_Surface* s = ttf_render_text_blended(fT, line, theme_cfg.menu_item_selected);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, ty, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                    ty += s->h + 4;
                    SDL_FreeSurface(s);
                } else ty += row_h;
            }
        }

        std::string hint = has_cancel ? (std::string("[A] ") + ok_label + "   [B] " + cancel_label)
                                       : (std::string("[A]/[B] ") + ok_label);
        if (f20) {
            SDL_Surface* s = ttf_render_text_blended(f20, hint, theme_cfg.menu_hint);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, by + bh - s->h - 16, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }
    return result;
}

// Static "please wait" screen shown once, right before a blocking system() call
// that may take a while (network download + unzip). No spinner: the update
// scripts already give their own LED feedback while they run.
static void show_wait_screen(SDL_Renderer* renderer, const std::string& font_path,
                              SDL_Texture* bg_tex, const std::string& message) {
    if (font_cache.find(24) == font_cache.end()) font_cache[24] = ttf_open_font(font_path, 24);
    TTF_Font* f24 = font_cache.count(24) ? font_cache[24] : nullptr;

    int win_w = 0, win_h = 0;
    SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
    SDL_RenderFillRect(renderer, NULL);

    if (f24) {
        SDL_Surface* s = ttf_render_text_blended(f24, message, theme_cfg.menu_item_selected);
        if (s) {
            SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
            if (t) { SDL_Rect r = {win_w/2 - s->w/2, win_h/2 - s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
            SDL_FreeSurface(s);
        }
    }
    SDL_RenderPresent(renderer);
    SDL_PumpEvents(); // flush the queue so pending presses don't leak into the next screen
}

// Full "check -> confirm -> apply -> result" flow. Used both at launcher startup
// (silent_if_none=true: says nothing when there's no update or the check fails,
// so boot isn't interrupted on flaky/no WiFi) and from TOOLS > Check for Updates
// (silent_if_none=false: always reports the outcome, since the user asked).
//
// retries/retry_delay_ms: WiFi showing as "associated" doesn't mean DHCP/DNS are
// done yet, so even after waiting for association the very first check can still
// fail right after boot - retrying the real check a few times is more reliable than
// trying to detect "network fully ready" some other way, since the check is its own
// proof: if it succeeds, the network was genuinely usable at that moment. The manual
// TOOLS call keeps the defaults (a single attempt, immediate feedback - the user
// asked for this check right now, so it shouldn't silently retry for half a minute).
// Shows the confirm/progress/result dialogs for an ALREADY-KNOWN check
// result - split out of run_update_flow so the boot-time background check
// (which does its own retrying off the main thread, see g_update_check_th
// below) can reuse this UI without re-running check_for_update() a second
// time, redundantly, on the main thread.
void run_update_flow_for_result(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex, bool silent_if_none, UpdateCheckResult chk) {
    if (chk.kind == UpdateKind::ERR) {
        if (!silent_if_none)
            show_message_dialog(renderer, font_path, bg_tex,
                {"Could not check for updates.", "Please check your WiFi connection and try again."},
                false, "OK");
        return;
    }
    if (chk.kind == UpdateKind::NONE) {
        if (!silent_if_none)
            show_message_dialog(renderer, font_path, bg_tex,
                {"You are running the latest version.", "SD Card version " + chk.local_version},
                false, "OK");
        return;
    }

    // A full upgrade downloads and unpacks a much larger image than a patch;
    // refuse up front rather than risk a half-applied upgrade from running
    // out of space mid-way (download_updates.sh checks this again on its
    // own, since it can also be triggered outside the frontend).
    if (chk.kind == UpdateKind::FULL) {
        double free_gb = free_space_gb("/sdcard");
        if (free_gb >= 0.0 && free_gb < 2.0) {
            char buf[64]; snprintf(buf, sizeof(buf), "%.2f GB available.", free_gb);
            show_message_dialog(renderer, font_path, bg_tex,
                {"Not enough free space for a full upgrade.",
                 "At least 2 GB free is required — " + std::string(buf),
                 "Please free up some space and try again."},
                false, "OK");
            return;
        }
    }

    // A power loss mid-write while applying an update can corrupt files on
    // the SD card, so refuse on a low, non-charging battery rather than let
    // someone start something they can't safely see through to the end.
    int batt_pct = read_battery_percent();
    if (batt_pct >= 0 && batt_pct < 50 && !battery_is_charging()) {
        char buf[16]; snprintf(buf, sizeof(buf), "%d%%", batt_pct);
        show_message_dialog(renderer, font_path, bg_tex,
            {"Battery too low to safely update (" + std::string(buf) + ").",
             "Please charge to at least 50%, or plug in power,",
             "and try again."},
            false, "OK");
        return;
    }

    std::string kind_label = (chk.kind == UpdateKind::FULL) ? "full upgrade" : "update";
    bool go = show_message_dialog(renderer, font_path, bg_tex,
        {"A new version is available: " + chk.remote_version,
         "You are currently on: " + chk.local_version,
         "",
         "Download and install this " + kind_label + " now?",
         "",
         "Do not turn off the device during the update."},
        true, "Yes", "No");
    if (!go) return;

    bool ok = run_update_apply_script_with_progress(renderer, font_path, bg_tex);

    if (ok) {
        show_message_dialog(renderer, font_path, bg_tex,
            {"Update complete!", "Please restart the launcher."}, false, "OK");
        SDL_Quit();
        exit(0);
    } else {
        show_message_dialog(renderer, font_path, bg_tex,
            {"Update failed.", "Please check your WiFi connection and try again."}, false, "OK");
    }
}

void run_update_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex, bool silent_if_none, int retries, int retry_delay_ms) {
    UpdateCheckResult chk;
    for (int attempt = 0; attempt < retries; attempt++) {
        chk = check_for_update();
        if (chk.kind != UpdateKind::ERR) break;
        if (attempt + 1 < retries) SDL_Delay(retry_delay_ms);
    }
    run_update_flow_for_result(renderer, font_path, bg_tex, silent_if_none, chk);
}

// --- Boot-time update check, off the main thread ---
// Runs entirely in the background (WiFi-association wait + the same
// retrying check TOOLS > Check for Updates uses) so the carousel appears
// immediately at boot instead of waiting up to ~26s for a check that, with
// no WiFi at all, can never succeed anyway. The main loop polls
// g_update_check_ready once per frame (cheap) and, the moment it flips,
// joins the thread and - only if an update was actually found - shows the
// exact same confirm dialog TOOLS > Check for Updates uses, via
// run_update_flow_for_result so the already-known result isn't re-checked
// over the network a second time.
static std::atomic<bool> g_update_check_ready{false};
static std::mutex        g_update_check_mutex;
static UpdateCheckResult  g_update_check_result;
static std::thread        g_update_check_th;

static void update_check_worker() {
    for (int waited_ms = 0; waited_ms < 10000 && !wifi_is_associated(); waited_ms += 500)
        SDL_Delay(500);
    UpdateCheckResult chk;
    for (int attempt = 0; attempt < 5; attempt++) {
        chk = check_for_update();
        if (chk.kind != UpdateKind::ERR) break;
        if (attempt + 1 < 5) SDL_Delay(4000);
    }
    {
        std::lock_guard<std::mutex> lk(g_update_check_mutex);
        g_update_check_result = chk;
    }
    g_update_check_ready.store(true);
}

// TOOLS > Download Mame Hotkey Patch: confirms first (it overwrites device files; no restart needed afterward).
void run_mame_hotkey_patch_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
    bool go = show_message_dialog(renderer, font_path, bg_tex,
        {"Download and install the MAME hotkey patch?"}, true, "Yes", "No");
    if (!go) return;

    show_wait_screen(renderer, font_path, bg_tex, "Downloading patch, please wait...");
    bool ok = run_mame_hotkey_patch_script();

    if (ok) {
        show_message_dialog(renderer, font_path, bg_tex,
            {"Patch installed!"}, false, "OK");
    } else {
        show_message_dialog(renderer, font_path, bg_tex,
            {"Patch installation failed.", "Please check your WiFi connection and try again."}, false, "OK");
    }
}

// TOOLS > View User Guide: opens the bundled PDF manual with gsg_pdfview. No
// confirm/wait dialog needed - unlike the patch flows above, this doesn't
// touch any files, so it either launches instantly or fails silently (same
// assumption the SD-card build relies on everywhere gsg_pdfview is invoked).
void run_view_user_guide_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
#ifdef NATIVE_BASE_PATH
    show_message_dialog(renderer, font_path, bg_tex,
        {"The User Guide viewer is only available on the GSG device."}, false, "OK");
#else
    system("/sdcard/bin/gsg_pdfview \"/mnt/sdcard/bin/AGSG_CCF_FE/AGSG_CCF_FE_User_Guide.pdf\"");
#endif
}

// TOOLS > Connected Controllers: lists the controllers the launcher sees (SDL) as "Pn  vid:pid  name" and lets the user
// set which one is player 1..5. A picks a row up / drops it, Up/Down move it. On exit the order can be saved:
//  - <base>/player_order.txt         the order itself (one device key per line), to show it again next time
//  - <retroarch config dir>/player_order.cfg   RetroArch config with input_playerN_device_reservation_type = "1" and
//        input_playerN_reserved_device = "<vid:pid>" (or the device name for the GSG's own buttons), for players 1..5.
//        It has to be passed to RetroArch as an extra --appendconfig (start_local_sd.sh), so that it wins over the
//        player lines of handheld_mode.cfg / HDMI_mode.cfg.
// GSG = agpio-keys, Wireless Gamepad 1/2 = the two LiteStar receiver ports (identical vid:pid: their relative order is
// meaningless), zadc-keys (system keys) is hidden. Everything else (Xbox, Stadia...) keeps its own name.
struct PadDev { int sdl_idx = 0; std::string vidpid, label, key; int rank = 2; int port = -1; bool fixed = false; };  // fixed: Xbox pad - it always takes the first players (it cannot be moved in the order)

static std::vector<PadDev> pads_connected() { // default order: GSG, wireless receiver ports, then the others (in SDL order)
    std::vector<PadDev> v;
    char b[32];
    int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++) {
        const char* nm = SDL_JoystickNameForIndex(i);
        std::string name = nm ? nm : "?", low = name;
        for (auto& c : low) c = (char)tolower((unsigned char)c);
        if (low.find("zadc") != std::string::npos) continue;
        PadDev d; d.sdl_idx = i;
        snprintf(b, sizeof(b), "%04x:%04x", (unsigned)SDL_JoystickGetDeviceVendor(i), (unsigned)SDL_JoystickGetDeviceProduct(i));
        d.vidpid = b; d.label = name;
        if (low.find("agpio") != std::string::npos) { d.label = "GSG"; d.key = name; d.rank = 0; }   // matched by name: its vid:pid (0001:0001) is shared with other GSG inputs
        else if (low.find("litestar") != std::string::npos) { d.label = "Wireless Gamepad"; d.key = d.vidpid; d.rank = 1; }
        else d.key = d.vidpid;
        // The OS turns Xbox pads into keyboard input (same keys as the GSG's own buttons): their buttons only work through keyboard bindings
        // (on players 1 and 2), so an Xbox pad is not moved around: Xbox pads are always the first players, the order applies to the others.
        if (low.find("x-box") != std::string::npos || low.find("xbox") != std::string::npos) { d.fixed = true; d.rank = -1; }
        v.push_back(d);
    }
    std::stable_sort(v.begin(), v.end(), [](const PadDev& a, const PadDev& c) { return a.rank < c.rank; });
    return v;
}
static void pads_relabel(std::vector<PadDev>& v) { int w = 0; for (auto& d : v) if (d.rank == 1) d.label = "Wireless Gamepad " + std::to_string(++w); }
static std::string pads_dir() {
#ifdef NATIVE_BASE_PATH
    return base_p;
#else
    return "/mnt/sdcard/retroarch/config/";
#endif
}
static std::string pads_txt_path() { return base_p + "player_order.txt"; }
static std::string pads_cfg_path() { return pads_dir() + "player_order.cfg"; }
static std::vector<std::string> pads_load_saved() {
    std::vector<std::string> k; std::ifstream f(pads_txt_path()); std::string l;
    while (std::getline(f, l)) { while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back(); if (!l.empty()) k.push_back(l); }
    return k;
}
// Puts the devices in the order of the preference list (a key matches one device each time it is listed); the rest follow.
static void pads_apply_order(std::vector<PadDev>& v, const std::vector<std::string>& pref) {
    std::vector<PadDev> out; std::vector<bool> used(v.size(), false);
    for (const auto& k : pref)
        for (size_t i = 0; i < v.size(); i++) if (!used[i] && v[i].key == k) { out.push_back(v[i]); used[i] = true; break; }
    for (size_t i = 0; i < v.size(); i++) if (!used[i]) out.push_back(v[i]);
    std::stable_partition(out.begin(), out.end(), [](const PadDev& d) { return d.fixed; });   // Xbox pads first
    v = out; pads_relabel(v);
}
static std::string pads_signature(const std::vector<PadDev>& v) { std::vector<std::string> s; for (auto& d : v) s.push_back(std::to_string(d.sdl_idx) + d.key); std::sort(s.begin(), s.end()); std::string r; for (auto& x : s) r += x + ";"; return r; }
static std::vector<std::string> pads_keys(const std::vector<PadDev>& v) { std::vector<std::string> k; for (auto& d : v) if (!d.fixed) k.push_back(d.key); return k; }
static bool pads_any_fixed(const std::vector<PadDev>& v) { for (auto& d : v) if (d.fixed) return true; return false; }
// RetroArch's udev joypad driver numbers the pads ("ports") in the order of udev's device enumeration, which is sorted by sysfs
// path (so the wireless receiver, on the USB bus, comes before the GSG's own buttons, and a controller plugged in a lower
// USB port comes before the receiver). The kernel exposes the same list: the event nodes that have a jsN device, sorted by path.
// Writing each player's joypad index consistently with this list lets RetroArch's device reservation start from an
// assignment that is already right, instead of juggling (and sometimes duplicating) indexes taken from another config file.
static void pads_assign_ports(std::vector<PadDev>& v) {
    struct Port { std::string path, key; };
    std::vector<Port> ports;
    DIR* d = opendir("/sys/class/input");
    if (d) {
        struct dirent* e;
        while ((e = readdir(d)) != NULL) {
            std::string n = e->d_name;
            if (n.rfind("event", 0) != 0) continue;
            std::string base = "/sys/class/input/" + n + "/device";
            bool has_js = false;
            DIR* dd = opendir(base.c_str());
            if (dd) { struct dirent* e2; while ((e2 = readdir(dd)) != NULL) if (strncmp(e2->d_name, "js", 2) == 0 && isdigit((unsigned char)e2->d_name[2])) has_js = true; closedir(dd); }
            if (!has_js) continue;
            auto rd = [](const std::string& f) { std::ifstream in(f); std::string x; std::getline(in, x); while (!x.empty() && (x.back() == '\n' || x.back() == '\r' || x.back() == ' ')) x.pop_back(); return x; };
            std::string name = rd(base + "/name"), low = name;
            for (auto& c : low) c = (char)tolower((unsigned char)c);
            unsigned vid = (unsigned)strtoul(rd(base + "/id/vendor").c_str(), nullptr, 16), pid = (unsigned)strtoul(rd(base + "/id/product").c_str(), nullptr, 16);
            char b[32]; snprintf(b, sizeof(b), "%04x:%04x", vid, pid);
            char rp[PATH_MAX];
            if (!realpath(("/sys/class/input/" + n).c_str(), rp)) continue;
            ports.push_back({rp, low.find("agpio") != std::string::npos ? name : std::string(b)});
        }
        closedir(d);
    }
    std::sort(ports.begin(), ports.end(), [](const Port& a, const Port& c) { return a.path < c.path; });
    std::vector<bool> used(ports.size(), false);
    for (auto& r : v) {
        r.port = -1;
        for (size_t i = 0; i < ports.size(); i++) if (!used[i] && ports[i].key == r.key) { used[i] = true; r.port = (int)i; break; }
    }
}
// Writes the RetroArch extra config for the players 1..5: the devices in v (already in player order, ports assigned).
// With an Xbox connected (xbox_mode) the Xbox pads are the first entries of v (fixed): players 1.. (joypad index only, analog stick as d-pad,
// keyboard bindings on player 1, and on player 2 with two Xbox pads); the other pads follow in the saved order.
// Settings that differ between "Xbox" and "normal" mode and are not part of the player order. RetroArch saves its whole configuration
// (appended files included) in retroarch.cfg when it exits, so a value set by the Xbox mode file ("enter" as menu key, analog stick as
// d-pad) would stay there for good: write the right ones at every launch, so the mode files do not have to carry them.
static void pads_write_mode_settings(std::ofstream& c, bool xbox_mode, const std::vector<PadDev>& v) {
    c << "input_menu_toggle = \"" << (xbox_mode ? "enter" : "q") << "\"\n";   // the wireless gamepads' Settings button reaches RetroArch as this key
    // Analog stick as d-pad (mode 3) on the Xbox players only (they are the first ones); 0 on every other player
    for (int p = 1; p <= 5; p++) c << "input_player" << p << "_analog_dpad_mode = \"" << ((p <= (int)v.size() && v[p - 1].fixed) ? 3 : 0) << "\"\n";
}
static bool pads_write_cfg(const std::vector<PadDev>& v, bool xbox_mode) {
    std::ofstream c(pads_cfg_path());
    if (!c) return false;
    std::vector<bool> taken(32, false);
    for (int p = 0; p < 5 && p < (int)v.size(); p++) if (v[p].port >= 0 && v[p].port < 32) taken[v[p].port] = true;
    int spare = 0;
    c << "# Written by the launcher (TOOLS > Connected Controllers). Passed to RetroArch as an extra --appendconfig.\n";
    pads_write_mode_settings(c, xbox_mode, v);
    for (int p = 1; p <= 5; p++) {
        bool has = p <= (int)v.size();
        bool xb_player = has && v[p - 1].fixed;   // Xbox: no reservation, the joypad index alone (as in handheld_mode_xbox.cfg)
        c << "input_player" << p << "_device_reservation_type = \"" << ((has && !xb_player) ? 1 : 0) << "\"\n";
        c << "input_player" << p << "_reserved_device = \"" << ((has && !xb_player) ? v[p - 1].key : std::string()) << "\"\n";
        int idx = has ? v[p - 1].port : -1;
        if (idx < 0) { while (spare < 31 && taken[spare]) spare++; idx = spare; taken[spare] = true; }  // keep the indexes a permutation: no two players on the same port
        c << "input_player" << p << "_joypad_index = \"" << idx << "\"\n";
    }
    // RetroArch's reset button is read from the pad of player 1: button 15 on the GSG's own buttons, 16 on the wireless gamepad (as in
    // handheld_mode.cfg / handheld_mode_mouse_index_0.cfg). Left at 15, a wireless gamepad as player 1 would lose its Select/credit button.
    if (!v.empty() && (v[0].rank == 0 || v[0].fixed)) c << "input_reset_btn = \"15\"\n";
    else if (!v.empty() && v[0].rank == 1) c << "input_reset_btn = \"16\"\n";
    // Mouse (trackball) index of each player, as in handheld_mode.cfg: RetroArch numbers the mice as wireless pad 1 = 0, the GSG's own
    // trackball = 1, wireless pad 2 = 2. With an Xbox as player 1 the trackball goes to player 1 (as in handheld_mode_xbox.cfg). Players with
    // any other controller (or none) get unused indexes, so no two players share a mouse.
    {
        bool xb_first = xbox_mode && !v.empty() && v[0].fixed;
        int wl = 0, spare_m = 3;
        for (int p = 1; p <= 5; p++) {
            int m = -1;
            if (p == 1 && xb_first) m = 1;
            else if (p <= (int)v.size()) {
                if (v[p - 1].rank == 0 && !xb_first) m = 1;
                else if (v[p - 1].rank == 1) { if (wl == 0) m = 0; else if (wl == 1) m = 2; wl++; }
            }
            if (m < 0) m = spare_m++;
            c << "input_player" << p << "_mouse_index = \"" << m << "\"\n";
        }
    }
    // Keyboard bindings. The GSG's buttons, the wireless receiver and the Xbox pads all show up to the system as keyboards, so a keyboard
    // binding on a player makes all of them drive that player. Off ("nul") for every player, except the Xbox players: the Xbox buttons only
    // work through keyboard bindings, so they are kept (as in handheld_mode_xbox.cfg) on player 1, and on player 2 too with two Xbox pads.
    static const char* kb[]    = {"a", "b", "x", "y", "l", "r", "up", "down", "left", "right", "select", "start"};
    static const char* xb_key[] = {"b", "a", "y", "x", "l", "r", "up", "down", "left", "right", "rshift", "end"};
    int n_xbox = 0; for (auto& d : v) if (d.fixed) n_xbox++;
    int kb_players = (xbox_mode && n_xbox > 0) ? (n_xbox >= 2 ? 2 : 1) : 0;
    for (int p = 1; p <= 5; p++)
        for (int k = 0; k < 12; k++) c << "input_player" << p << "_" << kb[k] << " = \"" << (p <= kb_players ? xb_key[k] : "nul") << "\"\n";
    return (bool)c;
}
static bool pads_save(std::vector<PadDev> v) {
    bool xb = pads_any_fixed(v);
    { std::ofstream t(pads_txt_path()); if (!t) return false; for (auto& d : v) if (!d.fixed) t << d.key << "\n"; if (!t) return false; }   // the saved order lists the movable pads only
    pads_assign_ports(v);
    return pads_write_cfg(v, xb);
}
// Called right before a game starts: the saved order is applied to the controllers connected NOW (a saved device that is
// unplugged is skipped, no empty player slot is left) and the joypad indexes are computed from the current USB layout.
void pads_refresh_cfg_for_launch() {
    std::vector<PadDev> v = pads_connected();
    bool xb = pads_any_fixed(v);
    std::vector<std::string> saved = pads_load_saved();
    if (saved.empty() && !xb) {   // no order to apply (the mode files choose the players), but the mode settings and the neutral players 3-5 are still written
        std::ofstream c(pads_cfg_path());
        if (!c) { remove(pads_cfg_path().c_str()); return; }
        c << "# Written by the launcher. No player order saved: only the settings below are applied.\n";
        pads_write_mode_settings(c, false, std::vector<PadDev>());
        for (int p = 3; p <= 5; p++) { c << "input_player" << p << "_device_reservation_type = \"0\"\n"; c << "input_player" << p << "_reserved_device = \"\"\n"; }
        static const char* kb[] = {"a", "b", "x", "y", "l", "r", "up", "down", "left", "right", "select", "start"};
        for (int p = 1; p <= 5; p++) for (const char* k : kb) c << "input_player" << p << "_" << k << " = \"nul\"\n";
        return;
    }
    pads_apply_order(v, saved);   // Xbox pads first, then the others in the saved order
    pads_assign_ports(v);
    pads_write_cfg(v, xb);
}

void run_joypads_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    if (font_cache.find(24) == font_cache.end()) font_cache[24] = ttf_open_font(font_path, 24);
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;
    TTF_Font* f24 = font_cache.count(24) ? font_cache[24] : nullptr;
    if (!f18) return;
    const int MAX_PLAYERS = 5;
    std::vector<PadDev> rows = pads_connected();
    pads_apply_order(rows, pads_load_saved());
    std::vector<std::string> initial = pads_keys(rows);
    std::string sig = pads_signature(rows);
    Uint32 next_refresh = SDL_GetTicks() + 1000;
    int sel = 0, scroll = 0;
    bool picked = false;
    bool open = true;
    SDL_Event ev;
    Uint32 next_input = SDL_GetTicks() + 250;
    auto changed = [&]() { return pads_keys(rows) != initial; };
    auto close_flow = [&]() {
        if (changed()) {
            bool yes = show_message_dialog(renderer, font_path, bg_tex, {"Save the new player order?"}, true, "Save", "Discard");
            if (yes) {
                if (pads_save(rows)) { initial = pads_keys(rows); }
                else show_message_dialog(renderer, font_path, bg_tex, {"Could not save the player order.", "Check that " + pads_dir() + " exists."}, false, "OK");
            }
        }
        open = false;
    };
    while (open) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { open = false; break; }
            if (ev.type == SDL_JOYDEVICEADDED) SDL_JoystickOpen(ev.jdevice.which);
#ifdef NATIVE_BASE_PATH
            if (ev.type == SDL_KEYDOWN) {
                int vbtn = -1;
                switch (ev.key.keysym.sym) {
                    case SDLK_UP:     vbtn = 29; break;
                    case SDLK_DOWN:   vbtn = 32; break;
                    case SDLK_LEFT:   vbtn = 30; break;
                    case SDLK_RIGHT:  vbtn = 31; break;
                    case SDLK_a: case SDLK_RETURN: vbtn = 1; break;
                    case SDLK_x:      vbtn = 0; break;
                    case SDLK_b: case SDLK_ESCAPE: vbtn = 3; break;
                    default: break;
                }
                if (vbtn >= 0 && SDL_GetTicks() >= next_input) {
                    if (g_portrait && vbtn >= 29 && vbtn <= 32) vbtn = portrait_dpad(vbtn);
                    SDL_Event fake; SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN; fake.jbutton.button = (Uint8)vbtn; fake.jbutton.padding1 = PORT_FAKE_MARK;
                    SDL_PushEvent(&fake);
                }
            }
#endif
            if (ev.type == SDL_JOYBUTTONDOWN) {
                if (SDL_GetTicks() < next_input) continue;
                int btn = ev.jbutton.button;
                int n = (int)rows.size();
                if (btn == 3 || btn == 6) { play_sound(s_back); if (picked) picked = false; else close_flow(); next_input = SDL_GetTicks() + 200; }
                else if (btn == 1 && n > 0) { if (!rows[sel].fixed) { picked = !picked; play_sound(s_enter); } }
                else if (btn == 0) {
                    if (show_message_dialog(renderer, font_path, bg_tex, {"Restore the default player order?", "(Xbox first, then the GSG, the wireless gamepads and the others)"}, true, "Yes", "No")) {
                        remove(pads_txt_path().c_str()); remove(pads_cfg_path().c_str());
                        rows = pads_connected(); pads_relabel(rows); initial = pads_keys(rows); sel = 0; picked = false;
                    }
                    next_input = SDL_GetTicks() + 250;
                }
                else if ((btn == 29 || btn == 30) && sel > 0) {
                    if (picked) { if (rows[sel - 1].fixed) continue; std::swap(rows[sel], rows[sel - 1]); pads_relabel(rows); }
                    sel--; play_sound(s_click);
                }
                else if ((btn == 32 || btn == 31) && sel < n - 1) {
                    if (picked) { if (rows[sel + 1].fixed) continue; std::swap(rows[sel], rows[sel + 1]); pads_relabel(rows); }
                    sel++; play_sound(s_click);
                }
            }
        }
        if (SDL_GetTicks() >= next_refresh) { // hot-plug: keep the order being edited, add/remove the devices that came/went
            next_refresh = SDL_GetTicks() + 1000;
            std::vector<PadDev> cur = pads_connected();
            if (pads_signature(cur) != sig) {
                std::vector<std::string> pend = pads_keys(rows);
                pads_apply_order(cur, pend);
                rows = cur; sig = pads_signature(rows);
                if (sel >= (int)rows.size()) sel = std::max(0, (int)rows.size() - 1);
                picked = false;
            }
        }

        int win_w = 0, win_h = 0;
        SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
        if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
        SDL_RenderFillRect(renderer, NULL);

        int row_h = 30, title_h = 50, foot_h = 110;
        int bw = std::min(win_w - 30, 860), bh = std::min(win_h - 40, 520);
        int bx = (win_w - bw) / 2, by = (win_h - bh) / 2;
        int visible = std::max(1, (bh - title_h - foot_h) / row_h);
        if (sel < scroll) scroll = sel;
        if (sel >= scroll + visible) scroll = sel - visible + 1;
        SDL_Rect box = {bx, by, bw, bh};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g, theme_cfg.menu_box_bg.b, theme_cfg.menu_box_bg.a);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g, theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawRect(renderer, &box);

        auto text = [&](TTF_Font* fnt, const std::string& str, SDL_Color c, int x, int y, int maxw, bool center) {
            if (!fnt || str.empty()) return;
            SDL_Surface* s = ttf_render_text_blended(fnt, str, c);
            if (!s) return;
            SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
            if (t) {
                int w = std::min(s->w, maxw);
                SDL_Rect src = {0, 0, w, s->h};
                SDL_Rect r = {center ? x - w / 2 : x, y, w, s->h};
                SDL_RenderCopy(renderer, t, &src, &r);
                SDL_DestroyTexture(t);
            }
            SDL_FreeSurface(s);
        };
        text(f24 ? f24 : f18, "Connected Controllers", theme_cfg.menu_item_selected, bx + bw / 2, by + 12, bw - 20, true);
        if (rows.empty()) text(f18, "(no controllers connected)", theme_cfg.menu_item_normal, bx + 20, by + title_h, bw - 40, false);
        for (int i = 0; i < visible && scroll + i < (int)rows.size(); i++) {
            int idx = scroll + i, ry = by + title_h + i * row_h;
            if (idx == sel) {
                SDL_Rect hl = {bx + 8, ry - 3, bw - 16, row_h - 2};
                SDL_Color hc = theme_cfg.menu_highlight;
                if (picked) { hc.r = (Uint8)std::min(255, hc.r + 40); hc.g = (Uint8)std::min(255, hc.g + 40); hc.b = (Uint8)std::min(255, hc.b + 40); }
                SDL_SetRenderDrawColor(renderer, hc.r, hc.g, hc.b, hc.a);
                SDL_RenderFillRect(renderer, &hl);
            }
            SDL_Color c = (idx == sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
            bool fx = rows[idx].fixed;
            std::string pl = (idx < MAX_PLAYERS) ? "P" + std::to_string(idx + 1) : "--";
            if (fx && idx != sel) c = theme_cfg.menu_hint;
            text(f18, pl, c, bx + 24, ry, 50, false);
            text(f18, rows[idx].vidpid, c, bx + 84, ry, 120, false);
            text(f18, rows[idx].label + (fx ? "   (fixed)" : (idx == sel && picked ? "   <  >" : "")), c, bx + 210, ry, bw - 230, false);
        }
        if (pads_any_fixed(rows)) {
            text(f18, "Xbox controllers always take the first players.", theme_cfg.menu_hint, bx + bw / 2, by + bh - foot_h, bw - 40, true);
            text(f18, "The order applies to the other controllers.", theme_cfg.menu_hint, bx + bw / 2, by + bh - foot_h + 22, bw - 40, true);
        }
        if ((int)rows.size() > MAX_PLAYERS) text(f18, "Only the first 5 controllers get a player number.", theme_cfg.menu_hint, bx + bw / 2, by + bh - foot_h + 46, bw - 40, true);
        text(f18, picked ? "[Up/Down] Move   [A] Drop   [B] Cancel move" : "[Up/Down] Select   [A] Pick up   [X] Default order   [B] Back",
             theme_cfg.menu_hint, bx + bw / 2, by + bh - 36, bw - 40, true);
        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }
    SDL_PumpEvents(); // flush so the closing press does not leak into the TOOLS menu
}

// TOOLS > File Manager: runs the standalone SDL2 file manager gsg-fm (/mnt/sdcard/bin/File Manager/gsg-fm) and
// waits for it to exit, same way the User Guide viewer is run. The input events the launcher missed while it was
// waiting (the buttons pressed inside the file manager) are flushed on return, or they would be replayed as
// launcher button presses (the TOOLS menu would run the next tool, close itself, etc).
void run_file_manager_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
#ifdef NATIVE_BASE_PATH
    show_message_dialog(renderer, font_path, bg_tex,
        {"The File Manager is only available on the GSG device."}, false, "OK");
#else
    if (access("/mnt/sdcard/bin/File Manager/gsg-fm", F_OK) != 0) {
        show_message_dialog(renderer, font_path, bg_tex,
            {"File Manager not found.", "Expected: /mnt/sdcard/bin/File Manager/gsg-fm"}, false, "OK");
        return;
    }
    system("cd \"/mnt/sdcard/bin/File Manager\" && ./gsg-fm");
    SDL_Window* win = SDL_GetWindowFromID(1);   // (SDL_RenderGetWindow needs SDL >= 2.0.22: the ARM build image has an older SDL2)
    if (win) SDL_RaiseWindow(win);
    SDL_Delay(150);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
#endif
}

// Copies every file under /mnt/sdcard/backup/ (created by the SD card patch
// system - the pre-patch originals) back into the matching path under
// /mnt/sdcard/, overwriting whatever the patch put there, EXCEPT:
// - retroarch/config/retroarch.cfg, which must never be restored this way
//   (it would clobber the user's current RetroArch settings, including
//   whatever RetroAchievements credentials were just set from SYSTEM)
// - start_local_sd.sh (NOT start_local_sd_custom.sh, which should still be
//   restored - the two are different files with different roles)
// Writes the copy logic to a temp shell script rather than a single
// system() line, since the find+cp-with-exclusions command is easier to
// get right and read as a small script than as one escaped one-liner.
static bool run_restore_backup_script() {
#ifdef NATIVE_BASE_PATH
    return false;
#else
    {
        std::ofstream f("/tmp/restore_backup.sh");
        if (!f.is_open()) return false;
        f << "#!/bin/sh\n";
        f << "cd /mnt/sdcard/backup || exit 1\n";
        f << "find . -type f ! -path './retroarch/config/retroarch.cfg' ! -path './start_local_sd.sh' | while read -r rel; do\n";
        f << "    dest=\"/mnt/sdcard/${rel#./}\"\n";
        f << "    mkdir -p \"$(dirname \"$dest\")\"\n";
        f << "    cp -f \"$rel\" \"$dest\"\n";
        f << "done\n";
    }
    int rc = system("sh /tmp/restore_backup.sh");
    return rc == 0;
#endif
}

// TOOLS > Restore Custom Settings from Backup: always confirms first (overwrites whatever
// the last SD card patch replaced). Same confirm/wait/result shape as the
// patch flows above.
void run_restore_backup_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
    bool go = show_message_dialog(renderer, font_path, bg_tex,
        {"Restore original files from /mnt/sdcard/backup?",
         "This overwrites files replaced by the last patch."}, true, "Yes", "No");
    if (!go) return;

    show_wait_screen(renderer, font_path, bg_tex, "Restoring backup, please wait...");
    bool ok = run_restore_backup_script();

    if (ok) {
        show_message_dialog(renderer, font_path, bg_tex,
            {"Backup restored!"}, false, "OK");
    } else {
        show_message_dialog(renderer, font_path, bg_tex,
            {"Restore failed.", "Check that /mnt/sdcard/backup exists."}, false, "OK");
    }
}

// ======================== TAB SYSTEM: WiFi scan/connect ========================

// Snapshot of /oem/wpa_supplicant.conf taken right before trying a new
// network, so a wrong password can be rolled back instead of leaving WiFi
// worse off than it was before the attempt.
static void wifi_backup_conf() {
#ifndef NATIVE_BASE_PATH
    system("cp -f /oem/wpa_supplicant.conf /oem/wpa_supplicant.conf.bak 2>/dev/null");
#endif
}

static void wifi_restore_conf() {
#ifndef NATIVE_BASE_PATH
    system("cp -f /oem/wpa_supplicant.conf.bak /oem/wpa_supplicant.conf 2>/dev/null");
#endif
}

// Whether `ssid` already has a network={} block in /oem/wpa_supplicant.conf,
// so run_wifi_network_flow can try the saved password first instead of
// always prompting for one.
static bool wifi_network_known(const std::string& ssid) {
#ifndef NATIVE_BASE_PATH
    std::ifstream in("/oem/wpa_supplicant.conf");
    std::string line;
    std::string needle = "ssid=\"" + ssid + "\"";
    while (std::getline(in, line)) {
        if (line.find(needle) != std::string::npos) return true;
    }
#endif
    return false;
}

// Writes a network={} block for `ssid` into /oem/wpa_supplicant.conf - the
// real, persistent config the boot script (S66load_wifi_modules) launches
// wpa_supplicant against. Other blocks (including the factory BSSID-pinned
// ones already found on this device) are left untouched; if this ssid
// already has a block, it's replaced (not skipped) so re-entering a
// password for a known network actually updates it instead of silently
// keeping the old one.
static void wifi_save_credentials(const std::string& ssid, const std::string& password) {
#ifndef NATIVE_BASE_PATH
    std::string needle = "ssid=\"" + ssid + "\"";
    std::vector<std::string> kept;
    {
        std::ifstream in("/oem/wpa_supplicant.conf");
        std::string line;
        std::vector<std::string> block;
        bool in_block = false;
        bool block_matches = false;
        while (std::getline(in, line)) {
            if (!in_block) {
                if (line.find("network={") != std::string::npos) {
                    in_block = true;
                    block.clear();
                    block.push_back(line);
                    block_matches = false;
                } else {
                    kept.push_back(line);
                }
            } else {
                block.push_back(line);
                if (line.find(needle) != std::string::npos) block_matches = true;
                if (line.find('}') != std::string::npos) {
                    in_block = false;
                    if (!block_matches) {
                        for (size_t i = 0; i < block.size(); i++) kept.push_back(block[i]);
                    }
                    // block_matches: drop it - a fresh block with the new
                    // password is appended below instead.
                }
            }
        }
        if (in_block) for (size_t i = 0; i < block.size(); i++) kept.push_back(block[i]); // malformed/unterminated - keep as-is
    }

    std::ofstream f("/oem/wpa_supplicant.conf");
    if (f.is_open()) {
        for (size_t i = 0; i < kept.size(); i++) f << kept[i] << "\n";
        f << "\nnetwork={\n";
        f << "\tssid=\"" << ssid << "\"\n";
        f << "\tpsk=\"" << password << "\"\n";
        f << "\tkey_mgmt=WPA-PSK\n";
        f << "}\n";
    }
#endif
}

// Triggers a scan and reads back the results via wpa_cli, same tool
// wifi_toggle already uses for status (see its "wpa_cli status" strings).
// scan_results is tab-separated: bssid / frequency / signal level / flags /
// ssid - the ssid is whatever remains after the 4th tab, which keeps SSIDs
// containing spaces intact (splitting on whitespace generally would not).
// Open/hidden networks and duplicate SSIDs from multiple APs are collapsed
// to one entry each (nothing in this flow needs to tell APs with the same
// SSID apart).
static std::vector<std::string> wifi_scan_networks() {
    std::vector<std::string> result;
#ifdef NATIVE_BASE_PATH
    return result;
#else
    system("wpa_cli -i wlan0 scan >/dev/null 2>&1");
    SDL_Delay(2500); // let the radio finish scanning before reading results
    FILE* f = popen("wpa_cli -i wlan0 scan_results 2>/dev/null", "r");
    if (!f) return result;
    char buf[512];
    bool first_line = true;
    while (fgets(buf, sizeof(buf), f)) {
        std::string line(buf);
        if (first_line) { first_line = false; continue; } // header row
        size_t pos = 0;
        int tabs = 0;
        while (tabs < 4 && pos != std::string::npos) {
            pos = line.find('\t', pos);
            if (pos != std::string::npos) { pos++; tabs++; }
        }
        if (tabs < 4) continue;
        std::string ssid = line.substr(pos);
        while (!ssid.empty() && (ssid.back() == '\n' || ssid.back() == '\r')) ssid.pop_back();
        if (ssid.empty()) continue;
        if (std::find(result.begin(), result.end(), ssid) == result.end()) result.push_back(ssid);
    }
    pclose(f);
    std::sort(result.begin(), result.end());
    return result;
#endif
}

// Scrollable network picker, same modal-loop shape as show_message_dialog
// (its own event/render loop, dimmed carousel background + themed panel).
// Returns the chosen index into `networks`, or -1 if the user backed out.
static int show_network_list(SDL_Renderer* renderer, const std::string& font_path,
                              SDL_Texture* bg_tex, const std::vector<std::string>& networks) {
    if (font_cache.find(20) == font_cache.end()) font_cache[20] = ttf_open_font(font_path, 20);
    if (font_cache.find(24) == font_cache.end()) font_cache[24] = ttf_open_font(font_path, 24);
    TTF_Font* f20 = font_cache.count(20) ? font_cache[20] : nullptr;
    TTF_Font* f24 = font_cache.count(24) ? font_cache[24] : nullptr;
    if (!f20 && !f24) return -1;
    if (networks.empty()) return -1;

    int sel = 0, scroll = 0;
    const int max_visible = 8;
    int result = -1;
    bool open = true;
    SDL_Event ev;
    Uint32 next_input = SDL_GetTicks() + 250;

    while (open) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { open = false; break; }
            if (ev.type == SDL_JOYDEVICEADDED) SDL_JoystickOpen(ev.jdevice.which);
#ifdef NATIVE_BASE_PATH
            if (ev.type == SDL_KEYDOWN) {
                int vbtn = -1;
                switch (ev.key.keysym.sym) {
                    case SDLK_UP:     vbtn = 29; break;
                    case SDLK_DOWN:   vbtn = 32; break;
                    case SDLK_a: case SDLK_RETURN: vbtn = 1; break;
                    case SDLK_b: case SDLK_ESCAPE: vbtn = 3; break;
                    default: break;
                }
                if (vbtn >= 0 && SDL_GetTicks() >= next_input) {
                    SDL_Event fake; SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN; fake.jbutton.button = (Uint8)vbtn;
                    SDL_PushEvent(&fake);
                }
            }
#endif
            if (ev.type == SDL_JOYBUTTONDOWN) {
                if (SDL_GetTicks() < next_input) continue;
                int btn = ev.jbutton.button;
                if (btn == 29 || btn == 30) {
                    sel = (sel - 1 + (int)networks.size()) % (int)networks.size();
                    if (sel < scroll) scroll = sel;
                    if (sel >= scroll + max_visible) scroll = sel - max_visible + 1;
                    play_sound(s_click);
                    next_input = SDL_GetTicks() + 150;
                } else if (btn == 32 || btn == 31) {
                    sel = (sel + 1) % (int)networks.size();
                    if (sel < scroll) scroll = 0;
                    if (sel >= scroll + max_visible) scroll = sel - max_visible + 1;
                    play_sound(s_click);
                    next_input = SDL_GetTicks() + 150;
                } else if (btn == 1) { result = sel; open = false; play_sound(s_enter); }
                else if (btn == 3 || btn == 6) { result = -1; open = false; play_sound(s_back); }
            }
        }

        int win_w = 0, win_h = 0;
        SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
        if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
        SDL_RenderFillRect(renderer, NULL);

        int row_h = 34;
        int visible = std::min((int)networks.size(), max_visible);
        int bw = std::min(win_w - 60, 520);
        int bh = 70 + visible * row_h + 40;
        int bx = (win_w - bw) / 2, by = (win_h - bh) / 2;
        SDL_Rect box = {bx, by, bw, bh};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g, theme_cfg.menu_box_bg.b, theme_cfg.menu_box_bg.a);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g, theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawRect(renderer, &box);

        if (f24) {
            SDL_Surface* s = ttf_render_text_blended(f24, "Select a network", theme_cfg.menu_item_selected);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, by + 14, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        int start_y = by + 56;
        for (int i = scroll; i < std::min(scroll + max_visible, (int)networks.size()); i++) {
            int ry = start_y + (i - scroll) * row_h;
            if (i == sel) {
                SDL_Rect hl = {bx + 8, ry - 4, bw - 16, row_h - 4};
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                SDL_RenderFillRect(renderer, &hl);
            }
            SDL_Color lc = (i == sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
            if (f20) {
                SDL_Surface* s = ttf_render_text_blended(f20, networks[i], lc);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) { SDL_Rect r = {bx + 20, ry + row_h/2 - s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                    SDL_FreeSurface(s);
                }
            }
        }

        if (f20) {
            SDL_Surface* s = ttf_render_text_blended(f20, "[A] Select  [B] Cancel", theme_cfg.menu_hint);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, by + bh - s->h - 12, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }
    return result;
}

// Grid-based on-screen keyboard for password entry (the device has no
// physical keyboard) - same 6-row layout as the GSG system's own virtual
// keyboard (not otherwise reachable from the Launcher). D-pad navigates
// cells, A presses the highlighted key (inserts a char, or triggers
// SHIFT/SPACE/BKSP/RETURN), B/X cancels outright, same as everywhere else
// in the launcher. Returns true and fills out_text only when RETURN was
// pressed; leaves out_text untouched on cancel.
static bool show_virtual_keyboard(SDL_Renderer* renderer, const std::string& font_path,
                                   SDL_Texture* bg_tex, const std::string& prompt,
                                   std::string& out_text, bool mask) {
    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    if (font_cache.find(20) == font_cache.end()) font_cache[20] = ttf_open_font(font_path, 20);
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;
    TTF_Font* f20 = font_cache.count(20) ? font_cache[20] : nullptr;
    if (!f18 && !f20) return false;

    // Same 6-row layout as the GSG device's own system virtual keyboard
    // (not otherwise reachable from the Launcher - reproduced here key for
    // key, rows top to bottom, straight from the user's own read-out of the
    // real thing). Rows 0-3 are a full 10-column alphabet/digit/symbol
    // grid; row 4 is 9 punctuation keys plus BKSP as its 10th cell; row 5
    // is the 3 wide action keys (SHIFT/SPACE/RETURN).
    static const char* ROW_LOWER[4] = { "1234567890", "abcdefghij", "klmnopqrst", "uvwxyz`<>/" };
    static const char* ROW_UPPER[4] = { "!@#$%^&*()", "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ~<>?" };
    static const char* ROW4_LOWER = "_=[]\\;',.";
    static const char* ROW4_UPPER = "-+{}|:\",.";
    static const char* ACTION_ROW[3] = {"SHIFT", "SPACE", "RETURN"};

    bool shift = false;
    int cur_row = 1, cur_col = 0; // start on the letters row
    std::string text = out_text;
    bool result = false;
    bool open = true;
    SDL_Event ev;
    Uint32 next_input = SDL_GetTicks() + 250;

    auto row_len = [&](int r) -> int { return (r <= 4) ? 10 : 3; };
    auto cell_label = [&](int r, int c) -> std::string {
        if (r <= 3) return std::string(1, shift ? ROW_UPPER[r][c] : ROW_LOWER[r][c]);
        if (r == 4) {
            if (c == 9) return "BKSP";
            return std::string(1, shift ? ROW4_UPPER[c] : ROW4_LOWER[c]);
        }
        return ACTION_ROW[c];
    };

    while (open) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) { open = false; break; }
            if (ev.type == SDL_JOYDEVICEADDED) SDL_JoystickOpen(ev.jdevice.which);
#ifdef NATIVE_BASE_PATH
            if (ev.type == SDL_KEYDOWN) {
                int vbtn = -1;
                switch (ev.key.keysym.sym) {
                    case SDLK_UP:     vbtn = 29; break;
                    case SDLK_LEFT:   vbtn = 30; break;
                    case SDLK_RIGHT:  vbtn = 31; break;
                    case SDLK_DOWN:   vbtn = 32; break;
                    case SDLK_a: case SDLK_RETURN:  vbtn = 1; break;
                    case SDLK_b: case SDLK_ESCAPE:  vbtn = 3; break;
                    case SDLK_x:                     vbtn = 0; break;
                    default: break;
                }
                if (vbtn >= 0 && SDL_GetTicks() >= next_input) {
                    SDL_Event fake; SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN; fake.jbutton.button = (Uint8)vbtn;
                    SDL_PushEvent(&fake);
                }
            }
#endif
            if (ev.type == SDL_JOYBUTTONDOWN) {
                if (SDL_GetTicks() < next_input) continue;
                int btn = ev.jbutton.button;
                if (btn == 29) {
                    cur_row = (cur_row - 1 + 6) % 6;
                    cur_col = (cur_row == 5) ? 0 : std::min(cur_col, row_len(cur_row) - 1);
                    play_sound(s_click); next_input = SDL_GetTicks() + 150;
                } else if (btn == 32) {
                    cur_row = (cur_row + 1) % 6;
                    cur_col = (cur_row == 5) ? 0 : std::min(cur_col, row_len(cur_row) - 1);
                    play_sound(s_click); next_input = SDL_GetTicks() + 150;
                } else if (btn == 30) {
                    cur_col = (cur_col - 1 + row_len(cur_row)) % row_len(cur_row);
                    play_sound(s_click); next_input = SDL_GetTicks() + 120;
                } else if (btn == 31) {
                    cur_col = (cur_col + 1) % row_len(cur_row);
                    play_sound(s_click); next_input = SDL_GetTicks() + 120;
                } else if (btn == 1) {
                    std::string key = cell_label(cur_row, cur_col);
                    if (key == "SHIFT") shift = !shift;
                    else if (key == "SPACE") text += ' ';
                    else if (key == "BKSP") { if (!text.empty()) text.pop_back(); }
                    else if (key == "RETURN") { result = true; open = false; }
                    else text += key;
                    play_sound(s_click);
                    next_input = SDL_GetTicks() + 150;
                } else if (btn == 3 || btn == 6 || btn == 0) { // B/SELECT/X: cancel, same as everywhere else in the launcher
                    result = false; open = false; play_sound(s_back);
                }
            }
        }

        int win_w = 0, win_h = 0;
        SDL_RenderGetLogicalSize(renderer, &win_w, &win_h);
        if (win_w <= 0 || win_h <= 0) SDL_GetRendererOutputSize(renderer, &win_w, &win_h);

        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderClear(renderer);
        if (bg_tex) { SDL_Rect bgr = {0, 0, win_w, win_h}; SDL_RenderCopy(renderer, bg_tex, NULL, &bgr); }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_overlay.r, theme_cfg.menu_overlay.g, theme_cfg.menu_overlay.b, theme_cfg.menu_overlay.a);
        SDL_RenderFillRect(renderer, NULL);

        int bw = std::min(win_w - 40, 620);
        int bh = 400;
        int bx = (win_w - bw) / 2, by = (win_h - bh) / 2;
        SDL_Rect box = {bx, by, bw, bh};
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_bg.r, theme_cfg.menu_box_bg.g, theme_cfg.menu_box_bg.b, theme_cfg.menu_box_bg.a);
        SDL_RenderFillRect(renderer, &box);
        SDL_SetRenderDrawColor(renderer, theme_cfg.menu_box_border.r, theme_cfg.menu_box_border.g, theme_cfg.menu_box_border.b, theme_cfg.menu_box_border.a);
        SDL_RenderDrawRect(renderer, &box);

        if (f18) {
            SDL_Surface* s = ttf_render_text_blended(f18, prompt, theme_cfg.menu_hint);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + 16, by + 12, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        std::string shown = mask ? std::string(text.size(), '*') : text;
        if (shown.empty()) shown = " ";
        int field_y = by + 40;
        SDL_Rect field = {bx + 16, field_y, bw - 32, 32};
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 160);
        SDL_RenderFillRect(renderer, &field);
        if (f20) {
            SDL_Surface* s = ttf_render_text_blended(f20, shown, theme_cfg.menu_item_selected);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {field.x + 8, field.y + field.h/2 - s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        int grid_top = field_y + 48;
        int cell_w = (bw - 32) / 10;
        int cell_h = 32;
        for (int r = 0; r < 6; r++) {
            int cols = row_len(r);
            int row_w = (r <= 4) ? cell_w * 10 : (bw - 32);
            int row_x = bx + 16 + ((bw - 32) - row_w) / 2;
            int cw = (r <= 4) ? cell_w : row_w / cols;
            for (int c = 0; c < cols; c++) {
                SDL_Rect cell = {row_x + c * cw, grid_top + r * (cell_h + 4), cw - 3, cell_h};
                bool sel = (r == cur_row && c == cur_col);
                SDL_Color cc = sel ? theme_cfg.menu_highlight : theme_cfg.menu_box_border;
                SDL_SetRenderDrawColor(renderer, cc.r, cc.g, cc.b, sel ? cc.a : 120);
                SDL_RenderFillRect(renderer, &cell);
                std::string label = cell_label(r, c);
                SDL_Color lc = sel ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
                if (f18) {
                    SDL_Surface* s = ttf_render_text_blended(f18, label, lc);
                    if (s) {
                        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                        if (t) { SDL_Rect r2 = {cell.x + cell.w/2 - s->w/2, cell.y + cell.h/2 - s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r2); SDL_DestroyTexture(t); }
                        SDL_FreeSurface(s);
                    }
                }
            }
        }

        if (f18) {
            std::string hint = "[A] Select  [B] Cancel  D-Pad: Move";
            SDL_Surface* s = ttf_render_text_blended(f18, hint, theme_cfg.menu_hint);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, by + bh - s->h - 10, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    if (result) out_text = text;
    return result;
}

// ======================== TAB SYSTEM: RetroAchievements credentials ========================

static const char* RETROARCH_CFG_PATH = "/mnt/sdcard/retroarch/config/retroarch.cfg";

// Reads a "key = \"value\"" line from retroarch.cfg. Returns "" if the key
// isn't present (doesn't distinguish "missing" from "empty" - not needed
// here, both mean "nothing to prefill").
static std::string retroarch_get_cfg_value(const std::string& key) {
    std::string result;
#ifndef NATIVE_BASE_PATH
    std::ifstream in(RETROARCH_CFG_PATH);
    std::string line;
    std::string prefix = key + " = \"";
    while (std::getline(in, line)) {
        if (line.rfind(prefix, 0) == 0) {
            size_t start = prefix.size();
            size_t end = line.find('"', start);
            if (end != std::string::npos) result = line.substr(start, end - start);
            break;
        }
    }
#endif
    return result;
}

// Updates (or appends, if somehow missing) a single "key = \"value\"" line
// in retroarch.cfg, leaving every other line untouched - same in-place
// update approach as wifi_save_credentials() for /oem/wpa_supplicant.conf,
// just simpler here since retroarch.cfg is flat key=value, not nested
// network={} blocks.
static void retroarch_set_cfg_value(const std::string& key, const std::string& value) {
#ifndef NATIVE_BASE_PATH
    std::string prefix = key + " = ";
    std::vector<std::string> lines;
    bool found = false;
    {
        std::ifstream in(RETROARCH_CFG_PATH);
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind(prefix, 0) == 0) {
                lines.push_back(prefix + "\"" + value + "\"");
                found = true;
            } else {
                lines.push_back(line);
            }
        }
    }
    if (!found) lines.push_back(prefix + "\"" + value + "\"");

    std::ofstream out(RETROARCH_CFG_PATH);
    if (out.is_open()) for (size_t i = 0; i < lines.size(); i++) out << lines[i] << "\n";
#endif
}

// SYSTEM > RetroAchievements: username (prefilled with whatever's already
// saved) then password, both via the same virtual keyboard as WiFi.
// Backing out of either step (B/SELECT/X) leaves retroarch.cfg untouched -
// nothing is written until both fields are confirmed.
void run_retroachievements_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
    std::string username = retroarch_get_cfg_value("cheevos_username");
    bool got_user = show_virtual_keyboard(renderer, font_path, bg_tex,
        "RetroAchievements Username", username, false);
    if (!got_user) return;

    std::string password; // never prefilled/echoed back, typed fresh every time
    // mask=false: same convention as the WiFi password field, left visible.
    bool got_pass = show_virtual_keyboard(renderer, font_path, bg_tex,
        "RetroAchievements Password", password, false);
    if (!got_pass) return;

    retroarch_set_cfg_value("cheevos_username", username);
    retroarch_set_cfg_value("cheevos_password", password);

    show_message_dialog(renderer, font_path, bg_tex,
        {"RetroAchievements credentials saved.", "Applied next time RetroArch loads."}, false, "OK");
}

// SYSTEM > WiFi: flips the radio on/off using whatever's already saved in
// /oem/wpa_supplicant.conf. If there's nothing saved yet, turning it on has
// nothing to connect to - tell the user to use Network instead rather than
// silently doing nothing. The chosen state is also saved to
// launcher_options.txt (wifi_radio_on), and re-applied right after
// load_options_settings() at startup, since the GSG's own boot script
// always turns the radio back on regardless of what was chosen here.
void run_wifi_toggle_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
    if (sys_wifi_is_on()) {
        sys_wifi_stop();
        wifi_radio_on = false;
        save_options_settings();
        return;
    }
    if (sys_wifi_start()) {
        wifi_radio_on = true;
        save_options_settings();
    } else {
        show_message_dialog(renderer, font_path, bg_tex,
            {"No saved WiFi network.", "Use Network to scan and connect."}, false, "OK");
    }
}

// Replaces (or appends, if absent) a "key=value" line inside a network={}
// block already collected in `block` (excludes the opening/closing brace
// lines, which callers push separately).
static void wifi_set_block_field(std::vector<std::string>& block, const std::string& key, const std::string& value) {
    std::string prefix = key + "=";
    for (size_t i = 0; i < block.size(); i++) {
        size_t p = block[i].find_first_not_of(" \t");
        if (p != std::string::npos && block[i].compare(p, prefix.size(), prefix) == 0) {
            block[i] = "\t" + prefix + value;
            return;
        }
    }
    block.push_back("\t" + prefix + value);
}

// Runs `edit` against every network={} block in /oem/wpa_supplicant.conf,
// passing whether that block matches `ssid`, then writes the result back.
// Shared by wifi_set_exclusive_priority() and wifi_reenable_all_networks().
template <typename Fn>
static void wifi_rewrite_blocks(const std::string& ssid, Fn edit) {
#ifndef NATIVE_BASE_PATH
    std::string needle = "ssid=\"" + ssid + "\"";
    std::vector<std::string> kept;
    std::ifstream in("/oem/wpa_supplicant.conf");
    std::string line;
    std::vector<std::string> block;
    bool in_block = false;
    bool block_matches = false;
    while (std::getline(in, line)) {
        if (!in_block) {
            if (line.find("network={") != std::string::npos) {
                in_block = true;
                block.clear();
                block_matches = false;
            } else {
                kept.push_back(line);
            }
        } else {
            if (line.find(needle) != std::string::npos) block_matches = true;
            bool is_close = (line.find('}') != std::string::npos);
            if (is_close) {
                edit(block, block_matches);
                kept.push_back("network={");
                for (size_t i = 0; i < block.size(); i++) kept.push_back(block[i]);
                kept.push_back(line);
                in_block = false;
            } else {
                block.push_back(line);
            }
        }
    }
    if (in_block) { kept.push_back("network={"); for (size_t i = 0; i < block.size(); i++) kept.push_back(block[i]); }

    std::ofstream f("/oem/wpa_supplicant.conf");
    if (f.is_open()) for (size_t i = 0; i < kept.size(); i++) f << kept[i] << "\n";
#endif
}

// Gives `ssid` priority=100 and disabled=0, and *disables* every other
// network outright (disabled=1) instead of just deprioritizing it. Priority
// alone isn't enough on this device: this wpa_supplicant build doesn't
// reliably prefer the higher-priority network when more than one known,
// enabled network is visible at once (e.g. a phone hotspot that's also
// saved) - it can still associate with the other one, wrongly presented as
// "connected to ssid" failing or, worse, silently connecting to the wrong
// network. Disabling the rest removes them as candidates entirely, so this
// attempt can only possibly land on `ssid`. Call wifi_reenable_all_networks()
// afterward once connected, to lift the lock for future reboots/auto-roam.
static void wifi_set_exclusive_priority(const std::string& ssid) {
    wifi_rewrite_blocks(ssid, [](std::vector<std::string>& block, bool matches) {
        wifi_set_block_field(block, "priority", matches ? "100" : "0");
        wifi_set_block_field(block, "disabled", matches ? "0" : "1");
    });
}

// Clears disabled=1 from every network (sets disabled=0), leaving priority
// untouched - so the just-connected network stays preferred on future
// reconnects, but every other known network becomes a candidate again
// instead of being locked out indefinitely by the exclusive-connect above.
static void wifi_reenable_all_networks() {
    wifi_rewrite_blocks("", [](std::vector<std::string>& block, bool) {
        wifi_set_block_field(block, "disabled", "0");
    });
}

// Restarts the radio and waits (up to 5s) for it to associate specifically
// to `ssid` - wifi_is_associated() alone only means "wlan0 is associated to
// *some* AP", which with other known networks still in the config isn't
// enough to tell a successful connection to `ssid` apart from the radio
// simply falling back to one of those others.
static bool wifi_try_connect(const std::string& ssid) {
    sys_wifi_stop();
    if (!sys_wifi_start()) return false;
    for (int i = 0; i < 10; i++) {
        SDL_Delay(500);
        if (wifi_is_associated() && sys_wifi_current_ssid() == ssid) return true;
    }
    return false;
}

// SYSTEM > Network: scan -> pick an SSID -> (re)connect. If the network is
// already known, the saved password is tried first and the virtual
// keyboard only comes up if that fails - no need to retype a password
// that's still correct. Each step can be backed out of without changing
// anything already saved.
void run_wifi_network_flow(SDL_Renderer* renderer, const std::string& font_path, SDL_Texture* bg_tex) {
    if (!sys_wifi_is_on()) {
        show_message_dialog(renderer, font_path, bg_tex,
            {"WiFi is off.", "Turn it on first to scan for networks."}, false, "OK");
        return;
    }

    show_wait_screen(renderer, font_path, bg_tex, "Scanning for networks...");
    std::vector<std::string> networks = wifi_scan_networks();
    if (networks.empty()) {
        show_message_dialog(renderer, font_path, bg_tex, {"No networks found."}, false, "OK");
        return;
    }

    int picked = show_network_list(renderer, font_path, bg_tex, networks);
    if (picked < 0) return;
    std::string ssid = networks[picked];
    bool was_known = wifi_network_known(ssid);

    // Single snapshot, taken before any mutation below (priority bump
    // and/or a saved password) - whatever happens, a failed attempt rolls
    // back to exactly this.
    wifi_backup_conf();

    bool connected = false;
    if (was_known) {
        wifi_set_exclusive_priority(ssid);
        show_wait_screen(renderer, font_path, bg_tex, "Connecting...");
        connected = wifi_try_connect(ssid);
    }

    if (!connected) {
        std::string password;
        // mask=false: the GSG's own system VKB doesn't mask the password
        // field either, so this matches that behavior intentionally.
        bool got_password = show_virtual_keyboard(renderer, font_path, bg_tex,
            was_known ? ("Saved password for " + ssid + " didn't work. Enter new password")
                      : ("Password for " + ssid),
            password, false);
        if (!got_password) {
            // Undo any priority bump from the known-network attempt above
            // so backing out here leaves nothing changed.
            wifi_restore_conf();
            sys_wifi_stop();
            sys_wifi_start();
            return;
        }

        wifi_save_credentials(ssid, password);
        wifi_set_exclusive_priority(ssid);
        show_wait_screen(renderer, font_path, bg_tex, "Connecting...");
        connected = wifi_try_connect(ssid);
    }

    if (connected) {
        // Lift the exclusive lock now that we know we're on `ssid` - other
        // known networks become candidates again for future reboots/
        // auto-roam, while `ssid` keeps priority=100 from above so it stays
        // preferred over them from now on.
        wifi_reenable_all_networks();
        show_message_dialog(renderer, font_path, bg_tex, {"Connected to " + ssid + "!"}, false, "OK");
    } else {
        // Wrong password (or unreachable network): undo the change instead
        // of leaving WiFi disconnected - restore whatever was working
        // before this attempt and bring the radio back up with it.
        wifi_restore_conf();
        sys_wifi_stop();
        sys_wifi_start();
        show_message_dialog(renderer, font_path, bg_tex,
            {"Could not connect.", "Check the password and try again.",
             "Previous WiFi settings restored."}, false, "OK");
    }
}

#ifndef CROSS_PLATFORM
// Thread che fa lampeggiare il LED di alimentazione (ON/OFF ogni 300ms)
static void* led_blink_thread(void*) {
    const char* led_paths[] = {
        "/sys/class/leds/led_pwr/brightness",
        "/sys/class/leds/key_led/brightness",
        nullptr
    };
    const char* led_path = nullptr;
    for (int i = 0; led_paths[i]; ++i) {
        std::ifstream test(led_paths[i]);
        if (test.good()) { led_path = led_paths[i]; break; }
    }
    if (!led_path) return nullptr;
    while (led_blink_active.load()) {
        { std::ofstream f(led_path); if (f) f << "1\n"; }
        for (int i = 0; i < 30 && led_blink_active.load(); ++i) usleep(10000); // 300ms ON
        { std::ofstream f(led_path); if (f) f << "0\n"; }
        for (int i = 0; i < 30 && led_blink_active.load(); ++i) usleep(10000); // 300ms OFF
    }
    // Ripristina LED acceso all'uscita
    { std::ofstream f(led_path); if (f) f << "1\n"; }
    return nullptr;
}
#endif

void show_collection_picker(SDL_Renderer* renderer, const std::string& font_path,
                            SDL_Texture* bg_tex,
                            const std::string& game_id, const std::string& game_name) {
    if (collection_names.empty()) return;

    if (font_cache.find(22) == font_cache.end()) font_cache[22] = ttf_open_font(font_path, 22);
    if (font_cache.find(18) == font_cache.end()) font_cache[18] = ttf_open_font(font_path, 18);
    TTF_Font* f22 = font_cache.count(22) ? font_cache[22] : nullptr;
    TTF_Font* f18 = font_cache.count(18) ? font_cache[18] : nullptr;

    int sel = 0;
    bool open = true;
    SDL_Event ev;
    Uint32 next_input = SDL_GetTicks() + 200;

    while (open) {
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_JOYDEVICEADDED) SDL_JoystickOpen(ev.jdevice.which);
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE) open = false;
#ifdef NATIVE_BASE_PATH
            if (ev.type == SDL_KEYDOWN) {
                int vbtn = -1;
                switch (ev.key.keysym.sym) {
                    case SDLK_UP:     vbtn = 29; break;
                    case SDLK_DOWN:   vbtn = 32; break;
                    case SDLK_a:
                    case SDLK_RETURN: vbtn = 1;  break;
                    case SDLK_b:      vbtn = 3;  break;
                    case SDLK_s:      vbtn = 7;  break;
                    default: break;
                }
                if (vbtn >= 0 && SDL_GetTicks() >= next_input) {
                    SDL_Event fake;
                    SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN;
                    fake.jbutton.button = (Uint8)vbtn;
                    SDL_PushEvent(&fake);
                }
            }
#endif
            if (ev.type == SDL_JOYBUTTONDOWN) {
                if (SDL_GetTicks() < next_input) continue;
                int btn = ev.jbutton.button;
                if (btn == 29 || btn == 30) {
                    sel = (sel - 1 + (int)collection_names.size()) % (int)collection_names.size();
                    play_sound(s_click); next_input = SDL_GetTicks() + 150;
                } else if (btn == 32 || btn == 31) {
                    sel = (sel + 1) % (int)collection_names.size();
                    play_sound(s_click); next_input = SDL_GetTicks() + 150;
                } else if (btn == 1) {
                    const std::string& cname = collection_names[sel];
                    auto& glist = collection_games[cname];
                    auto it = std::find(glist.begin(), glist.end(), game_id);
                    if (it != glist.end()) { glist.erase(it); play_sound(s_back); }
                    else { glist.push_back(game_id); play_sound(s_enter); }
                    save_collections();
                    next_input = SDL_GetTicks() + 200;
                } else if (btn == 3 || btn == 6 || btn == 7) {
                    play_sound(s_back); open = false;
                }
            }
        }

        if (bg_tex) {
            SDL_SetTextureAlphaMod(bg_tex, 140);
            SDL_RenderCopy(renderer, bg_tex, NULL, NULL);
            SDL_SetTextureAlphaMod(bg_tex, 255);
        } else {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderClear(renderer);
        }

        int sw = 0, sh = 0;
        SDL_GetRendererOutputSize(renderer, &sw, &sh);
        int row_h = theme_cfg.menu_disp_row_h;
        int max_visible = std::min((int)collection_names.size(), 8);
        int bw = sw * 2 / 3;
        int bh = 50 + max_visible * row_h;
        int bx = (sw - bw) / 2, by = (sh - bh) / 2;

        SDL_SetRenderDrawColor(renderer, 20, 20, 40, 230);
        SDL_Rect panel = {bx, by, bw, bh};
        SDL_RenderFillRect(renderer, &panel);
        SDL_SetRenderDrawColor(renderer, 80, 80, 180, 255);
        SDL_RenderDrawRect(renderer, &panel);

        if (f22) {
            std::string title = "Add to collection: " + game_name;
            SDL_Surface* s = ttf_render_text_blended(f22, title.c_str(), theme_cfg.menu_item_selected);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, by + 8, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        int scroll_off = std::max(0, sel - max_visible + 1);
        for (int i = scroll_off; i < (int)collection_names.size() && (i - scroll_off) < max_visible; i++) {
            int ry = by + 40 + (i - scroll_off) * row_h;
            if (i == sel) {
                SDL_Rect hl = {bx + 4, ry, bw - 8, row_h};
                SDL_SetRenderDrawColor(renderer, theme_cfg.menu_highlight.r, theme_cfg.menu_highlight.g, theme_cfg.menu_highlight.b, theme_cfg.menu_highlight.a);
                SDL_RenderFillRect(renderer, &hl);
            }
            const std::string& cname = collection_names[i];
            const auto& glist = collection_games.at(cname);
            bool has = std::find(glist.begin(), glist.end(), game_id) != glist.end();
            SDL_Color lc = (i == sel) ? theme_cfg.menu_item_selected : theme_cfg.menu_item_normal;
            if (f22) {
                SDL_Surface* s = ttf_render_text_blended(f22, cname.c_str(), lc);
                if (s) {
                    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                    if (t) { SDL_Rect r = {bx + 20, ry + row_h/2 - s->h/2, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                    SDL_FreeSurface(s);
                }
                SDL_Color bc = has ? theme_cfg.menu_badge_on : theme_cfg.menu_badge_off;
                SDL_Surface* bs = ttf_render_text_blended(f22, has ? "YES" : "NO", bc);
                if (bs) {
                    SDL_Texture* bt = SDL_CreateTextureFromSurface(renderer, bs);
                    if (bt) { SDL_Rect r = {bx + bw - bs->w - 20, ry + row_h/2 - bs->h/2, bs->w, bs->h}; SDL_RenderCopy(renderer, bt, NULL, &r); SDL_DestroyTexture(bt); }
                    SDL_FreeSurface(bs);
                }
            }
        }

        if (f18) {
            SDL_Surface* s = ttf_render_text_blended(f18, "[A] Add/Remove  [B/START] Close", theme_cfg.menu_hint);
            if (s) {
                SDL_Texture* t = SDL_CreateTextureFromSurface(renderer, s);
                if (t) { SDL_Rect r = {bx + bw/2 - s->w/2, by + bh + 6, s->w, s->h}; SDL_RenderCopy(renderer, t, NULL, &r); SDL_DestroyTexture(t); }
                SDL_FreeSurface(s);
            }
        }

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }
}

// Background worker: pre-populates game_count_cache (phase 1) and
// g_surf_cache for carousel images (phase 2). Exits early if g_preload_stop is set.
// system_configs is read-only after startup → safe to access without mutex.
// Phase 1 still covers every system (just an int per system - negligible
// RAM, and handy to have ready before the user ever visits one). Phase 2
// only covers `window_names` - the few systems around the current
// selection - rather than every configured system's art at once: that used
// to dump every system's full-screen background + logo into RAM
// simultaneously regardless of how many were ever actually viewed, scaling
// total RAM use with system count and causing OOM crashes on devices with
// many systems (reported directly). trim_surface_cache_to_window() keeps
// that window up to date as the user scrolls past this initial load.
static void carousel_preload_worker(std::vector<std::string> sys_names,
                                    std::vector<std::string> window_names,
                                    std::string roms_base_copy,
                                    std::string theme_path_copy) {
    // Phase 1: game counts (most impactful — recursive readdir can be slow for large collections)
    for (const auto& name : sys_names) {
        if (g_preload_stop.load(std::memory_order_relaxed)) return;
        {
            std::lock_guard<std::mutex> lk(g_count_mutex);
            if (game_count_cache.count(name)) continue; // already cached (user visited it first)
        }
        auto cfg_it = system_configs.find(name);
        if (cfg_it == system_configs.end()) continue;
        int count = count_games_recursive_impl(roms_base_copy + "/" + name, name, cfg_it->second);
        {
            std::lock_guard<std::mutex> lk(g_count_mutex);
            game_count_cache.emplace(name, count);
        }
    }
    // Phase 2: carousel images as SDL_Surface (IMG_Load is thread-safe).
    // SDL_CreateTextureFromSurface is called later on the main thread via load_texture_cached().
    for (const auto& name : window_names) {
        if (g_preload_stop.load(std::memory_order_relaxed)) return;
        preload_get_surface(theme_path_copy + "bg/" + name + ".png");
        preload_get_surface(theme_path_copy + "bg/" + name + ".jpg");
        preload_get_surface(theme_path_copy + "systems/" + name + ".png");
    }
    preload_get_surface(theme_path_copy + "bg/default.png");
    preload_get_surface(theme_path_copy + "bg/default.jpg");
    preload_get_surface(theme_path_copy + "systems/default.png");
}

// Build the list of system names for the preloader (excludes virtual/special entries).
static std::vector<std::string> preload_sys_names(const std::vector<MenuItem>& items) {
    std::vector<std::string> v;
    v.reserve(items.size());
    for (const auto& it : items)
        if (!it.is_superfolder && !it.is_collection &&
            it.name != "FAVORITES" && it.name != "LAST PLAYED")
            v.push_back(it.name);
    return v;
}

// Start (or restart) the preload thread. Stops any running thread first.
static void preload_start(const std::vector<MenuItem>& items, int selected,
                          const std::string& roms_base, const std::string& theme_path) {
    preload_stop_join();
    g_preload_stop.store(false);
    g_preload_th = std::thread(carousel_preload_worker,
                               preload_sys_names(items), carousel_window_names(items, selected),
                               roms_base, theme_path);
}

int main(int, char* argv[]) {
    // Seed rand() unconditionally and as early as possible - without this,
    // anything using rand() before music shuffle happens to run first (e.g.
    // the screensaver's shuffle-bag pick, next_screensaver_index()) draws
    // from the C library's default unseeded state, which is the same fixed
    // sequence on every single launch - the screensaver then "randomly"
    // picks the exact same order of screenshots/videos every time.
    srand((unsigned)time(nullptr));
#ifdef NATIVE_BASE_PATH
    base_p = get_native_base_path(argv[0]);
    img_p  = base_p + "images/";
#else
    (void)argv;
#endif
#ifdef BUILD_TIMESTAMP
    fprintf(stderr, "Launcher build: %s\n", BUILD_TIMESTAMP);
#else
    fprintf(stderr, "Launcher build: %s %s\n", __DATE__, __TIME__);
#endif
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_AUDIO);
#ifndef CROSS_PLATFORM
    signal(SIGTERM, SIG_IGN); 
    signal(SIGINT, SIG_IGN);
    signal(SIGHUP, SIG_IGN); 
#endif
    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG);
    load_extensions_cfg(base_p + "extensions_cfg.txt");
    if (startup_brightness >= 10) {
        apply_screen_brightness(startup_brightness);
    }
    load_superfolders();
    load_favs();
    load_lastplayed();
    load_collections();
    compute_collections_in_superfolders();

    // Helper: costruisce gli item di una collection ordinati per nome visualizzato.
    // Modifica collection_games[name] in-place (solo ordine, non contenuto) e
    // pre-warma il gamelist cache di tutti i sistemi presenti.
    // Sicuro da chiamare più volte: la seconda chiamata trova la cache già calda.
    auto build_collection_items = [&](const std::string& name) -> std::vector<MenuItem> {
        auto& gids = collection_games.at(name);
        std::vector<MenuItem> col_items;
        std::set<std::string> seen_sys;
        for (const auto& gid : gids) {
            { MenuItem m(gid.substr(gid.rfind('/') + 1), false); m.game_id = gid; col_items.push_back(m); }
            size_t sl = gid.find('/');
            if (sl != std::string::npos) {
                std::string sys = gid.substr(0, sl);
                if (!sys.empty() && !seen_sys.count(sys))
                    { seen_sys.insert(sys); get_system_gamelist(sys); }
            }
        }
        // Ordina per nome visualizzato (gamelist name se disponibile, altrimenti stem)
        std::vector<std::pair<std::string, int>> ord;
        ord.reserve(col_items.size());
        for (int k = 0; k < (int)col_items.size(); k++) {
            std::string cs, cf; split_game_id(gids[k], cs, cf);
            size_t d = cf.rfind('.'); if (d != std::string::npos) cf = cf.substr(0, d);
            const GameInfo* gi = find_game_info_for_system(cs, cf);
            std::string key = (gi && !gi->name.empty()) ? gi->name : cf;
            std::transform(key.begin(), key.end(), key.begin(), ::tolower);
            ord.push_back({key, k});
        }
        std::stable_sort(ord.begin(), ord.end(),
            [](const std::pair<std::string,int>& a, const std::pair<std::string,int>& b)
            { return a.first < b.first; });
        std::vector<MenuItem> si; std::vector<std::string> sg;
        si.reserve(col_items.size()); sg.reserve(gids.size());
        for (int r = 0; r < (int)ord.size(); r++) {
            si.push_back(col_items[ord[r].second]);
            sg.push_back(gids[ord[r].second]);
        }
        col_items = std::move(si);
        gids      = std::move(sg);
        return col_items;
    };
    load_user_ratings();
    target_spec.freq = 44100; target_spec.format = AUDIO_S16SYS; target_spec.channels = 2; target_spec.samples = 2048; target_spec.callback = NULL;
    audio_device = SDL_OpenAudioDevice(NULL, 0, &target_spec, NULL, 0);
    
    // Open all currently connected joysticks (built-in + any wireless already paired)
    SDL_JoystickEventState(SDL_ENABLE);
    for (int ji = 0; ji < SDL_NumJoysticks(); ji++) SDL_JoystickOpen(ji);
#ifdef NATIVE_BASE_PATH
    SDL_Window* window = SDL_CreateWindow("Launcher", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1024, 600, SDL_WINDOW_RESIZABLE);
    // Desktop taskbar icon for the native theme-preview build only - the GSG
    // itself boots straight to fullscreen with no window chrome/taskbar, so
    // this would be meaningless there.
    {
        SDL_Surface* icon_surf = IMG_Load((base_p + "launcher_icon.png").c_str());
        if (icon_surf) {
            SDL_SetWindowIcon(window, icon_surf);
            SDL_FreeSurface(icon_surf);
        }
    }
#else
    SDL_Window* window = SDL_CreateWindow("Launcher", 0, 0, 0, 0, SDL_WINDOW_FULLSCREEN_DESKTOP);
#endif
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) {
        std::cerr << "Error: SDL_CreateRenderer failed: " << SDL_GetError() << std::endl;
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_RenderSetLogicalSize(renderer, 1024, 600); // Scale to any output resolution (HDMI)
    hdmi_connected = detect_hdmi();
    load_hdmi_systems();

    load_options_settings();      // Load all settings: theme, display, options
    portrait_apply(renderer);     // vertical mode if it was the last orientation used and the theme has a _V version
    if (theme_has_v(current_theme) && !hdmi_connected) launcher_leds_profile(); // key 8 LED (the boot script lights the others)
    // The boot script always turns the WiFi radio on by itself, with no idea
    // what the user last chose in SYSTEM > WiFi - re-apply that choice now,
    // AND keep re-checking for a while in the main loop below: S66's own
    // WiFi-up script runs after this launcher starts, so one stop() here
    // alone routinely loses that race on real hardware.
    if (!wifi_radio_on) {
        sys_wifi_stop();
        wifi_off_enforce_until = SDL_GetTicks() + 20000;
    }
    img_p = theme_p() + "images/"; // Update image path to active theme
    theme_cfg = load_theme_config(theme_p() + "theme.cfg"); // Load theme layout/color config
    load_systems_desc();          // Load system descriptions from systems_desc.xml
    load_systems_order();         // Load custom system sort order (systems_order.xml)
    load_and_convert_sound((theme_p() + "sounds/click.wav").c_str(), s_click);
    load_and_convert_sound((theme_p() + "sounds/enter.wav").c_str(), s_enter);
    load_and_convert_sound((theme_p() + "sounds/back.wav").c_str(), s_back);
    load_and_convert_sound((theme_p() + "sounds/fav.wav").c_str(), s_fav);

    int screen_w, screen_h;
    { // real screen size: with the vertical-mode canvas set as render target it would report the canvas size instead
        SDL_Texture* prev_target = SDL_GetRenderTarget(renderer);
        SDL_SetRenderTarget(renderer, nullptr);
        SDL_GetRendererOutputSize(renderer, &screen_w, &screen_h);
        SDL_SetRenderTarget(renderer, prev_target);
    }
    const int screen_w0 = screen_w, screen_h0 = screen_h; // real output size: in vertical mode the drawing area is g_sw x g_sh instead

    font_tex        = load_theme_image(renderer, "font_map.png");
    tex_star_filled = load_theme_image(renderer, "star_filled.png");
    tex_star_empty  = load_theme_image(renderer, "star_empty.png");
    std::string font_path = find_font_path();
    TTF_Font* font_16 = nullptr;
    TTF_Font* font_20 = nullptr;
    TTF_Font* font_24 = nullptr;
    // Altezza reale in pixel del font large (varia per famiglia/stile, NON uguale a font_large pt)
    int font_large_h = theme_cfg.font_large;

    if (ttf_init()) {
        ttf_available = true;
        font_16 = ttf_open_font(font_path, theme_cfg.font_small);
        font_20 = ttf_open_font(font_path, theme_cfg.font_medium);
        font_24 = ttf_open_font(font_path, theme_cfg.font_large);
        if (!font_16 || !font_20 || !font_24) {
            std::cerr << "Warning: TTF font load failed from " << font_path << ". Falling back to bitmap font.\n";
            ttf_quit();
            ttf_available = false;
            font_16 = font_20 = font_24 = nullptr;
        } else {
            font_cache[theme_cfg.font_small]  = font_16;
            font_cache[theme_cfg.font_medium] = font_20;
            font_cache[theme_cfg.font_large]  = font_24;
            if (pTTF_FontHeight && font_24) font_large_h = pTTF_FontHeight(font_24);
        }
    } else {
        std::cerr << "Warning: SDL2_ttf not available. Using bitmap font fallback.\n";
    }

    if (!ttf_available && !font_tex) {
        std::cerr << "Error: No usable font available (bitmap and TTF missing).\n";
        return 1;
    }
    
    SDL_Texture *icons_tex = load_theme_image(renderer, "icons.png");
    SDL_Texture *favorite_tex = load_theme_image(renderer, "Favorite.png");
    SDL_Texture *trophy_tex   = load_theme_image(renderer, "trophy.png");
    SDL_Texture *no_art_tex = load_theme_image(renderer, "no_art.png");
    // Default 3dbox placeholder: themes/<theme>/images/3dbox_default.{png,jpg,...}
    auto load_box3d_default = [&]() -> SDL_Texture* {
        std::string fp = find_file_ignore_case(img_p, "3dbox_default");
        if (fp.empty() && current_theme != "default")
            fp = find_file_ignore_case(base_p + "themes/default/images", "3dbox_default");
        return fp.empty() ? nullptr : load_texture(renderer, fp);
    };
    SDL_Texture *box3d_default_tex = load_box3d_default();
    // Folder 3dbox placeholder: themes/<theme>/images/3dbox_folder.{png,jpg,...}
    auto load_box3d_folder = [&]() -> SDL_Texture* {
        std::string fp = find_file_ignore_case(img_p, "3dbox_folder");
        if (fp.empty() && current_theme != "default")
            fp = find_file_ignore_case(base_p + "themes/default/images", "3dbox_folder");
        return fp.empty() ? nullptr : load_texture(renderer, fp);
    };
    SDL_Texture *box3d_folder_tex = load_box3d_folder();
    // CRT overlay: themes/<theme>/images/crt.png
    auto load_crt_tex = [&]() -> SDL_Texture* {
        std::string fp = find_file_ignore_case(img_p, "crt");
        if (fp.empty() && current_theme != "default")
            fp = find_file_ignore_case(base_p + "themes/default/images", "crt");
        return fp.empty() ? nullptr : load_texture(renderer, fp);
    };
    SDL_Texture *crt_tex = load_crt_tex();
    SDL_Texture *list_bg_tex = load_texture_png_jpg(renderer, theme_p() + "bg/list_bg");
    SDL_Texture *help_game_tex = load_theme_image(renderer, "help.png");
    SDL_Texture *help_menu_tex = load_theme_image(renderer, "help_menu.png");
    SDL_Texture *arrow_up_tex = load_theme_image(renderer, "up.png");
    SDL_Texture *arrow_down_tex = load_theme_image(renderer, "down.png");
    SDL_Texture *arrow_left_tex = load_theme_image(renderer, "left.png");
    SDL_Texture *arrow_right_tex = load_theme_image(renderer, "right.png");

            // --- CARICAMENTO ICONE BATTERIA (CORRETTO) ---
    std::vector<SDL_Texture*> batt_icons;
    batt_icons.push_back(load_theme_image(renderer, "Battery 01.png"));
    batt_icons.push_back(load_theme_image(renderer, "Battery 02.png"));
    batt_icons.push_back(load_theme_image(renderer, "Battery 03.png"));
    batt_icons.push_back(load_theme_image(renderer, "Battery 04-.png"));
    batt_icons.push_back(load_theme_image(renderer, "Battery 04.png"));
    SDL_Texture* batt_ch_tex = load_theme_image(renderer, "Battery 05.png");

         // --- CARICAMENTO ICONE WIFI (CORRETTO) ---
    std::vector<SDL_Texture*> wifi_icons;
    wifi_icons.push_back(load_theme_image(renderer, "Wifi_logo0.png"));
    wifi_icons.push_back(load_theme_image(renderer, "Wifi_logo1.png"));
    wifi_icons.push_back(load_theme_image(renderer, "Wifi_logo2.png"));
    wifi_icons.push_back(load_theme_image(renderer, "Wifi_logo3.png"));

    // --- Reload all theme images after a theme change ---
    bool reload_keep_music = false; // vertical/horizontal switch: same theme, so the music keeps playing
    auto reload_theme_images = [&]() {
        auto rel = [](SDL_Texture*& t) { if (t) { SDL_DestroyTexture(t); t = nullptr; } };
        rel(icons_tex);       icons_tex       = load_theme_image(renderer, "icons.png");
        rel(favorite_tex);    favorite_tex    = load_theme_image(renderer, "Favorite.png");
        rel(trophy_tex);      trophy_tex      = load_theme_image(renderer, "trophy.png");
        rel(no_art_tex);      no_art_tex      = load_theme_image(renderer, "no_art.png");
        rel(help_game_tex);  help_game_tex  = load_theme_image(renderer, "help.png");
        rel(help_menu_tex);  help_menu_tex  = load_theme_image(renderer, "help_menu.png");
        rel(arrow_up_tex);   arrow_up_tex   = load_theme_image(renderer, "up.png");
        rel(arrow_down_tex); arrow_down_tex = load_theme_image(renderer, "down.png");
        rel(arrow_left_tex); arrow_left_tex = load_theme_image(renderer, "left.png");
        rel(arrow_right_tex);arrow_right_tex= load_theme_image(renderer, "right.png");
        rel(box3d_default_tex); box3d_default_tex = load_box3d_default();
        rel(box3d_folder_tex);  box3d_folder_tex  = load_box3d_folder();
        rel(crt_tex);           crt_tex           = load_crt_tex();
        rel(batt_ch_tex);    batt_ch_tex    = load_theme_image(renderer, "Battery 05.png");
        for (int i = 0; i < (int)batt_icons.size(); i++) rel(batt_icons[i]);
        batt_icons[0] = load_theme_image(renderer, "Battery 01.png");
        batt_icons[1] = load_theme_image(renderer, "Battery 02.png");
        batt_icons[2] = load_theme_image(renderer, "Battery 03.png");
        batt_icons[3] = load_theme_image(renderer, "Battery 04-.png");
        batt_icons[4] = load_theme_image(renderer, "Battery 04.png");
        for (int i = 0; i < (int)wifi_icons.size(); i++) rel(wifi_icons[i]);
        wifi_icons[0] = load_theme_image(renderer, "Wifi_logo0.png");
        wifi_icons[1] = load_theme_image(renderer, "Wifi_logo1.png");
        wifi_icons[2] = load_theme_image(renderer, "Wifi_logo2.png");
        wifi_icons[3] = load_theme_image(renderer, "Wifi_logo3.png");
        // Reload fonts per il nuovo tema (font_path può cambiare se il tema ha un suo font)
        for (auto& fc : font_cache) ttf_close_font(fc.second);
        font_cache.clear();
        font_path = find_font_path();
        if (ttf_available) {
            font_16 = ttf_open_font(font_path, theme_cfg.font_small);
            font_20 = ttf_open_font(font_path, theme_cfg.font_medium);
            font_24 = ttf_open_font(font_path, theme_cfg.font_large);
            if (font_16 && font_20 && font_24) {
                font_cache[theme_cfg.font_small]  = font_16;
                font_cache[theme_cfg.font_medium] = font_20;
                font_cache[theme_cfg.font_large]  = font_24;
                if (pTTF_FontHeight && font_24) font_large_h = pTTF_FontHeight(font_24);
            } else {
                std::cerr << "Warning: TTF font reload failed for new theme. Keeping previous fonts.\n";
            }
        }
        if (reload_keep_music) return;
        // Rescan music for new theme and restart if enabled
        music_tracks = scan_music_tracks(current_theme);
        music_shuffle_bag.clear(); // track list changed - old shuffle indices no longer apply
        // With shuffle on, the FIRST track picked for this theme should come
        // from the shuffle bag too, not from resolve_music_track_index's
        // "resume the last-played track, else alphabetical track 0" logic -
        // otherwise every theme switch (and every cold boot, see the other
        // call site below) deterministically starts on the same track
        // before shuffle ever gets a say, which is what "music shuffle: on"
        // is supposed to prevent in the first place.
        music_track_index = music_shuffle ? next_shuffle_track_index()
                                           : resolve_music_track_index(music_tracks, load_music_track_for_theme(current_theme));
        if (music_enabled && !music_tracks.empty())
            start_music(music_tracks[music_track_index]);
        else
            stop_music();
    };

    int w_idx = 0; // Indice per l'icona attuale
    Uint32 last_w_check = 0;


    int b_idx = 0;
    int battery_pct = -1;
    bool is_ch = false;
#ifndef CROSS_PLATFORM
    bool prev_is_ch = true; // Inizializzato a true per forzare la scrittura LED al primo ciclo
#endif
    Uint32 last_b_check = 0;

    // --- CARICAMENTO ICONE VOLUME ---
    SDL_Texture* vol_icons[11] = {};
    for (int i = 0; i <= 10; i++) {
        vol_icons[i] = load_theme_image(renderer, "vol_" + std::to_string(i) + ".png");
    }
    int vol_level = -1;       // Livello volume corrente (0-10)
    Uint32 vol_show_until = 0; // Tick fino a cui mostrare overlay

#ifndef CROSS_PLATFORM
    // Apri /dev/input/eventN in non-blocking per leggere tasti volume
    int vol_fds[8]; int vol_fd_count = 0;
    for (int i = 0; i < 8 && vol_fd_count < 8; i++) {
        char devpath[64];
        snprintf(devpath, sizeof(devpath), "/dev/input/event%d", i);
        int fd = open(devpath, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) { vol_fds[vol_fd_count++] = fd; }
    }

    // Leggi volume iniziale da amixer Master
    {
        FILE* fp = popen("amixer sget Master 2>/dev/null", "r");
        if (fp) {
            char buf[256]; int pct = -1;
            while (fgets(buf, sizeof(buf), fp)) {
                char* p = strstr(buf, "[");
                while (p) {
                    int v = 0;
                    if (sscanf(p, "[%d%%]", &v) == 1) { pct = v; break; }
                    p = strstr(p + 1, "[");
                }
                if (pct >= 0) break;
            }
            pclose(fp);
            if (pct >= 0) { vol_level = (pct + 5) / 10; if (vol_level > 10) vol_level = 10; }
        }
        if (vol_level < 0) vol_level = 7;
    }
#else
    vol_level = 7; // Default on non-Linux
#endif

#ifdef NATIVE_BASE_PATH
    // base_p is .../bin/AGSG_CCF_FE/ — go up 2 levels to reach SD root
    auto go_up = [](const std::string& p, int n) {
        std::string r = p;
        if (!r.empty() && r.back() == '/') r.pop_back();
        for (int i = 0; i < n; i++) {
            size_t sl = r.rfind('/');
            if (sl == std::string::npos) return std::string("./");
            r = r.substr(0, sl);
        }
        return r + "/";
    };
    std::string sd_root = go_up(base_p, 2);
    std::string roms_base = find_subdir_ignore_case(sd_root, "Games");
    if (roms_base.empty()) roms_base = sd_root + "Games";
#else
    std::string roms_base = find_subdir_ignore_case("/sdcard", "Games");
    if (roms_base.empty()) roms_base = "/sdcard/Games"; // fallback
#endif
    gamelist_roms_base = roms_base;
    std::string current_rel = "", current_sys = "";
    if (screensaver_pool_wanted()) build_screensaver_pool_async();

    // --- SUPERFOLDER: carousel stack and current node ---
    struct CarouselState { std::vector<MenuItem> items; int selected; const SuperFolderNode* sf_node; };
    std::vector<CarouselState> carousel_stack;
    const SuperFolderNode* current_sf_node = nullptr; // nullptr = main carousel

    // Build main carousel: SuperFolders, sistemi, collection nell'ordine corretto.
    // In modalità custom (system_sort_order==2) tutti e tre seguono systems_custom_order.
    auto build_main_carousel = [&]() -> std::vector<MenuItem> {
        std::vector<MenuItem> result;
        std::vector<MenuItem> all_sys = scan_directory(roms_base, true);
        std::vector<MenuItem> unassigned;
        for (auto& it : all_sys) {
            if (hdmi_connected && !hdmi_supported_systems.empty()) {
                std::string low = it.name;
                std::transform(low.begin(), low.end(), low.begin(), ::tolower);
                low.erase(std::remove(low.begin(), low.end(), ' '), low.end());
                if (hdmi_supported_systems.count(low) == 0) continue;
            }
            if (systems_in_superfolders.count(it.name) == 0)
                unassigned.push_back(it);
        }
        if (!show_empty_systems) {
            unassigned.erase(std::remove_if(unassigned.begin(), unassigned.end(), [&](const MenuItem& mit) {
                return count_games_recursive(roms_base + "/" + mit.name, mit.name) == 0;
            }), unassigned.end());
        }
        if (system_sort_order == 2 && !systems_custom_order.empty()) {
            // Custom: SuperFolders, sistemi E collection seguono l'ordine in systems_custom_order.
            // Gli elementi non presenti nel file vanno in fondo (SF → sistemi → collection).
            std::vector<MenuItem> ordered;
            std::set<std::string> placed_sf, placed_sys, placed_col;

            for (const auto& s : systems_custom_order) {
                // È un SuperFolder?
                for (const auto& sf : superfolder_roots)
                    if (sf.name == s) { ordered.push_back({sf.name, true, true}); placed_sf.insert(s); break; }
                if (placed_sf.count(s)) continue;
                // È un sistema?
                for (const auto& it : unassigned)
                    if (it.name == s) { ordered.push_back(it); placed_sys.insert(s); break; }
                if (placed_sys.count(s)) continue;
                // È una collection?
                if (collection_games.count(s) && !collections_in_superfolders.count(s)) {
                    if (show_empty_systems || !collection_games.at(s).empty()) {
                        ordered.push_back(MenuItem{s, true, false, true});
                        placed_col.insert(s);
                    }
                }
            }
            // SuperFolders non presenti nel file di ordine
            for (const auto& sf : superfolder_roots)
                if (!placed_sf.count(sf.name)) ordered.push_back({sf.name, true, true});
            // Sistemi non presenti nel file di ordine
            for (const auto& it : unassigned)
                if (!placed_sys.count(it.name)) ordered.push_back(it);
            // Collection non presenti nel file di ordine
            for (const auto& cname : collection_names) {
                if (collections_in_superfolders.count(cname)) continue;
                if (!show_empty_systems && collection_games.at(cname).empty()) continue;
                if (!placed_col.count(cname))
                    ordered.push_back(MenuItem{cname, true, false, true});
            }
            result.insert(result.end(), ordered.begin(), ordered.end());
        } else {
            // Ordine non-custom: SuperFolders prima, poi sistemi ordinati, poi collection
            for (const auto& sf : superfolder_roots)
                result.push_back({sf.name, true, true});
            std::sort(unassigned.begin(), unassigned.end(), compare_systems);
            result.insert(result.end(), unassigned.begin(), unassigned.end());
            for (const auto& cname : collection_names) {
                if (collections_in_superfolders.count(cname)) continue;
                if (!show_empty_systems && collection_games.at(cname).empty()) continue;
                result.push_back(MenuItem{cname, true, false, true});
            }
        }
        if (!result.empty())
            result.insert(result.begin(), MenuItem{"FAVORITES", true, false});
        result.push_back(MenuItem{"LAST PLAYED", true, false});
        return result;
    };

    std::vector<MenuItem> items = build_main_carousel();
    int selected = 0, scroll = 0, last_main_sel = 0, g_count = 0;
    bool in_games = false, in_favorites = false, in_lastplayed = false, in_collection = false, running = true;
    std::string current_collection_name;
    // Key of the list being shown, for the "names shown" setting (see names_per_view)
    auto names_key_now = [&]() -> std::string {
        if (in_favorites)  return "FAVORITES";
        if (in_lastplayed) return "LAST PLAYED";
        if (in_collection) return "COLLECTION:" + current_collection_name;
        return current_sys;
    };
    auto names_mode_now = [&]() -> int { return names_eff_mode(names_key_now()); };
    std::vector<int> subfolder_nav_stack; // memorizza gli indici dei folder aperti per ripristinarli al B
#ifdef NATIVE_BASE_PATH
    bool show_kb_help = false;
#endif
    SDL_Event event;
    // Lista sistemi per navigazione sinistra/destra nella lista giochi
    std::vector<std::string> system_list;
    std::vector<std::string> sf_collection_list; // collection nel SF corrente (svuotato fuori dai SF)
    auto rebuild_system_list = [&]() {
        system_list.clear();
        sf_collection_list.clear();
        for (const auto& it : items)
            if (it.name != "FAVORITES" && it.name != "LAST PLAYED" && !it.is_superfolder) {
                if (!it.is_collection) system_list.push_back(it.name);
                else                   sf_collection_list.push_back(it.name);
            }
    };
    rebuild_system_list();

    SDL_Texture *bg_cur = nullptr, *dev_cur = nullptr, *dev_prev = nullptr, *dev_next = nullptr, *box_art = nullptr, *screenshot_tex = nullptr, *marquee_tex = nullptr, *ctrl_cur = nullptr;
    bool last_carousel_vertical = theme_cfg.carousel_vertical;
    float slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw; int slide_dir = 1; std::string last_bg = "";
    float carousel_idle_time = 0.0f; // tempo a riposo per l'effetto floating

    // --- SCREENSAVER ---
    // Il timer di inattività avanza solo qui, nel loop principale: i sottomenu
    // (impostazioni, ricerca, theme selector) hanno ciascuno un proprio loop
    // bloccante separato, quindi lo screensaver semplicemente non può scattare
    // mentre sono aperti (il loop principale è fermo finché non ritornano) -
    // comportamento scelto deliberatamente, vedi project memory.
    bool  screensaver_active = false;
    float screensaver_idle_timer = 0.0f;
    float screensaver_video_timer = 0.0f;
    int   screensaver_cur_idx = -1;
    SDL_Texture* screensaver_img_tex = nullptr; // screenshot-slideshow fallback when no videos are found
    std::string screensaver_display_name; // "System - Game Name", shown when screensaver_show_info is on

    // Shows one screensaver entry (video or, as a fallback when no videos
    // exist anywhere, a screenshot) - branches on ScreensaverEntry::is_video
    // so the rest of the screensaver logic doesn't need to care which mode
    // is active.
    auto screensaver_show_entry = [&](int idx) {
        if (screensaver_img_tex) { SDL_DestroyTexture(screensaver_img_tex); screensaver_img_tex = nullptr; }
        ScreensaverEntry e = screensaver_entry_at(idx);
        if (e.is_video) {
            start_video_preview(e.media_path, !screensaver_video_sound);
        } else {
            stop_video_preview();
            screensaver_img_tex = load_texture(renderer, e.media_path);
        }
        std::string disp = e.rom_filename;
        { size_t d = disp.find_last_of('.'); if (d != std::string::npos) disp = disp.substr(0, d); }
        const GameInfo* gi = find_game_info_for_system(e.system, disp);
        if (gi && !gi->name.empty()) disp = gi->name;
        screensaver_display_name = e.system + " - " + disp;
    };
    auto screensaver_clear_entry = [&]() {
        stop_video_preview();
        if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
        if (screensaver_img_tex) { SDL_DestroyTexture(screensaver_img_tex); screensaver_img_tex = nullptr; }
        screensaver_exit_static(); // no-op if brightness wasn't dimmed
        screensaver_leds_restore();
    };
    // Resume the carousel music stop_music() paused for the screensaver
    // (same restart-from-the-top behavior already used elsewhere in this
    // file when returning from a game) - only on the carousel, never inside
    // a game list, matching the existing music convention. Kept separate
    // from screensaver_clear_entry() so the "A launches a game" dismiss
    // path can skip it instead of resuming music for a split second right
    // before stopping it again for the launch.
    auto screensaver_resume_music = [&]() {
        if (!in_games && music_enabled && !music_tracks.empty()) start_music(music_tracks[music_track_index]);
    };
    // Starts the screensaver right now (idle timeout, or the HOME button when home_mode == 4).
    // Returns false when it cannot start (already active, or Video/Screenshot mode with no media found yet).
    auto screensaver_start = [&]() -> bool {
        if (screensaver_active) return false;
        if (screensaver_media_mode < 2 && !screensaver_pool_has_media()) return false;
        // Pause the carousel music for every mode - it would
        // otherwise overlap the video's own soundtrack (Video mode)
        // or just keep draining battery pointlessly while idle
        // (Static mode, whose whole point is to save power).
        stop_music();
        if (screensaver_media_mode >= 2) {
            // Static / Blank: no media to pick, just a dark clock screen -
            // dim the backlight for the actual battery saving.
            // Reset screensaver_cur_idx so a stale index left over
            // from a previous Video/Screenshot activation can't be
            // mistaken for "A launches this game" below.
            screensaver_cur_idx = -1;
            // A gamelist preview video may already be playing (with
            // its own queued audio): Static never calls
            // screensaver_show_entry(), so stop it here or its sound
            // would keep playing right under the dark screen.
            stop_video_preview();
            screensaver_active = true;
            if (screensaver_media_mode == 3) screensaver_enter_blank(); else screensaver_enter_static();
        } else {
            screensaver_cur_idx = next_screensaver_index();
            if (screensaver_cur_idx >= 0) {
                screensaver_active = true;
                screensaver_video_timer = 0.0f;
                screensaver_show_entry(screensaver_cur_idx);
            }
        }
        if (screensaver_active) screensaver_leds_dim();
        return screensaver_active;
    };
    SDL_Color white = theme_cfg.color_text;
    Uint32 selection_timer = 0, input_delay = 0;
    // One-shot joystick reinit 2s dopo il boot: al boot il device può essere aperto
    // prima che il kernel/udev finisca il suo init, causando button ID errati (es. vol 14/16).
    // Il reinit rilegge il device con il mapping definitivo, identico a quello post-gioco.
    Uint32 boot_joy_reinit = SDL_GetTicks() + 2000;
    bool needs_art_update = false;
    bool needs_boxart_immediate = false; // in 3dbox mode: carica boxart subito senza delay
    Uint32 boxart_loaded_at_timer = 0xFFFFFFFFu; // selection_timer al momento dell'ultimo caricamento immediato
    std::string pending_video_path = ""; // video waiting for delay before start
    Uint32 video_start_timer = 0;        // when pending video was queued
    Uint32 art_show_timer    = 0;        // quando l'art è stato caricato (per art_delay_ms)
    bool   art_visible       = false;    // true quando marquee/boxart-overlay devono essere mostrati
    float video_fade_alpha = 1.0f;       // 1.0 = full boxart, 0.0 = full video
    bool video_fading = false;           // fade in progress
    // Bounce on select
    float bounce_scale = 1.0f;          // scale multiplier for bounce animation
    float bounce_timer = -1.0f;         // -1 = inactive
    bool  bounce_enter_pending = false; // deferred system entry after bounce
    float marquee_pos = -40.0f; float desc_marquee_pos = -2.0f; float name_marquee_pos = -40.0f; float carousel_desc_marquee_pos = -2.0f; Uint32 last_tick = SDL_GetTicks();
    // Hold tracking for fast scroll (left/right in carousel, up/down in game list)
    bool left_held = false, right_held = false;
    bool up_held = false, down_held = false;
    Uint32 left_hold_start = 0, right_hold_start = 0;
    Uint32 up_hold_start = 0, down_hold_start = 0;
    Uint32 fast_scroll_next = UINT32_MAX; // Never fires until a directional key is first pressed
    // 3dbox carousel state
    std::map<int, SDL_Texture*> box3d_cache; // keyed by item index
    float box3d_slide_pos = 1.0f;           // animation: 0=start, slot_w=done
    int   box3d_slide_dir = 0;              // -1=left, +1=right, 0=none

    if (!items.empty()) {
        update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
        last_bg = items[selected].name;
        if (items[selected].name == "FAVORITES") {
            g_count = (int)favorites_list.size();
        } else if (items[selected].is_superfolder) {
            g_count = 0;
        } else {
            g_count = count_games_recursive(roms_base + "/" + items[selected].name, items[selected].name);
        }
    }

    // Start carousel preloader (game counts + carousel images)
    preload_start(items, selected, roms_base, theme_p());

    // Start background music (carousel)
    music_tracks = scan_music_tracks(current_theme);
    music_shuffle_bag.clear();
    // See the matching comment at the theme-switch call site: with shuffle
    // on, the boot track must come from the shuffle bag too, or startup
    // always plays the same (resumed-or-alphabetical-first) track before
    // shuffle kicks in on the next auto-advance.
    music_track_index = music_shuffle ? next_shuffle_track_index()
                                       : resolve_music_track_index(music_tracks, load_music_track_for_theme(current_theme));
    if (music_enabled && !music_tracks.empty())
        start_music(music_tracks[music_track_index]);

    bool startup_vol_pending = (startup_volume >= 0);

#ifndef NATIVE_BASE_PATH
    // Check for GSG software updates in the background, starting now - the
    // carousel below appears immediately regardless of WiFi state, instead
    // of blocking boot for up to ~26s (worst case: no WiFi at all, where
    // the old blocking wait+retries could never succeed anyway). See
    // update_check_worker()/g_update_check_ready above: the result is
    // picked up and, only if an update was actually found, shown via the
    // same confirm dialog TOOLS > Check for Updates uses, once the thread
    // finishes - the user is already in the carousel by then.
    // auto_check_updates (OPTIONS) only gates this automatic boot-time
    // check - TOOLS > Check for Updates always stays available either way.
    if (auto_check_updates)
        g_update_check_th = std::thread(update_check_worker);
#endif

    while (running) {
        Uint32 tick = SDL_GetTicks();
        float dt = (tick - last_tick) / 1000.0f;
        last_tick = tick;

        // Ri-verifica periodica "WiFi off" per i primi ~20s di vita del
        // launcher (vedi wifi_off_enforce_until sopra): se il radio risulta
        // di nuovo acceso (S66 l'ha appena riavviato), lo rispegne. Si
        // interrompe subito se l'utente stesso lo riaccende dal tab SYSTEM
        // nel frattempo (wifi_radio_on torna true), per non combattere una
        // sua scelta esplicita.
        if (wifi_off_enforce_until != 0) {
            if (wifi_radio_on || tick >= wifi_off_enforce_until) {
                wifi_off_enforce_until = 0;
            } else if (tick >= wifi_off_next_check) {
                wifi_off_next_check = tick + 1000;
                if (sys_wifi_is_on()) sys_wifi_stop();
            }
        }

        // Applica startup_volume al PRIMO frame: a questo punto tutta l'inizializzazione
        // SDL/ALSA è completata, nessun restore ALSA può sovrascrivere il nostro comando.
#ifndef CROSS_PLATFORM
        if (startup_vol_pending) {
            startup_vol_pending = false;
            char svcmd[64];
            snprintf(svcmd, sizeof(svcmd), "amixer sset Master %d%% -q 2>/dev/null", startup_volume);
            system(svcmd);
            // Sincronizza anche il display vol_level
            vol_level = (startup_volume + 5) / 10;
            if (vol_level > 10) vol_level = 10;
            if (vol_level < 0)  vol_level = 0;
        }
#endif

        // Boot-time update check running in the background (see
        // update_check_worker()) has finished - pick up the result once,
        // and only pop the confirm dialog if an update was actually found,
        // so a clean/no-WiFi check stays completely silent as before.
        if (g_update_check_ready.load()) {
            g_update_check_ready.store(false);
            if (g_update_check_th.joinable()) g_update_check_th.join();
            UpdateCheckResult chk;
            { std::lock_guard<std::mutex> lk(g_update_check_mutex); chk = g_update_check_result; }
            if (chk.kind == UpdateKind::FULL || chk.kind == UpdateKind::PATCH)
                run_update_flow_for_result(renderer, font_path, bg_cur, true, chk);
        }

        // Naviga tra sistemi E collection dentro un SuperFolder (dir: +1=avanti, -1=indietro).
        // Deve stare nel loop per catturare 'tick' e le altre variabili locali.
        auto navigate_sf = [&](int dir) {
            int total_sys = (int)system_list.size();
            int total_col = (int)sf_collection_list.size();
            int total_nav = total_sys + total_col;
            if (total_nav == 0) return;
            int nav_idx = 0;
            if (in_collection) {
                for (int i = 0; i < total_col; i++)
                    if (sf_collection_list[i] == current_collection_name) { nav_idx = total_sys + i; break; }
            } else {
                for (int i = 0; i < total_sys; i++)
                    if (system_list[i] == current_sys) { nav_idx = i; break; }
            }
            nav_idx = (nav_idx + dir + total_nav) % total_nav;
            stop_video_preview();
            if (video_texture)  { SDL_DestroyTexture(video_texture);  video_texture  = nullptr; }
            if (box_art)        { SDL_DestroyTexture(box_art);        box_art        = nullptr; }
            if (screenshot_tex) { SDL_DestroyTexture(screenshot_tex); screenshot_tex = nullptr; }
            if (marquee_tex)    { SDL_DestroyTexture(marquee_tex);    marquee_tex    = nullptr; }
            { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
            if (nav_idx < total_sys) {
                in_collection = false; in_favorites = false; in_lastplayed = false;
                current_collection_name = "";
                current_sys = system_list[nav_idx];
                current_rel = "/" + current_sys;
                items = scan_directory(roms_base + current_rel, false, current_sys);
                load_gamelist(roms_base + "/" + current_sys);
                sf_reset_system(current_sys); gamelist_base_items = items;
                apply_sort_filter(items, current_gamelist, current_sys, current_rel);
                last_main_sel = nav_idx;
            } else {
                int ci = nav_idx - total_sys;
                in_collection = true; in_favorites = false; in_lastplayed = false;
                current_collection_name = sf_collection_list[ci];
                current_sys = ""; current_rel = "";
                items = build_collection_items(current_collection_name);
                current_gamelist.clear();
                sf_reset(); gamelist_base_items = items;
                build_sf_aux_for_col(current_collection_name);
                apply_sort_filter(items, sf_aux_gl, "", "");
                last_main_sel = nav_idx;
            }
            selected = 0; scroll = 0;
            needs_art_update = true; selection_timer = tick;
            play_sound(s_click);
        };

        // Auto-advance: quando una traccia finisce, avvia la successiva
        if (music_autoadvance && music_track_ended.exchange(false) && music_enabled && !music_tracks.empty()) {
            music_track_index = music_shuffle ? next_shuffle_track_index()
                                               : (music_track_index + 1) % (int)music_tracks.size();
            const std::string& p = music_tracks[music_track_index];
            size_t sl = p.find_last_of('/');
            music_track_name_overlay = (sl != std::string::npos) ? p.substr(sl + 1) : p;
            size_t dot = music_track_name_overlay.find_last_of('.');
            if (dot != std::string::npos) music_track_name_overlay = music_track_name_overlay.substr(0, dot);
            music_track_name_until = tick + 3000;
            save_music_track_for_theme(current_theme, music_track_name_overlay);
            start_music(p);
        }

#ifndef CROSS_PLATFORM
        // One-shot: reinit joystick 2s dopo il boot per riprendere il mapping definitivo
        if (boot_joy_reinit && tick >= boot_joy_reinit) {
            boot_joy_reinit = 0;
            SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
            SDL_InitSubSystem(SDL_INIT_JOYSTICK);
            SDL_JoystickEventState(SDL_ENABLE);
            for (int ji = 0; ji < SDL_NumJoysticks(); ji++) SDL_JoystickOpen(ji);
        }
#endif

        // --- LOGICA MARQUEE ---
        static int last_selected = -1;
        static std::string last_dn = "";
        int lim_w = theme_cfg.list_text_max_w;
        if (in_games && !items.empty() && selected < (int)items.size()) {
            std::string dn = items[selected].name;
            if (!items[selected].is_dir) {
                // Per i favoriti/lp/collection usa il nome dal game_id (con estensione ROM).
                // items[selected].game_id viaggia con l'item durante sort/filter.
                if (!items[selected].game_id.empty()) {
                    const std::string& gid = items[selected].game_id;
                    size_t sl = gid.find_last_of('/');
                    dn = (sl != std::string::npos) ? gid.substr(sl + 1) : gid;
                }
                size_t dot = dn.find_last_of(".");
                if (dot != std::string::npos) dn = dn.substr(0, dot);
                std::string rom_name_sel = dn;
                const int nm_sel = names_mode_now();
                if (nm_sel != 1) {
                    const GameInfo* gi_m = nullptr;
                    if (!items[selected].game_id.empty()) {
                        std::string col_sys, col_fn;
                        split_game_id(items[selected].game_id, col_sys, col_fn);
                        size_t d = col_fn.rfind('.'); if (d != std::string::npos) col_fn = col_fn.substr(0, d);
                        gi_m = find_game_info_for_system(col_sys, col_fn);
                    } else
                        gi_m = find_game_info(dn);
                    if (gi_m && !gi_m->name.empty())
                        dn = (nm_sel == 3 && gi_m->name != rom_name_sel) ? (gi_m->name + " (" + rom_name_sel + ")") : gi_m->name;
                }
            }
            if (((in_favorites && show_favorites_system_name) || in_lastplayed) && !items[selected].game_id.empty()) {
                std::string sys, fn_;
                split_game_id(items[selected].game_id, sys, fn_);
                dn = "[" + get_system_fullname(sys) + "] " + dn;  // same text the list renderer draws
            }
            // Se cambia selezione o nome, resetta marquee
            if (selected != last_selected || dn != last_dn) {
                marquee_pos = -40.0f;
                desc_marquee_pos = -2.0f;
                name_marquee_pos = -40.0f;
                last_selected = selected;
                last_dn = dn;
            }
            // Calcola larghezza reale con font_24 per coerenza con il rendering
            int tw = 0;
            if (ttf_available && font_24) {
                SDL_Surface* surf = ttf_render_text_blended(font_24, dn.c_str(), {255,255,255,255});
                if (surf) { tw = surf->w; SDL_FreeSurface(surf); }
            }
            if (tw > lim_w) {
                marquee_pos += 60.0f * dt; // Velocità scorrimento
                if (marquee_pos > (tw - lim_w + 40)) {
                    marquee_pos = -40.0f; // Loop
                }
            } else {
                marquee_pos = -40.0f;
            }
        } else {
            marquee_pos = -40.0f;
        }

#ifndef CROSS_PLATFORM
        // --- WIFI CHECK (ogni 5 secondi) ---
        if (tick - last_w_check > 5000 || last_w_check == 0) { 
            std::ifstream f_wifi("/proc/net/wireless");
            std::string line;
            int level = -999;
            if (f_wifi.is_open()) {
                while (std::getline(f_wifi, line)) {
                    if (line.find(":") != std::string::npos) {
                        std::stringstream ss(line);
                        std::string iface, status, link, level_str;
                        ss >> iface >> status >> link >> level_str;
                        try {
                            level_str.erase(std::remove(level_str.begin(), level_str.end(), '.'), level_str.end());
                            if (!level_str.empty()) level = std::stoi(level_str);
                        } catch(...) {}
                    }
                }
                f_wifi.close();
            }
            if (level == -999 || level == 0) {
                w_idx = 0;
            } else if (level < 0) {
                if (level > -55) w_idx = 3;
                else if (level > -75) w_idx = 2;
                else if (level > -90) w_idx = 1;
                else w_idx = 0;
            } else {
                if (level > 60) w_idx = 3;
                else if (level > 35) w_idx = 2;
                else if (level > 10) w_idx = 1;
                else w_idx = 0;
            }
            last_w_check = tick;
        }

        // --- BATTERIA: stato carica (ogni ciclo) ---
        {
            const char* s_paths[] = { "/sys/class/power_supply/battery/status", "/sys/class/power_supply/axp20x-battery/status", "/sys/class/power_supply/BAT0/status" };
            for (const char* p : s_paths) {
                std::ifstream f_stat(p);
                if (f_stat.is_open()) {
                    std::string status; f_stat >> status; f_stat.close();
                    is_ch = (status == "Charging" || status == "Full");
                    break;
                }
            }
        }

        // --- POWER LED: acceso quando in carica, spento quando non in carica ---
        if (!led_blink_active.load() && is_ch != prev_is_ch) {
            const char* pwr_led_paths[] = {
                "/sys/class/leds/led_pwr/brightness",
                "/sys/class/leds/key_led/brightness",
                nullptr
            };
            for (int i = 0; pwr_led_paths[i]; ++i) {
                std::ofstream f(pwr_led_paths[i]);
                if (f) { f << (is_ch ? "1\n" : "0\n"); break; }
            }
            prev_is_ch = is_ch;
        }

        // --- BATTERIA: percentuale (ogni 30 secondi) ---
        if (tick - last_b_check > 30000 || last_b_check == 0) {
            int pct = -1;
            const char* c_paths[] = { "/sys/class/power_supply/battery/capacity", "/sys/class/power_supply/axp20x-battery/capacity", "/sys/class/power_supply/BAT0/capacity" };
            for (const char* p : c_paths) {
                std::ifstream f_cap(p);
                if (f_cap.is_open()) {
                    f_cap >> pct; f_cap.close();
                    break;
                }
            }
            if (pct != -1) {
                battery_pct = pct;
                if (pct > 80) b_idx = 0;
                else if (pct > 55) b_idx = 1;
                else if (pct > 30) b_idx = 2;
                else if (pct > 10) b_idx = 3;
                else b_idx = 4;
            }
            // LED blink: attiva se batteria <= 10% e non in carica,
            // oppure se esiste il file test_led_blink.txt (per il test)
            bool test_blink = std::ifstream(base_p + "test_led_blink.txt").good();
            bool want_blink = test_blink || (b_idx == 4 && !is_ch);
            if (want_blink && !led_blink_active.load()) {
                led_blink_active = true;
                pthread_t led_tid;
                pthread_create(&led_tid, nullptr, led_blink_thread, nullptr);
                pthread_detach(led_tid);
            } else if (!want_blink && led_blink_active.load()) {
                led_blink_active = false;
            }
            last_b_check = tick;
        }
#endif // CROSS_PLATFORM

        if (!in_games && !items.empty() && items[selected].name != last_bg) {
            update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
            last_bg = items[selected].name;
            slide_pos = 0.0f;
            carousel_desc_marquee_pos = -2.0f;
            
            // Se è FAVORITES, mostra il numero di favoriti; altrimenti conta i giochi nel sistema
            if (items[selected].name == "FAVORITES") {
                g_count = (int)favorites_list.size();
            } else if (items[selected].name == "LAST PLAYED") {
                g_count = (int)lastplayed_list.size();
            } else if (items[selected].is_collection) {
                g_count = (int)collection_games.at(items[selected].name).size();
            } else if (items[selected].is_superfolder) {
                g_count = 0;
            } else {
                g_count = count_games_recursive(roms_base + "/" + items[selected].name, items[selected].name);
            }
        }

        // --- CARICAMENTO BOXART IMMEDIATO (solo modalità 3dbox) ---
        // Carica box_art e marquee subito al cambio selezione, senza aspettare il delay video.
        // Usa selection_timer come chiave: si attiva una sola volta per ogni nuova selezione.
        // Durante il fast scroll (bottone tenuto premuto oltre 2s) va soppresso: altrimenti
        // ricaricherebbe boxart+marquee da disco ad ogni singolo passo (ogni fast_scroll_interval
        // ms), che è il vero costo che rallenta lo scorrimento. Si carica una sola volta, per
        // l'elemento finale, non appena il fast scroll si ferma.
        bool fast_scrolling_now =
            (up_held    && (tick - up_hold_start    > 2000)) ||
            (down_held  && (tick - down_hold_start  > 2000)) ||
            (theme_cfg.gamelist_3dbox_enabled && left_held  && (tick - left_hold_start  > 2000)) ||
            (theme_cfg.gamelist_3dbox_enabled && right_held && (tick - right_hold_start > 2000));
        if (in_games && theme_cfg.gamelist_3dbox_enabled && needs_art_update
                && boxart_loaded_at_timer != selection_timer && !fast_scrolling_now) {
            needs_boxart_immediate = true;
        }
        if (in_games && theme_cfg.gamelist_3dbox_enabled && needs_boxart_immediate) {
            needs_boxart_immediate = false;
            boxart_loaded_at_timer = selection_timer;
            if (box_art) { SDL_DestroyTexture(box_art); box_art = nullptr; }
            if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
            if (!items.empty() && !items[selected].is_dir) {
                std::string g_name = items[selected].name;
                if (!items[selected].game_id.empty()) {
                    const std::string& gid = items[selected].game_id;
                    size_t sl = gid.find_last_of('/');
                    g_name = (sl != std::string::npos) ? gid.substr(sl + 1) : gid;
                }
                size_t dot = g_name.find_last_of("."); if (dot != std::string::npos) g_name = g_name.substr(0, dot);
                std::string sys_to_search = current_sys;
                std::string media_rel = current_rel;
                if (!items[selected].game_id.empty()) {
                    std::string tmp; split_game_id(items[selected].game_id, sys_to_search, tmp);
                    media_rel = game_id_to_cur_rel(items[selected].game_id);
                }
                {
                    std::string found_p = find_game_media(roms_base, sys_to_search, media_rel, "boxart", g_name);
                    if (!found_p.empty()) box_art = load_texture(renderer, found_p);
                }
                if (theme_cfg.marquee_enabled) {
                    std::string found_mq = find_game_media(roms_base, sys_to_search, media_rel, "marquees", g_name);
                    if (!found_mq.empty()) marquee_tex = load_texture(renderer, found_mq);
                }
            }
        }

        if (in_games && needs_art_update && (tick - selection_timer > 200)) {
            // In 3dbox mode box_art e marquee_tex sono già stati caricati dal blocco immediato:
            // non distruggerli per evitare il flash di sparizione.
            if (!theme_cfg.gamelist_3dbox_enabled) {
                if (box_art) { SDL_DestroyTexture(box_art); box_art = nullptr; }
                if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
            }
            if (screenshot_tex) { SDL_DestroyTexture(screenshot_tex); screenshot_tex = nullptr; }
            stop_video_preview();
            if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
            pending_video_path = "";
            video_fading = false;
            video_fade_alpha = 1.0f;
            art_show_timer = 0;
            art_visible    = false;

            if (!items.empty() && !items[selected].is_dir) {
                std::string g_name = items[selected].name;
                // Per i favoriti/lp/collection usa il nome reale dal game_id
                if (!items[selected].game_id.empty()) {
                    const std::string& gid = items[selected].game_id;
                    size_t sl = gid.find_last_of('/');
                    g_name = (sl != std::string::npos) ? gid.substr(sl + 1) : gid;
                }
                size_t dot = g_name.find_last_of("."); if (dot != std::string::npos) g_name = g_name.substr(0, dot);

                std::string sys_to_search = current_sys;
                std::string media_rel = current_rel;
                if (!items[selected].game_id.empty()) {
                    std::string tmp; split_game_id(items[selected].game_id, sys_to_search, tmp);
                    media_rel = game_id_to_cur_rel(items[selected].game_id);
                }

                // 1. Cerca boxart (solo se non già caricata dal blocco immediato)
                if (!box_art) {
                    std::string found_p = find_game_media(roms_base, sys_to_search, media_rel, "boxart", g_name);
                    if (!found_p.empty()) box_art = load_texture(renderer, found_p);
                }

                // 2. Cerca screenshot
                {
                    std::string found_ss = find_game_media(roms_base, sys_to_search, media_rel, "screenshots", g_name);
                    if (!found_ss.empty()) screenshot_tex = load_texture(renderer, found_ss);
                }

                // 3. Cerca marquee (solo se non già caricato dal blocco immediato)
                if (theme_cfg.marquee_enabled && !marquee_tex) {
                    std::string found_mq = find_game_media(roms_base, sys_to_search, media_rel, "marquees", g_name);
                    if (!found_mq.empty()) marquee_tex = load_texture(renderer, found_mq);
                }

                // 4. Cerca video: se trovato, pianifica avvio
                //    - con screenshot: aspetta video_delay_ms (screenshot visibile prima)
                //    - senza screenshot: avvia subito (nessuna immagine statica da mostrare)
                {
                    std::string video_path = find_video_file(roms_base, sys_to_search, g_name, media_rel);
                    if (!video_path.empty()) {
                        pending_video_path = video_path;
                        // Se non c'è screenshot avvia il video senza delay
                        video_start_timer = screenshot_tex ? tick : tick - (Uint32)theme_cfg.video_delay_ms;
                    } else if (!screenshot_tex) {
                        // No screenshot AND no video: mostra no_art.mp4
                        std::string no_art_vid = img_p + "no_art.mp4";
                        if (access(no_art_vid.c_str(), F_OK) != 0 && current_theme != "default")
                            no_art_vid = base_p + "themes/default/images/no_art.mp4";
                        if (access(no_art_vid.c_str(), F_OK) == 0) {
                            pending_video_path = no_art_vid;
                            video_start_timer = tick - (Uint32)theme_cfg.video_delay_ms;
                        }
                    }
                }
            }
            // A folder is shown with its own picture (folder.png / folder.jpg inside it), as if it were a screenshot.
            if (!items.empty() && items[selected].is_dir && !in_favorites && !in_lastplayed && !in_collection) {
                std::string fimg = find_folder_image(roms_base + current_rel + "/" + items[selected].name);
                if (!fimg.empty()) screenshot_tex = load_texture(renderer, fimg);
            }
            // --- 3dbox cache update ---
            if (theme_cfg.gamelist_3dbox_enabled && !items.empty()) {
                int vis   = theme_cfg.gamelist_3dbox_visible_sides;
                int total = (int)items.size();
                // Evict textures outside the visible range (wrap-aware)
                for (auto it = box3d_cache.begin(); it != box3d_cache.end(); ) {
                    int off = it->first - selected;
                    if (total > 0) {
                        while (off >  total / 2) off -= total;
                        while (off < -total / 2) off += total;
                    }
                    if (off < -(vis + 1) || off > (vis + 1)) {
                        SDL_DestroyTexture(it->second);
                        it = box3d_cache.erase(it);
                    } else { ++it; }
                }
                // Load textures for items newly in range
                for (int o = -vis; o <= vis; ++o) {
                    int idx = ((selected + o) % total + total) % total;
                    if (box3d_cache.count(idx)) continue;
                    std::string gn = items[idx].name;
                    std::string search_sys = current_sys;
                    std::string item_rel   = current_rel;
                    // Per viste speciali usa items[idx].game_id (viaggia con l'item durante sort/filter)
                    if (!items[idx].game_id.empty()) {
                        const std::string& gid = items[idx].game_id;
                        size_t sl = gid.find_last_of('/');
                        gn = (sl != std::string::npos) ? gid.substr(sl + 1) : gid;
                        std::string tmp; split_game_id(gid, search_sys, tmp);
                        item_rel = game_id_to_cur_rel(gid);
                    }
                    // Per i file rimuovi l'estensione; le cartelle non ce l'hanno
                    if (!items[idx].is_dir) {
                        size_t d = gn.find_last_of('.'); if (d != std::string::npos) gn = gn.substr(0, d);
                    }
                    SDL_Texture* tex = nullptr;
                    // Try 3dboxes (subfolder-aware)
                    std::string fp3d = find_game_media(roms_base, search_sys, item_rel, "3dboxes", gn);
                    if (!fp3d.empty()) tex = load_texture(renderer, fp3d);
                    // For games (not dirs), fallback to boxart (subfolder-aware)
                    if (!tex && !items[idx].is_dir) {
                        std::string fpba = find_game_media(roms_base, search_sys, item_rel, "boxart", gn);
                        if (!fpba.empty()) tex = load_texture(renderer, fpba);
                    }
                    if (tex) box3d_cache[idx] = tex;
                }
            }
            art_show_timer = tick;
            needs_art_update = false;
        }

        // --- AVVIO VIDEO DOPO DELAY ---
        if (in_games && !pending_video_path.empty() && (tick - video_start_timer >= (Uint32)theme_cfg.video_delay_ms)) {
            if (!video_preview_enabled) {
                pending_video_path = ""; // scarta il video senza avviarlo
            } else {
                start_video_preview(pending_video_path);
                SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
                input_delay = tick + 300;
                pending_video_path = "";
                video_fading = true;
                video_fade_alpha = 1.0f;
            }
        }

        // --- ART VISIBILITY (marquee / boxart-overlay dopo art_delay_ms) ---
        {
            int eff = (theme_cfg.art_delay_ms >= 0) ? theme_cfg.art_delay_ms : theme_cfg.video_delay_ms;
            art_visible = video_running
                       || theme_cfg.gamelist_3dbox_enabled
                       || (art_show_timer > 0 && (int)(tick - art_show_timer) >= eff);
        }

        // --- AGGIORNAMENTO FADE BOXART→VIDEO ---
        if (video_fading && video_running && video_texture) {
            float fade_step = dt / (theme_cfg.video_fade_ms > 0 ? (float)theme_cfg.video_fade_ms * 0.001f : 0.5f);
            video_fade_alpha -= fade_step;
            if (video_fade_alpha <= 0.0f) {
                video_fade_alpha = 0.0f;
                video_fading = false;
            }
        }

        // Detect vertical/horizontal mode change and reset slide_pos
        if (theme_cfg.carousel_vertical != last_carousel_vertical) {
            last_carousel_vertical = theme_cfg.carousel_vertical;
            slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
        }
        {
            float slide_max = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
            if (slide_pos < slide_max) {
                if (theme_cfg.carousel_ease_out) {
                    slide_pos += (slide_max - slide_pos) * theme_cfg.carousel_ease_out_factor * dt;
                    if (slide_max - slide_pos < 0.5f) slide_pos = slide_max;
                } else {
                    slide_pos += theme_cfg.carousel_slide_speed * dt;
                    if (slide_pos > slide_max) slide_pos = slide_max;
                }
                carousel_idle_time = 0.0f;
            } else {
                if (!in_games) carousel_idle_time += dt;
            }
        }

        // --- SCREENSAVER ---
        // Timer di inattività indipendente dall'animazione del carosello:
        // avanza ogni frame del loop principale (carosello o gamelist), si
        // azzera solo su un vero input utente (vedi SDL_JOYBUTTONDOWN sotto).
        bool screensaver_ready = screensaver_enabled && screensaver_wait_sec > 0 && !screensaver_active &&
                                  (screensaver_media_mode >= 2 || screensaver_pool_has_media());
        if (screensaver_ready) {
            screensaver_idle_timer += dt;
            if (screensaver_idle_timer >= (float)screensaver_wait_sec) {
                screensaver_start();
            }
        } else if (!screensaver_active) {
            screensaver_idle_timer = 0.0f;
        }
        if (screensaver_active && screensaver_media_mode < 2) {
            screensaver_video_timer += dt;
            if (screensaver_video_timer >= (float)screensaver_video_duration_sec) {
                screensaver_video_timer = 0.0f;
                screensaver_cur_idx = next_screensaver_index();
                if (screensaver_cur_idx >= 0) screensaver_show_entry(screensaver_cur_idx);
                else { screensaver_clear_entry(); screensaver_resume_music(); screensaver_active = false; } // pool svuotato (refresh system list?) durante la riproduzione
            }
        }

        // --- BOUNCE ON SELECT: aggiorna animazione e ingresso posticipato ---
        if (bounce_timer >= 0.0f) {
            bounce_timer += dt;
            const float BOUNCE_DUR = 0.28f;
            if (bounce_timer < BOUNCE_DUR) {
                float t = bounce_timer / BOUNCE_DUR;
                bounce_scale = 1.0f + sinf(t * 3.14159265f) * 0.13f;
            } else {
                bounce_scale = 1.0f;
                bounce_timer = -1.0f;
                if (bounce_enter_pending) {
                    bounce_enter_pending = false;
                    // Esegui l'ingresso nel sistema (posticipato al termine del bounce)
                    in_favorites = (items[selected].name == "FAVORITES");
                    in_lastplayed = (items[selected].name == "LAST PLAYED");
                    in_collection = items[selected].is_collection;
                    current_collection_name = in_collection ? items[selected].name : "";
                    current_sys = items[selected].name;
                    if (in_favorites) {
                        items = load_favorites_as_items();
                        current_rel = "";
                        current_sys = "";
                        current_gamelist.clear();
                        // Pre-warm gamelist cache per tutti i sistemi nei preferiti
                        { std::set<std::string> seen;
                          for (const auto& f : favorites_list)
                              if (!f.system.empty() && !seen.count(f.system))
                                  { seen.insert(f.system); get_system_gamelist(f.system); } }
                        sf_reset_favorites(); gamelist_base_items = items;
                        build_sf_aux_for_favs();
                        apply_sort_filter(items, sf_aux_gl, "", "");
                    } else if (in_lastplayed) {
                        items = load_lastplayed_as_items();
                        current_rel = "";
                        current_sys = "";
                        current_gamelist.clear();
                        // Pre-warm gamelist cache per tutti i sistemi nei lastplayed
                        { std::set<std::string> seen;
                          for (const auto& lp : lastplayed_list)
                              if (!lp.system.empty() && !seen.count(lp.system))
                                  { seen.insert(lp.system); get_system_gamelist(lp.system); } }
                        sf_reset(); sf_sort_mode = SF_SORT_PLAYORDER; gamelist_base_items = items;
                        build_sf_aux_for_lp();
                        apply_sort_filter(items, sf_aux_gl, "", "");
                    } else if (in_collection) {
                        items = build_collection_items(current_collection_name);
                        current_rel = "";
                        current_sys = "";
                        current_gamelist.clear();
                        sf_reset(); gamelist_base_items = items;
                        build_sf_aux_for_col(current_collection_name);
                        apply_sort_filter(items, sf_aux_gl, "", "");
                    } else {
                        current_rel = "/" + current_sys;
                        invalidate_game_count(current_sys);
                        items = scan_directory(roms_base + current_rel, false, current_sys);
                        load_gamelist(roms_base + "/" + current_sys);
                        sf_reset_system(current_sys);
                        gamelist_base_items = items;
                        apply_sort_filter(items, current_gamelist, current_sys, current_rel);
                    }
                    selected = 0; scroll = 0; in_games = true; needs_art_update = true; selection_timer = tick;
                    subfolder_nav_stack.clear();
                    left_held = right_held = up_held = down_held = false;
                    fast_scroll_next = UINT32_MAX;
                    stop_music();
                }
            }
        }

#ifndef CROSS_PLATFORM
        // --- LEGGI TASTI VOLUME da /dev/input/eventN (FUORI dal loop SDL) ---
        for (int fi = 0; fi < vol_fd_count; fi++) {
            struct input_event ie;
            while (read(vol_fds[fi], &ie, sizeof(ie)) == (ssize_t)sizeof(ie)) {
                if (ie.type == EV_KEY && ie.value == 1) {
                    if (ie.code == KEY_VOLUMEUP) {
                        if (vol_level < 10) vol_level++;
                        vol_show_until = tick + 2000;
                        char cmd[64];
                        snprintf(cmd, sizeof(cmd), "amixer sset Master %d%% 2>/dev/null &", vol_level * 10);
                        system(cmd);
                    } else if (ie.code == KEY_VOLUMEDOWN) {
                        if (vol_level > 0) vol_level--;
                        vol_show_until = tick + 2000;
                        char cmd[64];
                        snprintf(cmd, sizeof(cmd), "amixer sset Master %d%% 2>/dev/null &", vol_level * 10);
                        system(cmd);
                    }
                }
            }
        }
#endif

        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) { running = false; }
#ifdef NATIVE_BASE_PATH
            if (event.type == SDL_KEYDOWN) {
                // F11: toggle fullscreen
                if (event.key.keysym.sym == SDLK_F11) {
                    static bool is_fullscreen = false;
                    is_fullscreen = !is_fullscreen;
                    SDL_SetWindowFullscreen(window, is_fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                }
                // F1: toggle keyboard help overlay
                if (event.key.keysym.sym == SDLK_F1) { show_kb_help = !show_kb_help; }
                // F5: reload theme.cfg without restarting
                if (event.key.keysym.sym == SDLK_F5) {
                    theme_cfg = load_theme_config(theme_p() + "theme.cfg");
                    load_systems_desc();
                    img_p = theme_p() + "images/";
                    if (list_bg_tex) { SDL_DestroyTexture(list_bg_tex); list_bg_tex = nullptr; }
                    list_bg_tex = load_texture_png_jpg(renderer, theme_p() + "bg/list_bg");
                    if (tex_star_filled) { SDL_DestroyTexture(tex_star_filled); tex_star_filled = nullptr; }
                    if (tex_star_empty)  { SDL_DestroyTexture(tex_star_empty);  tex_star_empty  = nullptr; }
                    tex_star_filled = load_theme_image(renderer, "star_filled.png");
                    tex_star_empty  = load_theme_image(renderer, "star_empty.png");
                    update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                    slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                }
                // Key "1": prev music track / Key "3": next music track (carousel only)
                if (!in_games && !music_tracks.empty() && music_enabled && !event.key.repeat) {
                    auto set_track_overlay = [&](int idx) {
                        std::string p = music_tracks[idx];
                        size_t sl = p.rfind('/'); std::string n = (sl != std::string::npos) ? p.substr(sl+1) : p;
                        size_t dot = n.rfind('.'); if (dot != std::string::npos) n = n.substr(0, dot);
                        music_track_name_overlay = n;
                        music_track_name_until = tick + 3000;
                    };
                    if (event.key.keysym.sym == SDLK_1) {
                        music_track_index = (music_track_index - 1 + (int)music_tracks.size()) % (int)music_tracks.size();
                        start_music(music_tracks[music_track_index]);
                        set_track_overlay(music_track_index);
                        { std::string p = music_tracks[music_track_index]; size_t sl = p.rfind('/'); save_music_track_for_theme(current_theme, (sl != std::string::npos) ? p.substr(sl+1) : p); }
                    } else if (event.key.keysym.sym == SDLK_3) {
                        music_track_index = (music_track_index + 1) % (int)music_tracks.size();
                        start_music(music_tracks[music_track_index]);
                        set_track_overlay(music_track_index);
                        { std::string p = music_tracks[music_track_index]; size_t sl = p.rfind('/'); save_music_track_for_theme(current_theme, (sl != std::string::npos) ? p.substr(sl+1) : p); }
                    }
                }
                int vbtn = -1;
                switch (event.key.keysym.sym) {
                    case SDLK_UP:     vbtn = 29; break; // D-PAD up
                    case SDLK_DOWN:   vbtn = 32; break; // D-PAD down
                    case SDLK_LEFT:   vbtn = 30; break; // D-PAD left
                    case SDLK_RIGHT:  vbtn = 31; break; // D-PAD right
                    case SDLK_a:      vbtn = 1;  break; // A
                    case SDLK_b:      vbtn = 3;  break; // B
                    case SDLK_x:      vbtn = 0;  break; // X = ricerca
                    case SDLK_y:      vbtn = 4;  break; // Y
                    case SDLK_l:      vbtn = 2;  break; // L1
                    case SDLK_r:      vbtn = 5;  break; // R1
                    case SDLK_RETURN: vbtn = 1;  break; // Enter = A
                    case SDLK_ESCAPE:
                        if (show_kb_help) { show_kb_help = false; }
                        else { vbtn = 3; } // Esc = B (only if overlay not open)
                        break;
                    case SDLK_q:      vbtn = 28; break; // Q = HOME/exit
                    case SDLK_LSHIFT:
                    case SDLK_RSHIFT: vbtn = 6;  break; // Shift = SELECT (theme selector)
                    case SDLK_s:      vbtn = 7;  break; // S = START (collections)
                    case SDLK_TAB:    vbtn = 13; break; // Tab = SETTINGS (sort/filter)
                    case SDLK_8:
                    case SDLK_KP_8:   vbtn = 15; break; // 8 = keypad 8: toggle vertical/horizontal mode
                    default: break;
                }
                // Vertical mode: the arrow keys play the part of the GSG's built-in d-pad, so they are rotated like it
                if (g_portrait && vbtn >= 29 && vbtn <= 32) vbtn = portrait_dpad(vbtn);
                // Set held flags directly on first press (not via fake event, to avoid race with KEYUP)
                if (!event.key.repeat) {
                    if (vbtn == 30) { left_held  = true; left_hold_start  = tick; fast_scroll_next = tick + 2000; }
                    if (vbtn == 31) { right_held = true; right_hold_start = tick; fast_scroll_next = tick + 2000; }
                    if (vbtn == 29) { up_held    = true; up_hold_start    = tick; fast_scroll_next = tick + 2000; }
                    if (vbtn == 32) { down_held  = true; down_hold_start  = tick; fast_scroll_next = tick + 2000; }
                }
                // Don't push fake event for repeated arrow keys (held flags already set)
                bool is_directional = (event.key.keysym.sym == SDLK_UP || event.key.keysym.sym == SDLK_DOWN ||
                                       event.key.keysym.sym == SDLK_LEFT || event.key.keysym.sym == SDLK_RIGHT);
                if (vbtn >= 0 && !(event.key.repeat && (is_directional || vbtn == 28))) {
                    SDL_Event fake;
                    SDL_memset(&fake, 0, sizeof(fake));
                    fake.type = SDL_JOYBUTTONDOWN;
                    fake.jbutton.button = (Uint8)vbtn;
                    fake.jbutton.padding1 = PORT_FAKE_MARK; // already rotated above: launcher_poll must not rotate it again
                    SDL_PushEvent(&fake);
                }
            }
            if (event.type == SDL_KEYUP) {
                // Release directional holds on key release
                {
                    int kb = event.key.keysym.sym == SDLK_LEFT ? 30 : event.key.keysym.sym == SDLK_RIGHT ? 31 : event.key.keysym.sym == SDLK_UP ? 29 : event.key.keysym.sym == SDLK_DOWN ? 32 : -1;
                    if (kb >= 0 && g_portrait) kb = portrait_dpad(kb);
                    if (kb == 30) left_held  = false;
                    if (kb == 31) right_held = false;
                    if (kb == 29) up_held    = false;
                    if (kb == 32) down_held  = false;
                }
            }
#endif
            if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                // Release all held flags when window loses focus to avoid stuck auto-scroll
                left_held = right_held = up_held = down_held = false;
                fast_scroll_next = UINT32_MAX;
            }
            if (event.type == SDL_JOYDEVICEADDED) {
                SDL_JoystickOpen(event.jdevice.which);
            }
            if (event.type == SDL_JOYBUTTONUP) {
                if (event.jbutton.button == 30) left_held  = false;
                if (event.jbutton.button == 31) right_held = false;
                if (event.jbutton.button == 29) up_held    = false;
                if (event.jbutton.button == 32) down_held  = false;
            }
            if (event.type == SDL_JOYBUTTONDOWN) {
                // --- Volume via keypad 7 (btn 14) = down, keypad 9 (btn 16) = up ---
                // Handled before input_delay so volume responds immediately
                {
                    int vbtn = event.jbutton.button;
                    if (vbtn == 14 || vbtn == 16) {
                        if (vbtn == 16 && vol_level < 10) vol_level++;
                        if (vbtn == 14 && vol_level > 0)  vol_level--;
                        vol_show_until = tick + 2000;
                        char cmd[64];
                        snprintf(cmd, sizeof(cmd), "amixer sset Master %d%% 2>/dev/null &", vol_level * 10);
                        system(cmd);
                    }
                }
                if (tick < input_delay) continue;
                int btn = event.jbutton.button; marquee_pos = -40.0f;
                // Qualunque pressione reale conta come attività per lo screensaver.
                screensaver_idle_timer = 0.0f;
                if (screensaver_active) {
                    ScreensaverEntry sv = (btn == 1 && screensaver_launch_on_a && screensaver_media_mode < 2 && screensaver_cur_idx >= 0)
                                          ? screensaver_entry_at(screensaver_cur_idx) : ScreensaverEntry{};
                    bool do_launch = !sv.rom_filename.empty();
                    screensaver_clear_entry();
                    screensaver_active = false;
                    needs_art_update = true;
                    if (!do_launch) { screensaver_resume_music(); continue; } // dismiss-only: non passare l'evento alla gestione normale
                    // Lancio del gioco mostrato dallo screensaver - stessa sequenza di
                    // pulizia pre-lancio / ripristino post-lancio del lancio normale dal
                    // sistema (vedi "Lancio dal sistema normale" più sotto), solo con
                    // percorso/game_id presi dal pool screensaver invece che da items[selected].
                    stop_music();
                    SDL_QuitSubSystem(SDL_INIT_AUDIO);
                    if (box_art)        { SDL_DestroyTexture(box_art);        box_art        = nullptr; }
                    if (screenshot_tex) { SDL_DestroyTexture(screenshot_tex); screenshot_tex = nullptr; }
                    if (marquee_tex)    { SDL_DestroyTexture(marquee_tex);    marquee_tex    = nullptr; }
                    if (bg_cur)         { SDL_DestroyTexture(bg_cur);         bg_cur         = nullptr; }
                    if (dev_cur)        { SDL_DestroyTexture(dev_cur);        dev_cur        = nullptr; }
                    if (dev_prev)       { SDL_DestroyTexture(dev_prev);       dev_prev       = nullptr; }
                    if (dev_next)       { SDL_DestroyTexture(dev_next);       dev_next       = nullptr; }
                    if (ctrl_cur)       { SDL_DestroyTexture(ctrl_cur);       ctrl_cur       = nullptr; }
                    if (list_bg_tex)    { SDL_DestroyTexture(list_bg_tex);    list_bg_tex    = nullptr; }
                    clear_surface_cache();
                    {
                        const bool hdmi_script_exists = (access("/sdcard/start_local_sd_HDMI.sh", F_OK) == 0);
                        const std::string launch_script = (hdmi_connected && hdmi_script_exists)
                            ? "sh /sdcard/start_local_sd_HDMI.sh"
                            : "sh /sdcard/start_local_sd.sh";
                        std::string full_path = roms_base + "/" + sv.system + "/" + sv.rom_filename;
                        std::string lp_disp = sv.rom_filename;
                        { size_t d = lp_disp.find_last_of('.'); if (d != std::string::npos) lp_disp = lp_disp.substr(0, d); }
                        const GameInfo* lp_gi = find_game_info_for_system(sv.system, lp_disp);
                        if (lp_gi && !lp_gi->name.empty()) lp_disp = lp_gi->name;
                        std::string lp_game_id = sv.system + "/" + sv.rom_filename;
                        std::cerr << "[DEBUG] Lancio SCREENSAVER: " << full_path << std::endl;
                        add_to_lastplayed(lp_game_id, sv.system, lp_disp);
                        show_loading_image(renderer, roms_base + "/" + sv.system);
                        run_game_cmd(renderer, launch_script + " \"\" \"\" \"\" \"" + full_path + "\"");
                        blank_if_loading(renderer);
                    }
                    SDL_InitSubSystem(SDL_INIT_AUDIO);
                    if (audio_device) { SDL_CloseAudioDevice(audio_device); audio_device = 0; }
                    audio_device = SDL_OpenAudioDevice(NULL, 0, &target_spec, NULL, 0);
                    if (music_enabled && !music_tracks.empty())
                        start_music(music_tracks[music_track_index]);
                    SDL_Delay(800);
                    SDL_SetWindowFullscreen(window, 0);
                    blank_if_loading(renderer);
                    SDL_Delay(300);
                    SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
                    blank_if_loading(renderer);
                    SDL_RenderSetLogicalSize(renderer, 1024, 600);
                    SDL_RaiseWindow(window);
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                    // two black frames: the loading image was drawn on both back buffers, one clear would leave it on the other
                    for (int bf = 0; bf < 2; bf++) { SDL_RenderClear(renderer); SDL_RenderPresent(renderer); } g_loading_shown = false;
                    portrait_resume(renderer); // vertical mode: the launcher comes back in the orientation it had before the game
                    launcher_leds_profile();
                    SDL_PumpEvents();
                    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
                    last_tick = SDL_GetTicks();
                    input_delay = last_tick + 300;
                    left_held = right_held = up_held = down_held = false;
                    fast_scroll_next = UINT32_MAX;
                    list_bg_tex = load_texture_png_jpg(renderer, theme_p() + "bg/list_bg");
                    if (!items.empty())
                        update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                    needs_art_update = true;
                    continue;
                }
                // Track directional holds for fast scroll (ARM only; native uses KEYDOWN directly)
                if (btn == 30) { left_held  = true; left_hold_start  = tick; fast_scroll_next = tick + 2000; }
                if (btn == 31) { right_held = true; right_hold_start = tick; fast_scroll_next = tick + 2000; }
                if (btn == 29) { up_held    = true; up_hold_start    = tick; fast_scroll_next = tick + 2000; }
                if (btn == 32) { down_held  = true; down_hold_start  = tick; fast_scroll_next = tick + 2000; }
                if (btn == 28) {
                    if (home_mode == 1) {
                        running = false;
                    } else if (home_mode == 2 || home_mode == 3) {
                        if (in_games) {
                            // Torna alla carousel (come B al livello root)
                            play_sound(s_back);
                            stop_video_preview();
                            pending_video_path = "";
                            video_fading = false;
                            video_fade_alpha = 1.0f;
                            if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
                            if (box_art) { SDL_DestroyTexture(box_art); box_art = nullptr; }
                            if (screenshot_tex) { SDL_DestroyTexture(screenshot_tex); screenshot_tex = nullptr; }
                            if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
                            { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                            in_games = false; in_favorites = false; in_lastplayed = false; in_collection = false; current_collection_name = "";
                            current_rel = ""; current_sys = "";
                            carousel_stack.clear(); current_sf_node = nullptr;
                            items = build_main_carousel();
                            rebuild_system_list();
                            selected = last_main_sel; last_bg = "";
                            update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                            if (music_enabled && !music_tracks.empty()) start_music(music_tracks[music_track_index]);
                            input_delay = tick + 300;
                        } else if (home_mode == 3 && !items.empty() && items[0].name == "FAVORITES" && selected != 0) {
                            // Già in carousel: porta FAVORITES in primo piano
                            selected = 0; slide_dir = -1;
                            update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                            play_sound(s_click);
                            input_delay = tick + 150;
                        }
                        // home_mode == 2 && !in_games: non fa nulla
                    } else if (home_mode == 4) {
                        // Avvia subito lo screensaver (anche se l'avvio automatico e' spento);
                        // se non c'e' nulla da mostrare (nessun video/screenshot trovato) non fa niente.
                        if (!screensaver_start()) play_sound(s_back);
                    }
                    // home_mode == 0: non fa nulla
                }
                if (btn == 15) { // keypad 8: horizontal -> vertical -> vertical turned 180 degrees -> horizontal (only for a theme that has a <theme>_V folder)
                    if (hdmi_connected || !theme_has_v(current_theme)) { play_sound(s_back); input_delay = tick + 200; continue; }
                    stop_video_preview();
                    g_orient_pref = (g_orient_pref + 1) % 3;
                    portrait_apply(renderer);
                    save_options_settings();
                    img_p = theme_p() + "images/";
                    theme_cfg = load_theme_config(theme_p() + "theme.cfg");
                    load_systems_desc();
                    if (list_bg_tex) { SDL_DestroyTexture(list_bg_tex); list_bg_tex = nullptr; }
                    list_bg_tex = load_texture_png_jpg(renderer, theme_p() + "bg/list_bg");
                    if (tex_star_filled) { SDL_DestroyTexture(tex_star_filled); tex_star_filled = nullptr; }
                    if (tex_star_empty)  { SDL_DestroyTexture(tex_star_empty);  tex_star_empty  = nullptr; }
                    tex_star_filled = load_theme_image(renderer, "star_filled.png");
                    tex_star_empty  = load_theme_image(renderer, "star_empty.png");
                    reload_keep_music = true; reload_theme_images(); reload_keep_music = false;
                    for (int i = 0; i <= 10; i++) {
                        if (vol_icons[i]) { SDL_DestroyTexture(vol_icons[i]); vol_icons[i] = nullptr; }
                        vol_icons[i] = load_theme_image(renderer, "vol_" + std::to_string(i) + ".png");
                    }
                    last_bg = "";
                    update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                    slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                    clear_surface_cache();
                    preload_start(items, selected, roms_base, theme_p());
                    needs_art_update = true;
                    play_sound(s_enter);
                    input_delay = tick + 300;
                    continue;
                }
                if (btn == 6 && !in_games) { // SELECT: apri selettore tema
                    stop_video_preview();
                    bool refresh_systems = false;
                    bool theme_changed = show_theme_selector(renderer, font_path,
                                        &bg_cur, &dev_cur, &dev_prev, &dev_next,
                                        &list_bg_tex, &ctrl_cur, items, selected,
                                        &refresh_systems);
                    // This menu runs its own blocking loop, so last_tick is
                    // stale by however long it was left open - without this,
                    // the next main-loop frame sees a huge dt and immediately
                    // satisfies screensaver_idle_timer, firing the screensaver
                    // right on exit. Closing the menu counts as activity too.
                    last_tick = SDL_GetTicks();
                    screensaver_idle_timer = 0.0f;
                    if (theme_changed) {
                        reload_theme_images();
                        for (int i = 0; i <= 10; i++) {
                            if (vol_icons[i]) { SDL_DestroyTexture(vol_icons[i]); vol_icons[i] = nullptr; }
                            vol_icons[i] = load_theme_image(renderer, "vol_" + std::to_string(i) + ".png");
                        }
                        carousel_stack.clear(); current_sf_node = nullptr;
                        items = build_main_carousel(); selected = 0; last_bg = "";
                        rebuild_system_list();
                        update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                        slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                        // Restart preloader: new theme → new image paths, clear surface cache
                        clear_surface_cache();
                        preload_start(items, selected, roms_base, theme_p());
                    } else if (refresh_systems) {
                        // TOOLS > Refresh System List: rileggi le config che dipendono dai
                        // sistemi presenti su disco (estensioni rom, superfolder, nomi/ordine
                        // custom), poi ricostruisci il carousel senza riavviare il launcher.
                        load_extensions_cfg(base_p + "extensions_cfg.txt");
                        load_superfolders();
                        load_systems_desc();
                        load_systems_order();
                        // ROMs may have been added/removed since startup: drop every cached
                        // game count (after stopping the preload worker, so it cannot write a
                        // stale value back) so the carousel recounts from disk.
                        preload_stop_join();
                        invalidate_all_game_counts();
                        if (screensaver_pool_wanted()) build_screensaver_pool_async();
                        carousel_stack.clear(); current_sf_node = nullptr;
                        items = build_main_carousel(); selected = 0; last_bg = "";
                        rebuild_system_list();
                        update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                        slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                        clear_surface_cache();
                        preload_start(items, selected, roms_base, theme_p());
                    }
                    input_delay = tick + 300;
                    continue;
                }
                if (btn == 0) { // X: apri ricerca (sistemi in carousel, giochi in gamelist)
                    play_sound(s_click);
                    stop_video_preview();
                    SDL_Texture* search_bg = in_games ? list_bg_tex : bg_cur;
                    std::string search_label = in_games ? "SEARCH GAMES" : "SEARCH SYSTEMS";
                    // Per favorites/lastplayed/collection current_gamelist è vuota:
                    // costruiamo una proxy map nome→GameInfo dalla cache dei sistemi
                    std::map<std::string, GameInfo> search_proxy;
                    const std::map<std::string, GameInfo>* gl_ptr = nullptr;
                    if (in_games) {
                        if (in_favorites) {
                            for (const auto& fav : favorites_list) {
                                std::string key = fav.display_name;
                                std::transform(key.begin(), key.end(), key.begin(), ::tolower);
                                const GameInfo* gi = find_game_info_for_system(fav.system, fav.display_name);
                                if (gi && !gi->name.empty()) search_proxy[key] = *gi;
                            }
                            gl_ptr = &search_proxy;
                        } else if (in_lastplayed) {
                            for (const auto& lp : lastplayed_list) {
                                std::string key = lp.display_name;
                                std::transform(key.begin(), key.end(), key.begin(), ::tolower);
                                const GameInfo* gi = find_game_info_for_system(lp.system, lp.display_name);
                                if (gi && !gi->name.empty()) search_proxy[key] = *gi;
                            }
                            gl_ptr = &search_proxy;
                        } else if (in_collection && collection_games.count(current_collection_name)) {
                            for (const auto& gid : collection_games.at(current_collection_name)) {
                                std::string col_sys, col_fn; split_game_id(gid, col_sys, col_fn);
                                std::string stem = col_fn; { size_t d = stem.rfind('.'); if (d != std::string::npos) stem = stem.substr(0, d); }
                                std::string key = stem; std::transform(key.begin(), key.end(), key.begin(), ::tolower);
                                const GameInfo* gi = find_game_info_for_system(col_sys, stem);
                                if (gi && !gi->name.empty()) search_proxy[key] = *gi;
                            }
                            gl_ptr = &search_proxy;
                        } else {
                            gl_ptr = &current_gamelist;
                        }
                    }
                    int del_idx = -1;
                    int res = show_search_menu(renderer, font_path, search_bg, items, gl_ptr, search_label,
                                              in_games && !in_favorites && !in_lastplayed && !in_collection, &del_idx);
                    // Same reasoning as show_theme_selector above: reset the
                    // dt baseline and idle timer so the screensaver can't
                    // fire immediately on exiting a menu left open a while.
                    last_tick = SDL_GetTicks();
                    screensaver_idle_timer = 0.0f;
                    if (del_idx >= 0 && del_idx < (int)items.size()) {
                        // Elimina il file ROM dal disco
                        std::string del_name = items[del_idx].name;
                        std::string full_path = roms_base + current_rel + "/" + del_name;
                        std::remove(full_path.c_str());
                        // Rimuovi da gamelist.xml
                        remove_from_gamelist_xml(roms_base + "/" + current_sys, del_name);
                        // Rimuovi dalla mappa gamelist in memoria
                        std::string gl_key = del_name;
                        size_t gl_dot = gl_key.rfind('.'); if (gl_dot != std::string::npos) gl_key = gl_key.substr(0, gl_dot);
                        std::transform(gl_key.begin(), gl_key.end(), gl_key.begin(), ::tolower);
                        current_gamelist.erase(gl_key);
                        if (gamelist_cache.count(current_sys)) gamelist_cache[current_sys].erase(gl_key);
                        // Rimuovi dai preferiti (game_id = current_sys + rel_path + "/" + del_name)
                        std::string rel_path = current_rel.substr(("/" + current_sys).length());
                        std::string del_game_id = current_sys + rel_path + "/" + del_name;
                        favorites_list.erase(std::remove_if(favorites_list.begin(), favorites_list.end(),
                            [&](const FavoriteGame& fg) { return fg.game_id == del_game_id; }),
                            favorites_list.end());
                        save_favs();
                        // Rimuovi dagli items e aggiusta selected
                        items.erase(items.begin() + del_idx);
                        if (selected > del_idx) selected--;  // fix off-by-one quando selected era dopo il gioco cancellato
                        if (selected >= (int)items.size()) selected = std::max(0, (int)items.size() - 1);
                        g_count = std::max(0, g_count - 1);
                        // Aggiorna la cache game_count_cache così il carousel mostra il conteggio corretto
                        { std::lock_guard<std::mutex> lk(g_count_mutex); game_count_cache[current_sys] = g_count; }
                        // Pulisci cache 3dbox e forza reload immediato (senza attesa 200ms)
                        { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                        if (box_art) { SDL_DestroyTexture(box_art); box_art = nullptr; }
                        if (screenshot_tex) { SDL_DestroyTexture(screenshot_tex); screenshot_tex = nullptr; }
                        if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
                        needs_art_update = true;
                        selection_timer = (tick > 250u) ? tick - 250u : 0u;  // delayed block scatta al prossimo frame
                        boxart_loaded_at_timer = 0xFFFFFFFFu;               // immediate block scatta al prossimo frame
                        play_sound(s_back);
                    } else if (res >= 0) {
                        selected = res;
                        if (!in_games) {
                            update_carousel_textures(renderer, items, selected,
                                                     &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                            slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                            last_bg = "";
                            if (search_direct_enter && !items[selected].is_superfolder) {
                                // Entra direttamente nel sistema (simula A: avvia bounce)
                                play_sound(s_enter);
                                last_main_sel = selected;
                                bounce_timer = 0.0f;
                                bounce_scale = 1.0f;
                                bounce_enter_pending = true;
                                input_delay = tick + 600;
                                continue;
                            }
                        } else {
                            needs_art_update = true;
                            selection_timer = tick;
                            if (search_direct_launch && !items[selected].is_dir) {
                                // Lancia il gioco direttamente (simula A: inietta evento joystick)
                                SDL_Event fake; SDL_memset(&fake, 0, sizeof(fake));
                                fake.type = SDL_JOYBUTTONDOWN;
                                fake.jbutton.button = 1; // A
                                SDL_PushEvent(&fake);
                                input_delay = 0; // annulla il delay così l'evento viene processato subito
                                continue;
                            }
                        }
                        play_sound(s_click);
                    }
                    input_delay = tick + 300;
                    continue;
                }
                if (!in_games) {
                    // --- B: torna al carousel genitore se siamo in un nested carousel ---
                    if (btn == 3 && !carousel_stack.empty()) {
                        play_sound(s_back);
                        CarouselState prev = carousel_stack.back();
                        carousel_stack.pop_back();
                        items = prev.items;
                        selected = prev.selected;
                        current_sf_node = prev.sf_node;
                        rebuild_system_list();
                        update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                        last_bg = "";
                        if (!items.empty()) {
                            if (items[selected].name == "FAVORITES") g_count = (int)favorites_list.size();
                            else if (items[selected].name == "LAST PLAYED") g_count = (int)lastplayed_list.size();
                            else if (items[selected].is_superfolder)  g_count = 0;
                            else if (items[selected].is_collection) g_count = (int)collection_games.at(items[selected].name).size();
                            else g_count = count_games_recursive(roms_base + "/" + items[selected].name, items[selected].name);
                        }
                        slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                        slide_dir = -1;
                        left_held = right_held = up_held = down_held = false;
                        fast_scroll_next = UINT32_MAX;
                        input_delay = tick + 300;
                        continue;
                    }
                    // Music track prev/next (keypad 1 = btn 20, keypad 3 = btn 22)
                    if (!music_tracks.empty() && music_enabled) {
                        if (btn == 20) { // prev track
                            music_track_index = (music_track_index - 1 + (int)music_tracks.size()) % (int)music_tracks.size();
                            start_music(music_tracks[music_track_index]);
                            // Extract filename without path and extension for overlay
                            std::string p = music_tracks[music_track_index];
                            size_t sl = p.rfind('/'); std::string n = (sl != std::string::npos) ? p.substr(sl+1) : p;
                            size_t dot = n.rfind('.'); if (dot != std::string::npos) n = n.substr(0, dot);
                            music_track_name_overlay = n;
                            music_track_name_until = tick + 3000;
                            save_music_track_for_theme(current_theme, (sl != std::string::npos) ? p.substr(sl+1) : p);
                        } else if (btn == 22) { // next track
                            music_track_index = (music_track_index + 1) % (int)music_tracks.size();
                            start_music(music_tracks[music_track_index]);
                            std::string p = music_tracks[music_track_index];
                            size_t sl = p.rfind('/'); std::string n = (sl != std::string::npos) ? p.substr(sl+1) : p;
                            size_t dot = n.rfind('.'); if (dot != std::string::npos) n = n.substr(0, dot);
                            music_track_name_overlay = n;
                            music_track_name_until = tick + 3000;
                            save_music_track_for_theme(current_theme, (sl != std::string::npos) ? p.substr(sl+1) : p);
                        }
                    }
                    // --- REVERSED SLIDE DIRECTIONS HERE ---
                    if (theme_cfg.carousel_vertical) {
                        if (btn == 32) { selected++; slide_dir = 1; play_sound(s_click); }        // D-PAD down
                        else if (btn == 29) { selected--; slide_dir = -1; play_sound(s_click); }  // D-PAD up
                    } else {
                        if (btn == 31) { selected++; slide_dir = 1; play_sound(s_click); }        // Right btn
                        else if (btn == 30) { selected--; slide_dir = -1; play_sound(s_click); }  // Left btn
                    }
                    if (btn == 5) { selected += 5; slide_dir = 1; play_sound(s_click); input_delay = tick + 150; } 
                    else if (btn == 2) { selected -= 5; slide_dir = -1; play_sound(s_click); input_delay = tick + 150; }
                    if (btn == 1 && !items.empty()) {
                        if (items[selected].is_superfolder) {
                            // Entra nel nested carousel del SuperFolder
                            play_sound(s_enter);
                            carousel_stack.push_back({items, selected, current_sf_node});
                            const SuperFolderNode* child = (current_sf_node == nullptr)
                                ? find_sfroot(items[selected].name)
                                : find_sfchild(*current_sf_node, items[selected].name);
                            current_sf_node = child;
                            items = child ? items_from_sfnode(*child) : std::vector<MenuItem>{};
                            selected = 0; scroll = 0;
                            rebuild_system_list();
                            update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                            last_bg = ""; g_count = 0;
                            slide_pos = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                            slide_dir = 1;
                            left_held = right_held = up_held = down_held = false;
                            fast_scroll_next = UINT32_MAX;
                            input_delay = tick + 300;
                        } else {
                            // Avvia bounce: l'ingresso reale è posticipato al termine dell'animazione
                            play_sound(s_enter);
                            last_main_sel = selected;
                            bounce_timer = 0.0f;
                            bounce_scale = 1.0f;
                            bounce_enter_pending = true;
                            input_delay = tick + 600; // blocca input durante il bounce
                        }
                    }
                } else {
                    if (btn == 6) { // CREDIT: personal rating cycle (0->1->...->5->0)
                        if (!in_favorites && !in_lastplayed && !items.empty() && !items[selected].is_dir) {
                            std::string gid = build_selected_game_id(items, selected, in_favorites, in_lastplayed, current_sys, current_rel);
                            if (!gid.empty()) {
                                int cur = get_user_rating(gid);
                                int next = (cur >= 5) ? 0 : (cur + 1);
                                set_user_rating(gid, next);
                                play_sound(s_click);
                                input_delay = tick + 150;
                            }
                        }
                    }
                    if (btn == 13 && (!current_gamelist.empty() || in_favorites || in_lastplayed || in_collection)) { // SETTINGS: sort/filter
                        stop_video_preview();
                        const auto& active_gl = current_gamelist.empty() ? sf_aux_gl : current_gamelist;
                        SDL_Texture* sf_bg = list_bg_tex ? list_bg_tex : bg_cur; // usa il bg della gamelist, come fa la search
                        bool sf_changed = show_sort_filter_menu(renderer, font_path, sf_bg, active_gl, in_favorites, names_key_now());
                        // Same reasoning as show_theme_selector above: reset the
                        // dt baseline and idle timer so the screensaver can't
                        // fire immediately on exiting a menu left open a while.
                        last_tick = SDL_GetTicks();
                        screensaver_idle_timer = 0.0f;
                        if (sf_changed) {
                            int old_sel = selected;
                            apply_sort_filter(items, active_gl, current_sys, current_rel);
                            selected = std::min(old_sel, std::max(0, (int)items.size() - 1));
                            scroll = std::max(0, selected - 5);
                            needs_art_update = true; selection_timer = tick;
                        }
                        input_delay = tick + 300;
                    }
                    if (btn == 4) { // Tasto Y: Aggiungi/Rimuovi Preferito
                        if (!items.empty() && !items[selected].is_dir) {
                            std::string game_id;
                            
                            if (in_favorites) {
                                // Siamo nella lista preferiti: rimuovi il favorito
                                if (!items[selected].game_id.empty()) {
                                    game_id = items[selected].game_id;
                                    // Rimuovi dalla lista (cerca per game_id, non per indice)
                                    auto it = std::find_if(favorites_list.begin(), favorites_list.end(),
                                        [&](const FavoriteGame& f){ return f.game_id == game_id; });
                                    if (it != favorites_list.end()) favorites_list.erase(it);
                                    items = load_favorites_as_items();
                                    gamelist_base_items = items; build_sf_aux_for_favs();
                                    apply_sort_filter(items, sf_aux_gl, "", ""); // keep the current sort / filters
                                    selected = std::min(selected, std::max(0, (int)items.size() - 1));
                                }
                            } else if (in_lastplayed) {
                                // Siamo in LAST PLAYED: aggiungi/rimuovi dai preferiti (NON toccare lastplayed_list)
                                if (!items[selected].game_id.empty()) {
                                    std::string lp_game_id = items[selected].game_id;
                                    std::string lp_display = items[selected].name;
                                    std::string lp_system, lp_fn_;
                                    split_game_id(lp_game_id, lp_system, lp_fn_);
                                    bool already_fav = false;
                                    for (int i = 0; i < (int)favorites_list.size(); i++) {
                                        if (favorites_list[i].game_id == lp_game_id) {
                                            favorites_list.erase(favorites_list.begin() + i);
                                            already_fav = true;
                                            break;
                                        }
                                    }
                                    if (!already_fav) {
                                        favorites_list.push_back({lp_game_id, lp_system, lp_display});
                                    }
                                }
                            } else if (in_collection && !items[selected].game_id.empty()) {
                                // Siamo in una collection: aggiungi/rimuovi dai preferiti
                                // (NON toccare collection_games — la rimozione dalla collection
                                //  avviene nel popup dedicato aperto con B/X dal sistema)
                                {
                                    std::string col_game_id = items[selected].game_id;
                                    std::string col_sys, col_fname;
                                    split_game_id(col_game_id, col_sys, col_fname);
                                    std::string col_display = col_fname;
                                    size_t dot = col_display.rfind('.');
                                    if (dot != std::string::npos) col_display = col_display.substr(0, dot);
                                    // Prova a prendere il display name dal gamelist (più leggibile)
                                    { std::string tmp = col_fname; size_t d = tmp.rfind('.'); if (d != std::string::npos) tmp = tmp.substr(0, d);
                                      auto* gi = find_game_info_for_system(col_sys, tmp);
                                      if (gi && !gi->name.empty()) col_display = gi->name; }
                                    bool already_fav = false;
                                    for (int i = 0; i < (int)favorites_list.size(); i++) {
                                        if (favorites_list[i].game_id == col_game_id) {
                                            favorites_list.erase(favorites_list.begin() + i);
                                            already_fav = true;
                                            break;
                                        }
                                    }
                                    if (!already_fav) {
                                        favorites_list.push_back({col_game_id, col_sys, col_display});
                                    }
                                }
                            } else if (!current_sys.empty()) {
                                // Siamo in un sistema normale: aggiungi/rimuovi favorito
                                std::string rel_path = current_rel.substr(("/" + current_sys).length());
                                game_id = current_sys + rel_path + "/" + items[selected].name;

                                // Controlla se è già nei favoriti
                                bool already_fav = false;
                                for (int i = 0; i < (int)favorites_list.size(); i++) {
                                    if (favorites_list[i].game_id == game_id) {
                                        favorites_list.erase(favorites_list.begin() + i);
                                        already_fav = true;
                                        break;
                                    }
                                }

                                // Se non era nei favoriti, aggiungilo
                                if (!already_fav) {
                                    std::string game_name = items[selected].name;
                                    std::string display = game_name;
                                    size_t dot = display.find_last_of(".");
                                    if (dot != std::string::npos) display = display.substr(0, dot);
                                    favorites_list.push_back({game_id, current_sys, display});
                                }
                            }

                            save_favs();
                            play_sound(s_fav);
                            if (theme_cfg.gamelist_3dbox_enabled) {
                                { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                                needs_art_update = true; selection_timer = tick;
                            }
                        }
                    }

                    if (btn == 32) {
                        if (theme_cfg.gamelist_3dbox_enabled && (!system_list.empty() || !sf_collection_list.empty())) {
                            // Giù in 3dbox = sistema/collection successivo
                            if (current_sf_node != nullptr) {
                                navigate_sf(+1);
                            } else {
                                int nsys3 = (int)system_list.size(), ncol3 = (int)collection_names.size();
                                int tot3 = nsys3 + 2 + ncol3;
                                // Nuovo ordine: FAV(0) → sistemi(1..N) → collections(N+1..N+C) → LAST PLAYED(N+C+1)
                                int cur_idx = in_favorites ? 0 : in_lastplayed ? nsys3 + 1 + ncol3 : 0;
                                if (in_collection) { cur_idx = nsys3 + 1; for (int ci = 0; ci < ncol3; ci++) if (collection_names[ci] == current_collection_name) { cur_idx = nsys3 + 1 + ci; break; } }
                                else if (!in_favorites && !in_lastplayed) for (int si = 0; si < nsys3; si++) if (system_list[si] == current_sys) { cur_idx = si + 1; break; }
                                cur_idx = (cur_idx + 1) % tot3;
                                if (cur_idx == 0) { in_favorites = true; in_lastplayed = false; in_collection = false; current_collection_name = ""; items = load_favorites_as_items(); current_rel = ""; current_sys = ""; current_gamelist.clear(); sf_reset_favorites(); gamelist_base_items = items; build_sf_aux_for_favs(); apply_sort_filter(items, sf_aux_gl, "", ""); last_main_sel = 0;
                                } else if (cur_idx == nsys3 + 1 + ncol3) { in_lastplayed = true; in_favorites = false; in_collection = false; current_collection_name = ""; items = load_lastplayed_as_items(); current_rel = ""; current_sys = ""; current_gamelist.clear(); sf_reset(); sf_sort_mode = SF_SORT_PLAYORDER; gamelist_base_items = items; build_sf_aux_for_lp(); apply_sort_filter(items, sf_aux_gl, "", ""); last_main_sel = nsys3 + 1 + ncol3;
                                } else if (cur_idx > nsys3 && cur_idx < nsys3 + 1 + ncol3) { int ci = cur_idx - nsys3 - 1; in_collection = true; in_favorites = false; in_lastplayed = false; current_collection_name = collection_names[ci]; items = build_collection_items(current_collection_name); current_rel = ""; current_sys = ""; current_gamelist.clear(); sf_reset(); gamelist_base_items = items; build_sf_aux_for_col(current_collection_name); apply_sort_filter(items, sf_aux_gl, "", ""); last_main_sel = cur_idx;
                                } else { in_favorites = false; in_lastplayed = false; in_collection = false; current_collection_name = ""; current_sys = system_list[cur_idx - 1]; current_rel = "/" + current_sys; items = scan_directory(roms_base + current_rel, false, current_sys); load_gamelist(roms_base + "/" + current_sys); sf_reset_system(current_sys); gamelist_base_items = items; apply_sort_filter(items, current_gamelist, current_sys, current_rel); last_main_sel = cur_idx; }
                            }
                            // Il cambio sistema/collection in 3dbox non svuotava la cache
                            // delle texture (box3d_cache è indicizzata per posizione, non
                            // per sistema): con selected resettato a 0, gli indici della
                            // cache del sistema precedente ricadevano ancora nel range
                            // "visibile" e venivano riusati invece di essere ricaricati.
                            { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                            selected = 0; scroll = 0; needs_art_update = true; selection_timer = tick;
                            play_sound(s_click);
                        } else {
                            selected++; play_sound(s_click); needs_art_update = true; selection_timer = tick;
                        }
                    } else if (btn == 29) {
                        if (theme_cfg.gamelist_3dbox_enabled && (!system_list.empty() || !sf_collection_list.empty())) {
                            // Su in 3dbox = sistema/collection precedente
                            if (current_sf_node != nullptr) {
                                navigate_sf(-1);
                            } else {
                                int nsys3 = (int)system_list.size(), ncol3 = (int)collection_names.size();
                                int tot3 = nsys3 + 2 + ncol3;
                                // Nuovo ordine: FAV(0) → sistemi(1..N) → collections(N+1..N+C) → LAST PLAYED(N+C+1)
                                int cur_idx = in_favorites ? 0 : in_lastplayed ? nsys3 + 1 + ncol3 : 0;
                                if (in_collection) { cur_idx = nsys3 + 1; for (int ci = 0; ci < ncol3; ci++) if (collection_names[ci] == current_collection_name) { cur_idx = nsys3 + 1 + ci; break; } }
                                else if (!in_favorites && !in_lastplayed) for (int si = 0; si < nsys3; si++) if (system_list[si] == current_sys) { cur_idx = si + 1; break; }
                                cur_idx = (cur_idx - 1 + tot3) % tot3;
                                if (cur_idx == 0) { in_favorites = true; in_lastplayed = false; in_collection = false; current_collection_name = ""; items = load_favorites_as_items(); current_rel = ""; current_sys = ""; current_gamelist.clear(); sf_reset_favorites(); gamelist_base_items = items; build_sf_aux_for_favs(); apply_sort_filter(items, sf_aux_gl, "", ""); last_main_sel = 0;
                                } else if (cur_idx == nsys3 + 1 + ncol3) { in_lastplayed = true; in_favorites = false; in_collection = false; current_collection_name = ""; items = load_lastplayed_as_items(); current_rel = ""; current_sys = ""; current_gamelist.clear(); sf_reset(); sf_sort_mode = SF_SORT_PLAYORDER; gamelist_base_items = items; build_sf_aux_for_lp(); apply_sort_filter(items, sf_aux_gl, "", ""); last_main_sel = nsys3 + 1 + ncol3;
                                } else if (cur_idx > nsys3 && cur_idx < nsys3 + 1 + ncol3) { int ci = cur_idx - nsys3 - 1; in_collection = true; in_favorites = false; in_lastplayed = false; current_collection_name = collection_names[ci]; items = build_collection_items(current_collection_name); current_rel = ""; current_sys = ""; current_gamelist.clear(); sf_reset(); gamelist_base_items = items; build_sf_aux_for_col(current_collection_name); apply_sort_filter(items, sf_aux_gl, "", ""); last_main_sel = cur_idx;
                                } else { in_favorites = false; in_lastplayed = false; in_collection = false; current_collection_name = ""; current_sys = system_list[cur_idx - 1]; current_rel = "/" + current_sys; items = scan_directory(roms_base + current_rel, false, current_sys); load_gamelist(roms_base + "/" + current_sys); sf_reset_system(current_sys); gamelist_base_items = items; apply_sort_filter(items, current_gamelist, current_sys, current_rel); last_main_sel = cur_idx; }
                            }
                            { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                            selected = 0; scroll = 0; needs_art_update = true; selection_timer = tick;
                            play_sound(s_click);
                        } else {
                            selected--; play_sound(s_click); needs_art_update = true; selection_timer = tick;
                        }
                    }
                    else if (btn == 5) { selected += 10; play_sound(s_click); needs_art_update = true; selection_timer = tick; input_delay = tick + 150; }
                    else if (btn == 2) { selected -= 10; play_sound(s_click); needs_art_update = true; selection_timer = tick; input_delay = tick + 150; }

                    // Cambio sistema con destra/sinistra (include FAVORITES) o navigazione 3dbox
                    if ((btn == 31 || btn == 30) && (!system_list.empty() || in_collection)) {
                        if (theme_cfg.gamelist_3dbox_enabled) {
                            // In 3dbox mode: left/right navigate the game list horizontally
                            if (btn == 31) {
                                selected++; play_sound(s_click); needs_art_update = true; selection_timer = tick;
                                box3d_slide_dir = 1; box3d_slide_pos = 0.0f;
                            } else {
                                selected--; play_sound(s_click); needs_art_update = true; selection_timer = tick;
                                box3d_slide_dir = -1; box3d_slide_pos = 0.0f;
                            }
                        } else {
                        if (current_sf_node != nullptr) {
                            // Inside a SuperFolder: cycle tra sistemi E collection del SF
                            navigate_sf(btn == 31 ? +1 : -1);
                        } else {
                        // Indice corrente (stesso ordine del carousel e del 3dbox): FAVORITES=0, sistemi=1..N, collezioni=N+1..N+C, LAST PLAYED=N+C+1
                        int nsys = (int)system_list.size();
                        int ncol = (int)collection_names.size();
                        int total = nsys + 2 + ncol;
                        int cur_idx = 0;
                        if (in_favorites)   cur_idx = 0;
                        else if (in_lastplayed) cur_idx = nsys + 1 + ncol;
                        else if (in_collection) {
                            cur_idx = nsys + 1;
                            for (int ci = 0; ci < ncol; ci++)
                                if (collection_names[ci] == current_collection_name) { cur_idx = nsys + 1 + ci; break; }
                        } else {
                            for (int si = 0; si < nsys; si++)
                                if (system_list[si] == current_sys) { cur_idx = si + 1; break; }
                        }
                        if (btn == 31) cur_idx = (cur_idx + 1) % total;
                        else cur_idx = (cur_idx - 1 + total) % total;

                        stop_video_preview();
                        if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
                        if (box_art) { SDL_DestroyTexture(box_art); box_art = nullptr; }
                        if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }

                        if (cur_idx == 0) {
                            in_favorites = true; in_lastplayed = false; in_collection = false; current_collection_name = "";
                            items = load_favorites_as_items();
                            current_rel = ""; current_sys = ""; current_gamelist.clear();
                            sf_reset_favorites(); gamelist_base_items = items; build_sf_aux_for_favs(); apply_sort_filter(items, sf_aux_gl, "", "");
                            last_main_sel = 0;
                        } else if (cur_idx == nsys + 1 + ncol) {
                            in_lastplayed = true; in_favorites = false; in_collection = false; current_collection_name = "";
                            items = load_lastplayed_as_items();
                            current_rel = ""; current_sys = ""; current_gamelist.clear();
                            sf_reset(); sf_sort_mode = SF_SORT_PLAYORDER; gamelist_base_items = items; build_sf_aux_for_lp(); apply_sort_filter(items, sf_aux_gl, "", "");
                            last_main_sel = nsys + 1 + ncol;
                        } else if (cur_idx > nsys) {
                            // Vai a una collezione
                            int ci = cur_idx - nsys - 1;
                            in_collection = true; in_favorites = false; in_lastplayed = false;
                            current_collection_name = collection_names[ci];
                            items = build_collection_items(current_collection_name);
                            current_rel = ""; current_sys = ""; current_gamelist.clear();
                            sf_reset(); gamelist_base_items = items; build_sf_aux_for_col(current_collection_name); apply_sort_filter(items, sf_aux_gl, "", "");
                            last_main_sel = cur_idx;
                        } else {
                            // Vai a sistema normale
                            in_favorites = false; in_lastplayed = false; in_collection = false; current_collection_name = "";
                            current_sys = system_list[cur_idx - 1];
                            current_rel = "/" + current_sys;
                            items = scan_directory(roms_base + current_rel, false, current_sys);
                            load_gamelist(roms_base + "/" + current_sys);
                            sf_reset_system(current_sys); gamelist_base_items = items;
                            apply_sort_filter(items, current_gamelist, current_sys, current_rel);
                            last_main_sel = cur_idx;
                        }
                        selected = 0; scroll = 0;
                        needs_art_update = true; selection_timer = tick;
                        play_sound(s_click);
                        } // end else (main carousel)
                        } // end else (!3dbox)
                    }
                    if (btn == 1 && !items.empty()) {
                        if (items[selected].is_dir) {
                            play_sound(s_enter);
                            stop_video_preview();
                            pending_video_path = "";
                            video_fading = false; video_fade_alpha = 1.0f;
                            if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
                            if (box_art) { SDL_DestroyTexture(box_art); box_art = nullptr; }
                            if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
                            { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                            subfolder_nav_stack.push_back(selected); // ricorda la posizione del folder appena aperto
                            current_rel += "/" + items[selected].name;
                            items = scan_directory(roms_base + current_rel, false, current_sys);
                            // Carica il gamelist della subfolder (merge sopra la root)
                            load_gamelist(roms_base + "/" + current_sys, roms_base + current_rel);
                            gamelist_base_items = items;
                            apply_sort_filter(items, current_gamelist, current_sys, current_rel);
                            selected = 0; scroll = 0;
                            needs_art_update = true; selection_timer = tick;
                        } else {
                            stop_video_preview();
                            stop_music();
                            // Release the ALSA device completely so the emulator can open it.
                            // SDL_CloseAudioDevice() alone is not enough — the SDL audio
                            // subsystem keeps /dev/snd/* open until SDL_QuitSubSystem().
                            SDL_QuitSubSystem(SDL_INIT_AUDIO);
                            // Libera tutte le texture e la surface cache prima del lancio
                            // per ridurre il footprint di RAM del launcher ed evitare che
                            // l'OOM killer lo uccida mentre il core alloca la propria memoria.
                            if (box_art)        { SDL_DestroyTexture(box_art);        box_art        = nullptr; }
                            if (screenshot_tex) { SDL_DestroyTexture(screenshot_tex); screenshot_tex = nullptr; }
                            if (marquee_tex)    { SDL_DestroyTexture(marquee_tex);    marquee_tex    = nullptr; }
                            if (bg_cur)         { SDL_DestroyTexture(bg_cur);         bg_cur         = nullptr; }
                            if (dev_cur)        { SDL_DestroyTexture(dev_cur);        dev_cur        = nullptr; }
                            if (dev_prev)       { SDL_DestroyTexture(dev_prev);       dev_prev       = nullptr; }
                            if (dev_next)       { SDL_DestroyTexture(dev_next);       dev_next       = nullptr; }
                            if (ctrl_cur)       { SDL_DestroyTexture(ctrl_cur);       ctrl_cur       = nullptr; }
                            if (list_bg_tex)    { SDL_DestroyTexture(list_bg_tex);    list_bg_tex    = nullptr; }
                            clear_surface_cache(); // libera le superfici preloaded (la quota RAM più grande)
                            // NON chiudiamo SDL_INIT_JOYSTICK prima del lancio:
                            // RetroArch legge /dev/input direttamente (non tramite SDL del launcher),
                            // e i remapping di start_local_sd.sh sono a livello kernel → arrivano
                            // automaticamente nel nostro event stream senza riaprire il device.
                            // SDL_QuitSubSystem(JOYSTICK) + SDL_InitSubSystem(JOYSTICK) al ritorno
                            // impiegava 8-10s su GSG (enumerazione di molti device virtuali agpio-keys)
                            // bloccando completamente il thread UI.
                            {
                                const bool hdmi_script_exists = (access("/sdcard/start_local_sd_HDMI.sh", F_OK) == 0);
                                const std::string launch_script = (hdmi_connected && hdmi_script_exists)
                                    ? "sh /sdcard/start_local_sd_HDMI.sh"
                                    : "sh /sdcard/start_local_sd.sh";
                            if ((in_favorites || in_lastplayed || in_collection) && !items[selected].game_id.empty()) {
                                // Lancio da FAVORITES / LAST PLAYED / COLLECTION
                                // items[selected].game_id è sempre corretto anche dopo sort/filter.
                                const std::string& gid = items[selected].game_id;
                                std::string lp_sys, lp_fn;
                                split_game_id(gid, lp_sys, lp_fn);
                                std::string full_path = roms_base + "/" + gid;
                                std::string lp_disp = items[selected].name; // display_name per fav/lp; filename per col
                                if (in_collection) {
                                    // Per collection prova a prendere il nome dal gamelist
                                    std::string fn_stem = lp_fn;
                                    size_t d = fn_stem.rfind('.'); if (d != std::string::npos) fn_stem = fn_stem.substr(0, d);
                                    const GameInfo* gi = find_game_info_for_system(lp_sys, fn_stem);
                                    if (gi && !gi->name.empty()) lp_disp = gi->name;
                                    else { size_t d2 = lp_disp.rfind('.'); if (d2 != std::string::npos) lp_disp = lp_disp.substr(0, d2); }
                                }
                                std::cerr << "[DEBUG] Lancio " << (in_favorites ? "FAVORITES" : in_lastplayed ? "LAST PLAYED" : "COLLECTION") << ": " << full_path << std::endl;
                                add_to_lastplayed(gid, lp_sys, lp_disp);
                                show_loading_image(renderer, roms_base + "/" + lp_sys);
                                run_game_cmd(renderer, launch_script + " \"\" \"\" \"\" \"" + full_path + "\"");
                                blank_if_loading(renderer);
                            } else {
                                // Lancio dal sistema normale
                                std::string full_path = roms_base + current_rel + "/" + items[selected].name;
                                std::cerr << "[DEBUG] Lancio SISTEMA: " << full_path << std::endl;
                                std::string rel_path = current_rel.substr(("/" + current_sys).length());
                                std::string lp_game_id = current_sys + rel_path + "/" + items[selected].name;
                                std::string lp_disp = items[selected].name;
                                { size_t d = lp_disp.find_last_of('.'); if (d != std::string::npos) lp_disp = lp_disp.substr(0, d); }
                                const GameInfo* lp_gi = find_game_info(lp_disp);
                                if (lp_gi && !lp_gi->name.empty()) lp_disp = lp_gi->name;
                                add_to_lastplayed(lp_game_id, current_sys, lp_disp);
                                show_loading_image(renderer, roms_base + "/" + current_sys);
                                run_game_cmd(renderer, launch_script + " \"\" \"\" \"\" \"" + full_path + "\"");
                                blank_if_loading(renderer);
                            }
                            }

                            // Re-initialize audio subsystem after the emulator exits.
                            SDL_InitSubSystem(SDL_INIT_AUDIO);
                            // Re-open the UI sound effects device (closed by SDL_QuitSubSystem).
                            if (audio_device) { SDL_CloseAudioDevice(audio_device); audio_device = 0; }
                            audio_device = SDL_OpenAudioDevice(NULL, 0, &target_spec, NULL, 0);
                            if (music_enabled && !music_tracks.empty())
                                start_music(music_tracks[music_track_index]);
                            // Joystick subsystem è rimasto attivo durante il gioco:
                            // non serve reinizializzarlo. SDL_FlushEvents (sotto) pulisce
                            // gli eventi joystick accumulati durante la partita.
                            // Se nuovi device sono stati aggiunti, SDL_JOYDEVICEADDED li
                            // gestisce automaticamente nel loop eventi principale.


                            // --- RIPRISTINO DISPLAY POST-GIOCO ---
                            // Retroarch releases HDMI on exit; force SDL to re-acquire it
                            SDL_Delay(800);
                            SDL_SetWindowFullscreen(window, 0);
                            blank_if_loading(renderer);
                            SDL_Delay(300);
                            SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
                            blank_if_loading(renderer);
                            SDL_RenderSetLogicalSize(renderer, 1024, 600);
                            SDL_RaiseWindow(window);
                            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
                            // two black frames: the loading image was drawn on both back buffers, one clear would leave it on the other
                            for (int bf = 0; bf < 2; bf++) { SDL_RenderClear(renderer); SDL_RenderPresent(renderer); } g_loading_shown = false;
                    portrait_resume(renderer); // vertical mode: the launcher comes back in the orientation it had before the game
                    launcher_leds_profile();
                            SDL_PumpEvents();
                            SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
                            last_tick = SDL_GetTicks();
                            input_delay = last_tick + 300;
                            // Reset held flags: SDL_FlushEvents discards pending JOYBUTTONUP events,
                            // so flags would stay true causing phantom fast-scroll after game exit
                            left_held = right_held = up_held = down_held = false;
                            fast_scroll_next = UINT32_MAX;
                            // Ricarica le texture del carousel e lo sfondo lista (erano state liberate prima del lancio)
                            list_bg_tex = load_texture_png_jpg(renderer, theme_p() + "bg/list_bg");
                            if (!items.empty())
                                update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                            needs_art_update = true;
                            // Refresh items se siamo in last played: l'ordine è cambiato
                            if (in_lastplayed) {
                                items = load_lastplayed_as_items();
                                // box3d_cache is keyed by list position: the list was reordered, so the cached boxes belong to other games
                                { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                                selected = 0; scroll = 0;
                                selection_timer = last_tick;
                            }
                            // ----------------------------------------
                        }
                    }

                    if (btn == 3) { 
                        play_sound(s_back); 
                        
                        if (in_favorites || in_lastplayed || in_collection) {
                            // Tornare dal carousel corrente (main o nested superfolder)
                            { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                            in_games = false;
                            in_favorites = false;
                            in_lastplayed = false;
                            in_collection = false;
                            current_collection_name = "";
                            current_rel = "";
                            current_sys = "";
                            items = current_sf_node ? items_from_sfnode(*current_sf_node) : build_main_carousel();
                            rebuild_system_list();
                            selected = last_main_sel;
                            if (!items.empty()) selected = std::max(0, std::min(selected, (int)items.size() - 1));
                            last_bg = "";
                            stop_video_preview();
                            pending_video_path = "";
                            video_fading = false;
                            video_fade_alpha = 1.0f;
                            if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
                            if (box_art) SDL_DestroyTexture(box_art);
                            box_art = nullptr;
                            if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
                            update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                            if (!items.empty() && selected < (int)items.size()) {
                                if (items[selected].name == "FAVORITES") g_count = (int)favorites_list.size();
                                else if (items[selected].name == "LAST PLAYED") g_count = (int)lastplayed_list.size();
                                else if (items[selected].is_superfolder) g_count = 0;
                                else if (items[selected].is_collection) g_count = (int)collection_games.at(items[selected].name).size();
                                else g_count = count_games_fresh(roms_base + "/" + items[selected].name, items[selected].name);
                            }
                            if (music_enabled && !music_tracks.empty()) start_music(music_tracks[music_track_index]);
                        } else {
                            // Tornare normale (dalle cartelle o dalla lista giochi)
                            size_t ls = current_rel.find_last_of("/");
                            std::string parent = (ls == 0 || ls == std::string::npos) ? "" : current_rel.substr(0, ls);
                            if (parent.empty()) { 
                                { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                                subfolder_nav_stack.clear(); // torno al carousel: azzera la storia
                                in_games = false; 
                                current_rel = ""; 
                                items = current_sf_node ? items_from_sfnode(*current_sf_node) : build_main_carousel();
                                rebuild_system_list();
                                selected = last_main_sel; 
                                if (!items.empty()) selected = std::max(0, std::min(selected, (int)items.size() - 1));
                                last_bg = ""; 
                                stop_video_preview();
                                pending_video_path = "";
                                video_fading = false;
                                video_fade_alpha = 1.0f;
                                if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
                                if (box_art) SDL_DestroyTexture(box_art); 
                                box_art = nullptr; 
                                if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
                                update_carousel_textures(renderer, items, selected, &bg_cur, &dev_cur, &dev_prev, &dev_next, &ctrl_cur);
                                if (!items.empty() && selected < (int)items.size()) {
                                    if (items[selected].name == "FAVORITES") g_count = (int)favorites_list.size();
                                    else if (items[selected].name == "LAST PLAYED") g_count = (int)lastplayed_list.size();
                                    else if (items[selected].is_superfolder) g_count = 0;
                                    else g_count = count_games_fresh(roms_base + "/" + items[selected].name, items[selected].name);
                                }
                                if (music_enabled && !music_tracks.empty()) start_music(music_tracks[music_track_index]);
                            } else {
                                { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
                                current_rel = parent;
                                items = scan_directory(roms_base + current_rel, false, current_sys);
                                // Ricarica il gamelist per il livello a cui torniamo:
                                // se siamo di nuovo alla root del sistema passa solo system_path,
                                // altrimenti fa merge con il gamelist della subfolder parent.
                                if (current_rel == "/" + current_sys)
                                    load_gamelist(roms_base + "/" + current_sys);
                                else
                                    load_gamelist(roms_base + "/" + current_sys, roms_base + current_rel);
                                gamelist_base_items = items;
                                apply_sort_filter(items, current_gamelist, current_sys, current_rel);
                                stop_video_preview();
                                pending_video_path = "";
                                video_fading = false;
                                video_fade_alpha = 1.0f;
                                if (video_texture) { SDL_DestroyTexture(video_texture); video_texture = nullptr; }
                                if (box_art) { SDL_DestroyTexture(box_art); box_art = nullptr; }
                                if (marquee_tex) { SDL_DestroyTexture(marquee_tex); marquee_tex = nullptr; }
                                // Ripristina il focus sull'ultimo folder aperto
                                if (!subfolder_nav_stack.empty()) {
                                    selected = subfolder_nav_stack.back();
                                    subfolder_nav_stack.pop_back();
                                } else {
                                    selected = 0;
                                }
                                selected = std::max(0, std::min(selected, (int)items.size() - 1));
                                selection_timer = tick;
                            }
                        }
                        
                        scroll = 0;
                        needs_art_update = true;
                    }

                    if (btn == 7 && !items.empty() && !items[selected].is_dir) {
                        if (!collection_names.empty()) {
                            stop_video_preview();
                            std::string game_id, game_name;
                            if ((in_favorites || in_lastplayed || in_collection) && !items[selected].game_id.empty()) {
                                game_id   = items[selected].game_id;
                                game_name = items[selected].name; // display_name per fav/lp, filename per col
                                if (in_collection) {
                                    // Per collection prova a ottenere nome gamelist
                                    std::string col_sys, col_fn; split_game_id(game_id, col_sys, col_fn); size_t d2 = col_fn.rfind('.'); if (d2 != std::string::npos) col_fn = col_fn.substr(0, d2);
                                    const GameInfo* gi = find_game_info_for_system(col_sys, col_fn); if (!gi) gi = find_game_info(col_fn);
                                    if (gi && !gi->name.empty()) game_name = gi->name;
                                }
                            } else if (!current_sys.empty()) {
                                std::string rel_path = current_rel.substr(("/" + current_sys).length());
                                game_id   = current_sys + rel_path + "/" + items[selected].name;
                                game_name = items[selected].name;
                                { size_t d = game_name.rfind('.'); if (d != std::string::npos) game_name = game_name.substr(0, d); }
                                const GameInfo* gi = find_game_info(game_name);
                                if (gi && !gi->name.empty()) game_name = gi->name;
                            }
                            if (!game_id.empty())
                                show_collection_picker(renderer, font_path, list_bg_tex, game_id, game_name);
                            input_delay = tick + 300;
                        }
                    }
                }
            }
        }

        // Fast scroll: directional button held for more than 2 seconds
        if (!items.empty() && tick >= fast_scroll_next) {
            if (!in_games) {
                // Carousel fast scroll (direction depends on vertical mode)
                bool prev_held  = theme_cfg.carousel_vertical ? up_held        : left_held;
                bool next_held  = theme_cfg.carousel_vertical ? down_held      : right_held;
                Uint32 prev_start = theme_cfg.carousel_vertical ? up_hold_start : left_hold_start;
                Uint32 next_start = theme_cfg.carousel_vertical ? down_hold_start : right_hold_start;
                if (prev_held && (tick - prev_start > 2000)) {
                    selected--; slide_dir = -1;
                    play_sound(s_click);
                    fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
                } else if (next_held && (tick - next_start > 2000)) {
                    selected++; slide_dir = 1;
                    play_sound(s_click);
                    fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
                }
            } else {
                // Game list: up/down fast scroll (and left/right in 3dbox mode)
                if (up_held && (tick - up_hold_start > 2000)) {
                    selected--;
                    needs_art_update = true; selection_timer = tick;
                    if (theme_cfg.gamelist_3dbox_enabled) { box3d_slide_dir = -1; box3d_slide_pos = 0.0f; }
                    play_sound(s_click);
                    fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
                } else if (down_held && (tick - down_hold_start > 2000)) {
                    selected++;
                    needs_art_update = true; selection_timer = tick;
                    if (theme_cfg.gamelist_3dbox_enabled) { box3d_slide_dir = 1; box3d_slide_pos = 0.0f; }
                    play_sound(s_click);
                    fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
                } else if (theme_cfg.gamelist_3dbox_enabled && left_held && (tick - left_hold_start > 2000)) {
                    selected--;
                    needs_art_update = true; selection_timer = tick;
                    box3d_slide_dir = -1; box3d_slide_pos = 0.0f;
                    play_sound(s_click);
                    fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
                } else if (theme_cfg.gamelist_3dbox_enabled && right_held && (tick - right_hold_start > 2000)) {
                    selected++;
                    needs_art_update = true; selection_timer = tick;
                    box3d_slide_dir = 1; box3d_slide_pos = 0.0f;
                    play_sound(s_click);
                    fast_scroll_next = tick + (Uint32)theme_cfg.fast_scroll_interval;
                }
            }
        }

        if (!items.empty()) {
            if (selected < 0) {
                selected = (int)items.size() - 1;
            }
            if (selected >= (int)items.size()) {
                selected = 0;
            }
            if (!in_games || !theme_cfg.gamelist_3dbox_enabled) {
                if (selected < scroll) {
                    scroll = selected;
                }
                if (selected >= scroll + theme_cfg.list_rows) {
                    scroll = selected - (theme_cfg.list_rows - 1);
                }
            }
        }

        screen_w = g_portrait ? g_sw : screen_w0; screen_h = g_portrait ? g_sh : screen_h0;
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255); SDL_RenderClear(renderer);
     // fine 3° parte   
        if (!in_games) {
            if (bg_cur) {
                // Parallax: bg si sposta leggermente nella stessa direzione della slide ma più lentamente
                float slide_max_par = theme_cfg.carousel_vertical ? (float)g_sh : (float)g_sw;
                float par_raw = (slide_pos < slide_max_par) ? (slide_max_par - slide_pos) * (float)slide_dir : 0.0f;
                int par_px = !theme_cfg.carousel_vertical ? (int)(par_raw * 0.06f) : 0;
                int par_py = theme_cfg.carousel_vertical  ? (int)(par_raw * 0.06f) : 0;
                int ovr_x = std::abs(par_px) + 4;
                int ovr_y = std::abs(par_py) + 4;
                SDL_Rect r = { par_px - ovr_x, par_py - ovr_y, g_sw + ovr_x * 2, g_sh + ovr_y * 2 };
                SDL_RenderCopy(renderer, bg_cur, NULL, &r);
            }
            // --- VIGNETTE ai bordi ---
            if (theme_cfg.carousel_vignette) {
                SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                int vw = theme_cfg.carousel_vignette_w;
                int steps = 6;
                int sw = std::max(1, vw / steps);
                for (int s = 0; s < steps; s++) {
                    Uint8 a = (Uint8)(theme_cfg.carousel_vignette_alpha * (steps - s) / steps);
                    SDL_SetRenderDrawColor(renderer, 0, 0, 0, a);
                    SDL_Rect rl = { s * sw, 0, sw, g_sh };
                    SDL_Rect rr = { g_sw - (s + 1) * sw, 0, sw, g_sh };
                    SDL_RenderFillRect(renderer, &rl);
                    SDL_RenderFillRect(renderer, &rr);
                }
            }
            auto draw_device = [&](SDL_Texture* d, float x_center, float y_center, float scale, float alpha) {
                if (!d) return;
                int dw, dh; SDL_QueryTexture(d, NULL, NULL, &dw, &dh);
                float scale_w = (float)theme_cfg.carousel_device_base_w / dw;
                float scale_h = (theme_cfg.carousel_device_base_h > 0) ? ((float)theme_cfg.carousel_device_base_h / dh) : scale_w;
                float final_scale = std::min(scale_w, scale_h) * scale;
                float tw = dw * final_scale, th = dh * final_scale;
                float dx = x_center - tw * 0.5f, dy = y_center - th * 0.5f;
                // Device shadow
                if (theme_cfg.carousel_device_shadow_alpha > 0) {
                    SDL_SetTextureColorMod(d, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
                    SDL_SetTextureAlphaMod(d, (Uint8)(255 * alpha * theme_cfg.carousel_device_shadow_alpha / 255.0f));
                    SDL_FRect sr = { dx + theme_cfg.shadow_offset_x, dy + theme_cfg.shadow_offset_y, tw, th };
                    SDL_RenderCopyF(renderer, d, NULL, &sr);
                    SDL_SetTextureColorMod(d, 255, 255, 255);
                }
                SDL_SetTextureAlphaMod(d, (Uint8)(255 * alpha));
                SDL_FRect dr = { dx, dy, tw, th };
                SDL_RenderCopyF(renderer, d, NULL, &dr);
            };
            // --- FLOATING IDLE offset + ZOOM PULSE ---
            float float_off = 0.0f;
            if (theme_cfg.carousel_idle_float) {
                float_off = sinf(carousel_idle_time * theme_cfg.carousel_idle_float_speed * 2.0f * 3.14159265f) * theme_cfg.carousel_idle_float_amp;
            }
            float idle_scale = 1.0f;
            if (theme_cfg.carousel_idle_zoom) {
                idle_scale = 1.0f + sinf(carousel_idle_time * theme_cfg.carousel_idle_zoom_speed * 2.0f * 3.14159265f) * theme_cfg.carousel_idle_zoom_amp;
            }
            if (theme_cfg.carousel_vertical) {
                float slide_max = (float)g_sh;
                float anim_off = (slide_max - slide_pos) * slide_dir;
                draw_device(dev_prev, (float)theme_cfg.carousel_cur_x, (float)theme_cfg.carousel_prev_y + anim_off, theme_cfg.carousel_side_scale, theme_cfg.carousel_side_alpha);
                draw_device(dev_next, (float)theme_cfg.carousel_cur_x, (float)theme_cfg.carousel_next_y + anim_off, theme_cfg.carousel_side_scale, theme_cfg.carousel_side_alpha);
                draw_device(dev_cur,  (float)theme_cfg.carousel_cur_x, (float)theme_cfg.carousel_y_center + anim_off + float_off, idle_scale * bounce_scale, 1.0f);
            } else {
                float anim_off = ((float)g_sw - slide_pos) * slide_dir;
                draw_device(dev_prev, (float)theme_cfg.carousel_prev_x + anim_off, (float)theme_cfg.carousel_y_center, theme_cfg.carousel_side_scale, theme_cfg.carousel_side_alpha);
                draw_device(dev_next, (float)theme_cfg.carousel_next_x + anim_off, (float)theme_cfg.carousel_y_center, theme_cfg.carousel_side_scale, theme_cfg.carousel_side_alpha);
                draw_device(dev_cur,  (float)theme_cfg.carousel_cur_x  + anim_off, (float)theme_cfg.carousel_y_center + float_off, idle_scale * bounce_scale, 1.0f);
            }
            // Mostra solo il nome del sistema in alto a sinistra
            if (show_system_name && !items.empty()) draw_text(renderer, font_24, get_system_fullname(items[selected].name), theme_cfg.carousel_sys_name_x, theme_cfg.carousel_sys_name_y, theme_cfg.font_large, white);
            // Mostra il numero di giochi centrato a y=400 (non per i superfolders)
            if (!items.empty() && !items[selected].is_superfolder) {
                std::string games_str = std::to_string(g_count) + " Games";
                int text_w = 0;
                if (font_24 && ttf_available) {
                    SDL_Surface* surf = ttf_render_text_blended(font_24, games_str, white);
                    if (surf) {
                        text_w = surf->w;
                        SDL_FreeSurface(surf);
                    }
                } else {
                    // fallback: stima larghezza carattere * num caratteri
                    text_w = (int)games_str.size() * 14;
                }
                int center_x = (theme_cfg.carousel_games_count_x < 0) ? (512 - text_w / 2) : theme_cfg.carousel_games_count_x;
                draw_text(renderer, font_24, games_str, center_x, theme_cfg.carousel_games_count_y, theme_cfg.font_large, white);
            }
            // Controller image
            if (theme_cfg.carousel_show_controller && ctrl_cur) {
                int cw, ch; SDL_QueryTexture(ctrl_cur, NULL, NULL, &cw, &ch);
                float scale = std::min((float)theme_cfg.carousel_ctrl_max_w / cw, (float)theme_cfg.carousel_ctrl_max_h / ch);
                int dw = (int)(cw * scale), dh = (int)(ch * scale);
                int cx = (theme_cfg.carousel_ctrl_x < 0) ? (512 - dw / 2) : theme_cfg.carousel_ctrl_x;
                // Controller shadow
                if (theme_cfg.carousel_ctrl_shadow_alpha > 0) {
                    SDL_SetTextureColorMod(ctrl_cur, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
                    SDL_SetTextureAlphaMod(ctrl_cur, (Uint8)(255 * theme_cfg.carousel_ctrl_alpha * theme_cfg.carousel_ctrl_shadow_alpha / 255.0f));
                    SDL_Rect sr = { cx + theme_cfg.shadow_offset_x, theme_cfg.carousel_ctrl_y + theme_cfg.shadow_offset_y, dw, dh };
                    SDL_RenderCopy(renderer, ctrl_cur, NULL, &sr);
                    SDL_SetTextureColorMod(ctrl_cur, 255, 255, 255);
                }
                SDL_SetTextureAlphaMod(ctrl_cur, (Uint8)(255 * theme_cfg.carousel_ctrl_alpha));
                SDL_Rect cr = { cx, theme_cfg.carousel_ctrl_y, dw, dh };
                SDL_RenderCopy(renderer, ctrl_cur, NULL, &cr);
                SDL_SetTextureAlphaMod(ctrl_cur, 255);
            }
            // System description
            if (theme_cfg.carousel_show_desc && font_20 && !items.empty()) {
                std::string desc = get_system_desc(items[selected].name);
                if (!desc.empty()) {
                    SDL_Color dc = theme_cfg.carousel_desc_color;
                    int max_w    = theme_cfg.carousel_desc_max_w;
                    int max_h    = theme_cfg.carousel_desc_max_h;
                    int lh       = theme_cfg.carousel_desc_line_h;
                    int dy       = theme_cfg.carousel_desc_y;
                    std::vector<std::string> lines = wrap_text(font_20, desc, max_w);
                    int total_lines  = (int)lines.size();
                    int max_visible  = (lh > 0) ? max_h / lh : total_lines;
                    int scroll_offset = 0;
                    if (total_lines > max_visible) {
                        int extra = total_lines - max_visible;
                        carousel_desc_marquee_pos += theme_cfg.desc_scroll_speed * dt;
                        float cycle = (float)extra + 3.0f;
                        if (carousel_desc_marquee_pos > cycle) carousel_desc_marquee_pos = -2.0f;
                        float eff = carousel_desc_marquee_pos < 0 ? 0 : carousel_desc_marquee_pos;
                        if (eff > (float)extra) eff = (float)extra;
                        scroll_offset = (int)(eff * lh);
                    }
                    SDL_Rect clip = { theme_cfg.carousel_desc_x, dy, max_w, max_h };
                    SDL_RenderSetClipRect(renderer, &clip);
                    for (int li = 0; li < total_lines; li++) {
                        int ly = dy + li * lh - scroll_offset;
                        if (ly + lh < dy || ly > dy + max_h) continue;
                        draw_text(renderer, font_20, lines[li], theme_cfg.carousel_desc_x, ly, theme_cfg.font_medium, dc);
                    }
                    SDL_RenderSetClipRect(renderer, NULL);
                }
            }
        } else {
            if (list_bg_tex) SDL_RenderCopy(renderer, list_bg_tex, NULL, NULL);

            // Mostra logo del sistema o fallback testo
            std::string system_label = in_favorites ? "FAVORITES"
                : in_lastplayed  ? "LAST PLAYED"
                : in_collection  ? current_collection_name
                : get_system_fullname(current_sys);
            std::string logo_key = in_favorites ? "FAVORITES"
                : in_lastplayed  ? "LAST PLAYED"
                : in_collection  ? current_collection_name
                : current_sys;
            std::string logo_path = show_system_logo ? find_file_ignore_case(theme_p() + "logos", logo_key) : "";
            if (!logo_path.empty()) {
                SDL_Texture* logo_tex = load_texture(renderer, logo_path);
                if (logo_tex) {
                    int lw, lh; SDL_QueryTexture(logo_tex, NULL, NULL, &lw, &lh);
                    float scale = std::min((float)theme_cfg.logo_max_h / lh, (float)theme_cfg.logo_max_w / lw);
                    int dw = (int)(lw * scale), dh = (int)(lh * scale);
                    int draw_x = (theme_cfg.logo_x < 0) ? 512 - dw / 2 : theme_cfg.logo_x;
                    int draw_y = theme_cfg.logo_y;
                    if (theme_cfg.logo_anchor_center) { draw_x -= dw / 2; draw_y -= dh / 2; }
                    // Shadow
                    if (theme_cfg.shadows) {
                        SDL_SetTextureColorMod(logo_tex, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
                        SDL_SetTextureAlphaMod(logo_tex, (Uint8)theme_cfg.logo_shadow_alpha);
                        SDL_Rect lr_sh = { draw_x + theme_cfg.shadow_offset_x, draw_y + theme_cfg.shadow_offset_y, dw, dh };
                        SDL_RenderCopy(renderer, logo_tex, NULL, &lr_sh);
                    }
                    // Logo
                    SDL_SetTextureColorMod(logo_tex, 255, 255, 255);
                    SDL_SetTextureAlphaMod(logo_tex, 255);
                    SDL_Rect lr = { draw_x, draw_y, dw, dh };
                    SDL_RenderCopy(renderer, logo_tex, NULL, &lr);
                    SDL_DestroyTexture(logo_tex);
                } else {
                    draw_text(renderer, font_20, "System: " + system_label, theme_cfg.logo_x, theme_cfg.counter_y, theme_cfg.font_medium, white);
                }
            } else {
                draw_text(renderer, font_20, "System: " + system_label, theme_cfg.logo_x, theme_cfg.counter_y, theme_cfg.font_medium, white);
            }

            if (!items.empty()) {
                bool sel_is_dir = items[selected].is_dir;
                std::string counter_str = std::to_string(selected+1) + " of " + std::to_string(items.size()) + (sel_is_dir ? " Directories" : " Games");
                int cx = theme_cfg.counter_x;
                if (cx < 0) {
                    int tw = 0;
                    if (font_20 && ttf_available) {
                        SDL_Surface* ts = ttf_render_text_blended(font_20, counter_str, white);
                        if (ts) { tw = ts->w; SDL_FreeSurface(ts); }
                    } else {
                        tw = (int)counter_str.size() * 12;
                    }
                    cx = 512 - tw / 2;
                }
                draw_text(renderer, font_20, counter_str, cx, theme_cfg.counter_y, theme_cfg.font_medium, white);
            }

            // --- AGGIORNAMENTO FRAME VIDEO ---
            if (video_running && video_frame_ready) {
                std::lock_guard<std::mutex> lock(video_mutex);
                if (!video_frame_buffer.empty() && video_frame_w > 0 && video_frame_h > 0) {
                    // Recreate texture if dimensions changed (different video)
                    if (video_texture) {
                        int tw, th; SDL_QueryTexture(video_texture, NULL, NULL, &tw, &th);
                        if (tw != video_frame_w || th != video_frame_h) {
                            SDL_DestroyTexture(video_texture); video_texture = nullptr;
                        }
                    }
                    if (!video_texture) {
                        video_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                            SDL_TEXTUREACCESS_STREAMING, video_frame_w, video_frame_h);
                    }
                    if (video_texture) {
                        SDL_UpdateTexture(video_texture, NULL, video_frame_buffer.data(), video_frame_w * 4);
                    }
                    video_frame_ready = false;
                }
            }

            // --- RENDERING BOXART / VIDEO / NO_ART ---
            // (a folder shows only its own folder.png/jpg picture, when it has one: no video, no no_art)
            if (items.empty() || !items[selected].is_dir || screenshot_tex) {
            {
                // pre_video_art: screenshot shown before/during video fade
                // Fallback chain: screenshot → (video) → no_art
                SDL_Texture* pre_video_art = screenshot_tex;
                // Calculate destination rect based on texture aspect ratio
                auto calc_art_rect = [&](SDL_Texture* tex, int& dx, int& dy, int& tw, int& th) {
                    if (theme_cfg.gamelist_3dbox_enabled) {
                        // In modalità 3dbox: forza esattamente max_w × max_h
                        (void)tex;
                        tw = theme_cfg.boxart_max_w;
                        th = theme_cfg.boxart_max_h;
                        dx = theme_cfg.boxart_area_x;
                        dy = theme_cfg.boxart_area_y;
                    } else {
                        // In modalità lista: rispetta aspect ratio
                        int aw, ah; SDL_QueryTexture(tex, NULL, NULL, &aw, &ah);
                        float asp = (float)aw/ah;
                        if (asp > 1.33f) { tw = theme_cfg.boxart_max_w; th = (int)(theme_cfg.boxart_max_w/asp); }
                        else             { th = theme_cfg.boxart_max_h; tw = (int)(theme_cfg.boxart_max_h*asp); }
                        dx = theme_cfg.boxart_area_x + (theme_cfg.boxart_max_w - tw) / 2;
                        dy = theme_cfg.boxart_area_y + (theme_cfg.boxart_max_h - th) / 2;
                    }
                };

                int bp = theme_cfg.boxart_border_padding;
                auto draw_border = [&](int dx, int dy, int tw, int th) {
                    if (!theme_cfg.boxart_border_enabled) return;
                    SDL_SetRenderDrawColor(renderer, theme_cfg.color_boxart_border.r, theme_cfg.color_boxart_border.g, theme_cfg.color_boxart_border.b, theme_cfg.color_boxart_border.a);
                    SDL_Rect br = { dx - bp, dy - bp, tw + bp*2, th + bp*2 };
                    SDL_RenderFillRect(renderer, &br);
                };

                if (video_texture && video_running) {
                    // Video is ready: border always follows VIDEO dimensions
                    int vdx, vdy, vtw, vth;
                    calc_art_rect(video_texture, vdx, vdy, vtw, vth);
                    draw_border(vdx, vdy, vtw, vth);

                    // If fading: static image fades out (at its own rect, behind the video)
                    if (video_fading && pre_video_art) {
                        int bdx, bdy, btw, bth;
                        calc_art_rect(pre_video_art, bdx, bdy, btw, bth);
                        SDL_SetTextureAlphaMod(pre_video_art, (Uint8)(video_fade_alpha * 255));
                        SDL_Rect rba = { bdx, bdy, btw, bth };
                        SDL_RenderCopy(renderer, pre_video_art, NULL, &rba);
                        SDL_SetTextureAlphaMod(pre_video_art, 255);
                    }

                    // Video fades in or is fully shown
                    Uint8 va = video_fading ? (Uint8)((1.0f - video_fade_alpha) * 255) : 255;
                    SDL_SetTextureAlphaMod(video_texture, va);
                    SDL_Rect rvid = { vdx, vdy, vtw, vth };
                    SDL_RenderCopy(renderer, video_texture, NULL, &rvid);
                    SDL_SetTextureAlphaMod(video_texture, 255);
                    // CRT overlay sopra il video
                    if (crt_tex) {
                        SDL_Rect cr = (theme_cfg.crt_overlay_x >= 0 || theme_cfg.crt_overlay_y >= 0 || theme_cfg.crt_overlay_w > 0 || theme_cfg.crt_overlay_h > 0)
                            ? SDL_Rect{ theme_cfg.crt_overlay_x >= 0 ? theme_cfg.crt_overlay_x : rvid.x,
                                        theme_cfg.crt_overlay_y >= 0 ? theme_cfg.crt_overlay_y : rvid.y,
                                        theme_cfg.crt_overlay_w > 0  ? theme_cfg.crt_overlay_w : rvid.w,
                                        theme_cfg.crt_overlay_h > 0  ? theme_cfg.crt_overlay_h : rvid.h }
                            : rvid;
                        SDL_RenderCopy(renderer, crt_tex, NULL, &cr);
                    }

                } else if (!video_running && !video_fading) {
                    // No video at all: show static image or no_art with matching border
                    SDL_Texture* art = pre_video_art ? pre_video_art : no_art_tex;
                    if (art) {
                        int dx, dy, tw, th;
                        calc_art_rect(art, dx, dy, tw, th);
                        draw_border(dx, dy, tw, th);
                        SDL_Rect rb = { dx, dy, tw, th };
                        SDL_RenderCopy(renderer, art, NULL, &rb);
                        // CRT overlay sopra la boxart
                        if (crt_tex) {
                            SDL_Rect cr = (theme_cfg.crt_overlay_x >= 0 || theme_cfg.crt_overlay_y >= 0 || theme_cfg.crt_overlay_w > 0 || theme_cfg.crt_overlay_h > 0)
                                ? SDL_Rect{ theme_cfg.crt_overlay_x >= 0 ? theme_cfg.crt_overlay_x : rb.x,
                                            theme_cfg.crt_overlay_y >= 0 ? theme_cfg.crt_overlay_y : rb.y,
                                            theme_cfg.crt_overlay_w > 0  ? theme_cfg.crt_overlay_w : rb.w,
                                            theme_cfg.crt_overlay_h > 0  ? theme_cfg.crt_overlay_h : rb.h }
                                : rb;
                            SDL_RenderCopy(renderer, crt_tex, NULL, &cr);
                        }
                    }
                } else if (pre_video_art) {
                    // Video starting but first frame not yet decoded: show static image
                    int dx, dy, tw, th;
                    calc_art_rect(pre_video_art, dx, dy, tw, th);
                    draw_border(dx, dy, tw, th);
                    SDL_Rect rb = { dx, dy, tw, th };
                    SDL_RenderCopy(renderer, pre_video_art, NULL, &rb);
                    // CRT overlay sopra la boxart
                    if (crt_tex) {
                        SDL_Rect cr = (theme_cfg.crt_overlay_x >= 0 || theme_cfg.crt_overlay_y >= 0 || theme_cfg.crt_overlay_w > 0 || theme_cfg.crt_overlay_h > 0)
                            ? SDL_Rect{ theme_cfg.crt_overlay_x >= 0 ? theme_cfg.crt_overlay_x : rb.x,
                                        theme_cfg.crt_overlay_y >= 0 ? theme_cfg.crt_overlay_y : rb.y,
                                        theme_cfg.crt_overlay_w > 0  ? theme_cfg.crt_overlay_w : rb.w,
                                        theme_cfg.crt_overlay_h > 0  ? theme_cfg.crt_overlay_h : rb.h }
                            : rb;
                        SDL_RenderCopy(renderer, crt_tex, NULL, &cr);
                    }
                }
            }
            } // end if not dir (nasconde boxart/CRT/video per subfolder)

            // --- BOXART OVERLAY (shown when art is visible: after art_delay_ms or when video running) ---
            if (theme_cfg.boxart_overlay_enabled && box_art && art_visible && !items.empty() && !items[selected].is_dir) {
                int aw, ah; SDL_QueryTexture(box_art, NULL, NULL, &aw, &ah);
                float asp = (float)aw / ah;
                int tw, th;
                if (asp >= 1.0f) { tw = theme_cfg.boxart_overlay_max_w; th = (int)(tw / asp); }
                else             { th = theme_cfg.boxart_overlay_max_h; tw = (int)(th * asp); }
                if (tw > theme_cfg.boxart_overlay_max_w) { tw = theme_cfg.boxart_overlay_max_w; th = (int)(tw / asp); }
                if (th > theme_cfg.boxart_overlay_max_h) { th = theme_cfg.boxart_overlay_max_h; tw = (int)(th * asp); }
                int dx = theme_cfg.boxart_overlay_x;
                int dy = theme_cfg.boxart_overlay_y;
                if (theme_cfg.boxart_overlay_anchor_center) { dx -= tw / 2; dy -= th / 2; }
                if (theme_cfg.boxart_overlay_shadow) {
                    SDL_SetTextureAlphaMod(box_art, (Uint8)theme_cfg.boxart_overlay_shadow_alpha);
                    SDL_SetTextureColorMod(box_art, 0, 0, 0);
                    SDL_Rect rs = { dx + 3, dy + 3, tw, th };
                    SDL_RenderCopy(renderer, box_art, NULL, &rs);
                    SDL_SetTextureColorMod(box_art, 255, 255, 255);
                }
                SDL_SetTextureAlphaMod(box_art, (Uint8)theme_cfg.boxart_overlay_alpha);
                SDL_Rect rb = { dx, dy, tw, th };
                SDL_RenderCopy(renderer, box_art, NULL, &rb);
                SDL_SetTextureAlphaMod(box_art, 255);
            }

            // --- RENDERING GAME NAME + DESCRIPTION ---
            if (!items.empty() && !items[selected].is_dir) {
                std::string gname = items[selected].name;
                // Per i favoriti usa il nome reale dal game_id (include l'estensione ROM),
                // come fa il blocco di caricamento art. Questo evita troncamenti errati
                // per nomi che contengono un punto (es. "Dr. Mario", "Pac-Man Jr.").
                if (!items[selected].game_id.empty()) {
                    const std::string& gid = items[selected].game_id;
                    size_t sl = gid.find_last_of('/');
                    gname = (sl != std::string::npos) ? gid.substr(sl + 1) : gid;
                }
                size_t dot = gname.find_last_of('.');
                if (dot != std::string::npos) gname = gname.substr(0, dot);
                const GameInfo* gi = nullptr;
                if (!items[selected].game_id.empty()) {
                    std::string col_sys, col_fn;
                    split_game_id(items[selected].game_id, col_sys, col_fn);
                    size_t d = col_fn.rfind('.'); if (d != std::string::npos) col_fn = col_fn.substr(0, d);
                    gi = find_game_info_for_system(col_sys, col_fn);
                    if (!gi) gi = find_game_info(col_fn);
                } else {
                    gi = find_game_info(gname);
                }
                if (gi) {
                // Game name in configured favorite/accent color
                std::string display_name = !gi->name.empty() ? gi->name : gname;
                // A very long title must not run off the screen: limit it to the width of
                // the description field and scroll it horizontally (same style/speed as
                // the game list marquee) when it does not fit.
                {
                    int nm_lim = theme_cfg.desc_max_w, nm_tw = 0, nm_th = 0;
                    if (ttf_available && font_20) {
                        if (ttf_size_utf8(font_20, display_name.c_str(), &nm_tw, &nm_th) < 0) nm_tw = 0;
                    } else nm_tw = (int)display_name.size() * theme_cfg.font_medium * 6 / 10;
                    if (nm_lim > 0 && nm_tw > nm_lim) {
                        name_marquee_pos += 60.0f * dt;
                        if (name_marquee_pos > (float)(nm_tw - nm_lim + 40)) name_marquee_pos = -40.0f;
                        draw_text_scissored(renderer, font_20, display_name, theme_cfg.game_name_x, theme_cfg.game_name_y, theme_cfg.font_medium, nm_lim,
                                            (name_marquee_pos < 0 ? 0 : (int)name_marquee_pos), theme_cfg.color_favorite);
                    } else {
                        name_marquee_pos = -40.0f;
                        draw_text(renderer, font_20, display_name, theme_cfg.game_name_x, theme_cfg.game_name_y, theme_cfg.font_medium, theme_cfg.color_favorite);
                    }
                }
                // Description with vertical scroll
                if (!gi->desc.empty()) {
                    int desc_x = theme_cfg.desc_x, desc_y = theme_cfg.desc_y, desc_max_w = theme_cfg.desc_max_w;
                    int desc_area_h = theme_cfg.desc_area_h, line_h = theme_cfg.desc_line_h;
                    int max_visible = desc_area_h / line_h;
                    std::vector<std::string> lines = wrap_text(font_16, gi->desc, desc_max_w);
                    int total_lines = (int)lines.size();
                    // Scroll verticale automatico se troppe righe
                    int scroll_offset = 0;
                    if (total_lines > max_visible) {
                        int extra = total_lines - max_visible;
                        desc_marquee_pos += theme_cfg.desc_scroll_speed * dt;
                        float cycle = (float)extra + 3.0f;
                        if (desc_marquee_pos > cycle) desc_marquee_pos = -2.0f;
                        float eff = desc_marquee_pos < 0 ? 0 : desc_marquee_pos;
                        if (eff > (float)extra) eff = (float)extra;
                        scroll_offset = (int)(eff * line_h);
                    }
                    SDL_Rect clip = { desc_x, desc_y, desc_max_w, desc_area_h };
                    SDL_RenderSetClipRect(renderer, &clip);
                    for (int li = 0; li < total_lines; li++) {
                        int ly_d = desc_y + li * line_h - scroll_offset;
                        if (ly_d + line_h < desc_y || ly_d > desc_y + desc_area_h) continue;
                        draw_text(renderer, font_16, lines[li], desc_x, ly_d, theme_cfg.font_small, theme_cfg.color_desc);
                    }
                    SDL_RenderSetClipRect(renderer, NULL);
                }

                if (theme_cfg.game_meta_enabled) {
                    // Game metadata lines from gamelist.xml (fully theme-configurable)
                    int meta_x = (theme_cfg.game_meta_x >= 0) ? theme_cfg.game_meta_x : theme_cfg.desc_x;
                    int meta_y = (theme_cfg.game_meta_y >= 0) ? theme_cfg.game_meta_y : (theme_cfg.desc_y + theme_cfg.desc_area_h + 6);
                    int meta_lh = std::max(10, theme_cfg.game_meta_line_h);
                    int meta_fs = std::max(10, theme_cfg.game_meta_font_size);
                    TTF_Font* meta_font = font_16;
                    if (ttf_available) {
                        if (font_cache.find(meta_fs) == font_cache.end()) font_cache[meta_fs] = ttf_open_font(font_path, meta_fs);
                        if (font_cache.count(meta_fs) && font_cache[meta_fs]) meta_font = font_cache[meta_fs];
                    }
                    std::string rel = gi->releasedate.empty() ? "N/A" : format_release_date(gi->releasedate);
                    std::string genre = gi->genre.empty() ? "N/A" : gi->genre;
                    std::string dev = gi->developer.empty() ? "N/A" : gi->developer;
                    std::string pub = gi->publisher.empty() ? "N/A" : gi->publisher;
                    std::string players = gi->players.empty() ? "N/A" : gi->players;
                    std::string ext_rating = format_external_rating(gi->rating);
                    if (theme_cfg.game_meta_one_per_row) {
                        // Un campo per riga (6 righe)
                        draw_text(renderer, meta_font, "Release: "   + rel,        meta_x, meta_y + meta_lh * 0, meta_fs, theme_cfg.game_meta_color);
                        draw_text(renderer, meta_font, "Genre: "     + genre,      meta_x, meta_y + meta_lh * 1, meta_fs, theme_cfg.game_meta_color);
                        draw_text(renderer, meta_font, "Developer: " + dev,        meta_x, meta_y + meta_lh * 2, meta_fs, theme_cfg.game_meta_color);
                        draw_text(renderer, meta_font, "Publisher: " + pub,        meta_x, meta_y + meta_lh * 3, meta_fs, theme_cfg.game_meta_color);
                        draw_text(renderer, meta_font, "Players: "   + players,    meta_x, meta_y + meta_lh * 4, meta_fs, theme_cfg.game_meta_color);
                        draw_text(renderer, meta_font, "Rating: "    + ext_rating, meta_x, meta_y + meta_lh * 5, meta_fs, theme_cfg.game_meta_color);
                    } else {
                        // Due campi per riga (3 righe, comportamento originale)
                        std::string meta_row1 = "Release: " + rel + "  |  Genre: " + genre;
                        std::string meta_row2 = "Developer: " + dev + "  |  Publisher: " + pub;
                        std::string meta_row3 = "Players: " + players + "  |  Rating: " + ext_rating;
                        draw_text(renderer, meta_font, meta_row1, meta_x, meta_y + meta_lh * 0, meta_fs, theme_cfg.game_meta_color);
                        draw_text(renderer, meta_font, meta_row2, meta_x, meta_y + meta_lh * 1, meta_fs, theme_cfg.game_meta_color);
                        draw_text(renderer, meta_font, meta_row3, meta_x, meta_y + meta_lh * 2, meta_fs, theme_cfg.game_meta_color);
                    }
                }
                } // end if (gi)

                // Personal rating overlay (stelle immagine, theme-configurable)
                if (theme_cfg.personal_rating_enabled) {
                    std::string gid = build_selected_game_id(items, selected, in_favorites, in_lastplayed, current_sys, current_rel);
                    int pr = get_user_rating(gid);
                    TTF_Font* pr_font = font_16;
                    if (ttf_available) {
                        int psz = std::max(10, theme_cfg.personal_rating_font_size);
                        if (font_cache.find(psz) == font_cache.end()) font_cache[psz] = ttf_open_font(font_path, psz);
                        if (font_cache.count(psz) && font_cache[psz]) pr_font = font_cache[psz];
                    }
                    // Etichetta "Personal:"
                    draw_text(renderer, pr_font, "Personal:",
                              theme_cfg.personal_rating_x, theme_cfg.personal_rating_y,
                              theme_cfg.personal_rating_font_size, theme_cfg.personal_rating_color);
                    // Stelline a destra dell'etichetta
                    int label_w = 0, label_h = 0;
                    if (pr_font && ttf_available) ttf_size_utf8(pr_font, "Personal:", &label_w, &label_h);
                    else label_w = 9 * theme_cfg.personal_rating_font_size / 2; // approssimazione bitmap
                    int star_sz = theme_cfg.personal_rating_star_size;
                    draw_star_rating(renderer, pr,
                                     theme_cfg.personal_rating_x + label_w + 6,
                                     theme_cfg.personal_rating_y + (theme_cfg.personal_rating_font_size - star_sz) / 2,
                                     star_sz);
                }
            }
            if (theme_cfg.gamelist_3dbox_enabled) {
                // --- 3DBOX CAROUSEL ---
                // Update slide animation
                int  box3d_slot_w = theme_cfg.gamelist_3dbox_w + theme_cfg.gamelist_3dbox_spacing;
                if (box3d_slide_pos < (float)box3d_slot_w) {
                    box3d_slide_pos += theme_cfg.gamelist_3dbox_slide_speed * dt;
                    if (box3d_slide_pos > (float)box3d_slot_w) box3d_slide_pos = (float)box3d_slot_w;
                }
                float box3d_anim_off = ((float)box3d_slot_w - box3d_slide_pos) * (float)box3d_slide_dir;
                int   total3d = (int)items.size();
                int   bvis = theme_cfg.gamelist_3dbox_visible_sides;
                int   bcx  = theme_cfg.gamelist_3dbox_center_x;
                int   bcy  = theme_cfg.gamelist_3dbox_center_y;
                int   bboxw = theme_cfg.gamelist_3dbox_w;
                int   bboxh = theme_cfg.gamelist_3dbox_h;
                float bss  = theme_cfg.gamelist_3dbox_side_scale;
                float bsa  = theme_cfg.gamelist_3dbox_side_alpha;
                // Pre-compute which slots are valid: assign each bidx to its closest-to-center
                // slot so the same game is never drawn twice (e.g. with 1 game only bo=0 is shown).
                std::set<int> valid_bos;
                if (total3d > 0) {
                    std::set<int> used_bidx;
                    valid_bos.insert(0);
                    used_bidx.insert(((selected) % total3d + total3d) % total3d);
                    for (int d = 1; d <= bvis; ++d) {
                        for (int sign : {-1, 1}) {
                            int bo = sign * d;
                            int bidx = ((selected + bo) % total3d + total3d) % total3d;
                            if (!used_bidx.count(bidx)) {
                                valid_bos.insert(bo);
                                used_bidx.insert(bidx);
                            }
                        }
                    }
                }
                // Draw outer items first (pass 0), center last (pass 1)
                for (int bpass = 0; bpass <= 1 && total3d > 0; ++bpass) {
                    for (int bo = -bvis; bo <= bvis; ++bo) {
                        bool is_center = (bo == 0);
                        if (bpass == 0 && is_center) continue;
                        if (bpass == 1 && !is_center) continue;
                        if (!valid_bos.count(bo)) continue; // skip duplicate items
                        int bidx = ((selected + bo) % total3d + total3d) % total3d;
                        int box_cx = bcx + bo * box3d_slot_w + (int)box3d_anim_off;
                        // Scale e alpha uniformi per tutte le box laterali
                        float bscale = is_center ? 1.0f : bss;
                        int biw = (int)(bboxw * bscale);
                        int bih = (int)(bboxh * bscale);
                        int bix = box_cx - biw / 2;
                        int biy = bcy - bih / 2;
                        // Highlight ring behind selected box
                        if (is_center && theme_cfg.gamelist_3dbox_highlight_alpha > 0) {
                            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                            SDL_SetRenderDrawColor(renderer, 255, 255, 255, (Uint8)theme_cfg.gamelist_3dbox_highlight_alpha);
                            SDL_Rect bhr = { bix - 4, biy - 4, biw + 8, bih + 8 };
                            SDL_RenderFillRect(renderer, &bhr);
                        }
                        // Alpha uniforme per tutte le box laterali
                        float balpha = is_center ? 1.0f : bsa;
                        SDL_Texture* btex = box3d_cache.count(bidx) ? box3d_cache.at(bidx) : nullptr;
                        // Per le cartelle senza immagine specifica usa box3d_folder_tex
                        bool b_is_dir = bidx < (int)items.size() && items[bidx].is_dir;
                        if (!btex && b_is_dir && box3d_folder_tex)
                            btex = box3d_folder_tex;
                        if (btex) {
                            SDL_SetTextureAlphaMod(btex, (Uint8)(balpha * 255.0f));
                            SDL_Rect bdr = { bix, biy, biw, bih };
                            SDL_RenderCopy(renderer, btex, NULL, &bdr);
                            SDL_SetTextureAlphaMod(btex, 255);
                        } else if (box3d_default_tex) {
                            SDL_SetTextureAlphaMod(box3d_default_tex, (Uint8)(balpha * 255.0f));
                            SDL_Rect bdr = { bix, biy, biw, bih };
                            SDL_RenderCopy(renderer, box3d_default_tex, NULL, &bdr);
                            SDL_SetTextureAlphaMod(box3d_default_tex, 255);
                        } else {
                            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
                            SDL_SetRenderDrawColor(renderer, 50, 50, 80, (Uint8)(balpha * 180.0f));
                            SDL_Rect bdr = { bix, biy, biw, bih };
                            SDL_RenderFillRect(renderer, &bdr);
                        }
                        // Favorite overlay (angolo in basso a destra della box centrale)
                        if (is_center && favorite_tex && bidx < (int)items.size() && !items[bidx].is_dir) {
                            bool b_is_fav = false;
                            if (in_favorites) {
                                b_is_fav = true;
                            } else if ((in_lastplayed || in_collection) && bidx < (int)items.size() && !items[bidx].game_id.empty()) {
                                const std::string& gid_b = items[bidx].game_id;
                                for (const auto& fav : favorites_list)
                                    if (fav.game_id == gid_b) { b_is_fav = true; break; }
                            } else {
                                std::string brel = current_rel.length() > ("/" + current_sys).length()
                                    ? current_rel.substr(("/" + current_sys).length()) : "";
                                std::string b_game_id = current_sys + brel + "/" + items[bidx].name;
                                for (const auto& fav : favorites_list)
                                    if (fav.game_id == b_game_id) { b_is_fav = true; break; }
                            }
                            if (b_is_fav) {
                                int fw, fh; SDL_QueryTexture(favorite_tex, NULL, NULL, &fw, &fh);
                                float fs = (float)biw * 0.25f / fw;  // 25% della larghezza della box
                                int fdw = (int)(fw * fs), fdh = (int)(fh * fs);
                                int fx = bix + biw - fdw - 4;
                                int fy = biy + bih - fdh - 4;
                                SDL_Rect fav_r = { fx, fy, fdw, fdh };
                                SDL_RenderCopy(renderer, favorite_tex, NULL, &fav_r);
                            }
                        }
                        // Game/folder name below center box
                        if (is_center && theme_cfg.gamelist_3dbox_show_name
                            && bidx < (int)items.size()) {
                            std::string bn = items[bidx].name;
                            if (bidx < (int)items.size() && !items[bidx].game_id.empty()) {
                                const std::string& gid = items[bidx].game_id;
                                size_t sl = gid.find_last_of('/');
                                bn = (sl != std::string::npos) ? gid.substr(sl + 1) : gid;
                            }
                            size_t bdot = bn.find_last_of('.');
                            if (bdot != std::string::npos) bn = bn.substr(0, bdot);
                            std::string rom_name_b = bn;
                            if (names_mode_now() != 1) {
                                const GameInfo* gi_b = nullptr;
                                if (bidx < (int)items.size() && !items[bidx].game_id.empty()) {
                                    std::string col_sys, col_fn;
                                    split_game_id(items[bidx].game_id, col_sys, col_fn);
                                    size_t d = col_fn.rfind('.'); if (d != std::string::npos) col_fn = col_fn.substr(0, d);
                                    gi_b = find_game_info_for_system(col_sys, col_fn);
                                } else
                                    gi_b = find_game_info(bn);
                                if (gi_b && !gi_b->name.empty())
                                    bn = (names_mode_now() == 3 && gi_b->name != rom_name_b) ? (gi_b->name + " (" + rom_name_b + ")") : gi_b->name;
                            }
                            if (((in_favorites && show_favorites_system_name) || in_lastplayed) && bidx < (int)items.size() && !items[bidx].game_id.empty()) {
                                std::string sys_b, fn_b;
                                split_game_id(items[bidx].game_id, sys_b, fn_b);
                                bn = "[" + get_system_fullname(sys_b) + "] " + bn;
                            }
                            int bny = (theme_cfg.gamelist_3dbox_name_y >= 0)
                                ? theme_cfg.gamelist_3dbox_name_y
                                : (bcy + bboxh / 2 + 15);
                            int bntw = 0;
                            if (font_20 && ttf_available) {
                                SDL_Surface* nsurf = ttf_render_text_blended(font_20, bn, theme_cfg.gamelist_3dbox_name_color);
                                if (nsurf) { bntw = nsurf->w; SDL_FreeSurface(nsurf); }
                            }
                            // Trofeo a sinistra del nome (solo se il gioco ha cheevos)
                            bool b_has_cheevos = false;
                            if (trophy_tex && bidx < (int)items.size() && !items[bidx].is_dir) {
                                std::string bkey = items[bidx].name;
                                size_t bdotk = bkey.find_last_of('.'); if (bdotk != std::string::npos) bkey = bkey.substr(0, bdotk);
                                const GameInfo* gi_t = nullptr;
                                if (bidx < (int)items.size() && !items[bidx].game_id.empty()) {
                                    std::string col_sys, col_fn;
                                    split_game_id(items[bidx].game_id, col_sys, col_fn);
                                    size_t d = col_fn.rfind('.'); if (d != std::string::npos) col_fn = col_fn.substr(0, d);
                                    gi_t = find_game_info_for_system(col_sys, col_fn);
                                } else
                                    gi_t = find_game_info(bkey);
                                if (gi_t) b_has_cheevos = gi_t->cheevos;
                            }
                            draw_text(renderer, font_20, bn, bcx - bntw / 2, bny, theme_cfg.font_medium, theme_cfg.gamelist_3dbox_name_color);
                            if (b_has_cheevos && trophy_tex) {
                                int tsz = theme_cfg.font_medium;
                                SDL_Rect tr = { bcx + bntw / 2 + 4, bny, tsz, tsz };
                                SDL_RenderCopy(renderer, trophy_tex, NULL, &tr);
                            }
                        }
                    }
                }
            } else {
            // --- LIST SETTINGS FROM THEME CONFIG ---
            int num_rows = theme_cfg.list_rows;
            int row_height = theme_cfg.list_row_height;
            int ly = theme_cfg.list_y_start, sb_h = num_rows * row_height;
            SDL_SetRenderDrawColor(renderer, theme_cfg.color_scrollbar_bg.r, theme_cfg.color_scrollbar_bg.g, theme_cfg.color_scrollbar_bg.b, theme_cfg.color_scrollbar_bg.a);
            SDL_Rect sb_rect = { theme_cfg.scrollbar_x, ly, theme_cfg.scrollbar_w, sb_h }; SDL_RenderFillRect(renderer, &sb_rect);
            if (!items.empty()) {
                float vr = (float)num_rows / items.size(); int th = (int)(sb_h * (vr > 1.0f ? 1.0f : vr)); if (th < 20) th = 20;
                int ty = ly + (int)((sb_h - th) * ((float)scroll / (items.size() > num_rows ? (items.size() - num_rows) : 1)));
                SDL_SetRenderDrawColor(renderer, theme_cfg.color_scrollbar_thumb.r, theme_cfg.color_scrollbar_thumb.g, theme_cfg.color_scrollbar_thumb.b, theme_cfg.color_scrollbar_thumb.a);
                SDL_Rect thm = { theme_cfg.scrollbar_x, ty, theme_cfg.scrollbar_w, th }; SDL_RenderFillRect(renderer, &thm);
            }
            for (int i = 0; i < num_rows && (scroll+i) < (int)items.size(); i++) {
                int idx = scroll+i, yp = ly + (i * row_height);
                std::string dn = items[idx].name;
                if (!items[idx].is_dir) {
                    // Per le viste speciali usa il nome dal game_id (con estensione ROM)
                    // per evitare troncamenti errati su nomi con punto (es. "Dr. Mario").
                    if (!items[idx].game_id.empty()) {
                        const std::string& gid = items[idx].game_id;
                        size_t sl = gid.find_last_of('/');
                        dn = (sl != std::string::npos) ? gid.substr(sl + 1) : gid;
                    }
                    size_t dot = dn.find_last_of("."); if (dot != std::string::npos) dn = dn.substr(0, dot);
                    std::string rom_name_i = dn;
                    // Quale nome mostrare dipende dalla lista (sistema / Favorites / Last Played / collection)
                    const int nm_list = names_mode_now();
                    if (nm_list != 1) {
                        const GameInfo* gi_l = nullptr;
                        if (!items[idx].game_id.empty()) {
                            std::string col_sys, col_fn;
                            split_game_id(items[idx].game_id, col_sys, col_fn);
                            size_t d = col_fn.rfind('.'); if (d != std::string::npos) col_fn = col_fn.substr(0, d);
                            gi_l = find_game_info_for_system(col_sys, col_fn);
                        } else
                            gi_l = find_game_info(dn);
                        if (gi_l && !gi_l->name.empty())
                            dn = (nm_list == 3 && gi_l->name != rom_name_i) ? (gi_l->name + " (" + rom_name_i + ")") : gi_l->name;
                    }
                }
                if (((in_favorites && show_favorites_system_name) || in_lastplayed) && idx < (int)items.size() && !items[idx].game_id.empty()) {
                    std::string sys_i, fn_i;
                    split_game_id(items[idx].game_id, sys_i, fn_i);
                    dn = "[" + get_system_fullname(sys_i) + "] " + dn;
                }

                // --- CONTROLLO PREFERITO E COLORE ---
                bool is_fav = false;
                if (in_favorites) {
                    is_fav = true;
                } else if ((in_lastplayed || in_collection) && idx < (int)items.size() && !items[idx].game_id.empty()) {
                    const std::string& gid_i = items[idx].game_id;
                    for (const auto& fav : favorites_list)
                        if (fav.game_id == gid_i) { is_fav = true; break; }
                } else if (!current_sys.empty()) {
                    std::string rel_path = current_rel.substr(("/" + current_sys).length());
                    std::string full_id = current_sys + rel_path + "/" + items[idx].name;
                    for (const auto& fav : favorites_list) {
                        if (fav.game_id == full_id) {
                            is_fav = true;
                            break;
                        }
                    }
                }
                SDL_Color textColor = is_fav ? theme_cfg.color_favorite : theme_cfg.color_text;

                // Highlight
                int text_x = theme_cfg.list_text_x;
                if (idx == selected) {
                    SDL_SetRenderDrawColor(renderer, theme_cfg.color_highlight.r, theme_cfg.color_highlight.g, theme_cfg.color_highlight.b, theme_cfg.color_highlight.a);
                    int hl_y = yp + (row_height - theme_cfg.list_highlight_h) / 2;
                    SDL_Rect rs = { text_x, hl_y, theme_cfg.list_highlight_w, theme_cfg.list_highlight_h };
                    SDL_RenderFillRect(renderer, &rs);
                }

                // Icona sinistra (Favorito > Cartella/Controller)
                bool has_cheevos = false;
                if (!items[idx].is_dir) {
                    std::string dn_key = items[idx].name;
                    size_t dot_c = dn_key.find_last_of('.'); if (dot_c != std::string::npos) dn_key = dn_key.substr(0, dot_c);
                    const GameInfo* gi_c = nullptr;
                    if (idx < (int)items.size() && !items[idx].game_id.empty()) {
                        std::string col_sys, col_fn;
                        split_game_id(items[idx].game_id, col_sys, col_fn);
                        size_t d = col_fn.rfind('.'); if (d != std::string::npos) col_fn = col_fn.substr(0, d);
                        gi_c = find_game_info_for_system(col_sys, col_fn);
                    } else
                        gi_c = find_game_info(dn_key);
                    if (gi_c) has_cheevos = gi_c->cheevos;
                }
                if (is_fav && favorite_tex && !items[idx].is_dir) {
                    int fav_w = 36, fav_h = 32;
                    float scale = 0.6f;
                    int draw_w = (int)(fav_w * scale), draw_h = (int)(fav_h * scale);
                    int icon_x = 32;
                    int icon_y = yp + (row_height - draw_h) / 2;
                    if (theme_cfg.shadows) {
                        SDL_SetTextureColorMod(favorite_tex, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
                        SDL_SetTextureAlphaMod(favorite_tex, (Uint8)theme_cfg.shadow_alpha);
                        SDL_Rect fav_shadow = { icon_x + theme_cfg.shadow_offset_x, icon_y + theme_cfg.shadow_offset_y, draw_w, draw_h };
                        SDL_RenderCopy(renderer, favorite_tex, NULL, &fav_shadow);
                    }
                    SDL_SetTextureColorMod(favorite_tex, 255, 255, 255);
                    SDL_SetTextureAlphaMod(favorite_tex, 255);
                    SDL_Rect fav_rect = { icon_x, icon_y, draw_w, draw_h };
                    SDL_RenderCopy(renderer, favorite_tex, NULL, &fav_rect);
                } else if (icons_tex) {
                    SDL_Rect si = { items[idx].is_dir ? 0 : 56, 0, 56, 56 };
                    int icon_size = 40;
                    int icon_y = yp + (row_height - icon_size) / 2;
                    SDL_Rect di = { 24, icon_y, icon_size, icon_size };
                    if (theme_cfg.shadows) {
                        SDL_SetTextureColorMod(icons_tex, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
                        SDL_SetTextureAlphaMod(icons_tex, (Uint8)theme_cfg.shadow_alpha);
                        SDL_Rect di_shadow = { di.x + theme_cfg.shadow_offset_x, di.y + theme_cfg.shadow_offset_y, di.w, di.h };
                        SDL_RenderCopy(renderer, icons_tex, &si, &di_shadow);
                    }
                    SDL_SetTextureColorMod(icons_tex, 255, 255, 255);
                    SDL_SetTextureAlphaMod(icons_tex, 255);
                    SDL_RenderCopy(renderer, icons_tex, &si, &di);
                }

                // Text
                int lim_w = theme_cfg.list_text_max_w;
                int text_size = theme_cfg.font_large;
                int text_y = yp + (row_height - font_large_h) / 2;
                std::string f_dn = dn;
                if (idx != selected) {
                    int tw = 0;
                    SDL_Surface* surf = ttf_render_text_blended(font_24, f_dn.c_str(), textColor);
                    if (surf) { tw = surf->w; SDL_FreeSurface(surf); }
                    if (tw > lim_w) {
                        // Ricerca binaria per trovare quanti caratteri entrano
                        int lo = 0, hi = (int)f_dn.length();
                        while (lo < hi) {
                            int mid = (lo + hi + 1) / 2;
                            std::string test = f_dn.substr(0, mid);
                            SDL_Surface* s2 = ttf_render_text_blended(font_24, test.c_str(), textColor);
                            int t2w = 0;
                            if (s2) { t2w = s2->w; SDL_FreeSurface(s2); }
                            if (t2w <= lim_w) lo = mid;
                            else hi = mid - 1;
                        }
                        if (lo > 3) f_dn = f_dn.substr(0, lo - 3) + "...";
                        else f_dn = "...";
                    }
                }
                int drawn_tw = 0;
                if (idx == selected) {
                    SDL_Surface* surf = ttf_render_text_blended(font_24, dn.c_str(), textColor);
                    if (surf) { drawn_tw = surf->w; SDL_FreeSurface(surf); }
                    if (drawn_tw > lim_w) {
                        draw_text_scissored(renderer, font_24, dn, text_x, text_y, text_size, lim_w, (marquee_pos < 0 ? 0 : (int)marquee_pos), textColor);
                        drawn_tw = lim_w;
                    } else {
                        draw_text(renderer, font_24, f_dn, text_x, text_y, text_size, textColor);
                    }
                } else {
                    draw_text(renderer, font_24, f_dn, text_x, text_y, text_size, textColor);
                    SDL_Surface* surf = ttf_render_text_blended(font_24, f_dn.c_str(), textColor);
                    if (surf) { drawn_tw = surf->w; SDL_FreeSurface(surf); }
                }
                // Trofeo a destra del nome per giochi con RetroAchievements
                if (has_cheevos && trophy_tex) {
                    int tsz = text_size;
                    int tx = text_x + drawn_tw + 6;
                    int ty = yp + (row_height - tsz) / 2;
                    SDL_Rect tr = { tx, ty, tsz, tsz };
                    SDL_RenderCopy(renderer, trophy_tex, NULL, &tr);
                }

            } // end normal list
            } // end gamelist_3dbox if/else
        }

        if (show_help_bar) {
        SDL_Texture* active_help = in_games ? help_game_tex : help_menu_tex;
        if (active_help) {
            int wo, ho; SDL_QueryTexture(active_help, NULL, NULL, &wo, &ho);
            float hb_scale  = in_games ? (theme_cfg.helpbar_game_scale  >= 0 ? theme_cfg.helpbar_game_scale  : theme_cfg.helpbar_scale)
                                       : (theme_cfg.helpbar_menu_scale  >= 0 ? theme_cfg.helpbar_menu_scale  : theme_cfg.helpbar_scale);
            int   hb_margin = in_games ? (theme_cfg.helpbar_game_bottom_margin >= 0 ? theme_cfg.helpbar_game_bottom_margin : theme_cfg.helpbar_bottom_margin)
                                       : (theme_cfg.helpbar_menu_bottom_margin >= 0 ? theme_cfg.helpbar_menu_bottom_margin : theme_cfg.helpbar_bottom_margin);
            int   hb_x_cfg  = in_games ? (theme_cfg.helpbar_game_x >= -1 ? theme_cfg.helpbar_game_x : theme_cfg.helpbar_x)
                                       : (theme_cfg.helpbar_menu_x >= -1 ? theme_cfg.helpbar_menu_x : theme_cfg.helpbar_x);
            int hw = (int)(wo * hb_scale), hh = (int)(ho * hb_scale);
            if (hw > 1000) { float cap = 1000.0f / hw; hw = 1000; hh = (int)(hh * cap); }
            int hx = (hb_x_cfg >= 0 ? hb_x_cfg : (screen_w - hw) / 2);
            int hy = screen_h - hh - hb_margin;
            if (theme_cfg.shadows) {
                SDL_SetTextureColorMod(active_help, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b); SDL_SetTextureAlphaMod(active_help, (Uint8)theme_cfg.shadow_alpha);
                SDL_Rect shr = { hx + theme_cfg.shadow_offset_x, hy + theme_cfg.shadow_offset_y, hw, hh }; SDL_RenderCopy(renderer, active_help, NULL, &shr);
            }
            SDL_SetTextureColorMod(active_help, 255, 255, 255); SDL_SetTextureAlphaMod(active_help, 255);
            SDL_Rect mnr = { hx, hy, hw, hh }; SDL_RenderCopy(renderer, active_help, NULL, &mnr);
        } else if (font_20) {
            // Help testuale fallback con tasti simulati
            int btn_r = 11; // raggio cerchio tasto
            int cy = screen_h - 25; // centro verticale
            int px = 0; // cursor x (calcoliamo prima la larghezza totale per centrare)
            TTF_Font* help_font = font_20;

            struct HelpEntry { std::string btn; std::string label; bool is_rect; };
            std::vector<HelpEntry> entries;
            if (in_games) {
                // Indicatore sort/filter attivo
                if (sf_is_active() && (!current_gamelist.empty() || in_favorites || in_lastplayed || in_collection)) {
                    std::string sf_hint;
                    static const char* sort_short[] = {
                        "A-Z","Z-A","Year(old)","Year(new)",
                        "Rat↓","Rat↑","GRat↓","GRat↑","Genre","Play Order","System A-Z","System Z-A"
                    };
                    if (sf_sort_mode != 0 && sf_sort_mode < 12)
                        sf_hint += std::string("\xe2\x86\x91 ") + sort_short[sf_sort_mode];
                    if (!sf_filter_genre.empty())     { if (!sf_hint.empty()) sf_hint += "  |  "; sf_hint += "Genre: " + sf_filter_genre; }
                    if (!sf_filter_developer.empty()) { if (!sf_hint.empty()) sf_hint += "  |  "; sf_hint += "Dev: " + sf_filter_developer; }
                    if (!sf_filter_publisher.empty()) { if (!sf_hint.empty()) sf_hint += "  |  "; sf_hint += "Pub: " + sf_filter_publisher; }
                    if (sf_filter_min_rating > 0)     { if (!sf_hint.empty()) sf_hint += "  |  "; sf_hint += "★≥" + std::to_string(sf_filter_min_rating); }
                    if (sf_filter_min_grating > 0)    { if (!sf_hint.empty()) sf_hint += "  |  "; sf_hint += "GR≥" + std::to_string(sf_filter_min_grating * 20) + "%"; }
                    if (sf_filter_cheevos)            { if (!sf_hint.empty()) sf_hint += "  |  "; sf_hint += "RA"; }
                    if (!sf_hint.empty() && font_16) {
                        SDL_Surface* sf_s = ttf_render_text_blended(font_16, sf_hint.c_str(), theme_cfg.menu_highlight);
                        if (sf_s) {
                            SDL_Texture* sf_t = SDL_CreateTextureFromSurface(renderer, sf_s);
                            if (sf_t) {
                                SDL_Rect sf_r = {(screen_w - sf_s->w) / 2, screen_h - 48, sf_s->w, sf_s->h};
                                SDL_RenderCopy(renderer, sf_t, NULL, &sf_r);
                                SDL_DestroyTexture(sf_t);
                            }
                            SDL_FreeSurface(sf_s);
                        }
                    }
                }
                entries = {{"U", " ", false}, {"D", "Navigate  ", false},
                           {"L", " ", false}, {"R", "Change System  ", false},
                           {"A", "Select  ", false}, {"B", "Back  ", false}, {"Y", "Favorite  ", false},
                           {"L1", " ", false}, {"R1", "\xc2\xb1" "10  ", false},
                           {"SELECT", "Options  ", true}};
                if (home_mode == 1) entries.push_back({"HOME", "Exit", true});
                else if (home_mode == 2 || home_mode == 3) entries.push_back({"HOME", "Back  ", true});
                else if (home_mode == 4) entries.push_back({"HOME", "Screensaver", true});
            } else {
                entries = {{"L", " ", false}, {"R", "Change System  ", false},
                           {"L1", " ", false}, {"R1", "\xc2\xb1" "5  ", false},
                           {"A", "Enter  ", false}, {"SELECT", "Options  ", true}};
                if (home_mode == 1) entries.push_back({"HOME", "Exit", true});
                else if (home_mode == 3) entries.push_back({"HOME", "Favorites", true});
                else if (home_mode == 4) entries.push_back({"HOME", "Screensaver", true});
                // home_mode == 0: nessuna voce HOME; home_mode == 2 in carousel: non fa nulla, non mostrata
            }

            // Calcola larghezza totale per centrare
            int total_w = 0;
            for (const auto& e : entries) {
                if (!e.btn.empty()) {
                    if (e.is_rect) {
                        SDL_Surface* bs = ttf_render_text_blended(help_font, e.btn, {0,0,0,255});
                        if (bs) { total_w += bs->w + 12 + 6; SDL_FreeSurface(bs); }
                    } else {
                        total_w += btn_r * 2 + 6;
                    }
                }
                SDL_Surface* s = ttf_render_text_blended(help_font, e.label, {255,255,255,255});
                if (s) { total_w += s->w + 4; SDL_FreeSurface(s); }
            }
            px = (screen_w - total_w) / 2;

            for (const auto& e : entries) {
                if (!e.btn.empty()) {
                    if (e.is_rect)
                        px += draw_button_rect(renderer, help_font, e.btn, px, cy, btn_r * 2);
                    else {
                        SDL_Texture* arrow = nullptr;
                        if (e.btn == "U") arrow = arrow_up_tex;
                        else if (e.btn == "D") arrow = arrow_down_tex;
                        else if (e.btn == "L") arrow = arrow_left_tex;
                        else if (e.btn == "R") arrow = arrow_right_tex;
                        px += draw_button(renderer, help_font, e.btn, px, cy, btn_r, arrow);
                    }
                }
                px += draw_help_label(renderer, help_font, e.label, px, cy);
            }
        }
        } // end show_help_bar

              // --- DISEGNO ICONA WIFI SCALATA CON OMBRA ---

        // Pre-calcola stringhe ora/data (disegnate 50px a sinistra dell'icona wifi)
        std::string hud_time_str;
        std::string hud_date_str;
        int hud_time_tw = 0, hud_date_tw = 0;
        if (show_clock || show_date) {
            if (clock_tz_index > 0) { setenv("TZ", clock_tz_name(clock_tz_index), 1); tzset(); }
            time_t clk_now = time(nullptr);
            struct tm* clk_tm = localtime(&clk_now);
            if (show_clock) {
                char clk_buf[16];
                const char* clk_fmt = (clock_format == 0) ? "%H:%M" : "%l:%M %p";
                strftime(clk_buf, sizeof(clk_buf), clk_fmt, clk_tm);
                hud_time_str = clk_buf;
                int clk_th = 0;
                if (ttf_size_utf8(font_16, hud_time_str.c_str(), &hud_time_tw, &clk_th) < 0)
                    hud_time_tw = (int)(hud_time_str.size() * 9);
            }
            if (show_date) {
                char date_buf[16];
                strftime(date_buf, sizeof(date_buf), (date_format == 1) ? "%d/%m/%Y" : "%m/%d/%Y", clk_tm);
                hud_date_str = date_buf;
                int date_th = 0;
                if (ttf_size_utf8(font_16, hud_date_str.c_str(), &hud_date_tw, &date_th) < 0)
                    hud_date_tw = (int)(hud_date_str.size() * 9);
            }
        }

        // Offset verso sinistra: solo percentuale batteria
        int hud_pct_offset = 0;
        if (show_battery && show_battery_percent && battery_pct >= 0) {
            std::string pct_str = std::to_string(battery_pct) + "%";
            int pct_tw = 0, pct_th = 0;
            if (ttf_size_utf8(font_16, pct_str.c_str(), &pct_tw, &pct_th) < 0)
                pct_tw = (int)(pct_str.size() * 10);
            hud_pct_offset = pct_tw + 4;
        }

        // Posizione di riferimento per ora/data: angolo destra HUD
        // Se wifi visibile: 20px a sinistra dell'icona wifi
        // Altrimenti: usa wifi_x come riferimento (sposta a destra)
        {
            int ref_x = theme_cfg.wifi_x - hud_pct_offset;
            int ref_y = theme_cfg.wifi_y;
            int ref_h = (int)(theme_cfg.wifi_src_h * theme_cfg.wifi_scale);
            if (!hud_time_str.empty() || !hud_date_str.empty()) {
                int total_tw = hud_time_tw;
                if (!hud_time_str.empty() && !hud_date_str.empty()) total_tw += 10;
                total_tw += hud_date_tw;
                int gap = show_wifi ? 20 : 8;
                int clk_x = ref_x - gap - total_tw;
                int clk_y = ref_y + (ref_h / 2) - (theme_cfg.font_small / 2);
                if (!hud_time_str.empty()) {
                    draw_text(renderer, font_16, hud_time_str, clk_x, clk_y, theme_cfg.font_small, {255, 255, 255, 255}, false);
                    clk_x += hud_time_tw + 10;
                }
                if (!hud_date_str.empty()) {
                    draw_text(renderer, font_16, hud_date_str, clk_x, clk_y, theme_cfg.font_small, {255, 255, 255, 255}, false);
                }
            }
        }

        if (show_wifi && w_idx < (int)wifi_icons.size() && wifi_icons[w_idx]) {
           int ww = (int)(theme_cfg.wifi_src_w * theme_cfg.wifi_scale);
           int wh = (int)(theme_cfg.wifi_src_h * theme_cfg.wifi_scale);
           int wx = theme_cfg.wifi_x - hud_pct_offset;
           int wy = theme_cfg.wifi_y;

         // Shadow
         if (theme_cfg.shadows) {
             SDL_SetTextureColorMod(wifi_icons[w_idx], theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
             SDL_SetTextureAlphaMod(wifi_icons[w_idx], (Uint8)theme_cfg.shadow_alpha);
             SDL_Rect w_sh = { wx + theme_cfg.shadow_offset_x, wy + theme_cfg.shadow_offset_y, ww, wh };
             SDL_RenderCopy(renderer, wifi_icons[w_idx], NULL, &w_sh);
         }

        // Icon
        SDL_SetTextureColorMod(wifi_icons[w_idx], 255, 255, 255);
        SDL_SetTextureAlphaMod(wifi_icons[w_idx], 255);
        SDL_Rect w_rc = { wx, wy, ww, wh };
        SDL_RenderCopy(renderer, wifi_icons[w_idx], NULL, &w_rc);
    }


                       // --- DISEGNO BATTERIA SCALATA CON OMBRA ---
        if (show_battery) {
        SDL_Texture* cur_b_tex = is_ch ? batt_ch_tex : (b_idx < (int)batt_icons.size() ? batt_icons[b_idx] : NULL);
        
        if (cur_b_tex) {
            float batt_scale = theme_cfg.battery_scale;
            
            int bw = (int)(theme_cfg.battery_src_w * batt_scale);
            int bh = (int)(theme_cfg.battery_src_h * batt_scale);
            
            int bx = theme_cfg.battery_x - hud_pct_offset;
            int by = theme_cfg.battery_y;

            // 1. Shadow
            if (theme_cfg.shadows) {
                SDL_SetTextureColorMod(cur_b_tex, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b); 
                SDL_SetTextureAlphaMod(cur_b_tex, (Uint8)theme_cfg.shadow_alpha);
                SDL_Rect b_sh = { bx + theme_cfg.shadow_offset_x, by + theme_cfg.shadow_offset_y, bw, bh }; 
                SDL_RenderCopy(renderer, cur_b_tex, NULL, &b_sh);
            }

            // 2. Icon
            SDL_SetTextureColorMod(cur_b_tex, 255, 255, 255); 
            SDL_SetTextureAlphaMod(cur_b_tex, 255);
            SDL_Rect b_rc = { bx, by, bw, bh }; 
            SDL_RenderCopy(renderer, cur_b_tex, NULL, &b_rc);

            // 3. Percentuale batteria a destra dell'icona
            int pct_right_x = bx + bw; // X subito dopo l'icona
            if (show_battery_percent && battery_pct >= 0) {
                std::string pct_str = std::to_string(battery_pct) + "%";
                int pct_tw2 = 0, pct_th2 = 0;
                if (ttf_size_utf8(font_16, pct_str.c_str(), &pct_tw2, &pct_th2) < 0)
                    pct_tw2 = (int)(pct_str.size() * 10);
                int px_txt = bx + bw + 7;
                int py_txt = by + (bh / 2) - (theme_cfg.font_small / 2);
                draw_text(renderer, font_16, pct_str, px_txt, py_txt, theme_cfg.font_small, {255, 255, 255, 255}, false);
                pct_right_x = px_txt + pct_tw2;
            }
            (void)pct_right_x;
        }
        } // end show_battery

        // --- RENDERING MARQUEE (drawn last in game list to stay on top) ---
        // Visible after art_delay_ms (or video_delay_ms if not set), or immediately in 3dbox mode
        if (in_games && theme_cfg.marquee_enabled && marquee_tex && art_visible) {
            Uint8 eff_alpha = (Uint8)theme_cfg.marquee_alpha;
            if (eff_alpha > 0) {
                int mw, mh; SDL_QueryTexture(marquee_tex, NULL, NULL, &mw, &mh);
                float s = theme_cfg.marquee_scale;
                if (theme_cfg.marquee_max_w > 0 && (int)(mw * s) > theme_cfg.marquee_max_w)
                    s = (float)theme_cfg.marquee_max_w / mw;
                if (theme_cfg.marquee_max_h > 0 && (int)(mh * s) > theme_cfg.marquee_max_h)
                    s = (float)theme_cfg.marquee_max_h / mh;
                int dw = (int)(mw * s);
                int dh = (int)(mh * s);
                int mx = theme_cfg.marquee_x;
                int my = theme_cfg.marquee_y;
                if (theme_cfg.marquee_anchor_center) { mx -= dw / 2; my -= dh / 2; }
                if (theme_cfg.marquee_shadow && theme_cfg.shadows) {
                    Uint8 sh_alpha = (Uint8)theme_cfg.marquee_shadow_alpha;
                    SDL_SetTextureColorMod(marquee_tex, theme_cfg.shadow_color.r, theme_cfg.shadow_color.g, theme_cfg.shadow_color.b);
                    SDL_SetTextureAlphaMod(marquee_tex, sh_alpha);
                    SDL_Rect r_sh = { mx + theme_cfg.shadow_offset_x, my + theme_cfg.shadow_offset_y, dw, dh };
                    SDL_RenderCopy(renderer, marquee_tex, NULL, &r_sh);
                }
                SDL_SetTextureColorMod(marquee_tex, 255, 255, 255);
                SDL_SetTextureAlphaMod(marquee_tex, eff_alpha);
                SDL_Rect r_mq = { mx, my, dw, dh };
                SDL_RenderCopy(renderer, marquee_tex, NULL, &r_mq);
                SDL_SetTextureAlphaMod(marquee_tex, 255);
            }
        }

        // --- VOLUME OVERLAY ---
        if (tick < vol_show_until && vol_level >= 0 && vol_level <= 10 && vol_icons[vol_level]) {
            SDL_Texture* vtex = vol_icons[vol_level];
            int vw, vh; SDL_QueryTexture(vtex, NULL, NULL, &vw, &vh);
            int vx = (screen_w - vw) / 2;
            int vy = 10;
            SDL_Rect vr = { vx, vy, vw, vh };
            SDL_RenderCopy(renderer, vtex, NULL, &vr);
        }

        // --- MUSIC TRACK NAME OVERLAY ---
        if (tick < music_track_name_until && !music_track_name_overlay.empty() && ttf_available && font_20) {
            int pad = 18, box_h = 48;
            SDL_Color tc = {255, 255, 255, 255};
            int tw = 0, th = 0;
            ttf_size_utf8(font_20, music_track_name_overlay.c_str(), &tw, &th);
            int box_w = tw + pad * 2 + 28; // 28 for music note icon space
            int bx = (g_sw - box_w) / 2, by = g_sh - box_h - 14;
            // Compute fade-out alpha in last 500ms
            Uint32 remain = music_track_name_until - tick;
            Uint8 alpha = (remain < 500) ? (Uint8)(remain * 255 / 500) : 220;
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 10, 10, 30, alpha);
            SDL_Rect bg_r = { bx, by, box_w, box_h };
            SDL_RenderFillRect(renderer, &bg_r);
            SDL_SetRenderDrawColor(renderer, 80, 100, 200, alpha);
            SDL_RenderDrawRect(renderer, &bg_r);
            SDL_Color col = {255, 220, 80, alpha};
            draw_text(renderer, font_20, ("\xe2\x99\xab " + music_track_name_overlay).c_str(), bx + pad, by + (box_h - th) / 2, 20, col);
        }

#ifdef NATIVE_BASE_PATH
        if (show_kb_help && font_20) {
            struct KbEntry { const char* key; const char* action; };
            static const KbEntry entries[] = {
                { "Arrow Keys",   "Navigate (D-PAD)" },
                { "A",            "Select / Enter" },
                { "B / Esc",      "Back" },
                { "Y",            "Toggle Favorite" },
                { "Enter",        "Select / Enter" },
                { "L",            "L1 (-10 games)" },
                { "R",            "R1 (+10 games)" },
                { "Shift",        "SELECT (Theme Selector)" },
                { "S",            "START (Collections)" },
                { "Tab",          "Sort / Filter" },
                { "Q",            "Quit" },
                { "F1",           "Toggle this help" },
                { "F5",           "Reload theme.cfg" },
                { "F11",          "Toggle Fullscreen" },
            };
            int n = (int)(sizeof(entries) / sizeof(entries[0]));
            int pad = 24, row_h = 26, title_h = 36;
            int box_w = 440, box_h = pad * 2 + title_h + n * row_h;
            int bx = (g_sw - box_w) / 2, by = (g_sh - box_h) / 2;
            // Overlay background
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 10, 10, 30, 210);
            SDL_Rect bg_r = { 0, 0, g_sw, g_sh }; SDL_RenderFillRect(renderer, &bg_r);
            // Box
            SDL_SetRenderDrawColor(renderer, 30, 30, 60, 240);
            SDL_Rect box_r = { bx, by, box_w, box_h }; SDL_RenderFillRect(renderer, &box_r);
            SDL_SetRenderDrawColor(renderer, 100, 120, 220, 255);
            SDL_RenderDrawRect(renderer, &box_r);
            // Title
            SDL_Color white = { 255, 255, 255, 255 };
            SDL_Color yellow = { 255, 220, 80, 255 };
            SDL_Color gray = { 180, 180, 200, 255 };
            draw_text(renderer, font_20, "Keyboard Shortcuts", bx + pad, by + (title_h - 20) / 2, 20, yellow);
            // Entries
            for (int i = 0; i < n; i++) {
                int ry = by + title_h + pad / 2 + i * row_h;
                draw_text(renderer, font_20, entries[i].key,    bx + pad,       ry, 18, white);
                draw_text(renderer, font_20, entries[i].action, bx + pad + 180, ry, 18, gray);
            }
            // Hint
            draw_text(renderer, font_20, "Press F1 or Esc to close", bx + pad, by + box_h - pad, 16, gray);
        }
#endif
        // --- SCREENSAVER OVERLAY ---
        // Disegnato per ultimo, sopra a tutto il resto del frame (stesso
        // schema già usato per CRT/HUD/overlay vari in questo file) - niente
        // da saltare/nascondere sotto, molto più sicuro che condizionare il
        // rendering normale del carosello/gamelist.
        if (screensaver_active) {
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
            SDL_RenderFillRect(renderer, NULL);

            if (screensaver_media_mode == 3) {
                // Blank: nothing to draw - just the black fill above (the backlight is off).
            } else if (screensaver_media_mode == 2) {
                // Static: dark screen + a muted clock, nothing decoded or
                // loaded - the backlight is already dimmed (see
                // screensaver_enter_static()), which is what actually saves
                // battery on this LCD, not the on-screen content.
                const int clk_sz = 56;
                if (font_cache.find(clk_sz) == font_cache.end()) font_cache[clk_sz] = ttf_open_font(font_path, clk_sz);
                TTF_Font* clock_font = font_cache.count(clk_sz) ? font_cache[clk_sz] : font_20;
                if (clock_tz_index > 0) { setenv("TZ", clock_tz_name(clock_tz_index), 1); tzset(); }
                time_t ss_now = time(nullptr);
                struct tm* ss_tm = localtime(&ss_now);
                SDL_Color clock_c = { 120, 120, 135, 255 };
                // Anti image-retention: the whole screen content hops a few pixels
                // every minute (in step with the clock), so no pixel keeps showing
                // the same edge for hours. Max |shift| 13 px / 10 px stays well inside
                // the 20 px / 16 px margins of the corner texts.
                static const int SS_SHIFT[12][2] = { {0,0}, {9,-6}, {-8,7}, {13,5}, {-12,-8}, {5,10}, {-5,-10}, {12,-3}, {-13,4}, {7,8}, {-9,-4}, {3,-7} };
                const int ssx = SS_SHIFT[(ss_now / 60) % 12][0], ssy = SS_SHIFT[(ss_now / 60) % 12][1];
                if (clock_font) {
                    char tbuf[16];
                    const char* tfmt = (clock_format == 0) ? "%H:%M" : "%l:%M %p";
                    strftime(tbuf, sizeof(tbuf), tfmt, ss_tm);
                    int tw = 0, th = 0;
                    if (ttf_size_utf8(clock_font, tbuf, &tw, &th) < 0) { tw = (int)strlen(tbuf) * clk_sz / 2; th = clk_sz; }
                    draw_text(renderer, clock_font, tbuf, g_sw / 2 - tw / 2 + ssx, g_sh / 2 - th / 2 + ssy, clk_sz, clock_c, false);
                    int date_bottom_y = g_sh / 2 + ssy + th / 2 + 16;
                    if (font_20) {
                        char dbuf[16];
                        strftime(dbuf, sizeof(dbuf), (date_format == 1) ? "%d/%m/%Y" : "%m/%d/%Y", ss_tm);
                        int dw = 0, dh = 0;
                        if (ttf_size_utf8(font_20, dbuf, &dw, &dh) < 0) { dw = (int)strlen(dbuf) * 10; dh = 20; }
                        draw_text(renderer, font_20, dbuf, g_sw / 2 - dw / 2 + ssx, date_bottom_y, 18, clock_c, false);
                        date_bottom_y += dh + 10;
                    }
                    // Battery status, same muted color - respects the HUD's
                    // show_battery toggle (off = user doesn't want battery
                    // info shown at all). Always shown as a percentage here
                    // regardless of show_battery_percent, since this screen
                    // has no icon to fall back on.
                    if (font_20 && show_battery && battery_pct >= 0) {
                        std::string bbuf = "Battery: " + std::to_string(battery_pct) + "%";
                        if (is_ch) bbuf += " (Charging)";
                        int bw = 0, bh = 0;
                        if (ttf_size_utf8(font_20, bbuf.c_str(), &bw, &bh) < 0) { bw = (int)bbuf.size() * 10; bh = 20; }
                        draw_text(renderer, font_20, bbuf, g_sw / 2 - bw / 2 + ssx, date_bottom_y, 18, clock_c, false);
                    }
                }

                // Branding, top-center: big title + smaller subtitle below it.
                const int title_sz = 34;
                if (font_cache.find(title_sz) == font_cache.end()) font_cache[title_sz] = ttf_open_font(font_path, title_sz);
                TTF_Font* title_font = font_cache.count(title_sz) ? font_cache[title_sz] : clock_font;
                if (title_font) {
                    const char* title_txt = "GAMESTATION GO";
                    int ttw = 0, tth = 0;
                    if (ttf_size_utf8(title_font, title_txt, &ttw, &tth) < 0) { ttw = (int)strlen(title_txt) * title_sz / 2; tth = title_sz; }
                    draw_text(renderer, title_font, title_txt, g_sw / 2 - ttw / 2 + ssx, 48 + ssy, title_sz, clock_c, false);
                    if (font_20) {
                        const char* sub_txt = "Community Custom Firmware";
                        int stw = 0, sth = 0;
                        if (ttf_size_utf8(font_20, sub_txt, &stw, &sth) < 0) { stw = (int)strlen(sub_txt) * 10; sth = 20; }
                        draw_text(renderer, font_20, sub_txt, g_sw / 2 - stw / 2 + ssx, 48 + ssy + tth + 8, 18, clock_c, false);
                    }
                }

                // Version footer, bottom corners: launcher build in green,
                // SD card content build in red - lets you tell at a glance
                // (without digging into TOOLS > INFO) whether the two are
                // mismatched, which is the usual cause of "update didn't
                // seem to apply" confusion.
                if (font_20) {
                    static const std::string sd_card_ver = []() {
                        std::ifstream f("/mnt/sdcard/sd_card_version");
                        std::string v((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
                        while (!v.empty() && (v.back() == '\n' || v.back() == '\r' || v.back() == ' ')) v.pop_back();
                        return v.empty() ? std::string("N/A") : v;
                    }();
                    SDL_Color ver_green = { 70, 190, 100, 255 };
                    SDL_Color ver_red   = { 200, 70, 70, 255 };
                    std::string launcher_ver_txt = std::string("Launcher version: ") + LAUNCHER_VERSION;
                    std::string sd_ver_txt = "SD Card version: " + sd_card_ver;
                    int lvw = 0, lvh = 0, svw = 0, svh = 0;
                    if (ttf_size_utf8(font_20, launcher_ver_txt.c_str(), &lvw, &lvh) < 0) { lvw = (int)launcher_ver_txt.size() * 10; lvh = 20; }
                    if (ttf_size_utf8(font_20, sd_ver_txt.c_str(), &svw, &svh) < 0) { svw = (int)sd_ver_txt.size() * 10; svh = 20; }
                    draw_text(renderer, font_20, launcher_ver_txt, 20 + ssx, g_sh - lvh - 16 + ssy, 18, ver_green, false);
                    draw_text(renderer, font_20, sd_ver_txt, g_sw - svw - 20 + ssx, g_sh - svh - 16 + ssy, 18, ver_red, false);
                }
            } else {
                // Aggiorna la texture video anche quando non siamo in_games (sul
                // carosello principale il normale blocco "AGGIORNAMENTO FRAME
                // VIDEO" sopra non gira, essendo dentro il ramo in_games).
                if (video_running && video_frame_ready) {
                    std::lock_guard<std::mutex> lock(video_mutex);
                    if (!video_frame_buffer.empty() && video_frame_w > 0 && video_frame_h > 0) {
                        if (video_texture) {
                            int tw, th; SDL_QueryTexture(video_texture, NULL, NULL, &tw, &th);
                            if (tw != video_frame_w || th != video_frame_h) {
                                SDL_DestroyTexture(video_texture); video_texture = nullptr;
                            }
                        }
                        if (!video_texture) {
                            video_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                SDL_TEXTUREACCESS_STREAMING, video_frame_w, video_frame_h);
                        }
                        if (video_texture) {
                            SDL_UpdateTexture(video_texture, NULL, video_frame_buffer.data(), video_frame_w * 4);
                        }
                        video_frame_ready = false;
                    }
                }
                if (video_texture) {
                    int tw = 0, th = 0;
                    SDL_QueryTexture(video_texture, NULL, NULL, &tw, &th);
                    if (tw > 0 && th > 0) {
                        float sc = std::min((float)g_sw / tw, (float)g_sh / th);
                        int dw = (int)(tw * sc), dh = (int)(th * sc);
                        SDL_Rect dst = { (g_sw - dw) / 2, (g_sh - dh) / 2, dw, dh };
                        SDL_RenderCopy(renderer, video_texture, NULL, &dst);
                    }
                }
                // Fallback screenshot slideshow (no videos found anywhere).
                if (screensaver_img_tex) {
                    int tw = 0, th = 0;
                    SDL_QueryTexture(screensaver_img_tex, NULL, NULL, &tw, &th);
                    if (tw > 0 && th > 0) {
                        float sc = std::min((float)g_sw / tw, (float)g_sh / th);
                        int dw = (int)(tw * sc), dh = (int)(th * sc);
                        SDL_Rect dst = { (g_sw - dw) / 2, (g_sh - dh) / 2, dw, dh };
                        SDL_RenderCopy(renderer, screensaver_img_tex, NULL, &dst);
                    }
                }
                if (screensaver_show_info && font_20 && !screensaver_display_name.empty()) {
                    SDL_Color info_c = { 255, 255, 255, 220 };
                    draw_text(renderer, font_20, screensaver_display_name, 20, 20, 18, info_c);
                }
                if (screensaver_launch_on_a && font_20) {
                    SDL_Color hint_c = { 255, 255, 255, 220 };
                    draw_text(renderer, font_20, "A: Play this game", 20, g_sh - 32, 16, hint_c);
                }
            }
        }
        SDL_RenderPresent(renderer); SDL_Delay(16);
        if (screensaver_active && screensaver_media_mode == 3) SDL_Delay(84); // Blank: nothing animates, idle the CPU (wake-up latency ~0.1 s)
    }
    // Cleanup risorse
#ifndef CROSS_PLFORM
 
#endif
    stop_video_preview();
    if (video_texture) SDL_DestroyTexture(video_texture);
    if (box_art) SDL_DestroyTexture(box_art);
    if (marquee_tex) SDL_DestroyTexture(marquee_tex);
    if (box3d_default_tex) SDL_DestroyTexture(box3d_default_tex);
    if (box3d_folder_tex)  SDL_DestroyTexture(box3d_folder_tex);
    if (crt_tex)           SDL_DestroyTexture(crt_tex);
    { for (auto& kv : box3d_cache) SDL_DestroyTexture(kv.second); box3d_cache.clear(); }
    if (ctrl_cur) SDL_DestroyTexture(ctrl_cur);
    if (help_game_tex) SDL_DestroyTexture(help_game_tex);
    if (help_menu_tex) SDL_DestroyTexture(help_menu_tex);
    if (arrow_up_tex) SDL_DestroyTexture(arrow_up_tex);
    if (arrow_down_tex) SDL_DestroyTexture(arrow_down_tex);
    if (arrow_left_tex) SDL_DestroyTexture(arrow_left_tex);
    if (arrow_right_tex) SDL_DestroyTexture(arrow_right_tex);
    stop_music();
    if (screensaver_img_tex) { SDL_DestroyTexture(screensaver_img_tex); screensaver_img_tex = nullptr; }
    screensaver_exit_static(); // restore backlight if quitting while the Static screensaver had it dimmed
    if (screensaver_active) screensaver_leds_restore(); // restore LEDs if quitting while the screensaver had them dimmed
    screensaver_scan_stop_join(); // stop background screensaver video scan, if still running
    if (g_update_check_th.joinable()) g_update_check_th.join(); // in case we quit before the boot-time check finished
    preload_stop_join();   // stop background preloader before freeing SDL resources
    clear_surface_cache(); // free preloaded surfaces before SDL_Quit
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    IMG_Quit();
    if (ttf_available) {
        ttf_close_font(font_16);
        ttf_close_font(font_20);
        ttf_close_font(font_24);
        ttf_quit();
    }
    SDL_Quit();
    return 0;
}
