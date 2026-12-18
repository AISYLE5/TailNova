param([switch]$Tests, [switch]$Publish)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../../..").Path
$build = "$root/build/native"
New-Item -ItemType Directory -Force -Path $build | Out-Null
$archive = "$build/zlib-1.4.tar.gz"
$hash = "02dd159783677a749c04adbdd02b55b8a2bcc7e054f51b76b549199a916ad584"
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
cmake -G Ninja -S $PSScriptRoot -B $build -DCMAKE_BUILD_TYPE=MinSizeRel "-DNATIVE_TESTS:BOOL=$($Tests.IsPresent)"
cmake --build $build --parallel 5
if ($Publish) {
    New-Item -ItemType Directory -Force "$root/dist" | Out-Null
    $dest = "$root/dist/TailBridge.exe"
    if (Test-Path $dest) {
        if ((Get-FileHash $dest).Hash -eq (Get-FileHash "$build/TailBridge.exe").Hash) { return }
        New-Item -ItemType Directory -Force D:\DELETE | Out-Null
        Move-Item -LiteralPath $dest -Destination "D:\DELETE\TailBridge-$([guid]::NewGuid()).exe"
    }
    Copy-Item -LiteralPath "$build/TailBridge.exe" -Destination $dest
}
