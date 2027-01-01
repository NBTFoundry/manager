// SPDX-License-Identifier: MPL-2.0
#include "nbt/accessory_wire.h"
#include "nbt/bridge.h"
#include "nbt/bridge_hold.h"
#include "nbt/capture_wire.h"
#include "nbt/cds_policy.h"
#include "nbt/companion_wire.h"
#include "nbt/diag/hsfz_tester.hpp"
#include "nbt/diag/standstill.hpp"
#include "nbt/diag_policy.h"
#include "nbt/diag_wire.h"
#include "nbt/dsi_policy.h"
#include "nbt/dsi_wire.h"
#include "nbt/files_policy.h"
#include "nbt/firewall.h"
#include "nbt/mic/input.hpp"
#include "nbt/mic_wire.h"
#include "nbt/net_policy.h"
#include "nbt/permissions.h"
#include "nbt/platform/unit.hpp"
#include "nbt/process/bt_gap_nbt.hpp"
#include "nbt/process/capture_service.hpp"
#include "nbt/process/car_link_services.hpp"
#include "nbt/process/companion_files.hpp"
#include "nbt/process/hud.hpp"
#include "nbt/process/wireless_log.hpp"
#include "nbt/someip_policy.h"
#include "nbt/someip_wire.h"
#include "nbt/spp_wire.h"
#include "nbt/tap_policy.h"
#include "nbt/tap_wire.h"
#include "nbt/util.h"
#include "nbt/wifi_wire.h"
#include "nbt/worker/access_point.hpp"
#include "nbt/worker/wifi_direct.hpp"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void status_lines(void) {
    const char *bad[] = {"",           "1 x",      "1 \n",
                         "01 x\n",     "-1 x\n",   "18446744073709551616 x\n",
                         "1 x\nextra", "1 x\r\n",  "1 a\tb\n",
                         "1 \x7f\n",   "1 \x80\n", "1 abcdefghijklmnopqrstuvwxy\n",
                         " 1 x\n"};
    char line[NBT_BRIDGE_STATUS_LINE_MAX + 1], text[NBT_BRIDGE_STATUS_MAX + 1];
    uint64_t sequence = 0;
    unsigned i;
    int n = nbt_bridge_status_format(UINT64_MAX, "abcdefghijklmnopqrstuvwx", line, sizeof(line));
    assert(n == NBT_BRIDGE_STATUS_LINE_MAX);
    assert(!nbt_bridge_status_parse(line, (size_t)n, &sequence, text));
    assert(sequence == UINT64_MAX && !strcmp(text, "abcdefghijklmnopqrstuvwx"));
    assert(nbt_bridge_status_format(1, "x", line, 4) < 0);
    assert(nbt_bridge_status_format(1, "", line, sizeof(line)) < 0);
    assert(!nbt_bridge_status_parse("0 ~| ()\n", 8, &sequence, text) && !sequence &&
           !strcmp(text, "~| ()"));
    assert(nbt_bridge_status_parse("1 x\0\n", 5, &sequence, text));
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_bridge_status_parse(bad[i], strlen(bad[i]), &sequence, text));
    }
    /* Every truncation of a maximum-sized valid line must be rejected. */
    n = nbt_bridge_status_format(UINT64_MAX, "abcdefghijklmnopqrstuvwx", line, sizeof(line));
    for (i = 0; i < (unsigned)n; ++i) {
        assert(nbt_bridge_status_parse(line, i, &sequence, text));
    }
}

/* bridge-most: present exactly when `most` is declared, valid, round-trips,
 * and needs a manager serving `most` even when optional. */
static void most_declarations(void) {
    nbt_bridge_provider provider, old;
    nbt_bridge_requirement need;
    nbt_bridge_version grant;
    char text[NBT_BRIDGE_TEXT_MAX], error[128], *p;
    const char *bad[] = {
        "bridge=1.1\nbridge-uses=most\nbridge-optional=\n",                       /* no policy */
        "bridge=1.1\nbridge-uses=\nbridge-optional=\nbridge-most=rx:05.00.621\n", /* not declared */
        "bridge=1.1\nbridge-uses=most\nbridge-optional=\nbridge-most=\n",         /* empty */
        "bridge=1.1\nbridge-uses=most\nbridge-optional=\nbridge-most=rx:05.00.62\n",
        "bridge=1.1\nbridge-uses=most\nbridge-optional=\nbridge-most=tx:*.*.*\n",
        "bridge=1.1\nbridge-uses=most\nbridge-optional=\nbridge-most=rx:05.00.621,rx:05.00.621\n",
        "bridge=1.1\nbridge-uses=most\nbridge-optional=\nbridge-most=rx:*.*.*,sub:05.00.621\n",
    };
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        strcpy(text, bad[i]);
        p = text;
        assert(nbt_bridge_requirement_parse(&p, "", &need) || *p);
    }
    strcpy(text, "new_bridge=1.1\nnew_bridge-uses=show\nnew_bridge-optional=most\n"
                 "new_bridge-most=rx:E5.*.*,tx:82.00.*,ctl:E5.03\nnext=1\n");
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "new_", &need) && !strcmp(p, "next=1\n"));
    assert(!strcmp(need.most, "rx:E5.*.*,tx:82.00.*,ctl:E5.03"));
    assert(nbt_bridge_requirement_format(&need, "new_", text, sizeof(text)) > 0);
    assert(strstr(text, "new_bridge-most=rx:E5.*.*,tx:82.00.*,ctl:E5.03\n"));
    nbt_bridge_current(&provider);
    need.minor = 5; // this manager runs 1.5 and later
    assert(!nbt_bridge_check(&need, &provider, NULL, &grant, error, sizeof(error)) &&
           !strcmp(grant.caps, "show,most"));
    /* Unavailable at run time: an optional `most` is simply not granted. */
    assert(!nbt_bridge_check(&need, &provider, "show,status,live-settings", &grant, error,
                             sizeof(error)) &&
           !strcmp(grant.caps, "show"));
    need.minor = 1;
    memset(&old, 0, sizeof(old));
    assert(!nbt_bridge_provider_add(&old, "1.1|show,status,live-settings"));
    assert(nbt_bridge_check(&need, &old, NULL, NULL, error, sizeof(error)) &&
           strstr(error, "MOST"));
    /* A maximum-sized policy formats within NBT_BRIDGE_TEXT_MAX with long capability lists. */
    memset(&need, 0, sizeof(need));
    need.major = 1;
    for (i = 0; i < 9; ++i) {
        if (i) {
            strcat(need.uses, ",");
        }
        sprintf(need.uses + strlen(need.uses), "u%02u-%s", i, "abcdefghijklmnopqrst");
    }
    strcat(need.uses, ",most");
    for (i = 0; i < 9; ++i) {
        if (i) {
            strcat(need.optional, ",");
        }
        sprintf(need.optional + strlen(need.optional), "o%02u-%s", i, "abcdefghijklmnopqrst");
    }
    for (i = 0; i < 48; ++i) {
        if (i) {
            strcat(need.most, ",");
        }
        sprintf(need.most + strlen(need.most), "rx:%02X.00.%03X", i, i);
    }
    assert(strlen(need.most) <= NBT_BRIDGE_MOST_MAX);
    assert(nbt_bridge_requirement_format(&need, "old_", text, sizeof(text)) > 0);
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "old_", &need) && !*p);
}

/* A files policy: canonical extensions and limits; names a car can store. */
static void files_policies(void) {
    nbt_files_policy policy;
    const char *bad[] = {"",
                         "|16|1024",
                         "sfc|16",
                         "sfc|16|1024|1",
                         "sfc||1024",
                         "sfc|16|",
                         "sfc|0|1024",
                         "sfc|016|1024",
                         "sfc|16|8",
                         "sfc|4097|65536",
                         "sfc|16|65537",
                         "SFC|16|1024",
                         "s.c|16|1024",
                         "sfc,|16|1024",
                         ",sfc|16|1024",
                         "sfc,sfc|16|1024",
                         "abcdefghi|16|1024",
                         "sfc|+16|1024",
                         "sfc|16|1024\n",
                         "sfc|16|1024|",
                         "sfc|16|1024|folders",
                         "sfc|16|1024|folders=",
                         "sfc|16|1024|folders=smc",
                         "sfc|16|1024|folders=sfc,sfc",
                         "sfc|16|1024|folders=sfc|x",
                         "sfc|16|folders=sfc",
                         "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q|1|1"};
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_files_policy_parse(bad[i], NULL));
    }
    assert(!nbt_files_policy_parse("a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p|4096|65536", &policy));
    assert(policy.count == 16 && policy.file_mib == 4096 && policy.quota_mib == 65536);
    assert(nbt_files_policy_quota_bytes(&policy) == UINT64_C(65536) << 20);
    assert(!nbt_files_policy_parse("cue,bin,chd|700|8000|folders=cue", &policy));
    assert(policy.folder_marks == 1 && policy.count == 3 && policy.quota_mib == 8000);
    assert(nbt_files_policy_marks_folder(&policy, "Game.CUE") &&
           !nbt_files_policy_marks_folder(&policy, "Game.bin") &&
           !nbt_files_policy_marks_folder(&policy, "Game.chd"));
    assert(!nbt_files_policy_parse("sfc,smc,fig,swc|16|1024", &policy));
    assert(policy.count == 4 && !strcmp(policy.extensions[3], "swc") && !policy.folder_marks);
    assert(nbt_files_listed_name_valid("Tekken 3/") && nbt_files_listed_name_valid("a.sfc"));
    assert(!nbt_files_listed_name_valid("a/b/") && !nbt_files_listed_name_valid("/") &&
           !nbt_files_listed_name_valid(".hidden/") && !nbt_files_listed_name_valid("x"));
    assert(nbt_files_folder_valid("Tekken 3") && !nbt_files_folder_valid("a/b") &&
           !nbt_files_folder_valid("end.") && nbt_files_folder_valid("Pok\xc3\xa9mon") &&
           !nbt_files_folder_valid("Pok\xe9mon"));
    assert(nbt_files_listed_name_valid("Pok\xc3\xa9mon/") &&
           nbt_files_char_length("\xc3\xa9", 2) == 2 && nbt_files_char_length("\xc3\xa9", 1) == 0 &&
           nbt_files_char_length("/", 1) == 0);
    assert(nbt_files_policy_file_bytes(&policy) == UINT64_C(16) << 20);
    const char *names[] = {"Super Game (E).sfc",
                           "a.SMC",
                           "x.y.fig",
                           "1.swc",
                           "caf\xc3\xa9.sfc",
                           "\xe3\x83\x9d\xe3\x82\xb1\xe3\x83\xa2\xe3\x83\xb3.sfc",
                           "\xf0\x9f\x8e\xae.sfc"};
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        assert(nbt_files_policy_accepts(&policy, names[i]));
    }
    const char *refused[] = {"game.zip", ".sfc", "game.", "game", " game.sfc", "game.sfc ",
                             "a/b.sfc", "a\\b.sfc", "a:b.sfc", "a*b.sfc", "a?b.sfc", "a\"b.sfc",
                             "a<b.sfc", "a|b.sfc", "a\tb.sfc", "game.sfc.zip",
                             // UTF-8 that is not a character a name may hold: a bare continuation
                             // byte, a cut sequence, an overlong form, a surrogate, a C1 control,
                             // beyond U+10FFFF, Latin-1.
                             "a\x80.sfc", "a\xc3.sfc", "a\xc0\xaf.sfc", "a\xed\xa0\x80.sfc",
                             "a\xc2\x85.sfc", "a\xf4\x90\x80\x80.sfc", "caf\xe9.sfc"};
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        assert(!nbt_files_policy_accepts(&policy, refused[i]));
    }
    char longest[NBT_FILES_NAME_MAX + 2];
    memset(longest, 'a', sizeof(longest));
    memcpy(longest + NBT_FILES_NAME_MAX - 4, ".sfc", 5);
    assert(nbt_files_policy_accepts(&policy, longest));
    memcpy(longest + NBT_FILES_NAME_MAX - 3, ".sfc", 5);
    assert(!nbt_files_name_valid(longest));
}

/* bridge-files: present exactly when `files` is declared, bridge 1.5 or
 * later, valid, round-trips, and needs a manager serving `files`. */
static void files_declarations(void) {
    nbt_bridge_provider provider, old;
    nbt_bridge_requirement need;
    nbt_bridge_version grant;
    char text[NBT_BRIDGE_TEXT_MAX], error[128], *p;
    const char *bad[] = {
        "bridge=1.5\nbridge-uses=files\nbridge-optional=\n",                      /* no policy */
        "bridge=1.5\nbridge-uses=\nbridge-optional=\nbridge-files=sfc|16|1024\n", /* undeclared */
        "bridge=1.4\nbridge-uses=files\nbridge-optional=\nbridge-files=sfc|16|1024\n", /* too old */
        "bridge=1.5\nbridge-uses=files\nbridge-optional=\nbridge-files=\n",
        "bridge=1.5\nbridge-uses=files\nbridge-optional=\nbridge-files=sfc|16|8\n",
        /* the files line after the MOST line, never before */
        "bridge=1.5\nbridge-uses=files,most\nbridge-optional=\nbridge-files=sfc|1|1\n"
        "bridge-most=rx:05.00.621\n",
    };
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        strcpy(text, bad[i]);
        p = text;
        assert(nbt_bridge_requirement_parse(&p, "", &need) || *p);
    }
    strcpy(text, "new_bridge=1.5\nnew_bridge-uses=show,files\nnew_bridge-optional=most\n"
                 "new_bridge-most=rx:E5.*.*\nnew_bridge-files=sfc,smc|16|1024\nnext=1\n");
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "new_", &need) && !strcmp(p, "next=1\n"));
    assert(!strcmp(need.files, "sfc,smc|16|1024") && !strcmp(need.most, "rx:E5.*.*"));
    assert(nbt_bridge_requirement_format(&need, "new_", text, sizeof(text)) > 0);
    assert(strstr(text, "new_bridge-most=rx:E5.*.*\nnew_bridge-files=sfc,smc|16|1024\n"));
    nbt_bridge_current(&provider);
    assert(!nbt_bridge_check(&need, &provider, NULL, &grant, error, sizeof(error)) &&
           !strcmp(grant.caps, "show,files,most"));
    /* No usable disk: a required `files` refuses the start, naming it. */
    assert(nbt_bridge_check(&need, &provider, "show,most", &grant, error, sizeof(error)) &&
           strstr(error, "needs files; not available on this car"));
    memset(&old, 0, sizeof(old));
    assert(!nbt_bridge_provider_add(&old, "1.5|show,most"));
    assert(nbt_bridge_check(&need, &old, NULL, NULL, error, sizeof(error)) &&
           strstr(error, "files"));
    /* Maximum fields format within NBT_BRIDGE_TEXT_MAX with the journal prefix. */
    memset(&need, 0, sizeof(need));
    need.major = 1;
    need.minor = 5;
    for (i = 0; i < 9; ++i) {
        sprintf(need.uses + strlen(need.uses), "%su%02u-%s", i ? "," : "", i,
                "abcdefghijklmnopqrst");
        sprintf(need.optional + strlen(need.optional), "%so%02u-%s", i ? "," : "", i,
                "abcdefghijklmnopqrst");
    }
    strcat(need.uses, ",most");
    strcat(need.optional, ",files");
    for (i = 0; i < 48; ++i) {
        sprintf(need.most + strlen(need.most), "%srx:%02X.00.%03X", i ? "," : "", i, i);
    }
    for (i = 0; i < 16; ++i) {
        sprintf(need.files + strlen(need.files), "%sext%05u", i ? "," : "", i);
    }
    strcat(need.files, "|4096|65536");
    assert(strlen(need.files) <= NBT_BRIDGE_FILES_MAX && !nbt_files_policy_parse(need.files, NULL));
    assert(nbt_bridge_requirement_format(&need, "old_", text, sizeof(text)) > 0);
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "old_", &need) && !*p);
}

/* Car-data and network policies (bridge 1.6): canonical names and rules. */
static void cds_net_policies(void) {
    nbt_cds_policy cds;
    nbt_net_policy net;
    const char *badCds[] = {"",     "gear", ".a.b",  "a.b.",  "a..b", "a.b,a.b",
                            "a.b,", ",a.b", "a-b.c", "a.b c", "ab"};
    unsigned i;
    for (i = 0; i < sizeof(badCds) / sizeof(badCds[0]); ++i) {
        assert(nbt_cds_policy_parse(badCds[i], NULL));
    }
    assert(!nbt_cds_policy_parse("driving.gear,sensors.PDCStatus,communication.callStatus0", &cds));
    assert(cds.count == 3 && !strcmp(cds.names[1], "sensors.PDCStatus"));
    char text[NBT_CDS_POLICY_MAX + 2];
    text[0] = 0;
    for (i = 0; i < 17; ++i) {
        sprintf(text + strlen(text), "%sa.%u", i ? "," : "", i);
    }
    assert(nbt_cds_policy_parse(text, NULL)); /* 17 names */
    char longName[NBT_CDS_NAME_MAX + 2];
    memset(longName, 'a', sizeof(longName));
    longName[1] = '.';
    longName[NBT_CDS_NAME_MAX] = 0;
    assert(!nbt_cds_policy_parse(longName, NULL));
    longName[NBT_CDS_NAME_MAX] = 'a';
    longName[NBT_CDS_NAME_MAX + 1] = 0;
    assert(nbt_cds_policy_parse(longName, NULL));
    const char *badNet[] = {"",
                            "tcp:0@uap0",
                            "tcp:05277@uap0",
                            "tcp:65536@uap0",
                            "udp:53@uap0",
                            "tcp:5277@eth0",
                            "tcp:5277@uap0+uap0",
                            "tcp:5277@",
                            "tcp:5277",
                            "tcp:5277@uap0,tcp:5277@wfd0",
                            "tcp:1@uap0,tcp:2@uap0,tcp:3@uap0,tcp:4@uap0,tcp:5@uap0",
                            "tcp:5277@uap0+",
                            "tcp:5277@uap0 "};
    for (i = 0; i < sizeof(badNet) / sizeof(badNet[0]); ++i) {
        assert(nbt_net_policy_parse(badNet[i], NULL));
    }
    assert(!nbt_net_policy_parse("tcp:5277@uap0+wfd0,tcp:65535@wfd0", &net));
    assert(net.count == 2 && net.rules[0].port == 5277 &&
           net.rules[0].interfaces == (NBT_NET_UAP0 | NBT_NET_WFD0) && net.rules[1].port == 65535 &&
           net.rules[1].interfaces == NBT_NET_WFD0);
    assert(!strcmp(nbt_net_interface_name(NBT_NET_WFD0), "wfd0") && !nbt_net_interface_name(3));
}

