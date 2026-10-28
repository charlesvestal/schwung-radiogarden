/*
 * Stands in for ffmpeg in test_stream_worker. Records how it was started
 * (argv, open fds, scheduler, CPU mask) next to itself, then writes PCM to
 * stdout: a ramp whose base is the URL's last character, so the test can tell
 * one stream's samples from another's. A URL ending in "end" stops after two
 * seconds of audio; any other keeps the stream open, like a live station.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <limits.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv) {
    char dir[PATH_MAX], path[PATH_MAX + 32];
    const char *url = "";
    FILE *f;
    int i;

    snprintf(dir, sizeof(dir), "%s", argv[0]);
    *strrchr(dir, '/') = '\0';   /* <module>/bin */

    for (i = 1; i + 1 < argc; i++)
        if (strcmp(argv[i], "-i") == 0) url = argv[i + 1];

    snprintf(path, sizeof(path), "%s/../spawn.log", dir);
    f = fopen(path, "a");
    if (f) {
        DIR *d;
        struct dirent *e;
        cpu_set_t set;
        fprintf(f, "pid %d\n", (int)getpid());
        for (i = 0; i < argc; i++) fprintf(f, "arg %s\n", argv[i]);
        fprintf(f, "sched %d\n", sched_getscheduler(0));
        if (sched_getaffinity(0, sizeof(set), &set) == 0)
            fprintf(f, "cpu3 %d\n", CPU_ISSET(3, &set) ? 1 : 0);
        d = opendir("/proc/self/fd");
        while (d && (e = readdir(d))) {
            int fd = atoi(e->d_name);
            if (e->d_name[0] != '.' && fd != dirfd(d) && fd != fileno(f))
                fprintf(f, "fd %d\n", fd);
        }
        if (d) closedir(d);
        fprintf(f, "end\n");
        fclose(f);
    }

    {
        size_t len = strlen(url);
        int base = len ? (unsigned char)url[len - 1] * 100 : 0;
        int ends = len >= 3 && strcmp(url + len - 3, "end") == 0;
        int16_t block[2 * 441];
        long frames = 0;
        for (;;) {
            for (i = 0; i < 2 * 441; i++) block[i] = (int16_t)(base + (i & 63));
            if (fwrite(block, sizeof(block), 1, stdout) != 1) return 0;
            fflush(stdout);
            frames += 441;
            if (ends && frames >= 2 * 44100) return 0;
            if (frames >= 44100) usleep(10000);   /* then roughly real time */
        }
    }
}
