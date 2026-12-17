# HeyoteBBS

In-game message boards and private mail for multiplayer Unreal Engine games. Players use them through terminals and tablets in the world, on a classic text screen.

- **Terminals** go on a wall or window, on a desk, or stand on the floor like a kiosk. One player at a time can use each.
- **Text appears at 1200 baud,** as on an old modem, or at any speed you choose.
- **Tablets** are picked up, and then can be used anywhere.
- Each device can reach all of the boards or only some, with or without private mail.
- **Tribes, clans and other groups can run their own boards,** joined in a network that players can move around in.
- Messages are kept on the server in a SQLite database, and survive restarts.
- **No connection to the outside world.** Everything goes through the game's own multiplayer connection. The plugin has no code that opens sockets or makes web requests.

The project is at an early stage. It was made with Unreal Engine 5.9 on Windows.

## Try the sample

1. Open `HeyoteBBSSample.uproject` in Unreal Engine 5.9, and let it compile. You need Visual Studio with the C++ tools.
2. In the Play menu, set **Number of Players** to 2 and **Net Mode** to **Play As Client**.
3. Press Play.

| Key | Does |
|---|---|
| W A S D, mouse | Move and look |
| E | Use a terminal, or pick up a tablet |
| T | Use the tablet you carry |
| G | Drop it |
| Alt+F4 | Quit, when it is not running in the editor |

On a device, the bottom line shows the keys. F2 or Ctrl+Enter sends what you are writing. F4 does the same as Esc, which also stops Play In Editor.

## Use it in your game

1. Copy `Plugins/HeyoteBBS` into your project's `Plugins` folder.
2. Add a **Bbs Player** component to your player controller.
3. Call its **Use**, **Use Tablet** and **Drop Tablet** from your input.
4. Place **Bbs Terminal** and **Bbs Tablet** actors in your level, or Blueprints made from them with your own meshes.
5. Set up the boards in **Project Settings > Plugins > HeyoteBBS**.

If your character's name isn't the player state's player name, set `UBbsSubsystem::GetCharacterName` on the server. To filter language, set `UBbsSubsystem::FilterText`.

## Using a board

The bottom line of the screen always shows the keys. The main ones:

- **Start a topic:** open a board and press **P**. Type a subject, press Enter, write the message, and press **F2** to send it.
- **Read what is new:** press **N** for the next unread message.
- **Add a board** to your own group's: open its list of boards and press **A**, or use **Run the ... board** on the main menu. The server's own boards are for a sysop to add.
- **Report** a message: press **!** twice while reading it. In **Network**, the same key reports a board's name and idle screen.

## Writing

**Copy and paste** use your own computer's clipboard, so a message can be written in any editor and pasted in.

- **Ctrl+V** pastes. A text that is too long is cut to fit, and the screen says so.
- **Ctrl+C** copies what is selected. While reading, it copies the whole message. To copy anything else on the screen, drag over it with the mouse first.
- Pasted text is only ever text. It can't press keys, whatever is in it.
- The server can set a player's clipboard only right after that player has pressed the key to copy.

**WordStar keys** work in the editor. **F1** lists them. Ctrl+C, X, V, Z and A do what they do everywhere else, until **F3** makes them WordStar's as well. Then Ctrl+Ins, Shift+Ins and Shift+Del are for the clipboard. The choice is remembered on the player's computer.

**ANSI graphics** can be pasted too. They are redrawn and stored as WWIV's color codes, so no escape sequence is kept or sent to anyone. **F5** shows how a message will look.

- `|00` to `|15` set the color, and `|16` to `|23` what is behind it. They can be typed, and **Ctrl+P** with a number gives WWIV's ten colors.
- Pictures are 80 columns wide. On a tablet the right side is cut off.
- The codes count toward the length of a message. Raise `MaxMessageLength` for large pictures.
- A picture that was opened in a Windows text editor has the wrong letters in it, and those are put right.
- Pictures don't move. Each is shown as it looks at the end.

## What's new

Players who connect first see what is new for them, if anything is: unread mail, events in the next day, polls they haven't voted in, and boards with new posts, also on their own group's board. Moderators see how many reports are waiting. **Enter** opens the selected one, the main menu's keys work right away, and **Esc** goes to the menu. **W** on the menu shows it again.

Turn it off with **Whats New First** in the settings. It also doesn't come first when the main menu has a warning to show.

## The calendar

**C** on the main menu shows what is planned, soonest first: on the server, on the player's own group's board, and on the board they are connected to.

