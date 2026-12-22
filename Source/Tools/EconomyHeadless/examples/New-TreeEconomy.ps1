param(
	[string]$Executable = (Join-Path $PSScriptRoot '..\..\..\out\build\clang-release\Tools\EconomyHeadless\EconomyHeadless.exe'),
	[string]$Root = (Join-Path $env:LOCALAPPDATA 'Durandal\EconomyTool\economies'),
	[ValidateRange(3, 5)][int]$Layers = 5
)

$ErrorActionPreference = 'Stop'
$Executable = (Resolve-Path -LiteralPath $Executable).Path
$Root = [System.IO.Path]::GetFullPath($Root)
$null = New-Item -ItemType Directory -Path $Root -Force
$ids = @(Get-ChildItem -LiteralPath $Root -File | Where-Object { $_.Name -match '^economy_\d+\.txt$' } | ForEach-Object {
	[int]($_.BaseName -replace '^economy_', '')
})
$economyId = if($ids.Count) { [int](($ids | Measure-Object -Maximum).Maximum + 1) } else { 1 }
while(Test-Path -LiteralPath (Join-Path $Root "$economyId")) { $economyId++ }
$generatorCount = [int][Math]::Pow(2, $Layers) - 1
$firstLeaf = [int][Math]::Pow(2, $Layers - 1)
$leafCount = $generatorCount - $firstLeaf + 1

$info = [System.Diagnostics.ProcessStartInfo]::new()
$info.FileName = $Executable
$info.UseShellExecute = $false
$info.RedirectStandardInput = $true
$info.RedirectStandardOutput = $true
$process = [System.Diagnostics.Process]::new()
$process.StartInfo = $info
$started = $false
$requestId = 0

function Invoke-Rpc([string]$Method, [hashtable]$Parameters) {
	$script:requestId++
	$request = @{ jsonrpc = '2.0'; id = $script:requestId; method = $Method; params = $Parameters }
	$process.StandardInput.WriteLine(($request | ConvertTo-Json -Depth 20 -Compress))
	$line = $process.StandardOutput.ReadLine()
	if($null -eq $line) { throw "Headless exited before replying to $Method." }
	$reply = $line | ConvertFrom-Json
	if($reply.id -ne $script:requestId) { throw "Unexpected response ID for $Method." }
	if($null -ne $reply.error) { throw "$Method failed: $($reply.error.message)" }
	if($null -eq $reply.result) { throw "Missing result for $Method." }
	return $reply.result
}

try {
	$started = $process.Start()
	if(-not $started) { throw 'Could not start EconomyHeadless.' }
	$null = Invoke-Rpc 'economy.new' @{ name = "Resource Tree - $Layers layers ($generatorCount generators)" }
	for($i = 1; $i -le $generatorCount; $i++) {
		$name = 'G{0:D2}' -f $i
		$null = Invoke-Rpc 'generator.add' @{ name = $name }
		$null = Invoke-Rpc 'generator.set_output' @{ generator = $name; value = $name }
		$null = Invoke-Rpc 'generator.set_income' @{ generator = $name; value = 'x' }
		$null = Invoke-Rpc 'generator.set_interval' @{ generator = $name; milliseconds = 1000 }
		if($i -lt $firstLeaf) {
			foreach($child in @((2 * $i), (2 * $i + 1))) {
				$null = Invoke-Rpc 'cost.add' @{ generator = $name; resource = ('G{0:D2}' -f $child); curve = '5 * 1.25 ^ x' }
			}
			if($i -lt $firstLeaf / 2) {
				$sharedLeaf = $firstLeaf + (($i * 3) % $leafCount)
				$null = Invoke-Rpc 'cost.add' @{ generator = $name; resource = ('G{0:D2}' -f $sharedLeaf); curve = '2 * 1.25 ^ x' }
			}
		} else {
			$null = Invoke-Rpc 'cost.add' @{ generator = $name; resource = $name; curve = '10 * 1.35 ^ x' }
		}
	}
	$inspection = Invoke-Rpc 'economy.inspect' @{}
	if($inspection.economy.generators.Count -ne $generatorCount) { throw 'Unexpected generator count.' }
	$path = Join-Path $Root "economy_$economyId.txt"
	$null = Invoke-Rpc 'economy.save_as' @{ path = $path }
	$generators = @(for($i = 1; $i -le $generatorCount; $i++) { @{ count = $(if($i -ge $firstLeaf) { 1 } else { 0 }) } })
	$scenario = Invoke-Rpc 'scenario.create' @{
		root = $Root; economy_id = $economyId; name = 'Produce 100 G01'
		inputs = @{
			goal = 'resource_balance'; targets = @{ G01 = 100 }; generators = $generators
			time_limit_seconds = 3600; max_actions = 2000; max_events = 20000; strategy = 'greedy'; seed = 42
		}
	}
	$run = Invoke-Rpc 'simulation.run' @{ root = $Root; economy_id = $economyId; scenario_id = $scenario.scenario_id }
	if($run.stop -ne 'objective_reached') { throw "Baseline did not reach G01: $($run | ConvertTo-Json -Compress). Saved setup remains at $path." }
	$process.StandardInput.Close()
	if(-not $process.WaitForExit(5000)) { throw 'EconomyHeadless did not exit after saving the baseline.' }
	if($process.ExitCode -ne 0) { throw "EconomyHeadless exited with code $($process.ExitCode)." }
	[PSCustomObject]@{
		EconomyId = $economyId; ScenarioId = $scenario.scenario_id; RunId = $run.run_id
		Layers = $Layers; Generators = $generatorCount; CompletionSeconds = $run.elapsed_seconds
		Purchases = $run.purchase_count; Path = $path
	}
} finally {
	if($started -and -not $process.HasExited) {
		$process.StandardInput.Close()
		if(-not $process.WaitForExit(5000)) { Stop-Process -Id $process.Id }
	}
	$process.Dispose()
}
