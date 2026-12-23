<p align="center">
  <img src="docs/hero.png" width="100%" alt="Steadcast: PS5 Remote Play for Windows, built for weak Wi-Fi">
</p>

<h3 align="center">Your PS5 on your PC, even when the Wi-Fi isn't on your side.</h3>

<p align="center">
  <a href="../../releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/Warhead500metalmonster/ps-stream?style=for-the-badge&label=release&color=0a7bea&labelColor=04143a"></a>
  <a href="../../releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/Warhead500metalmonster/ps-stream/total?style=for-the-badge&color=0a7bea&labelColor=04143a"></a>
  <a href="../../actions/workflows/release.yml"><img alt="Build" src="https://img.shields.io/github/actions/workflow/status/Warhead500metalmonster/ps-stream/release.yml?branch=main&style=for-the-badge&label=build&labelColor=04143a"></a>
  <a href="LICENSE"><img alt="License: AGPL-3.0" src="https://img.shields.io/badge/license-AGPL--3.0-0a7bea?style=for-the-badge&labelColor=04143a"></a>
</p>

<p align="center">
  <a href="../../releases/latest"><img src="docs/download.svg" height="56" alt="Download for Windows"></a>
</p>

<p align="center">
  Free and open source &nbsp;·&nbsp; Windows 10 and 11 &nbsp;·&nbsp; English and Turkish &nbsp;·&nbsp; No ads, no tracking
</p>

<p align="center">
  <a href="#what-it-does"><b>What it does</b></a> &nbsp;·&nbsp;
  <a href="#a-look-inside"><b>A look inside</b></a> &nbsp;·&nbsp;
  <a href="#getting-started"><b>Getting started</b></a> &nbsp;·&nbsp;
  <a href="#questions"><b>Questions</b></a> &nbsp;·&nbsp;
  <a href="#credits"><b>Credits</b></a>
</p>

<p align="center"><sub>Steadcast was called PS Stream until v2.0. The app file, its zip and its settings folder still carry the old name, so updates keep working.</sub></p>

---

## What it does

<table>
  <tr>
    <td width="33%" valign="top"><h3>🎧 Sound without the video</h3>Play on the TV and hear the game on your PC, next to Discord. The smallest stream the PS5 can send.</td>
    <td width="33%" valign="top"><h3>📶 Made for weak Wi-Fi</h3>Evens out gaps, repairs lost frames, and tells you which side of the Wi-Fi is the problem.</td>
    <td width="33%" valign="top"><h3>✨ AI upscaling</h3>RTX Video Super Resolution on NVIDIA RTX, and the app's own network on every other card.</td>
  </tr>
  <tr>
    <td valign="top"><h3>🎞️ 2x, 3x and 4x frames</h3>A 30 FPS game moves like 60, 90 or 120. The graphics card makes them, so it costs no Wi-Fi.</td>
    <td valign="top"><h3>🎮 The real DualSense feel</h3>Adaptive triggers, haptics on a cable and the light. Xbox and other gamepads work too.</td>
    <td valign="top"><h3>🕹️ Stick drift, corrected</h3>Measures how far your sticks drift and takes it off, in the app, with nothing changed in the gamepad.</td>
  </tr>
  <tr>
    <td valign="top"><h3>🖥️ Up to 1080p 60</h3>In H.264 or H.265, in a window that is easy to share on Discord.</td>
    <td valign="top"><h3>🌅 Vivid picture</h3>More depth in light, texture and pale colours, as much as you like.</td>
    <td valign="top"><h3>🔄 Updates itself</h3>From GitHub, checked against the checksum, never in the middle of a game.</td>
  </tr>
</table>

## A look inside

<p align="center">
  <img src="docs/play.png" width="100%" alt="The Play page: sound, video, picture options and quality">
</p>

<table>
  <tr>
    <td width="50%"><img src="docs/gamepad.png" alt="The Gamepad page, showing live what a DualSense sends"></td>
    <td width="50%"><img src="docs/settings.png" alt="The Settings page"></td>
  </tr>
  <tr>
    <td align="center"><sub><b>Gamepad</b>: see every press, try the triggers, correct drift</sub></td>
    <td align="center"><sub><b>Settings</b>: everything on one page</sub></td>
  </tr>
</table>

## Why

If you play on a TV and use Discord on your PC, the usual way to get game audio on the PC is to run a full Remote Play client. That wastes CPU and Wi-Fi on a video you never watch. Steadcast can skip the video.