- **Add an event** with **A**: what it is, when, and where. Moderators add them for the whole server. A group's leader, and members with the **Announce** right, add them for the group. Only those who can enter a group's board see its events.
- **Time zones:** the first time a player logs on they are asked how far their clock is from UTC, such as `-6` or `+5:30`. **Esc** is no, and `bAskTimeZone=False` is never to ask. **Z** in the calendar changes it. With one, they see and type all times their own way, also the dates of messages. Without it, times are in UTC. It doesn't follow summer time, so they change it when their clocks change.
- **Times** are typed such as `18:00` or `12-24 18:00`, or from now, such as `30m`, `2h` or `3d`. The calendar always says how long it is until then too, so nobody has to work out the difference.
- **C** on an event says you are coming, and everyone who can see the event sees who is. Fifteen minutes before, those players get a line of text, and their light and sound, unless they are in silent mode.

An event stays for three hours after it starts. `MaxEventsPerCalendar` is how many each calendar can have, and 0 is no calendar.

## Players who can only read

A game can let some players read but not write, such as those who haven't bought something. Set this on the server:

```cpp
Bbs->GetReadOnlyReason.BindLambda([](const APlayerController* Player) {
	return MyGame::HasBought(Player) ? FString() : FString(TEXT("Buy the mod to write. You can read everything."));
});
```

They read boards and mail as before, and can vote, say they are coming to an event, block and report. They can't post, reply, send mail, add offers, polls and events, or rename what a group runs. The server has to know for sure who has bought it, so don't let the player's own game say so.

In the sample, add `?Guest=1` to the address to join as such a player.

## Languages

The screens are in English, German, Spanish or French. At first it is the language of the player's game, and **L** on the main menu changes it. What players write isn't translated.

Each language is a text file in `Plugins/HeyoteBBS/Languages`, such as `de.txt`, with lines like `"Posted." = "Gesendet."`. To add one, put a file there with `"English" = "its own name"` as its first line. `python Scripts/list_texts.py new` writes all that there is to translate, and without `new` it says what each file lacks and what is too long for a tablet. The server reads the files when it starts. Lines that don't fit are left out, and its log names them.

The translations were made by a machine, so corrections are welcome. The screens can't show languages with wide letters, such as Chinese, or that are written from right to left. The staff's log, the idle screens and messages from the game's own code stay in English.

## Conversations and search

Answers stand under the message they answer, and a conversation moves to the top of the list when somebody answers in it. `(+3)` is how many answers it has. **N** and **P** while reading go through one conversation and then the next.

**F** in the list of boards, in a board or in private mail finds messages with a word or part of one in the subject, the text or the author's name. On boards it searches all that the player can read there.

## Polls

Press **V** in a board's list of messages to start one: type the question, then two to eight choices, then Enter on an empty line. It stands on the board like any other message, so it can be pinned, answered, reported and deleted.

Open it and press a number to vote. The results show once you have voted, and change while you watch. Each account has one vote, whatever character is being played, and can change it until the poll ends after `PollDays`, which is 7.

Whoever can post on a board can vote there. On a read-only board everyone can, so it suits announcements. On a group's board, visitors who may only read have no vote. The board never shows who voted for what, but it is in the server's database.

## The trade board

**T** on the main menu. One list for the whole server, whatever board a player is connected to:

- **Sell** something with **S**, or say what you **want** with **W**: what it is, then what for. Leave that empty to let others make an offer.
- **Answer** an offer with **A**, which sends its owner private mail. The two players meet and trade in the game. The board never moves any items.
- **F** finds offers by a word, and **V** shows only those for sale, those wanted, or your own.
- **D** twice takes down your own. After seven days they go by themselves.

Offers can be reported like messages, and moderators can delete them. Blocking a player hides theirs. A device without **Has Trade** doesn't have the trade board, and `MaxOffersPerPlayer=0` turns it off everywhere.

## Pinned and saved messages

Each board and mailbox has a limit, and the oldest messages are dropped when it is full. Two kinds are kept:

- **Pinned posts** stay at the top of their board. Moderators can pin any, and a group's leader can pin those on its boards: press **K** while reading.
- **Saved mail:** any player can save mail sent to them, also with **K**.

These are dropped only when there is nothing else left to drop, oldest first, as in WWIV.

## Limits

So that one tribe can't drown out the others. All of these are in the settings. 0 is no limit for `MaxMessagesPerGroup`, `MaxGroupPostsPerHour` and `MaxMessagesOnServer`.

**Spamming doesn't clear out other people's messages.** When there is no more room, whoever has the most there loses their own oldest first, on boards and in mailboxes. Using several tribes or accounts to do it only splits the space more ways.

