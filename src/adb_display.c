/* Android display monitoring, based on wm size and dumpsys input formats.
 * Platform subprocess code is isolated below; never blocks the Deskflow loop.
 * SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "adb_display.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

#define OUTPUT_MAX (256 * 1024)
#define QUERY_TIMEOUT_MS 3000
#define QUERY_INTERVAL_MS 1000
#define API_QUERY_TIMEOUT_MS 3000

static bool dimensions(const char *p, int *w, int *h)
{
    char *end;
    while (isspace((unsigned char)*p)) ++p;
    if (!isdigit((unsigned char)*p)) return false;
    long x = strtol(p, &end, 10);
    if (*end++ != 'x' || !isdigit((unsigned char)*end)) return false;
    long y = strtol(end, &end, 10);
    if (x < 1 || x > 32767 || y < 1 || y > 32767 ||
        (*end && !isspace((unsigned char)*end))) return false;
    *w = (int)x; *h = (int)y;
    return true;
}

/* Read a numeric field only within one line (external displays cannot supply
 * the primary display's orientation). Reject partial/invalid numeric tokens. */
static int field(const char *line, const char *name)
{
    const char *p = strstr(line, name), *eol = strchr(line, '\n');
    if (!p || (eol && p >= eol)) return -1;
    p += strlen(name);
    while (*p == ' ' || *p == '=' || *p == ':') ++p;
    if (*p < '0' || *p > '9') return -1;
    char *end;
    long value = strtol(p, &end, 10);
    return value >= 0 && value <= 32767 && !isalnum((unsigned char)*end) ? (int)value : -1;
}

static bool parse_api_value(const char *text, int *api);

bool otg_display_parse(const char *text, struct otg_display_sample *sample)
{
    int w = 0, h = 0, ow = 0, oh = 0, rotation = -1, sdk = -1;
    int pointer_speed = 0;
    double cursor_scale = 1.0;
    bool in_pointer_device = false;
    for (const char *line = text; *line;) {
        const char *p = line;
        if (!strncmp(p, "OTG_SDK:", 8)) sdk = field(p, "OTG_SDK");
        if (!strncmp(p, "OTG_POINTER_SPEED:", 18)) {
            char *end = NULL;
            const long parsed = strtol(p + 18, &end, 10);
            if (end != p + 18 && parsed >= -7 && parsed <= 7)
                pointer_speed = (int)parsed;
        }
        while (*p == ' ' || *p == '\t') ++p;
        if (!strncmp(p, "Device ", 7))
            in_pointer_device = strstr(p, ": Deskflow UHID pointer") != NULL;
        if (in_pointer_device) {
            const char *scale = strstr(p, "XScale:");
            if (scale) {
                char *end = NULL;
                const double parsed = strtod(scale + 7, &end);
                if (end != scale + 7 && parsed > 0.0) cursor_scale = parsed;
            }
        }
        if (!strncmp(p, "Physical size:", 14)) (void)dimensions(p + 14, &w, &h);
        if (!strncmp(p, "Override size:", 14)) (void)dimensions(p + 14, &ow, &oh);
        if (!strncmp(p, "SurfaceOrientation:", 19)) rotation = field(p, "SurfaceOrientation");
        if (!strncmp(p, "Viewport", 8) && field(p, "displayId") == 0) {
            int r = field(p, "orientation");
            if (r >= 0 && r <= 3) rotation = r;
        }
        line = strchr(line, '\n');
        if (!line) break;
        ++line;
    }
    if (ow && oh) { w = ow; h = oh; }
    if (!w || !h || rotation < 0 || rotation > 3) return false;
    *sample = (struct otg_display_sample){w, h, rotation, sdk, pointer_speed, cursor_scale};
    return true;
}

