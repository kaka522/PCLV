<#
.SYNOPSIS
    查看 Windows 正在运行进程的完整命令行参数，支持关键字模糊过滤。

.DESCRIPTION
    数据源：CIM/Win32_Process.CommandLine。
    普通权限即可读取与自己同权限的进程；SYSTEM 或其他用户的高权限进程
    命令行需要以管理员身份运行才能读到（读不到时 CommandLine 为空）。

.PARAMETER Keyword
    模糊匹配关键字，对「进程名」和「完整命令行」同时做不区分大小写的包含匹配。
    可以传多个，任一命中即输出。

.PARAMETER NameOnly
    只匹配进程名，不匹配命令行内容（避免把「命令行里恰好带了关键字」的进程也带出来）。

.PARAMETER ProcessId
    只查询指定 PID（可多个）。

.PARAMETER Split
    把命令行拆成参数列表，一个参数一行（走 CommandLineToArgvW，引号/转义规则
    与目标程序实际收到的 argv 一致）。

.PARAMETER Json
    输出 JSON，命令行不截断，便于二次处理。

.PARAMETER MaxWidth
    表格模式下命令行截断宽度，0 = 不截断。

.EXAMPLE
    .\Get-ProcCmdLine.ps1 supertank

.EXAMPLE
    .\Get-ProcCmdLine.ps1 supertank -NameOnly -Split

.EXAMPLE
    .\Get-ProcCmdLine.ps1 chrome edge -MaxWidth 120

.EXAMPLE
    .\Get-ProcCmdLine.ps1 -ProcessId 4321 -Json
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0, ValueFromRemainingArguments = $true)]
    [string[]] $Keyword,

    [int[]] $ProcessId,

    [switch] $NameOnly,

    [switch] $Split,

    [switch] $Json,

    [int] $MaxWidth = 0
)

$ErrorActionPreference = 'Stop'

# ---------- 1. 取数据 ----------
if ($ProcessId) {
    $wmiFilter = ($ProcessId | ForEach-Object { "ProcessId=$_" }) -join ' OR '
    $procs = Get-CimInstance -ClassName Win32_Process -Filter $wmiFilter
}
else {
    $procs = Get-CimInstance -ClassName Win32_Process
}

# ---------- 2. 模糊过滤 ----------
if ($Keyword) {
    $kw = @($Keyword | Where-Object { $_ -and $_.Trim() })
    if ($kw.Count -gt 0) {
        $pattern = ($kw | ForEach-Object { [regex]::Escape($_.Trim()) }) -join '|'
        $procs = $procs | Where-Object {
            if ($_.Name -match $pattern) { return $true }
            if (-not $NameOnly -and $_.CommandLine -match $pattern) { return $true }
            return $false
        }
    }
}

$procs = @($procs | Sort-Object Name, ProcessId)

if ($procs.Count -eq 0) {
    Write-Warning '没有匹配的进程。'
    return
}

# ---------- 3. 命令行切参数（-Split 时才注册 P/Invoke） ----------
if ($Split -and -not ('Win32.Native' -as [type])) {
    Add-Type -Namespace Win32 -Name Native -MemberDefinition @'
[System.Runtime.InteropServices.DllImport("shell32.dll", SetLastError = true, CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
public static extern System.IntPtr CommandLineToArgvW(string lpCmdLine, out int pNumArgs);

[System.Runtime.InteropServices.DllImport("kernel32.dll", SetLastError = true)]
public static extern System.IntPtr LocalFree(System.IntPtr hMem);
'@
}

function Convert-CmdLineToArgs {
    param([string] $CommandLine)

    if ([string]::IsNullOrWhiteSpace($CommandLine)) { return @() }

    $argc = 0
    $ptr = [Win32.Native]::CommandLineToArgvW($CommandLine, [ref] $argc)
    if ($ptr -eq [IntPtr]::Zero -or $argc -le 0) { return @() }

    try {
        $marshal = [System.Runtime.InteropServices.Marshal]
        $size = [IntPtr]::Size
        $argv = for ($i = 0; $i -lt $argc; $i++) {
            $strPtr = $marshal::ReadIntPtr($ptr, [IntPtr]($i * $size))
            $marshal::PtrToStringUni($strPtr)
        }
        return [string[]] @($argv)
    }
    finally {
        [void][Win32.Native]::LocalFree($ptr)
    }
}

# ---------- 4. 输出 ----------
if ($Json) {
    $procs | ForEach-Object {
        [pscustomobject]@{
            PID            = [int] $_.ProcessId
            ParentPID      = [int] $_.ParentProcessId
            Name           = $_.Name
            ExecutablePath = $_.ExecutablePath
            CommandLine    = $_.CommandLine
        }
    } | ConvertTo-Json -Depth 4
    return
}

if ($Split) {
    foreach ($p in $procs) {
        Write-Host ("=== PID {0}  {1} ===" -f $p.ProcessId, $p.Name) -ForegroundColor Cyan
        $argv = @(Convert-CmdLineToArgs -CommandLine $p.CommandLine)
        if ($argv.Count -eq 0) {
            Write-Host '  (命令行不可读或为空，试试管理员权限)' -ForegroundColor DarkYellow
        }
        else {
            for ($i = 0; $i -lt $argv.Count; $i++) {
                Write-Host ("  [{0,2}] {1}" -f $i, $argv[$i])
            }
        }
        Write-Host ''
    }
    return
}

$rows = foreach ($p in $procs) {
    $cmd = [string] $p.CommandLine
    if (-not $cmd) { $cmd = '(不可读，可能需要管理员权限)' }
    elseif ($MaxWidth -gt 0 -and $cmd.Length -gt $MaxWidth) {
        $cmd = $cmd.Substring(0, $MaxWidth) + '…'
    }
    [pscustomobject]@{
        PID         = [int] $p.ProcessId
        Name        = $p.Name
        CommandLine = $cmd
    }
}

$text = $rows | Format-Table -AutoSize -Property PID, Name, CommandLine | Out-String -Width 8192
Write-Host $text.TrimEnd()
Write-Host ("共 {0} 个进程" -f $rows.Count) -ForegroundColor DarkGray