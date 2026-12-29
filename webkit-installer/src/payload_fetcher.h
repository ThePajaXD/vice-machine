#pragma once

typedef struct {
    int present;
    int downloaded;
    int failed;
    int offline;
} PayloadSyncStats;

/* Check all core payloads in /data/vice_machine/payloads/ (and /data/pldmgr/payloads/).
 * For any missing ELF, stream it via native PS5 HTTPS (libSceHttp2 + libSceSsl)
 * into /data/vice_machine/payloads/<name> after verifying ELF64 header.
 * Never overwrites existing payloads and fails gracefully when offline. */
void payload_fetcher_sync_missing(PayloadSyncStats *out_stats);
