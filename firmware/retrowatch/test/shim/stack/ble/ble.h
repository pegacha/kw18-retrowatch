// Host stand-in for the SDK's Bluetooth calls RetroWatch uses.
#pragma once

#include "tl_common.h"

#define SUSPEND_DISABLE 0
#define SUSPEND_ADV     0x01
#define SUSPEND_CONN    0x02
#define PM_WAKEUP_CORE  0x20
#define PM_WAKEUP_TIMER 0x40
#define SUSPEND_MODE    0

void bls_pm_setSuspendMask(u8 mask);
void bls_pm_setWakeupSource(u16 source);
void bls_pm_setAppWakeupLowPower(u32 wakeup_tick, u8 enable);

// For test_watch.c, which runs the whole firmware.
#define _attribute_ram_code_
#define MYFIFO_INIT(name, size, count)

typedef struct {
	u32 dma_len;
	u8 type;
	u8 rf_len;
	u16 l2capLen;
	u16 chanId;
	u8 opcode;
	u8 handle;
	u8 handle1;
	u8 value;
} rf_packet_att_write_t;

void irq_blt_sdk_handler(void);
void blt_sdk_main_loop(void);
void blc_pm_select_internal_32k_crystal(void);
u8 blc_ll_getTxFifoNumber(void);
int otaWrite(void *packet);
void bls_ota_setTimeout(u32 us);
void bls_ota_setFirmwareSizeAndOffset(int size_k, u32 offset);
void bls_ota_registerResultIndicateCb(void (*callback)(int result));
