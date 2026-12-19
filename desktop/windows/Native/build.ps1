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
$go = (Get-Command go -ErrorAction SilentlyContinue).Source
if (!$go) { $go = "$root/build/go-sdk/go/bin/go.exe" }
& $go -C "$root/clipboard" build -trimpath -ldflags="-s -w" -o "$build/tbclip3.exe" .
if ($Publish) {
    $dist = Join-Path $root 'dist'
    New-Item -ItemType Directory -Force $dist | Out-Null
    $dest = Join-Path $dist 'TailBridge.exe'
    $source = Join-Path $build 'TailBridge.exe'
    $hasOld = Test-Path -LiteralPath $dest
    if ($hasOld -and (Get-FileHash -LiteralPath $dest).Hash -eq (Get-FileHash -LiteralPath $source).Hash) { return }
    $id = [guid]::NewGuid().ToString('N')
    $staged = Join-Path $dist ".TailBridge-$id.tmp"
    try {
        Copy-Item -LiteralPath $source -Destination $staged
        if ($hasOld) {
            $history = Join-Path $dist '_history'
            New-Item -ItemType Directory -Force $history | Out-Null
            $backup = Join-Path $history "TailBridge-$id.exe"
            [IO.File]::Replace($staged, $dest, $backup)
        } else {
            [IO.File]::Move($staged, $dest)
        }
    } finally {
        if (Test-Path -LiteralPath $staged -PathType Leaf) {
            Remove-Item -LiteralPath $staged
        }
    }
}
