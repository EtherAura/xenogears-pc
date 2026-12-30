/*
 * The game thread on a hybrid CPU's fast cores (cores.h, xg-hyd0).
 *
 * Measured on an i9-12900K (8 P-cores at 5.1-5.2 GHz, 8 E-cores at
 * 3.9 GHz) under scx_lavd, which sees every core's cpu_capacity as 1024: the
 * player's game thread sat on the E-cores 5 s of 30 s, and in Lahan with the
 * free camera turning (a real window, vblanks 560-900) 45 of 341 vblanks came
 * late with the thread held on the P-cores, 110 on the E-cores, 101 left to
 * the scheduler; the room's drawing took 7.5 ms (median) a picture on a
 * P-core and 10.4 on an E-core.
 *
 * Which cores are fast, from sysfs: Intel's hybrid parts list their big cores
 * in /sys/devices/cpu_core/cpus (and the small ones in cpu_atom); otherwise
 * the cores whose cpu_capacity is the largest, when the capacities differ
 * (ARM's clusters); otherwise the cores whose top clock is within 85% of the
 * fastest, when some are below that (two core designs at different clocks).
 * A machine whose cores are all alike is left alone, as is a game already
 * kept to fewer cores (taskset, a cgroup) when none of those is fast.
 */

#define CORES_DEFINE /* this file defines them: not weak here (cores.h) */
#define _GNU_SOURCE 1 /* sched_getaffinity, CPU_AND, CPU_COUNT */

#include "cores.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "settings.h"
#include "env.h"

#if defined(__linux__) && !defined(__ANDROID__)

#include <dirent.h>
#include <errno.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

/* Older libc headers leave sched_attr to the kernel headers, which may
 * also declare libc's struct sched_param. */
#ifndef SCHED_FLAG_UTIL_CLAMP_MIN
#include <linux/sched.h>
#ifdef SCHED_FLAG_UTIL_CLAMP_MIN
#define sched_param kernel_sched_param
#include <linux/sched/types.h>
#undef sched_param
#endif
#endif

#if defined(SYS_sched_getattr) && defined(SYS_sched_setattr) && defined(SCHED_ATTR_SIZE_VER1)
/* With schedutil and discrete ACPI clock steps a burst after a frame
 * wait can run entirely at the lowest clock. Ask for capacity only on
 * the calling thread. Leave the governor, affinity and nice value alone. */
static _Thread_local struct {
    int enabled;
    uint64_t lastCpu;
    CoreHint ticks;
} clockHint;

static int frequencySetting(int cpu, const char* leaf, const char* value) {
    char path[128], name[64];
    snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/%s", cpu, leaf);
    FILE* f = fopen(path, "r");
    if (!f) return 0;
    int match = fscanf(f, "%63s", name) == 1 && !strcmp(name, value);
    fclose(f);
    return match;
}

static void startClockHint(void) {
    settingsDescribe("performance_hints", "performance_hints: auto (schedutil with acpi-cpufreq), on or off. "
                     "Request a higher CPU clock during heavy frames on Linux. XG_PERFORMANCE_HINTS overrides for one run");
    if (envFlag("XG_HEADLESS")) return;
    int cpu = sched_getcpu();
    int automatic = cpu >= 0 && frequencySetting(cpu, "scaling_driver", "acpi-cpufreq") &&
                    frequencySetting(cpu, "scaling_governor", "schedutil");
    clockHint.enabled = settingsBool("performance_hints", automatic);
}

static int setClockHint(int on) {
    struct sched_attr a = {0};
    if (syscall(SYS_sched_getattr, 0, &a, sizeof a, 0) || a.size < SCHED_ATTR_SIZE_VER1) return 0;
    /* Respect a launcher or user limit, including one changed mid-game. */
    if (a.sched_util_min != (on ? 0u : 1024u) || (on && (a.sched_util_max != 1024 || a.sched_policy != SCHED_OTHER)))
        return 0;
    a.sched_flags = (a.sched_flags & SCHED_FLAG_RESET_ON_FORK) | SCHED_FLAG_KEEP_ALL | SCHED_FLAG_UTIL_CLAMP_MIN;
    a.sched_util_min = on ? 1024 : 0;
    return syscall(SYS_sched_setattr, 0, &a, 0) == 0;
}

void coresHintVBlank(int realtime) {
    if (!clockHint.enabled) return;
    int wasActive = clockHint.ticks.active != 0;
    struct timespec ts;
    if (!realtime || clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts)) {
        clockHint.ticks = (CoreHint){0};
        clockHint.lastCpu = 0;
    } else {
        uint64_t cpu = (uint64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
        if (clockHint.lastCpu && cpu > clockHint.lastCpu) coreHintTick(&clockHint.ticks, cpu - clockHint.lastCpu);
        clockHint.lastCpu = cpu;
    }
    int active = clockHint.ticks.active != 0;
    if (active != wasActive && !setClockHint(active)) clockHint.enabled = 0;
}
#else
static void startClockHint(void) {}
void coresHintVBlank(int realtime) { (void)realtime; }
#endif

