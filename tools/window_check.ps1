# The window check: drives the app's real window offscreen (app\window_check.h), in Release. Builds it first.
#   tools\window_check.ps1                 everything: the areas side by side, and the runs with a start of their own
#   tools\window_check.ps1 dummy notes     only these areas or runs, the ones a change touches
#   tools\window_check.ps1 -List           their names
# Runs: fresh (the plain start), recover (after a crash), reopen (the last build), restart (Settings' Restart now: the app it
# starts writes the report), season (builds of an older season, with a made-up new one; five restarts), crash (each way the app can crash leaves its record), exit (closing while the Config tab's passes run, issue #3), language
# (Simplified Chinese: the menus and their windows, Settings, the Main panel, the Gear and Skills tabs, the New item window
# and the Crafter), language_tabs (the Hero and Talents tabs), language_slates (Slates and Pactspirits), language_follower (Follower and Config), language_results
# (the Summary tab and the results beside the build), language_ru, language_ru_tabs and so on (the same in Russian) and
# themeswitch (every theme and App style, ~20 s; only when named, after a change to a theme).
# On Linux (pwsh; .github/workflows/linux-app.yml): -Exe <tob_app_linkcheck, with its Qt beside it>, which is not built
# here, and for a machine with few cores -AtOnce <runs at a time> -TimeoutSecs <for each>.
# It uses tob_app_linkcheck.exe (the app's code), so the app itself may stay open, and never the owner's settings; the
# feedback Worker and TLI Companion are stand-ins on this PC. Each run's report stays in build\window_check\<name>.txt.
[CmdletBinding(PositionalBinding = $false)]   # every bare word is a name
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Names = @(), [switch]$NoBuild, [switch]$List,
      [string]$Exe = "", [int]$AtOnce = 12, [int]$TimeoutSecs = 120)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$started = Get-Date
[Diagnostics.Process]::GetCurrentProcess().PriorityClass = "BelowNormal"   # everything started from here takes it too

