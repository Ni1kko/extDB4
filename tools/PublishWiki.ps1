<#
.SYNOPSIS
    Publishes docs/wiki/*.md to the GitHub Wiki repository (Ni1kko/extDB4.wiki.git).
.EXAMPLE
    .\tools\PublishWiki.ps1
    .\tools\PublishWiki.ps1 -DryRun
#>
[CmdletBinding()]
param(
    [string]$WikiUrl = "https://github.com/Ni1kko/extDB4.wiki.git",
    [string]$CommitMessage = "Sync extDB4 v2.0 Wiki documentation",
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
$WikiSource = Join-Path $RepoRoot "docs\wiki"

if (-not (Test-Path $WikiSource)) {
    throw "Wiki source directory not found: $WikiSource"
}

$SourcePages = Get-ChildItem -Path $WikiSource -Filter "*.md" -File
if ($SourcePages.Count -eq 0) {
    throw "No Markdown files found in $WikiSource"
}

Write-Host "Checking GitHub Wiki remote: $WikiUrl" -ForegroundColor Cyan

$prevEap = $ErrorActionPreference
$ErrorActionPreference = "Continue"
$probeOutput = & git ls-remote $WikiUrl 2>&1
$probeExit = $LASTEXITCODE
$ErrorActionPreference = $prevEap

if ($probeExit -ne 0) {
    Write-Host ""
    Write-Host "GitHub Wiki repository is not initialized yet." -ForegroundColor Yellow
    Write-Host "GitHub requires the first wiki page to be created in the web UI before git push is enabled:" -ForegroundColor White
    Write-Host "  1. Open https://github.com/Ni1kko/extDB4/wiki" -ForegroundColor Cyan
    Write-Host "  2. Click 'Create the first page' and click 'Save Page'" -ForegroundColor Cyan
    Write-Host "  3. Re-run .\tools\PublishWiki.ps1 (or trigger 'Sync GitHub Wiki' in GitHub Actions)" -ForegroundColor Cyan
    Write-Host ""
    exit 1
}

$TempDir = Join-Path $env:TEMP ("extdb4-wiki-sync-" + [Guid]::NewGuid().ToString("N"))

try {
    Write-Host "Cloning wiki repository..." -ForegroundColor Cyan
    & git clone --quiet $WikiUrl $TempDir
    if ($LASTEXITCODE -ne 0) {
        throw "Failed to clone $WikiUrl"
    }

    # Replace existing top-level wiki Markdown pages with the version-controlled docs/wiki files.
    Get-ChildItem -Path $TempDir -Filter "*.md" -File | Remove-Item -Force
    foreach ($page in $SourcePages) {
        Copy-Item -Path $page.FullName -Destination (Join-Path $TempDir $page.Name) -Force
    }

    Push-Location $TempDir
    try {
        & git add -A
        $status = & git status --porcelain
        if (-not $status) {
            Write-Host "GitHub Wiki is already up to date ($($SourcePages.Count) pages)." -ForegroundColor Green
            return
        }

        Write-Host "Pending wiki changes ($($SourcePages.Count) pages):" -ForegroundColor Cyan
        $status | ForEach-Object { Write-Host "  $_" }

        if ($DryRun) {
            Write-Host "DryRun enabled — skipping commit and push." -ForegroundColor Yellow
            return
        }

        & git commit -m $CommitMessage
        if ($LASTEXITCODE -ne 0) {
            throw "git commit failed"
        }

        & git push origin HEAD
        if ($LASTEXITCODE -ne 0) {
            throw "git push failed"
        }

        Write-Host ""
        Write-Host "Published $($SourcePages.Count) wiki pages to https://github.com/Ni1kko/extDB4/wiki" -ForegroundColor Green
    }
    finally {
        Pop-Location
    }
}
finally {
    if (Test-Path $TempDir) {
        Remove-Item -Path $TempDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
