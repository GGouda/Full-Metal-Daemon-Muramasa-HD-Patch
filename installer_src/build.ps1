param(
    [string]$OutExe = (Join-Path $PSScriptRoot "Install_Muramasa_HD_Patch.exe")
)

$ErrorActionPreference = "Stop"
$srcDir = $PSScriptRoot
$resObj = Join-Path $srcDir "patch_installer.res"

Write-Host "Compiling resources..." -ForegroundColor Cyan
& zig rc /fo $resObj (Join-Path $srcDir "patch_installer.rc")
if ($LASTEXITCODE -ne 0) { throw "zig rc failed ($LASTEXITCODE)" }

Write-Host "Compiling installer executable..." -ForegroundColor Cyan
$ccArgs = @(
    "cc",
    "-target", "x86_64-windows-gnu",
    "-O2",
    "-s",
    "-DUNICODE",
    "-D_UNICODE",
    "-DWIN32_LEAN_AND_MEAN",
    "-Wall",
    "-Wextra",
    "-Wno-unused-parameter",
    (Join-Path $srcDir "patch_installer.c"),
    $resObj,
    "-o", $OutExe,
    "-Wl,--subsystem,windows",
    "-luser32",
    "-lgdi32",
    "-lcomctl32",
    "-lshell32",
    "-lole32",
    "-luuid",
    "-ladvapi32",
    "-lwinhttp",
    "-lbcrypt",
    "-ldwmapi"
)
& zig @ccArgs
if ($LASTEXITCODE -ne 0) { throw "zig cc failed ($LASTEXITCODE)" }

Remove-Item -Force -ErrorAction SilentlyContinue $resObj

$item = Get-Item -LiteralPath $OutExe
$hash = (Get-FileHash -LiteralPath $OutExe -Algorithm SHA256).Hash.ToLowerInvariant()
Write-Host ("Built: {0} ({1:N0} bytes)" -f $item.FullName, $item.Length) -ForegroundColor Green
Write-Host ("SHA-256: {0}" -f $hash) -ForegroundColor Green
