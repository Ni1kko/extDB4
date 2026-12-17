param(
    [switch]$SkipBuild,
    [switch]$DeployToArma,
    [string]$ArmaDir = 'D:\SteamLibrary\steamapps\common\Arma 3',
    [string]$Config = 'Release'
)

$ErrorActionPreference = 'Stop'
$RepoRoot = Split-Path -Parent $PSScriptRoot
$BuildDir = Join-Path $RepoRoot 'build-win64'
$AddonSrc = Join-Path $RepoRoot 'addon\extDB4'
$ConfigSrc = Join-Path $RepoRoot 'addon\config'
$ModDir = Join-Path $RepoRoot 'release\@extDB4'
$OutPbo = Join-Path $ModDir 'addons\extDB4.pbo'
$PboConsole = 'C:\Program Files\PBO Manager v.1.4 beta\PBOConsole.exe'

function Resolve-CMake {
    $cmd = Get-Command cmake -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $portable = 'C:\Users\vlril\AppData\Local\Programs\CMake\cmake-3.31.6-windows-x86_64\bin\cmake.exe'
    if (Test-Path $portable) { return $portable }
    throw 'CMake not found on PATH or standard portable location.'
}

function Strip-SqfLineComments([string]$content) {
    $sb = New-Object System.Text.StringBuilder
    $inSingle = $false
    $inDouble = $false
    $inBlock = $false
    $len = $content.Length
    for ($i = 0; $i -lt $len; $i++) {
        $c = $content[$i]
        $next = if ($i + 1 -lt $len) { $content[$i + 1] } else { [char]0 }

        if ($inBlock) {
            [void]$sb.Append($c)
            if ($c -eq '*' -and $next -eq '/') {
                [void]$sb.Append($next)
                $i++
                $inBlock = $false
            }
            continue
        }
        if ($inDouble) {
            [void]$sb.Append($c)
            if ($c -eq '"') {
                if ($next -eq '"') { [void]$sb.Append($next); $i++ } else { $inDouble = $false }
            }
            continue
        }
        if ($inSingle) {
            [void]$sb.Append($c)
            if ($c -eq "'") {
                if ($next -eq "'") { [void]$sb.Append($next); $i++ } else { $inSingle = $false }
            }
            continue
        }

        if ($c -eq '/' -and $next -eq '*') {
            [void]$sb.Append('/*')
            $i++
            $inBlock = $true
            continue
        }
        if ($c -eq '/' -and $next -eq '/') {
            while ($i -lt $len -and $content[$i] -ne "`r" -and $content[$i] -ne "`n") {
                $i++
            }
            if ($i -lt $len) { [void]$sb.Append($content[$i]) }
            continue
        }
        if ($c -eq '"') { $inDouble = $true }
        elseif ($c -eq "'") { $inSingle = $true }
        [void]$sb.Append($c)
    }
    return $sb.ToString()
}

if (-not $SkipBuild) {
    $cmake = Resolve-CMake
    Write-Host "=== Building extDB4 ($Config, Win64) ==="
    if (-not (Test-Path (Join-Path $BuildDir 'CMakeCache.txt'))) {
        & $cmake -S $RepoRoot -B $BuildDir -A x64
        if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }
    }
    & $cmake --build $BuildDir --config $Config --parallel
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed ($LASTEXITCODE)" }
}

$builtDll = Join-Path $BuildDir "bin\$Config\extDB4_x64.dll"
if (-not (Test-Path $builtDll)) {
    throw "Built plugin not found: $builtDll"
}

New-Item -ItemType Directory -Force -Path (Join-Path $ModDir 'intercept\sql_custom') | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $ModDir 'addons') | Out-Null

Copy-Item -Force $builtDll (Join-Path $ModDir 'intercept\extDB4_x64.dll')
Copy-Item -Force (Join-Path $ConfigSrc 'extdb4-conf.ini') (Join-Path $ModDir 'intercept\extdb4-conf.ini')
Copy-Item -Force (Join-Path $ConfigSrc 'sql_custom\example.ini') (Join-Path $ModDir 'intercept\sql_custom\example.ini')
Write-Host "Staged extDB4_x64.dll & default configs -> $ModDir\intercept"