/* bridge-cds and bridge-net: present exactly when `car-data` and `net` are
 * declared, bridge 1.6 or later, after the files line, round-trip, and need a
 * manager serving them; the largest declaration formats within
 * NBT_BRIDGE_TEXT_MAX. */
static void cds_net_declarations(void) {
    nbt_bridge_provider provider, old;
    nbt_bridge_requirement need;
    nbt_bridge_version grant;
    char text[NBT_BRIDGE_TEXT_MAX], error[128], *p;
    const char *bad[] = {
        "bridge=1.6\nbridge-uses=\nbridge-optional=car-data\n",                  /* no policy */
        "bridge=1.6\nbridge-uses=\nbridge-optional=\nbridge-cds=driving.gear\n", /* undeclared */
        "bridge=1.5\nbridge-uses=\nbridge-optional=car-data\nbridge-cds=driving.gear\n", /* old */
        "bridge=1.6\nbridge-uses=\nbridge-optional=net\nbridge-net=tcp:0@uap0\n",
        "bridge=1.5\nbridge-uses=\nbridge-optional=net\nbridge-net=tcp:5277@uap0\n",
        "bridge=1.6\nbridge-uses=\nbridge-optional=\nbridge-net=tcp:5277@uap0\n",
        /* the network line after the car-data line, never before */
        "bridge=1.6\nbridge-uses=\nbridge-optional=car-data,net\nbridge-net=tcp:5277@uap0\n"
        "bridge-cds=driving.gear\n",
    };
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        strcpy(text, bad[i]);
        p = text;
        assert(nbt_bridge_requirement_parse(&p, "", &need) || *p);
    }
    strcpy(text,
           "new_bridge=1.6\nnew_bridge-uses=status\nnew_bridge-optional=hold,car-data,net\n"
           "new_bridge-cds=driving.gear,sensors.PDCStatus\nnew_bridge-net=tcp:5277@uap0+wfd0\n"
           "next=1\n");
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "new_", &need) && !strcmp(p, "next=1\n"));
    assert(!strcmp(need.cds, "driving.gear,sensors.PDCStatus") &&
           !strcmp(need.net, "tcp:5277@uap0+wfd0"));
    assert(nbt_bridge_requirement_format(&need, "new_", text, sizeof(text)) > 0);
    assert(strstr(text, "new_bridge-cds=driving.gear,sensors.PDCStatus\n"
                        "new_bridge-net=tcp:5277@uap0+wfd0\n"));
    nbt_bridge_current(&provider);
    assert(provider.versions[0].minor == 27);
    assert(!nbt_bridge_check(&need, &provider, NULL, &grant, error, sizeof(error)) &&
           !strcmp(grant.caps, "status,hold,car-data,net"));
    memset(&old, 0, sizeof(old));
    assert(!nbt_bridge_provider_add(&old, "1.6|status,hold"));
    assert(nbt_bridge_check(&need, &old, NULL, NULL, error, sizeof(error)) &&
           strstr(error, "car-data"));
    /* The largest declaration, journal prefix included. */
    memset(&need, 0, sizeof(need));
    need.major = 1;
    need.minor = 6;
    for (i = 0; i < 9; ++i) {
        sprintf(need.uses + strlen(need.uses), "%su%02u-%s", i ? "," : "", i,
                "abcdefghijklmnopqrst");
        sprintf(need.optional + strlen(need.optional), "%so%02u-%s", i ? "," : "", i,
                "abcdefghijklmnopqrst");
    }
    strcat(need.uses, ",most");
    strcat(need.optional, ",files,car-data,net");
    for (i = 0; i < 48; ++i) {
        sprintf(need.most + strlen(need.most), "%srx:%02X.00.%03X", i ? "," : "", i, i);
    }
    for (i = 0; i < 16; ++i) {
        sprintf(need.files + strlen(need.files), "%sext%05u", i ? "," : "", i);
    }
    strcat(need.files, "|4096|65536");
    for (i = 0; i < 16 && strlen(need.cds) + 16 <= NBT_BRIDGE_CDS_MAX; ++i) {
        sprintf(need.cds + strlen(need.cds), "%sabcdefghij.k%02u", i ? "," : "", i);
    }
    strcpy(need.net,
           "tcp:65531@uap0+wfd0,tcp:65532@uap0+wfd0,tcp:65533@uap0+wfd0,tcp:65534@wfd0+uap0");
    assert(strlen(need.net) <= NBT_BRIDGE_NET_MAX && !nbt_net_policy_parse(need.net, NULL));
    assert(!nbt_cds_policy_parse(need.cds, NULL));
    assert(nbt_bridge_requirement_format(&need, "old_", text, sizeof(text)) > 0);
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "old_", &need) && !*p);
}

/* mhd-monitor (bridge 1.24): exactly 2C 88 01, to the units declaring it, while
 * driving too; engine data for the driver. */
static void diag_mhd_monitor(void) {
    nbt_diag_policy policy;
    const char *bad[] = {"12:mhd-monitor+read",        "12:clear+mhd-monitor",
                         "12:mhd-monitor+drive",       "12:mhd",
                         "12:mhd-monitor+mhd-monitor", "12:MHD-MONITOR"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_diag_policy_parse(bad[i], NULL));
    }
    assert(!nbt_diag_policy_parse("12:mhd-monitor", &policy) && policy.count == 1 &&
           policy.rules[0].classes == NBT_DIAG_MHD_MONITOR);
    assert(!nbt_diag_policy_parse("12:read+codes+mhd-monitor+clear+drive,13:read", &policy) &&
           policy.rules[0].classes == (NBT_DIAG_READ | NBT_DIAG_CODES | NBT_DIAG_MHD_MONITOR |
                                       NBT_DIAG_CLEAR | NBT_DIAG_DRIVE));
    const uint8_t monitor[] = {0x2c, 0x88, 0x01}, longer[] = {0x2c, 0x88, 0x01, 0x00},
                  shorter[] = {0x2c, 0x88}, other[] = {0x2c, 0x88, 0x02},
                  sub08[] = {0x2c, 0x08, 0x01}, define[] = {0x2c, 0x01, 0xf3, 0x00};
    assert(nbt_diag_request_class(monitor, sizeof(monitor)) == NBT_DIAG_MHD_MONITOR);
    assert(!nbt_diag_request_class(longer, sizeof(longer)));
    assert(!nbt_diag_request_class(shorter, sizeof(shorter)));
    assert(!nbt_diag_request_class(other, sizeof(other)));
    assert(!nbt_diag_request_class(sub08, sizeof(sub08)));
    assert(nbt_diag_request_class(define, sizeof(define)) == NBT_DIAG_READ);
    // The unit declaring it, and only that request; read never covers it.
    assert(nbt_diag_policy_allows(&policy, 0x12, monitor, sizeof(monitor)) ==
           (NBT_DIAG_MHD_MONITOR | NBT_DIAG_DRIVE));
    assert(!nbt_diag_policy_allows(&policy, 0x13, monitor, sizeof(monitor)));
    assert(!nbt_diag_policy_allows(&policy, 0x12, other, sizeof(other)));
    assert(!nbt_diag_policy_parse("12:mhd-monitor", &policy));
    assert(nbt_diag_policy_allows(&policy, 0x12, monitor, sizeof(monitor)) ==
           NBT_DIAG_MHD_MONITOR); // a read: no standstill asked
    assert(!nbt_diag_policy_allows(&policy, 0x12, define, sizeof(define)));
    nbt_bridge_requirement need;
    char *p;
    char old[] = "bridge=1.23\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:mhd-monitor\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* came with 1.24 */
    char good[] = "bridge=1.24\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:mhd-monitor\n";
    p = good;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) &&
           nbt_permissions(&need) == NBT_PERM_ENGINE);
    char mixed[] = "bridge=1.23\nbridge-uses=\nbridge-optional=diag\n"
                   "bridge-diag=12:read,13:read+mhd-monitor\n";
    p = mixed;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* any rule with it */
}

/* mhd-control (bridge 1.27): MHD+'s nine live controls and nothing else; the map
 * and Max Cooling never while driving, the exhaust flap always. */
static void diag_mhd_control(void) {
    nbt_diag_policy policy;
    const char *bad[] = {"12:mhd-control+read", "12:drive+mhd-control", "12:mhd-control+control",
                         "12:mhd-control+drive", "12:mhd-control+mhd-control"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_diag_policy_parse(bad[i], NULL));
    }
    assert(!nbt_diag_policy_parse("12:read+control+mhd-control+drive,13:control+drive", &policy) &&
           policy.rules[0].classes ==
               (NBT_DIAG_READ | NBT_DIAG_CONTROL | NBT_DIAG_MHD_CONTROL | NBT_DIAG_DRIVE));
    nbt_diag_policy alone;
    assert(!nbt_diag_policy_parse("12:mhd-control", &alone));
    unsigned allowed = 0;
    for (unsigned id = 0; id < 256; ++id) {
        for (unsigned value = 0; value < 256; ++value) {
            const uint8_t uds[] = {0x2f, static_cast<uint8_t>(id), static_cast<uint8_t>(value), 0};
            const unsigned kind = nbt_diag_request_class(uds, 3);
            const unsigned expected = id == 0x02 ? NBT_DIAG_MHD_CONTROL | NBT_DIAG_DRIVE
                                                 : static_cast<unsigned>(NBT_DIAG_MHD_CONTROL);
            assert(kind == 0 || kind == NBT_DIAG_MHD_CONTROL);
            allowed += kind != 0;
            // The rule's `drive` never lifts the standstill of the map and Max Cooling.
            assert(nbt_diag_policy_allows(&policy, 0x12, uds, 3) == (kind ? expected : 0));
            assert(nbt_diag_policy_allows(&alone, 0x12, uds, 3) == (kind ? expected : 0));
            assert(!nbt_diag_policy_allows(&policy, 0x13, uds, 3)); // control does not cover it
            assert(nbt_diag_request_class(uds, 4) == NBT_DIAG_CONTROL);
            assert(!nbt_diag_policy_allows(&alone, 0x12, uds, 4)); // nor it a control
        }
    }
    assert(allowed == 9);
    const uint8_t session[] = {0x10, 0x03};
    assert(!nbt_diag_policy_allows(&alone, 0x12, session, sizeof(session)));
    nbt_bridge_requirement need;
    char *p;
    char old[] = "bridge=1.26\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:mhd-control\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* came with 1.27 */
    char good[] = "bridge=1.27\nbridge-uses=\nbridge-optional=diag\nbridge-diag=12:mhd-control\n";
    p = good;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) &&
           nbt_permissions(&need) == (NBT_PERM_CONTROL | NBT_PERM_DRIVE));
}

/* Diagnostics (bridge 1.8): the policy, the request classes and the wire. */
static void diag_policy_and_wire(void) {
    nbt_diag_policy policy;
    const char *bad[] = {"",
                         "12",
                         "12:",
                         "1:read",
                         "12:write",
                         "12:clear+read",
                         "12:read+read",
                         "12:read,12:codes",
                         "40:read,12:read",
                         "12:read,",
                         "12:READ",
                         "1g:read",
                         "12:read+",
                         "12:read+drive",
                         "12:drive",
                         "12:control+clear"};
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_diag_policy_parse(bad[i], NULL));
    }
    // Twelve rules at most (bridge 1.20; eight before).
    assert(!nbt_diag_policy_parse(
        "60:read,61:read,62:read,63:read,64:read,65:read,66:read,67:read,68:read,69:read,6a:read,"
        "6b:read",
        &policy));
    assert(policy.count == 12 && policy.rules[11].ecu == 0x6b);
    assert(nbt_diag_policy_parse("60:read,61:read,62:read,63:read,64:read,65:read,66:read,67:read,"
                                 "68:read,69:read,6a:read,6b:read,6c:read",
                                 NULL));
    assert(!nbt_diag_policy_parse("12:read+codes+clear,40:read,60:codes", &policy));
    assert(policy.count == 3 && policy.rules[0].ecu == 0x12 && policy.rules[0].classes == 7 &&
           policy.rules[1].ecu == 0x40 && policy.rules[1].classes == NBT_DIAG_READ &&
           policy.rules[2].classes == NBT_DIAG_CODES);
    const uint8_t obd[] = {0x01, 0x0c}, obdMulti[] = {0x01, 0x0c, 0x0d}, obdShort[] = {0x01},
                  read[] = {0x22, 0xf4, 0x0c}, readOdd[] = {0x22, 0xf4}, define[] = {0x2c, 0x01},
                  codes[] = {0x19, 0x02, 0xff}, clear[] = {0x14, 0xff, 0xff, 0xff},
                  session[] = {0x10, 0x03}, programming[] = {0x10, 0x02},
                  write[] = {0x2e, 0xf1, 0x90, 0x01}, routine[] = {0x31, 0x01, 0x0f, 0x0b},
                  security[] = {0x27, 0x01}, reset[] = {0x11, 0x01};
    assert(nbt_diag_request_class(obd, sizeof(obd)) == NBT_DIAG_READ);
    assert(nbt_diag_request_class(obdMulti, sizeof(obdMulti)) == NBT_DIAG_READ);
    assert(!nbt_diag_request_class(obdShort, sizeof(obdShort)));
    assert(nbt_diag_request_class(read, sizeof(read)) == NBT_DIAG_READ);
    assert(!nbt_diag_request_class(readOdd, sizeof(readOdd)));
    assert(nbt_diag_request_class(define, sizeof(define)) == NBT_DIAG_READ);
    assert(nbt_diag_request_class(codes, sizeof(codes)) == NBT_DIAG_CODES);
    const uint8_t obdStored[] = {0x03}, obdPending[] = {0x07}, obdPermanent[] = {0x0a},
                  obdStoredLong[] = {0x03, 0x00}, obdClear[] = {0x04};
    assert(nbt_diag_request_class(obdStored, sizeof(obdStored)) == NBT_DIAG_CODES);
    assert(nbt_diag_request_class(obdPending, sizeof(obdPending)) == NBT_DIAG_CODES);
    assert(nbt_diag_request_class(obdPermanent, sizeof(obdPermanent)) == NBT_DIAG_CODES);
    assert(!nbt_diag_request_class(obdStoredLong, sizeof(obdStoredLong)));
    assert(!nbt_diag_request_class(obdClear, sizeof(obdClear))); // clears only by 14
    assert(nbt_diag_request_class(clear, sizeof(clear)) == NBT_DIAG_CLEAR);
    assert(nbt_diag_request_class(session, sizeof(session)) == NBT_DIAG_SESSION);
    assert(!nbt_diag_request_class(programming, sizeof(programming)));
    assert(nbt_diag_request_class(write, sizeof(write)) == NBT_DIAG_CONTROL);
    assert(nbt_diag_request_class(routine, sizeof(routine)) == NBT_DIAG_CONTROL);
    assert(!nbt_diag_request_class(security, sizeof(security)));
    assert(!nbt_diag_request_class(reset, sizeof(reset)));
    assert(nbt_diag_policy_allows(&policy, 0x12, clear, sizeof(clear)) == NBT_DIAG_CLEAR);
    assert(nbt_diag_policy_allows(&policy, 0x40, obd, sizeof(obd)) == NBT_DIAG_READ);
    assert(!nbt_diag_policy_allows(&policy, 0x40, obdStored, sizeof(obdStored))); // read only
    assert(nbt_diag_policy_allows(&policy, 0x60, obdPending, sizeof(obdPending)) == NBT_DIAG_CODES);
    assert(!nbt_diag_policy_allows(&policy, 0x60, obd, sizeof(obd)));
    assert(!nbt_diag_policy_allows(&policy, 0x40, clear, sizeof(clear)));
    assert(!nbt_diag_policy_allows(&policy, 0x60, read, sizeof(read)));
    assert(!nbt_diag_policy_allows(&policy, 0x13, read, sizeof(read)));
    // Control and drive (bridge 1.9): writes, routines and input/output control,
    // parked unless `drive`; a session with clear or control.
    const uint8_t io[] = {0x2f, 0x60, 0x50, 0x03, 0x01}, ioShort[] = {0x2f, 0x60, 0x50},
                  routineBad[] = {0x31, 0x04, 0x0f, 0x0b};
    assert(nbt_diag_request_class(io, sizeof(io)) == NBT_DIAG_CONTROL);
    assert(!nbt_diag_request_class(ioShort, sizeof(ioShort)));
    assert(!nbt_diag_request_class(routineBad, sizeof(routineBad)));
    assert(nbt_diag_policy_allows(&policy, 0x12, session, sizeof(session)) == NBT_DIAG_SESSION);
    assert(!nbt_diag_policy_allows(&policy, 0x40, session, sizeof(session)));
    assert(!nbt_diag_policy_allows(&policy, 0x12, io, sizeof(io)));
    assert(!nbt_diag_policy_parse("12:read+control,29:clear+drive,40:control+drive", &policy));
    assert(nbt_diag_policy_allows(&policy, 0x12, io, sizeof(io)) == NBT_DIAG_CONTROL);
    assert(nbt_diag_policy_allows(&policy, 0x12, session, sizeof(session)) == NBT_DIAG_SESSION);
    assert(nbt_diag_policy_allows(&policy, 0x29, clear, sizeof(clear)) ==
           (NBT_DIAG_CLEAR | NBT_DIAG_DRIVE));
    assert(!nbt_diag_policy_allows(&policy, 0x29, io, sizeof(io)));
    assert(nbt_diag_policy_allows(&policy, 0x40, write, sizeof(write)) ==
           (NBT_DIAG_CONTROL | NBT_DIAG_DRIVE));
    assert(!nbt_diag_policy_allows(&policy, 0x40, read, sizeof(read)));
    uint8_t wire[NBT_DIAG_WIRE_MAX];
    nbt_diag_request request;
    nbt_diag_reply reply;
    int n = nbt_diag_request_encode(0x12, 0x1234, 0, read, sizeof(read), wire, sizeof(wire));
    assert(n == 9 && !nbt_diag_request_decode(wire, (size_t)n, &request));
    assert(request.ecu == 0x12 && request.id == 0x1234 && request.timeout_ms == 2000 &&
           request.size == 3 && !memcmp(request.uds, read, 3));
    assert(nbt_diag_request_decode(wire, 6, &request)); /* no UDS bytes */
    wire[4] = 0x11, wire[5] = 0x27;                     /* 10001 ms */
    assert(nbt_diag_request_decode(wire, (size_t)n, &request));
    const uint8_t answer[] = {0x62, 0xf4, 0x0c, 0x1a};
    n = nbt_diag_reply_encode(0x12, 7, NBT_DIAG_OK, NBT_DIAG_VIA_HSFZ, answer, sizeof(answer), wire,
                              sizeof(wire));
    assert(n == 10 && !nbt_diag_reply_decode(wire, (size_t)n, &reply));
    assert(reply.status == NBT_DIAG_OK && reply.size == 4 && reply.uds[0] == 0x62);
    n = nbt_diag_reply_encode(0x12, 8, NBT_DIAG_REFUSED, NBT_DIAG_VIA_NONE, NULL, 0, wire,
                              sizeof(wire));
    assert(n == 6 && !nbt_diag_reply_decode(wire, 6, &reply) && reply.status == NBT_DIAG_REFUSED);
    assert(nbt_diag_reply_encode(0x12, 8, NBT_DIAG_REFUSED, 0, answer, 4, wire, sizeof(wire)) < 0);
    assert(nbt_diag_reply_decode(wire, 7, &reply)); /* bytes with a refusal */
    wire[4] = 9;
    assert(nbt_diag_reply_decode(wire, 6, &reply));
    nbt_bridge_requirement need;
    char text[NBT_BRIDGE_TEXT_MAX], *p;
    char record[] = "bridge=1.8\nbridge-uses=diag\nbridge-optional=\nbridge-diag=12:read\n";
    p = record;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && !strcmp(need.diag, "12:read"));
    assert(nbt_bridge_requirement_format(&need, "", text, sizeof(text)) > 0 &&
           strstr(text, "bridge-diag=12:read\n"));
    char old[] = "bridge=1.7\nbridge-uses=diag\nbridge-optional=\nbridge-diag=12:read\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* diag came with 1.8 */
    char missing[] = "bridge=1.8\nbridge-uses=diag\nbridge-optional=\n";
    p = missing;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* diag needs its policy */
    char control18[] = "bridge=1.8\nbridge-uses=diag\nbridge-optional=\nbridge-diag=12:control\n";
    p = control18;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* control came with 1.9 */
    char control19[] = "bridge=1.9\nbridge-uses=diag\nbridge-optional=\nbridge-diag=12:control\n";
    p = control19;
    assert(!nbt_bridge_requirement_parse(&p, "", &need));
    diag_mhd_monitor();
}