static bool parse_bool_field(const char *text, const char *name, bool *value)
{
    const char *p = text;
    const size_t name_len = strlen(name);
    while ((p = strstr(p, name)) != NULL) {
        const char *eol = strchr(p, '\n');
        if (!eol) eol = p + strlen(p);
        const char *separator = memchr(p + name_len, '=', (size_t)(eol - (p + name_len)));
        if (!separator)
            separator = memchr(p + name_len, ':', (size_t)(eol - (p + name_len)));
        if (separator) {
            const char *v = separator + 1;
            while (v < eol && isspace((unsigned char)*v)) ++v;
            if ((size_t)(eol - v) >= 4 && !strncmp(v, "true", 4)) {
                *value = true;
                return true;
            }
            if ((size_t)(eol - v) >= 5 && !strncmp(v, "false", 5)) {
                *value = false;
                return true;
            }
        }
        p = eol;
    }
    return false;
}

static bool parse_lock_state(const char *text, bool *locked)
{
    bool found = false, result = false, value;
    const char *fields[] = {"mKeyguardShowing", "mShowingLockscreen",
                            "isStatusBarKeyguard", "mDreamingLockscreen",
                            "showingLockscreen", "keyguardShowing",
                            "mStatusBarKeyguard", "mIsShowing"};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        if (parse_bool_field(text, fields[i], &value)) {
            found = true;
            result |= value;
        }
    }
    if (found) *locked = result;
    return found;
}

static bool parse_companion_lock_state(const char *text, bool *locked)
{
    if (strstr(text, "data=\"locked\"") || strstr(text, "data=locked")) {
        *locked = true;
        return true;
    }
    if (strstr(text, "data=\"unlocked\"") || strstr(text, "data=unlocked")) {
        *locked = false;
        return true;
    }
    return false;
}

struct otg_display_monitor {
    char *adb, *serial;
    int initial_w, initial_h, base_w, base_h, reference_w, reference_h;
    struct otg_display_sample candidate;
    struct otg_display_size published;
    bool have_candidate, have_published, overflow;
    bool lock_pending, lock_result_ready, lock_valid, locked, prefer_companion;
    uint64_t deadline, next_query;
    size_t used;
    char output[OUTPUT_MAX + 1];
#ifdef _WIN32
    HANDLE process, reader;
#else
    pid_t pid;
    int reader;
#endif
};

static uint64_t now_ms(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
#endif
}

static bool running(struct otg_display_monitor *m)
{
#ifdef _WIN32
    return m->process != NULL;
#else
    return m->pid > 0;
#endif
}

static void cancel_query(struct otg_display_monitor *m)
{
#ifdef _WIN32
    if (m->process) {
        if (WaitForSingleObject(m->process, 0) == WAIT_TIMEOUT) TerminateProcess(m->process, 1);
        CloseHandle(m->process); m->process = NULL;
    }
    if (m->reader) { CloseHandle(m->reader); m->reader = NULL; }
#else
    if (m->pid > 0) {
        (void)kill(m->pid, SIGKILL);
        while (waitpid(m->pid, NULL, 0) < 0 && errno == EINTR) {}
        m->pid = 0;
    }
    if (m->reader >= 0) { close(m->reader); m->reader = -1; }
#endif
}

#ifdef _WIN32
/* Quote UTF-8 argv using the Windows CRT backslash/quote rules. */
static char *quote_arg(char *out, const char *arg)
{
    *out++ = '"';
    while (*arg) {
        size_t slashes = 0;
        while (*arg == '\\') { ++slashes; ++arg; }
        size_t count = (*arg == '"' || !*arg) ? slashes * 2 : slashes;
        while (count--) *out++ = '\\';
        if (*arg == '"') *out++ = '\\';
        if (*arg) *out++ = *arg++;
    }
    *out++ = '"'; *out = 0;
    return out;
}
#endif

static bool parse_api_value(const char *text, int *api)
{
    while (isspace((unsigned char)*text)) ++text;
    if (!isdigit((unsigned char)*text)) return false;
    char *end;
    long value = strtol(text, &end, 10);
    while (isspace((unsigned char)*end)) ++end;
    if (*end || value < 1 || value > 32767) return false;
    *api = (int)value;
    return true;
}

