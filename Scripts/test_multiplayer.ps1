# Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.
#
# Runs a server and players as separate programs, with the players following scripts, then restarts the
# server to check that nothing was lost. Logs and pictures go to Saved\MultiplayerTest.
#
#   powershell -ExecutionPolicy Bypass -File Scripts\test_multiplayer.ps1 [-Engine <UE folder>] [-Pictures]
param([string]$Engine = 'D:\Program Files\Epic Games\UE_5.9', [switch]$Pictures)

$root = Split-Path $PSScriptRoot
$editor = "$Engine\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
$project = "$root\HeyoteBBSSample.uproject"
$out = "$root\Saved\MultiplayerTest"
$port = 17787
if (Test-Path $out) { Remove-Item $out -Recurse -Force -Confirm:$false }
New-Item -ItemType Directory -Force $out | Out-Null
$started = @()
$failed = $false

function Start-Game([string]$Name, [string]$Arguments) {
    $all = "`"$project`" $Arguments -unattended -nosplash -nosound -nopause -log `"-abslog=$out\$Name.log`""
    $p = Start-Process $editor $all -PassThru -WindowStyle Hidden
    # Reading this now lets ExitCode work later.
    $null = $p.Handle
    $script:started += $p
    $p
}

function Start-Server([string]$Name, [string]$Extra = '') {
    $p = Start-Game $Name "/Game/Maps/Station -server -nullrhi -port=$port `"-BbsDatabase=$out\board.sqlite`" $Extra"
    for ($i = 0; $i -lt 120; $i++) {
        Start-Sleep 1
        if ((Test-Path "$out\$Name.log") -and (Select-String -Path "$out\$Name.log" -Pattern 'listening on port' -Quiet)) { return $p }
    }
    throw "The server didn't start. See $out\$Name.log"
}

function Start-Player([string]$Name, [string]$Character, [string]$Key, [string]$Script, [string]$Extra = '', [string]$Tribe = 'Loners') {
    $video = if ($Pictures) { '-RenderOffscreen -windowed -ResX=1280 -ResY=720' } else { '-nullrhi' }
    Start-Game $Name "127.0.0.1:${port}?Character=${Character}?Tribe=$Tribe -game $video `"-BbsPlayerKey=$out\$Key.key`" `"-BbsScript=$Script`" $Extra"
}

function Wait-Player($Process, [string]$Name) {
    if (-not $Process.WaitForExit(280000)) { $Process.Kill() }
    $log = "$out\$Name.log"
    $ok = (Select-String -Path $log -Pattern 'SCRIPT finished' -Quiet) -and -not (Select-String -Path $log -Pattern 'SCRIPT FAILED|Fatal error:' -CaseSensitive -Quiet)
    "{0,-22} {1}" -f $Name, $(if ($ok) { 'passed' } else { 'FAILED' })
    if (-not $ok) {
        $script:failed = $true
        Select-String -Path $log -Pattern 'SCRIPT FAILED|Fatal error:' -CaseSensitive -Context 0, 26 | Select-Object -Last 2 | ForEach-Object { "$_" }
    }
}

function Shot([string]$Name) { if ($Pictures) { "wait 2;shot $out\$Name.png;wait 1;" } else { '' } }

