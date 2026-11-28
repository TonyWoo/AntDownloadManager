#ifndef ANT_ED2K_LINK_H
#define ANT_ED2K_LINK_H

#include "common.h"

#define ANT_ED2K_MAX_ENDPOINTS 16

typedef struct {
    char     host[128];
    uint16_t port;
} AntEd2kEndpoint;

typedef struct {
    wchar_t filename[MAX_PATH];
    uint64_t file_size;
    uint8_t  file_hash[16];       /* 128-bit MD4 eD2k file hash */
    wchar_t  aich_hash[64];       /* optional h=<AICH> */

    AntEd2kEndpoint sources[ANT_ED2K_MAX_ENDPOINTS];
    int source_count;

    AntEd2kEndpoint servers[ANT_ED2K_MAX_ENDPOINTS];
    int server_count;
} AntEd2kLink;

bool ant_is_ed2k_url(const wchar_t *text);
bool ant_ed2k_parse_link(const wchar_t *url, AntEd2kLink *out);

#endif /* ANT_ED2K_LINK_H */
