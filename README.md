# Roku Remote

A remote control for the Rokus on your network, with native Windows 11 and Omarchy desktop apps.
It finds every Roku on your Wi-Fi, shows what's playing, launches channels, and
sends typed text to search boxes. No account and no cloud: it talks straight to
the Roku over its local control port (8060).

## Windows 11

See [Windows setup and build instructions](windows/README.md). The Windows app
includes discovery, manual IP connection, keyboard controls, channels, text entry,
and a keep-on-top option. Build a portable executable with `windows/build.ps1`.

## Linux: build and install

```sh
bin/build      # builds build/rokuremote
bin/test       # runs the tests
bin/install    # installs the package, so it shows up in the app launcher
```

## Keyboard

| Key | Does |
| --- | --- |
| Arrows | Move |
| Enter | OK |
| Backspace / Esc | Back |
| H | Home |
| Space | Play / Pause |
| , and . | Rewind / Fast forward |
| I | Instant replay |
| - + M | Volume down / up / mute |
| * | Options |
| / | Search |
| T | Type text to send (Esc leaves the box) |
| F | Find my remote |
| R | Look for Rokus again |
| ? | Show the shortcuts |
| Q | Quit |

## If a Roku refuses

A Roku set to *Limited* network access rejects button presses. With its own
remote, open Settings > System > Advanced system settings > Control by mobile
apps > Network access and choose Default. The app says so in the window while
a Roku is locked, and unlocks by itself afterwards.
