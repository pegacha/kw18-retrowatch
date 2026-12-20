// Host tests for records.c: a simulated flash that, like the real one, only
// clears bits when programmed, with the power cut at every flash operation.

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

#include "records.h"

#define FLASH_SIZE 0x80000

static u8 flash[FLASH_SIZE];
static int operations;
static int cut_at = -1;     // the operation that loses power, -1 for none
static jmp_buf power_cut;
static int failures;

static void check(int ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		++failures;
	}
}

// Each operation may be the one the power cut stops: an erase leaves half
// its sector erased, a program the first half of its bytes.
static void count_operation(void)
{
	if (operations++ == cut_at) {
		longjmp(power_cut, 1);
	}
}

void records_flash_read(u32 address, u32 length, u8 *out)
{
	memcpy(out, flash + address, length);
}

void records_flash_program(u32 address, u32 length, u8 *data)
{
	if (operations == cut_at) {
		for (u32 i = 0; i < length / 2; ++i) {
			flash[address + i] &= data[i];
		}
	} else {
		for (u32 i = 0; i < length; ++i) {
			flash[address + i] &= data[i];
		}
	}
	count_operation();
}

void records_flash_erase(u32 address)
{
	memset(flash + address, 0xFF, operations == cut_at ? RECORDS_SECTOR_SIZE / 2 : RECORDS_SECTOR_SIZE);
	count_operation();
}

static record_ring_t new_ring(void)
{
	record_ring_t ring = {0x54534554, RECORDS_AREA_START, 512, 2, 0, 0};
	return ring;
}

// A record's body: its number, repeated.
static int add_record(record_ring_t *ring, u32 number)
{
	u32 body[16];
	for (int i = 0; i < 16; ++i) {
		body[i] = number;
	}
	u32 record = records_begin(ring);
	return record && records_write(record, 0, body, sizeof body) && records_commit(ring, record);
}

static u32 record_number(u32 record)
{
	u32 body[16];
	records_read(record, 0, body, sizeof body);
	for (int i = 1; i < 16; ++i) {
		if (body[i] != body[0]) {
			return 0xFFFFFFFF;
		}
	}
	return body[0];
}

// The records from newest to oldest must count down from `newest` without a
// gap, and there must be at least `at_least` of them.
static void check_history(record_ring_t *ring, u32 newest, int at_least, const char *what)
{
	records_open(ring);
	u32 record = ring->newest;
	u32 expected = newest;
	int count = 0;
	while (record) {
		if (record_number(record) != expected) {
			check(0, what);
			return;
		}
		--expected;
		++count;
		record = records_older(ring, record);
	}
	check(count >= at_least, what);
}

static void test_empty_and_one(void)
{
	memset(flash, 0xFF, sizeof flash);
	record_ring_t ring = new_ring();
	records_open(&ring);
	check(ring.newest == 0, "an erased ring has no records");
	check(add_record(&ring, 1), "the first record is written");
	record_ring_t again = new_ring();
	records_open(&again);
	check(again.newest == RECORDS_AREA_START && record_number(again.newest) == 1, "the first record is found again");
	check(records_older(&again, again.newest) == 0, "nothing before the first record");
}

static void test_old_data_is_ignored(void)
{
	srand(7);
	for (u32 i = 0; i < sizeof flash; ++i) {
		flash[i] = rand();
	}
	u8 outside[0x1000];
	memcpy(outside, flash + RECORDS_AREA_START - sizeof outside, sizeof outside);
	record_ring_t ring = new_ring();
	records_open(&ring);
	check(ring.newest == 0, "the stock firmware's old data isn't taken for records");
	check(add_record(&ring, 1), "a record is written over old data");
	check_history(&ring, 1, 1, "the record over old data reads back");
	check(memcmp(outside, flash + RECORDS_AREA_START - sizeof outside, sizeof outside) == 0,
	      "nothing below the data area changes");
}

static void test_wrapping(void)
{
	memset(flash, 0xFF, sizeof flash);
	record_ring_t ring = new_ring();
	records_open(&ring);
	for (u32 n = 1; n <= 100; ++n) {
		check(add_record(&ring, n), "records keep being written around the ring");
		// 8 records a sector: at least the 8 newest are always there.
		check_history(&ring, n, n < 8 ? (int)n : 8, "the newest records survive the ring wrapping");
	}
}

static void test_power_cuts(void)
{
	// Cut the power at each operation of writing record 20, in a ring that has
	// wrapped twice; then the ring must hold 19 or 20, and go on working.
	for (volatile int cut = 0; ; ++cut) {
		memset(flash, 0xFF, sizeof flash);
		record_ring_t ring = new_ring();
		records_open(&ring);
		cut_at = -1;
		for (u32 n = 1; n <= 19; ++n) {
			add_record(&ring, n);
		}
		operations = 0;
		cut_at = cut;
		volatile int finished = 0;
		if (!setjmp(power_cut)) {
			add_record(&ring, 20);
			finished = 1;
		}
		cut_at = -1;
		record_ring_t after = new_ring();
		records_open(&after);
		u32 newest = record_number(after.newest);
		check(newest == 19 || newest == 20, "a power cut leaves the old or the new record newest");
		check_history(&after, newest, 4, "a power cut leaves the older records readable");
		check(add_record(&after, newest + 1), "writing goes on after a power cut");
		check_history(&after, newest + 1, 4, "the record after a power cut reads back");
		if (finished) {
			break;
		}
	}
}

static void test_bounds(void)
{
	memset(flash, 0xFF, sizeof flash);
	record_ring_t outside = {0x54534554, RECORDS_AREA_START - 0x2000, 512, 2, 0, 0};
	records_open(&outside);
	check(records_begin(&outside) == 0, "a ring outside the data area is refused");
	for (u32 i = 0; i < RECORDS_AREA_START; ++i) {
		if (flash[i] != 0xFF) {
			check(0, "nothing outside the data area is written");
			break;
		}
	}
}

static void test_clear(void)
{
	memset(flash, 0xFF, sizeof flash);
	record_ring_t ring = new_ring();
	records_open(&ring);
	for (u32 n = 1; n <= 5; ++n) {
		add_record(&ring, n);
	}
	check(records_clear(&ring), "the ring clears");
	records_open(&ring);
	check(ring.newest == 0, "a cleared ring has no records");
}

int main(void)
{
	test_empty_and_one();
	test_old_data_is_ignored();
	test_wrapping();
	test_power_cuts();
	test_bounds();
	test_clear();
	if (failures) {
		printf("test_records: %d failures\n", failures);
		return 1;
	}
	printf("test_records: all passed\n");
	return 0;
}
