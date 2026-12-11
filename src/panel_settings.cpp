// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "panel_settings.hpp"
#include "ui/management_page.hpp"
#include <NaWServer/request.h>
#include <NaWServer/response.h>
#include <charconv>

namespace naflexdeck
{
	using namespace NaWServer;
	using namespace lvgl_cbor;

	namespace
	{
		constexpr RouteDescriptor routes_list[] = {{"/manage", HttpMethod::Get},
			{"/api/panel/project", HttpMethod::Post}, {"/api/panel/status", HttpMethod::Get},
			{"/api/panel/audio", HttpMethod::Get}, {"/api/panel/audio", HttpMethod::Post}};

		template<class T> bool number(std::string_view text, T &result)
		{
			if(text.empty()) return false;

			const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
			return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
		}

		bool audio_value(std::string_view key, int value, DataValue &result)
		{
			if(key == "faders" || key == "meters" || key == "mute" || key == "gain" || key == "numbers")
			{
				if(value != 0 && value != 1) return false;

				result = value != 0;
				return true;
			}

			if(key != "bitmap_scale" && key != "minimum_db" && key != "maximum_db") return false;

			result = value; // The registered schema checks the range before any write.
			return true;
		}

	}

	HttpLimits panel_http_limits()
	{
		HttpLimits limits;
		limits.max_body_size = max_project_package;
		return limits;
	}

	RouteDescriptors PanelSettings::routes() const
	{
		return {routes_list, sizeof(routes_list) / sizeof(*routes_list)};
	}

	void PanelSettings::handleRequest(Request *request, Response &response)
	{
		const auto path = request->path();
		if(path == "/manage")
		{
			(void)response.sendImmutable(200, "text/html; charset=utf-8",
			    {reinterpret_cast<const uint8_t *>(management_page), sizeof(management_page) - 1});
			return;
		}

		if(dock_.authorization_.empty() || request->header("Authorization") != dock_.authorization_)
		{
			(void)response.text(401, "Требуется токен пульта");
			return;
		}

		if(path == "/api/panel/status")
		{
			uint32_t requested{};
			int status = 404;
			std::string message = "Операция не найдена";
			{
				std::lock_guard<std::mutex> lock(mutex_);
				if(number(request->query("ticket").value_or(""), requested) && requested && requested == ticket_)
				{
					status = busy_ ? 202 : error_.empty() ? 200 : 422;
					message = busy_ ? "Применяется" : error_.empty() ? "Применено" : error_;
				}
			}
			(void)response.text(status, message);
			return;
		}

		if(path == "/api/panel/audio" && request->method() == HttpMethod::Get)
		{
			std::string audio;
			{ std::lock_guard<std::mutex> lock(mutex_); audio = audio_json_; }
			(void)response.send(200, "application/json",
			    {reinterpret_cast<const uint8_t *>(audio.data()), audio.size()});
			return;
		}

		Change job;
		if(path == "/api/panel/project")
		{
			const auto bytes = request->body();
			if(!bytes.size() || bytes.size() > max_project_package)
			{
				(void)response.text(400, "Неверный размер пакета проекта");
				return;
			}

			job.project = std::make_shared<const std::vector<uint8_t> >(bytes.data(), bytes.data() + bytes.size());
		}
		else
		{
			const auto key = request->query("key").value_or("");
			int value{};
			if(!number(request->query("value").value_or(""), value) || !audio_value(key, value, job.audio_value))
			{
				(void)response.text(400, "Неизвестная настройка или неверное значение");
				return;
			}

			job.audio_key = key;
		}

		uint32_t ticket{};
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(!busy_)
			{
				if(++ticket_ == 0) ++ticket_;

				ticket = ticket_;
				pending_ = std::move(job);
				busy_ = true;
				error_.clear();
			}
		}
		if(ticket) (void)response.text(202, std::to_string(ticket));
		else (void)response.text(409, "Пульт уже применяет другое изменение");
	}

	void PanelSettings::poll()
	{
		std::optional<Change> job;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(pending_ && pending_->project)
				for(auto *input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input))
					if(lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER &&
					    lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED) return;

			job.swap(pending_);
		}

		std::string error;
		if(job)
		{
			const bool ok = job->project ? dock_.apply_project(job->project, error) :
			    dock_.data_.write("ui.audio", {job->audio_key}, job->audio_value, error);
			if(ok) dock_.data_.flush();
			else if(error.empty()) error = "Изменение отклонено";
		}

		const auto tick = lv_tick_get();
		if(job || tick - last_audio_ >= 100)
		{
			last_audio_ = tick;
			const auto *current = dock_.data_.read("ui.audio");
			if(current && audio_ != *current)
			{
				audio_ = *current;
				std::string json = "{";
				for(const auto &[key, value] : std::get<DataValue::Object>(audio_.value))
				{
					if(json.size() > 1) json += ',';

					json += '"' + key + "\":";
					if(const auto *boolean = std::get_if<bool>(&value.value)) json += *boolean ? "true" : "false";
					else json += std::to_string(std::get<int64_t>(value.value));
				}
				json += '}';
				std::lock_guard<std::mutex> lock(mutex_);
				audio_json_ = std::move(json);
			}
		}

		if(job)
		{
			std::lock_guard<std::mutex> lock(mutex_);
			error_ = std::move(error);
			busy_ = false;
		}
	}

}
