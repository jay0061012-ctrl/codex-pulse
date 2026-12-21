param([switch]$Preview,[switch]$Test,[switch]$TestWindows,[switch]$TestDock,[string]$OutDir)
$ErrorActionPreference = 'Stop'
if (-not $OutDir) { $OutDir=Join-Path $PSScriptRoot 'bin' }
if (-not (Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Path $OutDir | Out-Null }
$OutDir=(Resolve-Path -LiteralPath $OutDir).Path
$fx=Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319'
$cc=Join-Path $fx 'csc.exe'
$flags=@('/nologo','/optimize+','/codepage:65001','/platform:x64','/r:System.Web.Extensions.dll','/r:System.Drawing.dll','/r:System.Windows.Forms.dll','/r:System.Xaml.dll')
foreach($ref in @('WindowsBase','PresentationCore','PresentationFramework')) { $flags+="/r:$fx\WPF\$ref.dll" }
$files=@('Metrics.cs','HoverState.cs','Routes.cs','Week.cs','Routing.cs')
if ($Test -or $Preview) { $files+=@('Checks.cs','InteractionChecks.cs','RouteFixtures.cs','RoutingChecks.cs') }
if ($TestDock) { $flags+='/define:DOCKTEST'; $files=@('Dock.cs','DockTest.cs');$output='dock-checks.exe' }
elseif ($Test) { $flags+='/define:CHECK'; $output='checks.exe' }
else {
    $files+=@('Design.cs','Cards.cs','Dock.cs','Flyouts.cs','QuotaTrend.cs','RoutingPanel.cs')
    if($Preview) { $flags+='/define:PREVIEW'; $files+='Preview.cs'; $output='preview.exe' }
    elseif($TestWindows) {
        $files+=@('CodexStartup.cs','ModelTracker.cs','InlineControl.cs','InlineSurface.cs')
        $flags+=@('/define:WINDOW_TEST','/main:Pulse.WindowChecks',"/win32manifest:$PSScriptRoot\app.manifest")
        $files+=@('Pulse.cs','HoverWindow.cs','WindowChecks.cs')
        $output='window-checks.exe'
    }
    else {
        $files+=@('Pulse.cs','HoverWindow.cs','CodexStartup.cs','ModelTracker.cs','InlineControl.cs','InlineSurface.cs')
        $flags+=@('/target:winexe',"/win32manifest:$PSScriptRoot\app.manifest","/win32icon:$PSScriptRoot\pulse.ico")
        $output='Codex Pulse.exe'
    }
}
if($files -contains 'ModelTracker.cs'){
    $files+='RouteNotice.cs'
    $flags+=@("/r:$fx\WPF\UIAutomationClient.dll","/r:$fx\WPF\UIAutomationTypes.dll")
}
$files=@($files | ForEach-Object { Join-Path $PSScriptRoot $_ })
& $cc @flags "/out:$OutDir\$output" @files
if($LASTEXITCODE -ne 0) {throw "Compile failed ($LASTEXITCODE)"}
if ($Preview -or $Test -or $TestWindows -or $TestDock) {
    Push-Location -LiteralPath $OutDir
    try {
        & "$OutDir\$output"
        if($LASTEXITCODE -ne 0) {throw "Validation failed ($LASTEXITCODE)"}
    } finally { Pop-Location }
}

