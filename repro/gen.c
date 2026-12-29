// VM only. Creates files with new names at a steady rate: gen <dir> <per-second, 0 = flat out> <seconds> [distinct files: rewrite the same ones]
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
static double now(void) { struct timeval t; gettimeofday(&t, NULL); return t.tv_sec + t.tv_usec / 1e6; }
int main(int c, char **v) {
    if (c < 4) { fprintf(stderr, "gen <dir> <per second, 0 = flat out> <seconds> [number of files to reuse]\n"); return 2; }
    if (chdir(v[1])) { perror(v[1]); return 1; }
    long reuse = c > 4 ? atol(v[4]) : 0; if (c > 4 && reuse < 1) { fprintf(stderr, "bad number of files\n"); return 2; }
    double r = atof(v[2]), len = atof(v[3]), t0 = now(); long n = 0; char f[256];
    for (; now() < t0 + len; n++) {
        if (r > 0) { double w = t0 + n / r - now(); if (w > 0) usleep((useconds_t)(w * 1e6)); if (now() >= t0 + len) break; }
        if (!reuse && n % 1000 == 0) { snprintf(f, sizeof f, "d%.0f-%ld", t0, n / 1000); mkdir(f, 0755); }
        if (reuse) snprintf(f, sizeof f, "same%ld", n % reuse);
        else snprintf(f, sizeof f, "d%.0f-%ld/f%ld-%d", t0, n / 1000, n, getpid());
        int d = open(f, O_CREAT | O_WRONLY | O_TRUNC, 0644); if (d < 0) { perror(f); return 1; } if (r > 0 && write(d, "x", 1) != 1) return 1; close(d);
    }
    printf("%ld files in %.1f s\n", n, now() - t0); return 0;
}
