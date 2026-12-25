<#
.SYNOPSIS
    Builds and packages Tatools for one Unreal Engine version.

.DESCRIPTION
    1. Copies the plugin source into Build\<engine>\Stage (no .git, Binaries, Intermediate, etc.).
    2. Stamps the staged .uplugin with this engine version and the release version.
    3. Zips the staged source for Fab   -> Build\ThreepeatAnimTools-<ver>-UE<engine>-Fab.zip
    4. Compiles it with RunUAT BuildPlugin, which fails if the code does not build on this engine.
    5. Zips the compiled plugin         -> Build\ThreepeatAnimTools-<ver>-UE<engine>-Win64.zip

    The repo itself is never modified. Works in Windows PowerShell 5.1 and PowerShell 7.

.PARAMETER EngineVersion
    Engine to build for, e.g. 5.8.

.PARAMETER Version
    Release version, e.g. 2.1.0. Defaults to VersionName in the .uplugin.

.PARAMETER EngineDir
    Engine install folder. If omitted, uses the UE_5_8_ROOT environment variable (dots become
    underscores), then the Epic Games Launcher registry entry, then C:\Program Files\Epic Games\UE_5.8.

.PARAMETER StrictIncludes
    Also compile without precompiled headers to catch missing #includes (slower).

.PARAMETER SourceOnly
    Only produce the Fab source zip; skip compiling.

.EXAMPLE
    .\Scripts\Package.ps1 -EngineVersion 5.8
.EXAMPLE
    foreach ($e in '5.6','5.7','5.8','5.9') { .\Scripts\Package.ps1 -EngineVersion $e }
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^5\.\d+$')]
    [string]$EngineVersion,

    [ValidatePattern('^\d+\.\d+\.\d+$')]
    [string]$Version,

    [string]$EngineDir,

    [string]$OutputDir,

    [switch]$StrictIncludes,

    [switch]$SourceOnly
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$PluginName = 'ThreepeatAnimTools'
$RepoRoot   = Split-Path -Parent $PSScriptRoot
$UPlugin    = Join-Path $RepoRoot "$PluginName.uplugin"
if (-not $OutputDir) { $OutputDir = Join-Path $RepoRoot 'Build' }

function Get-VersionCode([string]$v) {
    $p = $v.Split('.') | ForEach-Object { [int]$_ }
    return $p[0] * 10000 + $p[1] * 100 + $p[2]
}

function Resolve-EngineDir {
    if ($EngineDir) { return $EngineDir }

    $envName = 'UE_' + $EngineVersion.Replace('.', '_') + '_ROOT'
    $fromEnv = [Environment]::GetEnvironmentVariable($envName)
    if ($fromEnv) { return $fromEnv }

    $regKey = "HKLM:\SOFTWARE\EpicGames\Unreal Engine\$EngineVersion"
    if (Test-Path $regKey) {
        $installed = (Get-ItemProperty $regKey -ErrorAction SilentlyContinue).InstalledDirectory
        if ($installed) { return $installed }
    }

    return "C:\Program Files\Epic Games\UE_$EngineVersion"
}

