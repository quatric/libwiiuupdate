/* libwiiuupdate: check GitHub for a newer release of a Wii U homebrew app
 * (Aroma, .wuhb), and optionally install it over the running copy.
 *
 * The check runs on its own thread (network bring-up, HTTPS request to the
 * GitHub releases API, version comparison) so it never blocks the app:
 *
 *     WIIUUPDATE_Start("quatric", "MyApp", "1.2.0");
 *     ...each frame...
 *     if (WIIUUPDATE_TakeNotice()) show_popup(WIIUUPDATE_Message());
 *
 * Failures are silent: no network or no reply just means no notice.
 *
 * Installing: WIIUUPDATE_Install() and poll WIIUUPDATE_InstallState() /
 * WIIUUPDATE_Progress(). The release's zip (or .wuhb) is streamed to the SD
 * card, then unpacked over the app's folder. Once it reports
 * WIIUUPDATE_INSTALL_DONE the app should exit back to the Wii U Menu.
 *
 * HOME: the Wii U sends the app to the background and expects it to quit
 * promptly when asked. Call WIIUUPDATE_Shutdown() when the app is asked to
 * quit (WHBProcIsRunning() turns false) and before main returns: it stops any
 * check or download and waits for the thread, so nothing is still on the
 * network or the SD card when the system tears the app down.
 * WIIUUPDATE_SetQuitCheck() lets downloads and the blocking console helper
 * give up on their own at that moment.
 */
#ifndef WIIUUPDATE_H
#define WIIUUPDATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WIIUUPDATE_IDLE = 0,   /* WIIUUPDATE_Start not called yet */
    WIIUUPDATE_CHECKING,   /* thread running */
    WIIUUPDATE_UP_TO_DATE, /* no release newer than the running version */
    WIIUUPDATE_AVAILABLE,  /* WIIUUPDATE_Latest() is newer */
    WIIUUPDATE_FAILED,     /* no network, TLS or HTTP error, bad reply */
    WIIUUPDATE_CANCELLED,  /* WIIUUPDATE_Cancel was called */
    WIIUUPDATE_UPDATED,    /* only from WIIUUPDATE_CheckConsole: the update was
                              installed; exit to the Wii U Menu */
} wiiuupdate_state;

typedef enum {
    WIIUUPDATE_INSTALL_IDLE = 0,
    WIIUUPDATE_INSTALL_DOWNLOADING,
    WIIUUPDATE_INSTALL_EXTRACTING,
    WIIUUPDATE_INSTALL_DONE,   /* new files are in place */
    WIIUUPDATE_INSTALL_FAILED, /* see WIIUUPDATE_InstallError(); the old copy is untouched */
} wiiuupdate_install_state;

/* Start a background check of github.com/<owner>/<repo>/releases against
 * current_version (e.g. "1.2.0" or "v1.2.0"). Connects to the network if the
 * app has not. Returns 0 when the thread started. Strings are copied. */
int WIIUUPDATE_Start(const char *owner, const char *repo, const char *current_version);

wiiuupdate_state WIIUUPDATE_State(void);

/* Block until the check (or install) thread has finished, or timeout_ms
 * passes (<0 waits forever). */
wiiuupdate_state WIIUUPDATE_Wait(int timeout_ms);

/* Stop caring about the result. The thread finishes in the background; its
 * result is discarded and the state becomes WIIUUPDATE_CANCELLED. During an
 * install this stops the download, or the unpacking before any file of the
 * app is replaced. */
void WIIUUPDATE_Cancel(void);

/* Returns 1 exactly once, the first time it is called after a newer release
 * was found. Meant for a GUI popup: poll it every frame. */
int WIIUUPDATE_TakeNotice(void);

/* Newest release tag found, e.g. "v1.3.0" ("" until known). */
const char *WIIUUPDATE_Latest(void);
/* The running version as passed to WIIUUPDATE_Start. */
const char *WIIUUPDATE_Current(void);
/* "github.com/<owner>/<repo>/releases" */
const char *WIIUUPDATE_Url(void);
/* A short line for popups, e.g. "Version v1.3.0 is available (you have v1.2.0)." */
const char *WIIUUPDATE_Message(void);

/* Where the running app lives, e.g. "fs:/vol/external01/wiiu/apps/MyApp/MyApp.wuhb".
 * Optional: under Aroma the library asks the RPX loader itself. Without
 * either, updates go to wiiu/apps/<folder named in the zip>/ on the SD card. */
void WIIUUPDATE_SetAppPath(const char *path);

/* When one repository releases several apps, only install the release asset
 * whose file name contains `word` (case-insensitive), e.g. "SheepShaver" for
 * SheepShaverWiiU-1.2.0-wiiu.zip next to OtherAppWiiU-1.2.0-wiiu.zip. Call
 * before WIIUUPDATE_Start. The string is not copied and must stay valid.
 * NULL or "" (the default) considers every asset. */
void WIIUUPDATE_SetAssetName(const char *word);

/* 1 when an update was found and its release has an installable asset (a
 * Wii U zip, or a .wuhb / .rpx). */
int WIIUUPDATE_CanInstall(void);

/* Download and install the update on a background thread. WIIUUPDATE_Cancel
 * stops the download; unpacking is not interrupted. Returns 0 if started. */
int WIIUUPDATE_Install(void);