| Setting | Default | What it limits |
|---|---|---|
| `MaxMessagesPerBoard` | 500 | Each board |
| `MaxMailPerPlayer` | 200 | Each player's mailbox |
| `MaxBoardsPerGroup` | 8 | Boards that each group hosts |
| `MaxMessagesPerGroup` | 1000 | Messages on all of a group's boards together |
| `MaxVisitorShare` | 25 | Percent. When a group's boards are full, visitors lose messages before the group does, once they have more than this much between them. |
| `MaxGroupPostsPerHour` | 30 | A group's posts to boards it doesn't host, all members together. Moderators are exempt. |
| `MaxMessagesOnServer` | 20000 | All boards together. The group whose boards hold the most makes room first, and the server's own boards last. |
| `SecondsBetweenMessages` | 10 | Each player |
| `MaxSubjectLength` | 60 | Characters, 10 to 120 |
| `MaxMessageLength` | 4000 | Characters, 100 to 20000 |
| `MaxIdleTextLength` | 2000 | Characters on the idle screen of a board's terminals |
| `MaxReportsPerHour` | 10 | What each account can report to the moderators. 0 is no limit. |
| `MaxOffersPerPlayer` | 5 | What each account can have on the trade board at a time. 0 is no trade board. |
| `OfferDays` | 7 | Days that an offer stays there, 1 to 365 |
| `PollDays` | 7 | Days that players can vote in a poll, 1 to 365 |
| `AnnouncementDays` | 7 | Days that the staff's announcements are shown to players who haven't seen them, 1 to 365 |
| `MaxEventsPerCalendar` | 20 | Events on the server's calendar, and on each group's. 0 is no calendar. |

**They are all in the config file.** When the board opens, limits that the file doesn't have yet are added to it with their defaults, and what is there is never changed. In the editor that is the project's `DefaultGame.ini`. For a packaged server it is its own `Game.ini`, in `Saved/Config`, which counts over what the game came with. Changes there take effect when the server restarts. A value that can't work, such as a message length of -1, is raised or lowered to the nearest that does.

A player with no group counts as a group of one.

## Running the server's board

This is done on any terminal or tablet, with no files to edit. There are two levels of staff, for the whole server:

| | Moderator | Sysop |
|---|---|---|
| Settle reports, delete messages | Yes | Yes |
| Mute and ban players, delete all their posts | Yes | Yes |
| See what staff have done | Yes | Yes |
| Change the look of the terminals | Yes | Yes |
| Choose moderators and sysops | | Yes |
| Add, rename, share, close to posts and delete the server's own boards | | Yes |
| Close, reopen and give away groups' boards | | Yes |
| Back up the database | | Yes |

**The first sysop:** whoever hosts the game from their own computer is one. On a dedicated server, log on to the board once, then type `Bbs.SetLevel <your player number> sysop` in the server's console. The settings also have lists of **Sysops** and **Moderators**, and those can't be changed on a terminal.

They find **Sysop menu** or **Moderate** on the main menu.

- **Nobody can act against someone at their own level or above.** A report about a moderator is for a sysop to settle, and doesn't show that moderator who sent it. Only the console can demote a sysop.
- **Reports** keep a copy of what was reported, so deleting it doesn't hide it. Private mail is only shown to moderators when the player who got it reports it, and the screen says so first. Each player can report ten things an hour. Settled reports are deleted after 90 days.
- **Muted** players can read and report, but not post, send mail or name anything. **Banned** players are disconnected within about a second.
- **Mutes and bans are for the whole Steam account,** whatever character it plays. With a player key instead of Steam they are for that key, and deleting the key makes a new player, so ban those from the game server too.
- **The list of what staff have done** can't be changed from a terminal.
- **Boards that are changed on a terminal** no longer follow the settings. Those in the settings are only the ones a new server starts with.

With `CharacterName`, anyone can log on as a sysop by using their name. It is only for testing.

### Announcements

**Announcements** on the main menu, then **A**, writes to every player, such as about a restart or new rules. Moderators and sysops can.

- Players who are in the game get a line of text, and their light and sound unless they are in silent mode.
- Everyone sees it once, before anything else, the next time they use a device. Also those who weren't there, for `AnnouncementDays`, which is 7. Until then they can read it again from the main menu.
- **D** takes one back. What staff have done says who wrote it.

### Backups

The server copies its database every day to a **Backups** folder beside it, and keeps the last 7. Change that with **Backups To Keep**. It also makes a copy before a new version upgrades the database, and before a restore. A sysop can make one at any time with **Back up now** in the **Sysop menu**, or with `Bbs.Backup` in the server's console. The last 3 of each of those kinds are kept.

