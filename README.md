# Liquid Taskbar

A Windows 11 taskbar in black, white and one accent color, made of flat pills with springy, fluid motion.

- **Pills** for Start, your apps, telemetry and the tray, with one blob that follows the cursor
- **Telemetry**: CPU, GPU, RAM and more. Click the pill for graphs, click a card to pin it, click `bars` to move the bars
- **Now playing**: album art, title and controls
- **Virtual desktop dots**: click one to switch
- **Accent color**: white by default, or any color you like
- Matching volume popup, tray popup and Start menu
- Optional: black-and-white File Explorer icons and Firefox

## Install

1. **Code > Download ZIP**, then extract the whole ZIP.
2. Double-click `Install.bat` and accept the admin prompt. If SmartScreen appears, choose **More info > Run anyway**.

Needs Windows 11 22H2 or newer on an Intel or AMD PC. GPU numbers need an NVIDIA card.

`Uninstall.bat` puts everything back, including any Windhawk mod settings you already had.

## What the installer does

- Installs [Windhawk](https://windhawk.net) with winget if it is missing
- Downloads Windows 11 Taskbar Styler, Taskbar height and icon size, and (for the Explorer icons) Resource Redirect from Windhawk's site, and checks their SHA-256
- Adds the mod in `files`, plus its settings
- Switches the mod off again if Explorer restarts during setup

If Taskbar Styler was already set up, its control styles are replaced; the old ones come back when you uninstall.

## Change it

Run `Install.bat` again to pick another accent color.

For everything else, open Windhawk, then **Liquid Taskbar Pills > Settings**. The source is `files/liquid-taskbar-pills.wh.cpp`; `files/liquid-taskbar-pills.dll` is that file compiled with Windhawk's compiler.
