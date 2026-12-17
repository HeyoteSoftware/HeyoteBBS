// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Sound/SoundBase.h"
#include "BbsSettings.generated.h"

/** What a player's account, and so their private mail, belongs to. */
UENUM()
enum class EBbsPlayerId : uint8
{
	/** One account per Steam account, whatever character is being played. */
	SteamId UMETA(DisplayName = "Steam ID"),

	/** Each character of a Steam account has its own account. Renaming a character starts a new one. */
	SteamIdAndCharacter UMETA(DisplayName = "Steam ID + Character Name"),

	/**
	 * FOR TESTING ONLY. PRIVACY WARNING: nothing proves who a player is. Anyone who joins with another
	 * player's name can read that player's private mail, and write as them.
	 */
	CharacterName UMETA(DisplayName = "Character Name (TESTING ONLY - mail is not private)"),
};

/** What to do about a player who has no Steam ID, when Player Id uses it. */
UENUM()
enum class EBbsWithoutSteam : uint8
{
	/**
	 * The player's game makes a secret key the first time, and proves itself with it after that. Nobody else
	 * can use the account by taking the same name. The key is a file on the player's computer: if it is
	 * lost, so is the account.
	 */
	PlayerKey UMETA(DisplayName = "Use a player key"),

	/** The player can't use the board. */
	Refuse UMETA(DisplayName = "Refuse the player"),
};

USTRUCT()
struct FBbsBoardSettings
{
	GENERATED_BODY()

	/** Identifies the board in the database and on devices. Don't change it once the board is in use. */
	UPROPERTY(EditAnywhere, Category = "Board")
	FString Tag;

	UPROPERTY(EditAnywhere, Category = "Board")
	FString Name;

	UPROPERTY(EditAnywhere, Category = "Board")
	FString Description;

	/** Only moderators can post. */
	UPROPERTY(EditAnywhere, Category = "Board")
	bool bReadOnly = false;

	/** Boards that groups run can carry it too. */
	UPROPERTY(EditAnywhere, Category = "Board")
	bool bShared = false;
};

/**
 * Project Settings > Plugins > HeyoteBBS, stored in DefaultGame.ini. Only the server's settings matter.
 *
 * The plugin has no code that connects to the outside world, so there is no setting to turn that off.
 */