/* The gateway other diagnostic tools on the head unit are set to. */
static void gateway_file(void) {
    char path[] = "/tmp/nbt-gateway-XXXXXX", out[48];
    const int fd = mkstemp(path);
    assert(fd >= 0);
    const char *const valid[][2] = {{"169.254.10.3\n", "169.254.10.3"},
                                    {"  10.0.0.2:6811 trailing\r\n", "10.0.0.2:6811"}};
    for (unsigned i = 0; i < 2; ++i) {
        assert(!ftruncate(fd, 0) && pwrite(fd, valid[i][0], strlen(valid[i][0]), 0) > 0);
        assert(nbt::diag::gatewayFromFile(path, out, sizeof(out)) && !strcmp(out, valid[i][1]));
    }
    const char *const invalid[] = {"", "\n", "gateway\n", "300.1.1.1\n", "1.2.3.4:0\n"};
    for (const char *text : invalid) {
        assert(!ftruncate(fd, 0) && (!*text || pwrite(fd, text, strlen(text), 0) > 0));
        assert(!nbt::diag::gatewayFromFile(path, out, sizeof(out)));
    }
    close(fd);
    unlink(path);
    assert(!nbt::diag::gatewayFromFile(path, out, sizeof(out)));
}

/* Background services (bridge 1.9): `service` with `show`, granted with it. */
static void service_declarations(void) {
    nbt_bridge_requirement need;
    nbt_bridge_provider provider;
    nbt_bridge_version grant;
    char error[128], *p;
    char record[] = "bridge=1.9\nbridge-uses=show\nbridge-optional=service\n";
    p = record;
    assert(!nbt_bridge_requirement_parse(&p, "", &need));
    nbt_bridge_current(&provider);
    assert(!nbt_bridge_check(&need, &provider, NULL, &grant, error, sizeof(error)) &&
           !strcmp(grant.caps, "show,service"));
    char old[] = "bridge=1.8\nbridge-uses=show\nbridge-optional=service\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* service came with 1.9 */
    char screenless[] = "bridge=1.9\nbridge-uses=status\nbridge-optional=service\n";
    p = screenless;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* runs in the background already */
}

/* The panel (bridge 1.17): with the focus hold only, and no permission. */
static void panel_declarations(void) {
    nbt_bridge_requirement need;
    char *p;
    char held[] = "bridge=1.17\nbridge-uses=\nbridge-optional=hold,panel\n";
    p = held;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && nbt_permissions(&need) == 0);
    char old[] = "bridge=1.16\nbridge-uses=\nbridge-optional=hold,panel\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* came with 1.17 */
    char shown[] = "bridge=1.17\nbridge-uses=show,panel\nbridge-optional=\n";
    p = shown;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* the manager shows its surface */
}

/* A BMP as LayerManager writes it: `height` rows (negative: top-down), each
 * row's pixels the row's number from the top plus one. */
static size_t capture_bmp(uint8_t *out, int width, int height, unsigned bits) {
    const int tall = height < 0 ? -height : height;
    const size_t rowBytes = (static_cast<size_t>(width) * (bits / 8) + 3) / 4 * 4;
    memset(out, 0, 54);
    out[0] = 'B';
    out[1] = 'M';
    out[10] = 54;
    out[14] = 40;
    for (int i = 0; i < 4; ++i) {
        out[18 + i] = static_cast<uint8_t>(static_cast<uint32_t>(width) >> (8 * i));
        out[22 + i] = static_cast<uint8_t>(static_cast<uint32_t>(height) >> (8 * i));
    }
    out[26] = 1;
    out[28] = static_cast<uint8_t>(bits);
    for (int r = 0; r < tall; ++r) {
        const int top = height < 0 ? r : tall - 1 - r; // the row's place on the panel
        memset(out + 54 + rowBytes * static_cast<size_t>(r), top + 1, rowBytes);
    }
    return 54 + rowBytes * static_cast<size_t>(tall);
}

/* Capture (bridge 1.22): the declaration, the wire, the band kept. */
static void capture_declarations_and_wire(void) {
    nbt_bridge_requirement need;
    char *p;
    char good[] = "bridge=1.22\nbridge-uses=\nbridge-optional=hold,panel,capture\n";
    p = good;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) &&
           nbt_permissions(&need) == NBT_PERM_CAR_DATA);
    char old[] = "bridge=1.21\nbridge-uses=\nbridge-optional=hold,panel,capture\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* came with 1.22 */
    char noPanel[] = "bridge=1.22\nbridge-uses=\nbridge-optional=hold,capture\n";
    p = noPanel;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* only for the panel's holder */

    uint8_t d4[NBT_CAPTURE_WIRE_SIZE];
    nbt_capture_datagram c;
    assert(nbt_capture_wire_encode(NBT_CAPTURE_COPY, 0, d4, sizeof(d4)) == 4 &&
           !nbt_capture_wire_decode(d4, 4, &c) && c.kind == NBT_CAPTURE_COPY);
    assert(nbt_capture_wire_encode(NBT_CAPTURE_COPY, 1, d4, sizeof(d4)) < 0);
    assert(nbt_capture_wire_encode(NBT_CAPTURE_BAR, 1, d4, sizeof(d4)) == 4 &&
           !nbt_capture_wire_decode(d4, 4, &c) && c.argument == 1);
    assert(nbt_capture_wire_encode(NBT_CAPTURE_BAR, 2, d4, sizeof(d4)) < 0);
    assert(nbt_capture_wire_encode(NBT_CAPTURE_COPIED, NBT_CAPTURE_MALFORMED, d4, 4) == 4);
    assert(nbt_capture_wire_encode(NBT_CAPTURE_BAR_SET, NBT_CAPTURE_MALFORMED + 1, d4, 4) < 0);
    assert(nbt_capture_wire_encode(0x03, 0, d4, sizeof(d4)) < 0);
    assert(nbt_capture_wire_encode(NBT_CAPTURE_COPY, 0, d4, 3) < 0);
    assert(nbt_capture_wire_encode(NBT_CAPTURE_COPY, 0, d4, sizeof(d4)) == 4);
    assert(nbt_capture_wire_decode(d4, 3, &c) && nbt_capture_wire_decode(d4, 5, &c));
    d4[3] = 1;
    assert(nbt_capture_wire_decode(d4, 4, &c)); /* the last byte is 0 */
    assert(nbt_capture_band_rows(540) == 64 && nbt_capture_band_rows(480) == 57 &&
           nbt_capture_band_rows(720) == 85 && nbt_capture_band_rows(2) == 1 &&
           nbt_capture_band_rows(0) == 0);

    /* Only the band's rows are left, whichever way the rows are stored. */
    static uint8_t bmp[54 + 1440 * 4 * 540];
    const int heights[] = {540, -540};
    for (unsigned h = 0; h < 2; ++h) {
        for (unsigned bits = 24; bits <= 32; bits += 8) {
            const size_t size = capture_bmp(bmp, 1440, heights[h], bits);
            size_t used = 0;
            int height = 0;
            assert(nbt::process::captureKeepBand(bmp, size, &used, &height) && used == size &&
                   height == 540);
            const size_t rowBytes = 1440 * (bits / 8);
            for (int r = 0; r < 540; ++r) {
                const int top = heights[h] < 0 ? r : 539 - r;
                const uint8_t want = top < 64 ? static_cast<uint8_t>(top + 1) : 0;
                const uint8_t *row = bmp + 54 + rowBytes * static_cast<size_t>(r);
                assert(row[0] == want && row[rowBytes - 1] == want);
            }
        }
    }
    size_t used = 0;
    int height = 0;
    size_t size = capture_bmp(bmp, 1440, 540, 32);
    assert(!nbt::process::captureKeepBand(bmp, size - 1, &used, &height)); /* rows cut short */
    bmp[28] = 16;
    assert(!nbt::process::captureKeepBand(bmp, size, &used, &height));
    size = capture_bmp(bmp, 1440, 540, 32);
    bmp[30] = 3; /* compressed */
    assert(!nbt::process::captureKeepBand(bmp, size, &used, &height));
    size = capture_bmp(bmp, 1440, 540, 32);
    bmp[0] = 'P';
    assert(!nbt::process::captureKeepBand(bmp, size, &used, &height));
    size = capture_bmp(bmp, 5000, 2, 32);
    assert(!nbt::process::captureKeepBand(bmp, size, &used, &height)); /* too wide */
}

/* SOME/IP (bridge 1.18): its policy, a requirement carrying it, its
 * permission and the wire. */
static void someip_declarations_and_wire(void) {
    const char *good[] = {"kombi:b006:0002-0004+0009-000c+000e+0010,kombi:b00e:0001-0005+0007-000b",
                          "kombi:b006:*", "kombi:0000:0000", "kombi:b006:0000-7fff"};
    const char *bad[] = {"",
                         "kombi:B006:*",
                         "kombi:ffff:*",
                         "kombi:b006:",
                         "kombi:b006",
                         "kombi:b06:*",
                         "kombi:b006:0004+0002",
                         "kombi:b006:0002+0003",
                         "kombi:b006:0002-0004+0004",
                         "kombi:b006:0003-0003",
                         "kombi:b006:0004-0002",
                         "kombi:b006:8000",
                         "kombi:b006:2",
                         "kombi:b006:**",
                         "kombi:b006:*+0002",
                         "other:b006:*",
                         ":b006:*",
                         "kombi:b00e:*,kombi:b006:*",
                         "kombi:b006:*,kombi:b006:0002",
                         "kombi:b006:*,",
                         "kombi:0001:*,kombi:0002:*,kombi:0003:*,kombi:0004:*,kombi:0005:*,"
                         "kombi:0006:*,kombi:0007:*,kombi:0008:*,kombi:0009:*",
                         "kombi:b006:0001+0003+0005+0007+0009+000b+000d+000f+0011"};
    nbt_someip_policy policy;
    unsigned i;
    for (i = 0; i < sizeof(good) / sizeof(good[0]); ++i) {
        assert(!nbt_someip_policy_parse(good[i], &policy));
    }
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_someip_policy_parse(bad[i], NULL));
    }
    assert(!nbt_someip_policy_parse(good[0], &policy) && policy.count == 2);
    assert(nbt_someip_policy_has_unit(&policy, NBT_SOMEIP_UNIT_KOMBI) &&
           !nbt_someip_policy_has_unit(&policy, 1));
    assert(nbt_someip_policy_allows(&policy, NBT_SOMEIP_UNIT_KOMBI, 0xB006, 0x0003) &&
           nbt_someip_policy_allows(&policy, NBT_SOMEIP_UNIT_KOMBI, 0xB006, 0x0010) &&
           !nbt_someip_policy_allows(&policy, NBT_SOMEIP_UNIT_KOMBI, 0xB006, 0x0001) &&
           !nbt_someip_policy_allows(&policy, NBT_SOMEIP_UNIT_KOMBI, 0xB006, 0x000D) &&
           nbt_someip_policy_allows(&policy, NBT_SOMEIP_UNIT_KOMBI, 0xB00E, 0x0001) &&
           !nbt_someip_policy_allows(&policy, NBT_SOMEIP_UNIT_KOMBI, 0xB00E, 0x0006) &&
           !nbt_someip_policy_allows(&policy, NBT_SOMEIP_UNIT_KOMBI, 0xB007, 0x0002) &&
           !nbt_someip_policy_allows(&policy, 1, 0xB006, 0x0002));
    assert(nbt_someip_unit_find("kombi", 5) == 0 && nbt_someip_unit_find("kombi", 4) < 0 &&
           !strcmp(nbt_someip_unit_name(0), "kombi") && !nbt_someip_unit_name(1));

    nbt_bridge_requirement need;
    char text[NBT_BRIDGE_TEXT_MAX], *p;
    strcpy(text, "bridge=1.18\nbridge-uses=\nbridge-optional=someip\nbridge-someip=kombi:b006:*\n");
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && !*p &&
           !strcmp(need.someip, "kombi:b006:*") && nbt_permissions(&need) == NBT_PERM_MOST_SEND);
    char out[NBT_BRIDGE_TEXT_MAX];
    assert(nbt_bridge_requirement_format(&need, "new_", out, sizeof(out)) > 0 &&
           strstr(out, "new_bridge-someip=kombi:b006:*\n"));
    const char *refused[] = {
        "bridge=1.17\nbridge-uses=\nbridge-optional=someip\nbridge-someip=kombi:b006:*\n",
        "bridge=1.18\nbridge-uses=\nbridge-optional=someip\n",
        "bridge=1.18\nbridge-uses=\nbridge-optional=\nbridge-someip=kombi:b006:*\n",
        "bridge=1.18\nbridge-uses=\nbridge-optional=someip\nbridge-someip=kombi:b006:8000\n",
        /* after the diagnostics line, never before */
        "bridge=1.18\nbridge-uses=\nbridge-optional=diag,someip\nbridge-someip=kombi:b006:*\n"
        "bridge-diag=12:read\n",
    };
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        strcpy(text, refused[i]);
        p = text;
        assert(nbt_bridge_requirement_parse(&p, "", &need) || *p);
    }

    uint8_t message[NBT_SOMEIP_MESSAGE_HEADER + 2] = {0xB0, 0x06, 0x00, 0x02, 0, 0, 0, 10,   0x12,
                                                      0x34, 0x00, 0x01, 1,    1, 0, 0, 0xAB, 0xCD};
    nbt_someip_header header;
    assert(nbt_someip_message_size(message, 8) == sizeof(message) &&
           !nbt_someip_message_parse(message, sizeof(message), &header) &&
           header.service == 0xB006 && header.method == 2 && header.length == 10 &&
           header.client == 0x1234 && header.session == 1 && header.protocol == 1 &&
           header.type == 0);
    assert(nbt_someip_message_parse(message, sizeof(message) - 1, NULL)); /* cut short */
    uint8_t datagram[NBT_SOMEIP_WIRE_MAX];
    nbt_someip_datagram d;
    int n = nbt_someip_wire_encode(NBT_SOMEIP_SEND, 3, 0, message, sizeof(message), datagram,
                                   sizeof(datagram));
    assert(n == 4 + (int)sizeof(message) && !nbt_someip_wire_decode(datagram, (size_t)n, &d) &&
           d.kind == NBT_SOMEIP_SEND && d.link == 3 && d.size == sizeof(message) &&
           !memcmp(d.payload, message, sizeof(message)));
    assert(nbt_someip_wire_encode(NBT_SOMEIP_SEND, 8, 0, message, sizeof(message), datagram,
                                  sizeof(datagram)) < 0); /* no link 8 */
    assert(nbt_someip_wire_encode(NBT_SOMEIP_SEND, 0, 0, message, sizeof(message) - 1, datagram,
                                  sizeof(datagram)) < 0);
    assert(nbt_someip_wire_encode(NBT_SOMEIP_OPEN, 0, 0, (const uint8_t *)"kombi", 5, datagram,
                                  sizeof(datagram)) == 9);
    assert(nbt_someip_wire_encode(NBT_SOMEIP_OPEN, 0, 0, (const uint8_t *)"Kombi", 5, datagram,
                                  sizeof(datagram)) < 0);
    assert(nbt_someip_wire_encode(NBT_SOMEIP_OPEN, 0, 0, NULL, 0, datagram, sizeof(datagram)) < 0);
    const uint8_t error[4] = {0, 0, 0, 111};
    n = nbt_someip_wire_encode(NBT_SOMEIP_OPENED, 1, NBT_SOMEIP_UNREACHABLE, error, 4, datagram,
                               sizeof(datagram));
    assert(n == 8 && !nbt_someip_wire_decode(datagram, 8, &d) &&
           d.argument == NBT_SOMEIP_UNREACHABLE);
    assert(nbt_someip_wire_encode(NBT_SOMEIP_OPENED, 1, NBT_SOMEIP_OK, error, 4, datagram,
                                  sizeof(datagram)) < 0);
    assert(nbt_someip_wire_encode(NBT_SOMEIP_CLOSED, 1, NBT_SOMEIP_FULL + 1, NULL, 0, datagram,
                                  sizeof(datagram)) < 0);
    assert(nbt_someip_wire_encode(NBT_SOMEIP_CLOSE, 1, 0, NULL, 0, datagram, 3) < 0);
    datagram[0] = 2;
    assert(nbt_someip_wire_decode(datagram, 8, &d)); /* another version */
    const uint8_t unknown[] = {1, 0x04, 0, 0};
    assert(nbt_someip_wire_decode(unknown, sizeof(unknown), &d));
}

