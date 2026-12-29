// VM only. Reads the event table header of fseventsd, samples it, or moves its cleanup cursor.
// tab <offset-hex> read | walk | sample <seconds> <interval-ms> | set <value> 
#include <CoreServices/CoreServices.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach-o/loader.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

struct hdr { uint64_t ptr; uint32_t mask, flag, filled, cursor; };

static double now(void) { struct timeval t; gettimeofday(&t, NULL); return t.tv_sec + t.tv_usec / 1e6; }

static pid_t find_pid(void) {
    pid_t p[4096]; int n = proc_listallpids(p, sizeof p); char name[64];
    for (int i = 0; i < n; i++) if (proc_name(p[i], name, sizeof name) > 0 && !strcmp(name, "fseventsd")) return p[i];
    return -1;
}

static int rd(task_t t, uint64_t a, void *buf, size_t n) {
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(t, a, n, (mach_vm_address_t)buf, &got) == KERN_SUCCESS && got == n;
}

static uint64_t image_base(task_t t) {
    mach_vm_address_t a = 0; mach_vm_size_t s; vm_region_basic_info_data_64_t i; mach_port_t o;
    for (;;) {
        mach_msg_type_number_t c = VM_REGION_BASIC_INFO_COUNT_64;
        if (mach_vm_region(t, &a, &s, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&i, &c, &o)) return 0;
        struct mach_header_64 h;
        if (rd(t, a, &h, sizeof h) && h.magic == MH_MAGIC_64 && h.filetype == MH_EXECUTE) return a;
        a += s;
    }
}

static void line(pid_t p, task_t t, uint64_t a) {
    struct hdr h; struct proc_taskinfo ti; struct rusage_info_v4 ru;
    if (!rd(t, a, &h, sizeof h)) { printf("{\"ts\":%.3f,\"error\":\"read\"}\n", now()); fflush(stdout); return; }
    proc_pidinfo(p, PROC_PIDTASKINFO, 0, &ti, sizeof ti);
    proc_pid_rusage(p, RUSAGE_INFO_V4, (rusage_info_t *)&ru);
    printf("{\"ts\":%.3f,\"pid\":%d,\"buckets\":%u,\"too_big\":%u,\"filled\":%u,\"cursor\":%u,\"evid\":%llu,\"csw\":%d,\"footprint\":%llu,\"cpu_ms\":%.1f}\n",
           now(), p, h.mask + 1, h.flag, h.filled, h.cursor, (unsigned long long)FSEventsGetCurrentEventId(), ti.pti_csw,
           ru.ri_phys_footprint, (ti.pti_total_user + ti.pti_total_system) * 125.0 / 3 / 1e6);
    fflush(stdout);
}

static void walk(task_t t, uint64_t a) {
    struct hdr h; rd(t, a, &h, sizeof h);
    uint64_t n = h.mask + 1ull, *b = malloc(n * 8), recs = 0, zero = 0, bad = 0, longest = 0, used = 0;
    if (!b) { puts("{\"error\":\"memory\"}"); return; }
    if (!rd(t, h.ptr, b, n * 8)) { puts("{\"error\":\"table\"}"); free(b); return; }
    for (uint64_t i = 0; i < n; i++) {
        uint64_t p = b[i], len = 0; if (p) used++;
        while (p && len < 100000) {
            uint64_t r[3]; if (!rd(t, p, r, sizeof r)) { bad++; break; }
            recs++; len++; if (!(uint32_t)r[2]) zero++; p = r[0];
        }
        if (len > longest) longest = len;
    }
    printf("{\"ts\":%.3f,\"buckets\":%llu,\"cursor\":%u,\"used\":%llu,\"records\":%llu,\"unreferenced\":%llu,\"longest\":%llu,\"bad\":%llu}\n",
           now(), n, h.cursor, used, recs, zero, longest, bad);
    free(b);
}

int main(int c, char **v) {
    if (c < 3 || (!strcmp(v[2], "sample") && c < 5) || (!strcmp(v[2], "set") && c < 4)) return 2;
    pid_t p = find_pid(); task_t t; kern_return_t k = task_for_pid(mach_task_self(), p, &t);
    if (k) { fprintf(stderr, "task_for_pid %d: %s\n", p, mach_error_string(k)); return 1; }
    char *end = 0; unsigned long off = strtoul(v[1], &end, 16);
    if (!*v[1] || *end || off > 0xffffff) { fprintf(stderr, "bad offset %s\n", v[1]); return 2; }
    uint64_t base = image_base(t), a = base + (uint32_t)off;
    if (!strcmp(v[2], "read")) { fprintf(stderr, "base 0x%llx table 0x%llx\n", base, a); line(p, t, a); }
    else if (!strcmp(v[2], "walk")) walk(t, a);
    else if (!strcmp(v[2], "sample")) {
        double end = now() + atof(v[3]);
        while (now() < end) { line(p, t, a); usleep(atoi(v[4]) * 1000); }
        line(p, t, a);
    } else if (!strcmp(v[2], "set")) {
        uint32_t x = (uint32_t)strtoul(v[3], 0, 0);
        k = mach_vm_write(t, a + 0x14, (vm_offset_t)&x, 4);
        if (k) { fprintf(stderr, "write: %s\n", mach_error_string(k)); return 1; }
        line(p, t, a);
    }
    return 0;
}
