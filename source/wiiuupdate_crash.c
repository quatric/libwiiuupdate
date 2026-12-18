/* Crash reports for the Wii U: an exception callback saves a small record on the SD card (registers and
 * call-stack addresses); at the next start the app asks the user, and only a yes sends it to Sentry. */
#include <coreinit/context.h>
#include <coreinit/exception.h>
#include <coreinit/fastmutex.h>
#include <coreinit/debug.h>
#include <malloc.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "wiiuupdate_internal.h"

#define BUTTON_A      0x8000 /* VPAD_BUTTON_A, WPAD-less: the popup logic passes the GamePad's bits */
#define BUTTON_B      0x4000
#define RECOVER_STACK (32 * 1024)

static wiiuupdate_crash_record rec; /* static: the callback cannot allocate */
static char crash_path[320], crash_dsn[160];
static uint8_t recover_stack[RECOVER_STACK] __attribute__((aligned(16)));
static OSExceptionCallbackFn prev_cb[16];
static const OSExceptionType hooked[] = {OS_EXCEPTION_TYPE_DSI, OS_EXCEPTION_TYPE_ISI, OS_EXCEPTION_TYPE_ALIGNMENT,
                                         OS_EXCEPTION_TYPE_PROGRAM, OS_EXCEPTION_TYPE_FLOATING_POINT};

enum { CP_UNCHECKED, CP_ASK, CP_SENDING, CP_SENT, CP_FAILED, CP_REFUSED, CP_DONE };
static int cp_state;
static int crash_popup(uint32_t down, void *vp);

/* Code and data of an app: the RPX at 0x01000000 up, the app's heap and stack above 0x10000000. */
static int sane(uint32_t p)
{
    return (p & 3) == 0 && p >= 0x01000000u && p < 0x50000000u;
}

static void fill_record(unsigned exid, const OSContext *ctx)
{
    rec.exid = exid;
    rec.pc = ctx->srr0;
    rec.lr = ctx->lr;
    rec.msr = ctx->srr1;
    rec.cr = ctx->cr;
    rec.ctr = ctx->ctr;
    rec.xer = ctx->xer;
    rec.dar = ctx->dar;
    rec.dsisr = ctx->dsisr;
    memcpy(rec.gpr, ctx->gpr, sizeof rec.gpr);

    /* EABI: 0(sp) is the caller's frame and 4(caller's frame) holds the LR this function saved. A leaf has no
     * frame yet, so LR is its first return address. */
    rec.nframes = 0;
    rec.frames[rec.nframes++] = rec.pc;
    if (sane(rec.lr)) rec.frames[rec.nframes++] = rec.lr;
    uint32_t sp = ctx->gpr[1];
    while (rec.nframes < WIIUUPDATE_CRASH_FRAMES && sane(sp)) {
        uint32_t fp = *(uint32_t *)sp;
        if (!sane(fp) || fp <= sp) break;
        uint32_t ret = ((uint32_t *)fp)[1];
        if (sane(ret)) rec.frames[rec.nframes++] = ret;
        sp = fp;
    }
    rec.magic = WIIUUPDATE_CRASH_MAGIC;
    rec.size = sizeof rec;
    rec.check = wiiuupdate_crash_check(&rec);
}

/* The callback runs in the exception; file access (the FS goes through IPC) is not safe there. So it saves the
 * registers, points the context at this function on a stack of its own and returns TRUE: the thread resumes in
 * ordinary code, writes the file, then lets the OS show its own error. */
static void recover(void)
{
    FILE *f = fopen(crash_path, "wb");
    if (f) {
        fwrite(&rec, sizeof rec, 1, f);
        fclose(f);
    }
    OSFatal("The app crashed. A crash report was saved; restart the app and it will ask whether to send it.");
    for (;;)
        usleep(100000);
}

#define MAKE_CB(n, type)                                                                                               \
    static BOOL cb_##n(OSContext *ctx)                                                                                 \
    {                                                                                                                  \
        static volatile int busy;                                                                                      \
        if (busy) return prev_cb[type] ? prev_cb[type](ctx) : FALSE;                                                   \
        busy = 1;                                                                                                      \
        fill_record(type, ctx);                                                                                        \
        ctx->srr0 = (uint32_t)recover;                                                                                 \
        ctx->gpr[1] = (uint32_t)(recover_stack + RECOVER_STACK - 32);                                                  \
        ctx->lr = 0;                                                                                                   \
        return TRUE;                                                                                                   \
    }
MAKE_CB(dsi, OS_EXCEPTION_TYPE_DSI)
MAKE_CB(isi, OS_EXCEPTION_TYPE_ISI)
MAKE_CB(align, OS_EXCEPTION_TYPE_ALIGNMENT)
MAKE_CB(program, OS_EXCEPTION_TYPE_PROGRAM)
MAKE_CB(fpu, OS_EXCEPTION_TYPE_FLOATING_POINT)

static OSExceptionCallbackFn const callbacks[] = {cb_dsi, cb_isi, cb_align, cb_program, cb_fpu};

