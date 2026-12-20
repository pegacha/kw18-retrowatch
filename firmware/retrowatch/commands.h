// The commands the phone sends, answered the way the stock firmware answers
// them where this firmware can (the BLE Protocol note has the full list),
// plus the maintenance commands every image of ours has
// (common/maintenance.h).
#pragma once

#include "factory_data.h"
#include "restore.h"

void commands_init(restore_report_t *report, const u8 device_info[DEVICE_INFO_SIZE]);

// Handles one command packet from the phone.
void commands_handle(const u8 *data, int length);

// Called when the phone connects or goes.
void commands_link_changed(int connected);

// Call on every main-loop pass.
void commands_poll(void);

// To the phone, as the stock firmware sends them; 0 if not connected.
// Find the phone: it rings until told to stop.
int commands_find_phone(int on);

// The stock music screen's keys, as the app reads them (MusicKey).
enum music_key {
	MUSIC_PLAY = 0,
	MUSIC_PAUSE = 1,
	MUSIC_PREVIOUS = 2,
	MUSIC_NEXT = 3,
};
int commands_music_key(enum music_key key);

// Hangs up the ringing call.
int commands_reject_call(void);

// Takes a photo, on the camera screen the app opened; or closes it.
int commands_camera_shutter(void);
int commands_camera_closed(void);
