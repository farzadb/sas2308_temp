/*
 * sas2308_temp.c
 *
 * Reads the IOC temperature from a Broadcom/LSI SAS2308 HBA via the
 * mpt3sas kernel driver's MPT3COMMAND ioctl interface.
 *
 * Struct definitions and constants copied from (Linux 6.14 kernel tree):
 *   drivers/scsi/mpt3sas/mpt3sas_ctl.h   -- mpt3_ioctl_*, MPT3COMMAND, MPT3IOCINFO
 *   drivers/scsi/mpt3sas/mpi/mpi2.h      -- MPI2_FUNCTION_CONFIG, SGE types,
 *                                            MPI2_IOCSTATUS_*
 *   drivers/scsi/mpt3sas/mpi/mpi2_cnfg.h -- Mpi2ConfigRequest_t, Mpi2ConfigReply_t,
 *                                            Mpi2IOUnitPage7_t, MPI2_CONFIG_*
 *
 * Two-step MPI2 CONFIG sequence:
 *   1. Action=PAGE_HEADER  -> firmware returns PageLength in the reply header
 *   2. Action=READ_CURRENT -> firmware DMA's the page into our data_in buffer
 *
 * Build: gcc -Wall -Wextra -O2 -o sas2308_temp sas2308_temp.c
 * Run:   sudo ./sas2308_temp [--json] [/dev/mpt3sasctl]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <errno.h>

/* =========================================================================
 * Definitions from drivers/scsi/mpt3sas/mpt3sas_ctl.h
 * ========================================================================= */

#define MPT3_MAGIC_NUMBER 'L'

struct mpt3_ioctl_header {
    uint32_t ioc_number;
    uint32_t port_number;
    uint32_t max_data_size;
};

struct mpt3_ioctl_pci_info {
    union {
        struct {
            uint32_t device   :5;
            uint32_t function :3;
            uint32_t bus      :24;
        } bits;
        uint32_t word;
    } u;
    uint32_t segment_id;
};

struct mpt3_ioctl_iocinfo {
    struct mpt3_ioctl_header  hdr;
    uint32_t adapter_type;
    uint32_t port_number;
    uint32_t pci_id;
    uint32_t hw_rev;
    uint32_t subsystem_device;
    uint32_t subsystem_vendor;
    uint32_t rsvd0;
    uint32_t firmware_version;
    uint32_t bios_version;
    uint8_t  driver_version[32];
    uint8_t  rsvd1;
    uint8_t  scsi_id;
    uint8_t  driver_capability;
    uint8_t  rsvd2;
    struct mpt3_ioctl_pci_info pci_information;
};

struct mpt3_ioctl_command {
    struct mpt3_ioctl_header hdr;
    uint32_t timeout;
    void    *reply_frame_buf_ptr;
    void    *data_in_buf_ptr;
    void    *data_out_buf_ptr;
    void    *sense_data_ptr;
    uint32_t max_reply_bytes;
    uint32_t data_in_size;
    uint32_t data_out_size;
    uint32_t max_sense_bytes;
    uint32_t data_sge_offset;
    uint8_t  mf[1];
};

#define MPT3IOCINFO _IOWR(MPT3_MAGIC_NUMBER, 17, struct mpt3_ioctl_iocinfo)
#define MPT3COMMAND _IOWR(MPT3_MAGIC_NUMBER, 20, struct mpt3_ioctl_command)

/* =========================================================================
 * Definitions from drivers/scsi/mpt3sas/mpi/mpi2.h
 * ========================================================================= */

#define MPI2_FUNCTION_CONFIG        (0x04)
#define MPI2_IOCSTATUS_MASK         (0x7FFF)
#define MPI2_IOCSTATUS_SUCCESS      (0x0000)

