#ifndef UBA_CAPTURE_H
#define UBA_CAPTURE_H
#include "uba_pages.h"

/* The same contract is usable by any ordered control channel. The transport
 * supplies one complete command and never interprets filter settings. */
enum uba_profile { UBA_RAW, UBA_TEST, UBA_FILTER };
#include "uba_contract.h"
enum { UBA_CAPS=UBA_CAP_STOP | UBA_CAP_FILTER | UBA_CAP_WATCH | UBA_CAP_FS | UBA_CAP_BUS | UBA_CAP_POLL_SUMMARY };
enum uba_op { UBA_UNKNOWN, UBA_QUERY, UBA_START, UBA_STOP, UBA_UPDATE };
struct uba_request {
    enum uba_profile profile;
    uint64_t run;
    unsigned extended, fs;
    uint32_t ms, bank[UBA_BANK_WORDS];
};
enum uba_op uba_decode_command(const uint8_t *data, size_t size, struct uba_request *out);
int uba_watch_armed(const uint32_t *bank);
int uba_validate_request(const struct uba_request *req);
enum uba_format uba_capture_format(enum uba_profile profile);
#endif