# Bundle latest v2.22 intercept_x64.dll and fixed intercept_core.pbo if available locally
$wdpBridge = Join-Path $ArmaDir '@wdp_server_bridge'
$wdpInterceptDll = 'C:\Users\Nikko\Github\wdp_intercept\build-win64\bin\Release\intercept_x64.dll'
if (Test-Path $wdpInterceptDll) {
    Copy-Item -Force $wdpInterceptDll (Join-Path $ModDir 'intercept_x64.dll')
    Write-Host "Bundled Intercept host v2.22 -> $ModDir\intercept_x64.dll"
} elseif (Test-Path (Join-Path $wdpBridge 'intercept_x64.dll')) {
    Copy-Item -Force (Join-Path $wdpBridge 'intercept_x64.dll') (Join-Path $ModDir 'intercept_x64.dll')
}

$fixedCorePbo = Join-Path $wdpBridge 'addons\intercept_core.pbo'
if (Test-Path $fixedCorePbo) {
    Copy-Item -Force $fixedCorePbo (Join-Path $ModDir 'addons\intercept_core.pbo')
    Write-Host "Bundled Intercept core PBO -> $ModDir\addons\intercept_core.pbo"
}

# Stage addon source with // line comments stripped from SQF files before packing PBO
if (Test-Path $PboConsole) {
    $stageRoot = Join-Path $env:TEMP ('extdb4_pbo_stage_' + [Guid]::NewGuid().ToString('N'))
    $stageAddon = Join-Path $stageRoot 'extDB4'
    Copy-Item -Recurse -Force $AddonSrc $stageAddon
    Get-ChildItem -Path $stageAddon -Recurse -Filter '*.sqf' | ForEach-Object {
        $orig = Get-Content -Path $_.FullName -Raw
        $clean = Strip-SqfLineComments $orig
        [System.IO.File]::WriteAllText($_.FullName, $clean, (New-Object System.Text.UTF8Encoding($false)))
    }
    if (Test-Path $OutPbo) { Remove-Item -Force $OutPbo }
    & $PboConsole -pack $stageAddon $OutPbo | Out-Null
    Remove-Item -Recurse -Force $stageRoot -ErrorAction SilentlyContinue
    if (-not (Test-Path $OutPbo)) { throw "Failed to pack $OutPbo" }
    Write-Host "Packed $OutPbo (// line comments stripped)"
} else {
    Write-Warning "PBOConsole.exe not found at $PboConsole — skipped PBO packing."
}

if ($DeployToArma) {
    if (-not (Test-Path $ArmaDir)) { throw "Arma 3 directory not found: $ArmaDir" }
    $targetMod = Join-Path $ArmaDir '@extDB4'
    New-Item -ItemType Directory -Force -Path (Join-Path $targetMod 'addons') | Out-Null
    New-Item -ItemType Directory -Force -Path (Join-Path $targetMod 'intercept\sql_custom') | Out-Null

    if (Test-Path (Join-Path $ModDir 'intercept_x64.dll')) {
        Copy-Item -Force (Join-Path $ModDir 'intercept_x64.dll') (Join-Path $targetMod 'intercept_x64.dll')
    }
    Copy-Item -Force (Join-Path $ModDir 'intercept\extDB4_x64.dll') (Join-Path $targetMod 'intercept\extDB4_x64.dll')
    if (-not (Test-Path (Join-Path $targetMod 'intercept\extdb4-conf.ini'))) {
        Copy-Item -Force (Join-Path $ModDir 'intercept\extdb4-conf.ini') (Join-Path $targetMod 'intercept\extdb4-conf.ini')
    }
    Copy-Item -Force (Join-Path $ModDir 'intercept\sql_custom\example.ini') (Join-Path $targetMod 'intercept\sql_custom\example.ini')
    if (Test-Path (Join-Path $ModDir 'addons\extDB4.pbo')) {
        Copy-Item -Force (Join-Path $ModDir 'addons\extDB4.pbo') (Join-Path $targetMod 'addons\extDB4.pbo')
    }
    if (Test-Path (Join-Path $ModDir 'addons\intercept_core.pbo')) {
        Copy-Item -Force (Join-Path $ModDir 'addons\intercept_core.pbo') (Join-Path $targetMod 'addons\intercept_core.pbo')
    }
    Write-Host "Deployed @extDB4 -> $targetMod"

    # Keep combined @wdp_server_bridge copies in sync if present (warn if Arma 3 currently holds the file open)
    foreach ($rel in @('intercept\extDB4_x64.dll', 'addons\extDB4.pbo')) {
        $dst = Join-Path $wdpBridge $rel
        if (Test-Path $dst) {
            try {
                Copy-Item -Force (Join-Path $ModDir $rel) $dst
                Write-Host "Synced $rel -> $wdpBridge"
            } catch {
                Write-Warning "Skipped syncing $dst (in use by running Arma 3 process)."
            }
        }
    }
}
