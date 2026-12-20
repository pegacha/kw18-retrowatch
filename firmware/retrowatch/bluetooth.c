// The Bluetooth side. See bluetooth.h.

#include "bluetooth.h"

#include "drivers.h"
#include "factory_data.h"
#include "stack/ble/ble.h"
#include "update_gate.h"

// Links settle on 50-62.5 ms, around where the stock firmware ends up
// (62.5 ms), which phones keep up reliably. No latency, so commands are
// answered at the next interval. Timeout 6 s, as the stock firmware asks.
#define CONN_INTERVAL_MIN  40   // 1.25 ms units
#define CONN_INTERVAL_MAX  50
#define CONN_LATENCY       0
#define CONN_TIMEOUT       600  // 10 ms units

enum attribute_handle {
	H_START = 0,
	H_GAP_SERVICE, H_DEVICE_NAME_DECL, H_DEVICE_NAME,
	H_GATT_SERVICE, H_SERVICE_CHANGED_DECL, H_SERVICE_CHANGED, H_SERVICE_CHANGED_CCC,
	H_VENDOR_SERVICE, H_COMMAND_DECL, H_COMMAND, H_REPLY_DECL, H_REPLY, H_REPLY_CCC,
	H_BATTERY_SERVICE, H_BATTERY_LEVEL_DECL, H_BATTERY_LEVEL,
	H_OTA_SERVICE, H_OTA_DECL, H_OTA_DATA,
	H_END,
};

// ---------------------------------------------------------------------------
// Attribute table.

static const u16 kPrimaryServiceUuid = GATT_UUID_PRIMARY_SERVICE;
static const u16 kCharacteristicUuid = GATT_UUID_CHARACTER;
static const u16 kClientConfigUuid = GATT_UUID_CLIENT_CHAR_CFG;
static const u16 kGapServiceUuid = SERVICE_UUID_GENERIC_ACCESS;
static const u16 kDeviceNameUuid = GATT_UUID_DEVICE_NAME;
static const u16 kGattServiceUuid = SERVICE_UUID_GENERIC_ATTRIBUTE;
static const u16 kServiceChangedUuid = GATT_UUID_SERVICE_CHANGE;
static const u16 kVendorServiceUuid = 0x56FF;
static const u16 kCommandUuid = 0x33F3;
static const u16 kReplyUuid = 0x33F4;
static const u16 kBatteryServiceUuid = SERVICE_UUID_BATTERY;
static const u16 kBatteryLevelUuid = CHARACTERISTIC_UUID_BATTERY_LEVEL;
static const u8 kOtaServiceUuid[16] = TELINK_OTA_UUID_SERVICE;
static const u8 kOtaDataUuid[16] = TELINK_SPP_DATA_OTA;

static const u8 kDeviceName[] = {'K', 'W', '1', '8'};

static const u8 kDeviceNameDecl[5] = {
	CHAR_PROP_READ,
	U16_LO(H_DEVICE_NAME), U16_HI(H_DEVICE_NAME),
	U16_LO(GATT_UUID_DEVICE_NAME), U16_HI(GATT_UUID_DEVICE_NAME),
};
static const u8 kServiceChangedDecl[5] = {
	CHAR_PROP_INDICATE,
	U16_LO(H_SERVICE_CHANGED), U16_HI(H_SERVICE_CHANGED),
	U16_LO(GATT_UUID_SERVICE_CHANGE), U16_HI(GATT_UUID_SERVICE_CHANGE),
};
static const u8 kCommandDecl[5] = {
	CHAR_PROP_WRITE_WITHOUT_RSP | CHAR_PROP_WRITE,
	U16_LO(H_COMMAND), U16_HI(H_COMMAND),
	U16_LO(0x33F3), U16_HI(0x33F3),
};
static const u8 kReplyDecl[5] = {
	CHAR_PROP_READ | CHAR_PROP_NOTIFY,
	U16_LO(H_REPLY), U16_HI(H_REPLY),
	U16_LO(0x33F4), U16_HI(0x33F4),
};
static const u8 kBatteryLevelDecl[5] = {
	CHAR_PROP_READ,
	U16_LO(H_BATTERY_LEVEL), U16_HI(H_BATTERY_LEVEL),
	U16_LO(CHARACTERISTIC_UUID_BATTERY_LEVEL), U16_HI(CHARACTERISTIC_UUID_BATTERY_LEVEL),
};
static const u8 kOtaDecl[19] = {
	CHAR_PROP_READ | CHAR_PROP_WRITE_WITHOUT_RSP,
	U16_LO(H_OTA_DATA), U16_HI(H_OTA_DATA),
	0x12, 0x2B, 0x0d, 0x0c, 0x0b, 0x0a, 0x09, 0x08,
	0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, 0x00,
};