bool otg_android_query_api(const char *adb, const char *serial, int *api)
{
    if (!adb || !*adb || !serial || !*serial || !api) return false;
    char output[128] = {0};
    size_t used = 0;
#ifdef _WIN32
    SECURITY_ATTRIBUTES security = {sizeof(security), NULL, TRUE};
    HANDLE reader = NULL, writer = NULL, null_file = INVALID_HANDLE_VALUE;
    STARTUPINFOW startup = {0};
    PROCESS_INFORMATION process = {0};
    const size_t adb_length = strlen(adb);
    const size_t serial_length = strlen(serial);
    if (adb_length > SIZE_MAX - serial_length) return false;
    const size_t argument_length = adb_length + serial_length;
    if (argument_length > (SIZE_MAX - 128) / 2) return false;
    char *command = malloc(2 * argument_length + 128);
    if (!command) return false;
    char *end = quote_arg(command, adb);
    memcpy(end, " -s ", 4); end += 4;
    end = quote_arg(end, serial);
    const char *suffix = " shell getprop ro.build.version.sdk";
    const size_t suffix_size = strlen(suffix);
    memcpy(end, suffix, suffix_size + 1);
    int wide_length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                          command, -1, NULL, 0);
    wchar_t *wide = NULL;
    bool success = false;
    if (!wide_length) goto windows_done;
    wide = malloc((size_t)wide_length * sizeof(*wide));
    if (!wide || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                      command, -1, wide, wide_length)) goto windows_done;
    if (!CreatePipe(&reader, &writer, &security, 0) ||
        !SetHandleInformation(reader, HANDLE_FLAG_INHERIT, 0)) goto windows_done;
    null_file = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, &security,
                            OPEN_EXISTING, 0, NULL);
    if (null_file == INVALID_HANDLE_VALUE) goto windows_done;
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = startup.hStdError = null_file;
    startup.hStdOutput = writer;
    if (!CreateProcessW(NULL, wide, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL,
                        NULL, &startup, &process)) goto windows_done;
    CloseHandle(writer); writer = NULL;
    CloseHandle(null_file); null_file = INVALID_HANDLE_VALUE;
    const ULONGLONG deadline = GetTickCount64() + API_QUERY_TIMEOUT_MS;
    for (;;) {
        DWORD available = 0;
        if (PeekNamedPipe(reader, NULL, 0, NULL, &available, NULL) && available) {
            DWORD count = 0;
            const DWORD capacity = (DWORD)(sizeof(output) - 1 - used);
            if (capacity && ReadFile(reader, output + used,
                                     available < capacity ? available : capacity,
                                     &count, NULL) && count) {
                used += count;
                output[used] = 0;
            }
        }
        if (WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0) {
            DWORD count = 0;
            const DWORD capacity = (DWORD)(sizeof(output) - 1 - used);
            if (capacity) ReadFile(reader, output + used, capacity, &count, NULL);
            if (count) { used += count; output[used] = 0; }
            DWORD exit_code = 1;
            success = GetExitCodeProcess(process.hProcess, &exit_code) && exit_code == 0;
            break;
        }
        if (GetTickCount64() >= deadline) {
            TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, 1000);
            break;
        }
        Sleep(10);
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
windows_done:
    if (writer) CloseHandle(writer);
    if (null_file != INVALID_HANDLE_VALUE) CloseHandle(null_file);
    if (reader) CloseHandle(reader);
    free(wide);
    free(command);
    return success && parse_api_value(output, api);
