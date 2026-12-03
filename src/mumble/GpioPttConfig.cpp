// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

#include "GpioPttConfig.h"

#include "MainWindow.h"
#include "Settings.h"
#include "Global.h"

#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QVBoxLayout>

GpioPttConfigWidget::GpioPttConfigWidget(QWidget *parent) : QGroupBox(parent) {
	setObjectName(QLatin1String("qgbGpioPtt"));
	setTitle(tr("GPIO Push-to-Talk"));

	auto *layout = new QFormLayout(this);

	m_enable = new QCheckBox(tr("Enable Push-to-Talk via GPIO input"), this);
	m_enable->setObjectName(QLatin1String("qcbGpioPttEnabled"));
	m_enable->setToolTip(tr("Transmit while the GPIO input line is active, exactly like holding the Push-to-Talk "
							"shortcut. Works in every transmission mode."));
	layout->addRow(m_enable);

	m_chip = new QComboBox(this);
	m_chip->setObjectName(QLatin1String("qcbGpioChip"));
	m_chip->setEditable(true);
	m_chip->setInsertPolicy(QComboBox::NoInsert);
	m_chip->setToolTip(tr("GPIO chip character device. On a Raspberry Pi the 40-pin header usually is "
						  "/dev/gpiochip0 (check with \"gpioinfo\")."));
	layout->addRow(tr("GPIO chip"), m_chip);

	m_chipInfo = new QLabel(this);
	m_chipInfo->setWordWrap(true);
	layout->addRow(QString(), m_chipInfo);

	m_line = new QSpinBox(this);
	m_line->setObjectName(QLatin1String("qsbGpioPttLine"));
	m_line->setRange(0, 1023);
	m_line->setToolTip(tr("Line offset on the chip. On a Raspberry Pi this is the BCM GPIO number (17 = pin 11)."));
	layout->addRow(tr("Input line"), m_line);

	m_activeLow = new QCheckBox(tr("Active low (button connects the line to GND)"), this);
	m_activeLow->setObjectName(QLatin1String("qcbGpioPttActiveLow"));
	layout->addRow(QString(), m_activeLow);

	m_bias = new QComboBox(this);
	m_bias->setObjectName(QLatin1String("qcbGpioPttBias"));
	m_bias->addItem(tr("Disabled (external resistor)"), static_cast< int >(Settings::GpioBiasDisabled));
	m_bias->addItem(tr("Pull-up"), static_cast< int >(Settings::GpioBiasPullUp));
	m_bias->addItem(tr("Pull-down"), static_cast< int >(Settings::GpioBiasPullDown));
	layout->addRow(tr("Bias"), m_bias);

	m_debounce = new QSpinBox(this);
	m_debounce->setObjectName(QLatin1String("qsbGpioPttDebounce"));
	m_debounce->setRange(0, 1000);
	m_debounce->setSuffix(tr(" ms"));
	m_debounce->setSpecialValueText(tr("Off"));
	m_debounce->setToolTip(tr("Debounce period handled by the kernel (0 = off)"));
	layout->addRow(tr("Debounce"), m_debounce);

	m_status = new QLabel(this);
	m_status->setObjectName(QLatin1String("qlGpioPttStatus"));
	m_status->setWordWrap(true);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addRow(tr("Status"), m_status);

	auto *hint = new QLabel(tr("Your user needs access to the GPIO chip (e.g. membership in the group \"gpio\"). "
							   "Changes take effect when the settings are applied."),
							this);
	hint->setWordWrap(true);
	layout->addRow(hint);

	populateChips();

	connect(m_enable, &QCheckBox::toggled, this, &GpioPttConfigWidget::updateEnabledState);
	connect(m_chip, &QComboBox::currentTextChanged, this, &GpioPttConfigWidget::updateChipInfo);

	GpioPtt *gpio = Global::get().mw ? Global::get().mw->gpioPtt : nullptr;
	if (gpio) {
		connect(gpio, &GpioPtt::stateChanged, this, &GpioPttConfigWidget::onInputStateChanged);
		onInputStateChanged(gpio->state(), gpio->errorString());
	} else {
		m_status->setText(tr("Not available"));
	}

	updateEnabledState();
}

void GpioPttConfigWidget::populateChips() {
	const QString current = m_chip->currentText();

	m_chip->clear();
	for (const auto &chip : GpioPtt::availableChips()) {
		m_chip->addItem(chip.first, chip.second);
		m_chip->setItemData(m_chip->count() - 1, chip.second, Qt::ToolTipRole);
	}

	if (!current.isEmpty()) {
		m_chip->setEditText(current);
	}
	updateChipInfo();
}

void GpioPttConfigWidget::load(const Settings &settings) {
	m_enable->setChecked(settings.bGpioPttEnabled);

	const int chipIndex = m_chip->findText(settings.qsGpioChip);
	if (chipIndex >= 0) {
		m_chip->setCurrentIndex(chipIndex);
	} else {
		m_chip->setEditText(settings.qsGpioChip);
	}

	m_line->setValue(settings.iGpioPttLine);
	m_activeLow->setChecked(settings.bGpioPttActiveLow);
	const int biasIndex = m_bias->findData(static_cast< int >(settings.gpioPttBias));
	m_bias->setCurrentIndex(biasIndex >= 0 ? biasIndex : 0);
	m_debounce->setValue(settings.iGpioPttDebounceMs);

	updateChipInfo();
	updateEnabledState();
}

void GpioPttConfigWidget::save(Settings &settings) const {
	settings.bGpioPttEnabled    = m_enable->isChecked();
	settings.qsGpioChip         = m_chip->currentText().trimmed();
	settings.iGpioPttLine       = m_line->value();
	settings.bGpioPttActiveLow  = m_activeLow->isChecked();
	settings.gpioPttBias        = static_cast< Settings::GpioBias >(m_bias->currentData().toInt());
	settings.iGpioPttDebounceMs = m_debounce->value();
}

void GpioPttConfigWidget::updateEnabledState() {
	const bool enabled = m_enable->isChecked();

	m_chip->setEnabled(enabled);
	m_line->setEnabled(enabled);
	m_activeLow->setEnabled(enabled);
	m_bias->setEnabled(enabled);
	m_debounce->setEnabled(enabled);
}

void GpioPttConfigWidget::updateChipInfo() {
	const int index = m_chip->findText(m_chip->currentText());
	if (index >= 0) {
		m_chipInfo->setText(m_chip->itemData(index).toString());
	} else if (m_chip->count() == 0) {
		m_chipInfo->setText(tr("No GPIO chips found in /dev"));
	} else {
		m_chipInfo->clear();
	}
}

void GpioPttConfigWidget::onInputStateChanged(GpioPtt::State state, const QString &message) {
	switch (state) {
		case GpioPtt::State::Disabled:
			m_status->setText(tr("Disabled"));
			break;
		case GpioPtt::State::Released:
			m_status->setText(tr("Released"));
			break;
		case GpioPtt::State::Pressed:
			m_status->setText(tr("Pressed (transmitting)"));
			break;
		case GpioPtt::State::Error:
			m_status->setText(tr("Error: %1").arg(message));
			break;
	}
}
