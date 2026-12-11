# Roku Remote for Windows 11

A native WPF desktop version of this repository's Roku remote. It talks directly
to your Roku over HTTP port 8060; no account or cloud service is involved.

## Run

Open `RokuRemote.exe` in the published `artifacts/win-x64` folder. The portable,
self-contained build needs no installer, administrator access, or .NET runtime.
Keep the included license with copies you distribute. The app is unsigned.

Choose **Find Rokus**, or enter the Roku's IP address from **Settings → Network →
About** and click **Connect by IP**. Your PC and Roku must be on the same local
network. The last selected IP is saved in `%LOCALAPPDATA%/RokuRemote/last-device.txt`
and reconnected on startup. **Keep on top** keeps the window above other apps.

Automatic discovery checks private IPv4 addresses in each active physical LAN
adapter's local /24, respecting narrower subnet masks and excluding known virtual
and VPN adapters. For larger networks, or if discovery misses a sleeping Roku,
use its IP address directly. Guest Wi-Fi isolation and VPN routing may prevent
connections. Manual connection accepts private IPv4 addresses only.

## Controls

The window includes navigation, playback, channel launching, and text entry.
Open a text field on the TV before sending text. Some channels do not support
Roku text entry. Volume and power are enabled for Roku TVs, and Find Remote is
enabled only when the Roku reports support. A powered-off TV must support network
standby / Fast TV Start to respond to network power commands.

| Key | Action |
| --- | --- |
| Arrows / Enter | Move / OK |
| Esc / Backspace | Back |
| H / Space | Home / Play-pause |
| , / . / I | Rewind / Forward / Replay |
| - / + / M | Volume down / up / mute |
| * / / | Options / Search |
| T / F / R | Text entry / Find remote / Rescan |

Shortcuts pause while editing text or choosing a device. Esc exits text entry.
Focused buttons retain normal Enter/Space activation; Tab navigates controls.

If Roku refuses commands, open **Settings → System → Advanced system settings →
Control by mobile apps → Network access** on the TV and choose **Default**.

## Build and test

Install a stable .NET 10 SDK on Windows (`winget install --id Microsoft.DotNet.SDK.10 --exact`),
then run from the repository root. `global.json` selects .NET 10 and permits newer
stable .NET 10 feature bands. The scripts automatically find a compatible SDK on
PATH or in `.tools/dotnet`; a runtime-only installation produces setup guidance.

```powershell
powershell -ExecutionPolicy Bypass -File windows/check.ps1
powershell -ExecutionPolicy Bypass -File windows/build.ps1
```

For Windows on ARM, pass `-Runtime win-arm64` to the build script. For an SDK
outside PATH, pass `-Dotnet C:/path/to/dotnet.exe`. Build outputs go to
`artifacts/<runtime>`. If that executable is running, close it or pass
`-OutputDirectory artifacts/preview` to publish a separate copy. The existing
Linux Qt application remains in `src/`.

The build script runs protocol and UI smoke tests before publishing and stops
on failure. The UI test creates and closes a real WPF window, checks essential
controls and invalid-IP feedback, and avoids automatic discovery or saved settings.
It requires a Windows desktop session. Delayed HTTP tests cover command ordering
and cancellation of in-flight text and queued commands during device switching.

GitHub Actions runs Windows tests/publishing and Linux Qt builds/tests on pushes
and pull requests. After a successful Windows job, download `RokuRemote-win-x64`
from the workflow run's **Artifacts** section and extract the ZIP. These are CI
artifacts, not permanent GitHub Releases. To enforce passing checks before merging,
configure the `Windows tests and portable build` and `Linux Qt build and tests`
checks as required in your GitHub branch rules.

The protocol tests use a simulated HTTP handler; real TV behavior and network
discovery still require a Roku on the local network.