#else
    int output_pipe[2];
    if (pipe(output_pipe)) return false;
    if (fcntl(output_pipe[0], F_SETFL, O_NONBLOCK) < 0) {
        close(output_pipe[0]); close(output_pipe[1]); return false;
    }
    const pid_t pid = fork();
    if (pid == 0) {
        int null_file = open("/dev/null", O_RDWR);
        if (null_file < 0 || dup2(output_pipe[1], STDOUT_FILENO) < 0 ||
            dup2(null_file, STDIN_FILENO) < 0 || dup2(null_file, STDERR_FILENO) < 0) _exit(127);
        close(output_pipe[0]); close(output_pipe[1]);
        if (null_file > STDERR_FILENO) close(null_file);
        execlp(adb, adb, "-s", serial, "shell", "getprop",
               "ro.build.version.sdk", (char *)NULL);
        _exit(127);
    }
    close(output_pipe[1]);
    if (pid < 0) { close(output_pipe[0]); return false; }
    bool success = false;
    int status = 0;
    const uint64_t deadline = now_ms() + API_QUERY_TIMEOUT_MS;
    for (;;) {
        ssize_t count;
        do { count = read(output_pipe[0], output + used, sizeof(output) - 1 - used); }
        while (count < 0 && errno == EINTR);
        if (count > 0) used += (size_t)count;
        const pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) { success = WIFEXITED(status) && WEXITSTATUS(status) == 0; break; }
        if (result < 0 && errno != EINTR) break;
        if (now_ms() >= deadline) {
            (void)kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            break;
        }
        struct pollfd waiter = {output_pipe[0], POLLIN, 0};
        (void)poll(&waiter, 1, 10);
    }
    for (;;) {
        const ssize_t count = read(output_pipe[0], output + used, sizeof(output) - 1 - used);
        if (count <= 0) break;
        used += (size_t)count;
    }
    close(output_pipe[0]);
    output[used] = 0;
    return success && parse_api_value(output, api);
#endif
}

static bool start_query(struct otg_display_monitor *m)
{
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE writer = NULL, null_file = INVALID_HANDLE_VALUE;
    STARTUPINFOW si = {0}; PROCESS_INFORMATION pi = {0};
    bool ok = false;
    size_t capacity = 2 * (strlen(m->adb) + strlen(m->serial)) + 256;
    char *command = malloc(capacity);
    wchar_t *wide = NULL;
    if (!command) return false;
    char *p = quote_arg(command, m->adb);
    memcpy(p, " -s ", 4); p = quote_arg(p + 4, m->serial);
    strcpy(p, m->prefer_companion
        ? " shell \"echo OTG_SDK:$(getprop ro.build.version.sdk); echo OTG_POINTER_SPEED:$(settings get system pointer_speed); am broadcast --user current -a com.github.gh6497.deskflowotg.LOCK_STATE -n com.github.gh6497.deskflowotg/.LockStateReceiver; wm size; dumpsys input; dumpsys window policy\""
        : " shell \"echo OTG_SDK:$(getprop ro.build.version.sdk); echo OTG_POINTER_SPEED:$(settings get system pointer_speed); wm size; dumpsys input; dumpsys window policy\"");
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command, -1, NULL, 0);
    if (!count) goto done;
    wide = malloc((size_t)count * sizeof(*wide));
    if (!wide || !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, command, -1, wide, count)) goto done;
    if (!CreatePipe(&m->reader, &writer, &sa, 0) ||
        !SetHandleInformation(m->reader, HANDLE_FLAG_INHERIT, 0)) goto done;
    null_file = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    if (null_file == INVALID_HANDLE_VALUE) goto done;
    si.cb = sizeof(si); si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = si.hStdError = null_file; si.hStdOutput = writer;
    if (!CreateProcessW(NULL, wide, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) goto done;
    m->process = pi.hProcess; CloseHandle(pi.hThread); ok = true;
done:
    if (writer) CloseHandle(writer);
    if (null_file != INVALID_HANDLE_VALUE) CloseHandle(null_file);
    free(command); free(wide);
    if (!ok) cancel_query(m);
    return ok;
#else
    int output[2];
    if (pipe(output)) return false;
    if (fcntl(output[0], F_SETFL, O_NONBLOCK) < 0 ||
        fcntl(output[0], F_SETFD, FD_CLOEXEC) < 0 || fcntl(output[1], F_SETFD, FD_CLOEXEC) < 0) {
        close(output[0]); close(output[1]); return false;
    }
    pid_t pid = fork();
    if (pid == 0) {
        int null_file = open("/dev/null", O_RDWR);
        if (null_file < 0 || dup2(output[1], STDOUT_FILENO) < 0 ||
            dup2(null_file, STDIN_FILENO) < 0 || dup2(null_file, STDERR_FILENO) < 0) _exit(127);
        close(output[0]); close(output[1]);
        if (null_file > STDERR_FILENO) close(null_file);
        const char *command = m->prefer_companion
            ? "echo OTG_SDK:$(getprop ro.build.version.sdk); echo OTG_POINTER_SPEED:$(settings get system pointer_speed); am broadcast --user current -a com.github.gh6497.deskflowotg.LOCK_STATE -n com.github.gh6497.deskflowotg/.LockStateReceiver; wm size; dumpsys input; dumpsys window policy"
            : "echo OTG_SDK:$(getprop ro.build.version.sdk); echo OTG_POINTER_SPEED:$(settings get system pointer_speed); wm size; dumpsys input; dumpsys window policy";
        execlp(m->adb, m->adb, "-s", m->serial, "shell", command, (char *)NULL);
        _exit(127);
    }
    close(output[1]);
    if (pid < 0) { close(output[0]); return false; }
    m->pid = pid; m->reader = output[0];
    return true;
#endif
}

