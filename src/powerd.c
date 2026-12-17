#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <signal.h>

#define STATE_DIR "/run/powerd"
#define MODE_FILE "/run/powerd/mode"
#define WATTS_FILE "/run/powerd/watts"

typedef enum { CPU_AMD, CPU_INTEL } cpu_vendor_t;

static volatile sig_atomic_t running = 1;
static cpu_vendor_t vendor = CPU_AMD;
static int total_cpus = 16;
static char amd_hwmon_power[512] = {0};

static void handle_sig(int sig) {
    (void)sig;
    running = 0;
}

static int write_sysfs(const char *path, const char *val) {
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    int rc = fputs(val, f);
    fclose(f);
    return (rc < 0) ? -1 : 0;
}

static int read_sysfs_str(const char *path, char *buf, size_t len) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, len, f)) { fclose(f); return -1; }
    fclose(f);
    buf[strcspn(buf, " \t\r\n")] = 0;
    return 0;
}

static void detect_hardware(void) {
    char line[256];
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            if (strstr(line, "GenuineIntel")) {
                vendor = CPU_INTEL;
                break;
            }
        }
        fclose(f);
    }

    long ncpu = sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu > 0) total_cpus = (int)ncpu;

    if (vendor == CPU_AMD) {
        DIR *d = opendir("/sys/class/hwmon");
        if (d) {
            struct dirent *ent;
            while ((ent = readdir(d)) != NULL) {
                if (strncmp(ent->d_name, "hwmon", 5) != 0) continue;
                char name_path[512], name_val[64];
                snprintf(name_path, sizeof(name_path), "/sys/class/hwmon/%s/name", ent->d_name);
                if (read_sysfs_str(name_path, name_val, sizeof(name_val)) == 0) {
                    if (strcmp(name_val, "amdgpu") == 0 || strcmp(name_val, "zenpower") == 0) {
                        char p1[512];
                        snprintf(p1, sizeof(p1), "/sys/class/hwmon/%s/power1_average", ent->d_name);
                        if (access(p1, R_OK) == 0) {
                            snprintf(amd_hwmon_power, sizeof(amd_hwmon_power), "%s", p1);
                            break;
                        }
                        snprintf(p1, sizeof(p1), "/sys/class/hwmon/%s/power1_input", ent->d_name);
                        if (access(p1, R_OK) == 0) {
                            snprintf(amd_hwmon_power, sizeof(amd_hwmon_power), "%s", p1);
                            break;
                        }
                    }
                }
            }
            closedir(d);
        }
    }
}

static double read_cpu_watts(void) {
    if (vendor == CPU_AMD) {
        if (!amd_hwmon_power[0]) return 0.0;
        char buf[64];
        if (read_sysfs_str(amd_hwmon_power, buf, sizeof(buf)) == 0) {
            return strtod(buf, NULL) / 1e6;
        }
        return 0.0;
    }

    static unsigned long long prev_uj = 0;
    static struct timespec prev_ts = {0, 0};
    static double last_watts = 0.0;
    unsigned long long cur_uj = 0;
    struct timespec cur_ts;

    FILE *f = fopen("/sys/class/powercap/intel-rapl:0/energy_uj", "r");
    if (!f) return last_watts;
    if (fscanf(f, "%llu", &cur_uj) != 1) { fclose(f); return last_watts; }
    fclose(f);

    clock_gettime(CLOCK_MONOTONIC, &cur_ts);
    if (prev_uj == 0 || cur_uj < prev_uj) {
        prev_uj = cur_uj;
        prev_ts = cur_ts;
        return last_watts;
    }
    double dt = (cur_ts.tv_sec - prev_ts.tv_sec) + (cur_ts.tv_nsec - prev_ts.tv_nsec) / 1e9;
    if (dt >= 0.4) {
        last_watts = ((double)(cur_uj - prev_uj) / 1e6) / dt;
        prev_uj = cur_uj;
        prev_ts = cur_ts;
    }
    return last_watts;
}

static int is_on_ac(void) {
    DIR *d = opendir("/sys/class/power_supply");
    if (!d) return 1;
    struct dirent *ent;
    int ac = 0;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char type_p[512], on_p[512], type_v[32], on_v[16];
        snprintf(type_p, sizeof(type_p), "/sys/class/power_supply/%s/type", ent->d_name);
        if (read_sysfs_str(type_p, type_v, sizeof(type_v)) == 0 && strcmp(type_v, "Mains") == 0) {
            snprintf(on_p, sizeof(on_p), "/sys/class/power_supply/%s/online", ent->d_name);
            if (read_sysfs_str(on_p, on_v, sizeof(on_v)) == 0 && atoi(on_v) == 1) {
                ac = 1;
                break;
            }
        }
    }
    closedir(d);
    return ac;
}

static void set_online_cores(int active_count) {
    if (active_count < 1) active_count = 1;
    if (active_count > total_cpus) active_count = total_cpus;
    char path[256];

    /* On Intel hybrid CPUs, prioritize E-cores ("Intel Atom") and park P-cores first */
    if (vendor == CPU_INTEL && active_count < total_cpus) {
        int is_ecore[256] = {0};
        int has_ecores = 0;
        for (int i = 1; i < total_cpus && i < 256; i++) {
            char ctype[64] = {0};
            snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/topology/core_type", i);
            FILE *cf = fopen(path, "r");
            if (cf) {
                if (fgets(ctype, sizeof(ctype), cf) && strstr(ctype, "Atom")) {
                    is_ecore[i] = 1;
                    has_ecores = 1;
                }
                fclose(cf);
            }
        }
        if (has_ecores) {
            int rem = active_count - 1;
            int online_map[256] = {0};
            for (int i = 1; i < total_cpus && i < 256 && rem > 0; i++) {
                if (is_ecore[i]) { online_map[i] = 1; rem--; }
            }
            for (int i = 1; i < total_cpus && i < 256 && rem > 0; i++) {
                if (!is_ecore[i]) { online_map[i] = 1; rem--; }
            }
            for (int i = 1; i < total_cpus && i < 256; i++) {
                snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/online", i);
                write_sysfs(path, online_map[i] ? "1" : "0");
            }
            return;
        }
    }

    for (int i = 1; i < total_cpus; i++) {
        snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/online", i);
        write_sysfs(path, (i < active_count) ? "1" : "0");
    }
}

