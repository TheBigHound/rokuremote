# Roku Remote

A remote control for the Rokus and LG webOS TVs on your network, as a small
Omarchy desktop app. It finds every one on your Wi-Fi, shows what's playing,
launches channels and apps, and sends typed text to search boxes. No account
and no cloud: it talks straight to the Roku over its local control port (8060),
or to the LG TV over its control socket (3001, or 3000 on older sets).

## Build and install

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
| R | Look for TVs again |
| ? | Show the shortcuts |
| Q | Quit |

## If a Roku refuses

A Roku set to *Limited* network access rejects button presses. With its own
remote, open Settings > System > Advanced system settings > Control by mobile
apps > Network access and choose Default. The app says so in the window while
a Roku is locked, and unlocks by itself afterwards.

## LG TVs

An LG TV has to agree once before it takes orders. Pick it in the list, press
**Pair**, and choose Yes on the TV's own screen; the app keeps the key the TV
hands back and connects by itself from then on. Looking for TVs never makes a
prompt appear: only Pair does.

- The TV needs network control switched on. Depending on the year it is
  called *LG Connect Apps* (Settings > Network) or *IP Control* / *Mobile TV
  On* (Settings > General > Devices > External Devices).
- Power switches the TV off over the network and back on with a Wake-on-LAN
  packet, which the TV only listens for if *Turn on via Wi-Fi* (or *Mobile TV
  On*) is enabled. The app learns the address to wake the first time it
  connects while the TV is on.
- Play and Pause are separate buttons, as on LG's remote; Space takes turns.
- Typed text goes into whatever text box is open on the TV, all at once. With
  no text box open there is nowhere for it to go, and the app says so.
- Instant replay, Search, and Find my remote are Roku keys and do nothing on
  an LG; it gets Settings, Info, and Exit instead.