UCLASS(config = Game, defaultconfig, meta = (DisplayName = "HeyoteBBS"))
class HEYOTEBBS_API UBbsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UBbsSettings();

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }
	// Keeps every limit within what works, as a config file can hold anything.
	virtual void PostInitProperties() override;
	virtual void PostReloadConfig(FProperty* PropertyThatWasLoaded) override;

	/**
	 * Adds the limits that a config file doesn't have yet, with what they are now, so that whoever runs the server can
	 * see and change them all. Nothing that is there is touched. Returns how many it added, or -1 if it can't be written.
	 */
	int32 WriteMissingLimits(const FString& ConfigFile) const;
	/** The one to use for that. DefaultGame.ini while developing, and else the server's own Game.ini. */
	static FString GetLimitsFile();

	/** Shown at the top of every screen. */
	UPROPERTY(config, EditAnywhere, Category = "Board")
	FString SystemName = TEXT("HeyoteBBS");

	/** The database's file name, in the server's Saved/HeyoteBBS folder. */
	UPROPERTY(config, EditAnywhere, Category = "Board")
	FString DatabaseName = TEXT("board");

	/**
	 * A copy of the database is made every day, in the Backups folder beside it. This is how many to keep. 0 makes
	 * none. A player who is forgotten is still in the older ones until those are deleted.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Board", meta = (ClampMin = 0, ClampMax = 365))
	int32 BackupsToKeep = 7;

	UPROPERTY(config, EditAnywhere, Category = "Board", meta = (TitleProperty = "Name"))
	TArray<FBbsBoardSettings> Boards;

	/**
	 * How fast text appears on terminals and tablets, as on an old modem. 1200 is 120 characters a second, and
	 * 0 is at once. Each device can have its own.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Display", meta = (ClampMin = 0, ClampMax = 115200))
	int32 BaudRate = 1200;

	/**
	 * The sound of new messages, which only the player they are for hears: from the tablet they carry, or else the nearest
	 * terminal. Empty is the plugin's own. Players can turn it and the light off with silent mode, on the main menu.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Display")
	TSoftObjectPtr<USoundBase> NewMessageSound;

	/** How loud that is. 0 is no sound. */
	UPROPERTY(config, EditAnywhere, Category = "Display", meta = (ClampMin = 0, ClampMax = 4))
	float NewMessageVolume = 0.5f;

	/** What a player's account belongs to. Changing this later makes every player a new one to the board. */
	UPROPERTY(config, EditAnywhere, Category = "Players")
	EBbsPlayerId PlayerId = EBbsPlayerId::SteamId;

	UPROPERTY(VisibleAnywhere, Transient, Category = "Players", meta = (EditCondition = "PlayerId == EBbsPlayerId::CharacterName", EditConditionHides, MultiLine))
	FString PrivacyWarning;

	UPROPERTY(config, EditAnywhere, Category = "Players", meta = (EditCondition = "PlayerId != EBbsPlayerId::CharacterName", EditConditionHides))
	EBbsWithoutSteam WithoutSteam = EBbsWithoutSteam::PlayerKey;

	/**
	 * The type of online ID to accept as the "Steam ID". Only change this for a game whose players sign in
	 * to something else, such as EOS.
	 */
	UPROPERTY(config, EditAnywhere, AdvancedDisplay, Category = "Players")
	FName OnlineIdType = TEXT("STEAM");

	/**
	 * Lets the leader of each group, such as a tribe or clan, run a board for it. Players can connect from one
	 * board to another, as if they were a network, but all of them are in this server's database. The game
	 * must say who is in which group: see UBbsSubsystem::GetGroup.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Groups")
	bool bGroupBoards = true;

	/**
	 * Each day, what happened to a group becomes one post on its board, that only its members can read. The game has to
	 * tell it: see UBbsSubsystem::AddGroupLog.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Groups", meta = (EditCondition = "bGroupBoards"))
	bool bGroupLogReports = true;

	/** How many boards each group can host. */
	UPROPERTY(config, EditAnywhere, Category = "Groups", meta = (ClampMin = 1, ClampMax = 50, EditCondition = "bGroupBoards"))
	int32 MaxBoardsPerGroup = 8;

	/** How many messages all of a group's boards can hold together. Its oldest are dropped after this. 0 is no limit. */
	UPROPERTY(config, EditAnywhere, Category = "Groups", meta = (ClampMin = 0))
	int32 MaxMessagesPerGroup = 1000;

	/**
	 * When there is no more room, whoever has posted the most loses their own oldest messages first, so nobody can
	 * push out the rest by posting a lot. On a group's own boards that only goes for visitors, once they have more
	 * than this much of it between them.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Groups", meta = (ClampMin = 0, ClampMax = 100, Units = "%"))
	int32 MaxVisitorShare = 25;

	/** How many times an hour a group can post to boards that it doesn't host, all its members together. 0 is no limit. */
	UPROPERTY(config, EditAnywhere, Category = "Groups", meta = (ClampMin = 0))
	int32 MaxGroupPostsPerHour = 30;

	/**
	 * Accounts that run the board, as the server's log shows them: steam:76561190000000000. They choose the
	 * moderators, and set up the server's boards, on any terminal. Whoever hosts the game from their own computer is
	 * one already, and Bbs.SetLevel in the server's console makes others.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Players")
	TArray<FString> Sysops;

	/** Accounts that settle reports, mute and ban players, and delete messages. Sysops can choose others on a terminal. */
	UPROPERTY(config, EditAnywhere, Category = "Players")
	TArray<FString> Moderators;

	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 10, ClampMax = 120))
	int32 MaxSubjectLength = 60;

	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 100, ClampMax = 20000))
	int32 MaxMessageLength = 4000;

	/** The text that a board's terminals show while nobody uses them. Never longer than a message. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 100, ClampMax = 20000))
	int32 MaxIdleTextLength = 2000;

	/** How many things each account can report to the moderators in an hour. 0 is no limit. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0))
	int32 MaxReportsPerHour = 10;

	/** What each account can have on the trade board at a time. 0 is no trade board. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0, ClampMax = 100))
	int32 MaxOffersPerPlayer = 5;

	/** How long an offer stays on the trade board. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 1, ClampMax = 365, Units = "days"))
	int32 OfferDays = 7;

	/** Players are asked for their time zone the first time they log on. They may say no, and then times are in UTC. */
	UPROPERTY(config, EditAnywhere, Category = "HeyoteBBS")
	bool bAskTimeZone = true;

	/** Players who connect see what is new before the main menu, if anything is. */
	UPROPERTY(config, EditAnywhere, Category = "HeyoteBBS")
	bool bWhatsNewFirst = true;

	/** How long players can vote in a poll. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 1, ClampMax = 365, Units = "days"))
	int32 PollDays = 7;

	/** How many events the server's calendar can have, and each group's. 0 is no calendar. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0, ClampMax = 200))
	int32 MaxEventsPerCalendar = 20;

	/** How long the staff's announcements are shown to players who haven't seen them. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 1, ClampMax = 365, Units = "days"))
	int32 AnnouncementDays = 7;

	/** How long a player must wait between messages. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0, Units = "s"))
	float SecondsBetweenMessages = 10.f;

	/** The oldest are deleted after this. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 1))
	int32 MaxMessagesPerBoard = 500;

	/**
	 * On all boards together. After this, the group whose boards hold the most loses its oldest, and the server's
	 * own boards are the last to lose any. 0 is no limit.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0))
	int32 MaxMessagesOnServer = 20000;

	/** The oldest are deleted after this. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 1))
	int32 MaxMailPerPlayer = 200;

	/** A device is closed after this long without a key, so that nobody can keep a terminal to themselves. 0 is never. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0, Units = "s"))
	float IdleSeconds = 180.f;

private:
	void ClampLimits();
};
