// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "Config.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <fstream>

namespace {
std::string trim(const std::string &str) {
	const auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
	auto begin         = std::find_if_not(str.begin(), str.end(), isSpace);
	auto end           = std::find_if_not(str.rbegin(), str.rend(), isSpace).base();
	return begin < end ? std::string(begin, end) : std::string();
}

std::string lower(std::string str) {
	std::transform(str.begin(), str.end(), str.begin(), [](unsigned char c) { return std::tolower(c); });
	return str;
}

bool parseBool(const std::string &value, bool &out) {
	const std::string v = lower(value);
	if (v == "1" || v == "true" || v == "yes" || v == "on") {
		out = true;
		return true;
	}
	if (v == "0" || v == "false" || v == "no" || v == "off") {
		out = false;
		return true;
	}
	return false;
}

bool parseInt(const std::string &value, int minValue, int maxValue, int &out) {
	if (value.empty()) {
		return false;
	}
	int parsed                          = 0;
	const char *end                     = value.data() + value.size();
	const std::from_chars_result result = std::from_chars(value.data(), end, parsed);
	if (result.ec != std::errc() || result.ptr != end || parsed < minValue || parsed > maxValue) {
		return false;
	}
	out = parsed;
	return true;
}

bool parseLine(const std::string &value, int &out) {
	const std::string v = lower(value);
	if (v.empty() || v == "off" || v == "none" || v == "disabled") {
		out = -1;
		return true;
	}
	return parseInt(value, -1, 65535, out);
}

bool parseBias(const std::string &value, gpio::Bias &out) {
	const std::string v = lower(value);
	if (v == "as-is" || v == "as_is") {
		out = gpio::Bias::AsIs;
	} else if (v == "disabled" || v == "none" || v == "off") {
		out = gpio::Bias::Disabled;
	} else if (v == "pull-up" || v == "pull_up" || v == "up") {
		out = gpio::Bias::PullUp;
	} else if (v == "pull-down" || v == "pull_down" || v == "down") {
		out = gpio::Bias::PullDown;
	} else {
		return false;
	}
	return true;
}
} // namespace

std::string defaultConfigPath() {
	if (const char *explicitPath = std::getenv("MUMBLE_GPIO_PTT_CONFIG"); explicitPath && *explicitPath) {
		return explicitPath;
	}
	if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
		return std::string(xdg) + "/mumble-gpio-ptt.conf";
	}
	const char *home = std::getenv("HOME");
	return std::string(home ? home : "") + "/.config/mumble-gpio-ptt.conf";
}

bool loadConfig(const std::string &path, Config &config, std::vector< std::string > &warnings) {
	std::ifstream file(path);
	if (!file) {
		return false;
	}

	std::string rawLine;
	int lineNumber = 0;
	while (std::getline(file, rawLine)) {
		++lineNumber;
		const std::string line = trim(rawLine);
		if (line.empty() || line[0] == '#' || line[0] == ';') {
			continue;
		}

		const std::size_t eq = line.find('=');
		if (eq == std::string::npos) {
			warnings.push_back(path + ":" + std::to_string(lineNumber) + ": expected key = value");
			continue;
		}
		const std::string key   = lower(trim(line.substr(0, eq)));
		const std::string value = trim(line.substr(eq + 1));

		bool ok = true;
		int intValue;
		if (key == "chip") {
			config.chip = value;
		} else if (key == "ptt_line") {
			ok = parseLine(value, config.pttLine);
		} else if (key == "ptt_active_low") {
			ok = parseBool(value, config.pttActiveLow);
		} else if (key == "ptt_bias") {
			ok = parseBias(value, config.pttBias);
		} else if (key == "ptt_debounce_ms") {
			ok = parseInt(value, 0, 1000, intValue);
			if (ok) {
				config.pttDebounceMs = static_cast< unsigned int >(intValue);
			}
		} else if (key == "force_ptt_mode") {
			ok = parseBool(value, config.forcePttMode);
		} else if (key == "out_chip") {
			config.outChip = value;
		} else if (key == "out_line") {
			ok = parseLine(value, config.outLine);
		} else if (key == "out_active_low") {
			ok = parseBool(value, config.outActiveLow);
		} else {
			warnings.push_back(path + ":" + std::to_string(lineNumber) + ": unknown key \"" + key + "\"");
			continue;
		}

		if (!ok) {
			warnings.push_back(path + ":" + std::to_string(lineNumber) + ": invalid value \"" + value + "\" for \""
							   + key + "\"");
		}
	}

	if (config.outChip.empty()) {
		config.outChip = config.chip;
	}

	return true;
}
