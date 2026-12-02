param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$Audio)
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class LoginWindows {
    public delegate bool Visit(IntPtr window, IntPtr data);
    [DllImport("user32.dll")] static extern bool EnumWindows(Visit visit, IntPtr data);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowText(IntPtr window, StringBuilder text, int length);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window, out uint pid);
    public static bool HasFocus(int owner) {
        uint id; GetWindowThreadProcessId(GetForegroundWindow(), out id); return id == owner;
    }
    public static bool Visible(int owner, string title) {
        bool found = false;
        EnumWindows((window, data) => {
            uint id; GetWindowThreadProcessId(window, out id);
            if (owner != id || !IsWindowVisible(window)) return true;
            var text = new StringBuilder(256); GetWindowText(window, text, text.Capacity);
            if (text.ToString() == title) found = true;
            return !found;
        }, IntPtr.Zero);
        return found;
    }
}
'@
$dir = New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ('muse-login-' + [guid]::NewGuid()))
$options = @('--data-dir', ('"{0}"' -f $dir.FullName), '--preview', '--audio-file', ('"{0}"' -f $Audio))
$processes = @()
try {
    [IO.File]::WriteAllText((Join-Path $dir 'settings.json'), '{"selected":"io.muse.spectrum-bars","widgets":[{"id":"io.muse.now-playing"}]}')
    $owner = Start-Process -FilePath $Exe -ArgumentList (@('--login-start') + $options) -WindowStyle Hidden -PassThru
    $processes += $owner
    $until = [DateTime]::UtcNow.AddSeconds(12)
    do {
        if ($owner.HasExited) { throw "Login instance exited early: $($owner.ExitCode)" }
        if ([LoginWindows]::HasFocus($owner.Id)) { throw 'Login instance took foreground focus' }
        if ([LoginWindows]::Visible($owner.Id, 'muse')) { throw 'Login start unexpectedly displayed Hub' }
        if ([LoginWindows]::Visible($owner.Id, '挂件示例')) { break }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $until)
    if (-not [LoginWindows]::Visible($owner.Id, '挂件示例')) { throw 'Saved widget not restored' }
    $descriptor = Get-Content -Raw -LiteralPath (Join-Path $dir 'mcp.json') | ConvertFrom-Json
    $endpoint = [uri]$descriptor.url
    if ($endpoint.Scheme -ne 'http' -or $endpoint.Host -ne '127.0.0.1') { throw 'Unexpected local endpoint' }
    $headers = @{ Authorization = "Bearer $($descriptor.token)"; Accept = 'application/json, text/event-stream' }
    $rpc = '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"muse_get_state","arguments":{}}}'
    $until = [DateTime]::UtcNow.AddSeconds(6)
    do {
        $result = Invoke-RestMethod -Uri $endpoint -NoProxy -TimeoutSec 2 -Method Post -Headers $headers -ContentType 'application/json' -Body $rpc
        $state = $result.result.structuredContent
        if ($state.wallpaper.ready -and $state.widgets[0].ready) { break }
        Start-Sleep -Milliseconds 100
    } while ([DateTime]::UtcNow -lt $until)
    if ($state.wallpaper.id -ne 'io.muse.spectrum-bars' -or !$state.wallpaper.ready -or $state.widgets.Count -ne 1 -or !$state.widgets[0].ready) {
        throw 'Saved wallpaper and widget failed to become ready'
    }
    if ([LoginWindows]::Visible($owner.Id, 'muse') -or [LoginWindows]::HasFocus($owner.Id)) { throw 'Login was not quiet' }
    $second = Start-Process -FilePath $Exe -ArgumentList (@('--login-start') + $options) -WindowStyle Hidden -PassThru
    $processes += $second
    if (!$second.WaitForExit(5000) -or $second.ExitCode -ne 0) { throw 'Duplicate login start did not exit successfully' }
    Start-Sleep -Milliseconds 250
    if ([LoginWindows]::Visible($owner.Id, 'muse')) { throw 'Duplicate login start activated the existing Hub' }
    $manual = Start-Process -FilePath $Exe -ArgumentList $options -WindowStyle Hidden -PassThru
    $processes += $manual
    if (!$manual.WaitForExit(5000) -or $manual.ExitCode -ne 0) { throw 'Manual launch did not reuse the running instance' }
    $until = [DateTime]::UtcNow.AddSeconds(4)
    while (![LoginWindows]::Visible($owner.Id, 'muse') -and [DateTime]::UtcNow -lt $until) { Start-Sleep -Milliseconds 50 }
    if (![LoginWindows]::Visible($owner.Id, 'muse')) { throw 'Manual launch did not open the original Hub' }
    Write-Output 'PASS: login command restored wallpaper and widget without activating Hub; duplicate stayed quiet; manual launch opened the original Hub.'
} finally {
    foreach ($p in $processes) { if (!$p.HasExited) { $p.Kill(); $p.WaitForExit() } }
    $target = [IO.Path]::GetFullPath($dir.FullName)
    if ([IO.Path]::GetDirectoryName($target) -eq [IO.Path]::GetTempPath().TrimEnd('\') -and $dir.Name -match '^muse-login-[0-9a-f-]{36}$') {
        Remove-Item -LiteralPath $target -Recurse -Force
    }
}