/* MPI2_IOCSTATUS_CONFIG_* from mpi2.h */
#define MPI2_IOCSTATUS_CONFIG_INVALID_ACTION (0x0020)
#define MPI2_IOCSTATUS_CONFIG_INVALID_TYPE   (0x0021)
#define MPI2_IOCSTATUS_CONFIG_INVALID_PAGE   (0x0022)
#define MPI2_IOCSTATUS_CONFIG_INVALID_DATA   (0x0023)
#define MPI2_IOCSTATUS_CONFIG_NO_DEFAULTS    (0x0024)
#define MPI2_IOCSTATUS_CONFIG_CANT_COMMIT    (0x0025)

/* =========================================================================
 * Definitions from drivers/scsi/mpt3sas/mpi/mpi2_cnfg.h
 * ========================================================================= */

#define MPI2_CONFIG_PAGETYPE_IO_UNIT         (0x00)
#define MPI2_CONFIG_ACTION_PAGE_HEADER       (0x00)
#define MPI2_CONFIG_ACTION_PAGE_READ_CURRENT (0x01)
#define MPI2_IOUNITPAGE7_PAGEVERSION         (0x05)

/* IOCTemperatureUnits values */
#define MPI2_IOUNITPAGE7_IOC_TEMP_NOT_PRESENT (0x00)
#define MPI2_IOUNITPAGE7_IOC_TEMP_FAHRENHEIT  (0x01)
#define MPI2_IOUNITPAGE7_IOC_TEMP_CELSIUS     (0x02)

/*
 * MPI2_CONFIG_PAGE_HEADER (Mpi2ConfigPageHeader_t)
 * Source: mpi2_cnfg.h
 */
typedef struct {
    uint8_t PageVersion;  /* 0x00 */
    uint8_t PageLength;   /* 0x01 - page size in dwords, including this header */
    uint8_t PageNumber;   /* 0x02 */
    uint8_t PageType;     /* 0x03 */
} Mpi2ConfigPageHeader_t;

/*
 * MPI2_CONFIG_REQUEST (Mpi2ConfigRequest_t)
 * Source: mpi2_cnfg.h
 *
 * The SGE (PageBufferSGE) lives at offset 0x1C and is written by the kernel
 * driver after copying the first data_sge_offset*4 bytes from userspace.
 * We therefore define this struct only up to PageAddress (offset 0x1C = 28 B).
 * data_sge_offset must be set to 7 (28 / 4).
 */
typedef struct {
    uint8_t  Action;        /* 0x00 */
    uint8_t  SGLFlags;      /* 0x01 */
    uint8_t  ChainOffset;   /* 0x02 */
    uint8_t  Function;      /* 0x03 */
    uint16_t ExtPageLength; /* 0x04 */
    uint8_t  ExtPageType;   /* 0x06 */
    uint8_t  MsgFlags;      /* 0x07 */
    uint8_t  VP_ID;         /* 0x08 */
    uint8_t  VF_ID;         /* 0x09 */
    uint16_t Reserved1;     /* 0x0A */
    uint8_t  Reserved2;     /* 0x0C */
    uint8_t  ProxyVF_ID;    /* 0x0D */
    uint16_t Reserved4;     /* 0x0E */
    uint32_t Reserved3;     /* 0x10 */
    Mpi2ConfigPageHeader_t Header;  /* 0x14 */
    uint32_t PageAddress;   /* 0x18 */
    /* PageBufferSGE at 0x1C -- built by kernel; not part of this struct */
} Mpi2ConfigRequest_t;

/*
 * MPI2_CONFIG_REPLY (Mpi2ConfigReply_t)
 * Source: mpi2_cnfg.h
 */
