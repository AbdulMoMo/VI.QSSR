/* Standalone VI.QSSR for base PS5. Startup and menu support adapted
 * from Leonida Enhanced Edition 3.3.0 and VI-Patch 1.9.5. */
#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/user.h>
#include <sys/mman.h>
#include <ps5/kernel.h>
#include <ps5/klog.h>
#include <ps5/mdbg.h>
#include "game_build.h"
#include "build.h"
#include "menu_build.h"
#include "phys_mem.h"
#include "proc_rw.h"
#include "proc_list.h"
#include "qssr/qssr.h"
#include "paths.h"
#define OLD_LOGS 2
#define VERSION "0.2.4"
#define LOCK_PORT 47992
#define LE_LOCK_PORT 47991
static const char g_build[]="VI.QSSR " VERSION;
static uint64_t g_base;
static pid_t g_pid;
static int g_late, qs_available;
static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (int64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
}
#include "startup.h"
#include "identify.h"
#include "platform.h"
#include "settings.h"

static int qs_read(uint64_t va,void *buf,size_t n) { return phys_rw(va,buf,n,0); }
static int qs_matches(uint64_t addr, const void *bytes, size_t n) {
    static uint8_t check[16384];
    return n<=sizeof check && !qs_read(addr,check,n) && !memcmp(check,bytes,n);
}
static int qs_put(uint64_t addr,const void *bytes,size_t n) {
    return !own_gone(g_pid) && !phys_rw(addr,(void *)bytes,n,1) && qs_matches(addr,bytes,n);
}
#include "qssr/verify.h"
#include "qssr/host.h"
#include "menu.h"
#include "controls.h"

static int ready(void) { return 1; }
const struct game_core GAME_CORE={GAME_VERSION,game_signatures,COUNT(game_signatures),ready,NULL};

static int claim(int port) {
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    if (fd<0) return -1;
    struct sockaddr_in sa={0};
    sa.sin_family=AF_INET;
    sa.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    sa.sin_port=htons(port);
    if (!bind(fd,(struct sockaddr *)&sa,sizeof sa)) return fd;
    int occupied=errno==EADDRINUSE;
    close(fd);
    return occupied ? -2 : -1;
}
static int le_running(void) {
    /* Only at game launch. No packets or commands are sent. */
    int test=claim(LE_LOCK_PORT);
    if (test>=0) close(test);
    return test>=0 ? 0 : test==-2 ? 1 : -1;
}

static int compatible(int peer) {
    if (peer<0) return 0;
    if (!peer) return 1;
    FILE *f=fopen(LE_CONFIG,"r");
    if (!f) return errno==ENOENT;
    int conflict=le_conflict(f);
    fclose(f);
    return !conflict;
}

#include "menu_start.h"

static void run_title(pid_t pid) {
    qs_begin_launch(g_gta_title);
    if (!qs_available) return;
    lg("Selected %s",qs_module_path);
    int peer=le_running();
    if (!compatible(peer)) {
        notify("QSSR skipped. Check Leonida resolution and Pro settings.");
        return;
    }
    FILE *f=fopen(QS_SETTINGS_PATH,"r");
    int new_file=!f && errno==ENOENT;
    settings=read_settings(f);
    if (f) fclose(f);
    if (new_file && !save_settings()) lg("Cannot create settings.txt");
    uint64_t base=0;
    if (!identify_game(pid,&base)) return;
    g_pid=pid;
    g_base=base;
    g_late=gta_age_ms()>=10000;
    g_own=g_own_gone=g_own_mapped=g_own_claimed=g_ol_taken=0;
    int64_t until=now_ms()+3000;
    while (!g_late && now_ms()<until && !own_gone(pid) && !qs_early()) {
        uint8_t selected=0;
        if (!qs_read(g_base+QS_SELECTED,&selected,1) && selected) break;
        usleep(5000);
    }
    if (own_gone(pid)) return;
    qs_start();
    if (!qs_available) return;
    if (!qs_installed) { notify("QSSR skipped. Start before GTA VI with stock resolution."); return; }

    int menu=0,tries=0;
    uint16_t last=0;
    int64_t next=0,deadline=now_ms()+120000;
    while (!own_gone(pid)) {
        int64_t now=now_ms();
        qs_tick(now);
        if (g_own_gone) break;
        if (!menu && !qs_waiting && now>=next) {
            next=now+1000;
            uint16_t n=0;
            uint8_t paused=0;
            if (!qs_read(g_base+CF_MODS_N,&n,2) && n && n==last &&
                !qs_read(g_base+UI_TIME_FLAGS+1,&paused,1) && !paused) {
                menu=open_display(peer,&tries);
            }
            last=n;
            if (!menu && now>=deadline) menu=-1;
            if (menu<0 && !g_own_gone)
                notify("Display menu unavailable. Check payload.log and Leonida's Unlock hidden settings.");
        }
        if (menu==1 && !g_own_gone) {
            if (now>=next) {
                refresh_options();
                next=now+2000;
            }
            if (!g_own_gone) controls_tick(now);
        }
        usleep(qs_waiting ? 2000 : 50000);
    }
    if (menu==1) flush_settings();
}

int main(void) {
    if (claim(LOCK_PORT)<0) return 1;
    syscall(SYS_thr_set_name,-1,"VI.QSSR.elf");
    mkdir(QS_DATA_DIR,0777);
    log_open();
    notify("v" VERSION " loaded. Waiting for GTA VI.");
    pid_t pid=find_gta();
    int first=pid>0;
    for (;;) {
        if (pid<=0) {
            usleep(20000);
            pid=find_gta();
            continue;
        }
        gta_dated(pid,first);
        first=0;
        run_title(pid);
        while (find_gta()==pid) usleep(100000);
        pid=-1;
    }
}
