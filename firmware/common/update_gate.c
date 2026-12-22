// Whether this image may take a firmware update. See update_gate.h.

#include "update_gate.h"

#include "drivers.h"
#include "stack/ble/ble.h"
#include "update_progress.h"
#include "watchdog_ctl.h"

#define SECTOR_SIZE     0x1000
#define UPDATE_ROOM     0x1C000  // an image's bank, up to the stock graphics at 0x3C000
#define VALID_FLAG      0x4B
#define FLAG_OFFSET     8
#define OTA_FIRST_COMMAND  0xFF00  // packet indices from here on are commands
#define OTA_PACKET_DATA    16

// The SDK's timer runs from the start packet to the end packet and defaults
// to 30 s, too short for a stock-sized image. The limit is 268 s, where the
// 16 MHz tick count wraps.
#define OTA_TIMEOUT_US  (200u * 1000 * 1000)

// An erase holds the flash, and with it interrupts, for tens of
// milliseconds. One every 150 ms leaves the Bluetooth link most connection
// events, so it never comes near its supervision timeout.
#define ERASE_SPACING_US  150000

static restore_report_t *restore_report;
static enum update_gate_state state;
static int bank_prepared;  // erased by update_gate_poll(), so it takes an image
static u32 target_bank;
static u32 next_erase;
static u32 last_erase_at;

static int stock_image_bootable(const restore_report_t *report)
{
	if (!report->banks_known) {
		return 0;
	}
	u8 flag;
	restore_read_flash(report->stock_bank + FLAG_OFFSET, 1, &flag);
	return flag == VALID_FLAG;
}

// Points the SDK's update code at a bank, with room only up to limit. At
// the end, the update marks the new image valid and the old one invalid:
// bank 0, unless the target is bank 0, then the "boot address", which must
// therefore be ours.
static void aim_updates_at(u32 target, u32 room, u32 own_bank)
{
	extern u32 ota_program_offset;
	bls_ota_setFirmwareSizeAndOffset(room / 1024, target == 0 ? own_bank : target);
	ota_program_offset = target;
	bls_ota_setTimeout(OTA_TIMEOUT_US);
}

static void on_ota_result(int result);

void update_gate_init(restore_report_t *report)
{
	restore_report = report;
	bls_ota_registerResultIndicateCb(on_ota_result);
	state = report->state == RESTORE_FAILED && !stock_image_bootable(report)
		? GATE_OPEN : GATE_CLOSED;
	if (state == GATE_OPEN && report->banks_known) {
		aim_updates_at(report->stock_bank, UPDATE_ROOM, report->own_bank);
	} else if (state == GATE_OPEN) {
		// Unknown banks: the SDK's own choice (the other bank) stands.
		bls_ota_setTimeout(OTA_TIMEOUT_US);
	}
}

int update_gate_allowed(void)
{
	return state == GATE_OPEN;
}

int update_gate_prepare(void)
{
	// The rescue opens the gate over a bank that may still hold an image, and
	// the SDK never erases before it writes: that takes preparing too.
	if (state == GATE_PREPARING || (state == GATE_OPEN && bank_prepared)) {
		return RESTORE_OK;
	}
	int error = restore_release_previous(restore_report);
	if (error != RESTORE_OK) {
		return error;
	}
	target_bank = restore_report->stock_bank;
	next_erase = target_bank;
	last_erase_at = clock_time();
	state = GATE_PREPARING;
	return RESTORE_OK;
}

enum update_gate_state update_gate_state(void)
{
	return state;
}

int update_gate_sectors_done(void)
{
	return state == GATE_PREPARING ? (next_erase - target_bank) / SECTOR_SIZE
		: state == GATE_OPEN ? UPDATE_ROOM / SECTOR_SIZE : 0;
}

int update_gate_sector_count(void)
{
	return UPDATE_ROOM / SECTOR_SIZE;
}

void update_gate_close(void)
{
	bank_prepared = 0;
	state = restore_report->state == RESTORE_KEPT ? GATE_CLOSED : GATE_OPEN;
}

void update_gate_poll(void)
{
	if (state != GATE_PREPARING || !clock_time_exceed(last_erase_at, ERASE_SPACING_US)) {
		return;
	}
	watchdog_feed();
	if (!restore_erase_released(next_erase)) {
		state = GATE_FAILED;
		return;
	}
	last_erase_at = clock_time();
	next_erase += SECTOR_SIZE;
	if (next_erase == target_bank + UPDATE_ROOM) {
		aim_updates_at(target_bank, UPDATE_ROOM, restore_report->own_bank);
		bank_prepared = 1;
		state = GATE_OPEN;
	}
}

// The SDK's update code writes to the bank it was told and then marks it
// valid. Only let it while the gate is open: otherwise an update would
// overwrite the previous firmware the restore just made bootable again.
// The SDK doesn't check where a packet lands, so one past the end of the bank
// (the faces, then the SDK's own sectors) is dropped here.
// Each write is then noted for the update screen, which only reads it.
int on_ota_write(void *p)
{
	const rf_packet_att_write_t *packet = p;
	const u8 *value = &packet->value;
	u32 index = value[0] | value[1] << 8;
	if (state != GATE_OPEN || packet->l2capLen < 5
	    || (index < OTA_FIRST_COMMAND && index >= UPDATE_ROOM / OTA_PACKET_DATA)) {
		return 0;
	}
	int handled = otaWrite(p);
	update_progress_packet(&packet->value, packet->l2capLen - 3, clock_time());
	return handled;
}

static void on_ota_result(int result)
{
	update_progress_result(result, clock_time());
}
