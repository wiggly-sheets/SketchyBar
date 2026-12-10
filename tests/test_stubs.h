#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <sys/types.h>
#include "bar_manager.h"
#include "mach.h"
#include "misc/helpers.h"

extern int g_connection;
extern CFTypeRef g_transaction;
extern int g_space_management_mode;
extern struct bar_manager g_bar_manager;
extern struct mach_server g_mach_server;
extern void* g_workspace_context;
extern char g_name[256];
extern char g_config_file[4096];
extern char g_lock_file[MAXLEN];
extern bool g_volume_events;
extern bool g_brightness_events;
extern int64_t g_disable_capture;
extern pid_t g_pid;
extern CGError (*SBSLSTransactionAddPostDecodeAction)(CFTypeRef, void (^)());
