param([switch]$Tests, [switch]$Publish, [ValidateSet("amd64","arm64")][string]$Arch = $(if ($env:PROCESSOR_ARCHITECTURE -eq "ARM64") {"arm64"} else {"amd64"}))
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path
if ($Publish) {
    if ($PSBoundParameters.ContainsKey("Arch")) { throw "Packaging builds both architectures; use -Publish without -Arch." }
    & python "$root/tools/package.py" windows
    exit $LASTEXITCODE
}
$releaseBuild = if ($Arch -eq "arm64") {"$root/build/native-arm64"} else {"$root/build/native"}
# Testing defines additional native instrumentation and must not replace the
# release GUI, invalidate its checksum, or force a complete release rebuild.
$build = if ($Tests) {"$root/build/windows-tests-$Arch"} else {$releaseBuild}
New-Item -ItemType Directory -Force -Path $build | Out-Null
$archive = "$build/zlib-1.4.tar.gz"
$hash = "02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584"
function Test-ZlibArchive([string]$path) {
    (Test-Path -LiteralPath $path -PathType Leaf) -and
        ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -eq $hash)
}
$repaired = $false
if (!(Test-ZlibArchive $archive)) {
    # A failed download must never poison the persistent build cache. Reuse
    # only verified inputs and publish a replacement on the same filesystem.
    $staged = "$build/.zlib-1.4-$([Guid]::NewGuid().ToString('N')).tar.gz"
    try {
        foreach ($candidate in @("$releaseBuild/zlib-1.4.tar.gz", "$root/build/native/zlib-1.4.tar.gz",
                                "$root/build/native-arm64/zlib-1.4.tar.gz", "$root/build/windows-tests-amd64/zlib-1.4.tar.gz",
                                "$root/build/windows-tests-arm64/zlib-1.4.tar.gz")) {
            if ($candidate -ne $archive -and (Test-ZlibArchive $candidate)) {
                Copy-Item -LiteralPath $candidate -Destination $staged
                break
            }
        }
        if (!(Test-Path -LiteralPath $staged)) {
            # The official release asset publishes the same pinned SHA-256 as
            # zlib.net. A transport error or an HTML/error response is a failed
            # attempt, not a replacement for the verified archive.
            foreach ($uri in @('https://github.com/madler/zlib/releases/download/v1.4/zlib-1.4.tar.gz',
                               'https://zlib.net/fossils/zlib-1.4.tar.gz',
                               'https://zlib.net/zlib-1.4.tar.gz')) {
                try {
                    Invoke-WebRequest -Uri $uri -OutFile $staged -TimeoutSec 120
                    if (Test-ZlibArchive $staged) { break }
                    Write-Warning "zlib SHA-256 mismatch: $uri"
                } catch {
                    Write-Warning "zlib download failed: $uri ($($_.Exception.Message))"
                }
                if (Test-Path -LiteralPath $staged) { Remove-Item -LiteralPath $staged -Force }
            }
        }
        if (!(Test-ZlibArchive $staged)) { throw "Invalid zlib archive: no source matched the pinned SHA-256" }
        Move-Item -LiteralPath $staged -Destination $archive -Force
        $repaired = $true
    } finally {
        if (Test-Path -LiteralPath $staged) { Remove-Item -LiteralPath $staged -Force }
    }
}
$missing = @('adler32.c','crc32.c','deflate.c','trees.c','zutil.c','zlib.h','zconf.h') |
    Where-Object { !(Test-Path -LiteralPath "$build/zlib-1.4/$_" -PathType Leaf) }
if ($repaired -or $missing) { tar -xf $archive -C $build }
$options = @()
if ($Arch -eq "arm64") {
    # Keep cross-builds out of the x64 CMake cache. Never fall back to an x64
    # compiler: the package also independently inspects the resulting PE header.
    $triplet="aarch64-w64-mingw32"
    $candidates=@()
    if ($env:TAILNOVA_LLVM_MINGW) { $candidates+= (Join-Path $env:TAILNOVA_LLVM_MINGW "bin") }
    $candidates+=@(Get-ChildItem "$root/build/toolchain/llvm-mingw-*/bin" -Directory -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | ForEach-Object FullName)
    $fromPath=Get-Command "$triplet-clang.exe" -ErrorAction SilentlyContinue
    if ($fromPath) { $candidates+=(Split-Path $fromPath.Source) }
    $bin=$candidates | Where-Object { Test-Path (Join-Path $_ "$triplet-clang++.exe") } | Select-Object -First 1
    if (!$bin) { throw "Install LLVM-MinGW and set TAILNOVA_LLVM_MINGW to its root (or place it in build/toolchain)." }
    $rc=Join-Path $bin "$triplet-windres.exe"
    if (!(Test-Path $rc)) { throw "Missing LLVM-MinGW ARM64 resource compiler: $rc" }
    $bin=$bin.Replace([char]92,[char]47);$rc=$rc.Replace([char]92,[char]47)
    $options=@("-DCMAKE_SYSTEM_NAME=Windows","-DCMAKE_SYSTEM_PROCESSOR=ARM64","-DCMAKE_C_COMPILER=$bin/$triplet-clang.exe","-DCMAKE_CXX_COMPILER=$bin/$triplet-clang++.exe","-DCMAKE_RC_COMPILER=$rc")
}
if (!(Test-Path "$build/build.ninja")) { $options+=@("--fresh") }
cmake -G Ninja -S $PSScriptRoot -B $build -DCMAKE_BUILD_TYPE=MinSizeRel "-DNATIVE_TESTS:BOOL=$($Tests.IsPresent)" @options
# Match the Linux build's opt-in concurrency limit (useful on a busy desktop).
$jobs=5
if ($env:TAILNOVA_JOBS) {
    if (![int]::TryParse($env:TAILNOVA_JOBS,[ref]$jobs) -or $jobs -lt 1 -or $jobs -gt 128) { throw "Invalid TAILNOVA_JOBS" }
}
cmake --build $build --parallel $jobs
