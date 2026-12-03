// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "GpioLine.h"

#include <array>
#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace gpio {

namespace {
	int retryingIoctl(int fd, unsigned long request, void *arg) {
		int ret;
		do {
			ret = ::ioctl(fd, request, arg);
		} while (ret == -1 && errno == EINTR);
		return ret;
	}

	std::string errnoString(int err) {
		return std::strerror(err);
	}

	int requestLine(const std::string &chip, int line, gpio_v2_line_request &request, std::string &error) {
		if (chip.empty()) {
			error = "no GPIO chip configured";
			return -1;
		}
		if (line < 0) {
			error = "invalid GPIO line " + std::to_string(line);
			return -1;
		}

		const int chipFd = ::open(chip.c_str(), O_RDWR | O_CLOEXEC);
		if (chipFd < 0) {
			const int err = errno;
			error         = "unable to open " + chip + ": " + errnoString(err);
			if (err == EACCES || err == EPERM) {
				error +=
					" (make sure your user may access the GPIO chip, e.g. by being a member of the \"gpio\" group)";
			}
			return -1;
		}

		gpiochip_info chipInfo;
		std::memset(&chipInfo, 0, sizeof(chipInfo));
		if (retryingIoctl(chipFd, GPIO_GET_CHIPINFO_IOCTL, &chipInfo) < 0) {
			const int err = errno;
			::close(chipFd);
			error = chip + " does not seem to be a GPIO chip: " + errnoString(err);
			return -1;
		}
		if (static_cast< unsigned int >(line) >= chipInfo.lines) {
			::close(chipFd);
			error = "GPIO chip " + chip + " (" + chipInfo.label + ") only has " + std::to_string(chipInfo.lines)
					+ " lines, line " + std::to_string(line) + " does not exist";
			return -1;
		}

		request.offsets[0] = static_cast< __u32 >(line);
		request.num_lines  = 1;

		if (retryingIoctl(chipFd, GPIO_V2_GET_LINE_IOCTL, &request) < 0) {
			const int err = errno;
			::close(chipFd);
			error = "unable to request GPIO line " + std::to_string(line) + " on " + chip + ": " + errnoString(err);
			if (err == EBUSY) {
				error += " (the line is already in use by another program or kernel driver)";
			} else if (err == EINVAL) {
				error += " (the kernel or GPIO driver rejected the configuration - maybe the bias or debounce setting "
						 "is not supported, or the kernel is older than 5.10)";
			}
			return -1;
		}
		::close(chipFd);

		return request.fd;
	}
} // namespace

int requestInput(const std::string &chip, int line, bool activeLow, Bias bias, unsigned int debounceMs,
				 const char *consumer, std::string &error) {
	gpio_v2_line_request request;
	std::memset(&request, 0, sizeof(request));
	std::strncpy(request.consumer, consumer, sizeof(request.consumer) - 1);

	__u64 flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING;
	if (activeLow) {
		// With this flag the kernel reports logical values/edges, i.e. "rising" == becoming active (pressed)
		flags |= GPIO_V2_LINE_FLAG_ACTIVE_LOW;
	}
	switch (bias) {
		case Bias::AsIs:
			break;
		case Bias::PullUp:
			flags |= GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
			break;
		case Bias::PullDown:
			flags |= GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN;
			break;
		case Bias::Disabled:
			flags |= GPIO_V2_LINE_FLAG_BIAS_DISABLED;
			break;
	}
	request.config.flags = flags;

	if (debounceMs > 0) {
		// If the GPIO controller has no hardware debounce, the kernel falls back to software debouncing
		request.config.num_attrs                        = 1;
		request.config.attrs[0].mask                    = 1;
		request.config.attrs[0].attr.id                 = GPIO_V2_LINE_ATTR_ID_DEBOUNCE;
		request.config.attrs[0].attr.debounce_period_us = debounceMs * 1000;
	}

	const int fd = requestLine(chip, line, request, error);
	if (fd >= 0) {
		const int fdFlags = ::fcntl(fd, F_GETFL);
		if (fdFlags >= 0) {
			::fcntl(fd, F_SETFL, fdFlags | O_NONBLOCK);
		}
	}
	return fd;
}

int requestOutput(const std::string &chip, int line, bool activeLow, const char *consumer, std::string &error) {
	gpio_v2_line_request request;
	std::memset(&request, 0, sizeof(request));
	std::strncpy(request.consumer, consumer, sizeof(request.consumer) - 1);

	__u64 flags = GPIO_V2_LINE_FLAG_OUTPUT;
	if (activeLow) {
		flags |= GPIO_V2_LINE_FLAG_ACTIVE_LOW;
	}
	request.config.flags                = flags;
	request.config.num_attrs            = 1;
	request.config.attrs[0].mask        = 1;
	request.config.attrs[0].attr.id     = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
	request.config.attrs[0].attr.values = 0;

	return requestLine(chip, line, request, error);
}

int getValue(int lineFd) {
	gpio_v2_line_values values;
	std::memset(&values, 0, sizeof(values));
	values.mask = 1;
	if (retryingIoctl(lineFd, GPIO_V2_LINE_GET_VALUES_IOCTL, &values) < 0) {
		return -1;
	}
	return (values.bits & 1) ? 1 : 0;
}

bool setValue(int lineFd, bool active, std::string &error) {
	gpio_v2_line_values values;
	std::memset(&values, 0, sizeof(values));
	values.mask = 1;
	values.bits = active ? 1 : 0;
	if (retryingIoctl(lineFd, GPIO_V2_LINE_SET_VALUES_IOCTL, &values) < 0) {
		error = "setting GPIO output failed: " + errnoString(errno);
		return false;
	}
	return true;
}

int readEdges(int lineFd, std::string &error) {
	std::array< gpio_v2_line_event, 16 > events;
	int result = -2;

	for (;;) {
		const ssize_t bytes = ::read(lineFd, events.data(), sizeof(events));
		if (bytes < 0) {
			const int err = errno;
			if (err == EINTR) {
				continue;
			}
			if (err == EAGAIN || err == EWOULDBLOCK) {
				break;
			}
			error = "reading GPIO events failed: " + errnoString(err);
			return -1;
		}

		const std::size_t count = static_cast< std::size_t >(bytes) / sizeof(gpio_v2_line_event);
		if (count > 0) {
			// Thanks to GPIO_V2_LINE_FLAG_ACTIVE_LOW (if set) the edge IDs refer to logical values
			result = events[count - 1].id == GPIO_V2_LINE_EVENT_RISING_EDGE ? 1 : 0;
		}
		if (static_cast< std::size_t >(bytes) < sizeof(events)) {
			break;
		}
	}

	return result;
}

} // namespace gpio
