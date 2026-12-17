// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"
#include "audio_meter_widget.hpp"
#include "audio_fader_widget.hpp"
#include "gain_scale.hpp"
#include "font_sample_widget.hpp"
#include "lvgl_cbor/contract.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <thread>
#include <cstdio>
#include <cstring>
#include <cstdlib>

extern "C"
{
LV_FONT_DECLARE(obs_font_14);
LV_FONT_DECLARE(obs_digits_32);
}

namespace naflexdeck
{
	// Exercise the normal binary endpoint and LVGL event path without opening a port.
	class PanelSession final : public NaWServer::WebSocketSession
	{
	public:
		std::vector<lvgl_cbor::DataValue> frames;
		NaWServer::WebSocketSendResult sendCopy(const uint8_t *data, size_t size, bool binary) override
		{
			lvgl_cbor::DataValue value;
			std::string error;
			if(!binary || !lvgl_cbor::decode_data_value(data, size, value, error))
				return NaWServer::WebSocketSendResult::InvalidArgument;

			frames.push_back(std::move(value));
			return NaWServer::WebSocketSendResult::Queued;
		}

		void invalidate() override
		{
		}

	};

	class PanelExchange final : public NaWServer::WebSocketExchange
	{
	public:
		std::shared_ptr<PanelSession> session = std::make_shared<PanelSession>();
		~PanelExchange() override
		{
			close();
		}

		bool opening() const override
		{
			return client_ == nullptr;
		}

		std::shared_ptr<NaWServer::WebSocketSession> createSession(const NaWServer::WebSocketLimits &) override
		{
			return session;
		}

		NaWServer::WebSocketClient *client() const override
		{
			return client_;
		}

		void attach(NaWServer::WebSocketClient *value) override
		{
			client_ = value;
		}

		NaWServer::WebSocketReadResult readMessage(const NaWServer::WebSocketLimits &) override
		{
			return {NaWServer::WebSocketReadStatus::Ignored, {}};
		}

		void close() override
		{
			NaWServer::WebSocketEndpoint::disconnect(client_);
			client_ = nullptr;
		}

	private:
		NaWServer::WebSocketClient *client_{};
	};

	class ObsUiFixture
	{
	public:
		static void set(ObsController &obs, const ObsState &state)
		{
			std::lock_guard<std::mutex> lock(obs.mutex_);
			obs.state_ = state;
		}

		static size_t queued(ObsController &obs)
		{
			std::lock_guard<std::mutex> lock(obs.mutex_);
			return obs.commands_.size();
		}

		static size_t queued_gain(ObsController &obs, const std::string &target)
		{
			std::lock_guard<std::mutex> lock(obs.mutex_);
			return static_cast<size_t>(std::count_if(obs.commands_.begin(), obs.commands_.end(),
			       [&](const ObsCommand &command) {
				return command.action == ObsAction::Gain && command.target == target;
			}));
		}

		static bool queued_scene(ObsController &obs, const std::string &target)
		{
			std::lock_guard<std::mutex> lock(obs.mutex_);
			return std::any_of(obs.commands_.begin(), obs.commands_.end(), [&](const ObsCommand &command) {
				return command.action == ObsAction::Scene && command.target == target;
			});
		}

	};

