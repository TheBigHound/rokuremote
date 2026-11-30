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
| S | Mirror this screen, or stop |
| O | Play a video file on the Roku |
| ? | Show the shortcuts |
| Q | Quit |

## Playing a video file on a Roku

**Play file…** (or dropping a video on the window) hands the Roku a film from
this computer. The Roku plays the file itself, so it comes with its own sound
and at full quality, and the Roku's remote pauses and seeks as usual. Roku
Remote has to stay open while it plays, since the film is fetched from here.

It needs two things set up once:

- **The player channel on the Roku.** A Roku only plays what a channel hands
  it, so there is a small one in `roku-channel/`. Turn Developer Mode on with
  the Roku's remote (Home three times, Up twice, then Right, Left, Right,
  Left, Right; choose *Enable installer and restart* and set a password), then
  run `bin/install-channel <roku-ip>` and give it that password.
- **The firewall.** The Roku fetches the film on TCP port 8642. With ufw:
  `sudo ufw allow proto tcp from 192.168.0.0/16 to any port 8642`.

From a terminal, `rokuremote film.mp4` opens the window and plays that file
on the Roku it picks up. Only one Roku Remote can offer a film at a time, so
close an open window first.

The Roku decides what it can play: MP4 and MKV with H.264 or HEVC video and
AAC or Dolby audio are safe. Nothing is converted on the way.

## Mirroring the screen

**Mirror screen** puts a virtual monitor to the right of your own and casts it
over Miracast, with workspace 9 on it. A casting window opens: pick the TV
there, share the ROKU screen, and accept on the TV if it asks. **Stop
mirroring**, or closing the casting window, takes the virtual monitor away
again and brings its windows back.

- It needs Hyprland, and GNOME Network Displays from Flathub
  (`flatpak install flathub org.gnome.NetworkDisplays`).
- The TV fetches the picture from this machine on TCP port 7236, so a firewall
  has to let the local network in on that port. With ufw:
  `sudo ufw allow proto tcp from 192.168.0.0/16 to any port 7236`.
- A Roku shows the picture but plays no sound: it stays silent on the audio
  the casting program sends. Sound keeps playing on this machine.
- The same thing from a terminal is `roku-display`, `roku-display disconnect`,
  and `roku-display status`, which also says when the firewall is in the way.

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
