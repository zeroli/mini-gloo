# 在本机启动 N 个 mini_gloo_demo 进程（Windows PowerShell）。
# 用法：.\examples\launch.ps1 [-Size 4] [-Exe build\examples\mini_gloo_demo.exe]
param(
  [int]$Size = 4,
  [string]$Exe = "build\examples\mini_gloo_demo.exe",
  [int]$Elements = 1048576
)

$store = Join-Path $env:TEMP ("mini_gloo_rdzv_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $store | Out-Null
Write-Host "rendezvous directory: $store"

$procs = @()
for ($rank = 0; $rank -lt $Size; $rank++) {
  $p = Start-Process -FilePath $Exe -NoNewWindow -PassThru `
    -ArgumentList "--rank", $rank, "--size", $Size, "--store", $store, "--elements", $Elements
  # 先访问一次 Handle，否则进程退出后 ExitCode 可能读不到（PowerShell 的已知问题）。
  $null = $p.Handle
  $procs += $p
}

$failed = 0
foreach ($p in $procs) {
  $p.WaitForExit()
  if ($p.ExitCode -ne 0) { $failed++ }
}
Remove-Item -Recurse -Force $store
if ($failed -eq 0) { Write-Host "all $Size ranks succeeded" } else { Write-Host "$failed rank(s) failed"; exit 1 }