And when you do want the picture, it is made for the Wi-Fi people really have: it asks for little, repairs what gets lost, and lets your graphics card make up for the rest.

### Which quality?

| Choice | Picture | Good for |
|---|---|---|
| **Audio only** | None | Playing on the TV, sound on the PC |
| **Lowest** | 360p, 3 Mbps | Wi-Fi that can barely keep up |
| **Low** | 540p, 8 Mbps | Weak Wi-Fi |
| **Balanced** ⭐ | 720p, 28.5 Mbps | Most people, with AI upscaling on top |
| **High** | 1080p, 30 Mbps | Good Wi-Fi |
| **Highest** | 1080p 60, 50 Mbps | A cable or very good Wi-Fi |

The numbers are caps. The PS5 sends far less, 2 to 8 Mbps at Balanced.

<details>
<summary><b>Every feature in detail</b></summary>

- **Audio-only mode.** Video isn't decoded, and the PS5 is asked for the smallest stream.
- **Video on demand.** Turn video on when you want to stream to Discord, and pick the "Steadcast - Video" window there. Press `F11` in that window, or maximize it, for full screen. In a session that started with video, turning video off only hides the window while the sound plays on, so turning it back on is instant. If the sound keeps breaking up while the video is hidden, the app connects again with sound only, which is much lighter on the Wi-Fi. Turning video on after starting with sound only reconnects, which takes about 8 seconds because the PS5 needs that long to let go of the old connection. The app opens the way you left it, so starting with video doesn't cost that wait.
- **Mini window.** Keeps the picture small in a corner, on top of your other windows. Drag it to move it, pull an edge to size it, and double-click it to go back.
- **Simple by default.** Two big buttons, an **Audio only** choice, and five quality presets from 360p at 3 Mbps to 1080p 60 FPS at 50 Mbps. To set resolution, frame rate, bitrate and codec yourself, use **Custom** or **Advanced settings**.
- **Less data for the same picture.** Where your graphics card decodes H.265, every preset uses it, which also lets the picture recover from a lost frame without stopping. The presets are **Lowest** 360p at 3 Mbps, **Low** 540p at 8 Mbps, **Balanced** 720p at 28.5 Mbps, **High** 1080p at 30 Mbps and **Highest** 1080p 60 at 50 Mbps. The bitrate is a cap: the PS5 sends far less, 2 to 8 Mbps at Balanced. A high cap leaves the PS5 room for the frame that repairs a lost one. Below about 6 Mbps it has no room, and the picture falls into a loop of lost frames. On a PC without H.265 decoding, the presets stay H.264.
- **More frames.** The graphics card makes one, two or three frames between every two, so a 30 FPS game moves like 60, 90 or 120 on the PC, as far as the screen's Hz allow. It costs no Wi-Fi, as the PS5 sends the same as before, and delays the picture by 17 to 25 ms. Turn it on with **2x frames** on the main page, and choose 3x or 4x in advanced settings. It works on any graphics card with DirectX 11 and does less, or stops, if the card can't keep up.
- **AI upscaling.** On NVIDIA RTX cards the picture is enlarged with the AI of RTX Video Super Resolution, when "RTX video enhancement" is on in the NVIDIA settings. Every other card with DirectX 11 can use the app's own small network, trained on compressed pictures. AMD's FSR 1.0 is there too, as the lightest. Advanced settings let you choose. DLSS, FSR 2 and FSR 3 are made to run inside a game, with data a stream doesn't carry. Steadcast uses only what the makers publish, never leaked DLSS files.
- **Sharpness.** A slider on the main page makes edges stand out, on top of either upscaling or without it.
- **Vivid picture.** A slider on the main page, off at first. It parts the light in the picture from the texture in it and gives each more depth, and lifts pale colours. Dark places stay as they are, so what hides there can still be seen. It is a filter, not AI, and works on any graphics card with DirectX 11.
- **Auto quality.** With it on, a bad connection makes the next one start a step lower, and a smooth one a step higher. It never changes during a game, as that would mean connecting again.
- **Live graph.** The main page shows frames a second and lost frames over the last two minutes.
- **Built for weak Wi-Fi.** Made for people who can't use a cable or 5 GHz. Pauses Windows' background Wi-Fi scans while connected and keeps your PC awake. The audio buffer grows to the gaps your Wi-Fi keeps having, up to 0.4 s with video and 0.5 s in audio only. A single gap grows it only a little, it shrinks again within minutes once the Wi-Fi calms down, and each session starts with at most 0.2 s. After a single stall, the sound that piled up is cut short, so it doesn't stay behind the picture, and it catches up without a second silence. When stalls keep coming, it plays through them instead of cutting the sound again each time. On lossy Wi-Fi it keeps resending what got lost, asks the PS5 again for a fresh picture when one is lost on the way, and reconnects by itself if the stream goes silent for 10 seconds. It tells you when the router changes its Wi-Fi channel or this PC joins another Wi-Fi network, and when this PC is downloading something that takes the Wi-Fi time the game needs.
- **Tells you which side of the Wi-Fi is the problem.** The stream crosses Wi-Fi twice, from the PS5 to the modem and from the modem to your PC. While connected, the app checks the PC's side once a second with a tiny ping to the modem, and the whole way with one to the PS5. When the video stutters, it says whether your PC's Wi-Fi is fine and the trouble is between the PS5 and the modem, and after 2 minutes of it, that restarting the modem usually fixes it.
- **Audio controls.** Choose the output device and maximum delay, and change the volume right on the Play page.
- **Live connection numbers.** Press **Details** to see connection time, the ping to the PS5, audio dropouts, video frame rate and lost frames.
- **Connects by itself.** Checks for the PS5 about once a second and connects as soon as it answers. If the PS5 is in rest mode, the app sends it a wake-up signal. You can turn that off with **Wake PS5** in Settings. It also finds the console again if the router gives it a new address.
- **Runs in the background.** Minimizes to the tray, can start with Windows, remembers where its windows were, and opening it a second time shows the running copy.
- **Global hotkeys.** `Ctrl+Alt+F9` for audio, `Ctrl+Alt+F10` for video, `Ctrl+Alt+F11` for the mini window and `Ctrl+Alt+F8` to mute. You can change them.
- **Play with any gamepad on your PC.** Turn on **Gamepad on PC** on the Gamepad page to play with a DualSense, Xbox, DirectInput or other pad connected to your PC. Pads SDL doesn't recognize use a common layout, so some buttons may differ. On pads without them, Back + Start is the PS button, and Back + Y is the touchpad.
- **The DualSense feels like on the PS5.** The adaptive triggers follow the game, its light takes the game's colour, and on a USB cable the haptics work as they do on the console. On Bluetooth they become plain vibration. The app says when the battery runs low.
- **Gamepad page.** Shows live what the pad sends, its battery, and lets you try vibration and triggers without a PS5. Set how strong the vibration is and how large the dead zone of the sticks is.
- **Stick drift.** **Measure and correct** reads the sticks while you don't touch them and takes that off everything they send. It happens in the app, works with every pad and can be removed at any time. For a DualSense on a cable there is also a way to write a new middle into the gamepad itself, so it counts on the PS5 too. That one can make things worse, hasn't been tried on a real gamepad yet, and says so before it starts. It keeps the old values to write back.
- **Instant mute.** Mute with the speaker icon or the hotkey. The connection stays open, so sound comes right back.
- **Connection warnings.** The app tells you when Wi-Fi can't keep up and offers to lower the video quality. In the tray, it notifies you when the connection drops or returns.
- **Works from the keyboard.** Tab, Enter, Space and the arrow keys reach everything in the app.
- **Turkish and English interface.**

