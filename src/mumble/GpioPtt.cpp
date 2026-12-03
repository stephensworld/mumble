// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "GpioPtt.h"

#include "Log.h"
#include "MainWindow.h"
#include "Global.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QSocketNotifier>
#include <QtCore/QVariant>
#include <QtCore/QtDebug>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <linux/gpio.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
constexpr const char *GPIO_PTT_CONSUMER = "mumble-ptt";

QString errnoString(int err) {
	return QString::fromLocal8Bit(std::strerror(err));
}

int retryingIoctl(int fd, unsigned long request, void *arg) {
	int ret;
	do {
		ret = ::ioctl(fd, request, arg);
	} while (ret == -1 && errno == EINTR);
	return ret;
}

/// Opens the given chip and requests a single line with the given configuration.
/// Returns the line fd or -1 (in which case error contains a description of the problem).
int requestLine(const QString &chipPath, int line, gpio_v2_line_request &request, QString &error) {
	if (chipPath.isEmpty()) {
		error = GpioPtt::tr("No GPIO chip configured");
		return -1;
	}
	if (line < 0) {
		error = GpioPtt::tr("Invalid GPIO line %1").arg(line);
		return -1;
	}

	const int chipFd = ::open(QFile::encodeName(chipPath).constData(), O_RDWR | O_CLOEXEC);
	if (chipFd < 0) {
		const int err = errno;
		error         = GpioPtt::tr("Unable to open %1: %2").arg(chipPath, errnoString(err));
		if (err == EACCES || err == EPERM) {
			error += QLatin1Char(' ')
					 + GpioPtt::tr("(Make sure your user is allowed to access the GPIO chip, e.g. by being a member "
								   "of the \"gpio\" group.)");
		}
		return -1;
	}

	gpiochip_info chipInfo;
	std::memset(&chipInfo, 0, sizeof(chipInfo));
	if (retryingIoctl(chipFd, GPIO_GET_CHIPINFO_IOCTL, &chipInfo) < 0) {
		const int err = errno;
		::close(chipFd);
		error = GpioPtt::tr("%1 does not seem to be a GPIO chip: %2").arg(chipPath, errnoString(err));
		return -1;
	}
	if (static_cast< unsigned int >(line) >= chipInfo.lines) {
		::close(chipFd);
		error = GpioPtt::tr("GPIO chip %1 (%2) only has %3 lines, line %4 does not exist")
					.arg(chipPath, QString::fromLatin1(chipInfo.label))
					.arg(chipInfo.lines)
					.arg(line);
		return -1;
	}

	request.offsets[0] = static_cast< __u32 >(line);
	request.num_lines  = 1;

	if (retryingIoctl(chipFd, GPIO_V2_GET_LINE_IOCTL, &request) < 0) {
		const int err = errno;
		::close(chipFd);
		error = GpioPtt::tr("Unable to request GPIO line %1 on %2: %3").arg(line).arg(chipPath, errnoString(err));
		if (err == EBUSY) {
			error +=
				QLatin1Char(' ') + GpioPtt::tr("(The line is already in use by another program or kernel driver.)");
		} else if (err == EINVAL) {
			error += QLatin1Char(' ')
					 + GpioPtt::tr("(The kernel or GPIO driver rejected the configuration - maybe the selected bias "
								   "or debounce setting is not supported, or the kernel is older than 5.10.)");
		}
		return -1;
	}
	::close(chipFd);

	qInfo("GpioPtt: Requested %s line %d (chip label: %s)", qPrintable(chipPath), line, chipInfo.label);

	return request.fd;
}
} // namespace

GpioPtt::GpioPtt(QObject *parent) : QObject(parent) {
}

GpioPtt::~GpioPtt() {
	// Do not touch MainWindow here: we might be destroyed as part of its destruction.
	m_active = false;
	closeInput();
}

GpioPtt::State GpioPtt::state() const {
	return m_state;
}

QString GpioPtt::errorString() const {
	return m_error;
}

void GpioPtt::reconfigure() {
	configure(Global::get().s);
}

void GpioPtt::configure(const Settings &settings) {
	// Release PTT in case we are currently holding it, then drop the old line
	setActive(false);
	closeInput();

	if (settings.bGpioPttEnabled) {
		openInput(settings);
	} else {
		setState(State::Disabled);
	}
}

