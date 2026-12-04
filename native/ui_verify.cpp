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

namespace nasdeck
{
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
		const std::filesystem::path output_directory{"../local/builds/NaSDeck/native-proof"};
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
		dock.network_status(true, "192.0.2.77", -67);
		pump(40);
		auto *network_label = find("console-network");
		auto *rssi_label = find("console-rssi");
		check(network_label && std::string(lv_label_get_text(network_label)) == "192.0.2.77" &&
		    lv_color_eq(lv_obj_get_style_text_color(network_label, LV_PART_MAIN), lv_color_hex(0xedf2f8)),
		    "online network source displays only the assigned IP in white");
		check(rssi_label && std::string(lv_label_get_text(rssi_label)) == "-67 dBm",
		    "header displays the fresh numerical Wi-Fi RSSI");
		dock.network_status(false, "192.0.2.77");
		pump(40);
		check(network_label && std::string(lv_label_get_text(network_label)) == "..." &&
		    lv_color_eq(lv_obj_get_style_text_color(network_label, LV_PART_MAIN), lv_color_hex(0xe76060)) &&
		    rssi_label && std::string(lv_label_get_text(rssi_label)) == "...",
		    "disconnection replaces stale IP and RSSI with the red IP placeholder");
		const std::array<const char *, 4> pages{{"console", "audio", "details", "fonts"}};
		std::array<lv_area_t, 4> tab_areas{};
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
					const auto id = page + (index == 2 ? "-info" : std::string("-nav-") + pages[index]);
					auto *tab = find(id);
					present = present && tab;
					if(!tab) continue;

					lv_area_t area{};
					lv_obj_get_coords(tab, &area);
					if(shell_recorded) positions = positions && same_area(area, tab_areas[index]);
					else tab_areas[index] = area;