</details>

## Getting started

You need Windows 10 or 11 (64-bit), a PS5 on the same network, and a web browser for signing in.

1. Download the latest zip from [Releases](../../releases/latest) and extract it.
2. Open `PS Stream.exe`. Keep the folder together, because the app needs the files in `dist`. Windows may warn you because the app isn't signed. Choose **More info**, then **Run anyway**.
   - A short tour shows where everything is. Press **Skip tour** if you don't need it, and replay it anytime with **Show tour** in Settings.
3. On the **Pairing** page:
   - The app looks for your PS5. If it can't find it, type the console's IP address.
   - Press **Sign in with PSN** and sign in on Sony's page in your browser. Your password goes only to Sony. While it waits, the app checks your browser's address bar and clipboard for Sony's redirect address, and links your account when it appears. If it doesn't link, copy the address from the address bar.
   - On the PS5, go to **Settings > System > Remote Play > Link Device** and type the 8-digit code into the app. Pairing starts by itself.
4. Press **Turn on** under **Audio** or **Video**.

You only pair once. After that, audio starts when you open the app, and you can turn video on whenever you need it. To choose yourself each time, turn off **Audio at startup** in Settings.

<details>
<summary><b>What the Pairing page looks like</b></summary>

![Pairing page](docs/pair.png)