/* Drain while the child runs: dumpsys output can exceed a pipe's capacity.
 * The total read per tick is bounded even for a broken/malicious command. */
static void drain_query(struct otg_display_monitor *m)
{
    size_t budget = OUTPUT_MAX;
    char data[4096];
    while (budget) {
        size_t capacity = budget < sizeof(data) ? budget : sizeof(data);
#ifdef _WIN32
        DWORD available = 0, size = 0;
        if (!PeekNamedPipe(m->reader, NULL, 0, NULL, &available, NULL) || !available) break;
        if (!ReadFile(m->reader, data, available < capacity ? available : (DWORD)capacity, &size, NULL) || !size) break;
#else
        ssize_t size = read(m->reader, data, capacity);
        if (size < 0 && errno == EINTR) continue;
        if (size <= 0) break;
#endif
        if ((size_t)size > OUTPUT_MAX - m->used) m->overflow = true;
        else { memcpy(m->output + m->used, data, (size_t)size); m->used += (size_t)size; }
        budget -= (size_t)size;
    }
    m->output[m->used] = 0;
}

/* Two consecutive successful snapshots suppress intermediate rotation states.
 * Infer natural virtual axes from the saved aspect, not the first rotation:
 * a phone that rotated before connection must not become the wrong baseline. */
static bool observe(struct otg_display_monitor *m, const struct otg_display_sample *s,
                    struct otg_display_size *out)
{
    if (!m->have_candidate || s->width != m->candidate.width || s->height != m->candidate.height ||
        s->rotation != m->candidate.rotation || s->android_api != m->candidate.android_api) {
        m->candidate = *s; m->have_candidate = true;
        return false;
    }
    if (!m->reference_w) {
        m->reference_w = s->width; m->reference_h = s->height;
        bool transpose = (m->initial_w > m->initial_h) != (s->width > s->height);
        m->base_w = transpose ? m->initial_h : m->initial_w;
        m->base_h = transpose ? m->initial_w : m->initial_h;
    }
    int vw = (int)(((int64_t)s->width * m->base_w + m->reference_w / 2) / m->reference_w);
    int vh = (int)(((int64_t)s->height * m->base_h + m->reference_h / 2) / m->reference_h);
    if (vw < 1) vw = 1;
    if (vh < 1) vh = 1;
    if (vw > 32767 || vh > 32767) return false;
    struct otg_display_size size = s->rotation % 2
        ? (struct otg_display_size){s->height, s->width, vh, vw, s->rotation,
                                   s->android_api, s->pointer_speed, s->cursor_scale}
        : (struct otg_display_size){s->width, s->height, vw, vh, s->rotation,
                                    s->android_api, s->pointer_speed, s->cursor_scale};
    if (m->have_published && size.width == m->published.width && size.height == m->published.height &&
        size.virtual_width == m->published.virtual_width && size.virtual_height == m->published.virtual_height &&
        size.rotation == m->published.rotation && size.android_api == m->published.android_api &&
        size.pointer_speed == m->published.pointer_speed &&
        size.cursor_scale == m->published.cursor_scale) return false;
    m->published = size; m->have_published = true; *out = size;
    return true;
}

