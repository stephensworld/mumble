// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_GPIOPTT_H_
#define MUMBLE_MUMBLE_GPIOPTT_H_

#include "Settings.h"

#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QPair>
#include <QtCore/QString>

class QSocketNotifier;

/// Push-to-Talk driven by a GPIO input line (e.g. a push button connected to a Raspberry Pi).
///
/// Uses the Linux GPIO character device uAPI v2 (<linux/gpio.h>, kernel >= 5.10) directly, without sysfs or
/// libgpiod. The input line is requested with edge detection on both edges and (optionally) bias and debounce.
/// Its file descriptor is watched with a QSocketNotifier in the main thread; every logical transition
/// (inactive -> active, active -> inactive) is forwarded to MainWindow::on_PushToTalk_triggered() - i.e. exactly the
/// same code path a held "Push-to-Talk" global shortcut uses.
class GpioPtt : public QObject {
	Q_OBJECT
	Q_DISABLE_COPY(GpioPtt)

public:
	enum class State { Disabled, Released, Pressed, Error };

	explicit GpioPtt(QObject *parent = nullptr);
	~GpioPtt() override;

	/// (Re-)configures the GPIO line from the given settings: closes a previously opened line (releasing PTT if
	/// it was held by us) and opens the configured line if enabled.
	void configure(const Settings &settings);

	State state() const;
	/// Human readable error message (only meaningful if state() == State::Error)
	QString errorString() const;

	/// Lists the GPIO chip character devices (/dev/gpiochip*) with their kernel name and label.
	/// The first entry of each pair is the device path, the second one a description.
	static QList< QPair< QString, QString > > availableChips();

signals:
	void stateChanged(GpioPtt::State state, const QString &message);

public slots:
	/// Re-reads Global::get().s and calls configure() with it
	void reconfigure();

private slots:
	void onActivated();

private:
	void openInput(const Settings &settings);
	void closeInput();
	void setActive(bool active);
	void setError(const QString &message);
	void setState(State state, const QString &message = QString());

	int m_fd                    = -1;
	QSocketNotifier *m_notifier = nullptr;
	bool m_active               = false;
	State m_state               = State::Disabled;
	QString m_error;
	QString m_description;
};

#endif // MUMBLE_MUMBLE_GPIOPTT_H_
