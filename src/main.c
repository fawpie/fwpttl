/*
 * fwpttl - Persistent IPv4 TTL & IPv6 Hop Limit toggle utility (Linux & Windows)
 *
 * Usage:
 *   fwpttl          Toggle TTL lock on/off (locks to 65, or restores default)
 *   fwpttl on       Lock TTL to 65 persistently across reboots
 *   fwpttl off      Disable lock and restore default TTL (64 Linux / 128 Windows)
 *   fwpttl status   Show current TTL status
 *   fwpttl --help   Show help
 *   fwpttl --version Show version
 */

#ifdef _WIN32
#define _WIN32_WINNT 0x0600
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <shellapi.h>
#else
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FWPTTL_VERSION "1.0.0"
#define TARGET_TTL 65

#ifdef _WIN32
#define OS_DEFAULT_TTL 128
#else
#define OS_DEFAULT_TTL 64
#endif

typedef enum {
    CMD_TOGGLE = 0,
    CMD_ON,
    CMD_OFF,
    CMD_STATUS,
    CMD_HELP,
    CMD_VERSION
} Command;

static void print_usage(void) {
    printf(
        "fwpttl v%s - Persistent TTL / Hop Limit toggle utility\n"
        "\n"
        "Usage:\n"
        "  fwpttl            Toggle TTL lock (65 <-> default)\n"
        "  fwpttl on         Lock TTL to 65 persistently across reboots\n"
        "  fwpttl off        Disable lock and restore system default TTL\n"
        "  fwpttl status     Display current IPv4 TTL and IPv6 Hop Limit\n"
        "  fwpttl -h, --help Show this help message\n"
        "  fwpttl -v, --version Show version\n",
        FWPTTL_VERSION
    );
}

static bool parse_state_file(const char *path, int *orig_v4, int *orig_v6) {
    FILE *f = fopen(path, "r");
    if (!f) {
        return false;
    }
    int v4 = OS_DEFAULT_TTL;
    int v6 = OS_DEFAULT_TTL;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        int val = 0;
        if (sscanf(line, "orig_v4=%d", &val) == 1 && val > 0 && val <= 255) {
            v4 = val;
        } else if (sscanf(line, "orig_v6=%d", &val) == 1 && val > 0 && val <= 255) {
            v6 = val;
        }
    }
    fclose(f);
    *orig_v4 = v4;
    *orig_v6 = v6;
    return true;
}

static bool write_state_file(const char *path, int orig_v4, int orig_v6) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return false;
    }
    fprintf(f, "active=1\norig_v4=%d\norig_v6=%d\n", orig_v4, orig_v6);
    fclose(f);
    return true;
}

/* ========================================================================= */
/* Linux Implementation                                                      */
/* ========================================================================= */
#ifndef _WIN32

#define IPV4_TTL_PATH     "/proc/sys/net/ipv4/ip_default_ttl"
#define IPV6_CONF_DIR     "/proc/sys/net/ipv6/conf"
#define IPV6_DEFAULT_PATH "/proc/sys/net/ipv6/conf/default/hop_limit"
#define SYSCTL_DIR        "/etc/sysctl.d"
#define SYSCTL_CONF_PATH  "/etc/sysctl.d/99-fwpttl.conf"
#define UDEV_RULES_DIR    "/etc/udev/rules.d"
#define UDEV_RULE_PATH    "/etc/udev/rules.d/99-fwpttl.rules"
#define STATE_DIR         "/var/lib/fwpttl"
#define STATE_FILE        "/var/lib/fwpttl/state"

static bool file_exists(const char *path) {
    return access(path, F_OK) == 0;
}

static bool dir_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int read_int_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) {
        return -1;
    }
    int val = -1;
    if (fscanf(f, "%d", &val) != 1) {
        val = -1;
    }
    fclose(f);
    return val;
}

