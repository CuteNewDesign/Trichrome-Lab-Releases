param(
    [Parameter(Mandatory = $true)][string]$BuildDir,
    [Parameter(Mandatory = $true)][string]$QtRoot,
    [Parameter(Mandatory = $true)][string]$MingwRoot,
    [Parameter(Mandatory = $true)][string]$DependencyRoot,
    [Parameter(Mandatory = $true)][string]$SerialPortRoot,
    [string]$InnoCompiler = "",  # omit for unzip-and-run testing
    [Parameter(Mandatory = $true)][string]$StageDir,
    [Parameter(Mandatory = $true)][string]$OutDir
)

# Release packaging only: this script never starts the application or hardware tests.
$ErrorActionPreference = "Stop"
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
$BuildDir = (Resolve-Path -LiteralPath $BuildDir).Path
$QtRoot = (Resolve-Path -LiteralPath $QtRoot).Path
$MingwRoot = (Resolve-Path -LiteralPath $MingwRoot).Path
$DependencyRoot = (Resolve-Path -LiteralPath $DependencyRoot).Path
$SerialPortRoot = (Resolve-Path -LiteralPath $SerialPortRoot).Path
if ($InnoCompiler) { $InnoCompiler = (Resolve-Path -LiteralPath $InnoCompiler).Path }
$StageDir = [IO.Path]::GetFullPath($StageDir)
$OutDir = [IO.Path]::GetFullPath($OutDir)
if (Test-Path -LiteralPath $StageDir) {
    throw "Use a new staging directory to avoid mixing release files: $StageDir"
}
if (Test-Path -LiteralPath $OutDir) {
    throw "Use a new output directory to preserve previously delivered artifacts: $OutDir"
}

$appDir = if ($InnoCompiler) { Join-Path $StageDir "app" } else { Join-Path $OutDir "Trichrome-Lab" }
$helperBin = Join-Path $StageDir "qt-deployment-helper\bin"
New-Item -ItemType Directory -Path $OutDir, $appDir, $helperBin | Out-Null
$exe = Join-Path $appDir "Trichrome Lab.exe"
Copy-Item -LiteralPath (Join-Path $BuildDir "Trichrome Lab.exe") -Destination $exe
Copy-Item -LiteralPath (Join-Path $repo "charts") -Destination $appDir -Recurse
foreach ($name in @("LICENSE", "SOURCE_ATTRIBUTION.md", "THIRD_PARTY_NOTICES.md",
                    "docs\Trichrome-Lab-0.6-ZH.txt", "docs\LIGHT-CALIBRATION-ZH.md")) {
    Copy-Item -LiteralPath (Join-Path $repo $name) -Destination $appDir
}
$licenseDir = Join-Path $appDir "licenses"
New-Item -ItemType Directory -Path $licenseDir | Out-Null
$licenseFiles = @{
    "Lensfun-CC-BY-SA-3.0.txt" = "third_party\lensdb\COPYING.CC_BY-SA_3.0"
    "LibRaw-COPYRIGHT.txt" = "third_party\libraw\COPYRIGHT"
    "LibRaw-LGPL.txt" = "third_party\libraw\LICENSE.LGPL"
    "LibRaw-CDDL.txt" = "third_party\libraw\LICENSE.CDDL"
    "Adobe-DNG-SDK.txt" = "third_party\adobe_dng\LICENSE.txt"
    "libjxl.txt" = "third_party\adobe_dng\libjxl\LICENSE"
    "highway-apache.txt" = "third_party\adobe_dng\libjxl\third_party\highway\LICENSE"
    "highway-bsd.txt" = "third_party\adobe_dng\libjxl\third_party\highway\LICENSE-BSD3"
    "brotli.txt" = "third_party\adobe_dng\libjxl\third_party\brotli\LICENSE"
    "skcms.txt" = "third_party\adobe_dng\libjxl\third_party\skcms\LICENSE"
}
foreach ($name in $licenseFiles.Keys) {
    Copy-Item -LiteralPath (Join-Path $repo $licenseFiles[$name]) -Destination (Join-Path $licenseDir $name)
}
Copy-Item -LiteralPath (Join-Path $MingwRoot "licenses\gcc\COPYING3") -Destination (Join-Path $licenseDir "GCC-GPL3.txt")
Copy-Item -LiteralPath (Join-Path $MingwRoot "licenses\gcc\COPYING.RUNTIME") -Destination (Join-Path $licenseDir "GCC-Runtime-Exception.txt")
Get-ChildItem -LiteralPath (Join-Path $DependencyRoot "bin") -Filter "*.dll" -File |
    Where-Object { $_.Name -notmatch '^libopencv_(features2d|flann|ml|photo|video|videoio)4\.dll$' } |
    Copy-Item -Destination $appDir

# Qt SerialPort was built separately with the same Qt/MinGW version. Provide
# windeployqt a private qtpaths configuration that sees its DLL alongside Qt.
# The installed Qt SDK is never modified.
Get-ChildItem -LiteralPath (Join-Path $QtRoot "bin") -Filter "*.dll" -File |
    Copy-Item -Destination $helperBin