					positions = positions && area.x1 >= 0 && area.x2 < 800 && area.y1 >= 400 && area.y2 < 480;
				}
				check(present, (page + ": all four bottom tabs present").c_str());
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
				    lv_color_eq(lv_obj_get_style_text_color(status, LV_PART_MAIN), lv_color_hex(0xffffff)) &&
				    lv_color_eq(lv_obj_get_style_bg_color(status, LV_PART_MAIN),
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
		click("console-nav-audio");
		pump(500);
		shell("audio");
		check(!obs || obs->snapshot().meter_events > 0, "meters received on audio page");
		capture("audio");
		click("audio-info");
		shell("details");
		capture("details");
		click("details-nav-fonts");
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

		click("fonts-nav-console");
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

		if(obs && !std::getenv("NASDECK_UI_READ_ONLY") && !obs->snapshot().streaming &&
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
			    lv_color_eq(lv_obj_get_style_text_color(active_name, LV_PART_MAIN),
			    lv_obj_get_style_text_color(silent_name, LV_PART_MAIN)) &&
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
				    lv_color_eq(lv_obj_get_style_bg_color(connection, LV_PART_MAIN), lv_color_hex(0x216846)),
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
					const auto normal = lv_obj_get_style_bg_color(stop, LV_PART_MAIN);
					const auto normal_glyph = lv_obj_get_style_bg_image_recolor(stop, LV_PART_MAIN);
					const auto queued = ObsUiFixture::queued(fixture);
					dock.stop_confirm_until_ = 0;
					click("record-stop");
					check(lv_obj_has_state(stop, LV_STATE_USER_1) &&
					    !lv_color_eq(lv_obj_get_style_bg_color(stop, LV_PART_MAIN), normal) &&
					    !lv_color_eq(lv_obj_get_style_bg_image_recolor(stop, LV_PART_MAIN), normal_glyph) &&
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
			auto audio_setting = [&](const char *id) {
					publish();
					const bool accepted = click(id);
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
				audio_setting("mixer-bitmap-scale");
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
			audio_setting("mixer-toggle-faders");
			bool meters_fill = true;
			for(const auto &nodes : mixer_nodes)
				meters_fill = meters_fill && !lv_obj_is_visible(nodes[3]) && lv_obj_is_visible(nodes[5]) &&
				    lv_obj_get_width(nodes[5]) == lv_obj_get_content_width(nodes[1]);
			check(meters_fill && lv_obj_get_width(mixer_nodes[0][5]) > initial_meter_width && same_nodes() &&
			    aligned_axes(),
			    "hiding faders gives their full horizontal space to the existing indicators");
			capture("mixer-indicators");
			audio_setting("mixer-toggle-faders");
			audio_setting("mixer-toggle-meters");
			bool faders_fill = !lv_obj_is_visible(common_widget);
			for(const auto &nodes : mixer_nodes)
				faders_fill = faders_fill && lv_obj_is_visible(nodes[3]) && !lv_obj_is_visible(nodes[5]) &&
				    lv_obj_get_width(nodes[2]) == lv_obj_get_content_width(nodes[1]);
			check(faders_fill && same_nodes() && aligned_axes(),
			    "hiding indicators and their common scale leaves faders filling each existing strip");
			audio_setting("mixer-toggle-meters");
			const int initial_axis_height = lv_obj_get_height(mixer_nodes[0][1]);
			audio_setting("mixer-toggle-mute");
			bool mute_hidden = true;
			for(const auto &nodes : mixer_nodes)
				mute_hidden = mute_hidden && !lv_obj_is_visible(nodes[6]);
			check(mute_hidden && lv_obj_get_height(mixer_nodes[0][1]) > initial_axis_height &&
			    same_nodes() && aligned_axes(), "hiding Mute grows the common fader and indicator axis");
			audio_setting("mixer-toggle-mute");
			audio_setting("mixer-toggle-gain");
			bool gain_hidden = true;
			for(const auto &nodes : mixer_nodes)
				gain_hidden = gain_hidden && !lv_obj_is_visible(nodes[7]);
			check(gain_hidden && lv_obj_get_height(mixer_nodes[0][1]) > initial_axis_height &&
			    same_nodes() && aligned_axes(),
			    "hiding gain readouts releases their height without leaving blank rows");
			audio_setting("mixer-toggle-gain");
			const int initial_strip_width = lv_obj_get_width(mixer_nodes[0][0]);
			audio_setting("mixer-toggle-numbers");
			check(!lv_obj_is_visible(common_widget) && lv_obj_get_width(mixer_nodes[0][0]) > initial_strip_width &&
			    same_nodes() && aligned_axes(), "hiding numbers releases the central lane to the six strips");
			audio_setting("mixer-toggle-numbers");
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
			audio_setting("mixer-maximum");
			bool extended = true;
			for(const auto &nodes : mixer_nodes)
				extended = extended && audio_fader_range(nodes[3]).maximum_db == 6;
			check(extended && lv_slider_get_value(mixer_nodes[0][3]) < gain_position_max &&
			    lv_obj_has_state(mixer_nodes[0][3], LV_STATE_USER_2),
			    "maximum setting extends all existing faders to +6 dB through native range bindings");
			audio_setting("mixer-maximum");
			const auto unchanged_source = fixture.snapshot();
			check(audio_fader_range(mixer_nodes[0][3]).maximum_db == 0 && same_nodes() &&
			    unchanged_source.inputs[0].gain_db == 2.7 && unchanged_source.request_count == requests_before &&
			    ObsUiFixture::queued(fixture) == commands_before,
			    "mixer display settings never enqueue OBS setters or clamp the actual source gain");
			stable.inputs[0] = original_input;
			publish();
			pump(40);
			capture("mixer-restored");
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
		dock.obs_command("console", dock.obs_notice_);
		pump(200);
		std::vector<lv_area_t> before, after;
		geometry(geometry, dock.project_->root(), before);
		stable.busy = true;
		stable.pending = "Stopping";
		ObsUiFixture::set(fixture, stable);
		pump(200);
		geometry(geometry, dock.project_->root(), after);
		auto same = [&] {
				if(before.size() != after.size()) return false;

				for(size_t i = 0; i < before.size(); ++i)
					if(std::memcmp(&before[i], &after[i], sizeof(lv_area_t))) return false;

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
		check(offline_status && lv_color_eq(lv_obj_get_style_bg_color(offline_status, LV_PART_MAIN),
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
			    lv_color_eq(lv_obj_get_style_bg_color(widget, LV_PART_KNOB), cold),
			    "negative gain resolves the theme cold knob style");
			method(widget, 256, {zero});
			check(!lv_obj_has_state(widget, LV_STATE_USER_1) && !lv_obj_has_state(widget, LV_STATE_USER_2) &&
			    lv_color_eq(lv_obj_get_style_bg_color(widget, LV_PART_KNOB), neutral),
			    "rounded zero position resolves the theme neutral knob style");
			method(widget, 256, {zero + 100});
			check(!lv_obj_has_state(widget, LV_STATE_USER_1) && lv_obj_has_state(widget, LV_STATE_USER_2) &&
			    lv_color_eq(lv_obj_get_style_bg_color(widget, LV_PART_KNOB), warm),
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
				    "canonical project enters Console and has no legacy Record screen");
				const auto bytes = lvgl_cbor::encode_project(bundle);
				ObsSettings settings;
				settings.address = "192.0.2.1";
				ObsController startup_obs(settings);
				auto *previous_screen = lv_screen_active();
				{
					Dock startup("", &startup_obs);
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
						    "configured-OBS startup mounts and activates canonical Console entry");
						check(online && *online == lvgl_cbor::DataValue(false) && record &&
						    *record == lvgl_cbor::DataValue("UNKNOWN") && sign &&
						    std::string(lv_label_get_text(sign)) == "OFF" &&
						    !lv_obj_has_state(sign, LV_STATE_USER_1) && start &&
						    lv_obj_has_state(start, LV_STATE_DISABLED) && connection &&
						    lv_color_eq(lv_obj_get_style_bg_color(connection, LV_PART_MAIN), lv_color_hex(0xa4343c)),
						    "configured-OBS startup confirms Offline without a stale recording indication");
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