static void set_cpufreq_profile(const char *epp, const char *fallback_gov) {
    char drv[64] = {0}, path[256];
    read_sysfs_str("/sys/devices/system/cpu/cpu0/cpufreq/scaling_driver", drv, sizeof(drv));
    int active_pstate = (strcmp(drv, "intel_pstate") == 0 || strcmp(drv, "amd-pstate-epp") == 0);

    for (int i = 0; i < total_cpus; i++) {
        if (active_pstate) {
            snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", i);
            write_sysfs(path, "powersave");
            snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/energy_performance_preference", i);
            write_sysfs(path, epp);
        } else {
            snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_governor", i);
            write_sysfs(path, fallback_gov);
        }
    }
}

static void set_intel_rapl(int pl1_w, int pl2_w) {
    const char *domains[] = {
        "/sys/class/powercap/intel-rapl:0",
        "/sys/class/powercap/intel-rapl-mmio:0"
    };
    char path[256], buf[64];
    for (int i = 0; i < 2; i++) {
        snprintf(path, sizeof(path), "%s/enabled", domains[i]);
        write_sysfs(path, "1");
        snprintf(path, sizeof(path), "%s/constraint_0_power_limit_uw", domains[i]);
        snprintf(buf, sizeof(buf), "%lld", (long long)pl1_w * 1000000LL);
        write_sysfs(path, buf);
        snprintf(path, sizeof(path), "%s/constraint_1_power_limit_uw", domains[i]);
        snprintf(buf, sizeof(buf), "%lld", (long long)pl2_w * 1000000LL);
        write_sysfs(path, buf);
    }
}

static void set_amd_smu(int watts) {
    char cmd[256];
    snprintf(cmd, sizeof(cmd),
        "ryzenadj --stapm-limit=%d --fast-limit=%d --slow-limit=%d >/dev/null 2>&1",
        watts * 1000, watts * 1000, watts * 1000);
    int rc = system(cmd);
    (void)rc;
}

static void apply_profile(const char *effective_mode) {
    int cores = total_cpus;
    int watts = 15;
    int pl2_w = 20;
    const char *epp = "balance_performance";
    const char *gov = "schedutil";

    if (strcmp(effective_mode, "ultra-low-power") == 0) {
        cores = 4;
        watts = (vendor == CPU_INTEL) ? 8 : 5;
        pl2_w = watts + 5;
        epp = "power";
        gov = "powersave";
    } else if (strcmp(effective_mode, "low-power") == 0) {
        cores = 6;
        watts = (vendor == CPU_INTEL) ? 12 : 7;
        pl2_w = watts + 5;
        epp = "balance_power";
        gov = "powersave";
    } else if (strcmp(effective_mode, "ultra-performance") == 0) {
        cores = total_cpus;
        watts = (vendor == CPU_INTEL) ? 115 : 100;
        pl2_w = 135;
        epp = "performance";
        gov = "performance";
    } else if (strcmp(effective_mode, "performance") == 0) {
        cores = total_cpus;
        watts = (vendor == CPU_INTEL) ? 50 : 54;
        pl2_w = watts;
        epp = "performance";
        gov = "performance";
    } else {
        cores = total_cpus;
        watts = (vendor == CPU_INTEL) ? 20 : 15;
        pl2_w = watts + 5;
        epp = "balance_performance";
        gov = "schedutil";
    }

    set_online_cores(cores);
    set_cpufreq_profile(epp, gov);
    if (vendor == CPU_INTEL) {
        set_intel_rapl(watts, pl2_w);
    } else {
        set_amd_smu(watts);
    }
}

int main(void) {
    signal(SIGTERM, handle_sig);
    signal(SIGINT, handle_sig);

    mkdir(STATE_DIR, 0755);
    if (access(MODE_FILE, F_OK) != 0) {
        write_sysfs(MODE_FILE, "auto\n");
    }

    detect_hardware();

    int tick = 0;
    char last_effective[64] = {0};
    while (running) {
        char req_mode[64] = "auto";
        read_sysfs_str(MODE_FILE, req_mode, sizeof(req_mode));

        const char *effective = req_mode;
        if (strcmp(req_mode, "auto") == 0) {
            effective = is_on_ac() ? "balanced" : "low-power";
        }

        /* Apply immediately on mode change and re-enforce every 2s against asusd/DPTF */
        if (strcmp(effective, last_effective) != 0 || (tick % 4) == 0) {
            apply_profile(effective);
            snprintf(last_effective, sizeof(last_effective), "%s", effective);
        }

        double w = read_cpu_watts();
        char wbuf[32];
        snprintf(wbuf, sizeof(wbuf), "%.2f\n", w);
        write_sysfs(WATTS_FILE, wbuf);

        tick++;
        usleep(500000);
    }
    return 0;
}
