# One local UI action per invocation. No desktop input or clipboard access.
[CmdletBinding()]
param(
    [Parameter(Position=0)]
    [ValidatePattern('^[A-Za-z][A-Za-z0-9_-]*$')]
    [string]$Action = 'status',
    [Parameter(Position=1)][AllowEmptyString()][string]$Value = '',
    [int]$ProcessId = 0,
    [string]$Guard = '{}',
    [string]$Expect = '{}'
)
$ErrorActionPreference = 'Stop'
if (-not $ProcessId) {
    $instances = @(Get-Process -Name UsbScope -ErrorAction SilentlyContinue | Where-Object { $_.MainWindowHandle -ne 0 })
    if ($instances.Count -ne 1) { throw 'Open one UsbScope window with AI enabled, or supply -ProcessId.' }
    $ProcessId = $instances[0].Id
}
if ($Action -in @('open', 'loadStreams')) { $Value = (Resolve-Path -LiteralPath $Value).ProviderPath }
$op = switch ($Action) {
    'loadStreams' { 'loadStreams' }
    'setStreams'  { 'setStreams' }
    default {
        $named = @('aiFollow','aiCharts','aiSession','aiTask','aiEvidence','aiJump','aiOriginal','aiBack',
                   'triggerSource','applyPolicy','watchEvent','controlTransfer','controlStage','nextControl','setupTrigger','previewSetup','exportControl',
                   'audioRange','audioViewport','audioChannel','audioOrigin','audioScale','audioLow','audioGain',
                   'audioLoop','audioPlay','audioLocate','exportWav','exportGainWav','exportFilledWav')
        if ($Action -in $named) { $named | Where-Object { $_ -eq $Action } }
        else { $Action.ToLowerInvariant() }
    }
}
$pipe = [IO.Pipes.NamedPipeClientStream]::new('.', "UsbScope-UI-$ProcessId", [IO.Pipes.PipeDirection]::InOut,
    [IO.Pipes.PipeOptions]::Asynchronous, [Security.Principal.TokenImpersonationLevel]::Identification)
try {
    $pipe.Connect(2000)
    $encoding = [Text.UTF8Encoding]::new($false)
    $request = @{op=$op;value=$Value;guard=($Guard | ConvertFrom-Json);expect=($Expect | ConvertFrom-Json)}
    if ($op -eq 'setStreams') {
        if (-not $Value.TrimStart().StartsWith('[')) { throw 'Expected a JSON array of endpoints.' }
        $request.value = @($Value | ConvertFrom-Json)
    }
    $wire = $encoding.GetBytes((ConvertTo-Json -Depth 6 -Compress -InputObject $request) + [char]10)
    $pipe.Write($wire, 0, $wire.Length)
    $pipe.Flush()
    $reader = [IO.StreamReader]::new($pipe, $encoding)
    $read = $reader.ReadLineAsync()
    if (-not $read.Wait(190000)) { throw 'No reply from the UI. Check status before retrying.' }
    if (-not $read.Result) { throw 'UI disconnected or action cancelled.' }
    $result = $read.Result | ConvertFrom-Json
    if ($result.error) { throw "$($result.error) $($result.reviewDir) $($result.review.id)" }
    if ($Action -in @('snapshot','observe')) {
        if (-not $Value.EndsWith('.png', [StringComparison]::OrdinalIgnoreCase)) { throw 'Specify a new PNG file.' }
        $path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Value)
        $data = [Convert]::FromBase64String($result.png)
        $out = [IO.File]::Open($path, [IO.FileMode]::CreateNew)
        try { $out.Write($data, 0, $data.Length) } finally { $out.Dispose() }
        $result.PSObject.Properties.Remove('png')
        $result | Add-Member NoteProperty snapshot $path
    }
    $result
} finally { $pipe.Dispose() }
