# GPIO Push-to-Talk plugin for Mumble

A Mumble plugin for Linux (e.g. a Raspberry Pi as a radio gateway) that

- makes the local user transmit while a GPIO **input** line is active (push button, radio squelch, ...), and
- drives a GPIO **output** line while any other user is talking, whispering or shouting (LED, relay, PTT of a
  transceiver, ...).

It talks to the Linux GPIO character device uAPI v2 (`/dev/gpiochipN`, kernel >= 5.10) directly, so neither
libgpiod nor sysfs is needed. It uses the Mumble plugin API 1.0.x and thus works with Mumble 1.4 and newer.

## Build

Requirements: a C++17 compiler, CMake >= 3.13 and kernel headers (on Raspberry Pi OS / Debian:
`sudo apt install build-essential cmake`). The plugin header `MumblePlugin.h` is taken from `../plugins` of this
source tree; point `-DMUMBLE_PLUGIN_INCLUDE_DIR=...` elsewhere when building outside of it.

```sh
cmake -S gpio-ptt-plugin -B build-gpio-ptt
cmake --build build-gpio-ptt
```

This produces `libgpio-ptt.so` and the installable bundle `gpio-ptt.mumble_plugin`. On 32-bit ARM the bundle
declares the library for both `armv6` (Raspberry Pi OS builds) and `armv7` (Debian armhf builds). Build on the Pi
itself (or against a matching sysroot): a library cross-compiled with a newer toolchain may need a newer glibc or
CPU instructions (ARMv7) that the target does not have.

## Install

Either open `gpio-ptt.mumble_plugin` with Mumble (double click, or `mumble gpio-ptt.mumble_plugin`), or copy
`libgpio-ptt.so` to `~/.local/share/Mumble/Mumble/Plugins/`. Then enable "GPIO Push-to-Talk" under
Settings > Plugins. Messages of the plugin (configuration used, errors) appear in Mumble's log window.

The user running Mumble needs access to the GPIO chip (on Raspberry Pi OS: member of the group `gpio`).

## Configuration

There is no settings page for plugins, so the plugin reads a `key = value` file:
`$MUMBLE_GPIO_PTT_CONFIG`, else `$XDG_CONFIG_HOME/mumble-gpio-ptt.conf`, else `~/.config/mumble-gpio-ptt.conf`.
See [mumble-gpio-ptt.conf.example](mumble-gpio-ptt.conf.example) for all keys and defaults. Without a file the PTT
input uses `/dev/gpiochip0` line 17 (active low, pull-up, 20 ms debounce) and the output is off. The file is read
when the plugin is enabled; to apply changes, disable and re-enable the plugin.

## How it works and limitations

- **Transmitting:** a thread waits for edge events on the input line and calls the API function
  `requestMicrophoneActivationOvewrite(true/false)`. This forces the microphone open like continuous transmission
  does, so:
  - Mumble should be in Push-to-Talk mode (with no key needed), otherwise it also transmits while the input is
    inactive. `force_ptt_mode = true` switches the mode when the plugin is enabled (this changes your setting).
  - It is not a real Push-to-Talk press: no Push-to-Talk audio cues, no "double push", no whisper/shout targets.
    The talking indicator of the local user works as usual.
  - The overwrite is a single flag shared by all plugins.
  - A request that times out because Mumble's main thread is busy is retried every 100 ms.
- **Output:** driven from `mumble_onUserTalkingStateChanged` (the local user is ignored). It is switched off when
  a talking user leaves, on disconnect and when the plugin is disabled or Mumble exits. The API cannot report the
  current talking state of users, so a user who is already talking when the plugin is enabled is only noticed at
  their next state change.
- If Mumble crashes or is killed, the kernel releases the lines, but the output pin may keep its last level.
