# Black-and-white Firefox. Websites keep their colors. Takes effect the next time Firefox starts.
# Undo: run with -Restore. -ProfilePath is for testing on another profile.
param([switch]$Restore, [string]$ProfilePath)
$ErrorActionPreference = 'Stop'

if (-not $ProfilePath) {
    # Microsoft Store version first, then the normal one
    $family = (Get-AppxPackage Mozilla.Firefox).PackageFamilyName
    $root = "$env:LOCALAPPDATA\Packages\$family\LocalCache\Roaming\Mozilla\Firefox", "$env:APPDATA\Mozilla\Firefox" |
        Where-Object { Test-Path "$_\installs.ini" } | Select-Object -First 1
    if (-not $root) { throw 'Firefox was not found. Open it once, then try again.' }
    $line = Select-String -Path "$root\installs.ini" -Pattern '^Default=(.+)$' | Select-Object -First 1
    if (-not $line) { throw 'No Firefox profile found.' }
    $ProfilePath = Join-Path $root $line.Matches[0].Groups[1].Value.Replace('/', '\')
}
$pref = 'user_pref("toolkit.legacyUserProfileCustomizations.stylesheets", true); // mono theme'
$userJs = Join-Path $ProfilePath 'user.js'
$chrome = Join-Path $ProfilePath 'chrome'
$mark = '/* mono theme */'

$files = @{
    'userChrome.css'  = @'
/* mono theme */
:root, :root[lwtheme] {
  --toolbox-background-color: #0b0b0b !important;
  --toolbox-background-color-inactive: #0b0b0b !important;
  --toolbox-background-image: none !important;
  --toolbox-background-gradient: none !important;
  --toolbox-text-color: #d8d8d8 !important;
  --toolbox-text-color-inactive: #9a9a9a !important;
  --toolbar-background-color: #141414 !important;
  --toolbar-text-color: #e6e6e6 !important;
  --toolbar-field-background-color: #202020 !important;
  --toolbar-field-background-color-focus: #202020 !important;
  --toolbar-field-text-color: #e6e6e6 !important;
  --toolbar-field-text-color-focus: #ffffff !important;
  --toolbar-field-border-color: transparent !important;
  --toolbar-field-border-color-focus: #6e6e6e !important;
  --toolbarbutton-icon-fill: #d8d8d8 !important;
  --toolbarbutton-icon-fill-attention: #ffffff !important;
  --toolbarbutton-background-color-hover: #2c2c2c !important;
  --toolbarbutton-background-color-active: #3a3a3a !important;
  --toolbarbutton-border-radius: 999px !important;
  --panel-background-color: #202020 !important;
  --panel-text-color: #e6e6e6 !important;
  --panel-border-color: #333333 !important;
  --panel-separator-color: #3a3a3a !important;
  --panel-border-radius: 16px !important;
  --sidebar-background-color: #0b0b0b !important;
  --sidebar-text-color: #d8d8d8 !important;
  --sidebar-border-color: #202020 !important;
  --tab-background-color-selected: #e6e6e6 !important;
  --tab-background-color-hover: #2c2c2c !important;
  --tab-border-color-selected: transparent !important;
  --tab-border-radius: 999px !important;
  --focus-outline-color: #bdbdbd !important;
  --link-color: #d8d8d8 !important;
  --color-accent-primary: #d8d8d8 !important;
  --color-accent-primary-hover: #ffffff !important;
  --color-accent-primary-active: #bdbdbd !important;
  --tabs-navbar-separator-color: transparent !important;
  --chrome-content-separator-color: transparent !important;
}

/* Site icons, extension buttons and badges */
#navigator-toolbox, #sidebar-main, #sidebar-box, panel, menupopup {
  filter: grayscale(1) !important;
}

/* White pill for the current tab, like the terminal */
.tabbrowser-tab[selected] .tab-content {
  color: #0b0b0b !important;
  --toolbarbutton-icon-fill: #0b0b0b !important;
}
.tab-background, .urlbar-background {
  border-radius: 999px !important;
  box-shadow: none !important;
}
#urlbar[breakout-extend] .urlbar-background {
  border-radius: 20px !important;  /* Open suggestions are too tall for a pill */
}
'@
    'userContent.css' = @'
/* mono theme */
@-moz-document url("about:home"), url("about:newtab"), url("about:privatebrowsing") {
  :root, body {
    --newtab-background-color: #0b0b0b !important;
    --newtab-background-color-secondary: #202020 !important;
    --newtab-text-primary-color: #e6e6e6 !important;
    --newtab-primary-action-background: #d8d8d8 !important;
    background-color: #0b0b0b !important;
  }
  body { filter: grayscale(1) !important; }
}
'@
}

foreach ($name in $files.Keys) {
    $path = Join-Path $chrome $name
    if ((Test-Path -LiteralPath $path) -and -not (Select-String -LiteralPath $path -SimpleMatch $mark -Quiet)) {
        throw "$name already exists and is not from this theme; nothing changed."
    }
}
$lines = if (Test-Path -LiteralPath $userJs) { @([IO.File]::ReadAllLines($userJs) | Where-Object { $_ -ne $pref }) } else { @() }
if ($Restore) {
    foreach ($name in $files.Keys) { Remove-Item -LiteralPath (Join-Path $chrome $name) -ErrorAction SilentlyContinue }
    if ($lines) { [IO.File]::WriteAllLines($userJs, $lines) } else { Remove-Item -LiteralPath $userJs -ErrorAction SilentlyContinue }
    'Firefox restored; restart it'
    return
}
$null = New-Item -ItemType Directory -Force $chrome
foreach ($name in $files.Keys) { [IO.File]::WriteAllText((Join-Path $chrome $name), $files[$name]) }
[IO.File]::WriteAllLines($userJs, [string[]]($lines + $pref))
"Firefox themed; restart it"