static bool write_int_file(const char *path, int val) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return false;
    }
    int ok = fprintf(f, "%d\n", val) > 0;
    if (fclose(f) != 0) {
        ok = 0;
    }
    return ok != 0;
}

static int linux_set_ipv6_all(int val) {
    DIR *dir = opendir(IPV6_CONF_DIR);
    if (!dir) {
        return 0; /* IPv6 not enabled */
    }
    int updated = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        char path[PATH_MAX + 300];
        int n = snprintf(path, sizeof(path), "%s/%s/hop_limit", IPV6_CONF_DIR, ent->d_name);
        if (n > 0 && (size_t)n < sizeof(path)) {
            if (write_int_file(path, val)) {
                updated++;
            }
        }
    }
    closedir(dir);
    return updated;
}

static bool linux_is_active(void) {
    if (file_exists(SYSCTL_CONF_PATH) || file_exists(STATE_FILE)) {
        return true;
    }
    return read_int_file(IPV4_TTL_PATH) == TARGET_TTL;
}

static void linux_escalate_if_needed(int argc, char **argv) {
    if (geteuid() == 0) {
        return;
    }

    char exe_path[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", exe_path, sizeof(exe_path) - 1);
    const char *prog = argv[0];
    if (len > 0) {
        exe_path[len] = '\0';
        prog = exe_path;
    }

    char **new_argv = (char **)calloc((size_t)argc + 2, sizeof(char *));
    if (!new_argv) {
        fprintf(stderr, "[fwpttl] Error: out of memory.\n");
        exit(1);
    }

    new_argv[0] = "sudo";
    new_argv[1] = (char *)prog;
    for (int i = 1; i < argc; i++) {
        new_argv[i + 1] = argv[i];
    }
    new_argv[argc + 1] = NULL;

    execvp("sudo", new_argv);

    /* Fallback to doas if sudo is unavailable */
    new_argv[0] = "doas";
    execvp("doas", new_argv);

    free(new_argv);
    fprintf(stderr, "[fwpttl] Error: root privileges required. Run with sudo.\n");
    exit(1);
}

static int linux_enable(void) {
    int orig_v4 = OS_DEFAULT_TTL;
    int orig_v6 = OS_DEFAULT_TTL;

    if (!parse_state_file(STATE_FILE, &orig_v4, &orig_v6)) {
        int cur_v4 = read_int_file(IPV4_TTL_PATH);
        int cur_v6 = read_int_file(IPV6_DEFAULT_PATH);
        orig_v4 = (cur_v4 > 0 && cur_v4 != TARGET_TTL) ? cur_v4 : OS_DEFAULT_TTL;
        orig_v6 = (cur_v6 > 0 && cur_v6 != TARGET_TTL) ? cur_v6 : OS_DEFAULT_TTL;
    }

    if (!write_int_file(IPV4_TTL_PATH, TARGET_TTL)) {
        fprintf(stderr, "[fwpttl] Error: failed to set IPv4 TTL (%s): %s\n",
                IPV4_TTL_PATH, strerror(errno));
        return 1;
    }

    bool has_ipv6 = dir_exists(IPV6_CONF_DIR);
    if (has_ipv6) {
        linux_set_ipv6_all(TARGET_TTL);
    }

    /* Persist across reboots via sysctl.d */
    mkdir(SYSCTL_DIR, 0755);
    FILE *sf = fopen(SYSCTL_CONF_PATH, "w");
    if (!sf) {
        fprintf(stderr, "[fwpttl] Error: failed to write %s: %s\n",
                SYSCTL_CONF_PATH, strerror(errno));
        return 1;
    }
    fprintf(sf, "# Managed by fwpttl - do not edit manually\n");
    fprintf(sf, "net.ipv4.ip_default_ttl = %d\n", TARGET_TTL);
    if (has_ipv6) {
        fprintf(sf, "net.ipv6.conf.all.hop_limit = %d\n", TARGET_TTL);
        fprintf(sf, "net.ipv6.conf.default.hop_limit = %d\n", TARGET_TTL);
    }
    fclose(sf);

    /* Ensure hotplugged / early-boot IPv6 interfaces also receive hop_limit=65 */
    if (has_ipv6 && dir_exists(UDEV_RULES_DIR)) {
        FILE *uf = fopen(UDEV_RULE_PATH, "w");
        if (uf) {
            fprintf(uf,
                    "# Managed by fwpttl - apply IPv6 hop limit to added network interfaces\n"
                    "ACTION==\"add\", SUBSYSTEM==\"net\", "
                    "RUN+=\"/bin/sh -c 'test -w /proc/sys/net/ipv6/conf/$name/hop_limit && "
                    "echo %d > /proc/sys/net/ipv6/conf/$name/hop_limit'\"\n",
                    TARGET_TTL);
            fclose(uf);
        }
    }

    /* Save state */
    mkdir("/var/lib", 0755);
    mkdir(STATE_DIR, 0755);
    write_state_file(STATE_FILE, orig_v4, orig_v6);

    if (has_ipv6) {
        printf("[fwpttl] Active - TTL locked to %d (IPv4 & IPv6, persistent across reboots).\n",
               TARGET_TTL);
    } else {
        printf("[fwpttl] Active - TTL locked to %d (IPv4, persistent across reboots).\n",
               TARGET_TTL);
    }
    return 0;
}

static int linux_disable(void) {
    int orig_v4 = OS_DEFAULT_TTL;
    int orig_v6 = OS_DEFAULT_TTL;
    parse_state_file(STATE_FILE, &orig_v4, &orig_v6);

    if (unlink(SYSCTL_CONF_PATH) != 0 && errno != ENOENT) {
        fprintf(stderr, "[fwpttl] Warning: could not remove %s: %s\n",
                SYSCTL_CONF_PATH, strerror(errno));
    }
    if (unlink(UDEV_RULE_PATH) != 0 && errno != ENOENT) {
        fprintf(stderr, "[fwpttl] Warning: could not remove %s: %s\n",
                UDEV_RULE_PATH, strerror(errno));
    }

    if (!write_int_file(IPV4_TTL_PATH, orig_v4)) {
        fprintf(stderr, "[fwpttl] Error: failed to restore IPv4 TTL (%s): %s\n",
                IPV4_TTL_PATH, strerror(errno));
        return 1;
    }

    if (dir_exists(IPV6_CONF_DIR)) {
        linux_set_ipv6_all(orig_v6);
    }

    unlink(STATE_FILE);

    if (orig_v4 == orig_v6) {
        printf("[fwpttl] Disabled - TTL restored to default (%d).\n", orig_v4);
    } else {
        printf("[fwpttl] Disabled - TTL restored to default (IPv4: %d, IPv6: %d).\n",
               orig_v4, orig_v6);
    }
    return 0;
}

static int linux_status(void) {
    int v4 = read_int_file(IPV4_TTL_PATH);
    int v6 = read_int_file(IPV6_DEFAULT_PATH);
    bool persistent = file_exists(SYSCTL_CONF_PATH);
    bool active = linux_is_active();

    if (active) {
        printf("[fwpttl] Status: Active (TTL locked to %d, persistent: %s)\n",
               TARGET_TTL, persistent ? "yes" : "no");
    } else {
        printf("[fwpttl] Status: Inactive (TTL: %d)\n", v4 > 0 ? v4 : OS_DEFAULT_TTL);
    }
    printf("  IPv4 TTL:       %d\n", v4);
    if (v6 > 0) {
        printf("  IPv6 Hop Limit: %d\n", v6);
    } else {
        printf("  IPv6 Hop Limit: N/A\n");
    }
    return 0;
}

/* ========================================================================= */
/* Windows Implementation                                                    */
/* ========================================================================= */
#else

static void win_get_state_paths(char *dir_buf, size_t dir_sz,
                                char *file_buf, size_t file_sz) {
    char base[MAX_PATH];
    DWORD len = GetEnvironmentVariableA("ProgramData", base, sizeof(base));
    if (len == 0 || len >= sizeof(base)) {
        strncpy(base, "C:\\ProgramData", sizeof(base) - 1);
        base[sizeof(base) - 1] = '\0';
    }
    snprintf(dir_buf, dir_sz, "%.*s\\fwpttl", (int)(dir_sz - 16), base);
    snprintf(file_buf, file_sz, "%.*s\\fwpttl\\state", (int)(file_sz - 16), base);
}

static bool win_file_exists(const char *path) {
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY));
}

