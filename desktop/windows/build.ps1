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
if (!(Test-Path -LiteralPath $archive)) {
    # Reuse the same pinned archive across releases and isolated test builds;
    # the hash check below still verifies every copied input.
    foreach ($candidate in @("$releaseBuild/zlib-1.4.tar.gz", "$root/build/native/zlib-1.4.tar.gz",
                            "$root/build/native-arm64/zlib-1.4.tar.gz", "$root/build/windows-tests-amd64/zlib-1.4.tar.gz",
                            "$root/build/windows-tests-arm64/zlib-1.4.tar.gz")) {
        if ($candidate -ne $archive -and (Test-Path -LiteralPath $candidate -PathType Leaf)) {
            Copy-Item -LiteralPath $candidate -Destination $archive
            break
        }
    }
}
if (!(Test-Path $archive)) {
    $manager = 'D:\APP\Mister Download Manager\misterdownloadmanager-cli.exe'
    $url = 'https://zlib.net/zlib-1.4.tar.gz'
    if (Test-Path $manager) {
        & $manager get $url -o $archive --checksum "sha256:$hash" -c 1
    } else {
        Invoke-WebRequest -Uri $url -OutFile $archive
    }
}
if ((Get-FileHash -LiteralPath $archive).Hash -ne $hash) { throw "Invalid zlib archive" }
if (!(Test-Path "$build/zlib-1.4/deflate.c")) { tar -xf $archive -C $build }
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
