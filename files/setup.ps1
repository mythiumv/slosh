# Installs or removes the taskbar setup. Run it through Install.bat or Uninstall.bat.
param([switch]$Uninstall, [switch]$Explorer, [switch]$Firefox, [string]$Accent, [switch]$Quiet)
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = 'Tls12'
$ProgressPreference = 'SilentlyContinue'

$mods = 'HKLM:\SOFTWARE\Windhawk\Engine\Mods'
$data = "$env:ProgramData\Windhawk"
$state = "$env:ProgramData\LiquidTaskbar"
$icons = "$env:LOCALAPPDATA\LiquidTaskbar\icons"
$pills = 'local@liquid-taskbar-pills'

# Official mods, from Windhawk's own site
$official = @(
    @{ id = 'windows-11-taskbar-styler'; version = '1.11.2'
       dll = 'f4463e1176d063b1c659a58cd63620b3955deed269eb84dba4c00ff5f0e93495'
       source = '91ff9039dfb79dd0c838ddab448329c7c5a8fea48919f3e6363387d3e2380e23' }
    @{ id = 'taskbar-icon-size'; version = '1.3.11'
       dll = '08465fdba44f98d4ddaaa6fc02ccbb61a4d6ac29540df051cfbb86b4081dd51a'
       source = '0ef2201c39ec4e396503509b218768abf25d98f09cafa013d32e865a934bdb1f' }
    @{ id = 'windows-11-notification-center-styler'; version = '1.8'
       dll = '8928276296f1ab2cf55c8afffccfc9c663519f21814ea80f32c4f0e6cde4239b'
       source = 'bde7d763e1d2e2f0be98c6ca6d85d65796975d6005405c5bdb388f565075d1ac' }
    @{ id = 'icon-resource-redirect'; version = '1.3'
       dll = '16c7aaa14837f0248cd86cb31b7313a7f7618737e7db3f464fe77dc450ba58e9'
       source = 'a4311649382bc49d7435b673c10acb1c44c685e37e2048bd7c68c0f844c05bd5' }
)

function Get-Stamp { [int][DateTimeOffset]::UtcNow.ToUnixTimeSeconds() }
function Get-ShellPid { (Get-Process explorer -ErrorAction SilentlyContinue | Sort-Object StartTime | Select-Object -First 1).Id }
function Set-Value($key, $name, $value) {
    $type = if ($value -is [int]) { 'DWord' } else { 'String' }
    New-ItemProperty -LiteralPath $key -Name $name -Value $value -PropertyType $type -Force | Out-Null
}
function Confirm-Step($question, $given) {
    if ($given -or $Quiet) { return [bool]$given }
    (Read-Host "$question [y/N]") -match '^\s*y'
}
$colors = [ordered]@{ white = '#FFFFFF'; red = '#FF5A5A'; orange = '#FF9A3C'; yellow = '#FFD84D'; green = '#5BE38A'; blue = '#5AA9FF'; purple = '#B48CFF'; pink = '#FF7AC6' }
function Read-Accent($text) {
    # Running the installer again keeps the color unless another one is picked
    $now = if (Test-Path "$mods\$pills\Settings") { (Get-Item -LiteralPath "$mods\$pills\Settings").GetValue('accentColor') }
    if ("$now" -notmatch '^#[0-9a-f]{6}$') { $now = '#FFFFFF' }
    $name = $colors.Keys | Where-Object { $colors[$_] -eq $now }
    if (-not $text -and -not $Quiet) {
        $text = Read-Host "Accent color: $($colors.Keys -join ', ') or a code like #5AA9FF [$(if ($name) { $name } else { $now })]"
    }
    while ($true) {
        $text = "$text".Trim()
        if (-not $text) { return $now }
        if ($colors.Contains($text)) { return $colors[$text] }
        if ($text -match '^#?([0-9a-f]{6})$') { return "#$($Matches[1].ToUpper())" }
        if ($Quiet) { throw "Unknown color: $text" }
        $text = Read-Host "Don't know '$text'. Try a name or a code like #5AA9FF"
    }
}
function Get-Checked($url, $hash, $target) {
    Invoke-WebRequest $url -OutFile $target -UseBasicParsing
    if ((Get-FileHash $target).Hash -ne $hash) { throw "$url is not the expected file; nothing from it was installed." }
}

# Keeps a copy of a mod that was already set up, or notes that it is ours to remove
function Save-Original($id) {
    $null = New-Item -ItemType Directory -Force $state
    $file = "$state\$($id -replace '@', '_')"
    if ((Test-Path "$file.reg") -or (Test-Path "$file.new")) { return }
    if (Test-Path "$mods\$id") {
        reg.exe export "HKLM\SOFTWARE\Windhawk\Engine\Mods\$id" "$file.reg" /y | Out-Null
        if ($LASTEXITCODE) { throw "Could not back up $id; nothing changed." }
    } else { $null = New-Item -ItemType File "$file.new" }
}

