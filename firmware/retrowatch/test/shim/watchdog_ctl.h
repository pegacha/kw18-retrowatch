// Host stand-in for common/watchdog_ctl.h: counts the feeds.
#pragma once

extern int test_watchdog_feeds;
__attribute__((weak)) int test_watchdog_feeds;

#define watchdog_start(timeout_ms)

static inline void watchdog_feed(void)
{
	++test_watchdog_feeds;
}
