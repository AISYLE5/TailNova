# Clean-install fixture: the helper receives only temporary paths. No shell pins.
$ErrorActionPreference='Stop'
$root=Join-Path $env:TEMP ('TailNova-links-'+[guid]::NewGuid().ToString('N'))
$programs=Join-Path $root 'Programs'; $install=Join-Path $root 'App'
$gui=Join-Path $install 'TailNova.exe';$cli=Join-Path $install 'bin\tailnova.exe'
New-Item -ItemType Directory -Path $programs,(Join-Path $install 'bin') -Force | Out-Null
New-Item -ItemType File -Path $gui,$cli | Out-Null
$ws=New-Object -ComObject WScript.Shell
function FixtureLink($path,$target,$a) { $l=$ws.CreateShortcut($path);$l.TargetPath=$target;$l.Arguments=$a;$l.Save() }
$script=Join-Path $PSScriptRoot '../../desktop/windows/start-shortcuts.ps1'
function Run([string]$op,[int]$code=0) {
  & powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File $script $op $programs $install
  if($LASTEXITCODE -ne $code){throw "$op returned $LASTEXITCODE instead of $code"}
}
function Assert($ok,[string]$why){if(!$ok){throw $why}}
try {
  $main=Join-Path $programs 'TailNova.lnk'
  Run Add;Assert (Test-Path -LiteralPath $main) 'Missing All apps root entry'
  Assert (@(Get-ChildItem -LiteralPath $programs -Force).Count -eq 1) 'Only the main entry should be created'
  $l=$ws.CreateShortcut($main);Assert ($l.TargetPath -ieq $gui -and $l.Arguments -eq '' -and $l.WorkingDirectory -ieq $install) 'Wrong target/work directory'
  Run Add;Run Remove;Assert (!(Test-Path -LiteralPath $main)) 'Owned main entry was not removed'
  FixtureLink $main $cli 'status';Run Add 1;Run Remove
  Assert ($ws.CreateShortcut($main).Arguments -eq 'status') 'Foreign main entry was overwritten or removed'
  Write-Output 'PASS: clean install; root GUI only; repair/removal; foreign main entry retained'
} finally {
  $resolved=(Resolve-Path -LiteralPath $root).Path
  $base=(Resolve-Path -LiteralPath $env:TEMP).Path
  if([IO.Path]::GetDirectoryName($resolved) -eq $base -and [IO.Path]::GetFileName($resolved) -match '^TailNova-links-[a-f0-9]{32}$'){Remove-Item -LiteralPath $resolved -Recurse -Force}
}