/* DSI services (bridge 1.19): the policy, a requirement carrying it, its
 * permissions, and the datagrams. */
static void accessory_declarations_and_wire(void) {
    nbt_bridge_requirement need;
    char text[NBT_BRIDGE_TEXT_MAX], *p = text;
    strcpy(text, "bridge=1.19\nbridge-uses=hold\nbridge-optional=accessory\n");
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && !*p &&
           nbt_permissions(&need) == NBT_PERM_PHONE_NET);
    strcpy(text, "bridge=1.18\nbridge-uses=hold\nbridge-optional=accessory\n");
    p = text;
    assert(nbt_bridge_requirement_parse(&p, "", &need) || *p);

    uint8_t frame[NBT_ACCESSORY_FRAME_MAX];
    nbt_accessory_frame f;
    const uint8_t key[] = "usb1.5.1";
    int n = nbt_accessory_wire_encode(NBT_ACCESSORY_OPEN, 3, 0, 0, key, sizeof(key) - 1, frame,
                                      sizeof(frame));
    assert(n == 12 + (int)sizeof(key) - 1 && nbt_accessory_wire_size(frame) == n - 4 &&
           !nbt_accessory_wire_decode(frame + 4, (size_t)n - 4, &f) &&
           f.kind == NBT_ACCESSORY_OPEN && f.link == 3 && f.size == sizeof(key) - 1 &&
           !nbt_accessory_key_check(f.body, f.size));
    assert(nbt_accessory_wire_decode(frame + 4, 7, &f)); /* no value */
    frame[6] = 4;                                        /* no link 4 */
    assert(nbt_accessory_wire_decode(frame + 4, (size_t)n - 4, &f));
    frame[6] = NBT_ACCESSORY_NO_LINK; /* OPEN names its link */
    assert(nbt_accessory_wire_decode(frame + 4, (size_t)n - 4, &f));
    n = nbt_accessory_wire_encode(NBT_ACCESSORY_SWITCH, NBT_ACCESSORY_NO_LINK, 0, 500, key, 1,
                                  frame, sizeof(frame));
    assert(nbt_accessory_wire_decode(frame + 4, (size_t)n - 4, &f)); /* SWITCH takes no body */
    n = nbt_accessory_wire_encode(NBT_ACCESSORY_DATA, 0, 0, 0x01020304u, NULL, 0, frame,
                                  sizeof(frame));
    assert(!nbt_accessory_wire_decode(frame + 4, (size_t)n - 4, &f) && f.value == 0x01020304u &&
           !f.size);
    frame[4] = 2; /* version */
    assert(nbt_accessory_wire_decode(frame + 4, (size_t)n - 4, &f));
    static uint8_t big[NBT_ACCESSORY_BODY_MAX + 1];
    assert(nbt_accessory_wire_encode(NBT_ACCESSORY_WRITE, 0, 0, 0, big, sizeof(big), frame,
                                     sizeof(frame)) < 0 &&
           nbt_accessory_wire_encode(NBT_ACCESSORY_WRITE, 0, 0, 0, big, sizeof(big) - 1, frame,
                                     sizeof(frame)) == NBT_ACCESSORY_FRAME_MAX);
    const uint8_t head[4] = {0, 1, 0, 9};
    assert(nbt_accessory_wire_size(head) < 0);
    const uint8_t keys[][8] = {"usb 1", "usb/1", ""};
    for (unsigned i = 0; i < 3; ++i) {
        assert(nbt_accessory_key_check(keys[i], strlen((const char *)keys[i])));
    }

    const char *fields[NBT_ACCESSORY_FIELDS];
    const uint8_t identity[] = "Maker\0Model\0Desc\0"
                               "1.0\0https://x\0\0";
    assert(!nbt_accessory_identity_parse(identity, sizeof(identity) - 1, fields) &&
           !strcmp(fields[0], "Maker") && !strcmp(fields[3], "1.0") && !fields[5][0]);
    assert(nbt_accessory_identity_parse(identity, sizeof(identity) - 2, fields)); /* no NUL */
    assert(nbt_accessory_identity_parse(identity, sizeof(identity), fields));     /* a 7th */
    uint8_t control[] = "Ma\x01ker\0Model\0Desc\0"
                        "1.0\0https://x\0\0";
    assert(nbt_accessory_identity_parse(control, sizeof(control) - 1, fields));
}

static void dsi_declarations_and_wire(void) {
    const char *good[] = {
        "BSS_GAP.SGBluetoothGap:35.0:13+18+2e-2f:80000000-80000001+80000007-8000000b,"
        "Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio:1.0:3-4:-",
        "A.B:0.0:-:-", "a_1.B_2:255.255:0:ffffffff", "A.B:1.0:0-ffffffff:-",
        "A.B:1.0:1+3+5+7+9+b+d+f:-"};
    const char *bad[] = {"",
                         "A.B",
                         "A.B:1.0",
                         "A.B:1.0:-",
                         "A.B:1:-:-",
                         "A.B:1.0.0:-:-",
                         "A.B:01.0:-:-",
                         "A.B:256.0:-:-",
                         "A.B:1.0:13:",
                         "A.B:1.0:013:-",
                         "A.B:1.0:1A:-",
                         "A.B:1.0:100000000:-",
                         "A.B:1.0:4+2:-",
                         "A.B:1.0:2+3:-",
                         "A.B:1.0:2-4+4:-",
                         "A.B:1.0:3-3:-",
                         "A.B:1.0:+3:-",
                         "A.B:1.0:3+:-",
                         "A.B:1.0:1+3+5+7+9+b+d+f+11:-",
                         "AB:1.0:-:-",
                         ".B:1.0:-:-",
                         "A.:1.0:-:-",
                         "A.B.C:1.0:-:-",
                         "A-B.C:1.0:-:-",
                         "MOSTSubSystem.DSYSMOSTServer:4.5:2:-",
                         "B.B:1.0:-:-,A.B:1.0:-:-",
                         "A.B:1.0:-:-,A.B:2.0:-:-",
                         "A.B:1.0:-:-,",
                         "A.A:1.0:-:-,A.B:1.0:-:-,A.C:1.0:-:-,A.D:1.0:-:-,A.E:1.0:-:-,A.F:1.0:-:-,"
                         "A.G:1.0:-:-",
                         "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA.B:1.0:-:-"};
    nbt_dsi_policy policy;
    unsigned i;
    for (i = 0; i < sizeof(good) / sizeof(good[0]); ++i) {
        assert(!nbt_dsi_policy_parse(good[i], &policy));
    }
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_dsi_policy_parse(bad[i], NULL));
    }
    assert(!nbt_dsi_policy_parse(good[0], &policy) && policy.count == 2);
    const nbt_dsi_rule *gap = nbt_dsi_policy_find(&policy, "BSS_GAP.SGBluetoothGap", 22);
    assert(gap && gap->major == 35 && gap->minor == 0 && gap->role_length == 7 &&
           !nbt_dsi_policy_find(&policy, "BSS_GAP.SGBluetoothGa", 21) &&
           !nbt_dsi_policy_find(&policy, "BSS_GAP.SGBluetoothGapX", 23));
    assert(nbt_dsi_rule_allows_request(gap, 0x13) && nbt_dsi_rule_allows_request(gap, 0x2f) &&
           !nbt_dsi_rule_allows_request(gap, 0x14) && !nbt_dsi_rule_allows_request(gap, 0x30) &&
           nbt_dsi_rule_allows_notification(gap, 0x8000000a) &&
           !nbt_dsi_rule_allows_notification(gap, 0x80000002) &&
           !nbt_dsi_rule_allows_request(NULL, 0x13));
    const nbt_dsi_rule *voice = &policy.rules[1];
    assert(nbt_dsi_rule_allows_request(voice, 3) && !nbt_dsi_rule_allows_notification(voice, 3));
    assert(!nbt_dsi_policy_parse(good[2], &policy) && policy.rules[0].major == 255 &&
           nbt_dsi_rule_allows_notification(&policy.rules[0], 0xFFFFFFFFu) &&
           nbt_dsi_rule_allows_request(&policy.rules[0], 0));

    nbt_bridge_requirement need;
    char text[NBT_BRIDGE_TEXT_MAX], *p;
    strcpy(text, "bridge=1.19\nbridge-uses=\nbridge-optional=dsi\nbridge-dsi=A.B:1.0:3:-\n");
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && !*p &&
           !strcmp(need.dsi, "A.B:1.0:3:-") &&
           nbt_permissions(&need) == (NBT_PERM_MOST_SEND | NBT_PERM_MOST_READ));
    char out[NBT_BRIDGE_TEXT_MAX];
    assert(nbt_bridge_requirement_format(&need, "new_", out, sizeof(out)) > 0 &&
           strstr(out, "new_bridge-dsi=A.B:1.0:3:-\n"));
    const char *refused[] = {
        "bridge=1.18\nbridge-uses=\nbridge-optional=dsi\nbridge-dsi=A.B:1.0:3:-\n",
        "bridge=1.19\nbridge-uses=\nbridge-optional=dsi\n",
        "bridge=1.19\nbridge-uses=\nbridge-optional=\nbridge-dsi=A.B:1.0:3:-\n",
        "bridge=1.19\nbridge-uses=\nbridge-optional=dsi\nbridge-dsi=A.B:1.0:03:-\n",
        /* after the SOME/IP line, never before */
        "bridge=1.19\nbridge-uses=\nbridge-optional=dsi,someip\nbridge-dsi=A.B:1.0:3:-\n"
        "bridge-someip=kombi:b006:*\n",
    };
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        strcpy(text, refused[i]);
        p = text;
        assert(nbt_bridge_requirement_parse(&p, "", &need) || *p);
    }

    uint8_t datagram[NBT_DSI_WIRE_MAX];
    nbt_dsi_datagram d;
    const uint8_t name[] = "BSS_GAP.SGBluetoothGap";
    int n = nbt_dsi_wire_encode(NBT_DSI_OPEN, 7, 0, 0, 0, 0, name, sizeof(name) - 1, datagram,
                                sizeof(datagram));
    assert(n == 4 + (int)sizeof(name) - 1 && !nbt_dsi_wire_decode(datagram, (size_t)n, &d) &&
           d.kind == NBT_DSI_OPEN && d.client == 7 && d.size == sizeof(name) - 1 &&
           !memcmp(d.body, name, d.size));
    const char *names[] = {"A", "A.", ".B", "A.B.C", "A-B.C", "A.B "};
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        assert(nbt_dsi_wire_encode(NBT_DSI_OPEN, 0, 0, 0, 0, 0, (const uint8_t *)names[i],
                                   strlen(names[i]), datagram, sizeof(datagram)) < 0);
    }
    assert(nbt_dsi_wire_encode(NBT_DSI_OPEN, 8, 0, 0, 0, 0, name, 3, datagram, sizeof(datagram)) <
           0); /* no client 8 */
    const uint8_t body[3] = {1, 2, 3};
    n = nbt_dsi_wire_encode(NBT_DSI_REQUEST, 1, 0, 0x2e, 0, 0, body, 3, datagram, sizeof(datagram));
    assert(n == 11 && datagram[4] == 0 && datagram[7] == 0x2e &&
           !nbt_dsi_wire_decode(datagram, (size_t)n, &d) && d.kind == NBT_DSI_REQUEST &&
           d.id == 0x2e && d.size == 3 && !memcmp(d.body, body, 3));
    assert(!nbt_dsi_wire_decode(datagram, 8, &d) && !d.size && !d.body); /* no bytes */
    assert(nbt_dsi_wire_decode(datagram, 7, &d));                        /* no id */
    n = nbt_dsi_wire_encode(NBT_DSI_NOTIFY, 1, 0, 0x80000001u, 0, 0, NULL, 0, datagram,
                            sizeof(datagram));
    assert(n == 8 && !nbt_dsi_wire_decode(datagram, 8, &d) && d.id == 0x80000001u);
    assert(nbt_dsi_wire_encode(NBT_DSI_NOTIFY, 1, 0, 1, 0, 0, body, 3, datagram, sizeof(datagram)) <
           0);
    n = nbt_dsi_wire_encode(NBT_DSI_DATA, 2, 0, 0x80000028u, 0x101, 9, body, 3, datagram,
                            sizeof(datagram));
    assert(n == 19 && !nbt_dsi_wire_decode(datagram, (size_t)n, &d) && d.type == 0x101 &&
           d.id == 0x80000028u && d.sequence == 9 && d.size == 3);
    assert(nbt_dsi_wire_decode(datagram, 15, &d)); /* cut in its header */
    static uint8_t large[NBT_DSI_WIRE_BODY_MAX + 1];
    assert(nbt_dsi_wire_encode(NBT_DSI_DATA, 2, 0, 1, 1, 1, large, sizeof(large), datagram,
                               sizeof(datagram)) < 0);
    assert(nbt_dsi_wire_encode(NBT_DSI_DATA, 2, 0, 1, 1, 1, large, sizeof(large) - 1, datagram,
                               sizeof(datagram)) == (int)NBT_DSI_WIRE_MAX);
    assert(nbt_dsi_wire_encode(NBT_DSI_DATA, 2, 0, 1, 1, 1, large, 4, datagram, 19) < 0);
    n = nbt_dsi_wire_encode(NBT_DSI_REFUSED, 3, NBT_DSI_NO_REQUEST, 0x14, 0, 0, NULL, 0, datagram,
                            sizeof(datagram));
    assert(n == 8 && !nbt_dsi_wire_decode(datagram, 8, &d) && d.argument == NBT_DSI_NO_REQUEST &&
           d.id == 0x14);
    assert(nbt_dsi_wire_decode(datagram, 4, &d)); /* refused without its id */
    n = nbt_dsi_wire_encode(NBT_DSI_REFUSED, 0, NBT_DSI_MALFORMED, 0, 0, 0, NULL, 0, datagram,
                            sizeof(datagram));
    assert(n == 4 && !nbt_dsi_wire_decode(datagram, 4, &d) && d.argument == NBT_DSI_MALFORMED);
    assert(nbt_dsi_wire_encode(NBT_DSI_REFUSED, 0, NBT_DSI_OK, 1, 0, 0, NULL, 0, datagram,
                               sizeof(datagram)) < 0);
    assert(nbt_dsi_wire_encode(NBT_DSI_OPENED, 0, NBT_DSI_BUSY, 0, 0, 0, NULL, 0, datagram,
                               sizeof(datagram)) == 4);
    assert(nbt_dsi_wire_encode(NBT_DSI_OPENED, 0, NBT_DSI_NO_REQUEST, 0, 0, 0, NULL, 0, datagram,
                               sizeof(datagram)) < 0);
    const uint8_t states[][4] = {
        {1, NBT_DSI_ATTACHED, 0, 0}, {1, NBT_DSI_DETACHED, 5, 0}, {1, NBT_DSI_CLOSE, 5, 0}};
    for (i = 0; i < 3; ++i) {
        assert(!nbt_dsi_wire_decode(states[i], 4, &d) && d.kind == states[i][1]);
    }
    const uint8_t wrong[][5] = {{2, NBT_DSI_ATTACHED, 0, 0, 0},
                                {1, NBT_DSI_ATTACHED, 0, 1, 0},
                                {1, 0x05, 0, 0, 0},
                                {1, NBT_DSI_CLOSE, 8, 0, 0}};
    for (i = 0; i < 4; ++i) {
        assert(nbt_dsi_wire_decode(wrong[i], 4, &d));
    }
    const uint8_t extra[] = {1, NBT_DSI_ATTACHED, 0, 0, 9};
    assert(nbt_dsi_wire_decode(extra, sizeof(extra), &d));
}

