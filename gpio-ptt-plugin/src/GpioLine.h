// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_GPIO_PTT_PLUGIN_GPIOLINE_H_
#define MUMBLE_GPIO_PTT_PLUGIN_GPIOLINE_H_

#include <string>

/// Thin wrappers around the Linux GPIO character device uAPI v2 (<linux/gpio.h>, kernel >= 5.10).
/// No libgpiod and no sysfs. Every function returns -1 / false on failure and fills `error`.
namespace gpio {

enum class Bias { AsIs, Disabled, PullUp, PullDown };

/// Requests a single input line with edge detection on both edges. Values and edges reported by the
/// kernel are logical, i.e. already take `activeLow` into account. The returned fd is non-blocking.
int requestInput(const std::string &chip, int line, bool activeLow, Bias bias, unsigned int debounceMs,
				 const char *consumer, std::string &error);

/// Requests a single output line that starts out inactive (logical 0).
int requestOutput(const std::string &chip, int line, bool activeLow, const char *consumer, std::string &error);

/// Reads the logical value of a requested line: 1 (active), 0 (inactive) or -1 (error).
int getValue(int lineFd);

/// Sets the logical value of a requested output line.
bool setValue(int lineFd, bool active, std::string &error);

/// Drains pending edge events from a requested input line. Returns the logical value after the last event,
/// -2 if there was no event or -1 on a read error (error is filled).
int readEdges(int lineFd, std::string &error);

} // namespace gpio

#endif // MUMBLE_GPIO_PTT_PLUGIN_GPIOLINE_H_