try {
    $server = Start-Server 'server1'
    # Alex posts from a terminal, then mails Blake, who reads both on a tablet and answers.
    $alex = Start-Player 'alex1' 'Alex' 'alex' ("wait 2;walk Dock terminal;wait 1;$(Shot 'terminal_world')use;expect Station Net;$(Shot 'terminal_menu')" +
        'type b;key 1;type pWater;key 1;type Who has water filters?;key 13;expect Posted;screen;type qqo;expect Blake;type qmw;wait 6;' +
        'type blake;key 1;type Meet me;key 1;type At the dock, 18:00.;key 13;expect Sent to Blake;' +
        "expect new mail from Blake;type q;type m;type n;expect See you there;screen;$(Shot 'terminal_mail')type qqq;closed;quit")
    $blake = Start-Player 'blake1' 'Blake' 'blake' ("wait 1;walk Tablet B;wait 1;$(Shot 'tablet_world')use;expect picked up;turn 90;wait 1;$(Shot 'tablet_held')tablet;expect Station Net;" +
        "expect new mail from Alex;type b;key 1;type n;expect water filters;screen;$(Shot 'tablet_post')type qqqm;type n;expect 18:00;" +
        'type rSee you there.;key 13;expect Sent to Alex;type qq;closed;drop;wait 1;quit')
    Wait-Player $alex 'alex1'
    Wait-Player $blake 'blake1'

    # Someone else who calls themselves Blake, with another key, must not see Blake's mail.
    Wait-Player (Start-Player 'impostor' 'Blake' 'impostor' 'wait 1;walk Lounge terminal;use;expect Blake #;type m;expect You have no mail;screen;type qq;closed;quit') 'impostor'
    $server.Kill(); $server.WaitForExit()

    $server = Start-Server 'server2'
    Wait-Player (Start-Player 'blake2' 'Blake' 'blake' 'wait 1;walk Lounge terminal;use;expect Station Net;type m;expect Meet me;type qb;key 1;expect Water;screen;type qqq;closed;quit') 'blake2'
    # The kiosk has no mail, and only two of the boards.
    Wait-Player (Start-Player 'kiosk' 'Casey' 'casey' 'wait 1;walk Public kiosk;use;expect Station Net;type m;type b;expect Trading;screen;type qq;closed;quit') 'kiosk'
    $server.Kill(); $server.WaitForExit()

    # Two tribes. Dana starts a board for the Wolves, opens it to visitors and shares its message board.
    # Eli of the Foxes starts one too, carries the Wolves' board, and reads and answers it from home.
    $server = Start-Server 'server4'
    $dana = Start-Player 'dana' 'Dana' 'dana' ('wait 1;walk Wolves terminal;use;expect Station Net;type r;key 1;key 1;expect for members only;' +
        "key 5;key 1;expect may read;key 11;type s;expect can carry it now;screen;$(Shot 'run_board')type qn;key 5;key 1;expect Connected to Wolves;" +
        "$(Shot 'connected')type b;key 1;type pHunt;key 1;type Who is in?;key 13;expect Posted;type qqq;closed;wait 25;" +
        'use;expect Wolves @;type b;expect 1 new;key 1;type n;expect The Foxes are;screen;type qqq;type q;closed;quit') -Tribe 'Wolves'
    $eli = Start-Player 'eli' 'Eli' 'eli' ('wait 12;walk Foxes terminal;use;expect Station Net;type r;key 1;key 1;expect for members only;key 5;key 5;key 5;key 1;' +
        "expect from Wolves;key 5;key 1;expect [x];screen;$(Shot 'carry')type qqn;screen;$(Shot 'network')key 11;key 1;expect Connected to Foxes;type b;expect Network board from Wolves;" +
        'key 11;key 1;type n;expect Who is in;type r;type The Foxes are.;key 13;expect Posted;type qqq;closed;quit') -Tribe 'Foxes'
    Wait-Player $dana 'dana'
    Wait-Player $eli 'eli'
    $server.Kill(); $server.WaitForExit()

    # The testing mode, with its warning. The same name is now the same player, whatever the key.
    $server = Start-Server 'server3' '-ini:Game:[/Script/HeyoteBBS.BbsSettings]:PlayerId=CharacterName'
    Wait-Player (Start-Player 'testmode' 'Blake' 'impostor' "wait 1;walk Lounge terminal;use;expect NOT private;screen;$(Shot 'test_mode')type q;closed;quit") 'testmode'
    $server.Kill(); $server.WaitForExit()
}
finally {
    # Only the programs this script started.
    foreach ($p in $started) { if (-not $p.HasExited) { $p.Kill() } }
}
if ($failed) { 'FAILED'; exit 1 }
'ALL PASSED'