static bool win_is_admin(void) {
    BOOL is_admin = FALSE;
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    PSID admin_group = NULL;
    if (AllocateAndInitializeSid(&nt_auth, 2,
                                 SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &admin_group)) {
        CheckTokenMembership(NULL, admin_group, &is_admin);
        FreeSid(admin_group);
    }
    return is_admin != FALSE;
}

static int win_get_ttl(ULONG family) {
    MIB_IPSTATS stats;
    memset(&stats, 0, sizeof(stats));
    if (GetIpStatisticsEx(&stats, family) == NO_ERROR) {
        return (int)stats.dwDefaultTTL;
    }
    return -1;
}

static bool win_is_active(void) {
    char state_dir[MAX_PATH], state_file[MAX_PATH];
    win_get_state_paths(state_dir, sizeof(state_dir), state_file, sizeof(state_file));
    if (win_file_exists(state_file)) {
        return true;
    }
    return win_get_ttl(AF_INET) == TARGET_TTL;
}

static bool win_run_hidden(const char *cmdline) {
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    char mutable_cmd[512];
    strncpy(mutable_cmd, cmdline, sizeof(mutable_cmd) - 1);
    mutable_cmd[sizeof(mutable_cmd) - 1] = '\0';

    if (!CreateProcessA(NULL, mutable_cmd, NULL, NULL, FALSE,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        return false;
    }

    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return exit_code == 0;
}

static bool win_apply_ttl(int v4, int v6, bool *ipv6_ok_out) {
    char cmd[256];
    snprintf(cmd, sizeof(cmd),
             "netsh int ipv4 set glob defaultcurhoplimit=%d store=persistent", v4);
    bool v4_persist = win_run_hidden(cmd);

    snprintf(cmd, sizeof(cmd),
             "netsh int ipv4 set glob defaultcurhoplimit=%d store=active", v4);
    bool v4_active = win_run_hidden(cmd);

    snprintf(cmd, sizeof(cmd),
             "netsh int ipv6 set glob defaultcurhoplimit=%d store=persistent", v6);
    bool v6_persist = win_run_hidden(cmd);

    snprintf(cmd, sizeof(cmd),
             "netsh int ipv6 set glob defaultcurhoplimit=%d store=active", v6);
    bool v6_active = win_run_hidden(cmd);

    if (ipv6_ok_out) {
        *ipv6_ok_out = (v6_persist && v6_active);
    }
    return v4_persist && v4_active;
}

static int win_elevate_and_run(const char *action) {
    char tmp_dir[MAX_PATH];
    char tmp_file[MAX_PATH];
    if (GetTempPathA(sizeof(tmp_dir), tmp_dir) == 0 ||
        GetTempFileNameA(tmp_dir, "fwp", 0, tmp_file) == 0) {
        fprintf(stderr, "[fwpttl] Error: administrator privileges required.\n");
        return 1;
    }

    char exe_path[MAX_PATH];
    if (GetModuleFileNameA(NULL, exe_path, sizeof(exe_path)) == 0) {
        DeleteFileA(tmp_file);
        fprintf(stderr, "[fwpttl] Error: unable to resolve executable path.\n");
        return 1;
    }

    char params[MAX_PATH + 128];
    snprintf(params, sizeof(params), "--elevated-out \"%s\" %s", tmp_file, action);

    SHELLEXECUTEINFOA sei;
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = "runas";
    sei.lpFile = exe_path;
    sei.lpParameters = params;
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExA(&sei)) {
        DWORD err = GetLastError();
        DeleteFileA(tmp_file);
        if (err == ERROR_CANCELLED) {
            fprintf(stderr, "[fwpttl] Cancelled - administrator privileges are required.\n");
        } else {
            fprintf(stderr, "[fwpttl] Error: failed to request administrator privileges (code %lu).\n",
                    (unsigned long)err);
        }
        return 1;
    }

    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(sei.hProcess, &exit_code);
    CloseHandle(sei.hProcess);

    FILE *f = fopen(tmp_file, "r");
    if (f) {
        char buf[512];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
            fwrite(buf, 1, n, stdout);
        }
        fclose(f);
    }
    DeleteFileA(tmp_file);
    return (int)exit_code;
}

