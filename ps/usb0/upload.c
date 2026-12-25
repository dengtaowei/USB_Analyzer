/* Zynq little-endian FunctionFS transport. No USB packet/class interpretation. */
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#include "uba_tx.h"
#ifdef UBA_DMA
#include "uba_live.h"
#endif
#include <errno.h>
#include <fcntl.h>
#include <linux/usb/functionfs.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <time.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error This descriptor table is for little-endian targets
#endif
#define PACKED __attribute__((packed))
#define GUID "{4EB65F27-7D29-4556-A719-959FB0C81EF6}"
#define PROP_NAME "DeviceInterfaceGUID"
struct speed_desc {
    struct usb_interface_descriptor intf;
    struct usb_endpoint_descriptor_no_audio out, in;
} PACKED;
#define SPEED(n) { \
    .intf = {9, USB_DT_INTERFACE, 0, 0, 2, USB_CLASS_VENDOR_SPEC, 0, 0, 1}, \
    .out = {7, USB_DT_ENDPOINT, 0x01, USB_ENDPOINT_XFER_BULK, n, 0}, \
    .in  = {7, USB_DT_ENDPOINT, 0x81, USB_ENDPOINT_XFER_BULK, n, 0} }
struct property {
    struct usb_ext_prop_desc head;
    char name[sizeof(PROP_NAME)];
    uint32_t length;
    char data[sizeof(GUID)];
} PACKED;
static const struct {
    struct usb_functionfs_descs_head_v2 head;
    uint32_t fs_count, hs_count, os_count;
    struct speed_desc fs, hs;
    struct usb_os_desc_header compat_header;
    struct usb_ext_compat_desc compat;
    struct usb_os_desc_header prop_header;
    struct property prop;
} PACKED desc = {
    .head = {FUNCTIONFS_DESCRIPTORS_MAGIC_V2, sizeof(desc),
        FUNCTIONFS_HAS_FS_DESC | FUNCTIONFS_HAS_HS_DESC | FUNCTIONFS_HAS_MS_OS_DESC},
    .fs_count = 3, .hs_count = 3, .os_count = 2,
    .fs = SPEED(64), .hs = SPEED(512),
    /* FunctionFS v5.4 accepts bcdVersion=1 and converts UTF-8 to UTF-16. */
    .compat_header = {.dwLength = sizeof(desc.compat_header)+sizeof(desc.compat),
                      .bcdVersion = 1, .wIndex = 4, .bCount = 1},
    .compat = {.Reserved1 = 1, .CompatibleID = "WINUSB"},
    .prop_header = {.dwLength = sizeof(desc.prop_header)+sizeof(desc.prop),
                    .bcdVersion = 1, .wIndex = 5, .wCount = 1},
    .prop = {{sizeof(struct property), 1, sizeof(PROP_NAME)}, PROP_NAME, sizeof(GUID), GUID}
};
#define LABEL "UBA1 Bulk Upload"
static const struct {
    struct usb_functionfs_strings_head head;
    uint16_t lang;
    char name[sizeof(LABEL)];
} PACKED strings = {
    {FUNCTIONFS_STRINGS_MAGIC, sizeof(strings), 1, 1}, 0x409, LABEL
};

static void timeout_signal(int sig) { (void)sig; }

/* Respect the ChipIdea transfer limit and bound a stalled receiver. */
static int send_piece(void *sink, const uint8_t *p, size_t n)
{
    if (n > 16384) n = 16384;
    alarm(8);
    ssize_t r = write(*(int *)sink, p, n);
    int e = errno;
    alarm(0);
    // This transport is blocking. A transient EAGAIN must not cause an
    // unbounded tight retry loop in the generic, resumable block pump.
    return r >= 0 ? (int)r : (e == EINTR || e == EAGAIN ? -ETIMEDOUT : -e);
}

struct reply { char tag[4]; uint32_t error; uint64_t bytes; } PACKED;
#ifdef UBA_DMA
struct live_sink { struct uba_tx tx; int fd, idle, commands; };

