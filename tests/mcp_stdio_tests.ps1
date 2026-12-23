# Test the real GUI executable over redirected binary stdio. Never start a network job.
param([Parameter(Mandatory=$true)][string]$Exe)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$utf8 = [Text.UTF8Encoding]::new($false, $true)
$psi = [Diagnostics.ProcessStartInfo]::new()
$psi.FileName = (Resolve-Path -LiteralPath $Exe).Path
$psi.Arguments = '--mcp'
$psi.WorkingDirectory = Split-Path -Parent $psi.FileName
$psi.UseShellExecute = $false
$psi.RedirectStandardInput = $true
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.StandardOutputEncoding = $utf8
$psi.StandardErrorEncoding = [Text.Encoding]::UTF8
$script:checks = 0
function Check($Condition, [string]$Message) {
    if (!$Condition) { throw "MCP check failed: $Message" }
    $script:checks++
}
function Send-Line([string]$Line) {
    $bytes = $utf8.GetBytes($Line + "`n")
    $write = $pipe.WriteAsync($bytes, 0, $bytes.Length)
    if (!$write.Wait(10000)) { throw 'MCP write timeout' }
    $flush = $pipe.FlushAsync()
    if (!$flush.Wait(10000)) { throw 'MCP flush timeout' }
}
function Send-Rpc($Id, [string]$Method, $Parameters) {
    $request = @{jsonrpc='2.0';method=$Method;params=$Parameters}
    if ($null -ne $Id) { $request.id=$Id }
    Send-Line (ConvertTo-Json $request -Depth 12 -Compress)
}
function Receive-Rpc {
    $read = $process.StandardOutput.ReadLineAsync()
    if (!$read.Wait(12000)) { throw 'MCP response timeout' }
    Check (![string]::IsNullOrEmpty($read.Result)) 'non-empty response before EOF'
    $response = ConvertFrom-Json -InputObject $read.Result
    Check ($response.jsonrpc -ceq '2.0') 'JSON-RPC 2.0 envelope'
    Check (($null -ne $response.PSObject.Properties['result']) -xor ($null -ne $response.PSObject.Properties['error'])) 'result xor error'
    return $response
}
function Reply($Id) {
    $r = Receive-Rpc
    Check ((ConvertTo-Json $r.id -Compress) -ceq (ConvertTo-Json $Id -Compress)) "reply id/type $Id"
    return $r
}
function Invoke-Tool($Id, [string]$Name, $Arguments, [switch]$ExpectFailure) {
    if ($Name -ceq 'start_scan') { throw 'Network jobs forbidden in process test' }
    Send-Rpc $Id 'tools/call' @{name=$Name;arguments=$Arguments}
    $r = Reply $Id
    $rpcError = $null -ne $r.PSObject.Properties['error']
    $toolError = !$rpcError -and $null -ne $r.result.PSObject.Properties['isError'] -and $r.result.isError
    if ($ExpectFailure) {
        Check ($rpcError -or $toolError) "$Name must reject invalid arguments ($Id)"
        return
    }
    Check (!$rpcError -and !$toolError) "$Name should succeed ($Id)"
    Check ($r.result.content[0].type -ceq 'text') "$Name text result"
    return $r.result.content[0].text
}
$process = [Diagnostics.Process]::Start($psi)
try {
    $stderr = $process.StandardError.ReadToEndAsync()
    $pipe = $process.StandardInput.BaseStream
    $unicodeId = 'id-' + [char]0x9891 + [char]0x9053 + [char]0x22 + [char]0x5C
    Send-Rpc $unicodeId 'initialize' @{protocolVersion='2025-06-18';capabilities=@{};clientInfo=@{name='offline-test';version='1.0'}}
    $hello = (Reply $unicodeId).result
    Check ($hello.protocolVersion -in '2024-11-05','2025-03-26','2025-06-18','2025-11-25') 'negotiated MCP version'
    Check ($null -ne $hello.capabilities.tools -and $hello.serverInfo.name) 'tools capability and server identity'
    $versionInfo = (Get-Item -LiteralPath $psi.FileName).VersionInfo
    Check ($versionInfo.FileVersion -match '^\d+\.\d+\.\d+$' -and
        $versionInfo.FileVersion -ceq $versionInfo.ProductVersion -and
        $versionInfo.ProductVersion -ceq $hello.serverInfo.version) 'EXE and MCP server report the same semantic version'
    Send-Rpc $null 'notifications/initialized' @{}
    Send-Rpc 0 'tools/list' @{}
    $tools = (Reply 0).result.tools
    $expected = @('get_scan_config','set_scan_config','start_scan','cancel_scan','get_channels','set_resolution_filter','capture_channel','rename_channel')
    Check ($tools.Count -eq $expected.Count) 'exactly eight tools'
    foreach ($name in $expected) {
        $tool = @($tools | Where-Object { $_.name -ceq $name })
        Check ($tool.Count -eq 1 -and $tool[0].inputSchema.type -ceq 'object' -and $tool[0].description) "$name discovery and schema"
    }
    Send-Line '{'
    $bad = Receive-Rpc
    Check ($null -eq $bad.id -and $bad.error.code -eq -32700) 'recoverable parse error'
    Send-Rpc 'missing' 'unknown-method' @{}
    Check ((Reply 'missing').error.code -eq -32601) 'method not found'
    # Coalesced traffic with mixed ID types; completions may arrive out of order.
    $pending = @{}
    foreach ($i in 1..8) {
        $id = "q$i"
        $pending[$id] = $true
        if ($i % 2) { Send-Rpc $id 'ping' @{} }
        else { Send-Rpc $id 'tools/call' @{name='get_channels';arguments=@{}} }
    }
    foreach ($i in 1..8) {
        $r = Receive-Rpc
        Check ($pending.ContainsKey($r.id) -and $null -ne $r.PSObject.Properties['result']) 'correlated in-flight reply'
        $pending.Remove($r.id)
    }
    $baseline = Invoke-Tool 10 'get_scan_config' @{}
    Check ($baseline.Contains('239.49.0.0') -and $baseline.Contains('239.49.0.255')) 'unchanged default range'
    Invoke-Tool 11 'set_scan_config' @{threads=0} -ExpectFailure
    Invoke-Tool 12 'set_scan_config' @{threads=33} -ExpectFailure
    Invoke-Tool 13 'set_scan_config' @{threads='2'} -ExpectFailure
    Invoke-Tool 14 'set_scan_config' @{threads=3;port=65536} -ExpectFailure
    Invoke-Tool 15 'set_scan_config' @{threads=3;unknownOption=1} -ExpectFailure
    $valid = Invoke-Tool 16 'set_scan_config' @{threads=3;port=1234}
    $state = Invoke-Tool 17 'get_scan_config' @{}
    Check ($state.Contains('1234') -and $state -match '"threads"\s*:\s*3\b') 'valid patch reflected in GUI state'
    Invoke-Tool 18 'set_scan_config' @{threads=2;port=-1} -ExpectFailure
    $state = Invoke-Tool 19 'get_scan_config' @{}
    Check ($state.Contains('1234') -and $state -match '"threads"\s*:\s*3\b') 'failed patch is atomic'
    Invoke-Tool 20 'get_channels' @{limit=-1} -ExpectFailure
    Invoke-Tool 21 'capture_channel' @{} -ExpectFailure
    Invoke-Tool 22 'rename_channel' @{} -ExpectFailure
    Invoke-Tool 23 'set_resolution_filter' @{heights=@(999)} -ExpectFailure
    $filter = Invoke-Tool 24 'set_resolution_filter' @{heights=@(720,1080)}
    $page = Invoke-Tool 25 'get_channels' @{}
    Check (($page + $filter).Contains('720') -and ($page + $filter).Contains('1080')) 'union filter is observable'
    $pipe.Close()
    Check ($process.WaitForExit(12000)) 'idle resultless instance exits after EOF'
    Check ($process.ExitCode -eq 0) 'normal MCP exit'
    Check ($process.StandardOutput.ReadToEnd().Length -eq 0) 'stdout contains no unsolicited data'
    Write-Output "MCP stdio (offline): $script:checks checks passed"
} finally {
    # Never locate or terminate another GUI instance, even on timeout.
    if (!$process.HasExited) { $process.Kill(); [void]$process.WaitForExit(5000) }
    $process.Dispose()
}