typedef struct {
    uint8_t  Action;        /* 0x00 */
    uint8_t  SGLFlags;      /* 0x01 */
    uint8_t  MsgLength;     /* 0x02 */
    uint8_t  Function;      /* 0x03 */
    uint16_t ExtPageLength; /* 0x04 */
    uint8_t  ExtPageType;   /* 0x06 */
    uint8_t  MsgFlags;      /* 0x07 */
    uint8_t  VP_ID;         /* 0x08 */
    uint8_t  VF_ID;         /* 0x09 */
    uint16_t Reserved1;     /* 0x0A */
    uint16_t Reserved2;     /* 0x0C */
    uint16_t IOCStatus;     /* 0x0E */
    uint32_t IOCLogInfo;    /* 0x10 */
    Mpi2ConfigPageHeader_t Header;  /* 0x14 */
    /* Total: 24 bytes */
} Mpi2ConfigReply_t;

/*
 * MPI2_CONFIG_PAGE_IO_UNIT_7 (Mpi2IOUnitPage7_t)
 * Source: mpi2_cnfg.h
 * Page version 0x05, PageLength = 10 dwords (40 bytes).
 */
typedef struct {
    Mpi2ConfigPageHeader_t Header;          /* 0x00 */
    uint8_t  CurrentPowerMode;              /* 0x04 */
    uint8_t  PreviousPowerMode;             /* 0x05 */
    uint8_t  PCIeWidth;                     /* 0x06 */
    uint8_t  PCIeSpeed;                     /* 0x07 */
    uint32_t ProcessorState;               /* 0x08 */
    uint32_t PowerManagementCapabilities;  /* 0x0C */
    uint16_t IOCTemperature;              /* 0x10 */
    uint8_t  IOCTemperatureUnits;         /* 0x12 */
    uint8_t  IOCSpeed;                    /* 0x13 */
    uint16_t BoardTemperature;            /* 0x14 */
    uint8_t  BoardTemperatureUnits;       /* 0x16 */
    uint8_t  Reserved3;                   /* 0x17 */
    uint32_t BoardPowerRequirement;       /* 0x18 */
    uint32_t PCISlotPowerAllocation;      /* 0x1C */
    uint8_t  Flags;                       /* 0x20 */
    uint8_t  Reserved6;                   /* 0x21 */
    uint16_t Reserved7;                   /* 0x22 */
    uint32_t Reserved8;                   /* 0x24 */
    /* Total: 40 bytes = 10 dwords */
} Mpi2IOUnitPage7_t;

/* =========================================================================
 * Compile-time layout sanity checks
 * ========================================================================= */

_Static_assert(sizeof(Mpi2ConfigRequest_t)  == 28,
    "Mpi2ConfigRequest_t must be 28 bytes (7 dwords, up to but not including SGE)");
_Static_assert(sizeof(Mpi2ConfigReply_t)    == 24,
    "Mpi2ConfigReply_t size mismatch");
_Static_assert(sizeof(Mpi2IOUnitPage7_t)    == 40,
    "Mpi2IOUnitPage7_t must be 40 bytes (10 dwords)");
_Static_assert(offsetof(Mpi2IOUnitPage7_t, IOCTemperature)     == 0x10,
    "IOCTemperature offset wrong");
_Static_assert(offsetof(Mpi2IOUnitPage7_t, IOCTemperatureUnits) == 0x12,
    "IOCTemperatureUnits offset wrong");
_Static_assert(offsetof(Mpi2ConfigReply_t, IOCStatus) == 0x0E,
    "IOCStatus offset wrong");
_Static_assert(offsetof(Mpi2ConfigReply_t, Header)    == 0x14,
    "Reply Header offset wrong");

/* =========================================================================
 * Implementation
 * ========================================================================= */

#define DEFAULT_DEVICE    "/dev/mpt3sasctl"
#define MAX_IOC_NUMBER    8
#define REPLY_BUF_SIZE    256
#define IOCTL_TIMEOUT_SEC 30

/* SGE starts at byte 28 = 7 dwords within the CONFIG request message frame */
#define CONFIG_SGE_DWORD_OFFSET 7

