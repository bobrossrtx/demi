# Demi installer for Windows - builds the toolchain from source and installs
# it per-user, the way the Linux install.sh does.
#
#   irm https://raw.githubusercontent.com/bobrossrtx/demi/main/install.ps1 | iex
#
# Install layout (per-user, no admin):
#   %LOCALAPPDATA%\Demi\bin\demi.exe            the toolchain binary
#   %LOCALAPPDATA%\Demi\bin\demi-engine.exe     alias for demi
#   %LOCALAPPDATA%\Demi\include\demi\           C/C++ embedding headers
#   %LOCALAPPDATA%\Demi\lib\libraries\stdlib\   Demi standard library
#   %LOCALAPPDATA%\Demi\share\demi\examples\    example programs
#   %LOCALAPPDATA%\Demi\share\demi\             the source checkout (updates)
#
# Re-run the same command to update to the latest version.
#
# Options:
#   -Version TAG      install a specific tag or branch (default: newest tag)
#   -Prefix DIR       install root                  (default %LOCALAPPDATA%\Demi)
#   -Dir DIR          source checkout location      (default <Prefix>\share\demi)
#   -NoModifyPath     do not add the bin directory to the user PATH
#   -Repo URL         clone from URL instead of the upstream repository
#   -Headless         accepted for parity with install.sh (Windows has no X11)
#
# ASCII-only by design: PowerShell 5.1 reads BOM-less files in the ANSI
# codepage, and multi-byte punctuation inside strings breaks tokenization.
param(
    [string]$Version = "",
    [string]$Prefix = "",
    [string]$Dir = "",
    [switch]$NoModifyPath,
    [string]$Repo = $env:DEMI_REPO_URL,
    [switch]$Headless
)

$ErrorActionPreference = "Stop"

if (-not $Repo) { $Repo = "https://github.com/bobrossrtx/demi" }
$RepoName = "bobrossrtx/demi"
$InstallerUrl = "https://raw.githubusercontent.com/$RepoName/main/install.ps1"

function Say([string]$m) { Write-Host $m -ForegroundColor Cyan }
function Warn([string]$m) { Write-Host $m -ForegroundColor Yellow }
function Die([string]$m) { Write-Host $m -ForegroundColor Red; exit 1 }

# Windows PowerShell 5.1 has no $IsWindows (it is Windows-only by definition).
$isWindows = ($PSVersionTable.PSVersion.Major -le 5) -or $IsWindows
if (-not $isWindows) {
    Die "install.ps1 targets Windows. On Linux/macOS use: curl -fsSL https://raw.githubusercontent.com/$RepoName/main/install.sh | sh"
}

if (-not $Prefix) { $Prefix = Join-Path $env:LOCALAPPDATA "Demi" }
if (-not $Dir) { $Dir = Join-Path $Prefix "share\demi" }

# -- Toolchain check: MSYS2 with make + mingw-w64 g++ --------------------------
$Msys2 = "C:\msys64"
if (-not (Test-Path (Join-Path $Msys2 "usr\bin\make.exe"))) {
    $found = Get-Command make.exe -ErrorAction SilentlyContinue
    if ($found) {
        # make from <root>\usr\bin\make.exe implies an MSYS2 root two levels up.
        $usrBin = Split-Path $found.Source -Parent
        $candidate = Split-Path (Split-Path $usrBin -Parent) -Parent
        if (Test-Path (Join-Path $candidate "ucrt64\bin\g++.exe")) { $Msys2 = $candidate }
    }
}
if (-not (Test-Path (Join-Path $Msys2 "usr\bin\make.exe"))) {
    Die "MSYS2 was not found (looked in $Msys2). The Windows build needs make and mingw-w64-gcc from MSYS2 UCRT64. Install MSYS2, then re-run:

  winget install --id MSYS2.MSYS2
  C:\msys64\usr\bin\pacman.exe -S --noconfirm make mingw-w64-ucrt-x86_64-gcc
  $InstallerUrl | iex"
}
$env:Path = "$Msys2\ucrt64\bin;$Msys2\usr\bin;$env:Path"
if (-not (Get-Command g++.exe -ErrorAction SilentlyContinue)) {
    Die "mingw-w64 g++ not found. Install it with: $Msys2\usr\bin\pacman.exe -S --noconfirm mingw-w64-ucrt-x86_64-gcc"
}
if (-not (Get-Command git.exe -ErrorAction SilentlyContinue)) {
    Die "git not found. Install it with: winget install --id Git.Git"
}