Copy-Item -LiteralPath (Join-Path $QtRoot "bin\qtpaths6.exe") -Destination $helperBin
Copy-Item -LiteralPath (Join-Path $QtRoot "bin\qmlimportscanner.exe") -Destination $helperBin
Copy-Item -LiteralPath (Join-Path $SerialPortRoot "bin\Qt6SerialPort.dll") -Destination $helperBin
foreach ($dll in @("libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll")) {
    Copy-Item -LiteralPath (Join-Path $MingwRoot "bin\$dll") -Destination $helperBin -Force
    Copy-Item -LiteralPath (Join-Path $MingwRoot "bin\$dll") -Destination $appDir -Force
}
# The bundled LibRaw is static, but its MinGW OpenMP runtime is dynamic.
Copy-Item -LiteralPath (Join-Path $MingwRoot "bin\libgomp-1.dll") -Destination $appDir -Force
$qtPath = $QtRoot.Replace("\", "/")
$helperPath = $helperBin.Replace("\", "/")
@("[Paths]", "Prefix=$qtPath", "Binaries=$helperPath",
  "LibraryExecutables=$helperPath", "Plugins=$qtPath/plugins",
  "QmlImports=$qtPath/qml", "Translations=$qtPath/translations") |
    Set-Content -LiteralPath (Join-Path $helperBin "qt.conf") -Encoding utf8

$savedPath = $env:PATH
try {
    $env:PATH = "$helperBin;$QtRoot\bin;$MingwRoot\bin;$savedPath"
    & (Join-Path $QtRoot "bin\windeployqt.exe") $exe `
        --qtpaths (Join-Path $helperBin "qtpaths6.exe") `
        --release --qmldir (Join-Path $repo "qml") --compiler-runtime `
        --skip-plugin-types qmltooling --translations en,zh_CN,zh_TW `
        *> (Join-Path $OutDir "qt-deployment.log")
    if ($LASTEXITCODE -ne 0) {
        throw "Qt deployment failed; see qt-deployment.log"
    }
}
finally {
    $env:PATH = $savedPath
}
Copy-Item -LiteralPath (Join-Path $SerialPortRoot "bin\Qt6SerialPort.dll") -Destination $appDir -Force
@("[Paths]", "Prefix=.", "Plugins=.", "QmlImports=qml", "Translations=translations") |
    Set-Content -LiteralPath (Join-Path $appDir "qt.conf") -Encoding ascii

foreach ($required in @("Qt6Core.dll", "Qt6Gui.dll", "Qt6Quick.dll", "Qt6SerialPort.dll",
                        "Qt6QuickShapes.dll", "qml\QtQuick\Shapes\qmldir", "qml\QtQuick\Shapes\qmlshapesplugin.dll",
                        "platforms\qwindows.dll", "imageformats\qjpeg.dll",
                        "imageformats\qsvg.dll", "qml\QtQuick\Controls\qmldir")) {
    if (-not (Test-Path -LiteralPath (Join-Path $appDir $required))) {
        throw "Missing release dependency: $required"
    }
}

$releaseName = "Trichrome-Lab-0.6"
$sourceZip = Join-Path $OutDir "$releaseName-Source.zip"
# Portable builds use the shared private repository for source handoff.
# Never archive a live repository directory (.git, local test assets).
Add-Type -AssemblyName System.IO.Compression.FileSystem
if (!$InnoCompiler) {
    $portable = Join-Path $OutDir "$releaseName-Windows-x64.zip"
    [IO.Compression.ZipFile]::CreateFromDirectory(
        $appDir, $portable, [IO.Compression.CompressionLevel]::Optimal, $true)
    Get-FileHash -LiteralPath $portable -Algorithm SHA256 |
        ForEach-Object { "$($_.Hash.ToLowerInvariant())  $(Split-Path -Leaf $_.Path)" } |
        Set-Content -LiteralPath (Join-Path $OutDir "SHA256SUMS.txt") -Encoding ascii
    Get-Item -LiteralPath $exe, $portable | Select-Object FullName, Length
    return
}
if (git -C $repo status --porcelain) { throw "Commit release source before packaging the installer." }
git -C $repo archive --format=zip --prefix=Trichrome-Lab/ "--output=$sourceZip" HEAD
if ($LASTEXITCODE -ne 0) { throw "Cannot archive release commit." }
Copy-Item -LiteralPath $sourceZip -Destination $appDir
Copy-Item -LiteralPath (Join-Path $repo "packaging\windows\Trichrome-Lab-Setup.iss") -Destination $StageDir
Copy-Item -LiteralPath (Join-Path $repo "resources\AppIcon.ico") -Destination $StageDir

$appFiles = Get-ChildItem -LiteralPath $appDir -Recurse -File | Sort-Object FullName
$appFiles | ForEach-Object {
    $hash = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    $relative = $_.FullName.Substring($appDir.Length + 1).Replace("\", "/")
    "$hash  $relative"
} | Set-Content -LiteralPath (Join-Path $OutDir "RUNTIME_SHA256SUMS.txt") -Encoding utf8

& $InnoCompiler "/O$OutDir" (Join-Path $StageDir "Trichrome-Lab-Setup.iss") `
    *> (Join-Path $OutDir "installer-build.log")
if ($LASTEXITCODE -ne 0) { throw "Installer compilation failed; see installer-build.log" }
$installer = Join-Path $OutDir "$releaseName-Windows-x64-Setup.exe"
Get-FileHash -LiteralPath $installer, $sourceZip -Algorithm SHA256 |
    ForEach-Object { "$($_.Hash.ToLowerInvariant())  $(Split-Path -Leaf $_.Path)" } |
    Set-Content -LiteralPath (Join-Path $OutDir "SHA256SUMS.txt") -Encoding ascii
Get-Item -LiteralPath $installer, $sourceZip | Select-Object FullName, Length