static const char *iocstatus_str(uint16_t s)
{
    switch (s & MPI2_IOCSTATUS_MASK) {
    case MPI2_IOCSTATUS_CONFIG_INVALID_ACTION: return "INVALID_ACTION";
    case MPI2_IOCSTATUS_CONFIG_INVALID_TYPE:   return "INVALID_TYPE";
    case MPI2_IOCSTATUS_CONFIG_INVALID_PAGE:   return "INVALID_PAGE";
    case MPI2_IOCSTATUS_CONFIG_INVALID_DATA:   return "INVALID_DATA";
    case MPI2_IOCSTATUS_CONFIG_NO_DEFAULTS:    return "NO_DEFAULTS";
    case MPI2_IOCSTATUS_CONFIG_CANT_COMMIT:    return "CANT_COMMIT";
    default:                                    return "UNKNOWN";
    }
}

static void hexdump(const char *label, const uint8_t *buf, size_t len)
{
    fprintf(stderr, "%s (%zu bytes):\n", label, len);
    for (size_t i = 0; i < len; i++) {
        fprintf(stderr, "%02x ", buf[i]);
        if ((i + 1) % 16 == 0)
            fprintf(stderr, "\n");
    }
    if (len % 16)
        fprintf(stderr, "\n");
}

/*
 * Probe ioc numbers 0..MAX_IOC_NUMBER-1 via MPT3IOCINFO.
 * Returns 0 and sets *ioc_out on success, -1 if none respond.
 */
static int find_ioc(int fd, int *ioc_out)
{
    struct mpt3_ioctl_iocinfo info;
    for (int n = 0; n < MAX_IOC_NUMBER; n++) {
        memset(&info, 0, sizeof(info));
        info.hdr.ioc_number = (uint32_t)n;
        if (ioctl(fd, MPT3IOCINFO, &info) == 0) {
            *ioc_out = n;
            return 0;
        }
    }
    return -1;
}

/*
 * Submit one MPI2 CONFIG request via MPT3COMMAND.
 *
 * action     - MPI2_CONFIG_ACTION_PAGE_HEADER or _READ_CURRENT
 * hdr_in     - config page header to embed in the request
 * data_buf   - for READ_CURRENT: caller-allocated buffer for page data;
 *              NULL for PAGE_HEADER (no data transfer)
 * data_len   - byte length of data_buf (0 for PAGE_HEADER step)
 * reply_out  - filled with the reply frame on return
 *
 * Returns 0 on ioctl success, negative errno on failure.
 */
static int do_config_request(int fd, int ioc_num,
                             uint8_t action,
                             const Mpi2ConfigPageHeader_t *hdr_in,
                             void *data_buf, uint32_t data_len,
                             Mpi2ConfigReply_t *reply_out)
{
    /*
     * Allocate a contiguous buffer:
     *   [mpt3_ioctl_command fixed fields]
     *   [Mpi2ConfigRequest_t in mf[]]
     *
     * Use offsetof to find where mf[] starts; the struct's flexible mf[1]
     * provides only 1 byte, so we allocate the rest explicitly.
     */
    size_t mf_offset = offsetof(struct mpt3_ioctl_command, mf);
    size_t mf_size   = sizeof(Mpi2ConfigRequest_t);
    size_t total     = mf_offset + mf_size;

    uint8_t *cmdbuf = calloc(1, total);
    if (!cmdbuf)
        return -ENOMEM;

    struct mpt3_ioctl_command *cmd = (struct mpt3_ioctl_command *)cmdbuf;

    /* Reply buffer in caller's stack; we fill it before passing to ioctl */
    uint8_t reply_buf[REPLY_BUF_SIZE];
    memset(reply_buf, 0, sizeof(reply_buf));

    cmd->hdr.ioc_number    = (uint32_t)ioc_num;
    cmd->timeout           = IOCTL_TIMEOUT_SEC;
    cmd->reply_frame_buf_ptr = reply_buf;
    cmd->max_reply_bytes   = REPLY_BUF_SIZE;
    cmd->data_sge_offset   = CONFIG_SGE_DWORD_OFFSET;
    cmd->data_in_buf_ptr   = (data_len > 0) ? data_buf : NULL;
    cmd->data_in_size      = data_len;
    cmd->data_out_buf_ptr  = NULL;
    cmd->data_out_size     = 0;
    cmd->sense_data_ptr    = NULL;
    cmd->max_sense_bytes   = 0;

    /* Build the Mpi2ConfigRequest_t in cmd->mf[] */
    Mpi2ConfigRequest_t *req = (Mpi2ConfigRequest_t *)cmd->mf;
    req->Action   = action;
    req->Function = MPI2_FUNCTION_CONFIG;
    req->Header   = *hdr_in;
    /* PageAddress = 0: global/form 0 address, valid for IO Unit pages */

    /*
     * The kernel driver reads CONFIG_SGE_DWORD_OFFSET*4 = 28 bytes from mf[],
     * then builds its own SGE (pointing at kernel DMA buffers) at byte 28.
     * We must not set anything beyond byte 27 in mf[]; the SGE we zeroed is
     * discarded by the kernel.
     */

    int ret = ioctl(fd, MPT3COMMAND, cmdbuf);
    int saved_errno = errno;

    free(cmdbuf);

    if (ret < 0)
        return -saved_errno;

    /* Copy reply to caller; IOCStatus lives at offset 0x0E */
    memcpy(reply_out, reply_buf, sizeof(Mpi2ConfigReply_t));
    return 0;
}

