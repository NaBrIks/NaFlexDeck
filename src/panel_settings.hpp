// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#pragma once

#include "dock.hpp"

namespace naflexdeck
{
	class PanelSettings final : public NaWServer::HandlerBase
	{
	public:
		explicit PanelSettings(Dock &dock)
		  : dock_(dock)
		{
		}

		NaWServer::RouteDescriptors routes() const override;
		void handleRequest(NaWServer::Request *, NaWServer::Response &) override;
		void poll();

	private:
		struct Change
		{
			std::shared_ptr<const std::vector<uint8_t> > project;
			std::string audio_key;
			lvgl_cbor::DataValue audio_value;
		};

		Dock &dock_;
		std::mutex mutex_;
		std::optional<Change> pending_;
		uint32_t ticket_{};
		bool busy_{};
		std::string error_, audio_json_{"{}"};
		lvgl_cbor::DataValue audio_;
		uint32_t last_audio_{};
	};

	NaWServer::HttpLimits panel_http_limits();
}