static int win_enable(void) {
    char state_dir[MAX_PATH], state_file[MAX_PATH];
    win_get_state_paths(state_dir, sizeof(state_dir), state_file, sizeof(state_file));

    int orig_v4 = OS_DEFAULT_TTL;
    int orig_v6 = OS_DEFAULT_TTL;

    if (!parse_state_file(state_file, &orig_v4, &orig_v6)) {
        int cur_v4 = win_get_ttl(AF_INET);
        int cur_v6 = win_get_ttl(AF_INET6);
        orig_v4 = (cur_v4 > 0 && cur_v4 != TARGET_TTL) ? cur_v4 : OS_DEFAULT_TTL;
        orig_v6 = (cur_v6 > 0 && cur_v6 != TARGET_TTL) ? cur_v6 : OS_DEFAULT_TTL;
    }

    bool ipv6_ok = false;
    if (!win_apply_ttl(TARGET_TTL, TARGET_TTL, &ipv6_ok)) {
        fprintf(stderr, "[fwpttl] Error: failed to apply IPv4 TTL setting.\n");
        return 1;
    }

    CreateDirectoryA(state_dir, NULL);
    write_state_file(state_file, orig_v4, orig_v6);

    if (ipv6_ok) {
        printf("[fwpttl] Active - TTL locked to %d (IPv4 & IPv6, persistent across reboots).\n",
               TARGET_TTL);
    } else {
        printf("[fwpttl] Active - TTL locked to %d (IPv4, persistent across reboots).\n",
               TARGET_TTL);
    }
    return 0;
}