/*
 * Two-step MPI2 CONFIG read for IO Unit Page 7.
 * Returns 0 and fills *page_out on success.
 * Returns negative errno on ioctl failure, -3 on firmware error.
 */
static int read_iounit_page7(int fd, int ioc_num, Mpi2IOUnitPage7_t *page_out)
{
    Mpi2ConfigPageHeader_t hdr = {
        .PageVersion = 0,            /* firmware fills this in the reply */
        .PageLength  = 0,
        .PageNumber  = 7,
        .PageType    = MPI2_CONFIG_PAGETYPE_IO_UNIT,
    };
    Mpi2ConfigReply_t reply;
    int rc;

    /* ---- Step 1: PAGE_HEADER ------------------------------------------ */
    rc = do_config_request(fd, ioc_num,
                           MPI2_CONFIG_ACTION_PAGE_HEADER,
                           &hdr, NULL, 0, &reply);
    if (rc < 0) {
        fprintf(stderr, "Error: ioctl failed (PAGE_HEADER): %s\n", strerror(-rc));
        return rc;
    }

    uint16_t status = reply.IOCStatus & MPI2_IOCSTATUS_MASK;
    if (status != MPI2_IOCSTATUS_SUCCESS) {
        fprintf(stderr, "Error: IOC status 0x%04x (%s) on PAGE_HEADER\n",
                status, iocstatus_str(status));
        hexdump("Reply frame", (uint8_t *)&reply, sizeof(reply));
        return -3;
    }

    uint8_t page_len_dwords = reply.Header.PageLength;
    if (page_len_dwords == 0) {
        fprintf(stderr,
            "Error: firmware returned PageLength=0 for IOUnit Page7 -- "
            "page may not be supported by this firmware version\n");
        return -3;
    }

    uint32_t page_bytes = (uint32_t)page_len_dwords * 4;

    /* Warn if smaller than our struct but proceed if temp fields fit */
    if (page_bytes < sizeof(Mpi2IOUnitPage7_t)) {
        fprintf(stderr,
            "Warning: firmware PageLength=%u dwords, expected %zu -- "
            "older firmware? Proceeding if temperature fields are present.\n",
            page_len_dwords, sizeof(Mpi2IOUnitPage7_t) / 4);
    }
    if (page_bytes < (uint32_t)(offsetof(Mpi2IOUnitPage7_t, IOCTemperatureUnits) + 1)) {
        fprintf(stderr,
            "Error: firmware page (%u bytes) too small to contain temperature field\n",
            page_bytes);
        return -3;
    }

    /* ---- Step 2: READ_CURRENT ----------------------------------------- */
    void *page_buf = calloc(1, page_bytes);
    if (!page_buf)
        return -ENOMEM;

    /*
     * Use the header the firmware returned (it has the correct PageLength,
     * PageVersion, and PageType set), as required by the MPI2 protocol.
     */
    hdr = reply.Header;
    rc = do_config_request(fd, ioc_num,
                           MPI2_CONFIG_ACTION_PAGE_READ_CURRENT,
                           &hdr, page_buf, page_bytes, &reply);
    if (rc < 0) {
        fprintf(stderr, "Error: ioctl failed (READ_CURRENT): %s\n", strerror(-rc));
        free(page_buf);
        return rc;
    }

    status = reply.IOCStatus & MPI2_IOCSTATUS_MASK;
    if (status != MPI2_IOCSTATUS_SUCCESS) {
        fprintf(stderr, "Error: IOC status 0x%04x (%s) on READ_CURRENT\n",
                status, iocstatus_str(status));
        hexdump("Reply frame", (uint8_t *)&reply, sizeof(reply));
        free(page_buf);
        return -3;
    }

    memset(page_out, 0, sizeof(*page_out));
    size_t copy_bytes = page_bytes < sizeof(*page_out) ? page_bytes : sizeof(*page_out);
    memcpy(page_out, page_buf, copy_bytes);
    free(page_buf);
    return 0;
}

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s [--json] [device]\n"
        "  device  path to mpt3sas control device (default: %s)\n"
        "  --json  emit {\"temp_c\": N} instead of plain text\n",
        prog, DEFAULT_DEVICE);
}

