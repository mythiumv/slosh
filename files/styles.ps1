# Writes the pill layout into Windhawk's "Windows 11 Taskbar Styler" settings. Run by setup.ps1.
param([string]$Accent = '#FFFFFF')
$ErrorActionPreference = 'Stop'
$mod = 'HKLM:\SOFTWARE\Windhawk\Engine\Mods\windows-11-taskbar-styler'

$constants = @(
    'TrayGap=max(FrameW-RepeaterW,0)'
)

$start = 'Taskbar.ExperienceToggleButton#LaunchListButton[AutomationProperties.AutomationId=StartButton]'
$background = 'Taskbar.TaskbarFrame > Grid#RootGrid > Taskbar.TaskbarBackground#BackgroundControl > Grid'

$volume = 'Slider#volumeSlider > Grid > Grid#SliderContainer > Grid#HorizontalTemplate > Rectangle'

$styles = @(
    @{ target = 'Taskbar.TaskbarFrame'; styles = @('ActualWidth=>FrameW') }
    @{ target = 'Microsoft.UI.Xaml.Controls.ItemsRepeater#TaskbarFrameRepeater'; styles = @(
        'HorizontalAlignment=Left'
        'ActualWidth=>RepeaterW') }

    # Windows circle
    @{ target = "$start > Taskbar.TaskListButtonPanel#ExperienceToggleButtonRootPanel"; styles = @(
        'Width=48'
        'Height=48'
        'Margin=8,0,26,0'
        'Padding=0'
        'CornerRadius=24'
        'BorderThickness=0'
        'Background=Transparent') }
    @{ target = "$start > Taskbar.TaskListButtonPanel > Grid > Border#BackgroundElement, $start > Taskbar.TaskListButtonPanel > Border#BackgroundElement"; styles = @(
        'CornerRadius=24'
        'Margin=0') }

    # Search + apps pill: the taskbar's own background, shrunk to fit
    # The liquid-taskbar-pills mod draws the app pill and hover blob, so hide the stock versions
    @{ target = $background; styles = @('Background=Transparent') }
    @{ target = "$background > Rectangle#BackgroundFill, $background > Rectangle#BackgroundStroke"; styles = @('Visibility=Collapsed') }
    @{ target = 'Taskbar.TaskListButton > Taskbar.TaskListLabeledButtonPanel#IconPanel > Border#BackgroundElement, Taskbar.TaskListButton > Grid#IconPanel > Border#BackgroundElement'; styles = @('Visibility=Collapsed') }
    # Tray + clock pill
    @{ target = 'StackPanel#SystemTrayFrameGrid, Grid#SystemTrayFrameGrid'; styles = @(
        'Margin=0,2,8,2'
        'Padding=18,0,10,0'
        'CornerRadius=24'
        'BorderThickness=0'
        'Background=Transparent') }
    @{ target = 'SystemTray.OmniButton > Grid > Border#BackgroundBorder, SystemTray.IconView > Grid#ContainerGrid > Border#BackgroundBorder, SystemTray.NotifyIconView > Grid#ContainerGrid > Border#BackgroundBorder, SystemTray.ChevronIconView > Grid#ContainerGrid > Border#BackgroundBorder'; styles = @('Visibility=Collapsed') }
    # Same shape as the box Windows overlays while search is open. That one sits 2px lower on a 52px
    # bar, so the mod hides this outline while it is showing.
    @{ target = 'SearchUx.SearchUI.SearchButtonRootGrid#SearchBoxButtonRootPanel > Grid > Border#BackgroundElement, SearchUx.SearchUI.SearchButtonRootGrid#SearchBoxButtonRootPanel > Border#BackgroundElement'; styles = @(
        'Height=32'
        'CornerRadius=16'
        'Background=Transparent'
        'BorderThickness=1'
        'BorderBrush:=<SolidColorBrush Color="#474747"/>') }
    # Hidden icons popup and volume popup, in the pills' color and shape
    @{ target = 'Border#OverflowFlyoutBackgroundBorder'; styles = @(
        'Background=#202020'
        'BorderThickness=0'
        'CornerRadius=24') }
    @{ target = 'Grid#ConfirmatorMainGrid'; styles = @(
        'Background=#202020'
        'BorderThickness=0'
        'CornerRadius=24') }
    @{ target = "$volume#HorizontalDecreaseRect"; styles = @("Fill=$Accent") }
    @{ target = "$volume#HorizontalTrackRect"; styles = @('Fill=#555555') }
    # Newer builds host the tray inside the app list; push it back to the right edge
    @{ target = 'Taskbar.TaskbarExtensionElement > ContentPresenter > SystemTray.SystemTrayFrame'; styles = @(
        'ActualWidth=>TrayInFrameW'
        'Margin={{$TrayGap}},0,{{-$TrayGap}},0') }
)

$reg = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey('SOFTWARE\Windhawk\Engine\Mods\windows-11-taskbar-styler\Settings', $true)
$reg.GetValueNames() | Where-Object { $_ -match '^(controlStyles|styleConstants)\[' } | ForEach-Object { $reg.DeleteValue($_) }
for ($i = 0; $i -lt $constants.Count; $i++) { $reg.SetValue("styleConstants[$i]", $constants[$i]) }
for ($i = 0; $i -lt $styles.Count; $i++) {
    $reg.SetValue("controlStyles[$i].target", $styles[$i].target)
    for ($j = 0; $j -lt $styles[$i].styles.Count; $j++) {
        $reg.SetValue("controlStyles[$i].styles[$j]", $styles[$i].styles[$j])
    }
}
$reg.Close()
# Windhawk reloads the mod's settings when this value changes
Set-ItemProperty $mod SettingsChangeTime ([int][DateTimeOffset]::UtcNow.ToUnixTimeSeconds()) -Type DWord
$iconMod = 'HKLM:\SOFTWARE\Windhawk\Engine\Mods\taskbar-icon-size'
if (Test-Path "$iconMod\Settings") {
    Set-ItemProperty "$iconMod\Settings" IconSize 28 -Type DWord
    Set-ItemProperty $iconMod SettingsChangeTime ([int][DateTimeOffset]::UtcNow.ToUnixTimeSeconds()) -Type DWord
}
