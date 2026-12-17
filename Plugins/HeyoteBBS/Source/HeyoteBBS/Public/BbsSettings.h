// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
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

	/** Shown at the top of every screen. */
	UPROPERTY(config, EditAnywhere, Category = "Board")
	FString SystemName = TEXT("HeyoteBBS");

	/** The database's file name, in the server's Saved/HeyoteBBS folder. */
	UPROPERTY(config, EditAnywhere, Category = "Board")
	FString DatabaseName = TEXT("board");

	UPROPERTY(config, EditAnywhere, Category = "Board", meta = (TitleProperty = "Name"))
	TArray<FBbsBoardSettings> Boards;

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

	/** How many boards each group can host. */
	UPROPERTY(config, EditAnywhere, Category = "Groups", meta = (ClampMin = 1, ClampMax = 50, EditCondition = "bGroupBoards"))
	int32 MaxBoardsPerGroup = 8;

	/** Accounts that can delete any message and post to read-only boards, as the server's log shows them: steam:76561190000000000 */
	UPROPERTY(config, EditAnywhere, Category = "Players")
	TArray<FString> Moderators;

	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 10, ClampMax = 120))
	int32 MaxSubjectLength = 60;

	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 100, ClampMax = 20000))
	int32 MaxMessageLength = 4000;

	/** How long a player must wait between messages. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0, Units = "s"))
	float SecondsBetweenMessages = 10.f;

	/** The oldest are deleted after this. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 1))
	int32 MaxMessagesPerBoard = 500;

	/** The oldest are deleted after this. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 1))
	int32 MaxMailPerPlayer = 200;

	/** A device is closed after this long without a key, so that nobody can keep a terminal to themselves. 0 is never. */
	UPROPERTY(config, EditAnywhere, Category = "Limits", meta = (ClampMin = 0, Units = "s"))
	float IdleSeconds = 180.f;
};