To go back to one, type `Bbs.Restore` in the server's console for a list of them, then `Bbs.Restore <file name>`. Everyone is logged off for a moment. Everything goes back to how it was, so check for bans, and for players you deleted, since then.

The backups are on the same disk as the database. Copy them somewhere else as well, in case the disk fails.

## Terminals and tablets

Set a terminal's **Form** to choose its model:

| Form | Where it goes | Its origin |
|---|---|---|
| `WallMount` | Flat against a wall or a window. Its back is modeled too, to be seen through the glass. | The middle of its back |
| `Desktop` | On a table | The bottom |
| `Pedestal` | On the floor, like a kiosk | The bottom |
| `Custom` | Anywhere, with your own mesh. Make a Blueprint from **Bbs Terminal**, then set the mesh of **Body**, the place of **Screen**, and **Screen Size**. **Plate** and **Plate Size** are for its sign, if it has one. | Yours |

A device starts on the server's own board, or on that of the group in its **Group Id**. The sign above its screen names that board. A group's board has two colors: one for the sign and the lights, and one for the trim. Your own mesh gets them too, if it has material slots called `Glow` and `Accent` whose materials have a `Color` parameter.

**Changing the look** takes no files. A group's leader, or a member with the **Settings** right, does it on a terminal or tablet: **Run the ... board**, then **Look of its terminals**. There they choose both colors, and write what the screens show while nobody uses them. That text is written like a message, with colors and ANSI graphics if they like, and can have 2,000 characters. Leave it empty to show the names. Up to 40 columns and 12 lines are shown in large letters, and up to 80 by 23 in small ones.

Moderators do the same for the server's own devices with **Look of the terminals** on the main menu. Connected to a group's board, it changes that one, in case something there has to go: everyone who passes a terminal can read its screen.

When a player logs on, the first line says where they are, such as `CONNECT 1200 - Wolves @2`. At a terminal of a group that doesn't let them in, they get the server's own board, and are told why.

Terminals only work from the front, so nobody can use one through the window it is on.

**Baud Rate** in the settings is how fast text appears: 300 is 30 characters a second, 1200 (the default) is 120, and 0 is at once. Each device can have its own. Players can type and choose without waiting for the screen to finish.

### New messages

When a player has new mail, or someone posts on their own group's board, a light blinks on the tablet they carry and on every terminal that could show it. Its screen says `NEW MAIL` or `NEW POSTS`, and the tablet, or else the nearest terminal within 15 m, plays two notes. Only that player sees and hears this. Mail that came while they were away lights up when they join.

The light goes out once they have logged on and off again: for mail on any device that has it, and for posts after connecting to their group's board. Reading everything isn't needed.

**Silent mode** turns off both the light and the sound. Each player chooses it with **I** on the main menu, and it stays that way on every device. The line of text that says there is new mail still comes.

`NewMessageSound` in the settings is for a sound of your own, and `NewMessageVolume` is how loud it is, with 0 for none. For an icon or anything else in your game, use **On New Messages** and **Get News** of the player component. Your own mesh blinks if its `Glow` material has a `Glow` parameter.

The models are original. `Art/make_frames.py` makes them with Blender, and `Scripts/import_frames.py` brings them into the plugin.

## Boards run by groups

The leader of a group can start a board for it from any device that has network access: **Run the ... board** on the main menu. The leader names it, adds message boards, and decides whether visitors can enter, read, or also post. It starts as members only.

- **Connect:** with **Network** on the main menu, players connect to the board of any group that lets them in.
- **Share:** a leader can share a message board. Other groups can then carry it on theirs, and everyone who reads it there sees the same messages. Remember that this includes their visitors.
- **Private mail** reaches a player wherever they are connected.

### Who can run it

The group's leader has every right on its board, and nobody else has any until the leader gives them some. That is all done on a terminal or tablet, with no files to edit: **Run the ... board**, then **Members**.

| Right | What it allows |
|---|---|
| Moderate | Delete and pin messages |
| Announce | Post on read-only boards |
| Boards | Add, share and delete boards, and carry those of other groups |
| Settings | Change the board's name, what visitors may do, and how its terminals look |
| Members | Give other members rights |

- Rights only ever apply to the group's own board. Nobody can run another group's, and a shared board stays under the group that hosts it.
- Only the leader can give the **Members** right. Someone who has it can pass on only the rights they have, and can't change the leader, themselves or anyone else who has it.
- A right that is taken away is gone at once. Members who leave the group lose theirs the next time they log on, and can't use them before that.
- When the game changes the group's leader, the new one has every right.
- Members are listed once they have logged on to the board.

The network is only between boards on the same game server. Nothing connects to the outside world.

Your game has to say who is in which group. Set `UBbsSubsystem::GetGroup` on the server:

