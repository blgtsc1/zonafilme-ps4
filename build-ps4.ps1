<#
.SYNOPSIS
    Compiles ZonaFilme PS4 (TITLE_ID: ZNFL00001) natively on Windows using PowerShell + LLVM + OpenOrbis/PacBrew.
.EXAMPLE
    .\build-ps4.ps1
    .\build-ps4.ps1 -Clean
#>
[CmdletBinding()]
param(
    [string]$TitleId = "ZNFL00001",
    [string]$ContentId = "IV0000-ZNFL00001_00-ZONAFILMEPS4HBRW",
    [string]$AppTitle = "ZonaFilme PS4",
    [string]$AppVersion = "01.01",
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'

$ProjectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $ProjectRoot

Write-Host "=== ZonaFilme PS4 ($TitleId) Build ===" -ForegroundColor Red

# 1. Auto-detect toolchain root (.\.toolchain or D:\ps4\ps4\.toolchain)
$CandidateToolchains = @(
    @(
        (Join-Path $ProjectRoot '.toolchain'),
        'D:\ps4\ps4\.toolchain'
    ) | Where-Object { $_ -and (Test-Path $_) }
)

if ($CandidateToolchains.Count -eq 0) {
    throw "OpenOrbis PS4 toolchain not found in '.\.toolchain' or 'D:\ps4\ps4\.toolchain'."
}

$TcRoot  = $CandidateToolchains[0]
$OoDir   = Join-Path $TcRoot 'openorbis'
$LlvmBin = Join-Path $TcRoot 'llvm\bin'
$WinBin  = Join-Path $TcRoot 'winbin'

$ClangXX     = Join-Path $LlvmBin 'clang++.exe'
$LdLld       = Join-Path $LlvmBin 'ld.lld.exe'
$CreateFself = Join-Path $WinBin  'create-fself.exe'
$PkgTool     = Join-Path $WinBin  'pkgtool\PkgTool.exe'

Write-Host "[TOOLCHAIN] $TcRoot" -ForegroundColor Cyan

foreach ($tool in @($ClangXX, $LdLld, $CreateFself, $PkgTool)) {
    if (-not (Test-Path $tool)) {
        throw "Missing required toolchain binary: $tool"
    }
}

$BuildDir    = Join-Path $ProjectRoot 'build'
$ObjDir      = Join-Path $BuildDir 'obj'
$PkgDir      = Join-Path $ProjectRoot 'pkg'
$SceSysDir   = Join-Path $PkgDir 'sce_sys'
$SceModDir   = Join-Path $PkgDir 'sce_module'
$PkgAssets   = Join-Path $PkgDir 'assets'
$TargetElf   = Join-Path $BuildDir 'zonafilme.elf'
$TargetOelf  = Join-Path $BuildDir 'zonafilme.oelf'
$TargetEboot = Join-Path $PkgDir 'eboot.bin'
$TargetPkg   = Join-Path $ProjectRoot 'ZonaFilme-PS4.pkg'

if ($Clean) {
    Write-Host "[CLEAN] Removing build/, pkg/, and *.pkg..." -ForegroundColor Yellow
    Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $BuildDir, $PkgDir, $TargetPkg
    Get-ChildItem -Path $ProjectRoot -Filter '*.pkg' -ErrorAction SilentlyContinue | Remove-Item -Force
}

New-Item -ItemType Directory -Force -Path $ObjDir, $SceSysDir, (Join-Path $SceSysDir 'about'), $SceModDir, $PkgAssets | Out-Null

# 2. Compile C++17 sources for x86_64-pc-freebsd12-elf (PS4 / OpenOrbis)
$Sources = @(
    'src\main.cpp',
    'src\models.cpp',
    'src\mini_json.cpp',
    'src\direct_http_engine.cpp',
    'src\http_client.cpp',
    'src\local_http_bridge.cpp',
    'src\api_client.cpp',
    'src\storage.cpp',
    'src\subtitle_parser.cpp',
    'src\image_cache.cpp',
    'src\media_player.cpp',
    'src\ui_renderer.cpp',
    'src\app.cpp'
)

$CxxFlags = @(
    '--target=x86_64-pc-freebsd12-elf',
    '-std=c++17',
    '-O2',
    '-fPIC',
    '-funwind-tables',
    '-fexceptions',
    '-fcxx-exceptions',
    '-Wall', '-Wextra', '-Wno-unused-parameter',
    '-D__PS4__', '-D__OPENORBIS__', '-D__ORBIS__', '-DPS4',
    '-D__BSD_VISIBLE', '-D_BSD_SOURCE',
    '-isysroot', $OoDir,
    '-I', (Join-Path $ProjectRoot 'include'),
    '-isystem', (Join-Path $OoDir 'include\c++\v1'),
    '-isystem', (Join-Path $OoDir 'include'),
    '-I', (Join-Path $OoDir 'usr\include'),
    '-I', (Join-Path $OoDir 'usr\include\SDL2')
)

$ObjFiles = New-Object System.Collections.Generic.List[string]
foreach ($relSrc in $Sources) {
    $srcPath = Join-Path $ProjectRoot $relSrc
    $baseName = [System.IO.Path]::GetFileNameWithoutExtension($relSrc)
    $objPath = Join-Path $ObjDir "$baseName.o"
    $ObjFiles.Add($objPath)

    if (-not $Clean -and (Test-Path $objPath) -and ((Get-Item $objPath).LastWriteTimeUtc -ge (Get-Item $srcPath).LastWriteTimeUtc)) {
        Write-Host "[CXX] $relSrc (cached)" -ForegroundColor DarkGray
        continue
    }

    Write-Host "[CXX] $relSrc" -ForegroundColor Green
    & $ClangXX @CxxFlags -c $srcPath -o $objPath
    if ($LASTEXITCODE -ne 0) {
        throw "Compilation failed for $relSrc (exit code $LASTEXITCODE)"
    }
}

# 3. Link PS4 ELF with ld.lld
Write-Host "[LD] Linking build\zonafilme.elf..." -ForegroundColor Green
$LdArgs = @(
    '-m', 'elf_x86_64',
    '-pie',
    '--script', (Join-Path $OoDir 'link.x'),
    '--eh-frame-hdr',
    '--wrap=clock_gettime',
    '-L', (Join-Path $OoDir 'lib'),
    '-L', (Join-Path $OoDir 'usr\lib'),
    '-o', $TargetElf,
    '--as-needed',
    '--start-group',
    (Join-Path $OoDir 'lib\crt1.o'),
    (Join-Path $OoDir 'lib\crti.o')
) + $ObjFiles.ToArray() + @(
    '-lSDL2_ttf', '-lSDL2_image', '-lSDL2', '-lsamplerate',
    '-lfreetype', '-lpng16', '-lpng', '-ljpeg', '-lwebp', '-lbz2',
    '-lavformat', '-lavcodec', '-lswscale', '-lswresample', '-lavutil',
    '-lcurl', '-lmbedtls', '-lmbedx509', '-lmbedcrypto', '-lz',
    '-lc++', '-lc++abi', '-lunwind', '-lpthread', '-lc', '-lm',
    '-lclang_rt.builtins-x86_64',
    '-lkernel',
    '-lSceLibcInternal', '-lSceSystemService', '-lSceSysUtil',
    '-lSceSysmodule', '-lSceUserService', '-lSceAudioOut', '-lScePad',
    '-lScePigletv2VSH', '-lSceNet',
    (Join-Path $OoDir 'lib\crtn.o'),
    '--end-group'
)

& $LdLld @LdArgs
if ($LASTEXITCODE -ne 0) {
    throw "Linking failed (exit code $LASTEXITCODE)"
}

# 4. Create PS4 FSELF (pkg\eboot.bin) with Piglet-capable AUTH_INFO
Write-Host "[FSELF] Creating pkg\eboot.bin..." -ForegroundColor Green
$env:OO_PS4_TOOLCHAIN = $OoDir
$AuthInfo = '000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000'
& $CreateFself "-in=$TargetElf" "--out=$TargetOelf" "--eboot=$TargetEboot" "--paid" "0x3800000000000035" "--authinfo" $AuthInfo
if ($LASTEXITCODE -ne 0) {
    throw "create-fself failed (exit code $LASTEXITCODE)"
}

# 5. Stage runtime assets & required PS4 sce_module / sce_sys files
Write-Host "[ASSETS] Staging fonts, CA bundle, and PS4 PRX modules..." -ForegroundColor Green
$SrcAssets = 'D:\ps4\ps4\assets'
foreach ($f in @('cacert.pem', 'font.ttf', 'font_bold.ttf')) {
    $srcFile = Join-Path $SrcAssets $f
    if (Test-Path $srcFile) {
        Copy-Item $srcFile (Join-Path $PkgAssets $f) -Force
    } else {
        Write-Warning "Asset missing from ${SrcAssets}: $f"
    }
}

$PigletSample = Join-Path $OoDir 'samples\piglet'
if (Test-Path (Join-Path $PigletSample 'sce_module\libc.prx')) {
    Copy-Item (Join-Path $PigletSample 'sce_module\libc.prx') (Join-Path $SceModDir 'libc.prx') -Force
}
if (Test-Path (Join-Path $PigletSample 'sce_module\libSceFios2.prx')) {
    Copy-Item (Join-Path $PigletSample 'sce_module\libSceFios2.prx') (Join-Path $SceModDir 'libSceFios2.prx') -Force
}
if (Test-Path (Join-Path $PigletSample 'sce_sys\about\right.sprx')) {
    Copy-Item (Join-Path $PigletSample 'sce_sys\about\right.sprx') (Join-Path $SceSysDir 'about\right.sprx') -Force
}

# 6. Generate sce_sys/icon0.png, pic0.png, param.sfo, and pkg/pkg.gp4
Write-Host "[ASSETS] Generating icon0.png, pic0.png, param.sfo, pkg.gp4..." -ForegroundColor Green
$GenScript = Join-Path $ProjectRoot 'scripts\generate_assets.py'
& python $GenScript --pkgtool $PkgTool
if ($LASTEXITCODE -ne 0) {
    throw "generate_assets.py failed (exit code $LASTEXITCODE)"
}

# 7. Build final PS4 PKG with PkgTool.exe
Write-Host "[PKG] Building $TargetPkg..." -ForegroundColor Green
$Gp4Path = Join-Path $PkgDir 'pkg.gp4'
& $PkgTool pkg_build $Gp4Path $ProjectRoot
if ($LASTEXITCODE -ne 0) {
    throw "PkgTool.exe pkg_build failed (exit code $LASTEXITCODE)"
}

$RawPkg = Join-Path $ProjectRoot "$ContentId.pkg"
if (Test-Path $RawPkg) {
    Move-Item -Path $RawPkg -Destination $TargetPkg -Force
}
if (-not (Test-Path $TargetPkg)) {
    throw "Expected output package not found: $TargetPkg"
}

$pkgInfo = Get-Item $TargetPkg
Write-Host ""
Write-Host "[DONE] Built $($pkgInfo.FullName) ($([math]::Round($pkgInfo.Length / 1MB, 2)) MB)" -ForegroundColor Cyan