static int win_disable(void) {
    char state_dir[MAX_PATH], state_file[MAX_PATH];
    win_get_state_paths(state_dir, sizeof(state_dir), state_file, sizeof(state_file));

    int orig_v4 = OS_DEFAULT_TTL;
    int orig_v6 = OS_DEFAULT_TTL;
    parse_state_file(state_file, &orig_v4, &orig_v6);

    bool ipv6_ok = false;
    if (!win_apply_ttl(orig_v4, orig_v6, &ipv6_ok)) {
        fprintf(stderr, "[fwpttl] Error: failed to restore IPv4 TTL setting.\n");
        return 1;
    }

    DeleteFileA(state_file);

    if (orig_v4 == orig_v6) {
        printf("[fwpttl] Disabled - TTL restored to default (%d).\n", orig_v4);
    } else {
        printf("[fwpttl] Disabled - TTL restored to default (IPv4: %d, IPv6: %d).\n",
               orig_v4, orig_v6);
    }
    return 0;
}

static int win_status(void) {
    char state_dir[MAX_PATH], state_file[MAX_PATH];
    win_get_state_paths(state_dir, sizeof(state_dir), state_file, sizeof(state_file));

    int v4 = win_get_ttl(AF_INET);
    int v6 = win_get_ttl(AF_INET6);
    bool active = win_is_active();
    bool persistent = win_file_exists(state_file) || (v4 == TARGET_TTL);

    if (active) {
        printf("[fwpttl] Status: Active (TTL locked to %d, persistent: %s)\n",
               TARGET_TTL, persistent ? "yes" : "no");
    } else {
        printf("[fwpttl] Status: Inactive (TTL: %d)\n", v4 > 0 ? v4 : OS_DEFAULT_TTL);
    }
    printf("  IPv4 TTL:       %d\n", v4);
    if (v6 > 0) {
        printf("  IPv6 Hop Limit: %d\n", v6);
    } else {
        printf("  IPv6 Hop Limit: N/A\n");
    }
    return 0;
}