function New-Zip([string]$SourceDir, [string]$ZipPath) {
    if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
    # The zip contains a ThreepeatAnimTools folder, ready to drop into Plugins/. Entries are named here because
    # Windows PowerShell 5.1 writes backslashes, which other systems do not read as folders.
    $parent = (Split-Path -Parent (Resolve-Path -LiteralPath $SourceDir).ProviderPath).TrimEnd('\') + '\'
    $zip = [System.IO.Compression.ZipFile]::Open($ZipPath, [System.IO.Compression.ZipArchiveMode]::Create)
    try {
        Get-ChildItem -LiteralPath $SourceDir -Recurse -File -Force | ForEach-Object {
            $entry = $_.FullName.Substring($parent.Length).Replace('\', '/')
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $_.FullName, $entry, [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    }
    finally { $zip.Dispose() }
    Write-Host "  -> $ZipPath"
}

# --- Version -----------------------------------------------------------------
$uplugin = Get-Content $UPlugin -Raw | ConvertFrom-Json
if (-not $Version) { $Version = $uplugin.VersionName }
$versionCode = Get-VersionCode $Version
Write-Host "Packaging $PluginName $Version for UE $EngineVersion"

# --- Stage source ------------------------------------------------------------
$work  = Join-Path $OutputDir "UE$EngineVersion"
$stage = Join-Path $work "Stage\$PluginName"
$built = Join-Path $work "Built\$PluginName"
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stage | Out-Null

$excludeDirs  = @('.git', '.github', '.vs', '.vscode', '.idea', 'Binaries', 'Intermediate', 'Saved', 'DerivedDataCache', 'Build', 'Build-*', 'Scripts', 'Docs', 'Tests')
$excludeFiles = @('*.zip', '*.pdb', '.git', '.gitignore', '.gitattributes', 'tatools_fullview.jpg')
robocopy $RepoRoot $stage /E /NFL /NDL /NJH /NJS /NP /XD $excludeDirs /XF $excludeFiles | Out-Null
# robocopy exit codes below 8 mean success.
if ($LASTEXITCODE -ge 8) { throw "robocopy failed staging the plugin (exit code $LASTEXITCODE)" }
$global:LASTEXITCODE = 0

# --- Stamp the staged .uplugin (text edit keeps the file's formatting) --------
$stagedUPlugin = Join-Path $stage "$PluginName.uplugin"
$text = Get-Content $stagedUPlugin -Raw
$text = $text -replace '("EngineVersion"\s*:\s*)"[^"]*"', ('${1}"' + "$EngineVersion.0" + '"')
$text = $text -replace '("VersionName"\s*:\s*)"[^"]*"',   ('${1}"' + $Version + '"')
$text = $text -replace '("Version"\s*:\s*)\d+',           ('${1}' + $versionCode)
[System.IO.File]::WriteAllText($stagedUPlugin, $text, (New-Object System.Text.UTF8Encoding($false)))

$baseName = "$PluginName-$Version-UE$EngineVersion"

# --- Fab (source-only) zip -----------------------------------------------------
Write-Host 'Creating Fab source zip'
New-Zip $stage (Join-Path $OutputDir "$baseName-Fab.zip")

if ($SourceOnly) { return }

# --- Compile -------------------------------------------------------------------
$engineRoot = Resolve-EngineDir
$runUat = Join-Path $engineRoot 'Engine\Build\BatchFiles\RunUAT.bat'
if (-not (Test-Path $runUat)) {
    throw "Unreal Engine $EngineVersion not found at '$engineRoot'. Install it, or pass -EngineDir, or set UE_$($EngineVersion.Replace('.', '_'))_ROOT."
}
Write-Host "Building with $runUat"

$uatArgs = @('BuildPlugin', "-Plugin=$stagedUPlugin", "-Package=$built", '-TargetPlatforms=Win64', '-Rocket')
if ($StrictIncludes) { $uatArgs += '-StrictIncludes' }
& $runUat @uatArgs
if ($LASTEXITCODE -ne 0) { throw "BuildPlugin failed for UE $EngineVersion (exit code $LASTEXITCODE). See the log above." }

# --- Binary zip ----------------------------------------------------------------
# Intermediate holds build-only files; users only need Binaries + Content + Source.
$intermediate = Join-Path $built 'Intermediate'
if (Test-Path $intermediate) { Remove-Item $intermediate -Recurse -Force }
Get-ChildItem $built -Recurse -Filter '*.pdb' | Remove-Item -Force

Write-Host 'Creating Win64 binary zip'
New-Zip $built (Join-Path $OutputDir "$baseName-Win64.zip")

Write-Host "Done: UE $EngineVersion"