int main(int argc, char *argv[])
{
    int         json_out = 0;
    const char *device   = DEFAULT_DEVICE;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) {
            json_out = 1;
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 1;
        } else {
            device = argv[i];
        }
    }

    int fd = open(device, O_RDWR);
    if (fd < 0) {
        if (errno == ENOENT)
            fprintf(stderr, "Error: device not found: %s\n"
                    "  (is mpt3sas loaded? try: modprobe mpt3sas)\n", device);
        else if (errno == EACCES || errno == EPERM)
            fprintf(stderr, "Error: permission denied on %s -- must run as root\n", device);
        else
            fprintf(stderr, "Error: cannot open %s: %s\n", device, strerror(errno));
        return 2;
    }

    int ioc_num = -1;
    if (find_ioc(fd, &ioc_num) < 0) {
        fprintf(stderr,
            "Error: no mpt3sas IOC responded on %s\n"
            "  (is the SAS HBA present and driver loaded?)\n", device);
        close(fd);
        return 2;
    }

    Mpi2IOUnitPage7_t page;
    int rc = read_iounit_page7(fd, ioc_num, &page);
    close(fd);

    if (rc == -ENOMEM) {
        fprintf(stderr, "Error: out of memory\n");
        return 1;
    }
    if (rc < 0)
        return 3;

    if (page.IOCTemperatureUnits == MPI2_IOUNITPAGE7_IOC_TEMP_NOT_PRESENT) {
        fprintf(stderr,
            "Error: IOC temperature sensor not present (firmware reports NOT_PRESENT)\n"
            "  Firmware may not support IOUnitPage7 temperature monitoring.\n");
        return 3;
    }

    int temp_c;
    if (page.IOCTemperatureUnits == MPI2_IOUNITPAGE7_IOC_TEMP_CELSIUS) {
        temp_c = (int)(uint16_t)page.IOCTemperature;
    } else {
        /* Fahrenheit: F = C*9/5 + 32  =>  C = (F - 32) * 5 / 9 */
        temp_c = (int)(((int)page.IOCTemperature - 32) * 5 / 9);
    }

    if (json_out)
        printf("{\"temp_c\": %d}\n", temp_c);
    else
        printf("IOC Temperature: %d C\n", temp_c);

    return 0;
}
