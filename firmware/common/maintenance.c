// The maintenance commands. See maintenance.h.

#include "maintenance.h"

#include "drivers.h"
#include "stack/ble/ble.h"
#include "update_gate.h"

#define PACKET_SIZE      20
#define FLASH_SIZE       0x80000
#define READ_BLOCK       16      // flash bytes per read packet
#define MAX_READ_BLOCKS  0x100   // 4 KB per read command
#define MAX_CRC_LENGTH   0x1000
#define TX_FIFO_LIMIT    10      // leave room in the SDK's 16-entry queue
#define REBOOT_DELAY_US  300000  // lets the reply go out first

static restore_report_t *restore_report;
static maintenance_send_fn send_packet;
static int keep_supported;

static u32 stream_next;
static u32 stream_end;

static int reboot_pending;
static u32 reboot_requested_at;

// ---------------------------------------------------------------------------
// Packing.

static void put24(u8 *out, u32 value)
{
	out[0] = value;
	out[1] = value >> 8;
	out[2] = value >> 16;
}

static void put32(u8 *out, u32 value)
{
	put24(out, value);
	out[3] = value >> 24;
}

static u32 get24(const u8 *in)
{
	return in[0] | (in[1] << 8) | ((u32)in[2] << 16);
}

void maintenance_send_failure(u8 opcode, u8 code)
{
	u8 packet[PACKET_SIZE] = {opcode | OP_FAILED_BIT, code};
	send_packet(packet);
}

// ---------------------------------------------------------------------------
// Commands.

static void reply_status(void)
{
	u8 packet[PACKET_SIZE] = {OP_STATUS};
	packet[1] = restore_report->state;
	packet[2] = restore_report->error;
	packet[3] = restore_report->resumed;
	packet[4] = restore_report->banks_known;
	put24(packet + 5, restore_report->own_bank);
	put24(packet + 8, restore_report->stock_bank);
	put24(packet + 11, restore_report->stock_size);
	put32(packet + 14, restore_report->backup_crc);
	packet[18] = (update_gate_allowed() ? STATUS_UPDATES_OPEN : 0)
		| (restore_can_go_back(restore_report) ? STATUS_CAN_GO_BACK : 0)
		| (keep_supported ? STATUS_CAN_KEEP : 0);
	packet[19] = MAINTENANCE_PROTOCOL_VERSION;
	send_packet(packet);
}

static void start_read(const u8 *args)
{
	u32 address = get24(args);
	u32 blocks = args[3] | (args[4] << 8);
	if (blocks == 0 || blocks > MAX_READ_BLOCKS || address + blocks * READ_BLOCK > FLASH_SIZE) {
		maintenance_send_failure(OP_READ, 1);
		return;
	}
	stream_next = address;
	stream_end = address + blocks * READ_BLOCK;
}

static void reply_crc(const u8 *args)
{
	u32 address = get24(args);
	u32 length = get24(args + 3);
	if (length == 0 || length > MAX_CRC_LENGTH || address + length > FLASH_SIZE) {
		maintenance_send_failure(OP_CRC, 1);
		return;
	}
	u8 packet[PACKET_SIZE] = {OP_CRC};
	put24(packet + 1, address);
	put24(packet + 4, length);
	put32(packet + 7, restore_flash_crc(address, length));
	send_packet(packet);
}

static void reply_chip_ids(void)
{
	u8 packet[PACKET_SIZE] = {OP_CHIP_IDS};
	u8 uid[16];
	put24(packet + 1, flash_read_mid());
	packet[4] = REG_ADDR8(0x7e);
	packet[5] = REG_ADDR8(0x7f);
	flash_read_uid(FLASH_READ_UID_CMD_GD_PUYA_ZB_TH, uid);
	memcpy(packet + 6, uid, PACKET_SIZE - 6);
	send_packet(packet);
}

void maintenance_request_reboot(void)
{
	reboot_pending = 1;
	reboot_requested_at = clock_time();
}

static int (*writes_allowed)(void);  // see maintenance_set_write_check()

static void request_reboot(void)
{
	u8 packet[PACKET_SIZE] = {OP_REBOOT};
	send_packet(packet);
	maintenance_request_reboot();
}

// Replies [opcode, result]: 0, or an enum restore_error.
static void reply_result(u8 opcode, int error)
{
	u8 packet[PACKET_SIZE] = {opcode, error};
	send_packet(packet);
}