static bool win_launched_from_explorer(void) {
    DWORD pids[2];
    DWORD count = GetConsoleProcessList(pids, 2);
    return count <= 1;
}

#endif

/* ========================================================================= */
/* Entry Point                                                               */
/* ========================================================================= */
static bool parse_command(const char *arg, Command *out) {
    if (strcmp(arg, "toggle") == 0) {
        *out = CMD_TOGGLE;
        return true;
    }
    if (strcmp(arg, "on") == 0 || strcmp(arg, "enable") == 0) {
        *out = CMD_ON;
        return true;
    }
    if (strcmp(arg, "off") == 0 || strcmp(arg, "disable") == 0) {
        *out = CMD_OFF;
        return true;
    }
    if (strcmp(arg, "status") == 0) {
        *out = CMD_STATUS;
        return true;
    }
    if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "help") == 0) {
        *out = CMD_HELP;
        return true;
    }
    if (strcmp(arg, "-v") == 0 || strcmp(arg, "--version") == 0) {
        *out = CMD_VERSION;
        return true;
    }
    return false;
}

int main(int argc, char **argv) {
    Command cmd = CMD_TOGGLE;
    int arg_idx = 1;

#ifdef _WIN32
    bool is_elevated_child = false;
    if (argc >= 3 && strcmp(argv[1], "--elevated-out") == 0) {
        is_elevated_child = true;
        FILE *out = freopen(argv[2], "w", stdout);
        if (out) {
            setvbuf(stdout, NULL, _IONBF, 0);
        }
        freopen(argv[2], "a", stderr);
        arg_idx = 3;
    }
#endif

    if (arg_idx < argc) {
        if (!parse_command(argv[arg_idx], &cmd)) {
            fprintf(stderr, "[fwpttl] Unknown option: %s\n", argv[arg_idx]);
            fprintf(stderr, "Run 'fwpttl --help' for usage.\n");
            return 1;
        }
    }

    if (cmd == CMD_HELP) {
        print_usage();
        return 0;
    }
    if (cmd == CMD_VERSION) {
        printf("fwpttl %s\n", FWPTTL_VERSION);
        return 0;
    }

    int rc = 0;

#ifndef _WIN32
    if (cmd == CMD_STATUS) {
        rc = linux_status();
    } else {
        linux_escalate_if_needed(argc, argv);
        if (cmd == CMD_TOGGLE) {
            rc = linux_is_active() ? linux_disable() : linux_enable();
        } else if (cmd == CMD_ON) {
            rc = linux_enable();
        } else {
            rc = linux_disable();
        }
    }
#else
    if (cmd == CMD_STATUS) {
        rc = win_status();
    } else {
        if (!win_is_admin()) {
            const char *action = (cmd == CMD_ON) ? "on" :
                                 (cmd == CMD_OFF) ? "off" : "toggle";
            rc = win_elevate_and_run(action);
        } else {
            if (cmd == CMD_TOGGLE) {
                rc = win_is_active() ? win_disable() : win_enable();
            } else if (cmd == CMD_ON) {
                rc = win_enable();
            } else {
                rc = win_disable();
            }
        }
    }

    if (!is_elevated_child && win_launched_from_explorer()) {
        printf("\nPress Enter to exit...");
        fflush(stdout);
        getchar();
    }
#endif

    return rc;
}
