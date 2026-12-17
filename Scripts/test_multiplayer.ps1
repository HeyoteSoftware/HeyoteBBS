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
$finished = $false

function Start-Game([string]$Name, [string]$Arguments) {
    $all = "`"$project`" $Arguments -unattended -nosplash -nosound -nopause -log `"-abslog=$out\$Name.log`""
    $p = Start-Process $editor $all -PassThru -WindowStyle Hidden
    # Reading this now lets ExitCode work later.
    $null = $p.Handle
    $script:started += $p
    $p
}

function Start-Server([string]$Name, [string]$Extra = '') {
    # Only one test is about the question that new players get.
    $ask = if ($Extra -match 'bAskTimeZone') { '' } else { '-ini:Game:[/Script/HeyoteBBS.BbsSettings]:bAskTimeZone=False' }
    $p = Start-Game $Name "/Game/Maps/Station -server -nullrhi -port=$port `"-BbsDatabase=$out\board.sqlite`" $ask $Extra"
    for ($i = 0; $i -lt 120; $i++) {
        Start-Sleep 1
        if ((Test-Path "$out\$Name.log") -and (Select-String -Path "$out\$Name.log" -Pattern 'IpNetDriver listening on port' -Quiet)) { return $p }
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
    $ok = (Select-String -Path $log -Pattern 'SCRIPT finished' -Quiet) -and -not (Select-String -Path $log -Pattern 'SCRIPT FAILED|Fatal error:|NetworkFailure: ' -CaseSensitive -Quiet)
    "{0,-22} {1}" -f $Name, $(if ($ok) { 'passed' } else { 'FAILED' })
    if (-not $ok) {
        $script:failed = $true
        Select-String -Path $log -Pattern 'SCRIPT FAILED|Fatal error:|NetworkFailure: ' -CaseSensitive -Context 0, 26 | Select-Object -Last 2 | ForEach-Object { "$_" }
    }
}

function Shot([string]$Name) { if ($Pictures) { "wait 5;shot $out\$Name.png;wait 1;" } else { '' } }

try {
    $server = Start-Server 'server1'
    # Alex posts from a terminal, then mails Blake, who reads both on a tablet and answers.
    $alex = Start-Player 'alex1' 'Alex' 'alex' ("wait 2;walk Dock terminal;wait 1;$(Shot 'terminal_world')use;expect Station Net;$(Shot 'terminal_menu')" +
        'type b;key 1;type pWater;key 1;type Who has water filters?;key 13;expect Posted;screen;type qqo;expect Blake;type qmw;wait 6;' +
        'type blake;key 1;type Meet me;key 1;type At the dock, 18:00.;key 13;expect Sent to Blake;' +
        "expect new mail from Blake;type q;type m;type n;expect See you there;screen;$(Shot 'terminal_mail')type qqq;closed;quit")
    # The first one to log in is player 1, who is made the sysop below. That has to be Alex.
    for ($i = 0; $i -lt 100 -and -not (Select-String -Path "$out\server1.log" -Pattern 'Alex #1 logged in' -Quiet); $i++) { Start-Sleep 1 }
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
        "key 5;key 1;expect may read;key 11;type s;expect can carry it now;screen;$(Shot 'run_board')type qn;key 5;key 1;expect CONNECT 1200 - Wolves @;" +
        "$(Shot 'connected')type b;key 1;type pHunt;key 1;type Who is in?;key 13;expect Posted;type qqq;closed;wait 25;" +
        'use;expect Wolves @;type b;expect 1 new;key 1;type n;expect The Foxes are;screen;type qqq;type q;closed;quit') -Tribe 'Wolves'
    $eli = Start-Player 'eli' 'Eli' 'eli' ('wait 12;walk Foxes terminal;use;expect Station Net;type r;key 1;key 1;expect for members only;key 5;key 5;key 5;key 1;' +
        "expect from Wolves;key 5;key 1;expect [x];screen;$(Shot 'carry')type qqn;screen;$(Shot 'network')key 11;key 1;expect CONNECT 1200 - Foxes @;type b;expect Network board from Wolves;" +
        'key 11;key 1;type n;expect Who is in;type r;type The Foxes are.;key 13;expect Posted;type qqq;closed;quit') -Tribe 'Foxes'
    Wait-Player $dana 'dana'
    Wait-Player $eli 'eli'
    # Each tribe's terminal has its own sign and color, and says where it connects.
    Wait-Player (Start-Player 'tourist' 'Finn' 'finn' ("wait 3;walk Wolves terminal;wait 1;$(Shot 'wolves_world')use;expect CONNECT 1200 - Wolves @;$(Shot 'wolves_menu')type q;closed;" +
        "walk Foxes terminal;wait 1;$(Shot 'foxes_world')use;expect Foxes is for members only;screen;type q;closed;quit") -Tribe 'Loners') 'tourist'
    $server.Kill(); $server.WaitForExit()

    # A leader gives a member the right to run boards, while that member is watching.
    $server = Start-Server 'server6'
    $lead = Start-Player 'leader' 'Dana' 'dana' ('wait 1;walk Dock terminal;use;expect Station Net;wait 45;type r;key 5;key 5;key 5;key 5;key 1;expect Gus;' +
        "key 11;key 1;expect What Gus;key 5;key 5;key 1;expect Given;screen;$(Shot 'rights')type qq;key 5;key 1;expect Trim;screen;$(Shot 'look')key 5;key 5;key 1;expect Idle screen of;" +
        "type |14THE WOLVES;key 1;key 1;type |09Knock before you enter;key 19;expect READY;$(Shot 'idle_preview')key 13;expect The terminals show it;type qqq;closed;walk Wolves terminal;wait 2;$(Shot 'idle_world')quit") -Tribe 'Wolves'
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\leader.log") -and (Select-String -Path "$out\leader.log" -Pattern 'SCRIPT saw' -Quiet)); $i++) { Start-Sleep 1 }
    $gus = Start-Player 'member' 'Gus' 'gus' ('wait 1;walk Lounge terminal;use;expect Station Net;type x;expect Run the Wolves;type r;key 5;key 5;key 1;type Raids;key 1;expect Added;' +
        'key 4;key 4;key 4;key 4;key 4;key 4;key 1;expect have the right;screen;type qq;closed;quit') -Tribe 'Wolves'
    Wait-Player $lead 'leader'
    Wait-Player $gus 'member'
    $server.Kill(); $server.WaitForExit()

    # A picture prepared outside is pasted in, and another player sees it in color. Then a long text.
    $server = Start-Server 'server7'
    Wait-Player (Start-Player 'artist' 'Alex' 'alex' ("wait 1;walk Dock terminal;use;expect Station Net;type b;key 1;type pWelcome;key 1;paste $root\Art\Ansi\welcome.ans;expect Pasted;$(Shot 'editor')" +
        "key 19;expect How it will look;screen;$(Shot 'preview')key 13;expect Posted;wait 6;type pLong;key 1;paste $root\README.md;expect Only part of it fit;key 13;expect Posted;type qqq;closed;quit")) 'artist'
    Wait-Player (Start-Player 'viewer' 'Blake' 'blake' "wait 1;walk Lounge terminal;use;expect Station Net;type b;key 1;key 5;key 1;expect Message boards and mail;screen;$(Shot 'ansi')type qqqq;closed;quit") 'viewer'
    $server.Kill(); $server.WaitForExit()

    # A player posts something, another reports it, and the sysop deletes it and bans the author while they are logged on.
    # The server's console makes Alex, who is the first player, the sysop.
    $server = Start-Server 'server8' '"-ExecCmds=Bbs.SetLevel 1 sysop"'
    $troll = Start-Player 'troll' 'Casey' 'casey' ('wait 1;walk Lounge terminal;use;expect Station Net;type b;key 1;type pCheap gold;key 1;type Visit my site;key 13;expect Posted;' +
        'wait 100;expect You are banned;closed;wait 6;use;wait 3;closed;quit')
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\troll.log") -and (Select-String -Path "$out\troll.log" -Pattern 'SCRIPT saw: Posted' -Quiet)); $i++) { Start-Sleep 1 }
    $sysop = Start-Player 'sysop' 'Alex' 'alex' ("wait 1;walk Dock terminal;use;expect Station Net;type x;expect Sysop menu;expect player has reported;type s;expect 1 to settle;$(Shot 'sysop_menu')" +
        "key 1;key 1;expect Reported by Blake;screen;$(Shot 'report')type dd;expect Deleted;type q;key 5;key 1;type fcasey;key 1;key 1;expect Mute for an hour;key 5;key 5;key 5;key 5;key 5;key 1;" +
        "expect again: Ban for a day;key 1;expect Banned until;screen;$(Shot 'ban')type qq;key 5;key 1;expect Ban for a day;screen;$(Shot 'staff_log')type qqq;closed;quit")
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\sysop.log") -and (Select-String -Path "$out\sysop.log" -Pattern 'SCRIPT saw: Sysop' -Quiet)); $i++) { Start-Sleep 1 }
    $reporter = Start-Player 'reporter' 'Blake' 'blake' 'wait 1;walk Window terminal;wait 1;use;expect Station Net;type b;key 1;key 1;expect Visit my site;type !;expect again to report;type !;expect Thank you;screen;type qqqq;closed;quit'
    Wait-Player $reporter 'reporter'
    Wait-Player $sysop 'sysop'
    Wait-Player $troll 'troll'
    $server.Kill(); $server.WaitForExit()

    # Dana offers the Wolves' board to Eli of the Foxes, who takes it over. Then Eli closes the lot and opens it again.
    $server = Start-Server 'server9'
    $giver = Start-Player 'giver' 'Dana' 'dana' ('wait 1;walk Dock terminal;use;expect Station Net;type r;key 5;key 5;key 5;key 5;key 5;key 5;key 1;expect Offer it to a leader;' +
        "key 1;type Eli;key 1;expect Offered;screen;$(Shot 'offer')wait 1;type qqq;closed;quit") -Tribe 'Wolves'
    Wait-Player $giver 'giver'
    Wait-Player (Start-Player 'taker' 'Eli' 'eli' ('wait 1;walk Lounge terminal;use;expect Station Net;type x;expect 1 new;type r;expect 1 offered;key 5;key 5;key 5;key 5;key 5;key 5;key 1;expect Take over;' +
        "key 5;key 5;$(Shot 'takeover')key 1;expect again;key 1;expect on yours now;screen;key 5;key 5;key 5;key 5;key 5;key 5;key 1;key 5;key 1;key 1;expect reopen it for;$(Shot 'closed')" +
        'key 5;key 1;key 1;expect open again;expect General (;expect Raids;type q;quit') -Tribe 'Foxes') 'taker'
    $server.Kill(); $server.WaitForExit()

    # Hana carries a tablet. Her light and sound tell of mail and the Wolves' posts. Then she turns on silent mode.
    $server = Start-Server 'server11'
    $hana = Start-Player 'hana' 'Hana' 'hana' ("wait 1;walk Tablet B;wait 1;use;expect picked up;turn 90;wait 1;light Tablet B=;tablet;expect Station Net;type q;closed;chimes 0;" +
        "light Tablet B=NEW MAIL;light Dock terminal=NEW MAIL;light Public kiosk=;light Tablet A=;chimes 1;$(Shot 'light_tablet')tablet;expect Psst;key 1;expect Hana;type q;type q;type m;key 1;expect Psst;type qqq;closed;light Tablet B=;light Dock terminal=;" +
        "light Tablet B=NEW POSTS;chimes 2;tablet;expect Station Net;type i;expect No light or sound;screen;type q;closed;wait 35;expect new mail;light Tablet B=;light Dock terminal=;chimes 2;quit") -Tribe 'Foxes'
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\hana.log") -and (Select-String -Path "$out\hana.log" -Pattern 'SCRIPT saw: Station' -Quiet)); $i++) { Start-Sleep 1 }
    $ivo = Start-Player 'ivo' 'Ivo' 'ivo' ('wait 1;walk Foxes terminal;wait 1;use;expect Foxes @;type mwhana;key 1;type Psst;key 1;type Here.;key 13;expect Sent to Hana;type q;' +
        'wait 25;type b;key 1;type pDig;key 1;type Now.;key 13;expect Posted;type qqq;closed;wait 25;use;expect Foxes @;type mwhana;key 1;type Quiet;key 1;type Shh.;key 13;expect Sent to Hana;type qq;closed;quit') -Tribe 'Foxes'
    Wait-Player $hana 'hana'
    Wait-Player $ivo 'ivo'
    # Ivo sends nothing more, and Hana comes back in another game: the light is for mail from while she was away.
    Wait-Player (Start-Player 'hana2' 'Hana' 'hana' 'wait 8;light Dock terminal=;walk Dock terminal;use;expect Station Net;type i;expect A light and a sound;type q;closed;quit' -Tribe 'Foxes') 'hana2'
    Wait-Player (Start-Player 'ivo2' 'Ivo' 'ivo' 'wait 1;walk Lounge terminal;use;expect Station Net;type mwhana;key 1;type Back?;key 1;type Hello.;key 13;expect Sent to Hana;type qq;closed;quit' -Tribe 'Foxes') 'ivo2'
    Wait-Player (Start-Player 'hana3' 'Hana' 'hana' "wait 1;light Dock terminal=NEW MAIL;walk Dock terminal;wait 1;$(Shot 'light_terminal')quit" -Tribe 'Foxes') 'hana3'
    $server.Kill(); $server.WaitForExit()

    # Jo sells something, Kit answers on a tablet, and Jo takes it down.
    $server = Start-Server 'server12'
    $jo = Start-Player 'jo' 'Jo' 'jo' ("wait 1;walk Dock terminal;wait 1;use;expect Station Net;type ts50 metal;key 1;type 200 hide;key 1;expect on the trade board;screen;$(Shot 'trade')" +
        'wait 20;expect new mail from Kit;key 1;type dd;expect Taken down;type q;type m;key 1;expect I have the hide;screen;type qqq;closed;quit')
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\jo.log") -and (Select-String -Path "$out\jo.log" -Pattern 'SCRIPT saw: on the trade' -Quiet)); $i++) { Start-Sleep 1 }
    $kit = Start-Player 'kit' 'Kit' 'kit' ("wait 1;walk Tablet B;wait 1;use;expect picked up;tablet;expect Station Net;type t;expect SELL 50 metal;$(Shot 'trade_tablet')key 1;expect 200 hide;screen;type aI have the hide.;" +
        'key 13;expect Sent to Jo;type qq;closed;quit')
    Wait-Player $jo 'jo'
    Wait-Player $kit 'kit'
    $server.Kill(); $server.WaitForExit()

    # Uma starts a poll and votes, and sees Vic's vote come in from a tablet.
    $server = Start-Server 'server13'
    $uma = Start-Player 'uma' 'Uma' 'uma' ('wait 1;walk Dock terminal;wait 1;use;expect Station Net;type b;key 1;type vWhere to hunt?;key 1;type North;key 1;type South;key 1;key 1;expect Posted;' +
        "key 1;type 1;expect 1 player has voted;wait 30;expect 2 players have voted;expect 50%;screen;$(Shot 'poll')type qqqq;closed;quit")
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\uma.log") -and (Select-String -Path "$out\uma.log" -Pattern 'SCRIPT saw: 1 player' -Quiet)); $i++) { Start-Sleep 1 }
    $vic = Start-Player 'vic' 'Vic' 'vic' ("wait 1;walk Tablet B;wait 1;use;expect picked up;tablet;expect Station Net;type b;key 1;expect Poll;key 1;expect Press a number;type 2;expect 2 players have voted;screen;" +
        "$(Shot 'poll_tablet')type qqqq;closed;quit")
    Wait-Player $uma 'uma'
    Wait-Player $vic 'vic'
    $server.Kill(); $server.WaitForExit()

    # Eli, who leads the Foxes, plans a raid. Wes says they are coming, and is reminded by the light and the sound.
    $server = Start-Server 'server14'
    $eli3 = Start-Player 'eli3' 'Eli' 'eli' ("wait 1;walk Lounge terminal;wait 1;use;expect Station Net;type ca;expect Foxes;type Raid;key 1;type 16m;key 1;type Bring bows;key 1;expect It is on the calendar;screen;$(Shot 'calendar')" +
        'key 1;wait 30;type q;key 1;expect Eli, Wes;screen;type qqq;closed;quit') -Tribe 'Foxes'
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\eli3.log") -and (Select-String -Path "$out\eli3.log" -Pattern 'SCRIPT saw: It is on' -Quiet)); $i++) { Start-Sleep 1 }
    $wes = Start-Player 'wes' 'Wes' 'wes' ("wait 1;walk Tablet B;wait 1;use;expect picked up;tablet;expect Station Net;type c;expect Raid;key 1;expect Bring bows;type c;expect You will be reminded;screen;type qqq;closed;" +
        "wait 35;expect Starting soon: Raid;light Tablet B=EVENT SOON;light Public kiosk=EVENT SOON;chimes 1;$(Shot 'event_soon')quit") -Tribe 'Foxes'
    Wait-Player $eli3 'eli3'
    Wait-Player $wes 'wes'
    $server.Kill(); $server.WaitForExit()

    # Things happen to the Foxes. The next time the server starts, there is a post about it that only they can see.
    $server = Start-Server 'server15'
    $eli4 = Start-Player 'eli4' 'Eli' 'eli' 'wait 2;log Day 3, 10:00:00: Your Rex was killed by a Raptor!;log Day 3, 11:00:00: Your Rex was killed by a Raptor!;log Wes Tamed a Dodo;wait 2;quit' -Tribe 'Foxes'
    Wait-Player $eli4 'eli4'
    $server.Kill(); $server.WaitForExit()
    $server = Start-Server 'server16'
    $wes2 = Start-Player 'wes2' 'Wes' 'wes' ("wait 1;walk Foxes terminal;wait 1;use;expect Foxes @;type b;expect Tribe log;key 5;key 5;key 5;key 5;key 5;key 1;expect What happened on;key 1;expect Deaths: 2;expect (2 times);expect Tamed: 1;screen;$(Shot 'tribe_log')type qqqq;closed;quit") -Tribe 'Foxes'
    Wait-Player $wes2 'wes2'
    $server.Kill(); $server.WaitForExit()

    # A player who can only read: no posts, answers or mail, but Uma's poll gets their vote.
    $server = Start-Server 'server17'
    $guest = Start-Player 'guest' 'Gwen' 'gwen' ('wait 1;walk Dock terminal;wait 1;use;expect Station Net;type b;key 1;expect Where to hunt;type p;expect Guests can only read;key 5;key 4;key 1;expect Press a number;' +
        'type r;expect Guests can only read;type 1;expect 3 players have voted;screen;type qqqmw;expect Guests can only read;type qq;closed;quit') -Tribe 'Loners?Guest=1'
    Wait-Player $guest 'guest'
    $server.Kill(); $server.WaitForExit()

    # Ned answers Alex's old question, and finds it again by searching. The answer is under the question.
    $server = Start-Server 'server18'
    $ned = Start-Player 'ned' 'Ned' 'ned' ("wait 1;walk Dock terminal;wait 1;use;expect Station Net;type b;type fwho has water filters;key 1;expect with: who has;key 1;expect Who has water filters;type r;type In the cave.;key 13;expect Posted;expect (+;screen;$(Shot 'threads')" +
        "type qfthe cave;key 1;expect 1 with: the cave;screen;$(Shot 'search')key 1;expect In the cave.;type qqqq;closed;quit")
    Wait-Player $ned 'ned'
    $server.Kill(); $server.WaitForExit()

    # Alex, the sysop, tells everyone something. Nia, who carries a tablet, hears of it and reads it once.
    $server = Start-Server 'server19'
    $nia = Start-Player 'nia' 'Nia' 'nia' ("wait 1;walk Tablet B;wait 1;use;expect picked up;wait 8;light Tablet B=;expect To all players: Restart at noon;light Tablet B=ANNOUNCEMENT;chimes 1;$(Shot 'announcement_light')tablet;expect Save your things;screen;" +
        "$(Shot 'announcement')type b;expect Press Enter;key 1;expect Station Net;type qqq;closed;wait 7;light Tablet B=;quit")
    for ($i = 0; $i -lt 100 -and -not ((Test-Path "$out\nia.log") -and (Select-String -Path "$out\nia.log" -Pattern 'SCRIPT saw: picked' -Quiet)); $i++) { Start-Sleep 1 }
    $alex3 = Start-Player 'alex3' 'Alex' 'alex' ('wait 12;walk Dock terminal;wait 1;use;expect Station Net;type x;expect Announcements;type a;expect There are none;type aRestart at noon;key 1;type Save your things;key 13;' +
        'expect Every player will see it once;screen;type qq;closed;quit')
    Wait-Player $nia 'nia'
    Wait-Player $alex3 'alex3'
    $server.Kill(); $server.WaitForExit()

    # Fay changes the language, which is still so on another device.
    $server = Start-Server 'server20'
    $fay = Start-Player 'fay' 'Fay' 'fay' ("wait 1;walk Dock terminal;wait 1;use;expect Restart at noon;key 1;expect Station Net;type x;expect Language: English;type l;expect Nachrichtenbretter;screen;$(Shot 'german')type b;expect Suchen;screen;type qq;closed;" +
        "walk Lounge terminal;wait 1;use;expect Umfrage;type x;expect Private Post;type l;expect Correo privado;type l;expect Forums;screen;type l;expect Message boards;type q;closed;quit")
    Wait-Player $fay 'fay'
    $server.Kill(); $server.WaitForExit()

    # Gus is asked for his time zone and gives it. Hal says no. Neither is asked again.
    $server = Start-Server 'server21' '-ini:Game:[/Script/HeyoteBBS.BbsSettings]:bAskTimeZone=True'
    $gus = Start-Player 'gus' 'Gus' 'gus' ("wait 1;walk Dock terminal;wait 1;use;expect Your time zone;screen;$(Shot 'time_zone')type -6;key 1;expect Times are in UTC-6 now;key 1;type x;type c;expect Z:Time zone;type z;expect Time zone: UTC-6;" +
        "key 3;type q;type q;closed;wait 2;use;expect Station Net;screen;type x;type q;closed;quit")
    Wait-Player $gus 'gus'
    $hal = Start-Player 'hal' 'Hal' 'hal' 'wait 1;walk Dock terminal;wait 1;use;expect Esc:No, use UTC;key 3;expect Times stay in UTC;key 1;type x;type q;closed;wait 2;use;expect Station Net;type x;type q;closed;quit'
    Wait-Player $hal 'hal'
    $server.Kill(); $server.WaitForExit()

    # The server goes back to the first backup, from before that and without Alex's long post.
    $backup = (Get-ChildItem "$out\Backups\board-*-daily.sqlite" | Sort-Object Name | Select-Object -First 1).Name
    $server = Start-Server 'server10' "`"-ExecCmds=Bbs.Restore $backup`""
    Wait-Player (Start-Player 'restored' 'Finn' 'finn' 'wait 1;walk Lounge terminal;use;expect Station Net;type b;expect General;screen;type qq;closed;quit') 'restored'
    $server.Kill(); $server.WaitForExit()
    if (Select-String -Path "$out\server10.log" -Pattern 'LogHeyoteBBS: Display: Restored' -Quiet) { 'restore                passed' } else { 'restore                FAILED'; $failed = $true }

    # The window terminal works from the front, but not through the glass.
    $server = Start-Server 'server5'
    Wait-Player (Start-Player 'behind' 'Finn' 'finn' "wait 1;behind Window terminal;wait 1;$(Shot 'window_back')use;wait 3;closed;quit") 'behind'
    Wait-Player (Start-Player 'window' 'Finn' 'finn' ("wait 1;walk Window terminal;wait 1;$(Shot 'window_front')use;expect Station Net;$(if ($Pictures) { "wait 0.5;shot $out\baud.png;wait 1;" })type q;closed;" +
        "walk Lounge terminal;wait 1;$(Shot 'desktop_world')walk Public kiosk;wait 1;$(Shot 'pedestal_world')quit")) 'window'
    $server.Kill(); $server.WaitForExit()

    # The testing mode, with its warning. The same name is now the same player, whatever the key.
    $server = Start-Server 'server3' '-ini:Game:[/Script/HeyoteBBS.BbsSettings]:PlayerId=CharacterName'
    Wait-Player (Start-Player 'testmode' 'Blake' 'impostor' "wait 1;walk Lounge terminal;use;expect NOT private;screen;$(Shot 'test_mode')type q;closed;quit") 'testmode'
    $server.Kill(); $server.WaitForExit()
    $finished = $true
}
finally {
    # Only the programs this script started.
    foreach ($p in $started) { if (-not $p.HasExited) { $p.Kill() } }
}
# An error above ends the tests early, and that is no pass.
if ($failed -or -not $finished) { 'FAILED'; exit 1 }
'ALL PASSED'