# -- Pick a version ------------------------------------------------------------
if (-not $Version) {
    Say "Finding the latest release tag..."
    $tags = @(git ls-remote --tags --refs $Repo "v*" |
        ForEach-Object { ($_ -split "refs/tags/")[-1] })
    if ($tags.Count -gt 0) {
        $Version = $tags | Sort-Object {
            $v = $_ -replace '^v', ''
            try { [version]$v } catch { [version]"0.0" }
        } | Select-Object -Last 1
    } else {
        Warn "No release tags found; falling back to the default branch."
        $Version = "develop"
    }
}
Say "Installing Demi $Version"

# -- Fetch the source ----------------------------------------------------------
if (Test-Path (Join-Path $Dir ".git")) {
    Say "Updating existing checkout at $Dir..."
    git -C $Dir fetch --tags --force --depth 1 origin
    $Rev = git -C $Dir rev-parse --verify --quiet "refs/tags/$Version^{commit}"
    if (-not $Rev) { $Rev = git -C $Dir rev-parse --verify --quiet "refs/heads/$Version" }
    if (-not $Rev) { $Rev = git -C $Dir rev-parse --verify --quiet "refs/remotes/origin/$Version" }
    if (-not $Rev) { Die "version '$Version' not found in $Repo" }
    git -C $Dir checkout --force --detach -q $Rev | Out-Null
} else {
    Say "Cloning Demi into $Dir..."
    New-Item -ItemType Directory -Force -Path (Split-Path $Dir -Parent) | Out-Null
    if ($Version -in @("main", "master", "develop")) {
        git clone --depth 1 $Repo $Dir
    } else {
        git clone --depth 1 --branch $Version $Repo $Dir
    }
}

# -- Build ---------------------------------------------------------------------
Push-Location $Dir
try {
    # Fetches extern/fmt on first build; also a last-mile dependency check.
    make prereqs
    if ($LASTEXITCODE -ne 0) { Die "make prereqs failed" }

    $jobs = $env:NUMBER_OF_PROCESSORS
    if (-not $jobs) { $jobs = 4 }
    Say "Building (release, $jobs jobs) - this takes a few minutes..."
    make BUILD_TYPE=release "-j$jobs"
    if ($LASTEXITCODE -ne 0) { Die "build failed" }

    # -- Install ---------------------------------------------------------------
    Say "Installing to $Prefix (stdlib to $Prefix\lib\libraries)..."
    make BUILD_TYPE=release install install-stdlib
    if ($LASTEXITCODE -ne 0) { Die "install failed" }
} finally {
    Pop-Location
}

# -- PATH ----------------------------------------------------------------------
$BinDir = Join-Path $Prefix "bin"
$UserPath = [Environment]::GetEnvironmentVariable("Path", "User")
if (-not $UserPath) { $UserPath = "" }
if (-not $NoModifyPath -and (($UserPath -split ";") -notcontains $BinDir)) {
    Say "Adding $BinDir to your user PATH..."
    # [Environment]::SetEnvironmentVariable avoids setx's 1024-char truncation.
    [Environment]::SetEnvironmentVariable("Path", "$UserPath;$BinDir".TrimStart(";"), "User")
    Warn "Open a new terminal to use demi."
}

# -- Verify --------------------------------------------------------------------
& (Join-Path $BinDir "demi.exe") --version
if ($LASTEXITCODE -ne 0) { Die "installed binary failed to run" }

Say ""
Say "Demi $Version installed successfully."
Say "  Try it:    demi -A $Dir\examples\x64\shared\return-42\main.asm"
Say "  Docs:      https://github.com/$RepoName"
Say "  Update:    re-run this installer"
Say "  Uninstall: make -C $Dir BUILD_TYPE=release uninstall"