static cpu_set_t startMask; /* the game thread's cores before the pin */
static cpu_set_t fastMask;  /* and after it */
static int pinnedToFast;
static int startNice;       /* the process's nice value before coresPlayerPriority lowered it */
static int raisedPriority;

/* A sysfs CPU list ("0-15,18,20-21") into set; 0 when unreadable or empty. */
static int readCpuList(const char* path, cpu_set_t* set) {
    char buf[1024];
    FILE* f = fopen(path, "r");
    size_t n;
    int count = 0;
    const char* p;
    CPU_ZERO(set);
    if (f == NULL) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    for (p = buf; *p != '\0' && *p != '\n';) {
        char* end;
        long lo = strtol(p, &end, 10), hi;
        if (end == p) return 0;
        hi = lo;
        p = end;
        if (*p == '-') {
            hi = strtol(p + 1, &end, 10);
            if (end == p + 1) return 0;
            p = end;
        }
        for (; lo <= hi && lo < CPU_SETSIZE; lo++) {
            if (lo >= 0) {
                CPU_SET((int)lo, set);
                count++;
            }
        }
        if (*p == ',') p++;
    }
    return count;
}

static long readCpuValue(int cpu, const char* leaf) {
    char path[128];
    long v = -1;
    FILE* f;
    snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/%s", cpu, leaf);
    f = fopen(path, "r");
    if (f != NULL) {
        if (fscanf(f, "%ld", &v) != 1) v = -1;
        fclose(f);
    }
    return v;
}

/* The allowed cores whose leaf value is at least percent% of the largest, when
 * some allowed core is below that; 0 (fast empty) when they are all alike or
 * a value is missing. */
static int fastByValue(const cpu_set_t* allowed, const char* leaf, int percent, cpu_set_t* fast) {
    long top = 0, v;
    int cpu, slow = 0, count = 0;
    CPU_ZERO(fast);
    for (cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (!CPU_ISSET(cpu, allowed)) continue;
        if ((v = readCpuValue(cpu, leaf)) <= 0) return 0;
        if (v > top) top = v;
    }
    for (cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (!CPU_ISSET(cpu, allowed)) continue;
        if (readCpuValue(cpu, leaf) * 100 >= top * percent) {
            CPU_SET(cpu, fast);
            count++;
        } else {
            slow++;
        }
    }
    return slow > 0 ? count : 0;
}

/* The fast cores among allowed; 0 when there is nothing to choose. */
static int fastCores(const cpu_set_t* allowed, cpu_set_t* fast, const char** how) {
    cpu_set_t big, small;
    int count;
    if (readCpuList("/sys/devices/cpu_core/cpus", &big) > 0 && readCpuList("/sys/devices/cpu_atom/cpus", &small) > 0) {
        CPU_AND(fast, &big, allowed);
        *how = "Intel hybrid: cpu_core";
        count = CPU_COUNT(fast);
        return count < CPU_COUNT(allowed) ? count : 0;
    }
    if ((count = fastByValue(allowed, "cpu_capacity", 90, fast)) > 0) {
        *how = "cpu_capacity";
        return count;
    }
    if ((count = fastByValue(allowed, "cpufreq/cpuinfo_max_freq", 85, fast)) > 0) {
        *how = "top clock";
        return count;
    }
    return 0;
}

static void describeSet(const cpu_set_t* set, char* out, size_t size) {
    size_t len = 0;
    int cpu = 0;
    out[0] = '\0';
    while (cpu < CPU_SETSIZE && len + 16 < size) {
        int end;
        if (!CPU_ISSET(cpu, set)) {
            cpu++;
            continue;
        }
        for (end = cpu; end + 1 < CPU_SETSIZE && CPU_ISSET(end + 1, set); end++) {
        }
        len += (size_t)snprintf(out + len, size - len, end > cpu ? "%s%d-%d" : "%s%d", len ? "," : "", cpu, end);
        cpu = end + 1;
    }
}

