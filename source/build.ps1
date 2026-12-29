param(
    [string]$Zig = "zig"
)

$ErrorActionPreference = "Stop"
$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$projRoot  = Split-Path -Parent $scriptDir
$outDir    = Join-Path $projRoot "Realistic Helmet IR\native"
$outDll    = Join-Path $outDir "realistic_helmet_ir.dll"
$srcFile   = Join-Path $scriptDir "realistic_helmet_ir.c"

if (-not (Test-Path $outDir)) {
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null
}

$args = @(
    "cc",
    "-target", "x86_64-windows-gnu",
    "-shared",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-I", $scriptDir,
    $srcFile,
    "-o", $outDll,
    "-lopengl32",
    "-luser32",
    "-lkernel32"
)

& $Zig @args
if ($LASTEXITCODE -ne 0) {
    throw "Compilation failed with exit code $LASTEXITCODE"
}

Get-ChildItem -Path $outDir -Include *.pdb,*.lib -File -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue

$size = (Get-Item $outDll).Length
Write-Output "Built: $outDll ($size bytes)"
