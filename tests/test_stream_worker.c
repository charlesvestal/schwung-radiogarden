/*
 * The DSP plugin against a fake ffmpeg (tests/fake_ffmpeg.c): what reaches
 * the process, what it inherits, and that stations switch, end and tear down
 * without leaving a process or a thread behind.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define LOG_PATH "/dev/null"
#include "../src/dsp/radio_stream_plugin.c"

static const char *g_dir;
static plugin_api_v2_t *api;

static void sleep_ms(int ms) {
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

static int count_tasks(void) {
    DIR *d = opendir("/proc/self/task");
    struct dirent *e;
    int n = 0;
    while (d && (e = readdir(d))) if (e->d_name[0] != '.') n++;
    if (d) closedir(d);
    return n;
}

/* A joined thread can stay listed in /proc for a moment after pthread_join
 * returns, so give the count time to settle. */
static int tasks_reach(int want) {
    int i;
    for (i = 0; i < 200 && count_tasks() != want; i++) sleep_ms(5);
    return count_tasks() == want;
}

static char *read_log(void) {
    char path[512];
    static char buf[65536];
    FILE *f;
    size_t n;
    snprintf(path, sizeof(path), "%s/spawn.log", g_dir);
    f = fopen(path, "r");
    if (!f) { buf[0] = '\0'; return buf; }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

static void clear_log(void) {
    char path[512];
    snprintf(path, sizeof(path), "%s/spawn.log", g_dir);
    unlink(path);
}

/* The pid of the n-th spawn (0-based), from the log. */
static pid_t spawned_pid(int n) {
    char *p = read_log();
    while ((p = strstr(p, "pid ")) != NULL) {
        if (n-- == 0) return (pid_t)atoi(p + 4);
        p += 4;
    }
    return -1;
}

static int spawns(void) {
    int n = 0;
    char *p = read_log();
    while ((p = strstr(p, "\nend\n")) != NULL) { n++; p += 5; }
    return n;
}

static void status(void *inst, char *buf) {
    api->get_param(inst, "stream_status", buf, 64);
}

/* Render blocks as the callback would until a non-silent one arrives;
 * returns its first sample, or -1. */
static int first_audio(void *inst, int timeout_ms) {
    int16_t out[256];
    int t, i;
    for (t = 0; t < timeout_ms; t += 3) {
        api->render_block(inst, out, 128);
        for (i = 0; i < 256; i++) if (out[i]) return out[i];
        sleep_ms(3);
    }
    return -1;
}

static int gone(pid_t pid) {
    return kill(pid, 0) != 0 && errno == ESRCH;
}

int main(int argc, char **argv) {
    char st[64];
    void *inst;
    int tasks0, s;
    pid_t p0, p1;
    char *log;

    setvbuf(stdout, NULL, _IONBF, 0);
    assert(argc == 2);
    g_dir = argv[1];   /* holds bin/ffmpeg = fake_ffmpeg */
    api = move_plugin_init_v2(NULL);
    /* Baseline after one round trip, so threads a sanitizer starts lazily
     * are already counted. */
    api->destroy_instance(api->create_instance(g_dir, NULL));
    sleep_ms(200);
    tasks0 = count_tasks();

    inst = api->create_instance(g_dir, NULL);
    assert(inst);
    assert(tasks_reach(tasks0 + 1));
    status(inst, st);
    assert(strcmp(st, "stopped") == 0);

    /* Shell metacharacters never reach a process. */
    clear_log();
    api->set_param(inst, "stream_url", "https://x/$(touch pwned)");
    sleep_ms(100);
    assert(spawns() == 0);
    status(inst, st);
    assert(strcmp(st, "stopped") == 0);
    api->set_param(inst, "stream_url", "file:///etc/passwd");
    sleep_ms(100);
    assert(spawns() == 0);
    puts("PASS: rejected URLs start nothing");

    /* A station plays, through argv, with nothing of ours inherited. */
    api->set_param(inst, "stream_url", "https://radio.example/a");
    s = first_audio(inst, 3000);
    assert(s == 'a' * 100);
    status(inst, st);
    assert(strcmp(st, "streaming") == 0);
    log = read_log();
    assert(strstr(log, "\narg -i\narg https://radio.example/a\n"));
    assert(strstr(log, "\narg -protocol_whitelist\narg " FF_PROTOCOLS "\n"));
    assert(strstr(log, "\narg -format_whitelist\narg " FF_FORMATS "\n"));
    assert(strstr(log, "\narg -codec_whitelist\narg " FF_CODECS "\n"));
    assert(!strstr(log, "arg sh\n") && !strstr(log, "arg -lc\n"));
    assert(strstr(log, "\nsched 0\n"));                      /* SCHED_OTHER */
    if (sysconf(_SC_NPROCESSORS_ONLN) > AUDIO_CPU) assert(strstr(log, "\ncpu3 0\n"));
    assert(strstr(log, "\nfd 0\n") && strstr(log, "\nfd 1\n") && strstr(log, "\nfd 2\n"));
    {
        int fd;
        char want[16];
        for (fd = 3; fd < 64; fd++) {
            snprintf(want, sizeof(want), "\nfd %d\n", fd);
            assert(!strstr(log, want));
        }
    }
    p0 = spawned_pid(0);
    assert(p0 > 0);
    puts("PASS: ffmpeg gets argv, SCHED_OTHER, no CPU 3, only fds 0-2");

    /* Switching station kills the old one and plays only the new one's audio. */
    api->set_param(inst, "stream_url", "https://radio.example/b");
    sleep_ms(50);
    s = first_audio(inst, 3000);
    assert(s == 'b' * 100);
    {
        int16_t out[256];
        int k, i;
        for (k = 0; k < 50; k++) {
            api->render_block(inst, out, 128);
            for (i = 0; i < 256; i++)
                assert(out[i] == 0 || (out[i] >= 'b' * 100 && out[i] < 'b' * 100 + 64));
        }
    }
    assert(gone(p0));
    p1 = spawned_pid(1);
    assert(p1 > 0 && !gone(p1));
    puts("PASS: switching station kills the old ffmpeg and flushes its audio");

    /* Stop kills it. */
    api->set_param(inst, "stop", "1");
    sleep_ms(400);
    assert(gone(p1));
    status(inst, st);
    assert(strcmp(st, "stopped") == 0);
    puts("PASS: stop kills ffmpeg");

    /* A stream that ends reports eof and error text. */
    clear_log();
    api->set_param(inst, "stream_url", "https://radio.example/end");
    {
        int t;
        int16_t out[256];
        for (t = 0; t < 5000; t += 3) {
            api->render_block(inst, out, 128);
            status(inst, st);
            if (strcmp(st, "eof") == 0) break;
            sleep_ms(3);
        }
        assert(strcmp(st, "eof") == 0);
        assert(api->get_error(inst, st, sizeof(st)) > 0 && strcmp(st, "stream ended") == 0);
        assert(gone(spawned_pid(0)));
    }
    puts("PASS: an ended stream reports eof and is reaped");

    /* Destroy while streaming: returns, reaps ffmpeg, joins the worker. */
    clear_log();
    api->set_param(inst, "stream_url", "https://radio.example/c");
    assert(first_audio(inst, 3000) == 'c' * 100);
    p0 = spawned_pid(0);
    {
        uint64_t t0 = now_ms();
        api->destroy_instance(inst);
        assert(now_ms() - t0 < 1000);
    }
    assert(gone(p0));
    assert(tasks_reach(tasks0));
    puts("PASS: destroy reaps ffmpeg and joins the worker");

    /* Many quick switches: one ffmpeg at the end, the last one asked for. */
    inst = api->create_instance(g_dir, NULL);
    clear_log();
    {
        int k;
        for (k = 0; k < 20; k++)
            api->set_param(inst, "stream_url", k & 1 ? "https://radio.example/d" : "https://radio.example/e");
        api->set_param(inst, "stream_url", "https://radio.example/f");
        assert(first_audio(inst, 3000) == 'f' * 100);
        sleep_ms(100);
        {
            int alive = 0, i;
            for (i = 0; i < spawns(); i++) if (!gone(spawned_pid(i))) alive++;
            assert(alive == 1);
        }
    }
    api->destroy_instance(inst);
    assert(tasks_reach(tasks0));
    puts("PASS: a burst of station changes leaves exactly one ffmpeg");
    return 0;
}
