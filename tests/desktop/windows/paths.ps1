# Shared disposable file-tree guard, compatible with Windows PowerShell 5.
function New-TestDirectory([string]$Base,[string]$Prefix) {
    if ($Prefix -notmatch '^[A-Za-z0-9-]+-$') {throw 'Invalid fixture prefix'}
    $basePath=[IO.Path]::GetFullPath((Resolve-Path -LiteralPath $Base).Path).TrimEnd([char]92)
    $path=Join-Path $basePath ($Prefix + [guid]::NewGuid().ToString('N'))
    # Do not accept a pre-existing directory, even with the generated name.
    return (New-Item -ItemType Directory -Path $path -ErrorAction Stop).FullName
}
function Remove-TestDirectory([string]$Base,[string]$Path,[string]$Prefix) {
    $basePath=[IO.Path]::GetFullPath((Resolve-Path -LiteralPath $Base).Path).TrimEnd([char]92)
    $item=Get-Item -LiteralPath $Path -Force -ErrorAction Stop
    if (!$item.PSIsContainer -or $item.Parent.FullName -ne $basePath -or
        $item.Name -notmatch ('^'+[regex]::Escape($Prefix)+'[0-9a-f]{32}$')) {
        throw "Refusing to remove unexpected fixture: $Path"
    }
    # Never traverse directory junctions or symbolic links when deleting files.
    $pending=New-Object 'System.Collections.Generic.Stack[string]'
    $pending.Push($item.FullName)
    while ($pending.Count) {
        $entry=Get-Item -LiteralPath $pending.Pop() -Force
        if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Refusing to remove fixture with reparse point: $($entry.FullName)"
        }
        if ($entry.PSIsContainer) {
            foreach ($child in [IO.Directory]::EnumerateFileSystemEntries($entry.FullName)) {
                $pending.Push($child)
            }
        }
    }
    Remove-Item -LiteralPath $item.FullName -Recurse -Force
}