/* Only this child reads FunctionFS OUT. Preserve USB request boundaries even
 * while the parent is producing a continuous, ordered stream on IN. */
static void commands(int source, int channel)
{
    uint8_t b[512];
    for (;;) {
        ssize_t n=read(source,b,sizeof(b));
        if (n<0 && errno==EINTR) continue;
        if (n<0 && (errno==ESHUTDOWN || errno==ENODEV)) {
            struct timespec wait={0,20000000};
            nanosleep(&wait,NULL);
            continue;
        }
        if (n<0) _exit(2);
        if (n && send(channel,b,n,0)!=n) _exit(2);
    }
}

static int stop_requested(void *ctx, uint64_t run)
{
    int fd=((struct live_sink *)ctx)->commands;
    uint8_t b[512];
    ssize_t n=recv(fd,b,sizeof(b),MSG_PEEK|MSG_DONTWAIT);
    if (n<0) return errno==EAGAIN || errno==EINTR ? 0 : -errno;
    if (!n) return -EPIPE;
    if (n!=16 || memcmp(b,"STOP",4)) return 0;
    if (recv(fd,b,sizeof(b),MSG_DONTWAIT)!=16) return -EIO;
    return !memcmp(b+4,"\0\0\0\0",4) && !memcmp(b+8,&run,8);
}
static int send_block(void *ctx, const uint8_t *block, size_t size)
{
    struct live_sink *out = ctx;
    int rc = size ? uba_begin(&out->tx, block, size) : 0;
    if (rc) return rc;
    struct reply hdr = {"BLK1",0,size};
    if (out->idle) hdr.tag[3]='2';
    rc = send_piece(&out->fd, (const uint8_t *)&hdr, sizeof(hdr));
    if (rc != (int)sizeof(hdr)) return rc < 0 ? rc : -EIO;
    if (!size) return 0;
    do rc = uba_pump(&out->tx, send_piece, &out->fd); while (!rc);
    return rc < 0 ? rc : 0;
}
static void live_request(const uint8_t *request, int fd, int channel)
{
    uint32_t ms;
    uint64_t run;
    memcpy(&ms, request+4, 4);
    memcpy(&run, request+8, 8);
    int profile=request[3]=='2'?UBA_IDLE:request[0]=='T'?UBA_TEST:UBA_RAW;
    struct live_sink out = {.fd=fd, .idle=profile==UBA_IDLE, .commands=channel};
    int rc=uba_live(run,ms,profile,send_block,&out,stop_requested);
    if (rc<0 && rc!=-ETIMEDOUT && rc!=-ESHUTDOWN) {
        struct reply error={"BLK1",(uint32_t)-rc,0};
        if (out.idle) error.tag[3]='2';
        send_piece(&fd,(const uint8_t *)&error,sizeof(error));
    }
    if (rc) fprintf(stderr,"record: %s\n",strerror(-rc));
}
#endif

static int transfer(const char *path, int sink)
{
    struct reply info = {"UPL1", 0, 0};
    struct stat st;
    FILE *fp = fopen(path, "rb");
    if (!fp || fstat(fileno(fp), &st)) info.error = errno;
    else if (!S_ISREG(st.st_mode) || st.st_size < UBA_HEADER) info.error = EINVAL;
    else info.bytes = st.st_size;
    int rc = send_piece(&sink, (const uint8_t *)&info, sizeof(info));
    if (rc != (int)sizeof(info) || info.error) {
        if (fp) fclose(fp);
        return rc < 0 ? rc : (info.error ? -(int)info.error : -EIO);
    }
    struct uba_tx tx = {0};
    uint8_t block[UBA_MAX_BLOCK];
    uint64_t left = info.bytes;
    do {
        rc = -EBADMSG;
        if (left < UBA_HEADER || fread(block, 1, UBA_HEADER, fp) != UBA_HEADER) break;
        uint32_t n;
        memcpy(&n, block + 32, sizeof(n));
        if (n > UBA_MAX_BLOCK-UBA_HEADER || n+UBA_HEADER > left ||
            fread(block+UBA_HEADER, 1, n, fp) != n) break;
        left -= n+UBA_HEADER;
        if (!!block[56] != (left == 0)) break;
        rc = uba_begin(&tx, block, UBA_HEADER+n);
        if (rc) break;
        do rc = uba_pump(&tx, send_piece, &sink); while (!rc);
        if (rc < 0) break;
    } while (!tx.finished);
    fclose(fp);
    return rc < 0 ? rc : 0;
}