# Deletes a mod's unused DLLs. Keeps the one a backup points at, and any that are still loaded.
function Remove-OldDll($id, $keep) {
    $backup = "$state\$($id -replace '@', '_').reg"
    $text = if (Test-Path $backup) { Get-Content $backup -Raw } else { '' }
    Get-ChildItem "$data\Engine\Mods\64" -Filter "${id}_*.dll" |
        Where-Object { $_.Name -ne $keep -and -not $text.Contains($_.Name) } |
        Remove-Item -ErrorAction SilentlyContinue
}

function Register-Mod($id, $version, $dll, $source, $include, $settings) {
    # A new name per install, because Explorer keeps the loaded DLL locked
    $name = "${id}_${version}_$(Get-Random -Minimum 100000 -Maximum 999999).dll"
    Copy-Item -LiteralPath $dll "$data\Engine\Mods\64\$name"
    Copy-Item -LiteralPath $source "$data\ModsSource\$id.wh.cpp" -Force
    $key = "$mods\$id"
    if (-not (Test-Path "$key\Settings")) { $null = New-Item "$key\Settings" -Force }
    foreach ($s in $settings.GetEnumerator()) {
        if ($null -eq (Get-Item -LiteralPath "$key\Settings").GetValue($s.Key)) { Set-Value "$key\Settings" $s.Key $s.Value }
    }
    Set-Value $key Include $include
    Set-Value $key Exclude ''
    Set-Value $key Architecture 'x86-64'
    Set-Value $key Version $version
    Set-Value $key SettingsChangeTime (Get-Stamp)
    Set-Value $key Disabled 0
    Set-Value $key LibraryFileName $name
    Remove-OldDll $id $name
}

function Install-Official($id, $settings, $include = 'explorer.exe') {
    Save-Original $id
    if (Test-Path "$mods\$id") {
        Set-Value "$mods\$id" Disabled 0
        return
    }
    $mod = $official | Where-Object { $_.id -eq $id }
    $url = "https://mods.windhawk.net/mods/$id/$($mod.version)"
    $temp = New-Item -ItemType Directory -Force "$env:TEMP\LiquidTaskbar"
    Get-Checked "${url}_64.dll" $mod.dll "$temp\$id.dll"
    Get-Checked "$url.wh.cpp" $mod.source "$temp\$id.wh.cpp"
    Register-Mod $id $mod.version "$temp\$id.dll" "$temp\$id.wh.cpp" $include $settings
}

function Install-Windhawk {
    if (-not (Test-Path $mods) -and -not (Get-Service Windhawk -ErrorAction SilentlyContinue)) {
        Write-Host 'Installing Windhawk...'
        if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { throw 'Install Windhawk from https://windhawk.net, then run this again.' }
        winget install --id RamenSoftware.Windhawk -e --silent --accept-source-agreements --accept-package-agreements
        for ($i = 0; $i -lt 60 -and -not (Get-Service Windhawk -ErrorAction SilentlyContinue); $i++) { Start-Sleep 1 }
        if (-not (Get-Service Windhawk -ErrorAction SilentlyContinue)) { throw 'Windhawk did not install. Get it from https://windhawk.net, then run this again.' }
    }
    $script:windhawk = Split-Path ((Get-CimInstance Win32_Service -Filter "Name='Windhawk'").PathName -replace '^"([^"]+)".*', '$1')
    # Windhawk copies these the first time it installs a mod itself
    $null = New-Item -ItemType Directory -Force "$data\Engine\Mods\64", "$data\ModsSource"
    $bin = "$windhawk\Compiler\x86_64-w64-mingw32\bin"
    foreach ($file in @(@('libc++.dll', 'libc++.whl'), @('libunwind.dll', 'libunwind.whl'), @('windhawk-mod-shim.dll', 'windhawk-mod-shim.dll'))) {
        if (-not (Test-Path "$data\Engine\Mods\64\$($file[1])")) { Copy-Item "$bin\$($file[0])" "$data\Engine\Mods\64\$($file[1])" }
    }
}