	int verify_ui(Dock &dock, ObsController *obs)
	{
		unsigned failures{};
		auto check = [&](bool result, const char *name) {
				std::printf("%s %s\n", result ? "PASS" : "FAIL", name);
				if(!result) ++failures;

				return result;
			};
		const std::filesystem::path output_directory{"../local/builds/NaFlexDeck/native-proof"};
		std::error_code output_error;
		std::filesystem::create_directories(output_directory, output_error);
		if(!check(!output_error, "native proof output directory is available")) return 1;

		auto pump = [&](unsigned ms) {
				const auto until = ObsController::milliseconds() + ms;
				while(ObsController::milliseconds() < until)
				{
					dock.poll();
					lv_timer_handler();
					std::this_thread::sleep_for(std::chrono::milliseconds(5));
				}
				lv_obj_update_layout(dock.project_->root());
			};
		auto click = [&](const char *id) {
				auto *button = dock.project_->find(id);
				if(!check(button && !lv_obj_has_state(button, LV_STATE_DISABLED), id)) return false;

				lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
				pump(200);
				return true;
			};
		auto capture = [&](const char *name, lv_obj_t *root = nullptr) {
				pump(150);
				auto *image = lv_snapshot_take(root ? root : dock.project_->root(), LV_COLOR_FORMAT_XRGB8888);
				if(!check(image != nullptr, "LVGL snapshot")) return;

				std::ofstream out(output_directory / (std::string("obs-") + name + ".ppm"), std::ios::binary);
				if(!out)
				{
					check(false, "open native proof snapshot");
					lv_draw_buf_destroy(image);
					return;
				}

				out << "P6\n" << image->header.w << ' ' << image->header.h << "\n255\n";
				for(unsigned y = 0; y < image->header.h; ++y)
					for(unsigned x = 0; x < image->header.w; ++x)
					{
						const auto *pixel = image->data + y * image->header.stride + x * 4;
						const char rgb[] = {static_cast<char>(pixel[2]), static_cast<char>(pixel[1]),
							                static_cast<char>(pixel[0])};
						out.write(rgb, sizeof(rgb));
					}
				out.close();
				if(!out) check(false, "write native proof snapshot");

				lv_draw_buf_destroy(image);
			};
		auto geometry = [&](auto &&self, lv_obj_t *root, std::vector<lv_area_t> &areas) -> void {
				lv_area_t area{};
				lv_obj_get_coords(root, &area);
				areas.push_back(area);
				for(unsigned index = 0; index < lv_obj_get_child_count(root); ++index)
					self(self, lv_obj_get_child(root, index), areas);
			};
		auto find = [&](const std::string &id) {
				return dock.project_->find(id.c_str());
			};
		check(dock.project_->status().displayed_screen == "console" && find("record-start") &&
		    !find("chat-open0") && !find("console-home"), "Studio opens the full dedicated OBS console");
		dock.network_status(true, "192.0.2.77", -67);
		pump(40);
		auto *network_label = find("console-network");
		auto *rssi_label = find("console-rssi");
		check(network_label && std::string(lv_label_get_text(network_label)) == "192.0.2.77" &&
		    lv_color_eq(lv_obj_get_style_text_color_filtered(network_label, LV_PART_MAIN), lv_color_hex(0xedf2f8)),
		    "online network source displays only the assigned IP in white");
		check(rssi_label && std::string(lv_label_get_text(rssi_label)) == "-67 dBm",
		    "header displays the fresh numerical Wi-Fi RSSI");
		dock.network_status(false, "192.0.2.77");
		pump(40);
		check(network_label && std::string(lv_label_get_text(network_label)) == "..." &&
		    lv_color_eq(lv_obj_get_style_text_color_filtered(network_label, LV_PART_MAIN), lv_color_hex(0xe76060)) &&
		    rssi_label && std::string(lv_label_get_text(rssi_label)) == "...",
		    "disconnection replaces stale IP and RSSI with the red IP placeholder");
		const std::array<const char *, 6> pages{{"console", "audio", "desk", "details", "fonts", "settings"}};
		const std::array<const char *, 6> tabs{{"obs", "audio", "chats", "info", "fonts", "settings"}};
		std::array<lv_area_t, 6> tab_areas{};
		lv_area_t header_area{};
		bool shell_recorded{};
		auto same_area = [](const lv_area_t &first, const lv_area_t &second) {
				return first.x1 == second.x1 && first.x2 == second.x2 &&
				       first.y1 == second.y1 && first.y2 == second.y2;
			};
		auto shell = [&](const std::string &page) {
				bool present = true, positions = true;
				for(size_t index = 0; index < pages.size(); ++index)
				{
					const auto id = page + "-tab-" + tabs[index];
					auto *tab = find(id);
					present = present && tab;
					if(!tab) continue;

					lv_area_t area{};
					lv_obj_get_coords(tab, &area);
					if(shell_recorded) positions = positions && same_area(area, tab_areas[index]);
					else tab_areas[index] = area;

					positions = positions && area.x1 >= 0 && area.x2 < 800 && area.y1 >= 400 && area.y2 < 480;
					const bool selected = lv_obj_has_state(tab, LV_STATE_CHECKED);
					if(selected != (page == pages[index]))
						std::printf("Tab %s: selected=%d at (%d,%d)-(%d,%d)\n", id.c_str(), selected,
						    area.x1, area.y1, area.x2, area.y2);

					positions = positions && selected == (page == pages[index]);
				}
				check(present, (page + ": all six bottom tabs present").c_str());
				if(auto *header = find(page + "-header"))
				{
					lv_area_t area{};
					lv_obj_get_coords(header, &area);
					if(shell_recorded) positions = positions && same_area(area, header_area);
					else header_area = area;
				}
				else present = false;

				check(present && positions, (page + ": shared header and bottom tab coordinates").c_str());
				check(!find(page + "-footer") && !find(page + "-rates") &&
				    (page == "details" ? find("details-refresh") != nullptr : !find(page + "-refresh")),
				    (page + ": diagnostics and Refresh occupy only the Info page").c_str());
				auto *network = find(page + "-network");
				const auto *network_value = dock.data_.read("dock.ip");
				const auto *network_text = network_value ? std::get_if<std::string>(&network_value->value) : nullptr;
				check(network && network_text && std::string(lv_label_get_text(network)) == *network_text,
				    (page + ": IP follows the live source without a prefix").c_str());
				auto *rssi = find(page + "-rssi");
				const auto *rssi_value = dock.data_.read("dock.rssi");
				const auto *rssi_text = rssi_value ? std::get_if<std::string>(&rssi_value->value) : nullptr;
				check(rssi && rssi_text && std::string(lv_label_get_text(rssi)) == *rssi_text,
				    (page + ": numerical RSSI follows the live source").c_str());
				auto *status = find(page + "-obs-status");
				const auto *online_value = dock.data_.read("obs.controls", {std::string("obs_online")});
				const auto *online = online_value ? std::get_if<bool>(&online_value->value) : nullptr;
				check(status && lv_obj_has_class(status, &lv_label_class) && online &&
				    std::string(lv_label_get_text(status)) == "OBS" &&
				    lv_obj_get_width(status) == 58 && lv_obj_get_height(status) == 26 &&
				    lv_obj_get_style_radius(status, LV_PART_MAIN) >= 13 &&
				    lv_color_eq(lv_obj_get_style_text_color_filtered(status, LV_PART_MAIN), lv_color_hex(0xffffff)) &&
				    lv_color_eq(lv_obj_get_style_bg_color_filtered(status, LV_PART_MAIN),
				    lv_color_hex(*online ? 0x216846 : 0xa4343c)),
				    (page + ": rounded white OBS status reflects the confirmed connection").c_str());
				auto *header = find(page + "-header");
				check(header && lv_obj_get_height(header) == 30 && !find(page + "-connection"),
				    (page + ": header occupies one row with the compact OBS status").c_str());
				check(!find(page + "-back"), (page + ": no separate Back button").c_str());
				shell_recorded = true;
			};
		auto count_type = [&](auto &&self, lv_obj_t *root, const lv_obj_class_t *type) -> unsigned {
				unsigned count = lv_obj_has_class(root, type) ? 1u : 0u;
				for(unsigned index = 0; index < lv_obj_get_child_count(root); ++index)
					count += self(self, lv_obj_get_child(root, index), type);
				return count;
			};
		auto axes = [&](unsigned index, bool vertical) {
				const auto prefix = "input" + std::to_string(index);
				auto *gain = find(prefix + "-gain");
				auto *shadow = find(prefix + "-confirmed");
				auto *meter = find(prefix + "-meter");
				auto *mute = find(prefix + "-mute");
				AudioMeterWidgetSnapshot value;
				if(!check(gain && shadow && mute && audio_meter_widget_snapshot(meter, value),
				    (prefix + ": fader, shadow, meter and Mute present").c_str())) return;

				lv_area_t fader{}, confirmed{};
				lv_obj_get_content_coords(gain, &fader);
				lv_obj_get_content_coords(shadow, &confirmed);
				const bool aligned = vertical ?
				    fader.y1 == value.bars.y1 && fader.y2 == value.bars.y2 :
				    fader.x1 == value.bars.x1 && fader.x2 == value.bars.x2;
				if(!aligned)
					std::printf("AXIS %s fader=[%d,%d,%d,%d] meter=[%d,%d,%d,%d]\n", prefix.c_str(),
					    static_cast<int>(fader.x1), static_cast<int>(fader.y1),
					    static_cast<int>(fader.x2), static_cast<int>(fader.y2),
					    static_cast<int>(value.bars.x1), static_cast<int>(value.bars.y1),
					    static_cast<int>(value.bars.x2), static_cast<int>(value.bars.y2));

				check(aligned && same_area(fader, confirmed),
				    (prefix + ": requested, shadow and meter axes have identical endpoints").c_str());
				check(lv_slider_get_min_value(gain) == 0 && lv_slider_get_max_value(gain) == 1000,
				    (prefix + ": normalized OBS fader range").c_str());
				check(lv_obj_get_width(mute) == 36 && lv_obj_get_height(mute) == (vertical ? 30 : 28),
				    (prefix + ": Mute hit area is compact").c_str());
			};
		if(obs)
		{
			for(unsigned i = 0; i < 200 && !obs->snapshot().ready; ++i)
				pump(50);
			if(!check(obs->snapshot().ready, "live OBS snapshot")) return 1;
		}

		pump(300);
		check(dock.data_.source("obs.session") != nullptr, "structured binding sources registered");
		shell("console");
		const auto studio_epoch = dock.panel_epoch_;
		click("console-tab-chats");
		check(dock.panel_profile_ == "desk" && dock.panel_epoch_ == studio_epoch + 1 &&
		    find("chat-open8") && !find("record-start"), "Chats tab opens the dedicated Desk profile");
		shell("desk");
		capture("desk");
		click("desk-tab-audio");
		check(dock.project_->status().displayed_screen == "audio", "Audio tab works directly from Chats");
		click("audio-tab-chats");
		check(dock.project_->status().displayed_screen == "desk" && dock.panel_epoch_ == studio_epoch + 1,
		    "selecting the current profile from Audio returns to its entry without resetting its generation");
		click("desk-tab-obs");
		check(dock.panel_profile_ == "studio" && dock.panel_epoch_ == studio_epoch + 2 && find("record-start"),
		    "OBS tab restores the full console");
		auto select_tab = [&](size_t index) {
				const auto current = dock.project_->status().displayed_screen;
				auto *tab = find(current + "-tab-" + tabs[index]);
				if(!tab || !lv_obj_is_visible(tab) || lv_obj_has_state(tab, LV_STATE_DISABLED)) return false;

				lv_obj_send_event(tab, LV_EVENT_CLICKED, nullptr);
				pump(30);
				return dock.project_->status().displayed_screen == pages[index];
			};
		for(size_t from = 0; from < pages.size(); ++from)
		{
			bool reachable = true;
			for(size_t to = 0; to < pages.size(); ++to)
				reachable = select_tab(from) && select_tab(to) && reachable;
			check(reachable, (std::string(pages[from]) + ": direct navigation to each full screen").c_str());
		}
		check(select_tab(0), "return to OBS after testing all tab pairs");
		for(const char *action : {"start", "pause", "resume", "stop"})
		{
			auto *button = find(std::string("record-") + action);
			check(button && lv_obj_has_class(button, &lv_button_class) &&
			    lv_obj_get_style_bg_image_src(button, LV_PART_MAIN),
			    "recording actions use their configured player icons");
			check(button && lv_obj_get_width(button) == (std::strcmp(action, "start") == 0 ? 80 : 64) &&
			    lv_obj_get_height(button) == 56 && lv_obj_get_parent(button) == find("console-player"),
			    "Record has a larger hit target within the shared player capsule");
		}
		auto *player = find("console-player");
		check(player && lv_obj_get_width(player) == 272 && lv_obj_get_height(player) == 56 &&
		    lv_obj_get_style_radius(player, LV_PART_MAIN) == 28 &&
		    lv_obj_get_style_pad_column(player, LV_PART_MAIN) == 0 &&
		    lv_obj_get_style_clip_corner(player, LV_PART_MAIN),
		    "the four player controls form one rounded 272-pixel capsule without gaps");
		check(!find("record-file") && !find("record-file-caption"),
		    "recording screen leaves completed-file details on the Info page");
		check(find("scene0") && find("input0-meter") && find("input0-gain") && find("input0-mute"),
		    "main console shows scenes, recording controls and audio together");
		capture("console");
		click("console-tab-audio");
		pump(500);
		shell("audio");
		check(!obs || obs->snapshot().meter_events > 0, "meters received on audio page");
		capture("audio");
		click("audio-tab-info");
		shell("details");
		click("details-tab-settings");
		shell("settings");
		check(lv_obj_get_width(find("settings-tab-settings")) == 46 && !find("details-refresh"),
		    "the Settings gear has a narrow tab and a separate screen");
		capture("settings");
		click("settings-tab-info");
		capture("details");
		click("details-tab-fonts");
		shell("fonts");
		check(find("fonts-reference") && find("fonts-sample") && find("fonts-size") && find("fonts-scale"),
		    "font page contains fixed comparison, selected specimen and size controls");
		FontSampleWidgetSnapshot font_preview;
		check(font_sample_widget_snapshot(find("fonts-reference"), font_preview) && font_preview.family == 0 &&
		    font_preview.size == 20 && font_preview.height > 0 && !font_preview.runtime_ttf,
		    "font comparison keeps the fixed Roboto20 resource");
		check(find("fonts-family-roboto") && find("fonts-family-montserrat") && find("fonts-family-bitmap"),
		    "font families have a second-level bottom tab row");
		auto font_number = [&](const char *field) -> int64_t {
				const auto *value = dock.data_.read("ui.fonts", {std::string(field)});
				const auto *number = value ? std::get_if<int64_t>(&value->value) : nullptr;
				return number ? *number : -1;
			};
		const auto *font_source = dock.data_.source("ui.fonts");
		check(font_source && font_source->write && font_source->schema.fields.size() == 3,
		    "font UI state exposes only three typed writable settings");
		const auto preferred_font_size = font_number("size");
		capture("fonts-roboto");
		click("fonts-family-montserrat");
		check(font_number("family") == 1 || font_number("family") == 2, "Montserrat family selection is published");
		click("fonts-size14");
		auto *font_size = find("fonts-size");
		check(font_number("size") == preferred_font_size && font_number("family") == 1 && font_size &&
		    lv_slider_get_value(font_size) == 14, "Montserrat14 JSON selection preserves the preferred TrueType size");
		check(font_sample_widget_snapshot(find("fonts-sample"), font_preview) && font_preview.family == 1 &&
		    font_preview.height == lv_font_get_line_height(&lv_font_montserrat_14) && !font_preview.runtime_ttf,
		    "Montserrat14 binding reaches the rendered specimen");
		capture("fonts-montserrat14");
		click("fonts-size20");
		check(font_number("size") == preferred_font_size && font_number("family") == 2 && font_size &&
		    lv_slider_get_value(font_size) == 20, "Montserrat20 JSON selection preserves the preferred TrueType size");
		check(font_sample_widget_snapshot(find("fonts-sample"), font_preview) && font_preview.family == 2 &&
		    font_preview.height == lv_font_get_line_height(&lv_font_montserrat_20) && !font_preview.runtime_ttf,
		    "Montserrat20 binding reaches the rendered specimen");
		click("fonts-family-roboto");
		font_size = find("fonts-size");
		if(check(font_size && !lv_obj_has_state(font_size, LV_STATE_DISABLED), "Roboto enables adjustable pixel size"))
		{
			lv_slider_set_value(font_size, 32, LV_ANIM_OFF);
			lv_obj_send_event(font_size, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(100);
			check(font_number("family") == 3 && font_number("size") == 32,
			    "Roboto size slider updates the selected font source");
			check(font_sample_widget_snapshot(find("fonts-sample"), font_preview) && font_preview.family == 3 &&
			    font_preview.size == 32 && font_preview.runtime_ttf,
			    "Roboto slider resizes the runtime TrueType specimen");
		}

		capture("fonts-roboto32");
		click("fonts-family-bitmap");
		font_size = find("fonts-size");
		auto *font_scale = find("fonts-scale");
		check(font_number("family") == 4 && font_size && lv_obj_has_state(font_size, LV_STATE_DISABLED) &&
		    find("fonts-size14") && lv_obj_has_state(find("fonts-size14"), LV_STATE_DISABLED),
		    "Bitmap disables unsupported pixel and fixed-font size controls");
		if(check(font_scale && !lv_obj_has_state(font_scale, LV_STATE_DISABLED),
		    "Bitmap enables integer glyph scaling"))
		{
			lv_slider_set_value(font_scale, 3, LV_ANIM_OFF);
			lv_obj_send_event(font_scale, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(100);
			check(font_number("scale") == 3, "Bitmap scale slider updates the selected source");
			check(font_sample_widget_snapshot(find("fonts-sample"), font_preview) && font_preview.family == 4 &&
			    font_preview.bitmap_scale == 3 && font_preview.height == 21,
			    "Bitmap scaling reaches the independent 21-pixel numeric glyphs");
		}

		capture("fonts-bitmap3");
		click("fonts-family-roboto");
		font_size = find("fonts-size");
		if(font_size)
		{
			lv_slider_set_value(font_size, 24, LV_ANIM_OFF);
			lv_obj_send_event(font_size, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(100);
		}

		click("fonts-tab-obs");
		check(dock.project_->find("record-start") != nullptr, "domain navigation restored");
		auto reject_obsolete_pages = [&](const char *mode) {
				const auto original_confirmation = dock.stop_confirm_until_;
				dock.stop_confirm_until_ = ObsController::milliseconds() + 4000;
				for(const char *command : {"record", "scenes", "audio2", "mixer", "meters"})
				{
					const auto page = dock.obs_page_;
					const auto next_screen = dock.next_screen_;
					const auto confirmation = dock.stop_confirm_until_;
					const auto displayed_screen = dock.project_->status().displayed_screen;
					auto *root = dock.project_->root();
					const auto queued = dock.obs_ ? ObsUiFixture::queued(*dock.obs_) : 0;
					std::string error;
					const bool accepted = dock.obs_command(command, error);
					check(!accepted && dock.obs_page_ == page && dock.next_screen_ == next_screen &&
					    dock.stop_confirm_until_ == confirmation && dock.project_->root() == root &&
					    dock.project_->status().displayed_screen == displayed_screen &&
					    (!dock.obs_ || ObsUiFixture::queued(*dock.obs_) == queued),
					    (std::string(mode) + ": obsolete page command " + command +
					    " is rejected without navigation, Stop-state or OBS-command mutation").c_str());
				}
				dock.stop_confirm_until_ = original_confirmation;
			};
		auto *configured_obs = dock.obs_;
		dock.obs_ = nullptr;
		reject_obsolete_pages("unconfigured OBS");
		dock.obs_ = configured_obs;

		if(obs && !std::getenv("NAFLEXDECK_UI_READ_ONLY") && !obs->snapshot().streaming &&
		    obs->snapshot().recording == RecordState::Stopped)
		{
			click("record-start");
			for(unsigned i = 0; i < 120 && obs->snapshot().recording != RecordState::Recording; ++i)
				pump(50);
			check(obs->snapshot().recording == RecordState::Recording, "record button reaches confirmed REC");
			capture("record-active");
			const auto before = obs->snapshot().request_count;
			click("record-stop");
			check(dock.stop_confirm_until_ > ObsController::milliseconds() &&
			    obs->snapshot().recording == RecordState::Recording, "first stop click only arms confirmation");
			pump(250);
			check(obs->snapshot().request_count - before < 2, "first stop click sends no StopRecord");
			capture("record-confirm");
			click("record-stop");
			for(unsigned i = 0; i < 120 && obs->snapshot().recording != RecordState::Stopped; ++i)
				pump(50);
			check(obs->snapshot().recording == RecordState::Stopped, "second stop click confirms STOPPED");
			capture("record-complete");
		}

		// Deterministic snapshots cover offline, long names, errors and pending
		// without changing the live OBS configuration.
		ObsState stable = obs ? obs->snapshot() : ObsState{};
		ObsController fixture({});
		stable.connected = stable.ready = true;
		stable.recording = RecordState::Stopped;
		stable.busy = false;
		stable.pending.clear();
		stable.error.clear();
		stable.epoch = 100;
		stable.can_pause = true;
		stable.studio = true;
		stable.streaming = false;
		stable.path = "fixture/capture/completed-recording.mkv";
		stable.scenes = {"Short", "Очень длинное имя сцены / 012345678901234567890123456789",
			             "Камера 3", "Desktop", "Сцена 5", "Scene 6", "Scene 7", "Scene 8", "Сцена 9"};
		stable.program = stable.scenes[0];
		stable.preview = stable.scenes[1];
		stable.inputs.resize(6);
		const std::array<const char *, 6> input_names{{"Тестовый сигнал / stereo", "Тихий вход", "Интерком",
			"Камера / Input 4", "Длинное имя пятой камеры 012345678901234567890123456789", "Микрофон 6"}};
		for(size_t index = 0; index < stable.inputs.size(); ++index)
		{
			auto &input = stable.inputs[index];
			input.name = input_names[index];
			input.known = true;
			input.caps_known = true;
			input.caps = index == 3 || index == 4 ? 3u : 2u;
			input.audio_observed = true;
			input.active_known = true;
			input.active = index < 3 || index == 5;
			input.showing = input.active;
			input.gain_db = -12.0 - index * 3.0;
			input.gain_mul = std::pow(10.0, input.gain_db / 20.0);
			input.channels = 2;
			input.magnitude_db = {{-25, -28}};
			input.meter_db = {{-6, -12}};
			input.input_peak_db = {{-3, -9}};
			if(index == 1)
			{
				input.magnitude_db = input.meter_db = input.input_peak_db = {{-100, -100}};
			}
		}
		auto publish = [&] {
				for(auto &input : stable.inputs)
					input.meter_at = ObsController::milliseconds();
				++stable.meter_events;
				ObsUiFixture::set(fixture, stable);
			};
		auto *live = dock.obs_;
		dock.obs_ = &fixture;
		publish();
		reject_obsolete_pages("configured OBS fixture");
		for(const auto *page : {"console", "audio"})
		{
			check(dock.obs_command(page, dock.obs_notice_), "load deterministic six-input page");
			publish();
			pump(100);
			const bool vertical = true;
			const unsigned first = 0, count = 6;
			check(count_type(count_type, dock.project_->root(), &lv_slider_class) == count * 2,
			    "one independent main and shadow fader per visible input");
			check(!find("audio-prev") && !find("audio-next") && !find("audio-page"),
			    "all selected audio inputs remain on one page without internal paging");
			for(unsigned index = first; index < first + count; ++index)
			{
				axes(index, vertical);
				const auto prefix = "input" + std::to_string(index);
				auto *name = find(prefix + "-name");
				check(name && std::string(lv_label_get_text(name)) == input_names[index],
				    (prefix + ": binding uses global source index").c_str());
				AudioMeterWidgetSnapshot value;
				if(audio_meter_widget_snapshot(find(prefix + "-meter"), value))
				{
					check(value.vertical == vertical && value.numbers_mode == 1 && value.bitmap_scale == 1,
					    "meter orientation and embedded bitmap numbers selected");
					if(vertical)
						check(!value.labels && value.tick_count == 8 && value.axis_inset == 6,
						    "six mixer indicators share ticks and leave numbers to the common scale");
				}
			}
			auto *active_name = find("input0-name");
			auto *silent_name = find("input1-name");
			auto *inactive_strip = find("input3-strip");
			auto *inactive_gain = find("input3-gain");
			auto *inactive_mute = find("input3-mute");
			auto *inactive_meter = find("input3-meter");
			auto *silent_meter = find("input1-meter");
			check(active_name && silent_name && inactive_strip && inactive_gain && inactive_mute &&
			    inactive_meter && silent_meter && lv_obj_is_visible(inactive_strip) &&
			    lv_color_eq(lv_obj_get_style_text_color_filtered(active_name, LV_PART_MAIN),
			    lv_obj_get_style_text_color_filtered(silent_name, LV_PART_MAIN)) &&
			    !lv_obj_has_state(inactive_meter, LV_STATE_USER_3) && !lv_obj_has_state(silent_meter,
			    LV_STATE_USER_3) &&
			    !lv_obj_has_state(inactive_gain, LV_STATE_DISABLED) && !lv_obj_has_state(inactive_mute,
			    LV_STATE_DISABLED),
			    "observed audio stays normal during silence or when its video is outside Program");
			stable.inputs[5].active_known = false;
			publish();
			pump(40);
			auto *unknown_meter = find("input5-meter");
			auto *unknown_gain = find("input5-gain");
			const auto *activity_value = dock.data_.read("obs.inputs", {size_t(5), std::string("active_known")});
			check(activity_value && *activity_value == lvgl_cbor::DataValue(false) && unknown_meter && unknown_gain &&
			    !lv_obj_has_state(unknown_meter, LV_STATE_USER_3) && !lv_obj_has_state(unknown_gain, LV_STATE_DISABLED),
			    "unknown source activity stays explicit in the data without looking inactive or disabling gain");
			stable.inputs[5].active_known = true;
			const auto sixth_input = stable.inputs.back();
			auto *sixth_strip = find("input5-strip");
			stable.inputs.pop_back();
			publish();
			pump(40);
			check(sixth_strip && !lv_obj_is_visible(sixth_strip) && find("input4-strip") &&
			    lv_obj_is_visible(find("input4-strip")),
			    "an absent sixth input is hidden while an existing inactive camera remains present");
			stable.inputs.push_back(sixth_input);
			publish();
			pump(40);
			check(find("input5-strip") == sixth_strip && sixth_strip && lv_obj_is_visible(sixth_strip),
			    "restoring an input reuses its configured audio strip");
			{
				const auto original_inputs = stable.inputs;
				stable.inputs.resize(5);
				for(auto &input : stable.inputs)
				{
					input.caps = 3;
					input.audio_observed = false;
					input.audio_enabled_known = input.audio_enabled = false;
					input.channels = 0;
					input.magnitude_db = input.meter_db = input.input_peak_db = {{-100, -100}};
				}
				stable.inputs[0].caps = 2;
				stable.inputs[1].audio_observed = true;
				stable.inputs[1].channels = 2;
				stable.inputs[1].active = stable.inputs[1].showing = false;
				stable.inputs[2].audio_enabled_known = stable.inputs[2].audio_enabled = true;
				stable.inputs[3].active = stable.inputs[3].showing = true;
				publish();
				pump(80);
				bool evidence_matches = true, presentation_matches = true;
				const std::array<int, 5> expected_evidence{{1, 3, 2, 0, 0}};
				for(size_t index = 0; index < stable.inputs.size(); ++index)
				{
					const auto prefix = "input" + std::to_string(index);
					const auto *evidence = dock.data_.read("obs.inputs", {index, std::string("audio_evidence")});
					evidence_matches = evidence_matches && evidence &&
					    *evidence == lvgl_cbor::DataValue(expected_evidence[index]);
					auto *strip = find(prefix + "-strip");
					auto *meter = find(prefix + "-meter");
					auto *gain = find(prefix + "-gain");
					auto *mute = find(prefix + "-mute");
					const bool visible = std::strcmp(page, "audio") == 0 || expected_evidence[index] != 0;
					presentation_matches = presentation_matches && strip && meter && gain && mute &&
					    bool(lv_obj_is_visible(strip)) == visible &&
					    bool(lv_obj_has_state(meter, LV_STATE_USER_3)) == (expected_evidence[index] == 0) &&
					    !lv_obj_has_state(gain, LV_STATE_DISABLED) && !lv_obj_has_state(mute, LV_STATE_DISABLED);
				}
				check(evidence_matches,
				    "production input source publishes declared, configured, observed and unconfirmed evidence");
				check(presentation_matches, std::strcmp(page, "audio") == 0 ?
				    "Audio inventory keeps five inputs and gray unconfirmed cameras with preparation controls" :
				    "Console keeps audio-only declarations and observed silence while hiding unconfirmed video audio");
				AudioMeterWidgetSnapshot silent;
				check(audio_meter_widget_snapshot(find("input1-meter"), silent) && silent.count == 2 &&
				    silent.channels[0].valid && silent.channels[1].valid && lv_obj_is_visible(find("input1-strip")) &&
				    !lv_obj_has_state(find("input1-meter"), LV_STATE_USER_3),
				    "observed zero-amplitude channels remain visible and valid even outside Program");
				if(std::strcmp(page, "console") == 0)
				{
					for(auto &input : stable.inputs)
					{
						input.caps = 3;
						input.audio_observed = false;
						input.audio_enabled_known = input.audio_enabled = false;
						input.channels = 0;
					}
					publish();
					pump(60);
					auto *scale = find("console-common-scale-column");
					bool empty = scale && !lv_obj_is_visible(scale);
					for(unsigned index = 0; index < 6; ++index)
					{
						auto *strip = find("input" + std::to_string(index) + "-strip");
						empty = empty && strip && !lv_obj_is_visible(strip);
					}
					check(empty, "Console hides its numeric scale when no input has audio evidence");
					stable.inputs[4].audio_observed = true;
					stable.inputs[4].channels = 2;
					publish();
					pump(60);
					lv_area_t last{}, numeric{};
					auto *last_strip = find("input4-strip");
					auto *first_strip = find("input0-strip");
					if(scale && last_strip)
					{
						lv_obj_get_coords(last_strip, &last);
						lv_obj_get_coords(scale, &numeric);
					}

					check(scale && last_strip && first_strip && lv_obj_is_visible(scale) &&
					    lv_obj_is_visible(last_strip) &&
					    !lv_obj_is_visible(first_strip) && numeric.x1 > last.x2,
					    "any proven input enables the right-edge numeric scale even when the first input is hidden");
				}

				stable.inputs = original_inputs;
				publish();
				pump(60);
			}
			if(std::strcmp(page, "console") == 0)
			{
				auto scene_flag = [&](unsigned index, const char *field) {
						const auto *value = dock.data_.read("obs.scenes", {size_t(index), std::string(field)});
						const auto *flag = value ? std::get_if<bool>(&value->value) : nullptr;
						return flag && *flag;
					};
				check(!find("scene-prev") && !find("scene-next") && !find("scene-page"),
				    "scenes one through nine have direct controls without paging");
				const auto all_scenes = stable.scenes;
				for(unsigned count : {1u, 2u, 3u, 4u, 6u, 8u, 9u})
				{
					stable.scenes.assign(all_scenes.begin(), all_scenes.begin() + count);
					stable.program = stable.scenes[0];
					stable.preview = stable.scenes[count > 1 ? 1 : 0];
					publish();
					pump(60);
					bool direct = true, contained = true, separate = true, scene_fonts = true;
					std::array<lv_area_t, 9> tiles{};
					std::map<int32_t, unsigned> columns, rows;
					lv_area_t bounds{}, audio_area{};
					if(auto *first = find("scene0")) lv_obj_get_content_coords(lv_obj_get_parent(first), &bounds);

					if(auto *strip = find("input0-strip")) lv_obj_get_coords(strip, &audio_area);

					for(unsigned index = 0; index < 9; ++index)
					{
						const auto prefix = "scene" + std::to_string(index);
						auto *button = find(prefix);
						auto *number = find(prefix + "-number");
						auto *name = find(prefix + "-name");
						scene_fonts = scene_fonts && button && number && name &&
						    lv_obj_get_style_text_font(number, LV_PART_MAIN) == &obs_digits_32 &&
						    lv_obj_get_style_text_font(name, LV_PART_MAIN) == &obs_font_14;
						direct = direct && button && number && name &&
						    std::string(lv_label_get_text(number)) == std::to_string(index + 1) &&
						    lv_obj_is_visible(button) == (index < count);
						if(!button || index >= count) continue;

						direct = direct && scene_flag(index, "exists") && lv_obj_is_visible(name) &&
						    std::string(lv_label_get_text(name)) == stable.scenes[index];
						lv_obj_get_coords(button, &tiles[index]);
						const auto &tile = tiles[index];
						lv_area_t number_area{}, name_area{};
						if(number) lv_obj_get_coords(number, &number_area);

						if(name) lv_obj_get_coords(name, &name_area);

						contained = contained && tile.x1 >= bounds.x1 && tile.x2 <= bounds.x2 &&
						    tile.y1 >= bounds.y1 && tile.y2 <= bounds.y2 && tile.x2 < audio_area.x1 &&
						    tile.x1 >= 0 && tile.y1 >= 30 && tile.y2 < 432 && number_area.x1 >= tile.x1 &&
						    number_area.x2 <= tile.x2 && number_area.y1 >= tile.y1 && number_area.y2 <= tile.y2 &&
						    name_area.x1 >= tile.x1 && name_area.x2 <= tile.x2 && name_area.y1 >= tile.y1 &&
						    name_area.y2 <= tile.y2;
						++columns[tile.x1];
						++rows[tile.y1];
						for(unsigned earlier = 0; earlier < index; ++earlier)
						{
							const auto &other = tiles[earlier];
							separate = separate && (tile.x2 < other.x1 || other.x2 < tile.x1 ||
							    tile.y2 < other.y1 || other.y2 < tile.y1);
						}
					}
					const auto description = "all " + std::to_string(count) +
					    " scenes remain directly visible, numbered, legible and inside a non-overlapping layout";
					check(direct && contained && separate && scene_fonts, description.c_str());
					if(count == 8 || count == 9)
					{
						check(columns.size() == (count == 8 ? 4u : 3u) && rows.size() == (count == 8 ? 2u : 3u),
						    "eight scenes use four columns and nine scenes use a three-by-three overview");
						capture(("console-scenes-" + std::to_string(count)).c_str());
					}
				}
				auto *connection = find("console-obs-status");
				check(connection && lv_obj_has_state(connection, LV_STATE_USER_1) &&
				    lv_color_eq(lv_obj_get_style_bg_color_filtered(connection, LV_PART_MAIN), lv_color_hex(0x216846)),
				    "confirmed ready console shows the green OBS connection status");
				check(scene_flag(0, "program") && !scene_flag(0, "preview") && scene_flag(1, "preview") &&
				    !scene_flag(1, "program") && find("scene0") && find("scene1") &&
				    lv_obj_has_state(find("scene0"), LV_STATE_USER_1) && lv_obj_has_state(find("scene1"),
				    LV_STATE_USER_2),
				    "Studio mode preserves separate confirmed program and prepared scene indications");
				auto *program_name = find("scene0-name");
				auto *preview_name = find("scene-transition-text");
				const auto *program_value = dock.data_.read("obs.session", {std::string("program")});
				const auto *actual_program = program_value ? std::get_if<std::string>(&program_value->value) : nullptr;
				const auto *preview_value = dock.data_.read("obs.session", {std::string("preview")});
				const auto *prepared_name = preview_value ? std::get_if<std::string>(&preview_value->value) : nullptr;
				const auto preview_prefix = stable.preview.substr(0, stable.preview.find(' '));
				const std::string preview_caption = preview_name ? lv_label_get_text(preview_name) : "";
				check(program_name && preview_name &&
				    actual_program && *actual_program == stable.program &&
				    std::string(lv_label_get_text(program_name)).find(stable.program) != std::string::npos &&
				    prepared_name && *prepared_name == stable.preview && preview_caption.rfind("Переход: ", 0) == 0 &&
				    preview_caption.find(preview_prefix) != std::string::npos,
				    "console names the actual program and the prepared transition destination");
				click("scene8");
				check(ObsUiFixture::queued_scene(fixture, stable.scenes[8]),
				    "the ninth scene button directly targets the ninth named OBS scene");
				publish();
				pump(40);
				auto *start = find("record-start");
				auto *stop = find("record-stop");
				auto recording_display = [&](const char *text, bool active) {
						auto *display = find("console-record");
						return display && std::string(lv_label_get_text(display)) == text &&
						       bool(lv_obj_has_state(display, LV_STATE_USER_1)) == active;
					};
				check(start && stop && !lv_obj_has_state(start, LV_STATE_DISABLED) &&
				    lv_obj_has_state(stop, LV_STATE_DISABLED) && recording_display("READY", false),
				    "ready stopped console enables Record and disables Stop");
				stable.recording = RecordState::Recording;
				publish();
				pump(60);
				check(recording_display("REC", true) && start && stop &&
				    lv_obj_has_state(start, LV_STATE_DISABLED) && !lv_obj_has_state(stop, LV_STATE_DISABLED),
				    "main console recording controls follow confirmed REC state");
				if(stop)
				{
					const auto normal = lv_obj_get_style_bg_color_filtered(stop, LV_PART_MAIN);
					const auto normal_glyph = lv_obj_get_style_bg_image_recolor_filtered(stop, LV_PART_MAIN);
					const auto queued = ObsUiFixture::queued(fixture);
					dock.stop_confirm_until_ = 0;
					click("record-stop");
					check(lv_obj_has_state(stop, LV_STATE_USER_1) &&
					    !lv_color_eq(lv_obj_get_style_bg_color_filtered(stop, LV_PART_MAIN), normal) &&
					    !lv_color_eq(lv_obj_get_style_bg_image_recolor_filtered(stop, LV_PART_MAIN), normal_glyph) &&
					    lv_obj_get_style_bg_opa(stop, LV_PART_MAIN) == LV_OPA_COVER &&
					    lv_obj_get_style_border_width(stop, LV_PART_MAIN) == 0 &&
					    lv_obj_get_style_outline_width(stop, LV_PART_MAIN) == 0 &&
					    ObsUiFixture::queued(fixture) == queued,
					    "arming Stop uses the filled confirmation style without an outline or OBS command");
					dock.stop_confirm_until_ = 0;
					publish();
					pump(40);
				}

				stable.recording = RecordState::Stopped;
				stable.streaming = true;
				publish();
				pump(60);
				check(recording_display("ON AIR", true),
				    "confirmed streaming lights ON AIR even when recording is stopped");
				stable.streaming = false;
				stable.recording = RecordState::Paused;
				publish();
				pump(60);
				check(recording_display("PAUSED", false), "paused recording does not retain the active REC light");
				stable.recording = RecordState::Stopped;
				publish();
				pump(40);
				dock.obs_command("details", dock.obs_notice_);
				publish();
				pump(80);
				auto *details = find("details-text");
				check(details && std::string(lv_label_get_text(details)).find(stable.path) != std::string::npos,
				    "Info retains the completed recording path removed from the console");
				dock.obs_command("console", dock.obs_notice_);
				publish();
				pump(80);
			}

			capture((std::string(page) + "-six-inputs").c_str());
		}
		check(!find("mixer-nav-meters"), "indicator controls share the mixer without a separate meters tab");
		AudioMeterWidgetSnapshot common_scale;
		auto *common_widget = find("mixer-common-scale");
		auto *common_column = find("mixer-common-scale-column");
		const bool common = audio_meter_widget_snapshot(common_widget, common_scale);
		check(common && common_column && !common_scale.bars_visible && common_scale.vertical && common_scale.labels &&
		    common_scale.numbers_mode == 1 && common_scale.bitmap_scale == 1 && common_scale.number_count == 5 &&
		    common_scale.tick_count == 0, "merged mixer has one independent numeric scale at its default 1x size");
		const std::array<const char *, 8> mixer_suffixes{{"-strip", "-axes", "-fader", "-gain", "-confirmed",
			"-meter", "-mute", "-gain-db"}};
		std::array<std::array<lv_obj_t *, 8>, 6> mixer_nodes{};
		bool mixer_present = common && common_column;
		for(unsigned index = 0; index < mixer_nodes.size(); ++index)
			for(size_t item = 0; item < mixer_suffixes.size(); ++item)
			{
				mixer_nodes[index][item] = find("input" + std::to_string(index) + mixer_suffixes[item]);
				mixer_present = mixer_present && mixer_nodes[index][item];
			}
		if(check(mixer_present, "merged mixer keeps six independent fader, meter, Mute and gain-readout groups"))
		{
			const auto *audio_source = dock.data_.source("ui.audio");
			check(audio_source && audio_source->write && audio_source->schema.fields.size() == 8,
			    "mixer UI state exposes raw writable settings without C++ presentation fields");
			const auto *initial_state = dock.data_.read("ui.audio");
			const auto saved_state = initial_state ? *initial_state : lvgl_cbor::DataValue{};
			std::string state_error;
			check(!dock.data_.write("ui.audio", {std::string("bitmap_scale")}, 0, state_error) &&
			    !dock.data_.write("ui.audio", {std::string("faders")}, "false", state_error) &&
			    !dock.data_.write("ui.audio", {std::string("unknown")}, true, state_error),
			    "generic UI-state writes reject invalid ranges, types and paths");
			dock.data_.flush();
			check(dock.data_.read("ui.audio") && *dock.data_.read("ui.audio") == saved_state,
			    "rejected UI writes preserve the complete settings snapshot");
			const bool queued_pair = dock.data_.write("ui.audio", {std::string("faders")}, false, state_error) &&
			    dock.data_.write("ui.audio", {std::string("meters")}, false, state_error);
			dock.data_.flush();
			const auto *faders_value = dock.data_.read("ui.audio", {std::string("faders")});
			const auto *meters_value = dock.data_.read("ui.audio", {std::string("meters")});
			check(queued_pair && faders_value && meters_value && *faders_value == lvgl_cbor::DataValue(false) &&
			    *meters_value == lvgl_cbor::DataValue(false),
			    "two field writes before flush retain both updates in the generic state owner");
			check(dock.data_.write("ui.audio", {}, saved_state, state_error),
			    "generic UI-state adapter accepts an atomic whole-object restoration");
			dock.data_.flush();
			pump(40);
			auto same_nodes = [&] {
					for(unsigned index = 0; index < mixer_nodes.size(); ++index)
						for(size_t item = 0; item < mixer_suffixes.size(); ++item)
							if(find("input" + std::to_string(index) + mixer_suffixes[item]) != mixer_nodes[index][item])
								return false;

					return find("mixer-common-scale") == common_widget;
				};
			auto aligned_axes = [&] {
					AudioMeterWidgetSnapshot scale;
					audio_meter_widget_snapshot(common_widget, scale);
					lv_area_t previous{};
					bool first = true;
					for(const auto &nodes : mixer_nodes)
					{
						AudioMeterWidgetSnapshot meter;
						audio_meter_widget_snapshot(nodes[5], meter);
						lv_area_t gain{}, shadow{};
						lv_obj_get_content_coords(nodes[3], &gain);
						lv_obj_get_content_coords(nodes[4], &shadow);
						const bool fader_visible = lv_obj_is_visible(nodes[3]);
						const bool meter_visible = lv_obj_is_visible(nodes[5]);
						if(fader_visible && (!same_area(gain, shadow) ||
						    (meter_visible && (gain.y1 != meter.bars.y1 || gain.y2 != meter.bars.y2)))) return false;

						const auto active = meter_visible ? meter.bars : gain;
						if(!first && (active.y1 != previous.y1 || active.y2 != previous.y2)) return false;

						if(lv_obj_is_visible(common_widget) &&
						    (active.y1 != scale.bars.y1 || active.y2 != scale.bars.y2))
							return false;

						previous = active;
						first = false;
					}

					return true;
				};
			auto audio_setting = [&](const char *key, lvgl_cbor::DataValue value) {
					publish();
					std::string error;
					const bool accepted = dock.data_.write("ui.audio", {std::string(key)}, value, error);
					check(accepted, key);
					publish();
					pump(40);
					return accepted;
				};
			auto audio_number = [&](const char *key) -> int64_t {
					const auto *value = dock.data_.read("ui.audio", {std::string(key)});
					const auto *number = value ? std::get_if<int64_t>(&value->value) : nullptr;
					return number ? *number : -1;
				};
			check(aligned_axes(), "merged mixer aligns all six faders, indicators and the central numeric axis");
			const auto commands_before = ObsUiFixture::queued(fixture);
			const auto requests_before = fixture.snapshot().request_count;
			for(int scale : {2, 3, 1})
			{
				audio_setting("bitmap_scale", scale);
				bool scales_match = audio_number("bitmap_scale") == scale &&
				    lv_obj_get_width(common_column) == 19 * scale;
				for(const auto &nodes : mixer_nodes)
				{
					AudioMeterWidgetSnapshot value;
					scales_match = scales_match && audio_meter_widget_snapshot(nodes[5], value) &&
					    value.bitmap_scale == scale && !value.labels;
				}
				check(scales_match && audio_meter_widget_snapshot(common_widget, common_scale) &&
				    common_scale.bitmap_scale == scale && same_nodes() && aligned_axes(),
				    "1x/2x/3x numeric scale bindings resize the shared lane without rebuilding controls");
			}
			const int initial_meter_width = lv_obj_get_width(mixer_nodes[0][5]);
			audio_setting("faders", false);
			bool meters_fill = true;
			for(const auto &nodes : mixer_nodes)
				meters_fill = meters_fill && !lv_obj_is_visible(nodes[3]) && lv_obj_is_visible(nodes[5]) &&
				    lv_obj_get_width(nodes[5]) == lv_obj_get_content_width(nodes[1]);
			check(meters_fill && lv_obj_get_width(mixer_nodes[0][5]) > initial_meter_width && same_nodes() &&
			    aligned_axes(),
			    "hiding faders gives their full horizontal space to the existing indicators");
			capture("mixer-indicators");
			audio_setting("faders", true);
			audio_setting("meters", false);
			bool faders_fill = !lv_obj_is_visible(common_widget);
			for(const auto &nodes : mixer_nodes)
				faders_fill = faders_fill && lv_obj_is_visible(nodes[3]) && !lv_obj_is_visible(nodes[5]) &&
				    lv_obj_get_width(nodes[2]) == lv_obj_get_content_width(nodes[1]);
			check(faders_fill && same_nodes() && aligned_axes(),
			    "hiding indicators and their common scale leaves faders filling each existing strip");
			audio_setting("meters", true);
			const int initial_axis_height = lv_obj_get_height(mixer_nodes[0][1]);
			audio_setting("mute", false);
			bool mute_hidden = true;
			for(const auto &nodes : mixer_nodes)
				mute_hidden = mute_hidden && !lv_obj_is_visible(nodes[6]);
			check(mute_hidden && lv_obj_get_height(mixer_nodes[0][1]) > initial_axis_height &&
			    same_nodes() && aligned_axes(), "hiding Mute grows the common fader and indicator axis");
			audio_setting("mute", true);
			audio_setting("gain", false);
			bool gain_hidden = true;
			for(const auto &nodes : mixer_nodes)
				gain_hidden = gain_hidden && !lv_obj_is_visible(nodes[7]);
			check(gain_hidden && lv_obj_get_height(mixer_nodes[0][1]) > initial_axis_height &&
			    same_nodes() && aligned_axes(),
			    "hiding gain readouts releases their height without leaving blank rows");
			audio_setting("gain", true);
			const int initial_strip_width = lv_obj_get_width(mixer_nodes[0][0]);
			audio_setting("numbers", false);
			check(!lv_obj_is_visible(common_widget) && lv_obj_get_width(mixer_nodes[0][0]) > initial_strip_width &&
			    same_nodes() && aligned_axes(), "hiding numbers releases the central lane to the six strips");
			audio_setting("numbers", true);
			check(aligned_axes() && same_nodes() && lv_obj_is_visible(mixer_nodes[0][6]),
			    "restoring all mixer options preserves each independent Mute control and the aligned axes");

			const auto original_input = stable.inputs[0];
			stable.inputs[0].gain_db = 2.7;
			stable.inputs[0].gain_mul = std::pow(10.0, 2.7 / 20.0);
			publish();
			pump(100);
			check(audio_fader_range(mixer_nodes[0][3]).maximum_db == 0 &&
			    lv_slider_get_value(mixer_nodes[0][3]) == gain_position_max &&
			    std::string(lv_label_get_text(mixer_nodes[0][7])).find("+2.7") != std::string::npos,
			    "positive actual gain stays visible numerically when its attenuation-only fader is at zero");
			audio_setting("maximum_db", 6);
			bool extended = true;
			for(const auto &nodes : mixer_nodes)
				extended = extended && audio_fader_range(nodes[3]).maximum_db == 6;
			check(extended && lv_slider_get_value(mixer_nodes[0][3]) < gain_position_max &&
			    lv_obj_has_state(mixer_nodes[0][3], LV_STATE_USER_2),
			    "maximum setting extends all existing faders to +6 dB through native range bindings");
			audio_setting("maximum_db", 0);
			const auto unchanged_source = fixture.snapshot();
			check(audio_fader_range(mixer_nodes[0][3]).maximum_db == 0 && same_nodes() &&
			    unchanged_source.inputs[0].gain_db == 2.7 && unchanged_source.request_count == requests_before &&
			    ObsUiFixture::queued(fixture) == commands_before,
			    "mixer display settings never enqueue OBS setters or clamp the actual source gain");
			stable.inputs[0] = original_input;
			publish();
			pump(40);
			capture("mixer-restored");
			std::string theme_error;
			auto *meter = mixer_nodes[0][5];
			const auto band = lv_obj_get_style_bg_color_filtered(meter, LV_PART_INDICATOR);
			const auto scale = lv_obj_get_style_text_color_filtered(common_widget, LV_PART_MAIN);
			check(dock.select_theme("light", theme_error) && same_nodes() &&
			    lv_color_eq(lv_obj_get_style_bg_color_filtered(meter, LV_PART_INDICATOR), band) &&
			    !lv_color_eq(lv_obj_get_style_text_color_filtered(common_widget, LV_PART_MAIN), scale),
			    "custom audio meter retains signal colors and recolors its numeric scale");
			capture("theme-audio-light");
			check(dock.select_theme("dark", theme_error), "restore dark theme for existing meter checks");
		}

		dock.obs_command("audio", dock.obs_notice_);
		pump(100);
		auto *gain = dock.project_->find("input0-gain");
		auto *confirmed = dock.project_->find("input0-confirmed");
		check(gain && confirmed, "independent requested and confirmed faders loaded");
		if(gain && confirmed)
		{
			const auto range = dock.gain_edits_[0].range;
			const int initial = gain_position(stable.inputs[0].gain_db, false, range);
			auto acknowledge = [&](int position) {
					const auto intent = gain_intent(position, range);
					stable.inputs[0].gain_db = intent.db;
					stable.inputs[0].gain_mul = intent.silence ? 0.0 : std::pow(10.0, intent.db / 20.0);
					publish();
				};
			lv_obj_send_event(gain, LV_EVENT_PRESSED, nullptr);
			lv_slider_set_value(gain, 350, LV_ANIM_OFF);
			lv_obj_send_event(gain, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(60);
			lv_slider_set_value(gain, 450, LV_ANIM_OFF);
			lv_obj_send_event(gain, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(60);
			check(lv_slider_get_value(gain) == 450 && lv_slider_get_value(confirmed) == initial,
			    "continuous drag stays local while confirmed shadow lags");
			check(!lv_obj_has_state(gain, LV_STATE_DISABLED), "pending request does not disable fader");
			stable.busy = true;
			acknowledge(350);
			pump(60);
			check(lv_slider_get_value(gain) == 450 && lv_slider_get_value(confirmed) == 350,
			    "older acknowledgement moves only the shadow");
			capture("audio-pending-shadow");
			lv_obj_send_event(gain, LV_EVENT_RELEASED, nullptr);
			pump(40);
			check(lv_slider_get_value(gain) == 450, "release retains latest unconfirmed target");
			stable.busy = false;
			acknowledge(450);
			pump(60);
			check(lv_slider_get_value(gain) == 450 && lv_slider_get_value(confirmed) == 450,
			    "latest acknowledgement settles both faders");
			acknowledge(600);
			pump(60);
			check(lv_slider_get_value(gain) == 600, "external gain follows after local editing ends");
			lv_obj_send_event(gain, LV_EVENT_PRESSED, nullptr);
			lv_slider_set_value(gain, 850, LV_ANIM_OFF);
			lv_obj_send_event(gain, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(60);
			stable.error = "Simulated rejected gain";
			publish();
			pump(60);
			check(lv_slider_get_value(gain) == 850, "rejection does not fight the pressed fader");
			lv_obj_send_event(gain, LV_EVENT_RELEASED, nullptr);
			pump(60);
			check(lv_slider_get_value(gain) == 600, "rejection restores confirmed gain after release");
			stable.error.clear();
			publish();
			pump(40);
			const auto original_inputs = stable.inputs;
			const auto replacement = stable.inputs[1].name;
			const auto replacement_requests = ObsUiFixture::queued_gain(fixture, replacement);
			lv_obj_send_event(gain, LV_EVENT_PRESSED, nullptr);
			lv_slider_set_value(gain, 350, LV_ANIM_OFF);
			lv_obj_send_event(gain, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(40);
			stable.inputs.erase(stable.inputs.begin());
			publish();
			pump(40);
			lv_slider_set_value(gain, 550, LV_ANIM_OFF);
			lv_obj_send_event(gain, LV_EVENT_VALUE_CHANGED, nullptr);
			lv_obj_send_event(gain, LV_EVENT_RELEASED, nullptr);
			pump(40);
			check(dock.gain_edits_[0].identity_changed_while_pressed && !dock.gain_edits_[0].pressed &&
			    !dock.gain_edits_[0].pending && !dock.gain_edits_[0].unsent &&
			    ObsUiFixture::queued_gain(fixture, replacement) == replacement_requests,
			    "replacing a channel under a held finger blocks its queued gain event even after release");
			lv_obj_send_event(gain, LV_EVENT_PRESSED, nullptr);
			lv_slider_set_value(gain, 650, LV_ANIM_OFF);
			lv_obj_send_event(gain, LV_EVENT_VALUE_CHANGED, nullptr);
			pump(40);
			check(!dock.gain_edits_[0].identity_changed_while_pressed &&
			    ObsUiFixture::queued_gain(fixture, replacement) == replacement_requests + 1,
			    "a fresh gesture can control the replacement channel after the previous finger was released");
			lv_obj_send_event(gain, LV_EVENT_PRESS_LOST, nullptr);
			stable.inputs = original_inputs;
			publish();
			pump(40);
		}

		capture("audio-faders");
		publish();
		dock.obs_command("console", dock.obs_notice_);
		pump(200);
		const auto *scene_count = dock.data_.read("obs.session", {std::string("scene_count")});
		check(scene_count && *scene_count == lvgl_cbor::DataValue(static_cast<int>(stable.scenes.size())),
		    "geometry baseline uses the same scene inventory as pending and error snapshots");
		std::vector<lv_area_t> before, after;
		auto *baseline_left = find("console-left");
		check(baseline_left && lv_obj_get_width(baseline_left) == lv_obj_get_style_width(baseline_left, LV_PART_MAIN),
		    "the first active layout applies the scene-dependent width");
		geometry(geometry, dock.project_->root(), before);
		stable.busy = true;
		stable.pending = "Stopping";
		ObsUiFixture::set(fixture, stable);
		pump(200);
		geometry(geometry, dock.project_->root(), after);
		auto same = [&] {
				if(before.size() != after.size()) return false;

				for(size_t i = 0; i < before.size(); ++i)
					if(std::memcmp(&before[i], &after[i], sizeof(lv_area_t)))
					{
						const auto &a = before[i], &b = after[i];
						std::printf("Layout member %zu (%ld,%ld,%ld,%ld) -> (%ld,%ld,%ld,%ld)\n", i,
						    static_cast<long>(a.x1), static_cast<long>(a.y1), static_cast<long>(a.x2),
						    static_cast<long>(a.y2),
						    static_cast<long>(b.x1), static_cast<long>(b.y1), static_cast<long>(b.x2),
						    static_cast<long>(b.y2));
						return false;
					}

				return true;
			};
		check(same(), "pending preserves every widget coordinate");
		stable.busy = false;
		stable.error = "A rejected OBS request with a deliberately long diagnostic message";
		ObsUiFixture::set(fixture, stable);
		pump(200);
		after.clear();
		geometry(geometry, dock.project_->root(), after);
		check(same(), "error preserves every widget coordinate");
		capture("record-error");
		stable.connected = stable.ready = false;
		stable.recording = RecordState::Recording;
		ObsUiFixture::set(fixture, stable);
		pump(200);
		auto *text = dock.project_->find("console-record");
		const auto *raw_record = dock.data_.read("obs.session", {std::string("record")});
		check(raw_record && *raw_record == lvgl_cbor::DataValue("UNKNOWN") && text &&
		    std::string(lv_label_get_text(text)) == "OFF" && !lv_obj_has_state(text, LV_STATE_USER_1),
		    "disconnection invalidates raw REC and turns the recording/streaming display OFF");
		auto *offline_status = find("console-obs-status");
		check(offline_status && lv_color_eq(lv_obj_get_style_bg_color_filtered(offline_status, LV_PART_MAIN),
		    lv_color_hex(0xa4343c)), "disconnection changes the OBS status background to dark red");
		check(lv_obj_has_state(dock.project_->find("record-start"), LV_STATE_DISABLED),
		    "offline controls disabled");
		capture("record-offline");
		const auto extension = dock.widgets_.find("audio:meter");
		if(check(extension != nullptr, "independent meter extension registered"))
		{
			auto *preview = lv_obj_create(lv_screen_active());
			lv_obj_set_size(preview, 800, 480);
			lv_obj_set_pos(preview, 0, 0);
			lv_obj_set_style_bg_color(preview, lv_color_hex(0x131e29), 0);
			lv_obj_set_style_pad_all(preview, 8, 0);
			lv_obj_set_style_border_width(preview, 0, 0);
			lvgl_cbor::WidgetStorage storage;
			lvgl_cbor::WidgetContext context{nullptr, 0, storage, 4096, true};
			auto method = [&](lv_obj_t *widget, uint16_t opcode, lvgl_cbor::DataValue::Array args) {
					const auto bytes = lvgl_cbor::encode_data_value(args);
					CborParser parser;
					CborValue array, cursor;
					if(cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &array) != CborNoError) return false;

					cursor = array;
					if(opcode != 256 && cbor_value_enter_container(&array, &cursor) != CborNoError) return false;

					return extension->execute(widget, opcode, cursor, context);
				};
			for(int variant = 0; variant < 3; ++variant)
			{
				auto *widget = extension->create(preview);
				lv_obj_set_pos(widget, variant == 0 ? 12 : 12 + (variant - 1) * 220, variant == 0 ? 8 : 100);
				lv_obj_set_size(widget, variant == 0 ? 740 : 180, variant == 0 ? 60 : 330);
				check(method(widget, 257, {variant == 0 ? 0 : 1}) && method(widget, 258, {variant != 2}),
				    "horizontal/vertical and optional scale accepted");
				check(method(widget, 256, {1, 2, -2500, -600, -300, -2800, -1200, -900}), "meter sample accepted");
				extension->activate(widget, true);
			}
			auto *scale = extension->create(preview);
			lv_obj_set_pos(scale, 470, 110);
			lv_obj_set_size(scale, 280, 72);
			check(method(scale, 268, {false}) && method(scale, 261,
			    {lvgl_cbor::DataValue(lvgl_cbor::DataValue::Array{-60, -20, 0})}) &&
			    method(scale, 262, {lvgl_cbor::DataValue(lvgl_cbor::DataValue::Array{-60, -6, 0})}),
			    "explicit tick and number subsets configure a scale-only component");
			AudioMeterWidgetSnapshot configured;
			check(audio_meter_widget_snapshot(scale, configured) && !configured.bars_visible &&
			    configured.tick_count == 3 && configured.number_count == 3 && configured.numbers_mode == 1 &&
			    configured.bitmap_scale == 1, "scale-only defaults to independent 1x bitmap glyphs");
			check(!method(scale, 261, {lvgl_cbor::DataValue(lvgl_cbor::DataValue::Array{-60, 1, 0})}) &&
			    !method(scale, 264, {4}), "invalid tick position and bitmap scale rejected");
			check(audio_meter_widget_snapshot(scale, configured) && configured.tick_count == 3 &&
			    configured.bitmap_scale == 1, "invalid scale setters preserve the previous configuration");
			check(method(scale, 264, {2}) && audio_meter_widget_snapshot(scale, configured) &&
			    configured.bitmap_scale == 2,
			    "bitmap scale remains explicitly adjustable independently of panel fonts");
			check(method(scale, 258, {false}) && audio_meter_widget_snapshot(scale, configured) &&
			    !configured.labels && configured.tick_count == 3, "number visibility does not hide selected ticks");
			check(method(scale, 258, {true}) && method(scale, 261,
			    {lvgl_cbor::DataValue(lvgl_cbor::DataValue::Array{})}),
			    "numbers and ticks can be selected independently");
			auto pixels = [&](lv_obj_t *widget) {
					lv_obj_update_layout(widget);
					std::vector<uint8_t> result;
					auto *image = lv_snapshot_take(widget, LV_COLOR_FORMAT_XRGB8888);
					if(!image) return result;

					result.reserve(image->header.w * image->header.h * 3);
					for(unsigned y = 0; y < image->header.h; ++y)
						for(unsigned x = 0; x < image->header.w; ++x)
						{
							const auto *pixel = image->data + y * image->header.stride + x * 4;
							result.insert(result.end(), pixel, pixel + 3);
						}
					lv_draw_buf_destroy(image);
					return result;
				};
			const auto bitmap = pixels(scale);
			lv_font_t missing_font{};
			missing_font.line_height = 64;
			missing_font.get_glyph_dsc = [](const lv_font_t *, lv_font_glyph_dsc_t *, uint32_t, uint32_t) {
					return false;
				};
			lv_obj_set_style_text_font(scale, &missing_font, LV_PART_MAIN);
			const auto without_panel_font = pixels(scale);
			check(!bitmap.empty() && bitmap == without_panel_font,
			    "bitmap number pixels are identical with an entirely missing panel font");
			method(scale, 260, {0});
			check(pixels(scale) != bitmap, "bitmap comparison contains visible numeric glyphs");
			method(scale, 260, {1});
			lv_obj_set_style_text_font(scale, LV_FONT_DEFAULT, LV_PART_MAIN);
			// Isolate redraw accounting from the other animated specimen meters.
			auto *previous_screen = lv_screen_active();
			auto *quiet_screen = lv_obj_create(nullptr);
			auto *quiet = extension->create(quiet_screen);
			lv_obj_set_pos(quiet, 20, 20);
			lv_obj_set_size(quiet, 640, 54);
			lv_screen_load(quiet_screen);
			method(quiet, 256, {1, 2, -10000, -10000, -10000, -10000, -10000, -10000});
			extension->activate(quiet, true);
			lv_obj_update_layout(quiet_screen);
			lv_refr_now(nullptr);
			AudioMeterWidgetSnapshot before, after;
			audio_meter_widget_snapshot(quiet, before);
			for(int sequence = 2; sequence <= 11; ++sequence)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(60));
				method(quiet, 256, {sequence, 2, -10000, -10000, -10000, -10000, -10000, -10000});
				lv_timer_handler();
				lv_refr_now(nullptr);
			}
			audio_meter_widget_snapshot(quiet, after);
			check(after.channels[0].valid && after.channels[1].valid &&
			    after.channels[0].sample_at - before.channels[0].sample_at >= 500 && after.draws == before.draws,
			    "new silent samples retain freshness past 500 ms without repeated redraws");
			method(quiet, 256, {12, 0, -10000, -10000, -10000, -10000, -10000, -10000});
			method(quiet, 256, {13, 2, -3000, -3000, -3000, -3000, -3000, -3000});
			lv_refr_now(nullptr);
			audio_meter_widget_snapshot(quiet, before);
			method(quiet, 256, {14, 2, -2999, -2999, -2999, -2999, -2999, -2999});
			lv_refr_now(nullptr);
			audio_meter_widget_snapshot(quiet, after);
			check(after.channels[0].peak_hold_db > before.channels[0].peak_hold_db && after.draws == before.draws,
			    "subpixel peak and hold changes update the model without repainting identical pixels");
			before = after;
			method(quiet, 256, {15, 2, -2000, -2000, -2000, -2000, -2000, -2000});
			lv_refr_now(nullptr);
			audio_meter_widget_snapshot(quiet, after);
			check(after.draws > before.draws, "visible meter position or color-zone changes request a redraw");
			before = after;
			method(quiet, 256, {16, 2, 0, 0, 0, 0, 0, 0});
			lv_refr_now(nullptr);
			audio_meter_widget_snapshot(quiet, after);
			check(after.channels[0].clipped && after.draws > before.draws,
			    "clipping state changes request a redraw");
			before = after;
			method(quiet, 256, {17, 1, 0, 0, 0, 0, 0, 0});
			lv_refr_now(nullptr);
			audio_meter_widget_snapshot(quiet, after);
			check(after.count == 1 && after.draws > before.draws, "channel-count changes redraw the channel geometry");
			before = after;
			std::this_thread::sleep_for(std::chrono::milliseconds(550));
			lv_timer_handler();
			lv_refr_now(nullptr);
			audio_meter_widget_snapshot(quiet, after);
			check(!after.channels[0].valid && after.draws > before.draws,
			    "missing samples still become visibly stale after the freshness deadline");
			lv_screen_load(previous_screen);
			lv_obj_delete(quiet_screen);
			capture("audio-meter-variants", preview);
			lv_obj_delete(preview);
		}

		const auto fader_extension = dock.widgets_.find("audio:fader");
		if(check(fader_extension != nullptr, "independent audio fader extension registered"))
		{
			auto *preview = lv_obj_create(lv_screen_active());
			lv_obj_set_size(preview, 800, 480);
			lv_obj_set_pos(preview, 0, 0);
			lv_obj_set_style_pad_all(preview, 8, 0);
			lv_obj_set_style_border_width(preview, 0, 0);
			lv_obj_set_style_bg_color(preview, lv_color_hex(0x131e29), 0);
			lvgl_cbor::WidgetStorage storage;
			lvgl_cbor::WidgetContext context{nullptr, 0, storage, 4096, true};
			auto method = [&](lv_obj_t *widget, uint16_t opcode, lvgl_cbor::DataValue::Array args) {
					const auto bytes = lvgl_cbor::encode_data_value(args);
					CborParser parser;
					CborValue array, cursor;
					if(cbor_parser_init(bytes.data(), bytes.size(), 0, &parser, &array) != CborNoError) return false;

					cursor = array;
					if(opcode != 259 && cbor_value_enter_container(&array, &cursor) != CborNoError) return false;

					return fader_extension->execute(widget, opcode, cursor, context);
				};
			auto *widget = fader_extension->create(preview);
			lv_obj_set_pos(widget, 30, 100);
			lv_obj_set_size(widget, 700, 8);
			const auto cold = lv_color_hex(0x348ae0), neutral = lv_color_hex(0xdce5ee), warm = lv_color_hex(0xf0a540);
			lv_obj_set_style_bg_color(widget, neutral, LV_PART_KNOB);
			lv_obj_set_style_bg_color(widget, cold, LV_PART_KNOB | LV_STATE_USER_1);
			lv_obj_set_style_bg_color(widget, warm, LV_PART_KNOB | LV_STATE_USER_2);
			lv_obj_set_style_line_color(widget, lv_color_hex(0xff33cc), LV_PART_SELECTED);
			lv_obj_set_style_line_width(widget, 2, LV_PART_SELECTED);
			lv_obj_set_style_line_opa(widget, LV_OPA_COVER, LV_PART_SELECTED);
			check(method(widget, 259, {-960, 260}) && method(widget, 261, {1}),
			    "fader accepts an atomic dB range spanning zero");
			lv_obj_update_layout(preview);
			AudioFaderWidgetSnapshot value;
			check(audio_fader_widget_snapshot(widget, value) && value.range.minimum_db == -96 &&
			    value.range.maximum_db == 26 && !value.vertical && value.zero_visible &&
			    value.zero_position > 0 && value.zero_position < 1000,
			    "positive gain range exposes an interior zero marker");
			check(method(widget, 257, {-600}) && method(widget, 258, {120}) &&
			    audio_fader_widget_snapshot(widget, value) && value.range.minimum_db == -60 &&
			    value.range.maximum_db == 12, "minimum and maximum dB setters work independently");
			check(method(widget, 257, {120}) && method(widget, 258, {-600}) &&
			    !method(widget, 259, {60, -600}),
			    "separate bound updates defer incomplete pairs; invalid atomic range rejected");
			check(audio_fader_widget_snapshot(widget, value) && value.range.minimum_db == -60 &&
			    value.range.maximum_db == 12, "incomplete and rejected range changes preserve the last valid pair");
			check(method(widget, 257, {200}) && method(widget, 258, {260}) &&
			    audio_fader_widget_snapshot(widget, value) && value.range.minimum_db == 20 &&
			    value.range.maximum_db == 26, "minimum-first bindings can cross the previous bounds");
			check(method(widget, 258, {-60}) && method(widget, 257, {-800}) &&
			    audio_fader_widget_snapshot(widget, value) && value.range.minimum_db == -80 &&
			    value.range.maximum_db == -6, "maximum-first bindings can cross the previous bounds");
			check(method(widget, 259, {-600, 120}), "restore signed fader range");
			check(method(widget, 260, {false}) && method(widget, 256, {0}) &&
			    audio_fader_widget_snapshot(widget, value) && !value.intent.silence && value.intent.db == -60,
			    "minimum can represent finite attenuation instead of silence");
			check(method(widget, 260, {true}) && method(widget, 256, {0}) &&
			    audio_fader_widget_snapshot(widget, value) && value.intent.silence,
			    "silence-at-minimum selects exact silence");
			const int zero = value.zero_position;
			method(widget, 256, {zero - 100});
			check(lv_obj_has_state(widget, LV_STATE_USER_1) && !lv_obj_has_state(widget, LV_STATE_USER_2) &&
			    lv_color_eq(lv_obj_get_style_bg_color_filtered(widget, LV_PART_KNOB), cold),
			    "negative gain resolves the theme cold knob style");
			method(widget, 256, {zero});
			check(!lv_obj_has_state(widget, LV_STATE_USER_1) && !lv_obj_has_state(widget, LV_STATE_USER_2) &&
			    lv_color_eq(lv_obj_get_style_bg_color_filtered(widget, LV_PART_KNOB), neutral),
			    "rounded zero position resolves the theme neutral knob style");
			method(widget, 256, {zero + 100});
			check(!lv_obj_has_state(widget, LV_STATE_USER_1) && lv_obj_has_state(widget, LV_STATE_USER_2) &&
			    lv_color_eq(lv_obj_get_style_bg_color_filtered(widget, LV_PART_KNOB), warm),
			    "positive gain resolves the theme warm knob style");
			lv_slider_set_value(widget, zero - 50, LV_ANIM_OFF);
			audio_fader_sync(widget);
			check(lv_obj_has_state(widget, LV_STATE_USER_1), "direct native slider update synchronizes gain styling");
			check(audio_fader_widget_snapshot(widget, value) && value.zero_coordinate > value.axis.x1 &&
			    value.zero_coordinate < value.axis.x2, "zero marker uses the visible horizontal fader axis");
			lv_obj_set_size(widget, 8, 260);
			lv_obj_set_pos(widget, 350, 80);
			method(widget, 261, {2});
			lv_obj_update_layout(preview);
			check(audio_fader_widget_snapshot(widget,
			    value) && value.vertical && value.zero_coordinate > value.axis.y1 &&
			    value.zero_coordinate < value.axis.y2, "zero marker follows vertical fader orientation");
			check(method(widget, 258, {0}) && audio_fader_widget_snapshot(widget, value) && value.zero_visible &&
			    value.zero_position == 1000, "zero marker reaches the upper endpoint of attenuation-only range");
			check(method(widget, 258, {-60}) && audio_fader_widget_snapshot(widget, value) && !value.zero_visible,
			    "strictly negative range hides the zero marker");
			capture("audio-fader-range", preview);
			lv_obj_delete(preview);
		}

		// Exercise the actual binding owner and CBOR dispatch, independently of
		// the OBS adapter and the direct native-method checks above.
		{
			using A = lvgl_cbor::DataValue::Array;
			using O = lvgl_cbor::DataValue::Object;
			lvgl_cbor::DataRegistry data;
			std::string error;
			const auto db = lvgl_cbor::DataSchema::integer(-1000, 260);
			const bool sources = data.add_source({"fixture.minimum", db}, error) &&
			    data.add_source({"fixture.maximum", db}, error) &&
			    data.add_source({"fixture.range", lvgl_cbor::DataSchema::array(db, 2, 2)}, error);
			check(sources && data.publish("fixture.minimum", -960, error) &&
			    data.publish("fixture.maximum", 0, error) &&
			    data.publish("fixture.range", A{-960, 0}, error), "fader binding fixture sources registered");
			data.flush();
			auto binding = [](const char *source, int method) {
					return O{{"node", "bound-fader"}, {"method", method},
					{"value", O{{"source", source}, {"path", A{}}}}};
				};
			const auto packet = lvgl_cbor::encode_data_value(O{
				{"v", 3}, {"kind", "screen"}, {"id", "fader-bindings"},
				{"abi", lvgl_cbor::screen_contract_sha256}, {"style_abi", lvgl_cbor::contract_sha256},
				{"name", "Fader binding fixture"}, {"size", A{800, 480}}, {"theme", false}, {"styles", A{}},
				{"root", A{0, 0, A{A{1, "binding-root"}, A{0, A{257, "audio-fader-1"},
									                       A{A{1, "bound-fader"}, A{259, A{-960, 0}}, A{256, 1000}}}}}},
				{"bindings_version", 1}, {"bindings", A{binding("fixture.minimum", 257),
											            binding("fixture.maximum", 258),
											            binding("fixture.range", 259)}}, {"events", A{}}});
			auto *preview = lv_obj_create(lv_screen_active());
			{
				lvgl_cbor::ScreenRuntime runtime(nullptr, 0, {}, nullptr,
				    lvgl_cbor::ScreenStyleRetention::Release, &dock.widgets_, &data);
				lvgl_cbor::ScreenReply reply;
				if(check(runtime.mount(packet.data(), packet.size(), preview, reply),
				    "native fader mounts through the real CBOR binding engine"))
				{
					data.flush();
					auto *widget = runtime.find("bound-fader");
					auto publish = [&](const char *source, lvgl_cbor::DataValue value) {
							const bool accepted = data.publish(source, std::move(value), error);
							data.flush();
							return accepted;
						};
					auto range_is = [&](double minimum, double maximum) {
							const auto range = audio_fader_range(widget);
							return widget && range.minimum_db == minimum && range.maximum_db == maximum;
						};
					check(range_is(-96, 0), "bound range initial snapshot reaches the fader");
					check(publish("fixture.minimum", 200) && range_is(-96, 0),
					    "real minimum binding defers a temporarily crossed range");
					check(publish("fixture.maximum", 260) && range_is(20, 26),
					    "real maximum binding completes the pending positive range");
					check(publish("fixture.maximum", -60) && range_is(20, 26) &&
					    publish("fixture.minimum", -800) && range_is(-80, -6),
					    "real bindings also accept maximum-first range changes");
					check(publish("fixture.range", A{-600, 120}) && range_is(-60, 12),
					    "real array source binds an atomic native range tuple");
					check(publish("fixture.range", A{120, -600}) && range_is(-60, 12),
					    "invalid bound tuple preserves the last valid fader range");
				}
			}
			lv_obj_delete(preview);
		}

		// Exercise the production startup branch used on the board: an OBS
		// controller is configured before Dock::begin, even while it is offline.
		// Earlier checks attached their controller only after startup completed.
		{
			lvgl_cbor::ProjectBundle bundle;
			std::string error;
			if(check(dock.base_->read(bundle, error, lvgl_cbor::ProjectLimits{max_project_bytes}),
			    "startup regression reads the current canonical CBOR project"))
			{
				check(bundle.entry == "console" && std::none_of(bundle.screens.begin(), bundle.screens.end(),
				    [](const auto &screen) {
					return screen.name == "record";
				}),
				    "canonical project enters Studio and has no legacy Record screen");
				const auto bytes = lvgl_cbor::encode_project(bundle);
				ObsSettings settings;
				settings.address = "192.0.2.1";
				ObsController startup_obs(settings);
				auto *previous_screen = lv_screen_active();
				{
					Dock startup("fixture-token", &startup_obs);
					if(check(startup.begin(bytes.data(), bytes.size(), error),
					    "production Dock starts with a configured offline OBS controller"))
					{
						startup.poll();
						lv_obj_update_layout(startup.project_->root());
						const auto status = startup.project_->status();
						auto *sign = startup.project_->find("console-record");
						auto *start = startup.project_->find("record-start");
						auto *connection = startup.project_->find("console-obs-status");
						const auto *online = startup.data_.read("obs.controls", {std::string("obs_online")});
						const auto *record = startup.data_.read("obs.session", {std::string("record")});
						check(status.displayed_screen == "console" && startup.project_->root() &&
						    lv_screen_active() == startup.project_->root(),
						    "configured-OBS startup mounts and activates canonical Studio entry");
						check(online && *online == lvgl_cbor::DataValue(false) && record &&
						    *record == lvgl_cbor::DataValue("UNKNOWN") && sign &&
						    std::string(lv_label_get_text(sign)) == "OFF" &&
						    !lv_obj_has_state(sign, LV_STATE_USER_1) && start &&
						    lv_obj_has_state(start, LV_STATE_DISABLED) && connection &&
						    lv_color_eq(lv_obj_get_style_bg_color_filtered(connection, LV_PART_MAIN),
						    lv_color_hex(0xa4343c)),
						    "configured-OBS startup confirms Offline without a stale recording indication");
						using O = lvgl_cbor::DataValue::Object;
						using A = lvgl_cbor::DataValue::Array;
						const std::string title = "Длительная проверка уведомлений и профилей";
						const O notification{{"id", "opaque-1"}, {"title", title}, {"state", "ready"},
							{"source", "codex"}, {"model", "gpt-6.2-astra"}, {"reasoningEffort", "xhigh"}};
						const O another{{"id", "opaque-2"}, {"title", title}, {"state", "attention"},
							{"source", "antigravity"}, {"model", "gpt-6.2-sol"}, {"reasoningEffort", "medium"}};
						const O busy{{"id", "opaque-3"}, {"title", "Сборка"}, {"state", "working"},
							{"source", "claude"}, {"model", ""}, {"reasoningEffort", ""}};
						const O seen{{"id", "opaque-4"}, {"title", "Предыдущая проверка"}, {"state", "read"},
							{"source", "antigravity"}, {"model", ""}, {"reasoningEffort", ""}};
						PanelExchange peer;
						if(!check(startup.prepare(peer.session).commit(peer), "in-memory WebSocket peer admitted"))
							return 1;

						++startup.generation_;
						auto request = [&](int op, O payload) {
								const auto wire = lvgl_cbor::encode_data_value(A{1, op, std::move(payload)});
								startup.receive(peer.client(), wire.data(), wire.size(), true);
								startup.poll();
								startup.poll();
							};
						auto tap = [&](const char *id) {
								auto *button = startup.project_->find(id);
								if(check(button && lv_obj_is_visible(button) && !lv_obj_has_state(button,
								    LV_STATE_DISABLED), id))
									lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);

								startup.poll();
							};
						request(12, {{"request", 1}});
						const auto epoch = startup.panel_epoch_;
						request(14, {{"request", 2}, {"profile", "studio"}, {"generation", epoch},
								{"channel", "notifications"}, {"offset", 0}, {"total", 3},
								{"value", A{notification, another, busy}}});
						check(startup.project_->status().displayed_screen == "console" &&
						    !startup.project_->find("chat-open0"),
						    "new notifications never navigate away from the OBS console");
						request(13, {{"request", 4}, {"profile", "desk"}, {"generation", epoch}});
						const auto desk_epoch = startup.panel_epoch_;
						check(startup.panel_profile_ == "desk" && desk_epoch == epoch + 1 &&
						    startup.notifications_.empty(),
						    "remote selection opens Chats and invalidates former profile data");
						auto write_part = [&](int request_id, int offset, int total, A rows) {
								request(14, {{"request", request_id}, {"profile", "desk"}, {"generation", desk_epoch},
										{"channel", "notifications"}, {"offset", offset}, {"total", total},
										{"value", std::move(rows)}});
							};
						auto write_rows = [&](int request_id, A rows) {
								const auto count = static_cast<int>(rows.size());
								write_part(request_id, 0, count, std::move(rows));
							};
						write_rows(11, {notification, another, seen, busy});
						check(startup.notifications_.size() == 4 && startup.notifications_.working() == 1 &&
						    startup.data_.read("panel.rows", {size_t{0}, std::string{"id"}}) &&
						    *startup.data_.read("panel.rows",
						    {size_t{0}, std::string{"id"}}) == lvgl_cbor::DataValue("opaque-1") &&
						    startup.data_.read("panel.rows", {size_t{3}, std::string{"id"}}) &&
						    *startup.data_.read("panel.rows",
						    {size_t{3}, std::string{"id"}}) == lvgl_cbor::DataValue("opaque-3"),
						    "NaSeqMen snapshot preserves Working chats in the list with stable IDs");
						lv_obj_update_layout(startup.project_->root());
						auto *ready_icon = startup.project_->find("chat-source0");
						auto *attention_icon = startup.project_->find("chat-source1");
						auto *read_icon = startup.project_->find("chat-source2");
						auto *working_row_icon = startup.project_->find("chat-source3");
						auto *working_icon = startup.project_->find("chat-busy0");
						check(ready_icon && attention_icon && read_icon && working_row_icon && working_icon &&
						    lv_obj_is_visible(ready_icon) && lv_obj_is_visible(working_row_icon) &&
						    lv_obj_is_visible(working_icon) &&
						    lv_image_get_src(ready_icon) != lv_image_get_src(attention_icon) &&
						    lv_image_get_src(attention_icon) == lv_image_get_src(read_icon) &&
						    lv_image_get_src(working_icon) == lv_image_get_src(working_row_icon) &&
						    lv_image_get_src(working_icon) != lv_image_get_src(ready_icon) &&
						    lv_image_get_src(working_icon) != lv_image_get_src(attention_icon) &&
						    lv_color_eq(lv_obj_get_style_image_recolor_filtered(ready_icon, LV_PART_MAIN),
						    lv_color_hex(0x32d17b)) &&
						    lv_color_eq(lv_obj_get_style_image_recolor_filtered(attention_icon, LV_PART_MAIN),
						    lv_color_hex(0xffc15f)) &&
						    lv_color_eq(lv_obj_get_style_image_recolor_filtered(read_icon, LV_PART_MAIN),
						    lv_color_hex(0xa8b7c6)) &&
						    lv_color_eq(lv_obj_get_style_image_recolor_filtered(working_row_icon, LV_PART_MAIN),
						    lv_color_hex(0x73c3f4)) &&
						    lv_color_eq(lv_obj_get_style_image_recolor_filtered(working_icon, LV_PART_MAIN),
						    lv_color_hex(0x73c3f4)),
						    "source icons distinguish three providers and show all four chat states");
						capture("desk-notifications", startup.project_->root());
						auto theme_reply = [&](int request_id, const char *scheme, bool ok) {
								if(peer.session->frames.empty()) return false;

								const auto *reply = std::get_if<A>(&peer.session->frames.back().value);
								if(!reply || reply->size() != 3 || (*reply)[1] != lvgl_cbor::DataValue(15))
									return false;

								const auto *state = std::get_if<O>(&(*reply)[2].value);
								return state && state->at("request") == lvgl_cbor::DataValue(request_id) &&
								       state->at("theme") == lvgl_cbor::DataValue(scheme) &&
								       state->at("revision") == lvgl_cbor::DataValue(2) &&
								       state->at("ok") == lvgl_cbor::DataValue(ok) &&
								       state->at("profile") == lvgl_cbor::DataValue("desk") &&
								       state->at("generation") == lvgl_cbor::DataValue(desk_epoch);
							};
						const auto *desk_screen = startup.project_->root();
						auto *focus_tab = startup.project_->find("desk-tab-obs");
						if(focus_tab) lv_obj_add_state(focus_tab, LV_STATE_FOCUS_KEY);

						struct ThemeProof
						{
							const char *name;
							uint32_t canvas, chat_ready, chat_working, chat_attention, chat_read, chat_working_row,
							    focus;
						};
						const ThemeProof schemes[] = {
							{"light", 0xf5f7fa, 0x0b7334, 0x155b8d, 0x965000, 0x536679, 0xdcecf9, 0x235a91},
							{"cream", 0xfdfbf7, 0x116c35, 0x205b84, 0x934a00, 0x675a4b, 0xdfeaf5, 0x87520e},
							{"emerald", 0x0f1714, 0x3ad77c, 0x78c2f1, 0xffc16b, 0xafc7bb, 0x1b3446, 0x53c98e},
							{"dark", 0x131e29, 0x32d17b, 0x73c3f4, 0xffc15f, 0xa8b7c6, 0x1d354c, 0xa6cce9}
						};
						const auto contrast = [](lv_color_t foreground, lv_color_t background) {
								const auto luminance = [](lv_color_t color) {
										const uint16_t bits = lv_color_to_u16(color);
										const auto linear = [](double channel) {
												return channel <=
												       0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055,
												           2.4);
											};
										return 0.2126 * linear((bits >> 11) / 31.) +
										       0.7152 * linear(((bits >>
										           5) & 63) / 63.) + 0.0722 * linear((bits & 31) / 31.);
									};
								const auto first = luminance(foreground), second = luminance(background);
								return (std::max(first, second) + 0.05) / (std::min(first, second) + 0.05);
							};
						int theme_request = 20;
						for(const auto &scheme : schemes)
						{
							request(17, {{"request", theme_request}, {"theme", scheme.name}});
							lv_obj_update_layout(lv_screen_active());
							check(theme_reply(theme_request++, scheme.name, true) &&
							    desk_screen == startup.project_->root() && startup.notifications_.size() == 4 &&
							    lv_color_eq(lv_obj_get_style_bg_color_filtered(desk_screen, LV_PART_MAIN),
							    lv_color_hex(scheme.canvas)),
							    (std::string("theme reply and same live screen: ") + scheme.name).c_str());
							auto icon_color = [](lv_obj_t *icon, uint32_t expected) {
									return icon && lv_color_eq(lv_obj_get_style_image_recolor_filtered(icon,
									           LV_PART_MAIN),
									           lv_color_hex(expected));
								};
							check(icon_color(ready_icon, scheme.chat_ready) &&
							    icon_color(working_icon, scheme.chat_working) &&
							    icon_color(working_row_icon, scheme.chat_working) &&
							    icon_color(attention_icon, scheme.chat_attention) &&
							    icon_color(read_icon, scheme.chat_read),
							    (std::string("theme role colors: ") + scheme.name).c_str());
							check(focus_tab && lv_obj_get_style_outline_width(focus_tab, LV_PART_MAIN) == 2 &&
							    lv_color_eq(lv_obj_get_style_outline_color_filtered(focus_tab, LV_PART_MAIN),
							    lv_color_hex(scheme.focus)),
							    (std::string("theme keyboard focus: ") + scheme.name).c_str());
							auto node = [&](const char *id) {
									return startup.project_->find(id);
								};
							auto *fresh = node("chat-open0");
							auto *question = node("chat-attention-mark1");
							auto *working_row = node("chat-open3");
							auto *working_mark = node("chat-attention-mark3");
							const auto area = [&](const char *id) {
									lv_area_t result{};
									lv_obj_get_coords(node(id), &result);
									return result;
								};
							lv_area_t row0_content{};
							lv_obj_get_content_coords(fresh, &row0_content);
							const auto age0_area = area("chat-age0");
							check(lv_area_get_height(&row0_content) <= 32 && lv_obj_get_height(fresh) == 32 &&
							    lv_obj_get_style_border_width(fresh, LV_PART_MAIN) == 3 &&
							    lv_obj_get_style_image_opa(question, LV_PART_MAIN) == LV_OPA_COVER &&
							    lv_obj_get_style_image_opa(working_mark, LV_PART_MAIN) == LV_OPA_COVER &&
							    lv_image_get_src(question) != lv_image_get_src(working_mark) &&
							    icon_color(working_mark, scheme.chat_working) &&
							    lv_color_eq(lv_obj_get_style_bg_color_filtered(working_row, LV_PART_MAIN),
							    lv_color_hex(scheme.chat_working_row)) &&
							    lv_obj_get_style_image_opa(node("chat-attention-mark0"),
							    LV_PART_MAIN) == LV_OPA_TRANSP &&
							    lv_obj_get_style_image_opa(node("chat-attention-mark2"),
							    LV_PART_MAIN) == LV_OPA_TRANSP &&
							    lv_obj_get_style_border_width(node("chat-open1"), LV_PART_MAIN) == 0 &&
							    lv_obj_get_style_border_width(working_row, LV_PART_MAIN) == 0 &&
							    !node("chat-state0") &&
							    area("chat-title0").x1 == area("chat-title1").x1 &&
							    area("chat-title1").x1 == area("chat-title2").x1 &&
							    area("chat-title2").x1 == area("chat-title3").x1 &&
							    area("chat-source0").x1 == area("chat-source1").x1 &&
							    age0_area.x2 == row0_content.x2,
							    (std::string("compact status shapes, alignments and no state labels: ") +
							    scheme.name).c_str());
							auto *meta0 = node("chat-meta0");
							auto *meta1 = node("chat-meta1");
							auto *meta2 = node("chat-meta2");
							auto *age0 = node("chat-age0");
							const auto title_area = area("chat-title0");
							const auto meta_area = area("chat-meta0");
							check(std::string(lv_label_get_text(meta0)) == "gpt-6.2-astra xhigh" &&
							    std::string(lv_label_get_text(meta1)) == "gpt-6.2-sol medium" &&
							    !*lv_label_get_text(meta2) && !*lv_label_get_text(age0) &&
							    title_area.x2 <= meta_area.x1 && meta_area.x2 <= age0_area.x1 &&
							    lv_obj_get_style_text_font(meta0, LV_PART_MAIN) == &obs_font_14 &&
							    lv_obj_get_style_text_font(age0, LV_PART_MAIN) == &obs_font_14,
							    (std::string("compact metadata sits in a single row before right age: ") +
							    scheme.name).c_str());
							lv_area_t full_title{}, age2_area{};
							lv_obj_get_coords(node("chat-title2"), &full_title);
							lv_obj_get_coords(node("chat-age2"), &age2_area);
							check(lv_area_get_width(&meta_area) > 100 &&
							    lv_obj_get_width(meta2) == 0 &&
							    full_title.x1 == title_area.x1 &&
							    full_title.x2 > meta_area.x1 &&
							    full_title.x2 < age2_area.x1,
							    (std::string("empty metadata collapses and returns width to the title: ") +
							    scheme.name).c_str());
							double worst_text = 100, worst_mark = 100;
							for(int index = 0; index < 4; ++index)
							{
								const auto suffix = std::to_string(index);
								auto *row = node(("chat-open" + suffix).c_str());
								auto *title = node(("chat-title" + suffix).c_str());
								auto *meta_lbl = node(("chat-meta" + suffix).c_str());
								auto *age_lbl = node(("chat-age" + suffix).c_str());
								for(bool pressed : {false, true})
								{
									lv_obj_set_state(row, LV_STATE_PRESSED, pressed);
									const auto background = lv_obj_get_style_bg_color_filtered(row, LV_PART_MAIN);
									worst_text = std::min(worst_text,
									        contrast(lv_obj_get_style_text_color_filtered(title, LV_PART_MAIN),
									        background));
									worst_text = std::min(worst_text,
									        contrast(lv_obj_get_style_text_color_filtered(meta_lbl, LV_PART_MAIN),
									        background));
									worst_text = std::min(worst_text,
									        contrast(lv_obj_get_style_text_color_filtered(age_lbl, LV_PART_MAIN),
									        background));
									const auto accent = index == 0 ? lv_obj_get_style_border_color_filtered(fresh,
									        LV_PART_MAIN) :
									    index == 1 ? lv_obj_get_style_image_recolor_filtered(question, LV_PART_MAIN) :
									    index == 2 ? lv_obj_get_style_image_recolor_filtered(read_icon, LV_PART_MAIN) :
									    lv_obj_get_style_image_recolor_filtered(working_mark, LV_PART_MAIN);
									worst_mark = std::min(worst_mark, contrast(accent, background));
								}
								lv_obj_remove_state(row, LV_STATE_PRESSED);
							}
							worst_mark = std::min(worst_mark,
							        contrast(lv_color_hex(scheme.chat_working), lv_color_hex(scheme.canvas)));
							std::printf("RGB565 %s: text %.2f:1, status marks %.2f:1\n", scheme.name, worst_text,
							    worst_mark);
							check(worst_text >= 4.5 && worst_mark >= 3.,
							    "RGB565 chat contrast across all four states and pressed backgrounds");
							capture((std::string("theme-") + scheme.name).c_str(), startup.project_->root());
						}
						if(focus_tab) lv_obj_remove_state(focus_tab, LV_STATE_FOCUS_KEY);

						request(17, {{"request", 24}, {"theme", "unknown"}});
						check(theme_reply(24, "dark", false),
						    "unknown theme returns the active scheme without changing it");
						request(12, {{"request", 25}});
						check(theme_reply(25, "dark", true), "READ reports the active color scheme");
						auto *button = startup.project_->find("chat-open0");
						if(check(button && lv_obj_is_visible(button), "chat opens directly on full Desk screen"))
						{
							lv_area_t area{};
							lv_obj_get_coords(button, &area);
							lv_indev_data_t input{};
							input.point.x = (area.x1 + area.x2) / 2;
							input.point.y = (area.y1 + area.y2) / 2;
							auto *pointer = lv_indev_create();
							lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
							lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
							lv_indev_set_user_data(pointer, &input);
							lv_indev_set_read_cb(pointer, [](lv_indev_t *device, lv_indev_data_t *data) {
								*data = *static_cast<lv_indev_data_t *>(lv_indev_get_user_data(device));
							});
							auto press = [&](lv_indev_state_t state) {
									input.state = state;
									lv_indev_read(pointer);
								};
							press(LV_INDEV_STATE_PRESSED);
							write_rows(8, {another, notification, busy});
							const auto *visible_id = startup.data_.read("panel.rows", {size_t{0}, std::string{"id"}});
							check(visible_id && *visible_id == lvgl_cbor::DataValue("opaque-1") &&
							    startup.pending_notifications_ &&
							    std::string_view((*startup.pending_notifications_)[0].id) == "opaque-2",
							    "pressed row retains its visible identity while new snapshot reorders");
							press(LV_INDEV_STATE_RELEASED);
							startup.poll();
							const auto event = [&](const char *channel, const char *value) {
									return lvgl_cbor::DataValue(A{1, 16,
												                  O{{"profile", "desk"}, {"generation", desk_epoch},
																	  {"channel", channel}, {"value", value}}});
								};
							check(!peer.session->frames.empty() && peer.session->frames.back() == event("open",
							    "opaque-1"),
							    "release sends the original opaque chat ID over WebSocket");
							const auto *remaining = startup.data_.read("panel.state", {std::string("ready")});
							check(remaining && *remaining == lvgl_cbor::DataValue(2),
							    "the open request retains unread status until the host acknowledges it");
							press(LV_INDEV_STATE_PRESSED);
							write_rows(9, {notification, busy});
							const auto count = peer.session->frames.size();
							press(LV_INDEV_STATE_RELEASED);
							startup.poll();
							check(peer.session->frames.size() == count, "removed chat cannot open the replacement row");
							lv_indev_delete(pointer);
							write_rows(12,
							    {O{{"id", "opaque-1"}, {"title", title}, {"state", "read"}, {"source", "codex"},
									 {"model", "gpt-6.2-astra"}, {"reasoningEffort", "xhigh"}},
							     busy});
							const auto *unread = startup.data_.read("panel.state", {std::string("ready")});
							const auto *available = startup.data_.read("panel.state", {std::string("available")});
							auto *marker = startup.project_->find("chat-source0");
							auto *hint = startup.project_->find("chat-tasks-hint");
							check(unread && *unread == lvgl_cbor::DataValue(0) && available &&
							    *available == lvgl_cbor::DataValue(2)
							    && marker && lv_obj_is_visible(marker) &&
							    lv_color_eq(lv_obj_get_style_image_recolor_filtered(marker, LV_PART_MAIN),
							    lv_color_hex(0xa8b7c6)) &&
							    hint && !lv_obj_is_visible(hint),
							    "host-confirmed read turns icon gray and keeps read and working chats");
							tap("chat-open0");
							check(!peer.session->frames.empty() && peer.session->frames.back() == event("open",
							    "opaque-1"),
							    "a read chat reopens by its stable ID");
							tap("chat-open1");
							check(!peer.session->frames.empty() && peer.session->frames.back() == event("open",
							    "opaque-3"),
							    "tapping a Working chat row opens it by its stable ID");
							tap("desk-tab-settings");
							lv_obj_update_layout(startup.project_->root());
							bool theme_choices_fit = true;
							lv_area_t previous_choice{0, 0, 0, 0};
							for(const char *name : {"light", "cream", "emerald", "dark"})
							{
								const auto id = std::string("details-theme-") + name;
								auto *choice = startup.project_->find(id.c_str());
								if(!choice || !lv_obj_is_visible(choice))
								{
									theme_choices_fit = false;
									break;
								}

								lv_area_t area{};
								lv_obj_get_coords(choice, &area);
								theme_choices_fit = theme_choices_fit && area.x1 > previous_choice.x2 &&
								    area.x2 < 800 && area.y1 >= 40 && area.y2 < 110 &&
								    lv_area_get_width(&area) >= 85;
								previous_choice = area;
							}

							check(theme_choices_fit,
							    "four separate theme choices fit on Settings");
							tap("settings-obs-enable");
							check(!startup.obs_enabled_ && !startup_obs.snapshot().ready &&
							    ObsUiFixture::queued(startup_obs) == 0,
							    "disabling direct OBS drops stale control state without sending a command");
							tap("settings-obs-enable");
							check(startup.obs_enabled_, "the local OBS switch can be enabled again");
							tap("details-theme-cream");
							check(theme_reply(0, "cream", true) &&
							    lv_obj_has_state(startup.project_->find("details-theme-cream"), LV_STATE_CHECKED),
							    "local theme setting reports applied cream to the host");
							capture("theme-local-settings", startup.project_->root());
							request(17, {{"request", 26}, {"theme", "dark"}});
							tap("settings-tab-info");
							tap("details-graph-version");
							check(!peer.session->frames.empty() && peer.session->frames.back() == event("trigger",
							    "obs.version"),
							    "graph-routed OBS action uses the panel event channel");
						}

						write_rows(3, {notification, notification});
						check(startup.notifications_.size() == 2,
						    "duplicate notification IDs preserve the previous snapshot");
						auto invalid = notification;
						invalid["source"] = "unknown";
						write_rows(15, {invalid});
						invalid.erase("source");
						write_rows(16, {invalid});
						check(startup.notifications_.size() == 2 && startup.notifications_[0].state == ChatState::Read,
						    "unknown and missing notification sources preserve the previous snapshot");
						request(13, {{"request", 13}, {"profile", "desk"}, {"generation", desk_epoch}});
						check(startup.project_->status().displayed_screen == "desk" &&
						    startup.panel_epoch_ == desk_epoch &&
						    startup.notifications_.size() == 2,
						    "remote reselect from Info returns to Chats and preserves read state");
						auto missing_model = notification;
						missing_model.erase("model");
						write_rows(61, {missing_model});
						check(theme_reply(61, "dark", false) && startup.notifications_.size() == 2,
						    "OP14 revision 2 rejects a missing model");
						auto invalid_effort = notification;
						invalid_effort["reasoningEffort"] = std::string(chat_effort_bytes + 1, 'x');
						write_rows(62, {invalid_effort});
						check(theme_reply(62, "dark", false) && startup.notifications_.size() == 2,
						    "OP14 revision 2 rejects overlong effort without replacing the list");
						auto bad_seven = notification;
						bad_seven["context"] = "esp32";
						write_rows(65, {bad_seven});
						check(theme_reply(65, "dark", false) && startup.notifications_.size() == 2,
						    "OP14 rejects partial 7-field details payload");
						auto bad_unknown = notification;
						bad_unknown["context"] = "esp32";
						bad_unknown["extra"] = "bad";
						write_rows(68, {bad_unknown});
						check(theme_reply(68, "dark", false) && startup.notifications_.size() == 2,
						    "OP14 rejects 8-field payload with unknown key");
						auto bad_context = notification;
						bad_context["context"] = std::string(chat_context_bytes + 1, 'c');
						bad_context["detail"] = "5m";
						write_rows(69, {bad_context});
						check(theme_reply(69, "dark", false) && startup.notifications_.size() == 2,
						    "OP14 rejects overlong context");
						auto bad_detail = notification;
						bad_detail["context"] = "esp32";
						bad_detail["detail"] = std::string(chat_detail_bytes + 1, 'd');
						write_rows(70, {bad_detail});
						check(theme_reply(70, "dark", false) && startup.notifications_.size() == 2,
						    "OP14 rejects overlong detail");

						const O detailed_working{{"id", "det-work"}, {"title", "Сборка прошивки"},
							{"state", "working"}, {"source", "codex"}, {"model", "gpt-6.3-astra"},
							{"reasoningEffort", "high"}, {"context", "Git.idea-box · master"},
							{"detail", "bg · #3060 · 14m"}};
						const O detailed_pinned{{"id", "det-pin"}, {"title", "ПЕРЕЕЗД!"},
							{"state", "read"}, {"source", "antigravity"}, {"model", ""},
							{"reasoningEffort", "plan"}, {"context", "Git.Fabrica_2024 · master"},
							{"detail", "\xE2\x98\x85 · stop · 5d"}};
						const O detailed_long_ctx{{"id", "det-long"}, {"title", "Длинный контекст"},
							{"state", "attention"}, {"source", "claude"}, {"model", "claude-4.6"},
							{"reasoningEffort", "high"},
							{"context", std::string(53, 'x') + " · feature"},
							{"detail", "bg · #3060 · now"}};
						write_rows(71, {detailed_working, detailed_pinned, detailed_long_ctx});
						lv_obj_update_layout(startup.project_->root());
						auto *row0 = startup.project_->find("chat-open0");
						auto *meta0 = startup.project_->find("chat-meta0");
						auto *meta1 = startup.project_->find("chat-meta1");
						auto *meta2 = startup.project_->find("chat-meta2");
						auto *age0 = startup.project_->find("chat-age0");
						auto *age1 = startup.project_->find("chat-age1");
						auto *age2 = startup.project_->find("chat-age2");
						auto *mode_btn = startup.project_->find("chat-mode-toggle");
						auto *title_count = startup.project_->find("chat-tasks-title");
						const auto *ext_flag = startup.data_.read("panel.state", {std::string("extended")});
						check(theme_reply(71, "dark", true) && startup.notifications_.size() == 3 &&
						    startup.notifications_.working() == 1 && row0 && meta0 && meta1 && meta2 &&
						    age0 && age1 && age2 && mode_btn && title_count && ext_flag &&
						    *ext_flag == lvgl_cbor::DataValue(false) &&
						    !lv_obj_has_state(mode_btn, LV_STATE_CHECKED) &&
						    lv_obj_get_height(row0) == 32 &&
						    std::string(lv_label_get_text(title_count)) == "Чаты 3" &&
						    std::string(lv_label_get_text(meta0)) == "Git.idea-box · gpt-6.3-astra high" &&
						    std::string(lv_label_get_text(meta1)) == "Git.Fabrica_2024 · plan" &&
						    std::string(lv_label_get_text(meta2)).find("... · claude-4.6 high") !=
						    std::string::npos &&
						    std::string(lv_label_get_text(age0)) == "14m" &&
						    std::string(lv_label_get_text(age1)) == "5d" &&
						    std::string(lv_label_get_text(age2)) == "now",
						    "compact mode separates project without branch, model/effort, and right age without #NNN");
						capture("desk-compact-details", startup.project_->root());
						lv_area_t title0_area{}, meta0_area{}, age0_area{};
						lv_obj_get_coords(startup.project_->find("chat-title0"), &title0_area);
						lv_obj_get_coords(meta0, &meta0_area);
						lv_obj_get_coords(age0, &age0_area);
						check(title0_area.x2 <= meta0_area.x1 && meta0_area.x2 <= age0_area.x1 &&
						    meta0_area.y1 >= title0_area.y1 && age0_area.y1 >= title0_area.y1,
						    "compact title, meta and age align in one horizontal row");

						tap("chat-mode-toggle");
						lv_obj_update_layout(startup.project_->root());
						ext_flag = startup.data_.read("panel.state", {std::string("extended")});
						check(ext_flag && *ext_flag == lvgl_cbor::DataValue(true) &&
						    lv_obj_has_state(mode_btn, LV_STATE_CHECKED) &&
						    lv_obj_get_height(row0) == 46 &&
						    std::string(lv_label_get_text(meta0)) ==
						    "Git.idea-box · master · bg · gpt-6.3-astra high" &&
						    std::string(lv_label_get_text(meta1)) == "Git.Fabrica_2024 · master · * · stop · plan" &&
						    std::string(lv_label_get_text(meta2)).find("... · bg · claude-4.6 high") !=
						    std::string::npos &&
						    std::string(lv_label_get_text(meta0)).find("#3060") == std::string::npos &&
						    std::string(lv_label_get_text(age0)) == "14m" &&
						    std::string(lv_label_get_text(age1)) == "5d" &&
						    std::string(lv_label_get_text(age2)) == "now",
						    "extended mode toggle shows full context, star/bg/stop flags, and suppresses #NNN");
						lv_obj_get_coords(startup.project_->find("chat-title0"), &title0_area);
						lv_obj_get_coords(meta0, &meta0_area);
						lv_obj_get_coords(age0, &age0_area);
						check(title0_area.x2 <= age0_area.x1 && age0_area.y2 <= title0_area.y2 + 2 &&
						    meta0_area.y1 >= title0_area.y2,
						    "extended mode places age on track 0 and full details on track 1");
						capture("desk-extended-details", startup.project_->root());

						tap("chat-mode-toggle");
						lv_obj_update_layout(startup.project_->root());
						ext_flag = startup.data_.read("panel.state", {std::string("extended")});
						check(ext_flag && *ext_flag == lvgl_cbor::DataValue(false) &&
						    !lv_obj_has_state(mode_btn, LV_STATE_CHECKED) &&
						    lv_obj_get_height(row0) == 32 &&
						    std::string(lv_label_get_text(meta0)) == "Git.idea-box · gpt-6.3-astra high",
						    "toggling mode button again restores compact 32px layout");

						A longest;
						for(size_t index = 0; index < chat_chunk_rows; ++index)
						{
							auto row = notification;
							row["id"] = std::string(chat_text_bytes - 1, 'i') + static_cast<char>('0' + index);
							row["title"] = std::string(chat_text_bytes, 't');
							row["model"] = std::string(chat_model_bytes, 'm');
							row["reasoningEffort"] = std::string(chat_effort_bytes, 'e');
							row["context"] = std::string(chat_context_bytes, 'c');
							row["detail"] = std::string(chat_detail_bytes, 'd');
							longest.emplace_back(std::move(row));
						}
						write_rows(63, longest);
						check(theme_reply(63, "dark", true) && startup.notifications_.size() == chat_chunk_rows,
						    "a complete worst-case 8-field OP14 batch fits the revision 2 frame budget");
						write_rows(64, {seen});
						A long_list;
						for(int index = 0; index < 37; ++index)
						{
							const auto suffix = std::to_string(index);
							long_list.emplace_back(O{{"id", "chat-" + suffix}, {"title", "Чат " + suffix},
									{"state", index < 14 ? "ready" : index < 35 ? "read" : "working"},
									{"source", index % 2 ? "codex" : "antigravity"},
									{"model", index % 2 ? "gpt-6.2-sol" : "gpt-6.1-terra"},
									{"reasoningEffort", index % 2 ? "xhigh" : "medium"}});
						}

						auto part = [&](int begin, int end) {
								return A(long_list.begin() + begin, long_list.begin() + end);
							};
						write_part(40, 0, 37, part(0, 10));
						check(theme_reply(40, "dark", true) && startup.notifications_.size() == 1 &&
						    startup.notification_draft_.size() == 10,
						    "first fragment confirms receipt and leaves the previous list intact");
						write_part(41, 11, 37, part(11, 17));
						check(theme_reply(41, "dark", false) && startup.notifications_.size() == 1 &&
						    startup.notification_draft_.empty(), "out-of-sequence fragment discards only the draft");
						write_part(42, 0, 37, part(0, 10));
						write_part(43, 10, 37, part(0, 1));
						check(theme_reply(43, "dark", false) && startup.notifications_.size() == 1,
						    "same ID in different fragments rejects the entire new snapshot");
						write_part(44, 0, 37, part(0, 10));
						write_part(45, 10, 37, part(10, 20));
						write_part(46, 20, 37, part(20, 30));
						check(theme_reply(46, "dark", true) && startup.notifications_.size() == 1,
						    "three accepted chunks still do not expose partial state");
						write_part(47, 30, 37, part(30, 37));
						const auto *global_ready = startup.data_.read("panel.state", {std::string("ready")});
						check(theme_reply(47, "dark", true) && startup.notifications_.size() == 37 &&
						    startup.notifications_.working() == 2 && global_ready &&
						    *global_ready == lvgl_cbor::DataValue(14),
						    "final fragment publishes all chat counts and rows including Working");
						auto *list = startup.project_->find("chat-tasks-list");
						if(check(list && lv_obj_get_scroll_bottom(list) > 2 * lv_obj_get_content_height(list),
						    "long list has a continuous swipe range"))
						{
							capture("chat-scroll-top", startup.project_->root());
							auto *pointer = lv_indev_create();
							lv_indev_data_t input{};
							lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
							lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
							lv_indev_set_user_data(pointer, &input);
							lv_indev_set_read_cb(pointer, [](lv_indev_t *device, lv_indev_data_t *sample) {
								*sample = *static_cast<lv_indev_data_t *>(lv_indev_get_user_data(device));
							});
							const auto gesture = [&](int y, lv_indev_state_t state, int x = 350) {
									input.point = {x, y};
									input.state = state;
									lv_indev_read(pointer);
									startup.poll();
								};
							const auto click_at = [&](int x, int y) {
									gesture(y, LV_INDEV_STATE_PRESSED, x);
									gesture(y, LV_INDEV_STATE_RELEASED, x);
								};
							auto *track = startup.project_->find("chat-scroll-track");
							auto *thumb = startup.project_->find("chat-scroll-thumb");
							auto *counter = startup.project_->find("chat-tasks-count");
							if(check(track && thumb && counter, "chat viewport has a rail, thumb and active new count"))
							{
								lv_area_t rail{}, grip{}, label{};
								lv_obj_get_coords(track, &rail);
								lv_obj_get_coords(thumb, &grip);
								lv_obj_get_coords(counter, &label);
								const auto x = (rail.x1 + rail.x2) / 2;
								const auto grip_y = (grip.y1 + grip.y2) / 2;
								const auto bottom = lv_obj_get_scroll_bottom(list);
								const auto page = lv_obj_get_content_height(list);
								const auto row_at = [&](size_t index) {
										if(index < startup.chat_first_ ||
										    index - startup.chat_first_ >= chat_view_slots)
											return static_cast<lv_obj_t *>(nullptr);

										return startup.project_->find(("chat-open" +
										           std::to_string(index - startup.chat_first_)).c_str());
									};
								const auto opened = [&](const char *id) {
										return lvgl_cbor::DataValue(A{1, 16,
													                  O{{"profile", "desk"}, {"generation", desk_epoch},
																		  {"channel", "open"}, {"value", id}}});
									};
								for(const char *theme : {"light", "cream", "emerald", "dark"})
								{
									std::string theme_error;
									check(startup.select_theme(theme, theme_error),
									    "select theme for ten-row compact layout");
									lv_obj_update_layout(list);
									lv_area_t visible{};
									lv_obj_get_content_coords(list, &visible);
									auto complete = [&](lv_obj_t *row, int32_t expected_height) {
											if(!row || !lv_obj_is_visible(row)) return false;

											lv_area_t area{};
											lv_obj_get_coords(row, &area);
											return area.y1 >= visible.y1 && area.y2 <= visible.y2 &&
											       lv_area_get_height(&area) == expected_height;
										};
									bool ten_visible = page == 340;
									for(size_t index = 0; index < 10; ++index)
										ten_visible = ten_visible && complete(row_at(index), 32);

									check(ten_visible && row_at(10) && !lv_obj_is_visible(row_at(10)),
									    (std::string("ten complete compact chat rows and no clipped eleventh row: ") +
									    theme).c_str());
									capture((std::string("chat-ten-") + theme).c_str(), startup.project_->root());
									if(complete(row_at(9), 32))
									{
										lv_area_t tenth{};
										lv_obj_get_coords(row_at(9), &tenth);
										const auto count = peer.session->frames.size();
										click_at(350, (tenth.y1 + tenth.y2) / 2);
										check(peer.session->frames.size() == count + 1 &&
										    peer.session->frames.back() == opened("chat-9"),
										    "the tenth row opens its original chat");
									}

									click_at(x, rail.y2 - 1);
									lv_obj_update_layout(list);
									auto *eleventh = row_at(10);
									lv_area_t area{};
									if(eleventh) lv_obj_get_coords(eleventh, &area);

									if(check(complete(eleventh, 32) && area.y1 >= visible.y1 &&
									    area.y1 <= visible.y1 + 2,
									    "page down starts on the eleventh chat"))
									{
										const auto count = peer.session->frames.size();
										click_at(350, (area.y1 + area.y2) / 2);
										check(peer.session->frames.size() == count + 1 &&
										    peer.session->frames.back() == opened("chat-10"),
										    "the eleventh row opens its original chat after scrolling");
									}

									click_at((label.x1 + label.x2) / 2, (label.y1 + label.y2) / 2);
								}

								tap("chat-mode-toggle");
								lv_obj_update_layout(list);
								lv_area_t ext_visible{};
								lv_obj_get_content_coords(list, &ext_visible);
								bool seven_visible = page == 340;
								for(size_t index = 0; index < 7; ++index)
								{
									auto *row = row_at(index);
									lv_area_t area{};
									if(row) lv_obj_get_coords(row, &area);

									seven_visible = seven_visible && row && lv_obj_is_visible(row) &&
									    area.y1 >= ext_visible.y1 && area.y2 <= ext_visible.y2 &&
									    lv_area_get_height(&area) == 46;
								}
								check(seven_visible && row_at(7) && !lv_obj_is_visible(row_at(7)),
								    "extended mode fits seven complete 46px cards without clipping the eighth");
								capture("chat-extended-seven", startup.project_->root());
								tap("chat-mode-toggle");
								lv_obj_update_layout(list);
								check(startup.chat_row_pitch_ == 34 && row_at(9) && lv_obj_is_visible(row_at(9)),
								    "restoring compact mode restores ten-row density and pitch");

								const auto before = peer.session->frames.size();
								check(lv_area_get_width(&rail) == 32 && grip.y1 == rail.y1 && grip.y2 < rail.y2,
								    "32-pixel rail starts with a proportional thumb at the top");
								click_at(x, rail.y2 - 1);
								check(lv_obj_get_scroll_y(list) == page,
								    "tapping below the thumb steps down one viewport");
								click_at(x, rail.y1 + 1);
								check(lv_obj_get_scroll_y(list) == 0, "tapping above the thumb steps up one viewport");
								gesture(grip_y, LV_INDEV_STATE_PRESSED, x);
								check(lv_obj_get_scroll_y(list) == 0,
								    "grabbing the thumb leaves the current row in place");
								gesture((rail.y1 + rail.y2) / 2, LV_INDEV_STATE_PRESSED, x);
								check(lv_obj_get_scroll_y(list) > page && lv_obj_get_scroll_y(list) < bottom,
								    "dragging the thumb scrolls continuously through the list");
								gesture(rail.y2 + 10, LV_INDEV_STATE_PRESSED, x - 40);
								gesture(rail.y2 + 10, LV_INDEV_STATE_RELEASED, x - 40);
								check(lv_obj_get_scroll_y(list) == bottom,
								    "drag reaches the last row outside the rail");
								lv_obj_update_layout(track);
								lv_obj_get_coords(thumb, &grip);
								check(grip.y2 == rail.y2, "thumb stays flush with the bottom at the last row");

								const auto top_x = (label.x1 + label.x2) / 2;
								const auto top_y = (label.y1 + label.y2) / 2;
								click_at(top_x, top_y);
								const auto *first = startup.data_.read("panel.rows", {size_t{0}, std::string("id")});
								check(lv_obj_get_scroll_y(list) == 0 && first &&
								    *first == lvgl_cbor::DataValue("chat-0") &&
								    peer.session->frames.size() == before && startup.notifications_.unread() == 14,
								    "new count returns from the final row with no open event or read-state change");
							}

							const auto events_before_swipe = peer.session->frames.size();
							gesture(360, LV_INDEV_STATE_PRESSED);
							for(int y = 340; y >= 130; y -= 15)
								gesture(y, LV_INDEV_STATE_PRESSED);

							gesture(130, LV_INDEV_STATE_RELEASED);
							check(lv_obj_get_scroll_y(list) > 100 && peer.session->frames.size() == events_before_swipe,
							    "real LVGL pointer swipe scrolls across rows without opening a chat");
							lv_obj_update_layout(list);
							check(thumb && lv_obj_get_y(thumb) > 0, "swiping rows also moves the thumb");
							lv_indev_reset(pointer, nullptr);
							lv_obj_stop_scroll_anim(list);
							const int32_t old_offset = 16 * startup.chat_row_pitch_ + 5;
							lv_obj_scroll_to_y(list, old_offset, LV_ANIM_OFF);
							startup.poll();
							long_list.insert(long_list.begin(), notification);
							write_part(50, 0, 38, part(0, 10));
							write_part(51, 10, 38, part(10, 20));
							write_part(52, 20, 38, part(20, 30));
							write_part(53, 30, 38, part(30, 38));
							check(theme_reply(53, "dark", true) && startup.notifications_.size() == 38 &&
							    lv_obj_get_scroll_y(list) == old_offset + startup.chat_row_pitch_,
							    "inserting a new top row preserves the current scroll anchor");
							lv_obj_scroll_to_y(list, LV_COORD_MAX, LV_ANIM_OFF);
							startup.poll();
							lv_obj_update_layout(list);
							capture("chat-scroll-end", startup.project_->root());
							const auto slot = 37 - startup.chat_first_;
							auto *last = slot < chat_view_slots ?
							    startup.project_->find(("chat-open" + std::to_string(slot)).c_str()) : nullptr;
							if(check(last && lv_obj_is_visible(last), "last chat is accessible in the reused viewport"))
							{
								lv_area_t row{};
								lv_obj_get_coords(last, &row);
								const lvgl_cbor::DataValue opened(A{1, 16, O{{"profile", "desk"},
																		{"generation", desk_epoch}, {"channel", "open"},
																		{"value", "chat-36"}}});
								const auto events_before_taps = peer.session->frames.size();
								for(int count = 0; count < 2; ++count)
								{
									gesture((row.y1 + row.y2) / 2, LV_INDEV_STATE_PRESSED);
									gesture((row.y1 + row.y2) / 2, LV_INDEV_STATE_RELEASED);
								}

								check(peer.session->frames.size() == events_before_taps + 2 &&
								    peer.session->frames[events_before_taps] == opened &&
								    peer.session->frames.back() == opened,
								    "two taps on a distant Working chat send the same exact ID twice");
							}

							for(auto &entry : long_list)
							{
								auto &state = std::get<O>(entry.value).at("state");
								if(state == lvgl_cbor::DataValue("ready")) state = lvgl_cbor::DataValue("read");
							}

							write_part(54, 0, 38, part(0, 10));
							write_part(55, 10, 38, part(10, 20));
							write_part(56, 20, 38, part(20, 30));
							write_part(57, 30, 38, part(30, 38));
							if(counter)
							{
								lv_area_t label{};
								lv_obj_get_coords(counter, &label);
								const auto before = peer.session->frames.size();
								click_at((label.x1 + label.x2) / 2, (label.y1 + label.y2) / 2);
								check(startup.notifications_.unread() == 0 && lv_obj_get_scroll_y(list) == 0 &&
								    peer.session->frames.size() == before,
								    "new count remains active with zero new chats");
							}

							lv_indev_delete(pointer);
							write_rows(58, {notification});
							check(track && thumb && lv_obj_has_state(track,
							    LV_STATE_DISABLED) && !lv_obj_is_visible(thumb),
							    "a list that fits has no active thumb");
							write_rows(48, {});
							check(lv_obj_get_scroll_y(list) == 0 && startup.notifications_.empty() &&
							    lv_obj_is_visible(startup.project_->find("chat-tasks-hint")),
							    "empty snapshot clamps scroll and restores the empty-state hint");
						}

						{
							startup.clear_notifications();
							startup.poll();
							auto source_flag = [&](const char *field) {
									const auto *value = startup.data_.read("panel.sources", {std::string(field)});
									const auto *flag = value ? std::get_if<bool>(&value->value) : nullptr;
									return flag && *flag;
								};
							auto filter_is = [&](const char *expected) {
									const auto *value = startup.data_.read("panel.sources", {std::string("filter")});
									const auto *text = value ? std::get_if<std::string>(&value->value) : nullptr;
									return text && *text == expected;
								};
							auto write_sources = [&](int request_id, A sources) {
									request(14, {{"request", request_id}, {"profile", "desk"},
											{"generation", desk_epoch}, {"channel", "sources"},
											{"value", std::move(sources)}});
								};
							auto sources_reply = [&](int request_id, bool ok) {
									if(!theme_reply(request_id, "dark", ok)) return false;

									const auto &reply = std::get<A>(peer.session->frames.back().value);
									const auto &state = std::get<O>(reply[2].value);
									const auto it = state.find("channels");
									const auto *channels = it != state.end() ?
									    std::get_if<A>(&it->second.value) : nullptr;
									return channels && *channels == A{"notifications", "open", "trigger", "sources", "details"};
								};
							auto *all_btn = startup.project_->find("chat-filter-all");
							auto *codex_btn = startup.project_->find("chat-filter-codex");
							auto *ag_btn = startup.project_->find("chat-filter-antigravity");
							auto *claude_btn = startup.project_->find("chat-filter-claude");
							auto *codex_dot = startup.project_->find("chat-filter-codex-dot");
							auto *ag_dot = startup.project_->find("chat-filter-antigravity-dot");
							auto *claude_dot = startup.project_->find("chat-filter-claude-dot");
							check(all_btn && codex_btn && ag_btn && claude_btn && codex_dot && ag_dot && claude_dot &&
							    filter_is("all") && !source_flag("codex") && !source_flag("antigravity") &&
							    !source_flag("claude") && !source_flag("claude_visible") &&
							    lv_obj_has_state(all_btn, LV_STATE_CHECKED) &&
							    lv_obj_has_state(codex_btn, LV_STATE_DISABLED) &&
							    lv_obj_has_state(ag_btn, LV_STATE_DISABLED) &&
							    !lv_obj_is_visible(claude_btn) &&
							    lv_obj_get_style_bg_opa(codex_dot, LV_PART_MAIN) == LV_OPA_TRANSP &&
							    lv_obj_get_style_border_width(codex_dot, LV_PART_MAIN) == 2,
							    "sources default to offline disabled badges with hollow rings and hidden Claude");

							write_sources(101, {"antigravity", "codex"});
							check(sources_reply(101, true) && source_flag("codex") && source_flag("antigravity") &&
							    !source_flag("claude") && !source_flag("claude_visible") && filter_is("all") &&
							    lv_obj_has_state(codex_btn, LV_STATE_USER_1) &&
							    !lv_obj_has_state(codex_btn, LV_STATE_DISABLED) &&
							    lv_obj_has_state(ag_btn, LV_STATE_USER_1) &&
							    !lv_obj_has_state(ag_btn, LV_STATE_DISABLED) &&
							    lv_obj_get_style_bg_opa(codex_dot, LV_PART_MAIN) == LV_OPA_COVER &&
							    lv_obj_get_style_border_width(codex_dot, LV_PART_MAIN) == 0 &&
							    !lv_obj_is_visible(claude_btn),
							    "OP14 sources activates Codex and Antigravity badges with filled dots");

							A mixed;
							for(int index = 0; index < 14; ++index)
							{
								const auto suffix = std::to_string(index);
								mixed.emplace_back(O{{"id", "codex-" + suffix}, {"title", "Codex " + suffix},
										{"state", index == 0 ? "working" : index < 4 ? "ready" : "read"},
										{"source", "codex"}, {"model", "gpt-6.2-sol"}, {"reasoningEffort", "high"}});
							}
							for(int index = 0; index < 12; ++index)
							{
								const auto suffix = std::to_string(index);
								mixed.emplace_back(O{{"id", "ag-" + suffix}, {"title", "AG " + suffix},
										{"state", index == 0 ? "working" : index == 1 ? "attention" : "read"},
										{"source", "antigravity"}, {"model", "gemini-3"}, {"reasoningEffort", ""}});
							}
							for(int offset = 0; offset < static_cast<int>(mixed.size()); offset += 10)
							{
								const auto end = std::min<int>(static_cast<int>(mixed.size()), offset + 10);
								write_part(102 + offset / 10, offset, static_cast<int>(mixed.size()),
								    A(mixed.begin() + offset, mixed.begin() + end));
							}

							request(14, {{"request", 110}, {"profile", "desk"}, {"generation", desk_epoch},
									{"channel", "sources"}, {"value", A{"codex"}}, {"extra", 1}});
							check(sources_reply(110, false), "OP14 sources rejects payload with extra key");
							request(14, {{"request", 111}, {"profile", "desk"}, {"generation", desk_epoch},
									{"channel", "sources"}, {"value", "codex"}});
							check(sources_reply(111, false), "OP14 sources rejects non-array value");
							write_sources(112, {"codex", "antigravity", "claude", "codex"});
							check(sources_reply(112, false), "OP14 sources rejects more than 3 items");
							write_sources(113, {"codex", "unknown"});
							check(sources_reply(113, false), "OP14 sources rejects unknown source name");
							write_sources(114, {"codex", "codex"});
							check(sources_reply(114, false), "OP14 sources rejects duplicate source names");
							write_sources(115, {123});
							check(sources_reply(115, false), "OP14 sources rejects non-string source element");
							check(source_flag("codex") && source_flag("antigravity") && !source_flag("claude") &&
							    startup.notifications_.size() == 26 && startup.visible_rows_.size() == 26,
							    "invalid OP14 sources payloads preserve existing sources and chat list");

							auto state_int = [&](const char *field) -> int64_t {
									const auto *value = startup.data_.read("panel.state", {std::string(field)});
									const auto *number = value ? std::get_if<int64_t>(&value->value) : nullptr;
									return number ? *number : -1;
								};
							check(state_int("available") == 26 && state_int("working") == 2 && state_int("ready") == 4,
							    "All mode shows combined counts across online sources");

							tap("chat-filter-codex");
							lv_obj_update_layout(startup.project_->root());
							bool only_codex = filter_is("codex") && state_int("available") == 14 &&
							    state_int("working") == 1 && state_int("ready") == 3 &&
							    lv_obj_has_state(codex_btn, LV_STATE_CHECKED) &&
							    !lv_obj_has_state(all_btn, LV_STATE_CHECKED);
							for(size_t index = 0; index < startup.visible_rows_.size(); ++index)
								only_codex = only_codex &&
								    startup.notifications_[startup.visible_rows_[index]].source == ChatSource::Codex;
							check(only_codex, "tapping Codex filters visible rows and counts to Codex only");

							lv_obj_scroll_to_y(list, LV_COORD_MAX, LV_ANIM_OFF);
							startup.poll();
							lv_obj_update_layout(list);
							const auto last_codex_slot = startup.visible_rows_.size() - 1 - startup.chat_first_;
							auto *last_codex = last_codex_slot < chat_view_slots ?
							    startup.project_->find(("chat-open" + std::to_string(last_codex_slot)).c_str()) :
							    nullptr;
							if(check(last_codex && lv_obj_is_visible(last_codex), "filtered Codex list scrolls to its last row"))
							{
								const auto count = peer.session->frames.size();
								lv_obj_send_event(last_codex, LV_EVENT_CLICKED, nullptr);
								startup.poll();
								check(peer.session->frames.size() == count + 1 &&
								    peer.session->frames.back() == lvgl_cbor::DataValue(A{1, 16,
								        O{{"profile", "desk"}, {"generation", desk_epoch},
								          {"channel", "open"}, {"value", "codex-13"}}}),
								    "tapping a filtered scrolled row sends its real notification ID");
							}

							tap("chat-filter-codex");
							check(filter_is("all") && lv_obj_has_state(all_btn, LV_STATE_CHECKED) &&
							    !lv_obj_has_state(codex_btn, LV_STATE_CHECKED) && state_int("available") == 26 &&
							    lv_obj_get_scroll_y(list) == 0,
							    "tapping active Codex filter again resets to All");

							tap("chat-filter-antigravity");
							check(filter_is("antigravity") && state_int("available") == 12 &&
							    state_int("working") == 1 && state_int("ready") == 1 &&
							    lv_obj_has_state(ag_btn, LV_STATE_CHECKED),
							    "tapping Antigravity filters to Antigravity chats");
							tap("chat-open0");
							check(!peer.session->frames.empty() &&
							    peer.session->frames.back() == lvgl_cbor::DataValue(A{1, 16,
							        O{{"profile", "desk"}, {"generation", desk_epoch},
							          {"channel", "open"}, {"value", "ag-0"}}}),
							    "tapping first filtered Antigravity Working row sends its real ID");

							tap("chat-filter-all");
							check(filter_is("all") && state_int("available") == 26 &&
							    lv_obj_has_state(all_btn, LV_STATE_CHECKED) &&
							    !lv_obj_has_state(ag_btn, LV_STATE_CHECKED),
							    "tapping All button restores combined list");

							write_sources(116, {"antigravity", "claude", "codex"});
							lv_obj_update_layout(startup.project_->root());
							check(sources_reply(116, true) && source_flag("claude") && source_flag("claude_visible") &&
							    lv_obj_is_visible(claude_btn) && lv_obj_has_state(claude_btn, LV_STATE_USER_1) &&
							    !lv_obj_has_state(claude_btn, LV_STATE_DISABLED),
							    "Claude badge appears when Claude becomes online");
							tap("chat-filter-claude");
							auto *hint = startup.project_->find("chat-tasks-hint");
							check(filter_is("claude") && state_int("available") == 0 && hint &&
							    lv_obj_is_visible(hint) &&
							    std::string(lv_label_get_text(hint)) == "Нет чатов выбранного источника",
							    "empty filtered source shows an explicit empty-filter hint instead of a blank list");

							write_sources(117, {"antigravity", "codex"});
							lv_obj_update_layout(startup.project_->root());
							check(sources_reply(117, true) && filter_is("all") && source_flag("claude_visible") &&
							    !source_flag("claude") && lv_obj_is_visible(claude_btn) &&
							    lv_obj_has_state(claude_btn, LV_STATE_DISABLED) &&
							    !lv_obj_has_state(claude_btn, LV_STATE_USER_1) &&
							    lv_obj_get_style_bg_opa(claude_dot, LV_PART_MAIN) == LV_OPA_TRANSP &&
							    lv_obj_get_style_border_width(claude_dot, LV_PART_MAIN) == 2 &&
							    lv_obj_has_state(all_btn, LV_STATE_CHECKED) && state_int("available") == 26,
							    "filtered source going offline resets filter to All and shows hollow offline badge");

							write_sources(118, {"antigravity", "claude", "codex"});
							mixed.push_back(O{{"id", "claude-0"}, {"title", "Claude task"}, {"state", "working"},
									{"source", "claude"}, {"model", ""}, {"reasoningEffort", ""}});
							mixed.push_back(O{{"id", "claude-1"}, {"title", "Claude ready"}, {"state", "ready"},
									{"source", "claude"}, {"model", "claude-4.6"}, {"reasoningEffort", "high"}});
							for(int offset = 0; offset < static_cast<int>(mixed.size()); offset += 10)
							{
								const auto end = std::min<int>(static_cast<int>(mixed.size()), offset + 10);
								write_part(120 + offset / 10, offset, static_cast<int>(mixed.size()),
								    A(mixed.begin() + offset, mixed.begin() + end));
							}
							lv_obj_update_layout(startup.project_->root());
							auto *head = startup.project_->find("chat-tasks-head");
							bool head_layout_ok = head != nullptr && lv_obj_get_height(list) == 340;
							if(head)
							{
								lv_area_t head_area{};
								lv_obj_get_coords(head, &head_area);
								int32_t previous_x2 = head_area.x1 - 1;
								for(unsigned idx = 0; idx < lv_obj_get_child_count(head); ++idx)
								{
									auto *child = lv_obj_get_child(head, idx);
									if(!lv_obj_is_visible(child) || child == startup.project_->find("chat-head-spacer"))
										continue;

									lv_area_t child_area{};
									lv_obj_get_coords(child, &child_area);
									head_layout_ok = head_layout_ok && child_area.x1 > previous_x2 &&
									    child_area.x1 >= head_area.x1 && child_area.x2 <= head_area.x2 &&
									    child_area.y1 >= head_area.y1 && child_area.y2 <= head_area.y2;
									previous_x2 = child_area.x2;
								}
							}

							check(head_layout_ok,
							    "header fits title, All/Codex/Antigravity/Claude pills, 3 busy icons and counter without overlap");

							write_sources(125, {"codex", "claude"});
							tap("chat-filter-codex");
							for(const auto &scheme : schemes)
							{
								request(17, {{"request", theme_request++}, {"theme", scheme.name}});
								lv_obj_update_layout(startup.project_->root());
								double worst_badge_text = 100, worst_badge_mark = 100;
								auto *current_desk = startup.project_->root();
								const auto canvas_bg = lv_obj_get_style_bg_color_filtered(current_desk, LV_PART_MAIN);
								auto check_badge = [&](const char *btn_id, const char *icon_id, const char *text_id,
								    const char *dot_id, bool is_online, bool is_selected) {
										auto *btn = startup.project_->find(btn_id);
										auto *icon = icon_id ? startup.project_->find(icon_id) : nullptr;
										auto *label = startup.project_->find(text_id);
										auto *dot = dot_id ? startup.project_->find(dot_id) : nullptr;
										if(!btn || !label) return false;

										bool ok = true;
										for(bool pressed : {false, true})
										{
											if(pressed && !is_online) continue;

											lv_obj_set_state(btn, LV_STATE_PRESSED, pressed);
											if(icon) lv_obj_set_state(icon, LV_STATE_PRESSED, pressed);

											lv_obj_set_state(label, LV_STATE_PRESSED, pressed);
											const auto bg = lv_obj_get_style_bg_color_filtered(btn, LV_PART_MAIN);
											worst_badge_text = std::min(worst_badge_text,
											        contrast(lv_obj_get_style_text_color_filtered(label, LV_PART_MAIN),
											        bg));
											if(icon)
												worst_badge_mark = std::min(worst_badge_mark,
												        contrast(lv_obj_get_style_image_recolor_filtered(icon,
												        LV_PART_MAIN), bg));

											if(dot && !pressed)
											{
												const auto dot_opa = lv_obj_get_style_bg_opa(dot, LV_PART_MAIN);
												const auto dot_bw = lv_obj_get_style_border_width(dot, LV_PART_MAIN);
												const auto dot_color = is_online ?
												    lv_obj_get_style_bg_color_filtered(dot, LV_PART_MAIN) :
												    lv_obj_get_style_border_color_filtered(dot, LV_PART_MAIN);
												ok = ok && (is_online ?
												    (dot_opa == LV_OPA_COVER && dot_bw == 0) :
												    (dot_opa == LV_OPA_TRANSP && dot_bw == 2));
												worst_badge_mark = std::min(worst_badge_mark, contrast(dot_color, bg));
											}
										}
										lv_obj_remove_state(btn, LV_STATE_PRESSED);
										if(icon) lv_obj_remove_state(icon, LV_STATE_PRESSED);

										lv_obj_remove_state(label, LV_STATE_PRESSED);
										if(is_selected)
											worst_badge_mark = std::min(worst_badge_mark,
											        contrast(lv_obj_get_style_border_color_filtered(btn, LV_PART_MAIN),
											        canvas_bg));

										return ok;
									};
								const bool shapes_ok =
								    check_badge("chat-filter-all", nullptr, "chat-filter-all-text", nullptr, true, false) &&
								    check_badge("chat-filter-codex", "chat-filter-codex-icon", "chat-filter-codex-text",
								        "chat-filter-codex-dot", true, true) &&
								    check_badge("chat-filter-antigravity", "chat-filter-antigravity-icon",
								        "chat-filter-antigravity-text", "chat-filter-antigravity-dot", false, false) &&
								    check_badge("chat-filter-claude", "chat-filter-claude-icon", "chat-filter-claude-text",
								        "chat-filter-claude-dot", true, false);
								std::printf("RGB565 sources %s: text %.2f:1, marks %.2f:1\n", scheme.name,
								    worst_badge_text, worst_badge_mark);
								check(shapes_ok && worst_badge_text >= 4.5 && worst_badge_mark >= 3.,
								    (std::string("source presence header contrast and shape pairing: ") +
								    scheme.name).c_str());
								capture((std::string("chat-sources-") + scheme.name).c_str(), startup.project_->root());
							}

							request(17, {{"request", theme_request++}, {"theme", "dark"}});
							tap("chat-filter-all");
							write_sources(126, {});
							write_rows(127, {});
							check(filter_is("all") && !source_flag("codex") && !source_flag("antigravity") &&
							    !source_flag("claude") && startup.notifications_.empty(),
							    "sources tests cleanly reset state");
						}

						if(const auto *filename = std::getenv("NAFLEXDECK_CHAT_PROOF_ROWS"))
						{
							std::ifstream input(filename, std::ios::binary);
							const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(input),
								                             std::istreambuf_iterator<char>()};
							lvgl_cbor::DataValue proof;
							std::string error;
							const bool decoded = lvgl_cbor::decode_data_value(bytes.data(), bytes.size(), proof, error);
							const auto *rows = std::get_if<A>(&proof.value);
							if(check(decoded && rows && !rows->empty() && rows->size() <= chat_chunk_rows,
							    "load optional local sample titles"))
							{
								write_rows(66, *rows);
								check(theme_reply(66, "dark", true) && startup.notifications_.size() == rows->size(),
								    "local sample titles render through the standard notification path");
								for(const char *theme : {"light", "cream", "emerald", "dark"})
								{
									check(startup.select_theme(theme, error), "theme for local sample titles");
									capture((std::string("chat-real-") + theme).c_str(), startup.project_->root());
								}
								write_rows(67, {});
							}
						}

						if(const auto *filename = std::getenv("NAFLEXDECK_TEST_PACKAGE"))
						{
							std::ifstream input(filename, std::ios::binary);
							auto package =
							    std::make_shared<std::vector<uint8_t> >(std::istreambuf_iterator<char>(input),
							        std::istreambuf_iterator<char>());
							auto truncated = std::make_shared<std::vector<uint8_t> >(*package);
							if(!truncated->empty()) truncated->pop_back();

							write_rows(59, {notification});
							const auto *before = startup.project_->root();
							const auto peer_generation = startup.panel_peer_;
							const auto sent = peer.session->frames.size();
							std::string update_error;
							check(!startup.apply_project(truncated,
							    update_error) && startup.project_->root() == before &&
							    startup.notifications_.size() == 1 && startup.panel_peer_ == peer_generation,
							    "malformed project package leaves the connected Desk intact");
							update_error.clear();
							const bool loaded = startup.apply_project(package, update_error);
							if(!loaded) std::printf("Live project: %s\n", update_error.c_str());

							auto *menu_label = startup.project_->find("desk-tab-fonts-text");
							auto *new_icon = startup.project_->find("chat-source0");
							check(loaded && startup.project_->status().displayed_screen == "workbench" &&
							    menu_label && std::string(lv_label_get_text(menu_label)) == "Образцы" &&
							    startup.notifications_.size() == 1 && startup.panel_peer_ == peer_generation &&
							    peer.session->frames.size() == sent && new_icon &&
							    lv_color_eq(lv_obj_get_style_image_recolor_filtered(new_icon, LV_PART_MAIN),
							    lv_color_hex(0x42dc86)),
							    "live package changes the Desk entry, bottom menu and palette with the same peer and notification");
							if(loaded)
							{
								check(startup.chat_row_pitch_ == 38 &&
								    lv_obj_get_content_height(startup.chat_list_) == 342,
								    "uploaded row and viewport dimensions replace the active density");
								tap("chat-open0");
								check(peer.session->frames.size() == sent + 1 && peer.session->frames.back() ==
								    lvgl_cbor::DataValue(A{1, 16, O{{"profile", "desk"}, {"generation", desk_epoch},
															   {"channel", "open"}, {"value", "opaque-1"}}}),
								    "chat action survives live replacement and keeps its exact opaque ID");
								tap("desk-tab-fonts");
								check(startup.project_->status().displayed_screen == "fonts",
								    "updated menu navigates in the uploaded project");
								tap("fonts-tab-chats");
								check(startup.project_->status().displayed_screen == "workbench",
								    "profile reopens its uploaded entry");
							}
						}

						write_part(49, 0, 37, part(0, 10));
						request(13, {{"request", 5}, {"profile", "studio"}, {"generation", epoch}});
						check(startup.panel_profile_ == "desk",
						    "stale profile request cannot undo a successful selection");
						request(13, {{"request", 6}, {"profile", "studio"}, {"generation", epoch + 1}});
						request(14, {{"request", 7}, {"profile", "studio"}, {"generation", epoch},
								{"channel", "notifications"}, {"offset", 0}, {"total", 1}, {"value", A{notification}}});
						check(startup.notifications_.empty() && startup.notification_draft_.empty(),
						    "late snapshot from first Studio activation is discarded");
						tap("console-tab-chats");
						const lvgl_cbor::DataValue announced(A{1, 15, O{
																   {"request", 0}, {"ok", true}, {"error", ""},
																   {"device", "naflexdeck-native"},
																   {"profile", "desk"}, {"revision", 2},
																   {"theme", "dark"},
																   {"generation", epoch + 3},
																   {"profiles", A{"studio", "desk"}},
																   {"channels", A{"notifications", "open", "trigger", "sources", "details"}}
															   }});
						check(!peer.session->frames.empty() && peer.session->frames.back() == announced,
						    "local selection announces the complete new Desk state to NaSeqMen");
						request(13, {{"request", 10}, {"profile", "studio"}, {"generation", epoch + 3}});
						peer.close();
						startup.poll();
						const auto *peer_online = startup.data_.read("panel.state", {std::string("online")});
						const auto *codex_online = startup.data_.read("panel.sources", {std::string("codex")});
						const auto *claude_visible = startup.data_.read("panel.sources", {std::string("claude_visible")});
						check(peer_online && *peer_online == lvgl_cbor::DataValue(false) && startup.panel_peer_ == 0 &&
						    codex_online && *codex_online == lvgl_cbor::DataValue(false) &&
						    claude_visible && *claude_visible == lvgl_cbor::DataValue(false) &&
						    !startup.claude_seen_ && !startup.source_filter_.has_value(),
						    "disconnect marks NaSeqMen offline and resets online sources and filter");
						startup.obs_command("console", error);
						startup.poll();
						auto *scale = startup.project_->find("console-common-scale-column");
						bool empty_audio = scale && !lv_obj_is_visible(scale);
						for(size_t index = 0; index < 6; ++index)
						{
							auto *strip = startup.project_->find(("input" + std::to_string(index) + "-strip").c_str());
							const auto *evidence = startup.data_.read("obs.inputs",
							        {index, std::string("audio_evidence")});
							empty_audio = empty_audio && strip && !lv_obj_is_visible(strip) && evidence &&
							    *evidence == lvgl_cbor::DataValue(0);
						}
						check(empty_audio,
						    "offline production Console hides every empty audio strip and its numeric scale");
						const auto state = startup_obs.snapshot();
						check(!state.connected && !state.ready && state.request_count == 0 &&
						    ObsUiFixture::queued(startup_obs) == 0,
						    "startup regression sends no OBS requests or queued commands");
					}
					else std::printf("Startup regression error: %s\n", error.c_str());

					lv_screen_load(previous_screen);
				}
			}
		}

		dock.obs_ = live;
		std::printf("UI verification finished: %u failures\n", failures);
		std::fflush(stdout);
		return failures ? 1 : 0;
	}

}
