#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Call once after core hardware/network init to confirm a newly OTA-flashed slot
 * and cancel automatic bootloader rollback. Safe to call on normal boots too. */
void ota_updater_confirm_boot(void);

/* Start Wi-Fi HTTP OTA update in a dedicated background task.
 * If optional_url is NULL or empty, downloads from http://<hub_host>:<hub_port>/api/ota/firmware.bin. */
bool ota_updater_start(const char *optional_url);

/* UI telemetry helpers */
bool ota_updater_is_active(void);
int  ota_updater_get_progress(void);     /* 0..100, or -1 on error */
const char *ota_updater_get_status(void);

#ifdef __cplusplus
}
#endif
