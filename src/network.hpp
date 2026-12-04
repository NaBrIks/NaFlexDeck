// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include "esp_err.h"

#include <cstdint>
#include <string>

struct StationCredentials
{
	const char *ssid;
	const char *password;
	const char *token;
};

struct StationStatus
{
	bool online{};
	std::string ip;
	int rssi{};
};

struct StationRssiStats
{
	uint32_t samples{};
	uint32_t max_gap_us{};
	uint32_t worker_stack_min{};
	uint32_t interval_ms{5};
};

StationCredentials station_credentials();
esp_err_t start_station(const char *ssid, const char *password);
// The serialized application loop consumes only a newly acquired-IP edge.
// Manager polling and driver reads belong to the application network worker.
std::string poll_station();
// Reads only atomic cached status; zero RSSI means unavailable.
StationStatus station_status();
// Worker RSSI publications and their largest consecutive associated gap.
StationRssiStats station_rssi_stats();
// Diagnostic sampling cadence, without changing Wi-Fi profile/retry policy.
bool station_rssi_interval_ms(unsigned interval_ms);
