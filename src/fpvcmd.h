/*
 * fpvcmd: run one `fpv` subcommand for a network client, shared by fpvd
 * (UDP) and dvrhttpd (HTTP, hotspot mode).
 *
 * Only whitelisted subcommands, only arguments made of [A-Za-z0-9_.,:/-]
 * (osd_layout, iq_dir paths, numbers, key names), executed with execv (no
 * shell). The reply is fpv's --json output.
 */
#ifndef FPVCMD_H
#define FPVCMD_H

#include <stddef.h>

/* a settings backup restores up to ~60 key/value pairs in one `set` */
#define FPVCMD_MAX_ARGS 128
/* osd_layout is the longest value (~170 chars today) */
#define FPVCMD_MAX_ARG_LEN 512

/* 1 if `cmd` (the first word after "fpv") may be run over the network */
int fpvcmd_allowed(const char *cmd);

/* NULL if args (args[0] = subcommand) may be run over the network (command
 * and subcommand whitelist), else the reason */
const char *fpvcmd_check(char **args, int nargs);

/* 1 if args (args[0] = subcommand) need the USB cable: a hotspot client
 * (anyone with the WiFi password) may not erase the card (`dvr format`) or
 * lock the board into FPV at every boot (`mode fpv`, which turns ADB off) */
int fpvcmd_cable_only(char **args, int nargs);

/* 1 if a request that arrived on interface `ifname` came over the USB cable
 * (usb*, rndis*) or from the board itself (lo); anything else, or NULL,
 * counts as the hotspot */
int fpvcmd_cable_iface(const char *ifname);

/* 1 if one argument contains only safe characters (and is 1..512 long) */
int fpvcmd_valid_arg(const char *s);

/* {"ok":false,"error":"<msg>"}, malloc'd; msg must not need escaping */
char *fpvcmd_error(const char *msg, size_t *len);

/* Checks args (args[0] = subcommand) and runs `<fpv> args... --json` with a
 * timeout (the whole process group is killed when it runs out). Returns
 * malloc'd JSON (fpv's output, or an error object), NULL only when out of
 * memory. */
char *fpvcmd_run(const char *fpv, char **args, int nargs, int timeout_ms, size_t *len);

#endif