struct otg_display_monitor *otg_display_monitor_create(const char *adb, const char *serial, int w, int h)
{
    if (!adb || !*adb || !serial || !*serial || w < 1 || w > 32767 || h < 1 || h > 32767) return NULL;
    struct otg_display_monitor *m = calloc(1, sizeof(*m));
    if (!m) return NULL;
#ifndef _WIN32
    m->reader = -1;
#endif
    m->adb = malloc(strlen(adb) + 1); m->serial = malloc(strlen(serial) + 1);
    if (!m->adb || !m->serial) { otg_display_monitor_destroy(m); return NULL; }
    strcpy(m->adb, adb); strcpy(m->serial, serial);
    m->initial_w = w; m->initial_h = h;
    return m;
}

bool otg_display_monitor_poll(struct otg_display_monitor *m, struct otg_display_size *out)
{
    if (!m) return false;
    uint64_t now = now_ms();
    if (!running(m)) {
        if (now < m->next_query) return false;
        m->next_query = now + QUERY_INTERVAL_MS;
        m->deadline = now + QUERY_TIMEOUT_MS; m->used = 0; m->overflow = false;
        if (!start_query(m)) m->have_candidate = false;
        return false;
    }
    drain_query(m);
    bool done, ok = false;
#ifdef _WIN32
    done = WaitForSingleObject(m->process, 0) == WAIT_OBJECT_0;
    if (done) { DWORD code; ok = GetExitCodeProcess(m->process, &code) && code == 0; }
#else
    int status = 0;
    pid_t result = waitpid(m->pid, &status, WNOHANG);
    done = result == m->pid || (result < 0 && errno != EINTR);
    if (done) { ok = result > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0; m->pid = 0; }
#endif
    if (!done && now < m->deadline && !m->overflow) return false;
    if (done) drain_query(m);
    cancel_query(m);
    /* Failed/slow ADB must not disconnect HID or create a tight retry loop. */
    m->next_query = now + QUERY_INTERVAL_MS;
    struct otg_display_sample sample;
    bool lock = false;
    bool lock_ok = done && ok && !m->overflow &&
                   (m->prefer_companion ? parse_companion_lock_state(m->output, &lock) : false);
    if (!lock_ok && done && ok && !m->overflow)
        lock_ok = parse_lock_state(m->output, &lock);
    if (m->lock_pending) {
        m->lock_result_ready = true;
        m->lock_valid = lock_ok;
        m->locked = lock;
        m->lock_pending = false;
    }
    if (!done || !ok || m->overflow || !otg_display_parse(m->output, &sample)) {
        m->have_candidate = false;
        return false;
    }
    return observe(m, &sample, out);
}

void otg_display_monitor_request_lock(struct otg_display_monitor *m)
{
    if (!m) return;
    if (running(m)) cancel_query(m);
    m->lock_pending = true;
    m->lock_result_ready = false;
    m->next_query = 0;
}

bool otg_display_monitor_take_lock_state(struct otg_display_monitor *m,
                                         bool *valid, bool *locked)
{
    if (!m || !m->lock_result_ready) return false;
    m->lock_result_ready = false;
    if (valid) *valid = m->lock_valid;
    if (locked) *locked = m->locked;
    return true;
}

void otg_display_monitor_prefer_companion(struct otg_display_monitor *m)
{
    if (m) m->prefer_companion = true;
}

void otg_display_monitor_destroy(struct otg_display_monitor *m)
{
    if (!m) return;
    cancel_query(m); free(m->adb); free(m->serial); free(m);
}