static int writes_refused(void)
{
	return writes_allowed != NULL && !writes_allowed();
}

static __attribute__((noinline)) void keep_image(void)
{
	int error = restore_report->state == RESTORE_KEPT ? RESTORE_OK
		: writes_refused() ? RESTORE_ERR_BATTERY_LOW
		: restore_keep(restore_report);
	reply_result(OP_KEEP, error);
}

static __attribute__((noinline)) void go_back(void)
{
	int error = writes_refused() ? RESTORE_ERR_BATTERY_LOW : restore_go_back(restore_report);
	reply_result(OP_GO_BACK, error);
	if (error == RESTORE_OK) {
		maintenance_request_reboot();
	}
}

// Replies [OP_UPDATE, result, gate state, sectors erased, sectors in all].
// The app repeats the command until the gate state is GATE_OPEN.
static void prepare_update(void)
{
	u8 packet[PACKET_SIZE] = {OP_UPDATE};
	enum update_gate_state gate = update_gate_state();
	int started = gate == GATE_PREPARING || (gate == GATE_OPEN && restore_report->state == RESTORE_KEPT);
	packet[1] = !started && writes_refused() ? RESTORE_ERR_BATTERY_LOW : update_gate_prepare();
	packet[2] = update_gate_state();
	packet[3] = update_gate_sectors_done();
	packet[4] = update_gate_sector_count();
	send_packet(packet);
}

// Replies [OP_PIN_REPORT, then per port A, B, C: input level, input enable,
// output enable (1 = off), output latch, plain-GPIO bits]: registers only.
static void reply_pin_report(void)
{
	u8 packet[PACKET_SIZE] = {OP_PIN_REPORT};
	for (int port = 0; port < 3; ++port) {
		u32 base = 0x580 + port * 8;
		packet[1 + port * 5 + 0] = REG_ADDR8(base + 0);
		packet[1 + port * 5 + 1] = REG_ADDR8(base + 1);
		packet[1 + port * 5 + 2] = REG_ADDR8(base + 2);
		packet[1 + port * 5 + 3] = REG_ADDR8(base + 3);
		packet[1 + port * 5 + 4] = REG_ADDR8(base + 6);
	}
	send_packet(packet);
}

// ---------------------------------------------------------------------------

void maintenance_set_write_check(int (*check)(void))
{
	writes_allowed = check;
}

void maintenance_init(restore_report_t *report, maintenance_send_fn send, int can_keep)
{
	restore_report = report;
	send_packet = send;
	keep_supported = can_keep;
}

int maintenance_handle(const u8 *data, int length)
{
	u8 args[PACKET_SIZE] = {0};
	memcpy(args, data + 1, length - 1 < PACKET_SIZE ? length - 1 : PACKET_SIZE - 1);

	switch (data[0]) {
	case OP_STATUS:   reply_status(); return 1;
	case OP_READ:     start_read(args); return 1;
	case OP_CRC:      reply_crc(args); return 1;
	case OP_REBOOT:   request_reboot(); return 1;
	case OP_CHIP_IDS: reply_chip_ids(); return 1;
	case OP_PIN_REPORT: reply_pin_report(); return 1;
	default:          break;
	}
	if (!keep_supported) {
		return 0;
	}
	switch (data[0]) {
	case OP_KEEP:     keep_image(); return 1;
	case OP_GO_BACK:  go_back(); return 1;
	case OP_UPDATE:   prepare_update(); return 1;
	default:          return 0;
	}
}

void maintenance_poll(void)
{
	while (stream_next < stream_end && blc_ll_getTxFifoNumber() < TX_FIFO_LIMIT) {
		u8 packet[PACKET_SIZE] = {OP_READ};
		put24(packet + 1, stream_next);
		restore_read_flash(stream_next, READ_BLOCK, packet + 4);
		if (!send_packet(packet)) {
			break;
		}
		stream_next += READ_BLOCK;
	}
}

void maintenance_poll_reboot(void)
{
	if (reboot_pending && clock_time_exceed(reboot_requested_at, REBOOT_DELAY_US)) {
		start_reboot();
	}
}

void maintenance_stop(void)
{
	stream_next = stream_end = 0;
}

int maintenance_busy(void)
{
	return stream_next < stream_end || reboot_pending;
}