static void events(int fd)
{
    struct usb_functionfs_event event;
    for (;;) {
        ssize_t n = read(fd, &event, sizeof(event));
        if (n < 0 && errno == EINTR) continue;
        if (n != sizeof(event)) break;
        fprintf(stderr, "ep0 event %u\n", event.type);
        if (event.type == FUNCTIONFS_SETUP) {
            /* No user-defined control requests. Stall unsupported requests. */
            ssize_t stall = (event.u.setup.bRequestType & USB_DIR_IN) ?
                read(fd, NULL, 0) : write(fd, NULL, 0);
            (void)stall;
        }
    }
    _exit(2);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: uba-usb0 FILE.uba /dev/ffs-uba|--stdio\n");
        return 2;
    }
    const bool test = !strcmp(argv[2], "--stdio");
    int ep0, source = STDIN_FILENO, sink = STDOUT_FILENO;
    struct sigaction sa = {.sa_handler = timeout_signal};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGALRM, &sa, NULL);
    if (!test) {
        if (argv[1][0] != '/' || chdir(argv[2])) return 2;
        if ((ep0 = open("ep0", O_RDWR)) < 0 ||
            write(ep0, &desc, sizeof(desc)) != sizeof(desc) ||
            write(ep0, &strings, sizeof(strings)) != sizeof(strings) ||
            (source = open("ep1", O_RDONLY)) < 0 ||
            (sink = open("ep2", O_WRONLY)) < 0) {
            perror("FunctionFS endpoints");
            return 2;
        }
        /* ep0 stays responsive even when a bulk transfer stalls. */
        pid_t owner = getpid();
        pid_t worker = fork();
        if (worker < 0) { perror("fork"); return 2; }
        if (!worker) {
            if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() != owner) _exit(2);
            close(source);
            close(sink);
            events(ep0);
        }
#ifdef UBA_DMA
        int pair[2];
        if (socketpair(AF_UNIX,SOCK_SEQPACKET,0,pair)) return 2;
        worker=fork();
        if (worker<0) return 2;
        if (!worker) {
            if (prctl(PR_SET_PDEATHSIG,SIGTERM) || getppid()!=owner) _exit(2);
            close(pair[0]); close(ep0); close(sink);
            commands(source,pair[1]);
            _exit(2);
        }
        close(pair[1]); close(source);
        source=pair[0];
#endif
        fprintf(stderr, "UBA1 ready\n");
    }
    for (;;) {
        uint8_t request[512];
        ssize_t n = read(source, request, test ? 4 : sizeof(request));
        if (n < 0 && (errno == EINTR || errno == ESHUTDOWN || errno == ENODEV)) continue;
        if (n < 0) { perror("bulk OUT"); return 2; }
        if (!n && test) return 0;
#ifdef UBA_DMA
        if (!n) return 2;
        if (!test && n==16 && !memcmp(request,"CAP2",4)) {
            // Firmware advertises the command. REC2 additionally verifies PL IDL1.
            struct reply caps={"CAP2",0,3}; /* IDLE | STOP */
            send_piece(&sink,(const uint8_t *)&caps,sizeof(caps));
            continue;
        }
        if (!test && n==16 && (!memcmp(request,"REC1",4) ||
                !memcmp(request,"REC2",4) || !memcmp(request,"TST1",4))) {
            live_request(request,sink,source);
            continue;
        }
#endif
        if (n != 4 || memcmp(request, "GET1", 4)) continue;
        int rc = transfer(argv[1], sink);
        fprintf(stderr, "GET1 %s\n", rc ? strerror(-rc) : "complete");
        if (test && rc) return 1;
    }
}