/* The microphone (bridge 1.16): for an application with a screen, shown as
 * a permission; its requests, states and samples. */
static void mic_declarations_and_wire(void) {
    nbt_bridge_requirement need;
    char *p;
    char held[] = "bridge=1.16\nbridge-uses=\nbridge-optional=hold,mic\n";
    p = held;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) &&
           nbt_permissions(&need) == NBT_PERM_MICROPHONE);
    char shown[] = "bridge=1.16\nbridge-uses=show,mic\nbridge-optional=\n";
    p = shown;
    assert(!nbt_bridge_requirement_parse(&p, "", &need));
    char old[] = "bridge=1.15\nbridge-uses=show\nbridge-optional=mic\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* came with 1.16 */
    char screenless[] = "bridge=1.16\nbridge-uses=status\nbridge-optional=mic\n";
    p = screenless;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* never on screen */

    uint8_t request[NBT_MIC_WIRE_REQUEST_SIZE];
    int on = -1;
    assert(nbt_mic_wire_request_encode(1, request, sizeof(request)) == 4 &&
           !nbt_mic_wire_request_decode(request, sizeof(request), &on) && on == 1);
    assert(nbt_mic_wire_request_encode(2, request, sizeof(request)) < 0);
    request[3] = 1;
    assert(nbt_mic_wire_request_decode(request, sizeof(request), &on));

    uint8_t datagram[NBT_MIC_WIRE_MAX + 2];
    nbt_mic_wire_header h, back;
    memset(&h, 0, sizeof(h));
    h.on = 1;
    h.rate = 16000;
    h.samples = 3;
    h.sequence = 7;
    assert(nbt_mic_wire_encode(&h, datagram, sizeof(datagram)) == 12);
    const int16_t pcm[3] = {1, -2, 300};
    memcpy(datagram + 12, pcm, sizeof(pcm));
    assert(!nbt_mic_wire_decode(datagram, 18, &back) && back.on == 1 && back.rate == 16000 &&
           back.samples == 3 && back.sequence == 7);
    assert(nbt_mic_wire_decode(datagram, 17, &back)); /* the samples' size */
    nbt::mic::Input input;
    int16_t got[4];
    size_t count = 0;
    assert(input.feed(datagram, 18, got, 4, &count) && count == 3 && got[2] == 300 && input.on() &&
           input.rate() == 16000);
    h.sequence = 9; /* one lost */
    assert(nbt_mic_wire_encode(&h, datagram, sizeof(datagram)) == 12);
    assert(input.feed(datagram, 18, got, 4, &count) && input.lost() == 1);
    memset(&h, 0, sizeof(h));
    h.reason = NBT_MIC_OFF_NOT_SHOWN;
    h.sequence = 10;
    assert(nbt_mic_wire_encode(&h, datagram, sizeof(datagram)) == 12);
    assert(input.feed(datagram, 12, got, 4, &count) && count == 0 && !input.on() &&
           input.reason() == NBT_MIC_OFF_NOT_SHOWN);
    h.samples = 1; /* off with samples */
    assert(nbt_mic_wire_encode(&h, datagram, sizeof(datagram)) < 0);
    h.samples = 0;
    h.reason = 3;
    assert(nbt_mic_wire_encode(&h, datagram, sizeof(datagram)) < 0);
}

/* Phone companions (bridge 1.9, docs/companion-bridge.md): the declaration,
 * the page's frame, the event lines and the files the worker keeps. */
static void companion_declarations_and_files(void) {
    nbt_bridge_requirement need;
    char error[128], *p;
    char record[] = "bridge=1.9\nbridge-uses=status\nbridge-optional=companion\n";
    p = record;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) &&
           nbt_permissions(&need) == NBT_PERM_COMPANION);
    char old[] = "bridge=1.8\nbridge-uses=status\nbridge-optional=companion\n";
    p = old;
    assert(nbt_bridge_requirement_parse(&p, "", &need)); /* came with 1.9 */
    (void)error;
    uint64_t sequence = 0;
    const char page[] = "12\ntitle\tBoost\nbutton\tgo\tGo\n";
    assert(!nbt_companion_page_check(page, strlen(page), &sequence) && sequence == 12);
    const char *const badPages[] = {"",          "\n",          "012\ntext\ta\n", "1\ntext\ta",
                                    "x\ntext\n", "1\n\ntext\n", "1\ntext\x01\n",  "1 \n"};
    for (const char *bad : badPages) {
        assert(nbt_companion_page_check(bad, strlen(bad), &sequence));
    }
    char big[NBT_COMPANION_PAGE_MAX + 2];
    memset(big, 'a', sizeof(big));
    memcpy(big, "1\n", 2);
    big[NBT_COMPANION_PAGE_MAX - 1] = '\n';
    assert(!nbt_companion_page_check(big, NBT_COMPANION_PAGE_MAX, &sequence));
    big[NBT_COMPANION_PAGE_MAX] = '\n';
    assert(nbt_companion_page_check(big, NBT_COMPANION_PAGE_MAX + 1, &sequence));
    char widgets[256] = "1\n";
    for (unsigned i = 0; i < NBT_COMPANION_WIDGETS_MAX + 1; ++i) {
        strcat(widgets, "t\n");
    }
    assert(nbt_companion_page_check(widgets, strlen(widgets), &sequence)); /* 33 */
    assert(!nbt_companion_page_check(widgets, strlen(widgets) - 2, &sequence));
    char line[NBT_COMPANION_EVENT_LINE_MAX + 1], id[NBT_COMPANION_ID_MAX + 1],
        value[NBT_COMPANION_VALUE_MAX + 1];
    assert(nbt_companion_event_format(3, "mode", "fast", line, sizeof(line)) == 12 &&
           !strcmp(line, "3\tmode\tfast\n"));
    assert(!nbt_companion_event_parse(line, 12, &sequence, id, value) && sequence == 3 &&
           !strcmp(id, "mode") && !strcmp(value, "fast"));
    assert(!nbt_companion_event_parse("4\tgo\t\n", 6, &sequence, id, value) && !value[0]);
    const char *const badEvents[] = {"4\tGo\t\n", "4\tgo\n",  "4\tgo\ta,b\n",  "04\tgo\t\n",
                                     "\tgo\t\n",  "4\t\t1\n", "4\tgo\t1\t2\n", "4\tgo\t1"};
    for (const char *bad : badEvents) {
        assert(nbt_companion_event_parse(bad, strlen(bad), &sequence, id, value));
    }
    assert(nbt_companion_event_format(1, "go", "a,b", line, sizeof(line)) == -1);
    assert(nbt_companion_event_format(1, "a-very-long-identifier-25", "", line, sizeof(line)) ==
           -1);
    /* The worker's files: events numbered on, the last 16 kept; pages checked. */
    char dir[] = "/tmp/nbt-companion-XXXXXX", path[256], out[NBT_COMPANION_PAGE_MAX + 1];
    assert(mkdtemp(dir));
    assert(nbt::process::companionPageRead(dir, "test", out, sizeof(out)) == 0);
    for (unsigned i = 0; i < 20; ++i) {
        assert(!nbt::process::companionEventAdd(dir, "test", "go", i % 2 ? "1" : "0"));
    }
    assert(nbt::process::companionEventAdd(dir, "test", "Go", "") == -1);
    assert(nbt::process::companionEventAdd(dir, "manager", "go", "") == -1);
    assert(!nbt::process::companionEventsPath(dir, "test", path, sizeof(path)));
    FILE *events = fopen(path, "r");
    assert(events);
    unsigned count = 0;
    while (fgets(line, sizeof(line), events)) {
        assert(!nbt_companion_event_parse(line, strlen(line), &sequence, id, value) &&
               sequence == 5 + count++);
    }
    fclose(events);
    assert(count == NBT_COMPANION_EVENTS_MAX);
    snprintf(path, sizeof(path), "%s/nbt-bridge1-test.page", dir);
    FILE *written = fopen(path, "w");
    assert(written && fputs(page, written) >= 0 && !fclose(written));
    assert(nbt::process::companionPageRead(dir, "test", out, sizeof(out)) ==
               static_cast<int>(strlen(page)) &&
           !memcmp(out, page, strlen(page)));
    written = fopen(path, "w");
    assert(written && fputs("x\n", written) >= 0 && !fclose(written));
    assert(nbt::process::companionPageRead(dir, "test", out, sizeof(out)) == 0);
    nbt::process::companionRemove(dir, "test");
    assert(access(path, F_OK) && !rmdir(dir));
}

/* A classic BPF interpreter for what tapFilter emits: loads past the frame
 * reject, as the kernel's do. */
static uint32_t run_tap_filter(const nbt::process::TapInsn *prog, unsigned length, const uint8_t *p,
                               size_t size) {
    uint32_t a = 0, x = 0;
    for (unsigned pc = 0; pc < length; ++pc) {
        const nbt::process::TapInsn &i = prog[pc];
        switch (i.code) {
        case 0x28:
            if (i.k + 2 > size) {
                return 0;
            }
            a = (uint32_t)(p[i.k] << 8 | p[i.k + 1]);
            break;
        case 0x30:
            if (i.k + 1 > size) {
                return 0;
            }
            a = p[i.k];
            break;
        case 0xb1:
            if (i.k + 1 > size) {
                return 0;
            }
            x = 4u * (p[i.k] & 0x0fu);
            break;
        case 0x48:
            if (x + i.k + 2 > size) {
                return 0;
            }
            a = (uint32_t)(p[x + i.k] << 8 | p[x + i.k + 1]);
            break;
        case 0x15:
            pc += a == i.k ? i.jt : i.jf;
            break;
        case 0x45:
            pc += (a & i.k) ? i.jt : i.jf;
            break;
        case 0x06:
            return i.k;
        default:
            assert(!"unknown BPF instruction");
        }
        assert(pc < length);
    }
    assert(!"ran off the filter");
    return 0;
}

/* An Ethernet frame holding an IPv4 UDP datagram; `tag` adds a VLAN tag,
 * `options` IP option words. */
static size_t udp_frame(uint8_t *out, bool tag, unsigned options, uint8_t protocol,
                        uint16_t fragment, uint16_t sport, uint16_t dport, const char *body) {
    size_t at = 12;
    memset(out, 0, 12);
    if (tag) {
        out[at++] = 0x81;
        out[at++] = 0x00;
        out[at++] = 0x00;
        out[at++] = 73;
    }
    out[at++] = 0x08;
    out[at++] = 0x00;
    const size_t ip = at, header = 20 + 4 * options, n = strlen(body);
    const size_t total = header + 8 + n;
    memset(out + ip, 0, header);
    out[ip] = (uint8_t)(0x40 | (header / 4));
    out[ip + 2] = (uint8_t)(total >> 8);
    out[ip + 3] = (uint8_t)total;
    out[ip + 6] = (uint8_t)(fragment >> 8);
    out[ip + 7] = (uint8_t)fragment;
    out[ip + 8] = 64;
    out[ip + 9] = protocol;
    const uint8_t from[4] = {160, 48, 199, 21}, to[4] = {160, 48, 199, 16};
    memcpy(out + ip + 12, from, 4);
    memcpy(out + ip + 16, to, 4);
    uint8_t *udp = out + ip + header;
    udp[0] = (uint8_t)(sport >> 8);
    udp[1] = (uint8_t)sport;
    udp[2] = (uint8_t)(dport >> 8);
    udp[3] = (uint8_t)dport;
    udp[4] = (uint8_t)((8 + n) >> 8);
    udp[5] = (uint8_t)(8 + n);
    udp[6] = udp[7] = 0;
    memcpy(udp + 8, body, n);
    return ip + total;
}

/* An Ethernet frame holding an IPv4 TCP segment to `dport`, its data offset
 * `words` 32-bit words. */
static size_t tcp_frame(uint8_t *out, bool tag, uint16_t dport, unsigned words, const char *body) {
    const size_t n = strlen(body);
    size_t at = udp_frame(out, tag, 0, 6, 0x4000, 49200, dport, "");
    const size_t ip = at - 28, tcpHeader = 4 * (words < 5 ? 5 : words);
    const size_t total = 20 + tcpHeader + n;
    uint8_t *tcp = out + ip + 20;
    memset(tcp + 4, 0, tcpHeader - 4);
    tcp[12] = (uint8_t)(words << 4);
    tcp[13] = 0x18; /* PSH, ACK */
    memcpy(tcp + tcpHeader, body, n);
    out[ip + 2] = (uint8_t)(total >> 8);
    out[ip + 3] = (uint8_t)total;
    at = ip + total;
    return at;
}

