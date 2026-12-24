# Writes Slosh's look into the settings of Windhawk's "Windows 11 Taskbar Styler" and "Windows 11
# Notification Center Styler". Run by setup.ps1.
param([string]$Accent = '#FFFFFF')
$ErrorActionPreference = 'Stop'

function Set-Styles($id, $constants, $styles) {
    $values = @{}
    for ($i = 0; $i -lt $constants.Count; $i++) { $values["styleConstants[$i]"] = $constants[$i] }
    for ($i = 0; $i -lt $styles.Count; $i++) {
        $values["controlStyles[$i].target"] = $styles[$i].target
        for ($j = 0; $j -lt $styles[$i].styles.Count; $j++) { $values["controlStyles[$i].styles[$j]"] = $styles[$i].styles[$j] }
    }
    $reg = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey("SOFTWARE\Windhawk\Engine\Mods\$id\Settings", $true)
    $old = @($reg.GetValueNames() | Where-Object { $_ -match '^(controlStyles|styleConstants)\[' })
    # Reloading a styler can leave the taskbar without its styles, so only do it for a change
    if ($old.Count -eq $values.Count -and -not ($old | Where-Object { $reg.GetValue($_) -cne $values[$_] })) {
        $reg.Close()
        return
    }
    $old | ForEach-Object { $reg.DeleteValue($_) }
    $values.GetEnumerator() | ForEach-Object { $reg.SetValue($_.Key, $_.Value) }
    $reg.Close()
    # Windhawk reloads the mod's settings when this value changes
    Set-ItemProperty "HKLM:\SOFTWARE\Windhawk\Engine\Mods\$id" SettingsChangeTime ([int][DateTimeOffset]::UtcNow.ToUnixTimeSeconds()) -Type DWord
}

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

Set-Styles 'windows-11-taskbar-styler' $constants $styles

# Quick Settings, Notifications, the calendar and notification banners
$pill = @('Background=#3A3A3A', 'Background@PointerOver=#4A4A4A', 'Background@Pressed=#333333', 'BorderThickness=0')
$on = @('Checked', 'CheckedPointerOver', 'CheckedPressed') | ForEach-Object { "Background@$_=$Accent"; "Foreground@$_=#000000" }
# The corners go on the buttons too, for the keyboard focus outline
$toggle = 'ToggleButton#ToggleButton > ContentPresenter#ContentPresenter@CommonStates'
$split = 'ToggleButton#SplitL2Button > ContentPresenter#ContentPresenter@CommonStates'
$panelStyles = @(
    @{ target = 'Grid#ControlCenterRegion, Grid#NotificationCenterGrid, Grid#CalendarCenterGrid, Grid#MediaTransportControlsRegion, Border#ToastBackgroundBorder, Border#ToastBackgroundBorder2'; styles = @(
        'Background=#202020'
        'BorderThickness=0'
        'CornerRadius=24') }
    # Darker areas and lines on top of the panels
    @{ target = 'Grid#L1Grid > Border, Grid#MediaTransportControlsRoot, Border#CalendarHeaderMinimizedOverlay, ScrollViewer#CalendarControlScrollViewer, ActionCenter.FocusSessionControl#FocusSessionControl > Grid#FocusGrid'; styles = @(
        'Background=Transparent'
        'BorderThickness=0') }
    @{ target = 'Grid#FooterGrid, ContentControl#TogglesGroup > ContentPresenter > ControlCenter.PaginatedGridView > Grid'; styles = @(
        'Background=Transparent'
        'BorderThickness=0') }

    # Quick Settings buttons
    @{ target = "ControlCenter.Paginated$toggle, QuickActions.Accessible$toggle"; styles = $pill + $on + 'CornerRadius=24' }
    @{ target = 'ControlCenter.PaginatedToggleButton#ToggleButton, QuickActions.AccessibleToggleButton#ToggleButton'; styles = @('CornerRadius=24') }
    @{ target = "ControlCenter.Paginated$split, QuickActions.Accessible$split"; styles = $pill + $on + 'CornerRadius=0,24,24,0' }
    @{ target = 'Rectangle#HorizontalDecreaseRect'; styles = @("Fill=$Accent") }
    @{ target = 'Rectangle#HorizontalTrackRect'; styles = @('Fill=#555555') }
    @{ target = 'Windows.UI.Xaml.Shapes.Ellipse#SliderInnerThumb'; styles = @("Fill=$Accent") }

    # Notifications and calendar buttons
    @{ target = 'Windows.UI.Xaml.Controls.Primitives.ToggleButton#DoNotDisturbButton, Button#ExpandCollapseButton, Button#ClearAll, Button#DecreaseTimeButton, Button#IncreaseTimeButton, Button#StartButton'; styles = @(
        'Background=#3A3A3A'
        'BorderThickness=0'
        'CornerRadius=12') }
    @{ target = 'Windows.UI.Xaml.Controls.Primitives.ToggleButton#DoNotDisturbButton > ContentPresenter@CommonStates'; styles = $pill + $on + 'CornerRadius=12' }
    @{ target = 'Button#ExpandCollapseButton > ContentPresenter@CommonStates, Button#ClearAll > ContentPresenter@CommonStates, Button#DecreaseTimeButton > ContentPresenter@CommonStates, Button#IncreaseTimeButton > ContentPresenter@CommonStates, Button#StartButton > ContentPresenter@CommonStates'; styles = $pill + 'CornerRadius=12' }
)
Set-Styles 'windows-11-notification-center-styler' @() $panelStyles

$iconMod = 'HKLM:\SOFTWARE\Windhawk\Engine\Mods\taskbar-icon-size'
if (Test-Path "$iconMod\Settings") {
    Set-ItemProperty "$iconMod\Settings" IconSize 28 -Type DWord
    Set-ItemProperty $iconMod SettingsChangeTime ([int][DateTimeOffset]::UtcNow.ToUnixTimeSeconds()) -Type DWord
}