static u16 service_changed[2];
static u8 service_changed_ccc[2];
static u8 command_value[BLUETOOTH_PACKET_SIZE];
static u8 reply_value[BLUETOOTH_PACKET_SIZE];
static u8 reply_ccc[2];
static u8 battery_level;
static u8 ota_value;

static int on_command_write(void *p);

static const attribute_t kAttributes[] = {
	{H_END - 1, 0, 0, 0, 0, 0, 0, 0},
	// Generic access
	{3, ATT_PERMISSIONS_READ, 2, 2, (u8 *)&kPrimaryServiceUuid, (u8 *)&kGapServiceUuid, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof kDeviceNameDecl, (u8 *)&kCharacteristicUuid, (u8 *)kDeviceNameDecl, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof kDeviceName, (u8 *)&kDeviceNameUuid, (u8 *)kDeviceName, 0, 0},
	// Generic attribute: tells phones the table differs from the stock one
	{4, ATT_PERMISSIONS_READ, 2, 2, (u8 *)&kPrimaryServiceUuid, (u8 *)&kGattServiceUuid, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof kServiceChangedDecl, (u8 *)&kCharacteristicUuid, (u8 *)kServiceChangedDecl, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof service_changed, (u8 *)&kServiceChangedUuid, (u8 *)service_changed, 0, 0},
	{0, ATT_PERMISSIONS_RDWR, 2, sizeof service_changed_ccc, (u8 *)&kClientConfigUuid, service_changed_ccc, 0, 0},
	// The watch's command channel
	{6, ATT_PERMISSIONS_READ, 2, 2, (u8 *)&kPrimaryServiceUuid, (u8 *)&kVendorServiceUuid, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof kCommandDecl, (u8 *)&kCharacteristicUuid, (u8 *)kCommandDecl, 0, 0},
	{0, ATT_PERMISSIONS_RDWR, 2, sizeof command_value, (u8 *)&kCommandUuid, command_value, on_command_write, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof kReplyDecl, (u8 *)&kCharacteristicUuid, (u8 *)kReplyDecl, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof reply_value, (u8 *)&kReplyUuid, reply_value, 0, 0},
	{0, ATT_PERMISSIONS_RDWR, 2, sizeof reply_ccc, (u8 *)&kClientConfigUuid, reply_ccc, 0, 0},
	// The standard battery level, which the app reads on connecting, as on
	// the stock firmware
	{3, ATT_PERMISSIONS_READ, 2, 2, (u8 *)&kPrimaryServiceUuid, (u8 *)&kBatteryServiceUuid, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof kBatteryLevelDecl, (u8 *)&kCharacteristicUuid, (u8 *)kBatteryLevelDecl, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof battery_level, (u8 *)&kBatteryLevelUuid, &battery_level, 0, 0},
	// Telink update, only live when the restore failed (common/update_gate.h)
	{3, ATT_PERMISSIONS_READ, 2, 16, (u8 *)&kPrimaryServiceUuid, (u8 *)kOtaServiceUuid, 0, 0},
	{0, ATT_PERMISSIONS_READ, 2, sizeof kOtaDecl, (u8 *)&kCharacteristicUuid, (u8 *)kOtaDecl, 0, 0},
	{0, ATT_PERMISSIONS_RDWR, 16, sizeof ota_value, (u8 *)kOtaDataUuid, &ota_value, on_ota_write, otaRead},
};

// ---------------------------------------------------------------------------

static bluetooth_command_fn command_handler;
static bluetooth_link_fn link_handler;
static int connected;
static int radio_off;

// The name it advertises; the GATT device name stays KW18 (kDeviceName):
// the attribute table is in flash.
static u8 name[BLUETOOTH_NAME_MAX];
static u8 name_length;

