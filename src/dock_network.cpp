// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"
#include <cstdio>

namespace naflexdeck
{
	void Dock::network_status(bool online, const std::string &ip, int rssi)
	{
		const bool connected = online && !ip.empty();
		const std::string text = connected ? "Wi-Fi: подключено | IP: " + ip :
		    "Wi-Fi: нет связи | IP: --";
		std::string error;
		bool changed{};
		if(text != network_text_)
		{
			if(data_.publish("dock.network", text, error) &&
			    data_.publish("dock.ip", connected ? ip : "...", error) &&
			    data_.publish("panel.manage_url",
			    connected ? "http://" + ip + ":" + std::to_string(port) + "/manage" : "—", error) &&
			    data_.publish("dock.network_online", connected, error))
			{
				network_text_ = text;
				changed = true;
				std::printf("NaFlexDeck network: %s IP=%s\n", connected ? "online" : "offline",
				    connected ? ip.c_str() : "--");
			}
		}

		const int current_rssi = connected ? rssi : 0;
		if((current_rssi != network_rssi_ || !data_.read("dock.rssi")) &&
		    data_.publish("dock.rssi", current_rssi ? std::to_string(current_rssi) + " dBm" : "...", error))
		{
			network_rssi_ = current_rssi;
			changed = true;
		}

		if(changed) data_.flush();
	}

} // namespace naflexdeck
