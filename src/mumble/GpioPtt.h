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

/// GPIO integration for e.g. a Raspberry Pi:
///  - Push-to-Talk driven by a GPIO input line (push button)
///  - an optional GPIO output line that is active while somebody else is talking (LED, relay, ...)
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
	enum class OutputState { Disabled, Inactive, Active, Error };

	explicit GpioPtt(QObject *parent = nullptr);
	~GpioPtt() override;

	/// (Re-)configures the GPIO lines from the given settings: closes previously opened lines (releasing PTT if
	/// it was held by us, switching the output off) and opens the configured lines if enabled.
	void configure(const Settings &settings);

	State state() const;
	OutputState outputState() const;
	/// Human readable error message of the PTT input (only meaningful if state() == State::Error)
	QString errorString() const;
	/// Human readable error message of the talk output (only meaningful if outputState() == OutputState::Error)
	QString outputErrorString() const;

	/// Lists the GPIO chip character devices (/dev/gpiochip*) with their kernel name and label.
	/// The first entry of each pair is the device path, the second one a description.
	static QList< QPair< QString, QString > > availableChips();

signals:
	void stateChanged(GpioPtt::State state, const QString &message);
	void outputStateChanged(GpioPtt::OutputState state, const QString &message);

public slots:
	/// Re-reads Global::get().s and calls configure() with it
	void reconfigure();
	/// Recomputes whether any other user is talking and updates the output line accordingly.
	/// Connected to ClientUser::talkingStateChanged of every user as well as to connect/disconnect signals.
	void updateTalkOutput();

private slots:
	void onActivated();

private:
	void openInput(const Settings &settings);
	void openOutput(const Settings &settings);
	void closeInput();
	void closeOutput();
	void setActive(bool active);
	void setOutputActive(bool active, bool force = false);
	void setError(const QString &message);
	void setOutputError(const QString &message);
	void setState(State state, const QString &message = QString());
	void setOutputState(OutputState state, const QString &message = QString());

	// PTT input
	int m_fd                    = -1;
	QSocketNotifier *m_notifier = nullptr;
	bool m_active               = false;
	State m_state               = State::Disabled;
	QString m_error;
	QString m_description;

	// Talk output
	int m_outFd            = -1;
	bool m_outActive       = false;
	OutputState m_outState = OutputState::Disabled;
	QString m_outError;
};

#endif // MUMBLE_MUMBLE_GPIOPTT_H_