wiiuupdate_install_state WIIUUPDATE_InstallState(void);
/* 0-100 over download and unpacking. */
int WIIUUPDATE_Progress(void);
/* Why the install failed, e.g. "download failed" ("" otherwise). */
const char *WIIUUPDATE_InstallError(void);
/* The folder the update was installed to. */
const char *WIIUUPDATE_InstallDir(void);

/* Cancel whatever is running and wait (up to about 3 seconds) for the thread
 * to end. Call it when the app is asked to quit and always before returning
 * from main. Safe to call twice, and when nothing was started. */
void WIIUUPDATE_Shutdown(void);

/* A function the downloads and WIIUUPDATE_CheckConsole poll; when it returns
 * non-zero they cancel and return at once. Typically
 * `static int quit(void) { return !WHBProcIsRunning(); }`. */
void WIIUUPDATE_SetQuitCheck(int (*should_quit)(void));

/* Ready-made popup logic for GUI apps. Call once per frame with the
 * VPAD_BUTTON_* bits pressed this frame (map other controllers onto them);
 * while it returns OPEN, draw a box from *popup and keep the buttons away from
 * the app. A installs (or closes the popup when there is nothing to install),
 * B closes it or cancels the download. EXIT means the update is installed and
 * the user pressed A: leave the app the way it normally exits. */
enum { WIIUUPDATE_POPUP_CLOSED = 0, WIIUUPDATE_POPUP_OPEN, WIIUUPDATE_POPUP_EXIT };
typedef struct {
    const char *title;  /* "Update available", "Updating...", "Updated", "Update failed" */
    char text[160];     /* e.g. "Version v1.3.0 is available (you have v1.2.0)." */
    const char *detail; /* a second line (the releases URL) or "" */
    const char *hint;   /* buttons, e.g. "A: Update now    B: Later", or "" */
    int progress;       /* 0-100 while updating (draw a bar), else -1 */
} wiiuupdate_popup;
int WIIUUPDATE_Popup(uint32_t buttons_down, wiiuupdate_popup *popup);

/* A plain HTTPS GET for the app's own downloads, following redirects, with the library's certificates.
 * Blocking (requests run one at a time, so it waits while the update check downloads); the network must
 * be up. The body goes to the file `path` when it is set (deleted again on failure), else to *data:
 * malloc'd, NUL-terminated, at most `max` bytes (free it), its length in *len (may be NULL). progress
 * (may be NULL) gets the bytes so far and the total (-1 when unknown); a nonzero return stops the
 * transfer. Returns 0 when the whole body of a 200 reply arrived, else -1. */
int WIIUUPDATE_Get(const char *url, const char *accept, const char *path, char **data, size_t *len, size_t max,
                   int (*progress)(void *ctx, long long done, long long total), void *ctx);

/* The User-Agent every request sends, e.g. "MyApp/1.2 ( https://github.com/me/MyApp )": some services,
 * MusicBrainz among them, ask for the app's name and a contact. NULL or "" goes back to
 * "libwiiuupdate/1.0". */
void WIIUUPDATE_SetUserAgent(const char *user_agent);


/* Compare two version strings numerically ("v1.10" > "1.9.2"). Leading text
 * before the first digit is skipped. Returns <0, 0 or >0. */
int WIIUUPDATE_CompareVersions(const char *a, const char *b);

/* Console helper for text apps on libwhb's log console (the app must have
 * called WHBLogConsoleInit): prints "Checking for updates..." and redraws the
 * console while it waits. buttons_down returns VPAD_BUTTON_* bits pressed this
 * frame (map other controllers onto them); pass NULL to have the library read
 * the GamePad itself. B skips the check. When an update is available it offers
 * "A: update now, B: later" (later is picked after 20 seconds). Returns
 * WIIUUPDATE_UPDATED once a new version was installed and the user pressed A;
 * the app should then exit. Returns WIIUUPDATE_CANCELLED when skipped, timed
 * out, or when the quit check fires. */
wiiuupdate_state WIIUUPDATE_CheckConsole(const char *owner, const char *repo, const char *current_version,
                                         uint32_t (*buttons_down)(void));

/* Crash reports. WIIUUPDATE_CrashInit hooks the CPU exceptions (DSI, ISI, alignment, program, floating point): the
 * hook saves a small record on the SD card (registers and call-stack addresses, no files or names), then lets the
 * OS show its own error. `path` is where the record goes (NULL: crash.bin next to the app). Nothing is sent from the
 * crash. At the next start ask the user; only a yes sends it to the Sentry project of `dsn`
 * (https://KEY@HOST/PROJECT, a send-only key).
 *
 *     WIIUUPDATE_CrashInit("MyApp", APP_VERSION, CRASH_DSN, NULL);
 *
 * Apps that draw WIIUUPDATE_Popup need nothing more: it asks first (A sends, B drops the record), sends on a thread
 * of its own and shows the result. Console apps (libwhb's log console) call WIIUUPDATE_CrashConsole(buttons) once;
 * apps with their own screens use CrashPending / CrashSend / CrashDiscard. CrashSend blocks for a few seconds and
 * returns the HTTP status (2xx: sent), 0 when there was no record and -1 with no reply. */
int WIIUUPDATE_CrashInit(const char *app, const char *version, const char *dsn, const char *path);
void WIIUUPDATE_CrashStop(void);
int WIIUUPDATE_CrashPending(void);
void WIIUUPDATE_CrashDiscard(void);
int WIIUUPDATE_CrashSend(void);
int WIIUUPDATE_CrashConsole(uint32_t (*buttons_down)(void));

#ifdef __cplusplus
}
#endif

#endif
