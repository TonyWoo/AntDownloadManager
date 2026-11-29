#include "core/protocol.h"

#define ANT_MAX_PROTOCOLS 16

static const AntProtocolHandler *g_protocols[ANT_MAX_PROTOCOLS];
static int  g_protocol_count = 0;
static bool g_builtins_registered = false;
static bool g_protocols_initialized = false;

bool ant_protocol_register(const AntProtocolHandler *handler) {
    if (!handler || handler->id == ANT_PROTO_UNKNOWN) return false;
    for (int i = 0; i < g_protocol_count; i++) {
        if (g_protocols[i]->id == handler->id) {
            g_protocols[i] = handler;
            return true;
        }
    }
    if (g_protocol_count >= ANT_MAX_PROTOCOLS) return false;
    g_protocols[g_protocol_count++] = handler;
    return true;
}

void ant_protocol_register_builtins(void) {
    if (g_builtins_registered) return;
    g_builtins_registered = true;
    ant_protocol_register(ant_proto_ed2k_handler());
    ant_protocol_register(ant_proto_hls_handler());
    ant_protocol_register(ant_proto_ytdlp_handler());
    ant_protocol_register(ant_proto_http_handler());
    /* Future protocols register before HTTP fallback */
}

bool ant_protocol_init_all(void) {
    ant_protocol_register_builtins();
    if (g_protocols_initialized) return true;

    bool all_ok = true;
    for (int i = 0; i < g_protocol_count; i++) {
        if (g_protocols[i]->global_init) {
            if (!g_protocols[i]->global_init()) {
                all_ok = false;
            }
        }
    }
    g_protocols_initialized = true;
    return all_ok;
}

void ant_protocol_shutdown_all(void) {
    if (!g_protocols_initialized) return;
    for (int i = g_protocol_count - 1; i >= 0; i--) {
        if (g_protocols[i]->global_shutdown) {
            g_protocols[i]->global_shutdown();
        }
    }
    g_protocols_initialized = false;
}

const AntProtocolHandler *ant_protocol_find_by_id(AntProtocolId id) {
    ant_protocol_register_builtins();
    for (int i = 0; i < g_protocol_count; i++) {
        if (g_protocols[i]->id == id) return g_protocols[i];
    }
    return NULL;
}

const AntProtocolHandler *ant_protocol_find_for_uri(const wchar_t *uri) {
    if (!uri || !uri[0]) return NULL;
    ant_protocol_register_builtins();
    for (int i = 0; i < g_protocol_count; i++) {
        if (g_protocols[i]->can_handle_uri && g_protocols[i]->can_handle_uri(uri)) {
            return g_protocols[i];
        }
    }
    return NULL;
}

bool ant_protocol_extract_uri_info(const wchar_t *uri, AntUriInfo *out_info) {
    if (!uri || !out_info) return false;
    memset(out_info, 0, sizeof(*out_info));
    const AntProtocolHandler *h = ant_protocol_find_for_uri(uri);
    if (!h || !h->extract_uri_info) return false;
    return h->extract_uri_info(uri, out_info);
}

bool ant_protocol_is_supported_uri(const wchar_t *uri) {
    return ant_protocol_find_for_uri(uri) != NULL;
}

const wchar_t *ant_protocol_display_name(AntProtocolId id) {
    const AntProtocolHandler *h = ant_protocol_find_by_id(id);
    return (h && h->display_name) ? h->display_name : L"Unknown";
}

int ant_protocol_count(void) {
    ant_protocol_register_builtins();
    return g_protocol_count;
}

const AntProtocolHandler *ant_protocol_get_at(int index) {
    ant_protocol_register_builtins();
    if (index < 0 || index >= g_protocol_count) return NULL;
    return g_protocols[index];
}
