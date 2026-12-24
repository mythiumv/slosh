<h1 align="center">
  <img src="assets/banner.svg" width="100%" alt="Slosh">
</h1>

A Windows 11 taskbar in black, white and one accent color, made of flat pills with springy, fluid motion.

![The taskbar: Start, apps, now playing, telemetry and tray pills](screenshots/taskbar.png)

- **Pills** for Start, your apps, telemetry and the tray, with one blob that follows the cursor
- **Telemetry**: CPU, GPU, RAM and more. Click the pill for graphs, click a card to pin it, click `bars` to move the bars
- **Now playing**: album art, title, progress and controls. Click the song to open its app
- **Virtual desktop dots**: click one or scroll to switch
- **Volume**: scroll over the song or the telemetry pill
- **Accent color**: white by default, or any color you like
- Matching volume popup, tray popup, Quick Settings, Notifications and Start menu
- Optional: black-and-white File Explorer icons and Firefox

## Screenshots

Telemetry in white and with an orange accent:

<img src="screenshots/telemetry.png" width="49%" alt="Telemetry panel with white graphs"> <img src="screenshots/telemetry-orange.png" width="49%" alt="Telemetry panel with orange graphs">

Volume popup and now playing:

![Volume popup above the now playing pill](screenshots/volume.png)

Start menu:

<img src="screenshots/start.png" width="600" alt="Black-and-white Start menu">

## Install

1. **Code > Download ZIP**, then extract the whole ZIP.
2. Double-click `Install.bat` and accept the admin prompt. If SmartScreen appears, choose **More info > Run anyway**.

Needs Windows 11 22H2 or newer on an Intel or AMD PC. GPU clock, temperature, power and fan need an NVIDIA card; load and memory work on any. Disk temperature shows if the drive reports one. CPU temperature needs [HWiNFO](https://www.hwinfo.com) running: in its sensor settings, open **HWiNFO Gadget**, turn on reporting and pick the CPU temperature.

`Uninstall.bat` puts everything back, including any Windhawk mod settings you already had.

## What the installer does

- Installs [Windhawk](https://windhawk.net) with winget if it is missing
- Downloads Windows 11 Taskbar Styler, Windows 11 Notification Center Styler, Taskbar height and icon size, and (for the Explorer icons) Resource Redirect from Windhawk's site, and checks their SHA-256
- Adds the mod in `files`, plus its settings
- Switches the mod off again if Explorer restarts during setup

If Taskbar Styler or Notification Center Styler was already set up, its control styles are replaced; the old ones come back when you uninstall.

## Change it

Run `Install.bat` again to update or to pick another accent color.

For everything else, open Windhawk, then **Slosh > Settings**. The source is `files/liquid-taskbar-pills.wh.cpp`; `files/liquid-taskbar-pills.dll` is that file compiled with Windhawk's compiler.
