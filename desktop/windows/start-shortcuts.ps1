# Manage only TailNova-owned .lnk files, never the user's Start pin database.
param([Parameter(Mandatory)][ValidateSet('Add','Remove')] [string]$Action,
      [Parameter(Mandatory)][string]$Folder, [Parameter(Mandatory)][string]$AppRoot)
$ErrorActionPreference='Stop'
try {
    $Folder=[IO.Path]::GetFullPath($Folder); $AppRoot=[IO.Path]::GetFullPath($AppRoot)
    $gui=Join-Path $AppRoot 'TailNova.exe'
    $main=Join-Path $Folder 'TailNova.lnk'
    $ws=New-Object -ComObject WScript.Shell
    function Plain($path) {
        $i=Get-Item -Force -LiteralPath $path -ErrorAction SilentlyContinue
        return ($null -ne $i -and !($i.Attributes -band [IO.FileAttributes]::ReparsePoint))
    }
    function OwnMainLink {
        $path=$main
        if (!(Plain $path) -or !(Test-Path -LiteralPath $path -PathType Leaf)) { return $false }
        $l=$ws.CreateShortcut($path)
        return [string]::Equals($l.TargetPath,$gui,[StringComparison]::OrdinalIgnoreCase) -and [string]::IsNullOrWhiteSpace($l.Arguments)
    }
    if (!(Plain $Folder)) { throw 'Unsafe or missing shortcut folder' }
    if ($Action -eq 'Add') {
        if (!(Test-Path -LiteralPath $gui -PathType Leaf)) { throw 'Missing TailNova desktop app' }
        if (Test-Path -LiteralPath $main) {
            if (!(OwnMainLink)) { throw 'Existing shortcut belongs to another application' }
        } else {
            $tmp=Join-Path $Folder ('.tailnova-'+[guid]::NewGuid().ToString('N')+'.lnk')
            try {
                $l=$ws.CreateShortcut($tmp); $l.TargetPath=$gui; $l.WorkingDirectory=$AppRoot
                $l.IconLocation=$gui+',0'; $l.Description='TailNova'; $l.Save()
                [IO.File]::Move($tmp,$main)
            } finally { if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp } }
        }
    } elseif (OwnMainLink) { Remove-Item -LiteralPath $main -ErrorAction Stop }
    exit 0
} catch { [Console]::Error.WriteLine($_.Exception.Message);exit 1 }
