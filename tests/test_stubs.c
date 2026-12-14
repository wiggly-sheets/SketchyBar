#include "test_stubs.h"

int g_connection;
CFTypeRef g_transaction;
int g_space_management_mode;
struct bar_manager g_bar_manager;
void* g_workspace_context;
char g_name[256];
char g_config_file[4096];
bool g_volume_events;
bool g_brightness_events;
int64_t g_disable_capture;
pid_t g_pid;
CGError (*SBSLSTransactionAddPostDecodeAction)(CFTypeRef, void (^)()) = NULL;