```cpp
Bbs->GetGroup.BindLambda([](const APlayerController* Player) {
	FBbsGroup Group;
	Group.Id = ...;      // Must never change or be used again, so don't use the group's name.
	Group.Name = ...;
	Group.bLeader = ...;
	return Group;
});
```

A player who leaves the group, or stops leading it, is disconnected within about a second. Set a device's **Group Id** to make it start on that group's board, and turn off **Has Network** for one that can't connect to others. `Bbs.DeleteGroupBoard <number>` in the server's console deletes a group's board, such as when the group no longer exists. Turn the whole feature off with **Group Boards** in the settings.

In the sample, players join the Wolves and the Foxes in turn, and the first of each leads it. Add `?Tribe=` to the address to choose one.

### Daily reports

If the game tells the board what happens to a group, such as the lines of its tribe's log, there is one post a day about it: who died and to what, what was destroyed and what was tamed, with how many times. It comes after midnight UTC, on a board of its own called **Tribe log**.

- **Only members can read that board,** also if visitors can read the group's others. It can't be shared, and the server's staff don't see it either.
- **L** in **Run the ... board** stops the reports, and starts them again. Deleting the Tribe log board stops them too. This takes the **Boards** right.

The game calls this on the server for each line:

```cpp
Bbs->AddGroupLog(GroupId, TEXT("Your Rex was killed by a Raptor!"), EBbsLogKind::FromText, FDateTime());
```

`FromText` finds out from English words what the line is about. Say so yourself if your game's log is in another language. **Group Log Reports** in the settings turns it all off.

### Moving and closing a board

Only the group's leader can do this, in **Run the ... board**, then **Move or close it**. No right gives it to a member.

- **Offer it to a leader:** that leader is told, and can take it over or decline. Until then, the offer can be taken back. If their group has a board already, the two are joined: its boards and messages move to theirs, under their rules for visitors. If both have one called General, the new one becomes General (Wolves). That can't be undone. Rights that members had on the old one end.
- **Close it:** nobody can reach it, but the leader can reopen it for 14 days. Then it is deleted.

**When a group is merged or breaks up,** its last leader can bring its board to their new group, whose leader decides. The game has to say that the old group is gone, so set this on the server:

```cpp
Bbs->GroupExists.BindLambda([](const FString& GroupId) {
	// Only return false if it is certain.
	return MyGame::FindTribe(GroupId) != nullptr;
});
```

Without it, a sysop can do this in **Sysop menu**, then **The groups' boards**. A sysop can give a board to the group of any player, and close and reopen them.

## Who is who

**Player Id** decides what a player's account, and so their private mail, belongs to:

| Setting | Account |
|---|---|
| `SteamId` | One per Steam account |
| `SteamIdAndCharacter` | One per character of a Steam account. Renaming the character starts a new one. |
| `CharacterName` | **For testing only** |

> **Privacy warning:** with `CharacterName`, nothing proves who a player is. Anyone who joins with another player's name can read that player's private mail, and write as them. The server's log and every device's main menu say so.

**Without Steam** decides about players with no Steam ID. `PlayerKey` has their game make a secret key the first time, and proves who they are with it. `Refuse` keeps them off the board. The key is the file `Saved/HeyoteBBS/PlayerKey.txt` on the player's computer. If it is lost, so is the account.

Changing **Player Id** later makes every player a new one to the board.

## What to know before you release a game with it

- **A Steam ID is only as good as your server's check of it.** A changed game can claim any ID, unless your server uses Steam authentication to verify players. The plugin uses the ID that Unreal gives it.
- **Unreal's game traffic isn't encrypted by default.** Someone on the same network could read messages or copy a player key. Unreal has encryption that your game can turn on.
- **The server's owner can read everything,** private mail included. Tell your players.
- **Players write the text.** Players can block each other and report messages, and moderators can delete them and ban players. There is no language filter: set `UBbsSubsystem::FilterText` to add one. Your store or platform may require it.
- `Bbs.ForgetPlayer <number>` in the server's console deletes a player and everything they wrote or were sent, with the reports about it. Their name can stay in the list of what staff have done, and a mute or ban lasts until it ends. They are still in older backups until those are deleted.
- Each server has its own board.

## ARK: Survival Ascended

A version for ARK is being made, from Blueprints only. There is nothing to play yet.

## Tests

`Automation RunTests HeyoteBBS` in the editor's console runs the unit tests. This runs a server and players as separate programs:

```
powershell -ExecutionPolicy Bypass -File Scripts\test_multiplayer.ps1
```

`Scripts/make_sample_level.py` makes the sample's level again.

## License

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