</details>

## Questions

<details>
<summary><b>Windows Defender says it's a trojan</b></summary>

Steadcast isn't signed, because a code-signing certificate costs money every year. Microsoft Defender sometimes guesses that a new unsigned program is harmful and reports it as something like `Trojan:Win32/Bearfoos.A!ml`. The `!ml` at the end means the guess came from machine learning, not from finding known malware. Every release is built on GitHub from the code in this repository, which you can read, and the app checks every update against the checksum GitHub lists before installing it.

If Defender removes `PS Stream.exe`:

1. Open **Windows Security > Virus & threat protection > Protection history**.
2. Open the Steadcast entry, choose **Actions**, then **Restore** (or **Allow on device**).
3. If the app still doesn't start, download the latest zip from [Releases](../../releases/latest) and extract it over the old folder. Your pairing and settings stay.

To help others, you can report the file as safe at [Microsoft's submission page](https://www.microsoft.com/en-us/wdsi/filesubmission): choose **Home customer**, then **Incorrectly detected as malware/malicious**.

</details>

<details>
<summary><b>Is it safe for my account?</b></summary>

This is an unofficial client, and Sony doesn't support it. It connects the same way as other open-source Remote Play clients such as chiaki-ng, and it doesn't modify your console or games. I don't know of any account bans caused by this, but I can't promise there is no risk, and using unofficial clients may conflict with PlayStation Network's terms. Use it at your own risk.

</details>

<details>
<summary><b>How do updates work?</b></summary>

The app keeps itself up to date. At startup, it asks GitHub for the latest release number. That check sends no account or console data.

When there's a newer version, the app downloads it from GitHub, checks it against the checksum GitHub lists for that file, replaces its files and restarts. Your pairing and settings stay as they are. It never interrupts a game: it installs right after the app opens, or once audio and video are both off.

Opening the app while it updates does nothing: the update opens it when it's done. If the new version doesn't start, the old files go back and the old version keeps running. After three failed tries, the app stops installing that version by itself, and the **Update** button at the bottom lets you try again.

</details>

<details>
<summary><b>Where are my settings and the log?</b></summary>

The PS5 address and account ID stay saved until you delete them. To use another account, press **Delete** on the Pairing page, sign in again and pair. Settings, pairing data and a log are stored in `%APPDATA%\PSStream`. The log (`log.txt`) is the first place to look if something goes wrong, and **Open logs** in Settings takes you there. Older logs move to the `eski loglar` folder next to it, about a month of them, and each session ends with a `Session summary` line. If the app crashes, a crash dump goes to the same folder.

If the picture breaks up in a 3-frame loop, the app stops reporting those frames to the PS5 for 2 seconds and asks for a fresh picture instead. If the loop is still there about a minute later, it connects again, which ends it. At a very low bitrate it also offers **Raise quality**, because that leaves the PS5 no room to repair a lost frame. If it breaks up because the Wi-Fi is weak, lower the resolution with **Low** or **Lowest**.

</details>

<details>
<summary><b>What doesn't it do?</b></summary>

- Windows only.
- Waking the PS5 needs the console's option to turn on over the network, and hasn't been tested on a real console yet.
- Local network only.
- Gamepad support is off by default. Turning it on announces a controller to the PS5, which can drop a DualSense connected to it. The touchpad works as a button and tells the game which side was pressed. Swipes on it are only sent with **Touchpad swipes** on, as a brush of the palm can open maps. Gyro isn't supported.
- The PS5 sends some video even in audio-only mode, so the network use doesn't reach zero.
- 360p is the lowest resolution. A PS5 refused 144p when tested.
- Rates below 2 Mbps are outside what chiaki-ng offers. If the console refuses one, the app falls back to 2 Mbps.

</details>

## Report a problem

[Open an issue](https://github.com/Warhead500metalmonster/ps-stream/issues/new/choose) in Turkish or English. Say when it happened, and add that part of `log.txt` if you can. Issues are public: never share `config.ini`, which holds your pairing keys, or a password, PIN or account details.

## Building from source

Install [MSYS2](https://www.msys2.org/) to `C:\msys64`, then install the packages from a MINGW64 shell:

```bash
pacman -S --needed make mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-pkgconf mingw-w64-x86_64-curl mingw-w64-x86_64-json-c mingw-w64-x86_64-libevent mingw-w64-x86_64-miniupnpc mingw-w64-x86_64-openssl mingw-w64-x86_64-opus mingw-w64-x86_64-protobuf mingw-w64-x86_64-python mingw-w64-x86_64-python-protobuf mingw-w64-x86_64-SDL2 mingw-w64-x86_64-ffmpeg mingw-w64-x86_64-speexdsp
```

With [Git](https://git-scm.com/) on your `PATH`, run `build.cmd`. It downloads chiaki-ng v1.10.0, applies `patches/chiaki-ps-stream.patch` and builds the app.

Releases are built by GitHub Actions from the code in this repository ([`.github/workflows/release.yml`](.github/workflows/release.yml)). Every push is built to check that it compiles, and pushing a tag such as `v0.1.40` publishes that version. The tag has to match `APP_VERSION` in `src/main.c`, and `release-notes/v0.1.40.md` has to exist.

## Credits

Steadcast stands on other people's work. Thank you:

| Project | What it gives | License |
|---|---|---|
| [chiaki-ng](https://github.com/chiaki-ng/chiaki-ng) | The Remote Play library everything here is built on | AGPL-3.0 with the OpenSSL exception |
| [DualShock Calibration GUI](https://github.com/dualshock-tools/dualshock-tools.github.io) by the_al and contributors | How a DualSense takes a new middle for its sticks | MIT |
| [AMD FidelityFX Super Resolution 1.0](https://github.com/GPUOpen-Effects/FidelityFX-FSR) | Upscaling and sharpening | MIT |
| [SDL2](https://www.libsdl.org/), [FFmpeg](https://ffmpeg.org/), [Opus](https://opus-codec.org/), [OpenSSL](https://www.openssl.org/), [curl](https://curl.se/), [json-c](https://github.com/json-c/json-c) | Gamepads and sound, video decoding, audio decoding, security, downloads | See `THIRD-PARTY-NOTICES.txt` in the download |

None of these projects make or endorse Steadcast.

## Legal

### License

Steadcast is free software under the [GNU Affero General Public License v3 with the OpenSSL exception](LICENSE), the same license as chiaki-ng. You may use, study, share and change it. If you share a changed version, or run one for others over a network, you have to offer its source code under the same license.

### No warranty

Steadcast is provided "as is", without any warranty, to the extent the law allows. The authors aren't liable for any damage or loss from using it. Sections 15 and 16 of the [license](LICENSE) have the full terms.

### Trademarks

Steadcast is an independent, unofficial project. It isn't affiliated with, endorsed, sponsored or approved by Sony Interactive Entertainment. PlayStation, PS5, PlayStation Network, Remote Play and DualSense are trademarks or registered trademarks of Sony Interactive Entertainment Inc. Xbox is a trademark of Microsoft Corporation. Other names belong to their owners and are used only to describe compatibility.

### PlayStation Network terms

Using an unofficial client may go against the PlayStation Network Terms of Service. You're responsible for how you use your account. See [Is it safe for my account?](#questions)

### Privacy

Steadcast has no analytics, ads or tracking, and doesn't collect any data about you.

- **Your PS5:** the app talks to your console over your local network only.
- **Sony:** when you pair, you sign in on Sony's own page in your browser, and your password goes only to Sony. To catch Sony's redirect address, the app looks at your browser's address bar and the clipboard until pairing finishes, and at nothing else. Sony returns your account ID, which the app keeps to connect.
- **GitHub:** the app asks GitHub for the latest version number and downloads updates from it. GitHub sees your IP address, like any website. No account or console data is sent.
- **On your PC:** the PS5 address, your account ID, the pairing keys, your settings and a log are stored in `%APPDATA%\PSStream`. They never leave your PC. Delete that folder to remove them.

### Third-party software

The download includes libraries under their own licenses, among them FFmpeg (GPL), SDL2 (zlib), OpenSSL (Apache 2.0), Opus (BSD), curl (curl license) and json-c (MIT). `THIRD-PARTY-NOTICES.txt` in the download lists each one with its version, license and full license text, and says where to get the source code.
