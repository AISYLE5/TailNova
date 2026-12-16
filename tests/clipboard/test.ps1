$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = (Resolve-Path "$PSScriptRoot/../..").Path
$out = Join-Path $root ("build/interop-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $out | Out-Null
dotnet build "$PSScriptRoot/Interop.csproj" --artifacts-path "$out/artifacts" -o "$out/bin"
javac -encoding UTF-8 -d $out "$root/share-app/java/com/paras/tailbridge/ClipWire.java" "$PSScriptRoot/Interop.java"
& "$out/bin/Interop.exe" $out write
java -cp $out com.paras.tailbridge.Interop $out
& "$out/bin/Interop.exe" $out check
java -cp $out com.paras.tailbridge.Interop $out check
dotnet build "$PSScriptRoot/../windows-clipboard/TailBridge.Clipboard.Tests.csproj" --artifacts-path "$out/artifacts" -o "$out/windows"
& "$out/windows/TailBridge.Clipboard.Tests.exe"