static void car_link_declarations_and_wire(void) {
    /* wifi: an answer round trip, its limits, the question. */
    nbt_wifi_ap ap, back;
    memset(&ap, 0, sizeof(ap));
    ap.network = NBT_WIFI_HOTSPOT;
    ap.up = NBT_WIFI_UP;
    strcpy(ap.ssid, "Car CarPlay");
    ap.passes = 2;
    strcpy(ap.pass[0], "newsecret1");
    strcpy(ap.pass[1], "oldsecret2");
    const uint8_t bssid[6] = {2, 0x11, 0x22, 0x33, 0x44, 0x55}, ip[4] = {192, 168, 9, 1};
    memcpy(ap.bssid, bssid, 6);
    memcpy(ap.ip, ip, 4);
    strcpy(ap.ifname, "uap0");
    uint8_t wire[NBT_WIFI_WIRE_MAX];
    uint8_t kind = 0, network = 9;
    int n = nbt_wifi_wire_answer(&ap, wire, sizeof(wire));
    assert(n == 4 + 1 + 11 + 1 + 1 + 10 + 1 + 10 + 6 + 4 + 1 + 4);
    assert(!nbt_wifi_wire_decode(wire, (size_t)n, &kind, &network, &back) && kind == NBT_WIFI_AP &&
           network == NBT_WIFI_HOTSPOT && back.up == NBT_WIFI_UP &&
           !strcmp(back.ssid, "Car CarPlay") && back.passes == 2 &&
           !strcmp(back.pass[0], "newsecret1") && !strcmp(back.pass[1], "oldsecret2") &&
           !memcmp(back.bssid, bssid, 6) && !memcmp(back.ip, ip, 4) &&
           !strcmp(back.ifname, "uap0"));
    for (int cut = 4; cut < n; ++cut) {
        assert(nbt_wifi_wire_decode(wire, (size_t)cut, &kind, &network, &back));
    }
    wire[n] = 0;
    assert(nbt_wifi_wire_decode(wire, (size_t)n + 1, &kind, &network, &back)); /* trailing byte */
    assert(nbt_wifi_wire_answer(&ap, wire, (size_t)n - 1) < 0);
    nbt_wifi_ap bad = ap;
    strcpy(bad.pass[1], "short"); /* WPA2: 8-63 */
    assert(nbt_wifi_wire_answer(&bad, wire, sizeof(wire)) < 0);
    bad = ap;
    bad.passes = 3;
    assert(nbt_wifi_wire_answer(&bad, wire, sizeof(wire)) < 0);
    bad = ap;
    bad.network = 2;
    assert(nbt_wifi_wire_answer(&bad, wire, sizeof(wire)) < 0);
    bad = ap;
    bad.passes = 0;
    bad.ssid[0] = 0; /* nothing known yet still answers */
    n = nbt_wifi_wire_answer(&bad, wire, sizeof(wire));
    assert(n > 0 && !nbt_wifi_wire_decode(wire, (size_t)n, &kind, &network, &back) &&
           !back.ssid[0] && !back.passes);
    n = nbt_wifi_wire_ask(NBT_WIFI_DIRECT, wire, sizeof(wire));
    assert(n == 4 && !nbt_wifi_wire_decode(wire, 4, &kind, &network, NULL) &&
           kind == NBT_WIFI_ASK && network == NBT_WIFI_DIRECT);
    assert(nbt_wifi_wire_ask(2, wire, sizeof(wire)) < 0);
    wire[0] = 2;
    assert(nbt_wifi_wire_decode(wire, 4, &kind, &network, NULL)); /* another version */

    /* wifi: the CarPlay hotspot as iap2.cfg and iap2_Wifi.cfg keep it. */
    char ssid[nbt::worker::kWifiSsidMax + 1], pass[nbt::worker::kWifiPassMax + 1];
    const char cfg[] = "[accessory]\nSSID=not this\n[WiFi]\n; comment\n# SSID=nor this\n"
                       "SSID = Car CarPlay \nPassphrase=newsecret1\r\n[Other]\nPassphrase=x\n";
    assert(nbt::worker::hotspotFromCarplayConfig(cfg, strlen(cfg), ssid, pass) &&
           !strcmp(ssid, "Car CarPlay") && !strcmp(pass, "newsecret1"));
    const char noPass[] = "[WiFi]\nSSID=Car\n";
    assert(!nbt::worker::hotspotFromCarplayConfig(noPass, strlen(noPass), ssid, pass));
    const char shortPass[] = "[WiFi]\nSSID=Car\nPassphrase=short\n";
    assert(!nbt::worker::hotspotFromCarplayConfig(shortPass, strlen(shortPass), ssid, pass));
    const char noSection[] = "SSID=Car\nPassphrase=newsecret1\n";
    assert(!nbt::worker::hotspotFromCarplayConfig(noSection, strlen(noSection), ssid, pass));

    /* spp: every kind round trips; anything else is refused. */
    uint8_t d4[NBT_SPP_WIRE_SIZE];
    nbt_spp_datagram s;
    assert(nbt_spp_wire_encode(NBT_SPP_OPEN, 7, 0, d4, sizeof(d4)) == 4 &&
           !nbt_spp_wire_decode(d4, 4, &s) && s.kind == NBT_SPP_OPEN && s.node == 7);
    assert(nbt_spp_wire_encode(NBT_SPP_OPEN, 8, 0, d4, sizeof(d4)) < 0);
    assert(nbt_spp_wire_encode(NBT_SPP_NODES_KIND, 0, 0xa5, d4, sizeof(d4)) == 4 &&
           !nbt_spp_wire_decode(d4, 4, &s) && s.argument == 0xa5);
    assert(nbt_spp_wire_encode(NBT_SPP_OPENED, 1, NBT_SPP_MALFORMED, d4, sizeof(d4)) == 4);
    assert(nbt_spp_wire_encode(NBT_SPP_OPENED, 1, NBT_SPP_MALFORMED + 1, d4, sizeof(d4)) < 0);
    assert(nbt_spp_wire_encode(0x03, 0, 0, d4, sizeof(d4)) < 0);
    assert(nbt_spp_wire_encode(NBT_SPP_LIST, 0, 0, d4, 3) < 0);
    assert(nbt_spp_wire_encode(NBT_SPP_LIST, 0, 0, d4, sizeof(d4)) == 4);
    assert(nbt_spp_wire_decode(d4, 3, &s) && nbt_spp_wire_decode(d4, 5, &s));
    char node[64];
    assert(nbt::process::sppNodePath(7, node, sizeof(node)) && !strcmp(node, "/dev/btspp7") &&
           !nbt::process::sppNodePath(8, node, sizeof(node)) &&
           !nbt::process::sppNodePath(0, node, 6));

    /* tap: the policy. */
    const char *good[] = {
        "udp:30567@vlan73", "udp:1@a,udp:65535@en0",
        "udp:30567@vlan73,udp:30567@vlan74,udp:30568@vlan73,udp:9@abcdefghijklmno",
        "udp:30567@vlan73,tcp:30567@vlan73"};
    const char *refused[] = {"",
                             "udp:0@a",
                             "udp:65536@a",
                             "udp:030567@vlan73",
                             "sctp:30567@vlan73",
                             "TCP:30567@vlan73",
                             "tcp:30567@vlan73,tcp:30567@vlan73",
                             "udp:30567@",
                             "udp:30567",
                             "udp:@vlan73",
                             "udp:30567@Vlan73",
                             "udp:30567@7vlan",
                             "udp:30567@vlan-73",
                             "udp:30567@abcdefghijklmnop",
                             "udp:30567@vlan73,",
                             ",udp:30567@vlan73",
                             "udp:30567@vlan73,udp:30567@vlan73",
                             "udp:1@a,udp:2@a,udp:3@a,udp:4@a,udp:5@a"};
    nbt_tap_policy policy;
    unsigned i;
    for (i = 0; i < sizeof(good) / sizeof(good[0]); ++i) {
        assert(!nbt_tap_policy_parse(good[i], &policy));
    }
    for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
        assert(nbt_tap_policy_parse(refused[i], NULL));
    }
    char longest[NBT_TAP_POLICY_MAX + 2];
    memset(longest, 'a', sizeof(longest));
    longest[sizeof(longest) - 1] = 0;
    memcpy(longest, "udp:1@", 6);
    assert(nbt_tap_policy_parse(longest, NULL));
    assert(!nbt_tap_policy_parse(good[2], &policy) && policy.count == 4 &&
           policy.rules[0].protocol == NBT_TAP_UDP && policy.rules[0].port == 30567 &&
           !strcmp(policy.rules[0].ifname, "vlan73") && policy.rules[3].port == 9 &&
           !strcmp(policy.rules[3].ifname, "abcdefghijklmno"));
    assert(!nbt_tap_policy_parse(good[3], &policy) && policy.count == 2 &&
           policy.rules[1].protocol == NBT_TAP_TCP && policy.rules[1].port == 30567);

    /* Declarations: bridge 1.21, the policy with `tap` only, after DSI's line;
     * `wifi` and `spp` with the phone's network, `tap` with reading. */
    nbt_bridge_requirement need;
    char text[NBT_BRIDGE_TEXT_MAX], out[NBT_BRIDGE_TEXT_MAX], *p;
    strcpy(text, "bridge=1.21\nbridge-uses=\nbridge-optional=dsi,wifi,spp,tap\n"
                 "bridge-dsi=A.B:1.0:3:-\nbridge-tap=udp:30567@vlan73\n");
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && !*p &&
           !strcmp(need.tap, "udp:30567@vlan73") && nbt_bridge_requirement_valid(&need) &&
           nbt_permissions(&need) ==
               (NBT_PERM_MOST_SEND | NBT_PERM_MOST_READ | NBT_PERM_PHONE_NET));
    assert(nbt_bridge_requirement_format(&need, "new_", out, sizeof(out)) > 0 &&
           strstr(out, "new_bridge-dsi=A.B:1.0:3:-\nnew_bridge-tap=udp:30567@vlan73\n"));
    strcpy(text, "bridge=1.21\nbridge-uses=wifi\nbridge-optional=\n");
    p = text;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && nbt_bridge_requirement_valid(&need) &&
           nbt_permissions(&need) == NBT_PERM_PHONE_NET);
    const char *wrong[] = {
        "bridge=1.20\nbridge-uses=\nbridge-optional=wifi\n",
        "bridge=1.20\nbridge-uses=\nbridge-optional=spp\n",
        "bridge=1.20\nbridge-uses=\nbridge-optional=tap\nbridge-tap=udp:30567@vlan73\n",
        "bridge=1.21\nbridge-uses=\nbridge-optional=tap\n",
        "bridge=1.21\nbridge-uses=\nbridge-optional=\nbridge-tap=udp:30567@vlan73\n",
        "bridge=1.21\nbridge-uses=\nbridge-optional=tap\nbridge-tap=udp:0@vlan73\n",
        /* the DSI line comes first */
        "bridge=1.21\nbridge-uses=\nbridge-optional=dsi,tap\nbridge-tap=udp:30567@vlan73\n"
        "bridge-dsi=A.B:1.0:3:-\n",
    };
    for (i = 0; i < sizeof(wrong) / sizeof(wrong[0]); ++i) {
        strcpy(text, wrong[i]);
        p = text;
        assert(nbt_bridge_requirement_parse(&p, "", &need) || *p ||
               !nbt_bridge_requirement_valid(&need));
    }

    /* tap: the wire. */
    uint8_t t[NBT_TAP_WIRE_MAX + 1];
    nbt_tap_datagram td;
    const uint8_t from[4] = {160, 48, 199, 21};
    assert(nbt_tap_wire_encode(NBT_TAP_STATE, 3, NBT_TAP_ON, NULL, 0, NULL, 0, t, sizeof(t)) == 4 &&
           !nbt_tap_wire_decode(t, 4, &td) && td.kind == NBT_TAP_STATE && td.rule == 3 &&
           td.argument == NBT_TAP_ON);
    assert(nbt_tap_wire_encode(NBT_TAP_STATE, 4, NBT_TAP_ON, NULL, 0, NULL, 0, t, sizeof(t)) < 0);
    assert(nbt_tap_wire_encode(NBT_TAP_STATE, 0, 2, NULL, 0, NULL, 0, t, sizeof(t)) < 0);
    n = nbt_tap_wire_encode(NBT_TAP_DATAGRAM, 1, 0, from, 0xc000, (const uint8_t *)"gesture", 7, t,
                            sizeof(t));
    assert(n == 4 + 6 + 7 && !nbt_tap_wire_decode(t, (size_t)n, &td) &&
           td.kind == NBT_TAP_DATAGRAM && td.rule == 1 && !memcmp(td.source, from, 4) &&
           td.port == 0xc000 && td.size == 7 && !memcmp(td.body, "gesture", 7));
    assert(nbt_tap_wire_decode(t, 9, &td));
    static uint8_t body[NBT_TAP_WIRE_BODY_MAX + 1];
    assert(nbt_tap_wire_encode(NBT_TAP_DATAGRAM, 0, 0, from, 1, body, sizeof(body), t, sizeof(t)) <
           0);
    n = nbt_tap_wire_encode(NBT_TAP_DATAGRAM, 0, 0, from, 1, body, sizeof(body) - 1, t, sizeof(t));
    assert(n == (int)(NBT_TAP_WIRE_HEADER + 6 + NBT_TAP_WIRE_BODY_MAX) &&
           !nbt_tap_wire_decode(t, (size_t)n, &td) && td.size == NBT_TAP_WIRE_BODY_MAX);
    t[n] = 0;
    assert(nbt_tap_wire_decode(t, (size_t)n + 1, &td)); /* a payload past UDP's largest */
    static uint8_t whole[NBT_TAP_WIRE_FRAME_MAX + 1];
    n = nbt_tap_wire_encode(NBT_TAP_FRAME, 3, 0, NULL, 0, whole, NBT_TAP_WIRE_FRAME_MAX, t,
                            sizeof(t));
    assert(n == (int)NBT_TAP_WIRE_MAX && !nbt_tap_wire_decode(t, (size_t)n, &td) &&
           td.kind == NBT_TAP_FRAME && td.rule == 3 && td.body == t + 4 &&
           td.size == NBT_TAP_WIRE_FRAME_MAX);
    assert(nbt_tap_wire_encode(NBT_TAP_FRAME, 0, 0, NULL, 0, whole, sizeof(whole), t, sizeof(t)) <
               0 &&
           nbt_tap_wire_encode(NBT_TAP_FRAME, 0, 0, NULL, 0, whole, 13, t, sizeof(t)) < 0 &&
           nbt_tap_wire_encode(NBT_TAP_FRAME, 0, 0, from, 0, whole, 14, t, sizeof(t)) < 0 &&
           nbt_tap_wire_encode(NBT_TAP_FRAME, 0, 1, NULL, 0, whole, 14, t, sizeof(t)) < 0);
    assert(nbt_tap_wire_encode(NBT_TAP_FRAME, 0, 0, NULL, 0, whole, 14, t, sizeof(t)) == 18 &&
           !nbt_tap_wire_decode(t, 18, &td) && nbt_tap_wire_decode(t, 17, &td));

    /* tap: the kernel filter and the frame's parse agree. */
    nbt::process::TapInsn prog[nbt::process::kTapFilterLength];
    nbt::process::tapFilter(NBT_TAP_UDP, 30567, prog);
    uint8_t frame[256];
    uint8_t source[4];
    uint16_t sourcePort = 0;
    const uint8_t *payload = NULL;
    size_t payloadSize = 0, size;
    for (unsigned tag = 0; tag < 2; ++tag) {
        for (unsigned options = 0; options < 3; options += 2) {
            size = udp_frame(frame, tag, options, 17, 0x4000 /* DF */, 49152, 30567, "hand");
            assert(run_tap_filter(prog, nbt::process::kTapFilterLength, frame, size) == 0xffff);
            assert(nbt::process::tapDatagram(frame, size, 30567, source, &sourcePort, &payload,
                                             &payloadSize) &&
                   !memcmp(source, from, 4) && sourcePort == 49152 && payloadSize == 4 &&
                   !memcmp(payload, "hand", 4));
            const struct {
                uint8_t protocol;
                uint16_t fragment, port;
            } others[] = {{17, 0, 30568}, {6, 0, 30567}, {17, 0x0001, 30567}, {17, 0x2000, 30567}};
            for (i = 0; i < sizeof(others) / sizeof(others[0]); ++i) {
                size = udp_frame(frame, tag, options, others[i].protocol, others[i].fragment, 49152,
                                 others[i].port, "hand");
                const bool first = others[i].fragment == 0x2000; /* more fragments, offset 0 */
                assert(run_tap_filter(prog, nbt::process::kTapFilterLength, frame, size) ==
                       (first ? 0xffffu : 0u));
                assert(nbt::process::tapDatagram(frame, size, 30567, source, &sourcePort, &payload,
                                                 &payloadSize) == first);
            }
            size = udp_frame(frame, tag, options, 17, 0, 49152, 30567, "hand");
            for (size_t cut = 0; cut < size - 4; ++cut) {
                assert(!nbt::process::tapDatagram(frame, cut, 30567, source, &sourcePort, &payload,
                                                  &payloadSize));
            }
        }
    }
    size = udp_frame(frame, false, 0, 17, 0, 49152, 30567, "hand");
    frame[12] = 0x86; /* IPv6 */
    frame[13] = 0xdd;
    assert(!run_tap_filter(prog, nbt::process::kTapFilterLength, frame, size) &&
           !nbt::process::tapDatagram(frame, size, 30567, source, &sourcePort, &payload,
                                      &payloadSize));
    assert(!run_tap_filter(prog, nbt::process::kTapFilterLength, frame, 13));

    /* tcp rules: segments to the port, either way, whole frames. */
    nbt::process::tapFilter(NBT_TAP_TCP, 30502, prog);
    for (unsigned tag = 0; tag < 2; ++tag) {
        size = tcp_frame(frame, tag, 30502, 5, "list");
        assert(run_tap_filter(prog, nbt::process::kTapFilterLength, frame, size) == 0xffff &&
               nbt::process::tapSegment(frame, size, 30502));
        assert(!nbt::process::tapSegment(frame, size, 30503));
        for (size_t cut = 0; cut < size - 4; ++cut) { /* a header cut short is no segment */
            assert(nbt::process::tapSegment(frame, cut, 30502) == (cut >= size - 4));
        }
        size = tcp_frame(frame, tag, 30503, 5, "list");
        assert(!run_tap_filter(prog, nbt::process::kTapFilterLength, frame, size) &&
               !nbt::process::tapSegment(frame, size, 30502));
        size = tcp_frame(frame, tag, 30502, 4, "list"); /* data offset below 20 bytes */
        assert(!nbt::process::tapSegment(frame, size, 30502));
        size = udp_frame(frame, tag, 0, 17, 0, 49152, 30502, "list");
        assert(!run_tap_filter(prog, nbt::process::kTapFilterLength, frame, size) &&
               !nbt::process::tapSegment(frame, size, 30502));
    }
}

/* Standing still for a clear or a control (diag/standstill.hpp): only a 0 the
 * plugin wrote, a new sequence, at most 3 s ago, with no other speed since. */
static void zero_line(nbt::diag::Standstill &car, unsigned sequence, uint64_t now,
                      unsigned speed = 0) {
    char line[64];
    const int n = snprintf(line, sizeof(line), "%u {\"speedActual\":%u}\n", sequence, speed);
    car.sample(line, n, now);
}

static void diag_standstill(void) {
    using nbt::diag::Standstill;
    Standstill car;
    char why[200];
    assert(!car.still(0));
    zero_line(car, 7, 1000); // a 0 left from earlier: its sequence is not new to us
    assert(!car.still(1000));
    zero_line(car, 7, 1250);
    zero_line(car, 7, 1500);
    assert(!car.still(1500));
    car.describe(1500, why, sizeof(why));
    assert(strstr(why, "\"7 {\"speedActual\":0}\\n\"") && strstr(why, "no new 0"));
    zero_line(car, 8, 2000); // the plugin wrote it: fresh
    assert(car.still(2000) && car.still(5000) && !car.still(5001) && !car.still(1999));
    car.describe(2500, why, sizeof(why));
    assert(strstr(why, "its last new 0 500 ms ago"));
    zero_line(car, 8, 4000); // read again: not newer
    assert(!car.still(5001));
    zero_line(car, 9, 5100);
    assert(car.still(5100));
    // What is no speed changes nothing: the last 0 holds until 3 s old.
    const char *unknown[] = {"",
                             "10 {\"speedActual\":0}",
                             "10 {\"speedActual\":0}\n\n",
                             "10 {\"speedActual\":0}\n}\n",
                             "10 {\"speedActual\":-1}\n",
                             "10 {\"speedActual\":00}\n",
                             "10 {\"speedActual\": 0}\n",
                             "10 {\"speedActual\":0,\"x\":1}\n",
                             "10 {\"speedActual\":65536}\n",
                             "10 {}\n",
                             "10 \n",
                             "010 {\"speedActual\":0}\n",
                             "x {\"speedActual\":0}\n",
                             "10 {\"speedActual\":0}\r\n"};
    for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); ++i) {
        car.sample(unknown[i], static_cast<int>(strlen(unknown[i])), 5200 + i);
        assert(car.still(5300));
    }
    car.sample(NULL, -1, 5400); // no file
    assert(car.still(5400) && car.still(8100) && !car.still(8101));
    car.describe(8101, why, sizeof(why));
    assert(strstr(why, "\"no file\""));
    // The lines with no speed above had sequence 10: a 0 with it is not new, one after it is.
    zero_line(car, 10, 8200);
    assert(!car.still(8200));
    zero_line(car, 11, 8300);
    assert(car.still(8300));
    zero_line(car, 12, 8400, 12); // moving: no longer still
    assert(!car.still(8400));
    const char *unknownAfter = "13 {\"speedActual\":-1}\n";
    car.sample(unknownAfter, static_cast<int>(strlen(unknownAfter)), 8500);
    assert(!car.still(8500)); // no speed after a speed: still moving
    zero_line(car, 13, 8600); // that line's sequence: not new
    assert(!car.still(8600));
    zero_line(car, 14, 8700);
    assert(car.still(8700));
    zero_line(car, 14, 8800, 3); // a speed even with an old sequence (a torn read)
    assert(!car.still(8800));
    zero_line(car, 1, 9000); // the plugin's slot again from 1: new
    assert(car.still(9000));
    // An escaped log line, bounded.
    char raw[300];
    memset(raw, 0x01, sizeof(raw));
    car.sample(raw, sizeof(raw), 9100);
    car.describe(9100, why, sizeof(why));
    assert(strstr(why, "\\x01\\x01") && strlen(why) < sizeof(why) - 1 && car.still(9100));
    // From the file: twice the same bytes, at most every 250 ms when polled.
    const char *base = getenv("TMPDIR");
    char dir[256], path[320];
    snprintf(dir, sizeof(dir), "%s/nbt-standstill-XXXXXX", base && *base ? base : "/tmp");
    assert(mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/nbt-bridge1-cds-driving.speedActual", dir);
    Standstill file;
    char tooLong[1100];
    memset(tooLong, 'a', sizeof(tooLong));
    tooLong[0] = '/';
    tooLong[sizeof(tooLong) - 1] = 0;
    assert(!file.watch(NULL) && !file.watch(tooLong) && file.watch(dir));
    file.poll(100);
    file.describe(100, why, sizeof(why));
    assert(strstr(why, "\"no file\""));
    FILE *f = fopen(path, "w");
    assert(f && fputs("3 {\"speedActual\":0}\n", f) >= 0 && !fclose(f));
    file.poll(200);
    file.describe(200, why, sizeof(why));
    assert(strstr(why, "\"no file\"")); // not yet
    file.poll(350);
    assert(!file.still(350)); // the first line read: not new
    f = fopen(path, "w");
    assert(f && fputs("4 {\"speedActual\":0}\n", f) >= 0 && !fclose(f));
    file.read(400);
    assert(file.still(400));
    f = fopen(path, "w"); // longer than a line: none
    for (int i = 0; i < NBT_CDS_LINE_MAX + 1; ++i) {
        assert(fputc('5', f) != EOF);
    }
    assert(!fclose(f));
    file.read(500);
    assert(file.still(500));
    assert(file.watch(dir) && !file.still(600)); // watching again starts from nothing
    file.read(600);
    assert(!file.still(600));
    assert(!unlink(path) && !rmdir(dir));
}