void GpioPtt::openInput(const Settings &settings) {
	const QString chipPath = settings.qsGpioChip.trimmed();
	const int line         = settings.iGpioPttLine;
	m_description          = tr("%1, line %2").arg(chipPath).arg(line);

	gpio_v2_line_request request;
	std::memset(&request, 0, sizeof(request));
	std::strncpy(request.consumer, GPIO_PTT_CONSUMER, sizeof(request.consumer) - 1);

	__u64 flags = GPIO_V2_LINE_FLAG_INPUT | GPIO_V2_LINE_FLAG_EDGE_RISING | GPIO_V2_LINE_FLAG_EDGE_FALLING;
	if (settings.bGpioPttActiveLow) {
		// With this flag the kernel reports logical values/edges, i.e. "rising" == becoming active (pressed)
		flags |= GPIO_V2_LINE_FLAG_ACTIVE_LOW;
	}
	switch (settings.gpioPttBias) {
		case Settings::GpioBiasPullUp:
			flags |= GPIO_V2_LINE_FLAG_BIAS_PULL_UP;
			break;
		case Settings::GpioBiasPullDown:
			flags |= GPIO_V2_LINE_FLAG_BIAS_PULL_DOWN;
			break;
		case Settings::GpioBiasDisabled:
			flags |= GPIO_V2_LINE_FLAG_BIAS_DISABLED;
			break;
	}
	request.config.flags = flags;

	if (settings.iGpioPttDebounceMs > 0) {
		// If the GPIO controller has no hardware debounce, the kernel falls back to software debouncing
		request.config.num_attrs                        = 1;
		request.config.attrs[0].mask                    = 1; // applies to the first (and only) requested line
		request.config.attrs[0].attr.id                 = GPIO_V2_LINE_ATTR_ID_DEBOUNCE;
		request.config.attrs[0].attr.debounce_period_us = static_cast< __u32 >(settings.iGpioPttDebounceMs) * 1000;
	}

	QString error;
	const int fd = requestLine(chipPath, line, request, error);
	if (fd < 0) {
		setError(error);
		return;
	}
	m_fd = fd;

	const int fdFlags = ::fcntl(m_fd, F_GETFL);
	if (fdFlags >= 0) {
		::fcntl(m_fd, F_SETFL, fdFlags | O_NONBLOCK);
	}

	gpio_v2_line_values values;
	std::memset(&values, 0, sizeof(values));
	values.mask       = 1;
	bool initialValue = false;
	if (retryingIoctl(m_fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &values) < 0) {
		qWarning("GpioPtt: Unable to read initial value of GPIO line: %s", std::strerror(errno));
	} else {
		initialValue = (values.bits & 1) != 0;
	}

	m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
	connect(m_notifier, &QSocketNotifier::activated, this, &GpioPtt::onActivated);

	qInfo("GpioPtt: PTT input on %s line %d, active-%s, bias %d, debounce %d ms", qPrintable(chipPath), line,
		  settings.bGpioPttActiveLow ? "low" : "high", static_cast< int >(settings.gpioPttBias),
		  settings.iGpioPttDebounceMs);

	setState(State::Released);

	if (initialValue) {
		Log::logOrDefer(Log::Warning, tr("GPIO Push-to-Talk: %1 is already active, transmitting until it is released. "
										 "If this is not intended, check the \"active low\" and bias settings.")
										  .arg(m_description.toHtmlEscaped()));
		setActive(true);
	}
}

void GpioPtt::onActivated() {
	std::array< gpio_v2_line_event, 16 > events;

	while (m_fd >= 0) {
		const ssize_t bytes = ::read(m_fd, events.data(), sizeof(events));
		if (bytes < 0) {
			const int err = errno;
			if (err == EINTR) {
				continue;
			}
			if (err == EAGAIN || err == EWOULDBLOCK) {
				break;
			}

			setActive(false);
			closeInput();
			setError(tr("Reading GPIO events failed: %1").arg(errnoString(err)));
			return;
		}
		if (bytes == 0) {
			break;
		}

		const std::size_t count = static_cast< std::size_t >(bytes) / sizeof(gpio_v2_line_event);
		for (std::size_t i = 0; i < count; ++i) {
			// Thanks to GPIO_V2_LINE_FLAG_ACTIVE_LOW (if set) the edge IDs refer to logical values
			setActive(events[i].id == GPIO_V2_LINE_EVENT_RISING_EDGE);
		}

		if (static_cast< std::size_t >(bytes) < sizeof(events)) {
			// Buffer was not filled completely -> no more pending events
			break;
		}
	}
}

void GpioPtt::closeInput() {
	if (m_notifier) {
		m_notifier->setEnabled(false);
		delete m_notifier;
		m_notifier = nullptr;
	}
	if (m_fd >= 0) {
		::close(m_fd);
		m_fd = -1;
	}
}

void GpioPtt::setActive(bool active) {
	if (active == m_active) {
		return;
	}
	m_active = active;

	if (Global::get().mw) {
		// Same code path as a held Push-to-Talk global shortcut
		Global::get().mw->on_PushToTalk_triggered(active, QVariant());
	}

	if (m_fd >= 0) {
		setState(active ? State::Pressed : State::Released);
	}
}

void GpioPtt::setError(const QString &message) {
	m_error = message;
	qWarning("GpioPtt: %s", qPrintable(message));
	Log::logOrDefer(Log::Warning, tr("GPIO Push-to-Talk: %1").arg(message.toHtmlEscaped()));
	setState(State::Error, message);
}

void GpioPtt::setState(State state, const QString &message) {
	if (state != State::Error) {
		m_error.clear();
	}
	m_state = state;
	emit stateChanged(state, message);
}

QList< QPair< QString, QString > > GpioPtt::availableChips() {
	QList< QPair< QString, QString > > chips;

	const QDir devDir(QLatin1String("/dev"));
	QStringList entries = devDir.entryList({ QLatin1String("gpiochip*") }, QDir::System | QDir::Files, QDir::Name);
	// Sort numerically (gpiochip10 after gpiochip2)
	std::sort(entries.begin(), entries.end(), [](const QString &lhs, const QString &rhs) {
		const QString prefix = QLatin1String("gpiochip");
		return lhs.mid(prefix.size()).toInt() < rhs.mid(prefix.size()).toInt();
	});

	for (const QString &entry : entries) {
		const QString path = devDir.absoluteFilePath(entry);
		QString description;

		const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_CLOEXEC);
		if (fd >= 0) {
			gpiochip_info info;
			std::memset(&info, 0, sizeof(info));
			if (retryingIoctl(fd, GPIO_GET_CHIPINFO_IOCTL, &info) == 0) {
				description = QString::fromLatin1("%1 [%2] (%3 lines)")
								  .arg(QString::fromLatin1(info.name), QString::fromLatin1(info.label))
								  .arg(info.lines);
			}
			::close(fd);
		} else {
			description = errnoString(errno);
		}

		chips.append({ path, description });
	}

	return chips;
}