void coresPinGameThread(void) {
    cpu_set_t fast;
    const char* how = NULL;
    const char* v;
    char list[256];
    int count;
    startClockHint();
    settingsDescribe("fast_cores", "fast_cores: auto (default: on a CPU with fast and slow cores, such as Intel's P- and "
                                   "E-cores, the game thread stays on the fast ones) or off (wherever the system's "
                                   "scheduler puts it); XG_FAST_CORES overrides for one run");
    v = settingsGet("fast_cores");
    if (pinnedToFast || (v != NULL && strcmp(v, "off") == 0)) return;
    /* No one watches a headless run (the tests, agents' runs beside the player's game), and one
     * started niced (tools/yield.sh) has asked to give way: kept to the fast cores either would
     * wait there behind the machine's other work instead of taking an idle slow core (the 4x
     * battle's real-clock test ran its sound device dry more often, xg-hyd0). ananicy may renice
     * a xenogears process to -5 later; XG_HEADLESS still tells. */
    if (envFlag("XG_HEADLESS")) return;
    errno = 0;
    int nice = getpriority(PRIO_PROCESS, 0);
    if (errno == 0 && nice > 0) return;
    if (sched_getaffinity(0, sizeof(startMask), &startMask) != 0) return;
    if ((count = fastCores(&startMask, &fast, &how)) <= 0) return;
    if (sched_setaffinity(0, sizeof(fast), &fast) != 0) {
        fprintf(stderr, "cores: could not keep the game thread on the fast cores\n");
        return;
    }
    fastMask = fast;
    pinnedToFast = 1;
    describeSet(&fast, list, sizeof(list));
    fprintf(stderr, "cores: the game thread on the fast cores %s (%s; %d of %d)\n", list, how, count, CPU_COUNT(&startMask));
}

void coresPlace(int fast) {
    if (pinnedToFast) {
        sched_setaffinity(0, sizeof(cpu_set_t), fast ? &fastMask : &startMask);
    }
}

void coresRestorePriority(void) {
    if (raisedPriority && getpriority(PRIO_PROCESS, 0) == CORES_PLAYER_NICE) {
        (void)setpriority(PRIO_PROCESS, 0, startNice);
    }
}

/* A player's run at nice CORES_PLAYER_NICE (cores.h, xg-vt09).
 *
 * Why the game asks, rather than a rule of the system's: such a rule knows a
 * process by its name alone, so one that raises `xenogears` raises every test
 * run of the game beside the player's own (a rule engine on the development
 * machine did: started at nice 19, the release checks' runs came out at -5,
 * six at once, above the desktop). The game can tell: a run with a window,
 * on the real clock, started at nice 0 is somebody playing.
 *
 * Every thread the process has now at the nice it started with is set (Linux
 * keeps a nice per thread; a helper that lowered itself stays where it put
 * itself); those started later take their starter's. Where RLIMIT_NICE does not let a
 * user's process below 0, which is most systems as installed (a distribution's
 * audio or realtime group usually does), nothing is asked and nothing
 * changes. */
void coresPlayerPriority(void) {
    struct rlimit rl;
    const char* v;
    const char* clock;
    DIR* tasks;
    struct dirent* e;
    int nice, set = 0;
    long limit;
    settingsDescribe("process_priority", "process_priority: auto (default: on Linux, a game with a window asks for nice "
                                         "-5 where the system allows a user's process that, so other work on the "
                                         "machine takes less from it) or off; XG_PROCESS_PRIORITY overrides for one run");
    v = settingsGet("process_priority");
    clock = envText("XG_CLOCK");
    errno = 0;
    nice = getpriority(PRIO_PROCESS, 0);
    if (errno != 0 || getrlimit(RLIMIT_NICE, &rl) != 0) return;
    limit = rl.rlim_cur == RLIM_INFINITY ? 40 : (long)rl.rlim_cur;
    if (!coresAsksPriority(v != NULL && strcmp(v, "off") == 0, envFlag("XG_HEADLESS"),
                           clock != NULL && strcmp(clock, "step") == 0, nice, limit)) {
        return;
    }
    if ((tasks = opendir("/proc/self/task")) == NULL) return;
    while ((e = readdir(tasks)) != NULL) {
        char* end;
        long tid = strtol(e->d_name, &end, 10);
        if (end == e->d_name || *end != '\0') continue;
        /* (a helper that lowered itself keeps the nice it chose) */
        errno = 0;
        if (getpriority(PRIO_PROCESS, (id_t)tid) != nice || errno != 0) continue;
        if (setpriority(PRIO_PROCESS, (id_t)tid, CORES_PLAYER_NICE) == 0) set++;
    }
    closedir(tasks);
    if (set > 0) {
        startNice = nice;
        raisedPriority = 1;
        fprintf(stderr, "cores: a player's run: nice %d for the game's %d threads (process_priority=off leaves it at 0)\n",
                CORES_PLAYER_NICE, set);
    }
}

#else

void coresPinGameThread(void) {
}

void coresPlayerPriority(void) {
}

#endif