function Remove-All {
    foreach ($id in @($pills) + $official.id) {
        $file = "$state\$($id -replace '@', '_')"
        if (-not (Test-Path "$file.reg") -and -not (Test-Path "$file.new")) { continue }
        if (Test-Path "$mods\$id") {
            Set-Value "$mods\$id" Disabled 1  # Unload before removing
            Start-Sleep 3
            Remove-Item "$mods\$id" -Recurse
        }
        if (Test-Path "$file.reg") {
            reg.exe import "$file.reg" 2>$null
            if ($LASTEXITCODE) { throw "Could not restore $id; its backup is $file.reg" }
            Set-Value "$mods\$id" SettingsChangeTime (Get-Stamp)
        } else {
            Remove-OldDll $id ''
            Remove-Item "$data\ModsSource\$id.wh.cpp" -ErrorAction SilentlyContinue
        }
        Remove-Item "$file.reg", "$file.new" -ErrorAction SilentlyContinue
        Write-Host "Removed $id"
    }
    if (Test-Path "$state\firefox") {
        & "$PSScriptRoot\apply-firefox.ps1" -Restore
        Remove-Item "$state\firefox"
    }
    Remove-Item $icons -Recurse -ErrorAction SilentlyContinue
}

try {
    if ($Uninstall) {
        Remove-All
        Write-Host "`nDone. Windhawk itself is still installed; remove it in Windows Settings if you don't want it."
        return
    }
    if (-not [Environment]::Is64BitOperatingSystem -or $env:PROCESSOR_ARCHITECTURE -ne 'AMD64' -or [Environment]::OSVersion.Version.Build -lt 22621) {
        throw 'This needs Windows 11 (22H2 or newer) on an Intel or AMD PC.'
    }
    $Accent = Read-Accent $Accent
    $Explorer = Confirm-Step 'Black-and-white icons in File Explorer too?' $Explorer
    $Firefox = Confirm-Step 'Black-and-white Firefox too?' $Firefox

    Install-Windhawk
    $before = Get-ShellPid
    Write-Host 'Installing the taskbar...'
    Install-Official 'windows-11-taskbar-styler' @{ theme = '' }
    Install-Official 'taskbar-icon-size' @{ TaskbarHeight = 52; IconSize = 28; TaskbarButtonWidth = 44; IconSizeSmall = 16; TaskbarButtonWidthSmall = 32 }
    Install-Official 'windows-11-notification-center-styler' @{ theme = '' } 'ShellExperienceHost.exe|ShellHost.exe'
    & "$PSScriptRoot\styles.ps1" -Accent $Accent
    Save-Original $pills
    $version = (Select-String "$PSScriptRoot\liquid-taskbar-pills.wh.cpp" -Pattern '@version\s+(\S+)').Matches[0].Groups[1].Value
    Register-Mod $pills $version "$PSScriptRoot\liquid-taskbar-pills.dll" "$PSScriptRoot\liquid-taskbar-pills.wh.cpp" 'explorer.exe|StartMenuExperienceHost.exe' @{
        pillColor = '#202020'; hoverColor = '#3A3A3A'; bounce = 45; slingshotDelay = 200; roundIcons = 'start'; grayscale = 1
        stats = 1; panelCards = 'cpu;gpu;ram;vram;net;disk;top cpu;top ram'; statsInterval = 1000; nowPlaying = 1 }
    Set-Value "$mods\$pills\Settings" accentColor $Accent
    Set-Value "$mods\$pills" SettingsChangeTime ((Get-Stamp) + 1)

    if ($Explorer) {
        Write-Host 'Making gray icons...'
        if (-not (Test-Path "$icons\theme.ini")) { & "$PSScriptRoot\make-explorer-icons.ps1" -Out $icons -Compiler "$windhawk\Compiler\bin\clang++.exe" }
        Install-Official 'icon-resource-redirect' @{ iconTheme = ''; disableThumbnails = 0; allResourceRedirect = 0; themeFolder = ''
            'themePaths[0]' = $icons; 'redirectionResourcePaths[0].original' = ''; 'redirectionResourcePaths[0].redirect' = '' }
        # This mod normally loads into every program; keep it in Explorer, also after updates
        $key = "$mods\icon-resource-redirect"
        Set-Value $key IncludeCustom 'explorer.exe'
        Set-Value $key ExcludeCustom ''
        Set-Value $key IncludeExcludeCustomOnly 1
    }

    Write-Host 'Checking that Explorer stays up...'
    for ($i = 0; $i -lt 40; $i++) {
        Start-Sleep -Milliseconds 500
        if ((Get-ShellPid) -ne $before) {
            foreach ($id in $pills, 'icon-resource-redirect') { if (Test-Path "$mods\$id") { Set-Value "$mods\$id" Disabled 1 } }
            throw 'Explorer restarted, so the new mods were switched off. Run Uninstall.bat to undo the rest.'
        }
    }
    if ($Firefox) {
        & "$PSScriptRoot\apply-firefox.ps1"
        $null = New-Item -ItemType File -Force "$state\firefox"
    }
    Write-Host "`nDone. If the taskbar still looks normal after a minute, sign out and back in."
} catch {
    Write-Host "`nFailed: $_" -ForegroundColor Red
    exit 1
}
