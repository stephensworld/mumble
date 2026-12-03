// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// GPIO Push-to-Talk plugin:
//  - a GPIO input line held active makes the local user transmit (via the microphone activation overwrite)
//  - a GPIO output line is active while any other user is talking, whispering or shouting

// Only API v1.0 functions are needed; selecting 1.0 lets Mumble 1.4 load the plugin as well.
#define MUMBLE_PLUGIN_API_MAJOR_MACRO 1
#define MUMBLE_PLUGIN_API_MINOR_MACRO 0
#define MUMBLE_PLUGIN_API_PATCH_MACRO 0
#include "MumblePlugin.h"

#include "Config.h"
#include "GpioLine.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace {
constexpr const char *PLUGIN_NAME     = "GPIO Push-to-Talk";
constexpr const char *PTT_CONSUMER    = "mumble-ptt";
constexpr const char *OUTPUT_CONSUMER = "mumble-talking";
// Retry interval for API requests that timed out (Mumble's main thread was busy for more than 800 ms)
constexpr int RETRY_INTERVAL_MS = 100;

MumbleAPI g_api;
mumble_plugin_id_t g_id = 0;
Config g_config;

// PTT input: the fd is owned by the worker thread while it runs
int g_inputFd = -1;
int g_stopFd  = -1;
std::thread g_inputThread;
// Whether Mumble currently has the microphone activation overwrite set on our behalf
std::atomic_bool g_overwriteActive{ false };

// Talk output: only touched from Mumble's main thread (init, shutdown and event callbacks)
int g_outputFd                        = -1;
bool g_outputOn                       = false;
bool g_localKnown                     = false;
mumble_connection_t g_localConnection = -1;
mumble_userid_t g_localUser           = 0;
std::set< mumble_userid_t > g_talkingUsers;

void log(const std::string &message) {
	std::fprintf(stderr, "[%s] %s\n", PLUGIN_NAME, message.c_str());
	if (g_api.log) {
		// Blocks until Mumble's main thread has handled it (at most ~800 ms when called from the worker thread)
		g_api.log(g_id, message.c_str());
	}
}

bool requestTransmission(bool active, mumble_error_t &result) {
	result = g_api.requestMicrophoneActivationOvewrite(g_id, active);
	if (result == MUMBLE_STATUS_OK) {
		g_overwriteActive.store(active);
		return true;
	}
	return false;
}

void inputThreadMain(bool initiallyActive) {
	bool desired       = initiallyActive;
	bool applied       = false;
	bool loggedFailure = false;
	int inputFd        = g_inputFd;

	for (;;) {
		if (desired != applied) {
			mumble_error_t result;
			if (requestTransmission(desired, result)) {
				applied       = desired;
				loggedFailure = false;
			} else if (result != MUMBLE_EC_API_REQUEST_TIMEOUT && !loggedFailure) {
				log(std::string("Unable to change microphone activation: ") + mumble_errorMessage(result));
				loggedFailure = true;
			}
		}

		pollfd fds[2] = { { inputFd, POLLIN, 0 }, { g_stopFd, POLLIN, 0 } };
		const int ret = ::poll(fds, 2, desired != applied ? RETRY_INTERVAL_MS : -1);
		if (ret < 0) {
			if (errno == EINTR) {
				continue;
			}
			log(std::string("poll() failed: ") + std::strerror(errno));
			break;
		}
		if (fds[1].revents) {
			break;
		}
		if (inputFd >= 0 && fds[0].revents) {
			std::string error;
			const int value = gpio::readEdges(inputFd, error);
			if (value == -1) {
				log("PTT input: " + error + " - input disabled");
				// Stop transmitting and ignore the line from now on (poll ignores negative fds)
				inputFd = -1;
				desired = false;
			} else if (value >= 0) {
				desired = value == 1;
			}
		}
	}
}

void setOutput(bool active) {
	if (g_outputFd < 0 || active == g_outputOn) {
		return;
	}
	std::string error;
	if (!gpio::setValue(g_outputFd, active, error)) {
		log("Talk output: " + error + " - output disabled");
		::close(g_outputFd);
		g_outputFd = -1;
		g_outputOn = false;
		return;
	}
	g_outputOn = active;
}

void resetTalkingUsers() {
	g_talkingUsers.clear();
	g_localKnown = false;
	setOutput(false);
}

bool isLocalUser(mumble_connection_t connection, mumble_userid_t userID) {
	if (!g_localKnown || g_localConnection != connection) {
		mumble_userid_t localUser = 0;
		if (g_api.getLocalUserID(g_id, connection, &localUser) != MUMBLE_STATUS_OK) {
			return false;
		}
		g_localUser       = localUser;
		g_localConnection = connection;
		g_localKnown      = true;
	}
	return userID == g_localUser;
}

void openOutput() {
	if (g_config.outLine < 0) {
		return;
	}
	const std::string chip = g_config.outChip.empty() ? g_config.chip : g_config.outChip;
	if (chip == g_config.chip && g_config.outLine == g_config.pttLine) {
		log("Talk output: the output line must differ from the PTT input line - output disabled");
		return;
	}
	std::string error;
	g_outputFd = gpio::requestOutput(chip, g_config.outLine, g_config.outActiveLow, OUTPUT_CONSUMER, error);
	if (g_outputFd < 0) {
		log("Talk output: " + error);
		return;
	}
	g_outputOn = false;
	log("Talk output on " + chip + " line " + std::to_string(g_config.outLine) + ", active-"
		+ (g_config.outActiveLow ? "low" : "high"));
}

