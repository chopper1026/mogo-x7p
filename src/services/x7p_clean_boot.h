#ifndef X7P_CLEAN_BOOT_H
#define X7P_CLEAN_BOOT_H

#include "storage_file.h"
#include "network_reset.h"
#include <dfs_posix.h>

/* Only a newly provisioned volume carries this version-bound record.
 * Neither an empty nor an unmountable volume grants permission to reset.
 * Do not invoke factory reset: that flow can operate on a card. */
#define X7P_CLEAN_PATH STORAGE_FLASH_ROOT "/system/x7p-clean-v1.bin"

static bool x7p_clean_pending(void)
{
    uint32_t record[2];
    return storage_available(STORAGE_FLASH) &&
        storage_record_load(X7P_CLEAN_PATH, 0x49433758u, 1, record, sizeof(record)) &&
        record[0] == EPD_APP_FW_VERSION_CODE && record[1] == ~record[0];
}

static bool x7p_clean_finish(void)
{
    if (network_reset_start() != RT_EOK) return false;
    for (unsigned poll = 0; poll < 320; ++poll)
    {
        network_reset_status_t status;
        network_reset_get_status(&status);
        if (status.state == NETWORK_RESET_FAILED) return false;
        if (status.state == NETWORK_RESET_SUCCEEDED)
        {
            storage_lock();
            int removed = unlink(X7P_CLEAN_PATH);
            storage_unlock();
            return removed == 0 && network_reset_resume() == RT_EOK;
        }
        rt_thread_mdelay(100);
    }
    return false;
}
#endif
