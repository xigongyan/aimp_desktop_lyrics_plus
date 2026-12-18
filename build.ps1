param(
    [string]$RepoRoot = $PSScriptRoot,
    [string]$SdkUrl = 'https://aimp.ru/?do=download.file&id=15',
    [string]$SdkZip = $null,
    [string]$SdkDir,
    [switch]$SkipSdk
)

$ErrorActionPreference = 'Stop'

$project = Get-Content -Raw -LiteralPath (Join-Path $RepoRoot 'CMakeLists.txt')
if ($project -notmatch '(?im)^\s*project\(\s*aimp_desktop_lyrics_plus\s+VERSION\s+(\d+\.\d+\.\d+(?:\.\d+)?)(?=\s|\))') {
    throw 'The project version was not found in CMakeLists.txt.'
}
$artifactName = "aimp_desktop_lyrics_plus_windows_x86_64_v$($Matches[1])"
$packageName = "$artifactName.aimppack"

if (-not $SdkZip) {
    $SdkZip = Join-Path $env:TEMP 'aimp_sdk.zip'
}
$workRoot = Split-Path -Parent $RepoRoot
$sdkRoot = Join-Path $workRoot 'Sources'

if (-not $SkipSdk) {
    Write-Host "Downloading AIMP SDK from $SdkUrl ..."
    $ProgressPreference = 'SilentlyContinue'
    Invoke-WebRequest -Uri $SdkUrl -OutFile $SdkZip -UseBasicParsing

    Write-Host 'Extracting AIMP SDK ...'
    if (Test-Path $sdkRoot) {
        Remove-Item -LiteralPath $sdkRoot -Recurse -Force
    }
    Expand-Archive -LiteralPath $SdkZip -DestinationPath $sdkRoot -Force

    # The archive contains Sources/Cpp, Sources/Delphi etc.; un-nest if needed.
    if (-not (Test-Path (Join-Path $sdkRoot 'Cpp')) -and (Test-Path (Join-Path $sdkRoot 'Sources'))) {
        $nested = Join-Path $sdkRoot 'Sources'
        Get-ChildItem -LiteralPath $nested | Move-Item -Destination $sdkRoot -Force
        Remove-Item -LiteralPath $nested -Recurse -Force
    }
}

if (-not $SdkDir) {
    $SdkDir = Join-Path $sdkRoot 'Cpp'
}
if (-not (Test-Path -LiteralPath (Join-Path $SdkDir 'apiCore.h'))) {
    throw "AIMP SDK C++ headers not found under '$SdkDir'."
}
$SdkDir = (Resolve-Path -LiteralPath $SdkDir).Path

$buildDir = Join-Path $RepoRoot 'build'
Write-Host 'Configuring CMake ...'
cmake -S $RepoRoot -B $buildDir -A x64 "-DAIMP_SDK_DIR=$SdkDir"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }

Write-Host 'Building (Release) ...'
cmake --build $buildDir --config Release
if ($LASTEXITCODE -ne 0) { throw "Release build failed ($LASTEXITCODE)" }

Write-Host 'Running unit tests ...'
$testExe = Join-Path $buildDir 'Release\test_parse_lrc.exe'
if (Test-Path $testExe) {
    & $testExe (Join-Path $RepoRoot 'test')
    if ($LASTEXITCODE -ne 0) { throw "test_parse_lrc failed ($LASTEXITCODE)" }
}
$chardetExe = Join-Path $buildDir 'Release\test_simple_chardet.exe'
if (Test-Path $chardetExe) {
    & $chardetExe (Join-Path $RepoRoot 'test')
    if ($LASTEXITCODE -ne 0) { throw "test_simple_chardet failed ($LASTEXITCODE)" }
}

$frameTestExe = Join-Path $buildDir 'Release\test_lyrics_frames.exe'
& $frameTestExe
if ($LASTEXITCODE -ne 0) { throw "test_lyrics_frames failed ($LASTEXITCODE)" }

$dll = Join-Path $buildDir 'Release\aimp_desktop_lyrics_plus.dll'
if (-not (Test-Path $dll)) { throw "Build output not found: $dll" }

$packRoot = Join-Path $env:TEMP 'aimp_desktop_lyrics_plus_pack'
if (Test-Path $packRoot) {
    Remove-Item -LiteralPath $packRoot -Recurse -Force
}
$pkg = Join-Path $packRoot 'aimp_desktop_lyrics_plus'
New-Item -ItemType Directory -Path (Join-Path $pkg 'Langs') -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $pkg 'x64') -Force | Out-Null

Copy-Item -LiteralPath (Join-Path $RepoRoot 'packaging\ReadMe.txt') -Destination $pkg
Copy-Item -LiteralPath (Join-Path $RepoRoot 'packaging\Lua-LICENSE.txt') -Destination $pkg
Copy-Item -LiteralPath (Join-Path $RepoRoot 'packaging\JSON-LICENSE.txt') -Destination $pkg
Copy-Item -LiteralPath (Join-Path $buildDir 'generated\TagLib-LICENSE.txt') -Destination $pkg
Copy-Item -LiteralPath (Join-Path $buildDir 'generated\utf8cpp-LICENSE.txt') -Destination $pkg
Copy-Item -LiteralPath (Join-Path $RepoRoot 'Langs\english.lng') -Destination (Join-Path $pkg 'Langs')
Copy-Item -LiteralPath (Join-Path $RepoRoot 'Langs\simplified_chinese.lng') -Destination (Join-Path $pkg 'Langs')
Copy-Item -LiteralPath $dll -Destination (Join-Path $pkg 'x64\aimp_desktop_lyrics_plus.dll')
Copy-Item -LiteralPath (Join-Path $RepoRoot 'packaging\manifest.xml') -Destination (Join-Path $pkg 'x64\aimp_desktop_lyrics_plus.dll.manifest')

$outPack = Join-Path $buildDir $packageName
if (Test-Path $outPack) {
    Remove-Item -LiteralPath $outPack -Force
}
$tmpZip = Join-Path $env:TEMP 'aimp_desktop_lyrics_plus.zip'
if (Test-Path $tmpZip) {
    Remove-Item -LiteralPath $tmpZip -Force
}
Compress-Archive -Path (Join-Path $packRoot '*') -DestinationPath $tmpZip -CompressionLevel Optimal
Move-Item -LiteralPath $tmpZip -Destination $outPack -Force
Write-Host "Packaged: $outPack"

if ($env:GITHUB_OUTPUT) {
    Add-Content -LiteralPath $env:GITHUB_OUTPUT -Encoding utf8 -Value @(
        "artifact_name=$artifactName"
        "package_path=build/$packageName"
    )
}