void openInput() {
	if (g_config.pttLine < 0) {
		return;
	}
	std::string error;
	g_inputFd = gpio::requestInput(g_config.chip, g_config.pttLine, g_config.pttActiveLow, g_config.pttBias,
								   g_config.pttDebounceMs, PTT_CONSUMER, error);
	if (g_inputFd < 0) {
		log("PTT input: " + error);
		return;
	}

	g_stopFd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	if (g_stopFd < 0) {
		log(std::string("eventfd() failed: ") + std::strerror(errno));
		::close(g_inputFd);
		g_inputFd = -1;
		return;
	}

	const bool initiallyActive = gpio::getValue(g_inputFd) == 1;
	log("PTT input on " + g_config.chip + " line " + std::to_string(g_config.pttLine) + ", active-"
		+ (g_config.pttActiveLow ? "low" : "high") + ", debounce " + std::to_string(g_config.pttDebounceMs) + " ms");
	if (initiallyActive) {
		log("PTT input is already active, transmitting until it is released. If this is not intended, check "
			"ptt_active_low and ptt_bias.");
	}

	g_inputThread = std::thread(inputThreadMain, initiallyActive);
}

void checkTransmissionMode() {
	if (g_inputFd < 0) {
		return;
	}
	if (g_config.forcePttMode) {
		if (g_api.requestLocalUserTransmissionMode(g_id, MUMBLE_TM_PUSH_TO_TALK) == MUMBLE_STATUS_OK) {
			log("Switched transmission mode to Push-to-Talk (force_ptt_mode = true)");
		}
		return;
	}
	mumble_transmission_mode_t mode;
	if (g_api.getLocalUserTransmissionMode(g_id, &mode) == MUMBLE_STATUS_OK && mode != MUMBLE_TM_PUSH_TO_TALK) {
		log("Note: your transmission mode is not Push-to-Talk, so Mumble also transmits while the GPIO input is "
			"inactive. Select Push-to-Talk in the audio settings or set force_ptt_mode = true.");
	}
}
} // namespace

mumble_error_t mumble_init(mumble_plugin_id_t pluginID) {
	g_id = pluginID;

	g_config = Config();
	std::vector< std::string > warnings;
	const std::string path = defaultConfigPath();
	if (loadConfig(path, g_config, warnings)) {
		log("Using configuration " + path);
	} else {
		log("No configuration file " + path + " found, using defaults");
	}
	for (const std::string &warning : warnings) {
		log(warning);
	}

	openOutput();
	openInput();
	checkTransmissionMode();

	return MUMBLE_STATUS_OK;
}

void mumble_shutdown() {
	if (g_inputThread.joinable()) {
		const uint64_t one = 1;
		if (::write(g_stopFd, &one, sizeof(one)) < 0) {
			std::fprintf(stderr, "[%s] Unable to stop GPIO thread: %s\n", PLUGIN_NAME, std::strerror(errno));
		}
		// The worker might be blocked in an API call that waits for this (main) thread - those time out after
		// ~800 ms, so this join cannot dead-lock.
		g_inputThread.join();
	}
	if (g_overwriteActive.load()) {
		// Called from the main thread, so this is executed synchronously
		g_api.requestMicrophoneActivationOvewrite(g_id, false);
		g_overwriteActive.store(false);
	}
	if (g_inputFd >= 0) {
		::close(g_inputFd);
		g_inputFd = -1;
	}
	if (g_stopFd >= 0) {
		::close(g_stopFd);
		g_stopFd = -1;
	}

	resetTalkingUsers();
	if (g_outputFd >= 0) {
		::close(g_outputFd);
		g_outputFd = -1;
	}
}

MumbleStringWrapper mumble_getName() {
	return { PLUGIN_NAME, std::strlen(PLUGIN_NAME), false };
}

mumble_version_t mumble_getAPIVersion() {
	return MUMBLE_PLUGIN_API_VERSION;
}

void mumble_registerAPIFunctions(void *apiStruct) {
	g_api = MUMBLE_API_CAST(apiStruct);
}

void mumble_releaseResource(const void *) {
	// All strings handed to Mumble are static
}

mumble_version_t mumble_getVersion() {
	return { 0, 1, 0 };
}

MumbleStringWrapper mumble_getAuthor() {
	static const char author[] = "stephensworld (DL4STE)";
	return { author, std::strlen(author), false };
}

MumbleStringWrapper mumble_getDescription() {
	static const char description[] =
		"Push-to-Talk via a Linux GPIO input line and an \"others talking\" GPIO output line (e.g. on a Raspberry "
		"Pi). Configured via ~/.config/mumble-gpio-ptt.conf.";
	return { description, std::strlen(description), false };
}

uint32_t mumble_getFeatures() {
	return MUMBLE_FEATURE_NONE;
}

uint32_t mumble_deactivateFeatures(uint32_t features) {
	return features;
}

void mumble_onServerConnected(mumble_connection_t) {
	resetTalkingUsers();
}

void mumble_onServerDisconnected(mumble_connection_t) {
	resetTalkingUsers();
}

void mumble_onUserRemoved(mumble_connection_t, mumble_userid_t userID) {
	g_talkingUsers.erase(userID);
	setOutput(!g_talkingUsers.empty());
}

void mumble_onUserTalkingStateChanged(mumble_connection_t connection, mumble_userid_t userID,
									  mumble_talking_state_t talkingState) {
	if (isLocalUser(connection, userID)) {
		return;
	}

	switch (talkingState) {
		case MUMBLE_TS_TALKING:
		case MUMBLE_TS_WHISPERING:
		case MUMBLE_TS_SHOUTING:
			g_talkingUsers.insert(userID);
			break;
		default:
			g_talkingUsers.erase(userID);
			break;
	}
	setOutput(!g_talkingUsers.empty());
}
