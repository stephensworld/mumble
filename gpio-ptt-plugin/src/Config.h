// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_GPIO_PTT_PLUGIN_CONFIG_H_
#define MUMBLE_GPIO_PTT_PLUGIN_CONFIG_H_

#include "GpioLine.h"

#include <string>
#include <vector>

struct Config {
	std::string chip = "/dev/gpiochip0";

	// Push-to-Talk input (line < 0 disables it)
	int pttLine                = 17;
	bool pttActiveLow          = true;
	gpio::Bias pttBias         = gpio::Bias::PullUp;
	unsigned int pttDebounceMs = 20;
	// Switch Mumble to Push-to-Talk mode on activation so the microphone is only open while the line is active
	bool forcePttMode = false;

	// "Others talking" output (line < 0 disables it); empty chip means: same as `chip`
	std::string outChip;
	int outLine       = -1;
	bool outActiveLow = false;
};

/// $MUMBLE_GPIO_PTT_CONFIG, else $XDG_CONFIG_HOME/mumble-gpio-ptt.conf, else ~/.config/mumble-gpio-ptt.conf
std::string defaultConfigPath();

/// Parses a key=value file. Returns false if the file could not be opened (config keeps its defaults).
/// Problems with individual lines are appended to `warnings`.
bool loadConfig(const std::string &path, Config &config, std::vector< std::string > &warnings);

#endif // MUMBLE_GPIO_PTT_PLUGIN_CONFIG_H_