static void bt_gap_nbt_translation_and_codecs(void) {
    using namespace nbt::process;
    nbt_dsi_rule rule;
    memset(&rule, 0, sizeof(rule));
    strcpy(rule.name, kBtGapServiceName);
    rule.role_length = 7;
    rule.major = 35;
    rule.minor = 0;
    nbt::platform::selectUnit(nbt::platform::kEvo);
    assert(!btGapNbtApplies(rule));
    nbt::platform::selectUnit(nbt::platform::kOriginalNbt);
    assert(btGapNbtApplies(rule));
    rule.major = 23;
    rule.minor = 1;
    assert(!btGapNbtApplies(rule));
    rule.major = 35;
    rule.minor = 0;
    strcpy(rule.name, "Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio");
    assert(!btGapNbtApplies(rule));

    /* Original NBT Wi-Fi Direct is absent regardless of interface state. */
    nbt_wifi_ap ap;
    memset(&ap, 0x5a, sizeof(ap));
    assert(wifiFacts(NBT_WIFI_DIRECT, &ap));
    assert(ap.network == NBT_WIFI_DIRECT && ap.up == 0 && !ap.ssid[0] && ap.passes == 0);
    nbt::platform::selectUnit(nbt::platform::kEvo);

    assert(btGapNbtRequestId(0x13u) == 0x11u);
    assert(btGapNbtRequestId(0x18u) == 0x16u);
    assert(btGapNbtRequestId(0x2eu) == 0x2cu);
    assert(btGapNbtRequestId(0x2fu) == 0x2du);
    assert(btGapNbtRequestId(0x99u) == 0x99u);
    assert(btGapNbtResponseId(0x80000022u) == 0x80000028u);
    assert(btGapNbtResponseId(0x80000027u) == 0x8000002du);
    assert(btGapNbtResponseId(0x8000003du) == 0x80000043u);
    assert(btGapNbtResponseId(0x8000003eu) == 0x80000044u);
    assert(btGapNbtResponseId(0x80000009u) == 0x80000009u);
    assert(btGapNbtIsInternalResponse(0x80000029u));
    assert(btGapNbtIsInternalResponse(0x8000002au));
    assert(!btGapNbtIsInternalResponse(0x80000009u));

    for (uint32_t e = 0; e <= 11u; ++e) {
        assert(btGapNbtMapError(e) == e);
    }
    assert(btGapNbtMapError(12u) == 13u);
    assert(btGapNbtMapError(13u) == 14u);
    assert(btGapZeroPadCount(0) == 0 && btGapZeroPadCount(43) == 1 && btGapZeroPadCount(46) == 2 &&
           btGapZeroPadCount(45) == 3 && btGapZeroPadCount(48) == 0 &&
           btGapZeroPadCount(NBT_DSI_WIRE_BODY_MAX) == 0 &&
           btGapZeroPadCount(NBT_DSI_WIRE_BODY_MAX - 1) == 1);

    /* String codecs: padded intermediate, unpadded tail, bounds checks. */
    uint8_t buf[256];
    size_t off = 0;
    assert(btGapWriteString(buf, sizeof(buf), &off, "AA"));
    assert(off == 8u);
    assert(!btGapWriteString(buf, 7u, &off, "AA"));
    size_t roff = 0;
    char out[32];
    assert(btGapReadString(buf, off, &roff, out, sizeof(out)) && !strcmp(out, "AA") && roff == 8u);
    roff = 0;
    assert(!btGapReadString(buf, 7u, &roff, out, 2u)); /* too small for "AA" */
    roff = 0;
    assert(btGapReadString(buf, 7u, &roff, out, sizeof(out)) && !strcmp(out, "AA") && roff == 7u);
    roff = 0;
    assert(!btGapReadString(buf, 6u, &roff, out, sizeof(out))); /* truncated */
    const uint8_t zeroLen[4] = {0, 0, 0, 0};
    roff = 0;
    assert(!btGapReadString(zeroLen, sizeof(zeroLen), &roff, out, sizeof(out)));

    /* SPP register name filtering. */
    off = 0;
    assert(btGapWriteString(buf, sizeof(buf), &off, "AA"));
    assert(btGapParseSppRegisterName(buf, off, out, sizeof(out)) && !strcmp(out, "AA"));
    const char *const reserved[] = {"",          "HFPGW", "DUNGW",      "PAN_NAP", "A2DP_SOURCE",
                                    "A2DP_SINK", "AVRCP", "OPP_CLIENT", "HID",     "IAP",
                                    "SPP"};
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i) {
        off = 0;
        assert(btGapWriteString(buf, sizeof(buf), &off, reserved[i]));
        assert(!btGapParseSppRegisterName(buf, off, out, sizeof(out)));
    }

    /* ServiceRequest (unpadded final string, long phone name skipped). */
    off = 0;
    assert(
        btGapWriteString(buf, sizeof(buf), &off,
                         "A very long Bluetooth phone friendly name exceeding sixty-four bytes"));
    assert(btGapWriteString(buf, sizeof(buf), &off, "AA:BB:CC:DD:EE:FF"));
    const uint8_t aaTail[] = {3, 0, 0, 0, 'A', 'A', 0};
    memcpy(buf + off, aaTail, sizeof(aaTail));
    off += sizeof(aaTail);
    char addr[32], svc[32];
    assert(btGapParseServiceRequest(buf, off, addr, sizeof(addr), svc, sizeof(svc)) &&
           !strcmp(addr, "AA:BB:CC:DD:EE:FF") && !strcmp(svc, "AA"));

    /* ServiceConnect encode + response parse. */
    const size_t enc =
        btGapEncodeServiceConnect("btspp0", "AA:BB:CC:DD:EE:FF", "AA", buf, sizeof(buf));
    assert(enc > 0);
    roff = 0;
    char dev[32], inst[32];
    assert(btGapReadString(buf, enc, &roff, dev, sizeof(dev)) && !strcmp(dev, "BtCtrl") &&
           btGapReadString(buf, enc, &roff, inst, sizeof(inst)) && !strcmp(inst, "btspp0") &&
           btGapReadString(buf, enc, &roff, addr, sizeof(addr)) &&
           !strcmp(addr, "AA:BB:CC:DD:EE:FF") &&
           btGapReadString(buf, enc, &roff, svc, sizeof(svc)) && !strcmp(svc, "AA") && roff == enc);
    assert(btGapEncodeServiceConnect("btspp0", "AA:BB:CC:DD:EE:FF", "AA", buf, enc - 1) == 0);
    off = 0;
    assert(btGapWriteString(buf, sizeof(buf), &off, "AA:BB:CC:DD:EE:FF"));
    assert(btGapWriteString(buf, sizeof(buf), &off, "AA"));
    const uint8_t err4[] = {5, 0, 0, 0};
    memcpy(buf + off, err4, 4);
    off += 4;
    uint32_t err = 0;
    assert(btGapParseServiceConnectResp(buf, off, svc, sizeof(svc), &err) && !strcmp(svc, "AA") &&
           err == 5u);

    /* State register / deregister / dedupe / FIFO / clear. */
    BtGapNbtState st;
    st.clear();
    assert(st.registerName("AA") && st.isRegistered("AA") && !st.isRegistered("HFPGW"));
    assert(st.registerName("AA"));
    assert(st.queueAccept(0, "AA:BB:CC:DD:EE:FF", "AA"));
    assert(!st.queueAccept(0, "AA:BB:CC:DD:EE:FF", "AA")); /* duplicate ignored */
    assert(st.queueAccept(0, "11:22:33:44:55:66", "AA"));
    unsigned c = 9;
    assert(st.popAccept(&c, addr, sizeof(addr), svc, sizeof(svc)) && c == 0 &&
           !strcmp(addr, "AA:BB:CC:DD:EE:FF") && !strcmp(svc, "AA"));
    assert(st.popAccept(&c, addr, sizeof(addr), svc, sizeof(svc)) && c == 0 &&
           !strcmp(addr, "11:22:33:44:55:66") && !strcmp(svc, "AA"));
    assert(!st.popAccept(&c, addr, sizeof(addr), svc, sizeof(svc)));
    st.deregisterName("AA");
    assert(!st.isRegistered("AA"));
    st.clear();

    /* Which record a phone's ServiceRequest is for. */
    const char *const stock[] = {"HFPGW", "DUNGW",      "PAN_NAP", "A2DP_SOURCE", "A2DP_SINK",
                                 "AVRCP", "OPP_CLIENT", "HID",     "IAP"};
    assert(!st.recordFor("SPP")); /* generic SPP with nothing registered: iDrive's */
    assert(!st.recordFor("AndroidAuto") && !st.recordFor("") && !st.recordFor(NULL));
    assert(st.registerName("AndroidAuto"));
    size_t sppLen = 0;
    uint8_t sppBody[16];
    char sppName[32];
    assert(btGapWriteString(sppBody, sizeof(sppBody), &sppLen, "SPP"));
    assert(!btGapParseSppRegisterName(sppBody, sppLen, sppName, sizeof(sppName))); /* stock */
    assert(!strcmp(st.recordFor("AndroidAuto"), "AndroidAuto")); /* its registered name */
    assert(!strcmp(st.recordFor("SPP"), "AndroidAuto"));         /* generic SPP: its record */
    for (size_t i = 0; i < sizeof(stock) / sizeof(stock[0]); ++i) {
        assert(!st.recordFor(stock[i])); /* stock profiles stay iDrive's */
    }
    assert(!st.recordFor("spp") && !st.recordFor("SPP2"));
    st.deregisterName("AndroidAuto");
    assert(!st.recordFor("SPP"));
    st.clear();
}

/* The original NBT's wireless log (docs/original-nbt.md): its parsers and helpers. */
static void wireless_log_helpers(void) {
    using namespace nbt::process;
    using namespace nbt::worker;
    nbt::platform::selectUnit(nbt::platform::kEvo);
    assert(!wirelessLogOn());
    nbt::platform::selectUnit(nbt::platform::kOriginalNbt);
    assert(wirelessLogOn());
    nbt::platform::selectUnit(nbt::platform::kEvo);

    /* uaputl lines: "label = value", some aligned with spaces before '='. */
    const char text[] = "SSID broadcast = enabled\nMode    = Manual\r\nChannel = 3\n"
                        "Channels List = 1 6 11\nPROTOCOL = WPA2 \nPairwiseCipher =  None\n";
    char value[16];
    assert(accessPointField(text, strlen(text), "Mode", value, sizeof(value)) &&
           !strcmp(value, "Manual"));
    assert(accessPointField(text, strlen(text), "Channel", value, sizeof(value)) &&
           !strcmp(value, "3"));
    assert(accessPointField(text, strlen(text), "PROTOCOL", value, sizeof(value)) &&
           !strcmp(value, "WPA2"));
    assert(accessPointField(text, strlen(text), "PairwiseCipher", value, sizeof(value)) &&
           !strcmp(value, " None"));
    assert(!accessPointField(text, strlen(text), "SSID", value, sizeof(value)));
    assert(!accessPointField("Mode=x\nMode =\n", 14, "Mode", value, sizeof(value)));
    assert(!accessPointField(text, strlen(text), "Channels List", value, 6)); /* too long */

    /* The details need the unit's tool (read in tests/test_app_host.py). */
    const char *base = getenv("TMPDIR");
    char dir[256], node[320];
    snprintf(dir, sizeof(dir), "%s/nbt-wireless-XXXXXX", base && *base ? base : "/tmp");
    assert(mkdtemp(dir));
    AccessPointDetails d;
    memset(&d, 0x5a, sizeof(d));
    assert(!accessPointDetails(UINT64_MAX, &d) && !d.channel && !d.mode[0] && !d.cipher[0]);
    assert(!accessPointDetails(UINT64_MAX, NULL));
    FILE *f = NULL;

    /* What lies at an SPP link's path. */
    snprintf(node, sizeof(node), "%s/btspp0", dir);
    assert(!strcmp(wirelessNodeKind(node), "absent"));
    f = fopen(node, "w");
    assert(f);
    fclose(f);
    assert(!strcmp(wirelessNodeKind(node), "file"));
    assert(!strcmp(wirelessNodeKind(dir), "other"));
    assert(!strcmp(wirelessNodeKind("/dev/null"), "chr"));
    assert(!strcmp(wirelessNodeKind(NULL), "absent"));
    assert(!remove(node) && !rmdir(dir));

    /* GapErrorCode names (23.1) and SppUuidRegister's type. */
    assert(!strcmp(btGapNbtErrorName(0), "NONE") && !strcmp(btGapNbtErrorName(6), "REFUSED"));
    assert(!strcmp(btGapNbtErrorName(11), "ALREADY_CONNECTED"));
    assert(!strcmp(btGapNbtErrorName(12), "NO_SLC") &&
           !strcmp(btGapNbtErrorName(13), "PAGE_TIMEOUT"));
    assert(!strcmp(btGapNbtErrorName(14), "?"));
    uint8_t reg[128];
    size_t at = 0;
    assert(btGapWriteString(reg, sizeof(reg), &at, "AA") &&
           btGapWriteString(reg, sizeof(reg), &at, "4DE17A00-52CB-11E6-BDF4-0800200C9A66") &&
           btGapWriteString(reg, sizeof(reg), &at, "4DE17A00-52CB-11E6-BDF4-0800200C9A66"));
    uint32_t type = 7;
    assert(!btGapParseSppRegisterType(reg, at, &type) && type == 7); /* no type */
    reg[at] = 1;
    reg[at + 1] = reg[at + 2] = reg[at + 3] = 0;
    assert(btGapParseSppRegisterType(reg, at + 4, &type) && type == 1);
    assert(!btGapParseSppRegisterType(reg, at + 4, NULL));

    /* The rule read back: QNX and host test builds only. */
    unsigned index = 9, count = 9;
    int running = -2;
    errno = 0;
    assert(nbt_firewall_app_find("aa", "uap0", 5277, &index, &count, &running) == -1);
    assert(errno == ENOSYS && index == 0 && count == 0 && running == -1);
    assert(nbt_firewall_app_find("aa", "uap0", 0, &index, &count, &running) == -1 &&
           errno == EINVAL);
    assert(nbt_firewall_app_find("", "uap0", 5277, &index, &count, &running) == -1);
}

// Android Auto's guidance on each kind of cluster: what begins a picture, what ends it.
static void cluster_writes() {
    using namespace nbt::process;
    const uint8_t on[] = {0, 1, 1}, off[] = {0, 1, 0}, strip[] = {0, 21, 1}, wide[] = {0, 0x26, 0};
    const uint8_t text[] = {0, 2, 0, 0, 'A'}, none[] = {0, 2, 0, 0, 0};
    assert(clusterMostWrite(0x82, 0, 0x204, on, 3) == ClusterDraws);
    assert(clusterMostWrite(0x82, 0, 0x204, off, 3) == ClusterEnds);
    assert(clusterMostWrite(0x82, 2, 0x204, wide, 3) == ClusterEnds);
    // iDrive's own strips, given back after a guidance, begin no new one.
    assert(clusterMostWrite(0x82, 0, 0x204, strip, 3) == ClusterOther);
    assert(clusterMostWrite(0x82, 0, 0x210, text, 5) == ClusterDraws);
    assert(clusterMostWrite(0x82, 0, 0x210, none, 5) == ClusterOther);
    assert(clusterMostWrite(0x82, 0, 0x220, on, 2) == ClusterOther);
    assert(clusterMostWrite(0x82, 0, 0xc04, on, 2) == ClusterOther); // asks the size
    assert(clusterMostWrite(0x82, 2, 0xc05, on, 3) == ClusterDraws);
    assert(clusterMostWrite(0x82, 1, 0xc05, on, 3) == ClusterOther);
    assert(clusterMostWrite(0x05, 0, 0x204, on, 3) == ClusterOther);
    assert(clusterMostWrite(0x82, 0, 0x204, on, 1) == ClusterOther);
    uint8_t state[59] = {0, 0, 0, 200, 33};
    const struct {
        uint8_t state;
        ClusterWrite write;
    } states[] = {{1, ClusterDraws},
                  {2, ClusterDraws},
                  {7, ClusterOther},
                  {5, ClusterOther},
                  {0, ClusterEnds}};
    for (unsigned i = 0; i < 5; i++) {
        state[30] = states[i].state;
        assert(clusterIpWrite(0xb006, 9, state, sizeof(state)) == states[i].write);
    }
    state[4] = 17; // the destination, before and after a guidance
    assert(clusterIpWrite(0xb006, 9, state, sizeof(state)) == ClusterOther);
    assert(clusterIpWrite(0xb006, 9, state, 30) == ClusterOther);
    assert(clusterIpWrite(0xb006, 3, state, 4) == ClusterDraws);
    assert(clusterIpWrite(0xb006, 12, state, 4) == ClusterOther);
    assert(clusterIpWrite(0xb00e, 3, state, 4) == ClusterOther);
}

