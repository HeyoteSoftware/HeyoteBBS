# HeyoteBBS

In-game message boards and private mail for multiplayer Unreal Engine games. Players use them through terminals and tablets in the world, on a classic text screen.

- **Terminals** stand in the world. One player at a time can use each.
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

On a device, the bottom line shows the keys. F2 or Ctrl+Enter sends what you are writing. F4 does the same as Esc, which also stops Play In Editor.

## Use it in your game

1. Copy `Plugins/HeyoteBBS` into your project's `Plugins` folder.
2. Add a **Bbs Player** component to your player controller.
3. Call its **Use**, **Use Tablet** and **Drop Tablet** from your input.
4. Place **Bbs Terminal** and **Bbs Tablet** actors in your level, or Blueprints made from them with your own meshes.
5. Set up the boards in **Project Settings > Plugins > HeyoteBBS**.

If your character's name isn't the player state's player name, set `UBbsSubsystem::GetCharacterName` on the server. To filter language, set `UBbsSubsystem::FilterText`.

## Boards run by groups

The leader of a group can start a board for it from any device that has network access: **Run the ... board** on the main menu. The leader names it, adds message boards, and decides whether visitors can enter, read, or also post. It starts as members only.

- **Connect:** with **Network** on the main menu, players connect to the board of any group that lets them in.
- **Share:** a leader can share a message board. Other groups can then carry it on theirs, and everyone who reads it there sees the same messages. Remember that this includes their visitors.
- **Private mail** reaches a player wherever they are connected.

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
- **Players write the text.** Players can block each other, and moderators can delete posts, but there is no language filter or reporting. Your store or platform may require them.
- `Bbs.ForgetPlayer <number>` in the server's console deletes a player and everything they wrote or were sent.
- Each server has its own board.

## Tests

`Automation RunTests HeyoteBBS` in the editor's console runs the unit tests. This runs a server and players as separate programs:

```
powershell -ExecutionPolicy Bypass -File Scripts\test_multiplayer.ps1
```

`Scripts/make_sample_level.py` makes the sample's level again.

## License

Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).
