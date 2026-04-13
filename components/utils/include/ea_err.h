#ifndef EA_ERR_H
#define EA_ERR_H

#include <stdint.h>

typedef uint32_t ea_err_t;

#define EA_OK             ((ea_err_t)0)
#define EA_ERR_GENERIC         ((ea_err_t)1)
#define EA_ERR_NO_MEM          ((ea_err_t)2)
#define EA_ERR_TIMEOUT         ((ea_err_t)3)
#define EA_ERR_INVALID         ((ea_err_t)4)
#define EA_ERR_NOT_FOUND       ((ea_err_t)5)
#define EA_ERR_BUSY            ((ea_err_t)6)
#define EA_ERR_STATE            ((ea_err_t)7)
#define EA_ERR_NOT_INITIALIZED  ((ea_err_t)8)
#define EA_ERR_NOT_SUPPORTED   ((ea_err_t)9)
#define EA_ERR_INVALID_STATE   ((ea_err_t)10)

#define EA_ERR_SPI_BASE   ((ea_err_t)0x1000)
#define EA_ERR_SPI_LOCKED (EA_ERR_SPI_BASE + 1)
#define EA_ERR_SPI_TIMEOUT (EA_ERR_SPI_BASE + 2)
#define EA_ERR_SPI_INIT_FAILED (EA_ERR_SPI_BASE + 3)

#define EA_ERR_DISPLAY_BASE   ((ea_err_t)0x2000)
#define EA_ERR_DISPLAY_INIT  (EA_ERR_DISPLAY_BASE + 1)
#define EA_ERR_DISPLAY_PARAM (EA_ERR_DISPLAY_BASE + 2)
#define EA_ERR_DISPLAY_HW    (EA_ERR_DISPLAY_BASE + 3)
#define EA_ERR_DISPLAY_BUSY  (EA_ERR_DISPLAY_BASE + 4)
#define EA_ERR_DISP_IO_FAILED (EA_ERR_DISPLAY_BASE + 5)

#define EA_ERR_NET_BASE       ((ea_err_t)0x3000)
#define EA_ERR_NET_LINK_DOWN  (EA_ERR_NET_BASE + 1)
#define EA_ERR_NET_CONNECT    (EA_ERR_NET_BASE + 2)
#define EA_ERR_NET_TIMEOUT    (EA_ERR_NET_BASE + 3)
#define EA_ERR_NET_PARSE      (EA_ERR_NET_BASE + 4)
#define EA_ERR_NET_NO_TASK    (EA_ERR_NET_BASE + 5)
#define EA_ERR_NET_SERVER     (EA_ERR_NET_BASE + 6)

#define EA_ERR_STORAGE_BASE   ((ea_err_t)0x4000)
#define EA_ERR_STORAGE_INIT   (EA_ERR_STORAGE_BASE + 1)
#define EA_ERR_STORAGE_READ   (EA_ERR_STORAGE_BASE + 2)
#define EA_ERR_STORAGE_WRITE  (EA_ERR_STORAGE_BASE + 3)

#define EA_ERR_PROV_BASE      ((ea_err_t)0x5000)
#define EA_ERR_PROV_WIFI     (EA_ERR_PROV_BASE + 1)
#define EA_ERR_PROV_HTTP      (EA_ERR_PROV_BASE + 2)

#define EA_ERR_APP_BASE       ((ea_err_t)0x6000)
#define EA_ERR_APP_INIT      (EA_ERR_APP_BASE + 1)

const char *ea_err_to_str(ea_err_t err);

#endif