# The areas, from the app's own list (kAreas).
$source = [IO.File]::ReadAllText((Join-Path $root "app\window_check.cpp"))
$areas = @([regex]::Matches($source.Substring($source.IndexOf("kAreas[]")), '(?m)^    \{"(\w+)", ') | ForEach-Object { $_.Groups[1].Value })
$starts = @("fresh", "recover", "reopen", "restart", "season", "crash", "exit", "language", "language_tabs", "language_slates", "language_follower", "language_results", "language_ru", "language_ru_tabs", "language_ru_slates", "language_ru_follower", "language_ru_results", "themeswitch")
if ($List) { Write-Host "areas: $($areas -join ' ')"; Write-Host "runs:  $($starts -join ' ')"; exit 0 }
$Names = @($Names | ForEach-Object { $_ -split "[,\s]+" } | Where-Object { $_ })
foreach ($n in $Names) {
    if (($areas + $starts) -notcontains $n) { Write-Host "no area or run `"$n`"; there are: $(($areas + $starts) -join ' ')"; exit 2 }
}

if (-not $NoBuild -and -not $Exe) {
    . (Join-Path $PSScriptRoot "vcvars_env.ps1")
    Import-VcvarsEnv
    if (-not (Test-Path (Join-Path $root "build\msvc\CMakeCache.txt"))) { cmd /c "cd /d `"$root`" && cmake --preset msvc >nul 2>&1" }
    $since = Get-Date
    $out = cmd /c "cd /d `"$root`" && cmake --build --preset msvc-release --target tob_app_linkcheck 2>&1"
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL  build"
        $out | Where-Object { $_ -match "error|FAILED" } | Select-Object -First 40 | ForEach-Object { Write-Host "      $_" }
        exit 1
    }
    Write-Host ("ok    build ({0} s)" -f [int]((Get-Date) - $since).TotalSeconds)
}

# The runs: a name and the variables that ask for it. Everything: processes of about the same length, the last one with
# every area the others do not name, so a new area is never left out. Named areas get a process each.
$runs = @()
$picked = $Names.Count -gt 0
if ($Names) { foreach ($n in ($Names | Where-Object { $areas -contains $_ } | Select-Object -Unique)) { $runs += @{ name = $n; env = @{ TOB_UITEST_AREAS = $n } } } }
else {
    $groups = @("undo"), @("notes"), @("settings"), @("reload"), @("reload2"), @("import", "dummy", "summary"),
              @("keywords"), @("config", "wording"), @("results", "autodps", "loadouts")
    foreach ($g in $groups) { $runs += @{ name = $g -join ", "; env = @{ TOB_UITEST_AREAS = $g -join "," } } }
    $named = @($groups | ForEach-Object { $_ }) + "upgrades"
    $runs += @{ name = "the other areas"; env = @{ TOB_UITEST_AREAS = ($named | ForEach-Object { "-$_" }) -join "," } }
    $Names = @("fresh", "recover", "reopen", "restart", "season", "crash", "exit", "language", "language_tabs", "language_slates", "language_follower", "language_results", "language_ru", "language_ru_tabs", "language_ru_slates", "language_ru_follower", "language_ru_results")
}
if ($Names -contains "fresh") { $runs += @{ name = "fresh"; env = @{ TOB_UITEST_FRESH = "1" } } }
if ($Names -contains "recover") { $runs += @{ name = "recover"; env = @{ TOB_UITEST_RECOVER = "1" } } }
if ($Names -contains "reopen") { $runs += @{ name = "reopen"; env = @{ TOB_UITEST_REOPEN = "1"; TOB_UITEST_FRESH = "1" } } }
if ($Names -contains "crash") { $runs += @{ name = "crash"; env = @{ TOB_UITEST_CRASH = "1"; TOB_UITEST_FRESH = "1"; TOB_CRASH_SHOT = $env:TOB_CRASH_SHOT } } }
if ($Names -contains "season") { $runs += @{ name = "season"; env = @{ TOB_UITEST_SEASON = "1"; TOB_UITEST_FRESH = "1" } } }
if ($Names -contains "restart") { $runs += @{ name = "restart"; env = @{ TOB_UITEST_RESTART = "1"; TOB_UITEST_FRESH = "1" } } }
foreach ($l in @("language", "zh_CN"), @("language_ru", "ru")) {   # each in parts, side by side
    foreach ($half in @("", "1"), @("_tabs", "tabs"), @("_slates", "slates"), @("_follower", "follower"), @("_results", "results")) {
        $n = $l[0] + $half[0]
        if ($Names -contains $n) { $runs += @{ name = $n; env = @{ TOB_UITEST_LANGUAGE = $half[1]; TOB_LANG = $l[1]; TOB_LANGUAGE_SHOT = $env:TOB_LANGUAGE_SHOT } } }
    }
}
if ($Names -contains "themeswitch") { $runs += @{ name = "themeswitch"; env = @{ TOB_UITEST_THEMES = "all" } } }
if ($Names -contains "exit") {
    # A Mobility build with long passes, which is not in git: from this checkout or the main one, else a build that is.
    $common = git -C $root rev-parse --path-format=absolute --git-common-dir 2>$null
    $builds = @((Join-Path $root "data\builds"))
    if ($common) { $builds += Join-Path (Split-Path -Parent $common) "data\builds" }
    $open = @($builds | ForEach-Object { Join-Path $_ "Bmlego_gale2.json" } | Where-Object { Test-Path $_ }) + (Join-Path $root "data\builds\Funkie_HammerOfAsh.json")
    $runs += @{ name = "exit"; env = @{ TOB_UITEST_CONFIG_EXIT = "1"; TOB_UITEST_FRESH = "1"; TOB_OPEN = $open[0] } }
}

# At most $atOnce at the same time, the long ones first: some areas check how quick the app is, and each has threads of its
# own. The upgrades area's searches use every core: in part (all of
# them when named), and last, once only $lastWith others still run.
$lastWith = [Math]::Min(3, $AtOnce - 1)
$long = "language_results", "language_ru_results", "reload", "reload2", "results, autodps, loadouts", "config, wording", "exit", "import, dummy, summary"
$runs = @($runs | Where-Object { $long -contains $_.name }) + @($runs | Where-Object { $long -notcontains $_.name })
# Named, it runs in full unless TOB_UPGRADES_PART is set (.github/workflows/linux-app.yml).
if ($env:TOB_UPGRADES_PART) { foreach ($r in $runs) { if ($r.name -eq "upgrades") { $r.env.TOB_UPGRADES_PART = "1" } } }
if (-not $picked) { $runs += @{ name = "upgrades"; env = @{ TOB_UITEST_AREAS = "upgrades"; TOB_UPGRADES_PART = "1" }; last = $true } }

# Two free ports for the stand-in servers.
$listeners = 1..2 | ForEach-Object { $l = New-Object Net.Sockets.TcpListener ([Net.IPAddress]::Loopback, 0); $l.Start(); $l }
$ports = @($listeners | ForEach-Object { $_.LocalEndpoint.Port })
$listeners | ForEach-Object { $_.Stop() }

$ownQt = [bool]$Exe
$exe = if ($Exe) { (Resolve-Path $Exe).Path } else { Join-Path $root "build\msvc\app\Release\tob_app_linkcheck.exe" }
$folder = Join-Path $root "build\window_check"
$failed = @(); $checks = 0; $running = @()
function Start-Run($r) {
    $name = $r.name -replace ", ", "_" -replace " ", "_"
    $settings = Join-Path $folder $name
    $report = "$settings.txt"
    if (Test-Path $settings) { Remove-Item $settings -Recurse -Force }
    if (Test-Path $report) { Remove-Item $report -Force }
    New-Item -ItemType Directory -Force $settings | Out-Null
    if ($r.name -eq "recover") {   # what a crash leaves (MainWindow::writeAutosave)
        [IO.File]::WriteAllText((Join-Path $settings "autosave.json"),
            '{"path":"","build":{"hero":"Scent Weaver|Sage","skills":{"main":"Chain Lightning"},"character_level":90,"extra_lines":["+7% Cast Speed"]}}')
    }
    if ($r.name -eq "reopen") {   # Settings > General: the last build; the newest in Recent was deleted since
        New-Item -ItemType Directory -Force (Join-Path $settings "TorchOfBuilding") | Out-Null
        $builds = "$root\data\builds" -replace "\\", "/"
        [IO.File]::WriteAllText((Join-Path $settings "TorchOfBuilding/TorchOfBuilding.ini"),
            "[General]`nrecentBuilds=`"$builds/gone.json`", `"$builds/Mia_Sage_2.json`"`n[start]`nreopenLast=true`n")
    }
    $info = New-Object Diagnostics.ProcessStartInfo $exe
    $info.WorkingDirectory = $root
    $info.UseShellExecute = $false
    foreach ($k in @($info.EnvironmentVariables.Keys)) { if ($k -like "TOB_*" -and $k -notlike "TOB_*_SHOT*") { $info.EnvironmentVariables.Remove($k) } }
    $vars = @{ QT_QPA_PLATFORM = "offscreen"
               TOB_SETTINGS_DIR = $settings; TOB_AUTOSAVE_MS = "400"; TOB_UITEST = $report
               TOB_FEEDBACK_URL = "http://127.0.0.1:$($ports[0])"; TOB_BUILDLINK_URL = "http://127.0.0.1:$($ports[1])" }
    if (-not $ownQt) { $vars.QT_PLUGIN_PATH = "C:\Qt\6.8.0\msvc2022_64\plugins"; $vars.PATH = "C:\Qt\6.8.0\msvc2022_64\bin;$env:PATH" }
    foreach ($k in $vars.Keys) { $info.EnvironmentVariables[$k] = $vars[$k] }
    foreach ($k in $r.env.Keys) { $info.EnvironmentVariables[$k] = $r.env[$k] }
    $script:running += [pscustomobject]@{ name = $r.name; report = $report; process = [Diagnostics.Process]::Start($info); since = Get-Date }
}
$waiting = New-Object Collections.Queue (, $runs)
while ($running -or $waiting.Count) {
    while ($waiting.Count -and @($running).Count -lt $(if ($waiting.Peek().last) { $lastWith + 1 } else { $atOnce })) { Start-Run $waiting.Dequeue() }
    foreach ($r in @($running | Where-Object { ($_.process.HasExited -and (@("restart", "season") -notcontains $_.name -or (Test-Path $_.report))) -or ((Get-Date) - $_.since).TotalSeconds -gt $timeoutSecs })) {
        $secs = [int]((Get-Date) - $r.since).TotalSeconds
        $problem = ""
        if (-not $r.process.HasExited) { $r.process.Kill(); $problem = "still running after $timeoutSecs s, stopped" }
        elseif (-not (Test-Path $r.report)) { $problem = "no report: it ended with exit code $($r.process.ExitCode)" }
        elseif (@(0, 1) -notcontains $r.process.ExitCode) { $problem = "crashed on the way out: exit code $($r.process.ExitCode)" }
        $lines = @(if (Test-Path $r.report) { [IO.File]::ReadAllLines($r.report) })
        $bad = @($lines | Where-Object { $_ -like "FAIL *" })
        $ok = @($lines | Where-Object { $_ -like "ok *" }).Count
        $checks += $ok
        if (-not $problem -and -not $bad -and $ok -eq 0) { $problem = "nothing was checked" }
        if ($problem -or $bad) {
            Write-Host ("FAIL  {0} ({1} s)" -f $r.name, $secs)
            if ($problem) { Write-Host "      $problem" }
            $bad | ForEach-Object { Write-Host "      $_" }
            Write-Host "      report: $($r.report)"
            $failed += $r.name
        }
        else { Write-Host ("ok    {0} ({1} s, {2} checks)" -f $r.name, $secs, $ok) }
        $running = @($running | Where-Object { $_ -ne $r })
    }
    if ($running) { Start-Sleep -Milliseconds 50 }
}
$total = [int]((Get-Date) - $started).TotalSeconds
if ($failed.Count -eq 0) { Write-Host "all passed ($checks checks, $total s)"; exit 0 }
Write-Host ("{0} failed: {1} ({2} s)" -f $failed.Count, ($failed -join ", "), $total)
exit 1
