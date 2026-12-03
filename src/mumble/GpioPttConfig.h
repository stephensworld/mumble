// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#ifndef MUMBLE_MUMBLE_GPIOPTTCONFIG_H_
#define MUMBLE_MUMBLE_GPIOPTTCONFIG_H_

#include "GpioPtt.h"

#include <QtWidgets/QGroupBox>

class QCheckBox;
class QComboBox;
class QLabel;
class QSpinBox;
struct Settings;

/// Group box with the GPIO Push-to-Talk / talk output settings. Embedded into the "Audio Input" config page.
class GpioPttConfigWidget : public QGroupBox {
	Q_OBJECT
	Q_DISABLE_COPY(GpioPttConfigWidget)

public:
	explicit GpioPttConfigWidget(QWidget *parent = nullptr);

	void load(const Settings &settings);
	void save(Settings &settings) const;

private slots:
	void updateEnabledState();
	void updateChipInfo();
	void onInputStateChanged(GpioPtt::State state, const QString &message);
	void onOutputStateChanged(GpioPtt::OutputState state, const QString &message);

private:
	void populateChips();

	QCheckBox *m_enable       = nullptr;
	QComboBox *m_chip         = nullptr;
	QLabel *m_chipInfo        = nullptr;
	QSpinBox *m_line          = nullptr;
	QCheckBox *m_activeLow    = nullptr;
	QComboBox *m_bias         = nullptr;
	QSpinBox *m_debounce      = nullptr;
	QLabel *m_status          = nullptr;
	QCheckBox *m_outEnable    = nullptr;
	QSpinBox *m_outLine       = nullptr;
	QCheckBox *m_outActiveLow = nullptr;
	QLabel *m_outStatus       = nullptr;
};

#endif // MUMBLE_MUMBLE_GPIOPTTCONFIG_H_
