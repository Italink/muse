param(
    [Parameter(Mandatory=$true)][string]$Output,
    [double]$Seconds = 21600,
    [string]$StopFile,
    [string[]]$ProcessNames = @('SpectrumStemCheck', 'SpectrumStemQtCheck', 'QtDemo')
)

$ErrorActionPreference = 'Stop'
$counterOutput = [IO.Path]::GetFullPath($Output)
[void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($counterOutput))
$counterStream = [IO.File]::Open($counterOutput, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
$counterWriter = [IO.StreamWriter]::new($counterStream, [Text.UTF8Encoding]::new($false))
$counterTimer = [Diagnostics.Stopwatch]::StartNew()
$counterPrevious = @{}
try {
    while ($counterTimer.Elapsed.TotalSeconds -lt $Seconds) {
        if ($StopFile -and (Test-Path -LiteralPath $StopFile)) { break }
        $counterIteration = [Diagnostics.Stopwatch]::StartNew()
        $counterProcesses = @(Get-Process -Name $ProcessNames -ErrorAction SilentlyContinue)
        foreach ($counterProcess in $counterProcesses) {
            try {
                $counterFilter = "Name LIKE 'pid[_]$($counterProcess.Id)[_]%'"
                $counterEngines = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUEngine -Filter $counterFilter -ErrorAction Stop)
                $counterMemory = @(Get-CimInstance Win32_PerfFormattedData_GPUPerformanceCounters_GPUProcessMemory -Filter $counterFilter -ErrorAction Stop)
                $counterNow = [DateTimeOffset]::UtcNow
                $counterCpu = $counterProcess.TotalProcessorTime.TotalSeconds
                $counterCpuPercent = $null
                if ($counterPrevious.ContainsKey($counterProcess.Id)) {
                    $counterOld = $counterPrevious[$counterProcess.Id]
                    $counterInterval = ($counterNow - $counterOld.time).TotalSeconds
                    if ($counterInterval -gt 0) { $counterCpuPercent = 100 * ($counterCpu - $counterOld.cpu) / $counterInterval / [Environment]::ProcessorCount }
                }
                $counterPrevious[$counterProcess.Id] = @{ time = $counterNow; cpu = $counterCpu }
                $counterMaximum = $null
                if ($counterEngines.Count) { $counterMaximum = ($counterEngines | Measure-Object UtilizationPercentage -Maximum).Maximum }
                $counterRow = [ordered]@{
                    utc = $counterNow.ToString('o')
                    elapsedSeconds = $counterTimer.Elapsed.TotalSeconds
                    pid = $counterProcess.Id
                    process = $counterProcess.ProcessName
                    path = $counterProcess.Path
                    gpuMaximumEnginePercent = $counterMaximum
                    gpuCounterAvailable = [bool]$counterEngines.Count
                    gpuDedicatedMiB = ($counterMemory | Measure-Object DedicatedUsage -Sum).Sum / 1MB
                    gpuSharedMiB = ($counterMemory | Measure-Object SharedUsage -Sum).Sum / 1MB
                    cpuMachinePercent = $counterCpuPercent
                    workingSetMiB = $counterProcess.WorkingSet64 / 1MB
                    privateMiB = $counterProcess.PrivateMemorySize64 / 1MB
                    engines = @($counterEngines | Where-Object UtilizationPercentage -GT 0 | ForEach-Object {
                        [ordered]@{ name = $_.Name; percent = $_.UtilizationPercentage }
                    })
                    scope = 'Current process; maximum formatted utilization across GPU engines; not whole-device utilization'
                }
                $counterWriter.WriteLine(($counterRow | ConvertTo-Json -Depth 5 -Compress)); $counterWriter.Flush()
            } catch {
                $counterWriter.WriteLine(([ordered]@{ utc = [DateTimeOffset]::UtcNow.ToString('o'); pid = $counterProcess.Id; error = $_.Exception.Message } | ConvertTo-Json -Compress)); $counterWriter.Flush()
            }
        }
        $counterRemaining = 1000 - $counterIteration.ElapsedMilliseconds
        if ($counterRemaining -gt 0) { Start-Sleep -Milliseconds $counterRemaining }
    }
} finally { $counterWriter.Dispose(); $counterStream.Dispose() }