int WIIUUPDATE_CrashInit(const char *app, const char *version, const char *dsn, const char *path)
{
    char url[320];
    if (!app || !version || wiiuupdate_crash_url(dsn, url, sizeof url) < 0) return -1;
    if (path && path[0]) {
        snprintf(crash_path, sizeof crash_path, "%s", path);
    } else {
        /* next to the app: .../MyApp/MyApp.rpx -> .../MyApp/crash.bin */
        const char *f = wiiuupdate_app_file();
        const char *slash = strrchr(f, '/');
        if (!slash) return -1;
        snprintf(crash_path, sizeof crash_path, "%.*s/crash.bin", (int)(slash - f), f);
    }
    snprintf(crash_dsn, sizeof crash_dsn, "%s", dsn);

    memset(&rec, 0, sizeof rec);
    snprintf(rec.app, sizeof rec.app, "%s", app);
    snprintf(rec.version, sizeof rec.version, "%s", version);
    wiiuupdate_crash_popup = crash_popup; /* the Popup prompt (a no-op for apps that do not draw it) */
    cp_state = CP_UNCHECKED;

    for (size_t i = 0; i < sizeof hooked / sizeof *hooked; i++) {
        OSExceptionCallbackFn old =
            OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, hooked[i], callbacks[i]);
        if (old && old != callbacks[i]) prev_cb[hooked[i]] = old;
    }
    return 0;
}

void WIIUUPDATE_CrashStop(void)
{
    for (size_t i = 0; i < sizeof hooked / sizeof *hooked; i++)
        OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, hooked[i], prev_cb[hooked[i]]);
    wiiuupdate_crash_popup = NULL;
}

/* Reads the saved record; 1 when there is a whole one. A damaged file is removed. */
static int load(wiiuupdate_crash_record *out)
{
    if (!crash_path[0]) return 0;
    FILE *f = fopen(crash_path, "rb");
    if (!f) return 0;
    size_t got = fread(out, 1, sizeof *out, f);
    fclose(f);
    if (got == sizeof *out && wiiuupdate_crash_valid(out)) return 1;
    unlink(crash_path);
    return 0;
}

int WIIUUPDATE_CrashPending(void)
{
    static wiiuupdate_crash_record tmp;
    return load(&tmp);
}

void WIIUUPDATE_CrashDiscard(void)
{
    if (crash_path[0]) unlink(crash_path);
}

int WIIUUPDATE_CrashSend(void)
{
    static wiiuupdate_crash_record saved;
    static volatile int no_cancel;
    if (!load(&saved)) return 0;

    char url[320];
    if (wiiuupdate_crash_url(crash_dsn, url, sizeof url) < 0) return -1;
    char *body = malloc(8192);
    if (!body) return -1;
    int len = wiiuupdate_crash_envelope(&saved, body, 8192);
    if (len < 0) {
        free(body);
        unlink(crash_path);
        return -1;
    }
    int status = 0;
    if (wiiuupdate_sys_net_up(&no_cancel) == 0)
        status = wiiuupdate_http_post(url, "application/x-sentry-envelope", body, (size_t)len, &no_cancel);
    wiiuupdate_sys_net_down();
    free(body);
    /* Sent, or refused for good (a wrong DSN or a bad event will not get better): drop it. No reply, a busy server
     * (429) or a server error: keep it for the next run. */
    if ((status >= 200 && status < 300) || (status >= 400 && status < 500 && status != 429)) unlink(crash_path);
    return status ? status : -1;
}

/* ── The prompts ────────────────────────────────────────────────────────── */

static volatile int send_running, send_status;

static void *send_thread(void *arg)
{
    (void)arg;
    send_status = WIIUUPDATE_CrashSend();
    send_running = 0;
    return NULL;
}

static int crash_popup(uint32_t down, void *vp)
{
    wiiuupdate_popup *p = vp;
    int a = (down & BUTTON_A) != 0, b = (down & BUTTON_B) != 0;

    if (cp_state == CP_UNCHECKED) cp_state = WIIUUPDATE_CrashPending() ? CP_ASK : CP_DONE;
    if (cp_state == CP_DONE) return 0;

    if (cp_state == CP_ASK) {
        if (a) {
            send_running = 1;
            if (wiiuupdate_sys_thread(send_thread) == 0) {
                cp_state = CP_SENDING;
            } else {
                send_running = 0;
                cp_state = CP_FAILED;
            }
        } else if (b) {
            WIIUUPDATE_CrashDiscard();
            cp_state = CP_DONE;
            return 0;
        }
    } else if (cp_state == CP_SENDING) {
        if (!send_running) {
            int st = send_status;
            cp_state =
                (st >= 200 && st < 300) ? CP_SENT : (st >= 400 && st < 500 && st != 429 ? CP_REFUSED : CP_FAILED);
        }
    } else if (a || b) {
        cp_state = CP_DONE;
        return 0;
    }

    p->progress = -1;
    p->detail = "";
    p->title = "Crash report";
    switch (cp_state) {
    case CP_ASK:
        snprintf(p->text, sizeof p->text, "%s crashed last time. Send a report to help fix it?", rec.app);
        p->detail = "It has the error, the call stack and your IP address. No files or names.";
        p->hint = "A: Send    B: Don't send";
        break;
    case CP_SENDING:
        snprintf(p->text, sizeof p->text, "Sending...");
        p->hint = "";
        break;
    case CP_SENT:
        snprintf(p->text, sizeof p->text, "Sent. Thank you.");
        p->hint = "Press A to continue";
        break;
    case CP_REFUSED:
        snprintf(p->text, sizeof p->text, "The report was refused, so it was dropped.");
        p->hint = "Press A to continue";
        break;
    default:
        snprintf(p->text, sizeof p->text, "Could not send it. You will be asked again next start.");
        p->hint = "Press A to continue";
        break;
    }
    return 1;
}