// RPM and gear against an application that draws on the cluster itself.
static void cluster_turn(const char *dir) {
    using namespace nbt::process;
    ClusterTurn turn;
    char drawing[256], ask[256], hold[256];
    uint64_t now = 0;
    assert(!nbt_monotonic_ms(&now));
    assert(ClusterTurn::drawingPath(dir, drawing, sizeof(drawing)));
    snprintf(ask, sizeof(ask), "%s/nbt-bridge1-aa.hudask", dir);
    snprintf(hold, sizeof(hold), "%s/nbt-bridge1-aa.hud", dir);
    nbt_hud_packet best = nbt_hud_packet();
    Hud::Queue queue = {};
    const auto pick = [&](uint64_t at) {
        Hud::selectFrame(dir, at, best, 31, queue);
        return best.frame.kind;
    };
    assert(turn.open(dir, "aa", "hud"));
    // The output's own messages and their echoes are no navigation of iDrive's; iDrive's are.
    assert(turn.shows(0x82, 0x2060, 0x0101));
    assert(ClusterTurn::writeDrawing(drawing, now, 0x2060));
    assert(!turn.shows(0x82, 0x2060, 0x0101) && !turn.shows(0x82, 0x0101, 0x2060));
    assert(!turn.shows(0x82, 0x0101, 0x2021) && turn.shows(0x82, 0x2021, 0x0101));
    assert(turn.shows(0x52, 0x0101, 0x2060));
    // Its first drawing waits for ours to go; what is no drawing does not.
    assert(turn.take(ClusterOther, now) && access(ask, F_OK));
    assert(!turn.take(ClusterDraws, now) && !access(ask, F_OK) && access(hold, F_OK));
    assert(pick(now) == NBT_HUD_CLEAR);
    assert(!turn.take(ClusterDraws, now + 100));
    unlink(drawing);
    assert(turn.take(ClusterDraws, now + 120) && access(ask, F_OK));
    assert(pick(now + 120) == NBT_HUD_YIELD);
    // A picture that stands, and what goes on after one begins again, keep it.
    turn.poll(now + 100000);
    assert(pick(now + 100000) == NBT_HUD_YIELD);
    assert(turn.take(ClusterEnds, now + 100000) && turn.take(ClusterDraws, now + 100500));
    turn.poll(now + 102000);
    assert(!access(hold, F_OK));
    // Its end, and the rest of the clearing.
    assert(turn.take(ClusterEnds, now + 103000) && turn.take(ClusterOther, now + 103100));
    turn.poll(now + 103900);
    assert(!access(hold, F_OK));
    turn.poll(now + 104000);
    assert(access(hold, F_OK));
    // An output that does not answer holds nobody up for more than a second.
    assert(ClusterTurn::writeDrawing(drawing, now + 200000, 0));
    assert(!turn.take(ClusterDraws, now + 200000));
    assert(ClusterTurn::writeDrawing(drawing, now + 201000, 0));
    assert(turn.take(ClusterDraws, now + 201000));
    // Left without an end: not for good.
    turn.poll(now + 501000);
    assert(!access(hold, F_OK));
    turn.poll(now + 501001);
    assert(access(hold, F_OK));
    unlink(drawing);
    // Stopped while it waits: nothing stays behind.
    assert(ClusterTurn::writeDrawing(drawing, now, 0));
    assert(!turn.take(ClusterDraws, now));
    turn.stop();
    assert(access(ask, F_OK) && access(hold, F_OK));
    assert(turn.take(ClusterDraws, now));
    unlink(drawing);
}

static void hud_channel() {
    using namespace nbt::process;
    char dir[] = "/tmp/hud-test-XXXXXX";
    assert(mkdtemp(dir));
    nbt_bridge_requirement need;
    char old[] = "bridge=1.24\nbridge-uses=\nbridge-optional=hud\n";
    char *badInput = old;
    assert(nbt_bridge_requirement_parse(&badInput, "", &need));
    char early[] = "bridge=1.25\nbridge-uses=runner\nbridge-optional=hud\n";
    badInput = early;
    assert(nbt_bridge_requirement_parse(&badInput, "", &need));
    char module[] = "bridge=1.26\nbridge-uses=runner\nbridge-optional=hud\n";
    char *moduleInput = module;
    assert(!nbt_bridge_requirement_parse(&moduleInput, "", &need));
    char declaration[] = "bridge=1.25\nbridge-uses=\nbridge-optional=hud\n";
    char *input = declaration;
    assert(!nbt_bridge_requirement_parse(&input, "", &need));
    assert(nbt_permissions(&need) == NBT_PERM_MOST_SEND);
    nbt_app_environment env;
    memset(&env, 0, sizeof(env));
    Hud gauges, nav, renderer, legacy;
    gauges.prepare(dir, "gauges", need, "hud", &env);
    nav.prepare(dir, "nav", need, "hud", &env);
    assert(gauges.child() >= 0 && nav.child() >= 0);
    strcpy(need.uses, "hud");
    need.optional[0] = 0;
    strcpy(need.someip, "kombi:b006:0002-0004");
    renderer.prepare(dir, "renderer", need, "someip,hud", &env);
    assert(renderer.child() < 0);
    nbt_hud_packet copy = {};
    Hud::Queue queue = {};
    const auto pick = [&](uint64_t now) {
        Hud::selectFrame(dir, now, copy, 31, queue);
        return copy.frame.kind;
    };
    nbt_hud_frame drive = nbt_hud_make(NBT_HUD_DRIVE, 1000, 3200, 6);
    nbt_hud_frame turn = nbt_hud_make(NBT_HUD_TURN, 1000, 200, 7);
    strcpy(turn.label, "Avenue");
    nbt_hud_frame features = nbt_hud_make(NBT_HUD_FEATURES, 1000, 0, 7);
    const auto put = [](Hud &h, const nbt_hud_frame &f) {
        assert(send(h.child(), &f, sizeof(f), 0) == sizeof(f));
    };
    const auto get = [](Hud &h) {
        nbt_hud_frame f;
        assert(recv(h.child(), &f, sizeof(f), 0) == sizeof(f));
        return f;
    };
    assert(!nbt_hud_valid(drive, 999) && !nbt_hud_valid(drive, 2201));
    nbt_hud_frame bad = turn;
    bad.label[8] = 'x';
    assert(!nbt_hud_valid(bad, 1000));
    memset(bad.label, 'x', sizeof(bad.label));
    assert(!nbt_hud_valid(bad, 1000));
    put(gauges, drive);
    put(gauges, bad);
    put(gauges, nbt_hud_make(NBT_HUD_YIELD, 1000));
    gauges.poll(1000, true);
    assert(!get(gauges).detail);
    char featurePath[256];
    snprintf(featurePath, sizeof(featurePath), "%s/nbt-bridge1-display.features", dir);
    FILE *fixture = fopen(featurePath, "wb");
    assert(fixture && fwrite(&features, 1, sizeof(features), fixture) == sizeof(features));
    fclose(fixture);
    assert(pick(1000) == NBT_HUD_DRIVE);
    gauges.poll(1200, true);
    assert(get(gauges).detail == 7);
    put(nav, turn);
    nav.poll(1200, true);
    assert(pick(1200) == NBT_HUD_TURN);
    legacy.prepare(dir, "legacy", need, "someip", &env);
    ClusterTurn &writer = *legacy.turn();
    legacy.poll(1400, true);
    assert(pick(1400) == NBT_HUD_TURN); // it has not drawn: the others stay
    assert(writer.take(ClusterOther, 1400) && writer.take(ClusterEnds, 1400));
    assert(pick(1400) == NBT_HUD_TURN);
    assert(writer.take(ClusterDraws, 1400)); // nothing of ours is on the car: at once
    assert(pick(1400) == NBT_HUD_YIELD);
    legacy.stop();
    assert(pick(1400) == NBT_HUD_TURN);
    cluster_turn(dir);
    nav.poll(1600, false);
    assert(pick(1600) == NBT_HUD_DRIVE);
    put(gauges, nbt_hud_make(NBT_HUD_CLEAR, 1800));
    gauges.poll(1800, true);
    assert(pick(1800) == NBT_HUD_CLEAR);
    put(gauges, drive);
    gauges.poll(2000, true);
    assert(pick(2300) == NBT_HUD_CLEAR);
    nbt_hud_packet image = nbt_hud_packet();
    image.frame = nbt_hud_make(NBT_HUD_IMAGE, 2500);
    memset(image.pixels, 0xab, sizeof(image.pixels));

    put(nav, image.frame); // truncated map
    nav.poll(2500, true);
    assert(pick(2500) == NBT_HUD_CLEAR);
    assert(send(nav.child(), &image, sizeof(image), 0) == sizeof(image));
    nav.poll(2700, true);
    assert(pick(2700) == NBT_HUD_IMAGE);
    assert(!memcmp(&image, &copy, sizeof(image)));
    queue = Hud::Queue();
    for (unsigned t = 3000; t <= 11000; t += 500) {
        put(gauges, nbt_hud_make(NBT_HUD_DRIVE, t, 3000));
        put(nav, nbt_hud_make(NBT_HUD_DRIVE, t, 4000));
        gauges.poll(t, true);
        nav.poll(t, true);
        assert(pick(t) == NBT_HUD_DRIVE);
        assert(nbt_hud_number(copy.frame) == (t >= 7000 && t < 11000 ? 4000u : 3000u));
    }
    gauges.stop();
    nav.stop();
    renderer.stop();
    unlink(featurePath);
    char path[128];
    snprintf(path, sizeof(path), "%s/hud.lock", dir);
    unlink(path);
    assert(!rmdir(dir));
}

int main(void) {
    cluster_writes();
    hud_channel();
    status_lines();
    companion_declarations_and_files();
    mic_declarations_and_wire();
    someip_declarations_and_wire();
    dsi_declarations_and_wire();
    accessory_declarations_and_wire();
    panel_declarations();
    diag_policy_and_wire();
    diag_mhd_control();
    diag_standstill();
    service_declarations();
    gateway_file();
    car_link_declarations_and_wire();
    capture_declarations_and_wire();
    nbt_bridge_provider provider;
    nbt_bridge_requirement need;
    nbt_bridge_version grant;
    uint16_t major, minor;
    char text[NBT_BRIDGE_TEXT_MAX], error[128], *p;
    const char *bad[] = {"",      "0.0",  "01.0",    "1.00",    "1",
                         "1.2.3", "1.-1", "65536.0", "1.65536", "1.0\n"};
    unsigned i;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        assert(nbt_bridge_version_parse(bad[i], &major, &minor));
    }
    assert(!nbt_bridge_version_parse("65535.65535", &major, &minor));
    assert(major == 65535 && minor == 65535);
    assert(nbt_bridge_caps_valid(""));
    assert(nbt_bridge_caps_valid("show,status,live-settings"));
    assert(!nbt_bridge_caps_valid("show,show"));
    assert(!nbt_bridge_caps_valid("show,"));
    assert(!nbt_bridge_caps_valid(",show"));
    assert(!nbt_bridge_caps_valid("Show"));
    assert(!nbt_bridge_caps_valid("foo_bar"));
    memset(text, 'a', sizeof(text));
    text[256] = 0;
    assert(!nbt_bridge_caps_valid(text));
    nbt_bridge_current(&provider);
    assert(provider.count == 1 && provider.versions[0].major == 1 &&
           provider.versions[0].minor == 27 &&
           provider.versions[0].oldest == NBT_BRIDGE_OLDEST_MINOR &&
           !strcmp(provider.versions[0].caps, "show,status,live-settings,most,gamepad,controller,"
                                              "files,hold,car-data,net,runner,diag,service,"
                                              "companion,touch,mic,panel,someip,dsi,accessory,wifi,"
                                              "spp,tap,capture,hud,number-keys"));
    /* Bridge 1.7: an application built without the QNX SDP requires runner. */
    memset(&need, 0, sizeof(need));
    need.major = 1;
    need.minor = 7;
    strcpy(need.uses, "runner,status");
    assert(!nbt_bridge_check(&need, &provider, NULL, &grant, error, sizeof(error)) &&
           !strcmp(grant.caps, "runner,status"));
    {
        nbt_bridge_provider older;
        memset(&older, 0, sizeof(older));
        assert(!nbt_bridge_provider_add(&older, "1.6|status,hold"));
        assert(nbt_bridge_check(&need, &older, NULL, NULL, error, sizeof(error)));
    }
    /* Older than the oldest version this manager runs: disabled until updated,
     * with the reason. No bridge at all still runs, with no grant. */
    memset(&need, 0, sizeof(need));
    assert(!nbt_bridge_check(&need, &provider, "", &grant, error, sizeof(error)) && !grant.major);
    need.major = 1;
    need.minor = 4;
    strcpy(need.optional, "show");
    assert(nbt_bridge_check(&need, &provider, NULL, NULL, error, sizeof(error)) &&
           !strcmp(error, "declares bridge 1.4; this manager runs 1.5 and later"));
    need.minor = 5;
    strcpy(need.optional, "show,future-capability");
    assert(!nbt_bridge_check(&need, &provider, "", &grant, error, sizeof(error)));
    assert(grant.major == 1 && !grant.caps[0]);
    assert(!nbt_bridge_check(&need, &provider, "show", &grant, error, sizeof(error)));
    assert(!strcmp(grant.caps, "show"));
    strcpy(need.uses, "future");
    assert(nbt_bridge_check(&need, &provider, NULL, NULL, error, sizeof(error)));
    assert(strstr(error, "future"));
    strcpy(need.uses, "status");
    memset(&provider, 0, sizeof(provider));
    assert(!nbt_bridge_provider_add(&provider, "1.3|status,show"));
    assert(!nbt_bridge_provider_add(&provider, "2.0|status"));
    assert(nbt_bridge_provider_add(&provider, "3.0|"));
    need.minor = 2; // release lines state no oldest version: every minor still runs
    assert(!nbt_bridge_check(&need, &provider, "status,show", &grant, error, sizeof(error)));
    assert(grant.major == 1 && grant.minor == 3 && !strcmp(grant.caps, "status,show"));
    assert(nbt_bridge_check(&need, &provider, "show", &grant, error, sizeof(error)));
    assert(strstr(error, "not available on this car"));
    need.minor = 4;
    assert(nbt_bridge_check(&need, &provider, NULL, NULL, error, sizeof(error)));
    need.minor = 2;
    assert(nbt_bridge_requirement_format(&need, "old_", text, sizeof(text)) > 0);
    p = text;
    memset(&need, 0, sizeof(need));
    assert(!nbt_bridge_requirement_parse(&p, "old_", &need) && !*p);
    assert(need.major == 1 && need.minor == 2 && !strcmp(need.uses, "status"));
    assert(nbt_bridge_requirement_format(&need, "", text, 1) < 0);
    strcpy(text, "bridge=1.0\nbridge-uses=show\nbridge-optional=show\n");
    p = text;
    assert(nbt_bridge_requirement_parse(&p, "", &need));
    memset(&provider, 0, sizeof(provider));
    assert(!nbt_bridge_provider_add(&provider, "2.0|"));
    assert(nbt_bridge_provider_add(&provider, "1.0|"));
    assert(nbt_bridge_provider_add(&provider, "2.1|"));
    char touch10[] = "bridge=1.10\nbridge-uses=show\nbridge-optional=touch\n";
    p = touch10;
    assert(!nbt_bridge_requirement_parse(&p, "", &need));
    need.minor = 9;
    assert(!nbt_bridge_requirement_valid(&need));
    need.minor = 10;
    need.uses[0] = 0;
    assert(!nbt_bridge_requirement_valid(&need));
    // An application that holds iDrive for its own surface: touch from 1.14.
    char heldTouch[] = "bridge=1.14\nbridge-uses=\nbridge-optional=hold,touch\n";
    p = heldTouch;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && nbt_bridge_requirement_valid(&need));
    need.minor = 13;
    assert(!nbt_bridge_requirement_valid(&need));
    // A module's or guest's page goes through the runner: bridge 1.11.
    char runnerPage[] = "bridge=1.11\nbridge-uses=show,runner\nbridge-optional=companion\n";
    p = runnerPage;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && nbt_bridge_requirement_valid(&need));
    need.minor = 10;
    assert(!nbt_bridge_requirement_valid(&need));
    char nativePage[] = "bridge=1.9\nbridge-uses=show\nbridge-optional=companion\n";
    p = nativePage;
    assert(!nbt_bridge_requirement_parse(&p, "", &need) && nbt_bridge_requirement_valid(&need));
    most_declarations();
    files_policies();
    files_declarations();
    cds_net_declarations();
    cds_net_policies();
    bt_gap_nbt_translation_and_codecs();
    wireless_log_helpers();
    puts("bridge checks passed");
    return 0;
}