static int on_command_write(void *p)
{
	rf_packet_att_write_t *packet = (rf_packet_att_write_t *)p;
	int length = packet->l2capLen - 3;
	if (length > 0) {
		command_handler(&packet->value, length);
	}
	return 0;
}

static void on_connect(u8 event, u8 *data, int length)
{
	connected = 1;
	bls_l2cap_requestConnParamUpdate(CONN_INTERVAL_MIN, CONN_INTERVAL_MAX, CONN_LATENCY, CONN_TIMEOUT);
	link_handler(1);
}

static void on_disconnect(u8 event, u8 *data, int length)
{
	connected = 0;
	reply_ccc[0] = 0;  // the next phone subscribes afresh
	reply_ccc[1] = 0;
	if (radio_off) {
		bls_ll_setAdvEnable(0);
	}
	link_handler(0);
}

// Flags, the name, and service 0x56FF; the scan response has the name again.
static void advertise_name(void)
{
	u8 data[3 + 2 + BLUETOOTH_NAME_MAX + 4];
	int length = 0;
	data[length++] = 0x02;
	data[length++] = 0x01;
	data[length++] = 0x05;  // LE only, limited discoverable
	data[length++] = 1 + name_length;
	data[length++] = 0x09;  // complete name
	memcpy(data + length, name, name_length);
	length += name_length;
	data[length++] = 0x03;
	data[length++] = 0x03;
	data[length++] = 0xFF;  // service 0x56FF
	data[length++] = 0x56;
	bls_ll_setAdvData(data, length);
	bls_ll_setScanRspData(data + 3, 2 + name_length);
}

void bluetooth_init(const u8 mac[6], bluetooth_command_fn on_command, bluetooth_link_fn on_link)
{
	command_handler = on_command;
	link_handler = on_link;

	factory_load_radio_calibration();
	rf_drv_init(RF_MODE_BLE_1M);

	blc_ll_initBasicMCU((u8 *)mac);
	blc_ll_initAdvertising_module((u8 *)mac);
	blc_ll_initSlaveRole_module();
	blc_ll_initPowerManagement_module();
	bls_att_setAttributeTable((u8 *)kAttributes);
	blc_l2cap_register_handler(blc_l2cap_packet_receive);
	bls_smp_enableParing(SMP_PARING_DISABLE_TRRIGER);

	memcpy(name, kDeviceName, sizeof kDeviceName);
	name_length = sizeof kDeviceName;
	advertise_name();
	bls_ll_setAdvParam(ADV_INTERVAL_30MS, ADV_INTERVAL_35MS, ADV_TYPE_CONNECTABLE_UNDIRECTED,
	                   OWN_ADDRESS_PUBLIC, 0, NULL, BLT_ENABLE_ADV_ALL, ADV_FP_NONE);
	bls_ll_setAdvEnable(1);
	rf_set_power_level_index(RF_POWER_7P9dBm);

	bls_app_registerEventCallback(BLT_EV_FLAG_CONNECT, &on_connect);
	bls_app_registerEventCallback(BLT_EV_FLAG_TERMINATE, &on_disconnect);
}

int bluetooth_send(const u8 *packet)
{
	return bls_att_pushNotifyData(H_REPLY, (u8 *)packet, BLUETOOTH_PACKET_SIZE) == BLE_SUCCESS;
}

int bluetooth_connected(void)
{
	return connected;
}

int bluetooth_replies_on(void)
{
	return connected && (reply_ccc[0] & 1);
}

void bluetooth_set_battery_level(int percent)
{
	battery_level = (u8)percent;
}

int bluetooth_set_name(const u8 *new_name, int length)
{
	if (length < 1 || length > BLUETOOTH_NAME_MAX) {
		return 0;
	}
	for (int i = 0; i < length; ++i) {
		if (new_name[i] < 0x20 || new_name[i] > 0x7E) {
			return 0;
		}
	}
	memcpy(name, new_name, length);
	name_length = length;
	advertise_name();
	return 1;
}

int bluetooth_name(u8 *out)
{
	memcpy(out, name, name_length);
	return name_length;
}

void bluetooth_set_radio(int on)
{
	radio_off = !on;
	bls_ll_setAdvEnable(on ? 1 : 0);
	if (!on && connected) {
		bls_ll_terminateConnection(HCI_ERR_REMOTE_USER_TERM_CONN);
	}
}
