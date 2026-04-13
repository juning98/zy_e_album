#include "ea_err.h"

#include <stddef.h>

static const char *s_err_strings[] = {
    [0]                    = "OK",
    [1]                    = "GENERIC",
    [2]                    = "NO_MEM",
    [3]                    = "TIMEOUT",
    [4]                    = "INVALID",
    [5]                    = "NOT_FOUND",
    [6]                    = "BUSY",
    [7]                    = "STATE",
    [0x1001]               = "SPI_LOCKED",
    [0x1002]               = "SPI_TIMEOUT",
    [0x2001]               = "DISPLAY_INIT",
    [0x2002]               = "DISPLAY_PARAM",
    [0x2003]               = "DISPLAY_HW",
    [0x2004]               = "DISPLAY_BUSY",
    [0x3001]               = "NET_LINK_DOWN",
    [0x3002]               = "NET_CONNECT",
    [0x3003]               = "NET_TIMEOUT",
    [0x3004]               = "NET_PARSE",
    [0x3005]               = "NET_NO_TASK",
    [0x3006]               = "NET_SERVER",
    [0x4001]               = "STORAGE_INIT",
    [0x4002]               = "STORAGE_READ",
    [0x4003]               = "STORAGE_WRITE",
    [0x5001]               = "PROV_WIFI",
    [0x5002]               = "PROV_HTTP",
    [0x6001]               = "APP_INIT",
};

const char *ea_err_to_str(ea_err_t err)
{
    for (size_t i = 0; i < sizeof(s_err_strings) / sizeof(s_err_strings[0]); i++) {
        if (s_err_strings[i] != NULL && (ea_err_t)i == err) {
            return s_err_strings[i];
        }
    }
    return "UNKNOWN";
}
