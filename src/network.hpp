// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include "esp_err.h"

struct StationCredentials
{
	const char *ssid;
	const char *password;
	const char *token;
};

StationCredentials station_credentials();
esp_err_t start_station(const char *ssid, const char *password);
