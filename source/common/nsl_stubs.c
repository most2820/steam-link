/* Stubs for subsystems excluded from this LAN build:
 * cloud remote connection, auto-updater, HOME-menu shortcut installer.
 * The runtime guards every cloud use with a NULL connection pointer. */
#include "remote_connection.h"
#include "updater.h"
#include "platform/shortcut.h"

#include <stddef.h>
#include <stdint.h>

sl_remote_connection *sl_remote_connection_create(const IHS_ClientConfig *config,
                                                  const sl_remote_callbacks *callbacks,
                                                  void *context) {
    (void) config;
    (void) callbacks;
    (void) context;
    return NULL;
}

sl_remote *sl_remote_connection_protocol(sl_remote_connection *connection) {
    (void) connection;
    return NULL;
}

void sl_remote_connection_update(sl_remote_connection *connection, uint64_t monotonic_ms) {
    (void) connection;
    (void) monotonic_ms;
}

#if NSL_DIAGNOSTICS
void sl_remote_connection_describe(const sl_remote_connection *connection, uint64_t monotonic_ms,
                                   char *out, size_t capacity) {
    (void) connection;
    (void) monotonic_ms;
    if (capacity) out[0] = '\0';
}
#endif

void sl_remote_connection_set_bridge_mode(sl_remote_connection *connection, bool enabled) {
    (void) connection;
    (void) enabled;
}

void sl_remote_connection_set_active(sl_remote_connection *connection, bool active) {
    (void) connection;
    (void) active;
}

void sl_remote_connection_destroy(sl_remote_connection *connection) { (void) connection; }

sl_remote *sl_remote_create(const IHS_ClientConfig *config, const sl_remote_callbacks *callbacks,
                            void *context) {
    (void) config;
    (void) callbacks;
    (void) context;
    return NULL;
}

void sl_remote_destroy(sl_remote *remote) { (void) remote; }
bool sl_remote_open(sl_remote *remote) { (void) remote; return false; }
void sl_remote_close(sl_remote *remote) { (void) remote; }
bool sl_remote_ready(const sl_remote *remote) { (void) remote; return false; }
bool sl_remote_failed(const sl_remote *remote) { (void) remote; return false; }

bool sl_remote_watch(sl_remote *remote, const sl_remote_peer *peers, size_t count) {
    (void) remote;
    (void) peers;
    (void) count;
    return false;
}

bool sl_remote_set_paired_accounts(sl_remote *remote, const uint64_t *accounts, size_t count) {
    (void) remote;
    (void) accounts;
    (void) count;
    return false;
}

bool sl_remote_register_status(sl_remote *remote, uint64_t account) {
    (void) remote;
    (void) account;
    return false;
}

bool sl_remote_receive(sl_remote *remote, const uint8_t *data, size_t size) {
    (void) remote;
    (void) data;
    (void) size;
    return false;
}

bool sl_remote_pair(sl_remote *remote) { (void) remote; return false; }
void sl_remote_pairing_finished(sl_remote *remote) { (void) remote; }
void sl_remote_cancel(sl_remote *remote) { (void) remote; }

bool sl_remote_stream(sl_remote *remote, uint64_t client_id,
                      const IHS_StreamingRequest *request) {
    (void) remote;
    (void) client_id;
    (void) request;
    return false;
}

bool sl_remote_stream_ex(sl_remote *remote, uint64_t client_id,
                         const IHS_StreamingRequest *request,
                         const sl_remote_stream_options *options) {
    (void) remote;
    (void) client_id;
    (void) request;
    (void) options;
    return false;
}

void sl_remote_update(sl_remote *remote, int64_t wall_seconds) {
    (void) remote;
    (void) wall_seconds;
}

bool sl_remote_packet(sl_remote *remote, uint64_t steam_id, const uint8_t *data, size_t size) {
    (void) remote;
    (void) steam_id;
    (void) data;
    (void) size;
    return false;
}

bool sl_remote_send_signal(sl_remote *remote, uint64_t steam_id, const uint8_t *data,
                           size_t size) {
    (void) remote;
    (void) steam_id;
    (void) data;
    (void) size;
    return false;
}

sl_updater *sl_updater_create(const char *current_version, const char *const *targets,
                              int target_count, sl_update_fetch_fn fetch,
                              sl_update_download_fn download, void *context) {
    (void) current_version;
    (void) targets;
    (void) target_count;
    (void) fetch;
    (void) download;
    (void) context;
    return NULL;
}

bool sl_updater_poll(sl_updater *updater, sl_update_status *out) {
    (void) updater;
    (void) out;
    return false;
}

bool sl_updater_install(sl_updater *updater) { (void) updater; return false; }
void sl_updater_request_stop(sl_updater *updater) { (void) updater; }
bool sl_updater_finished(sl_updater *updater) { (void) updater; return true; }
void sl_updater_destroy(sl_updater *updater) { (void) updater; }

void sl_shortcut_source(int argc, char **argv) { (void) argc; (void) argv; }

sl_text_id sl_shortcut_install(char *detail, size_t capacity) {
    if (capacity) detail[0] = '\0';
    return SL_T_SHORTCUT_FAILED;
}