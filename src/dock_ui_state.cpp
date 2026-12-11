// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Oleg Kozhevnikov
#include "dock.hpp"

namespace naflexdeck
{
	using namespace lvgl_cbor;

	bool Dock::add_local_state(const std::string &name, DataSchema schema, DataValue initial, std::string &error)
	{
		auto current = std::make_shared<DataValue>(std::move(initial));
		if(!data_.add_source({name, std::move(schema),
		                      [this, name, current](const DataPath &path, const DataValue &value, std::string &error) {
								  DataValue next = *current;
								  if(path.empty()) next = value;
								  else
								  {
									  const auto *key = path.size() ==
									  1 ? std::get_if<std::string>(&path.front()) : nullptr;
									  auto *fields = std::get_if<DataValue::Object>(&next.value);
									  if(!key || !fields || !fields->count(*key))
									  {
										  error = "ui_state_path";
										  return false;
									  }

									  fields->at(*key) = value;
								  }

								  if(!data_.publish(name, next, error)) return false;

								  *current = std::move(next);
								  return true;
							  }}, error)) return false;

		return data_.publish(name, *current, error);
	}

	bool Dock::begin_ui_state(std::string &error)
	{
		std::map<std::string, DataSchema> audio;
		DataValue::Object initial;
		for(const char *name : {"faders", "meters", "mute", "gain", "numbers"})
		{
			audio.emplace(name, DataSchema::boolean());
			initial.emplace(name, true);
		}
		audio.emplace("bitmap_scale", DataSchema::integer(1, 3));
		audio.emplace("minimum_db", DataSchema::integer(-96, 0));
		audio.emplace("maximum_db", DataSchema::integer(0, 6));
		initial.emplace("bitmap_scale", 1);
		initial.emplace("minimum_db", -96);
		initial.emplace("maximum_db", 0);
		if(!add_local_state("ui.audio", DataSchema::object(audio), std::move(initial), error) ||
		    !add_local_state("ui.fonts", DataSchema::object({{"family", DataSchema::integer(0, 4)},
				{"size", DataSchema::integer(8, 48)}, {"scale", DataSchema::integer(1, 3)}}),
		    DataValue::Object{{"family", 3}, {"size", 24}, {"scale", 2}}, error)) return false;

		data_.flush();
		return true;
	}

}
