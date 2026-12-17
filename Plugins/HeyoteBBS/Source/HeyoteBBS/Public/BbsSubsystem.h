// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "Engine/TimerHandle.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BbsSubsystem.generated.h"

class APlayerController;
class FBbsStore;
class UBbsPlayerComponent;

/** Returns the text to keep, such as with bad language removed. */
DECLARE_DELEGATE_RetVal_OneParam(FString, FBbsFilterText, const FString&);

/** Returns the name of the character that a player is playing. */
DECLARE_DELEGATE_RetVal_OneParam(FString, FBbsGetCharacterName, const APlayerController*);

/** Returns why a player can only read, to show to them. Empty if they can write too. */
DECLARE_DELEGATE_RetVal_OneParam(FString, FBbsGetReadOnlyReason, const APlayerController*);

/** A tribe, clan, guild or whatever the game has. */
struct FBbsGroup
{
	/** Must stay the same for as long as the group exists, even if it is renamed. Empty is no group. */
	FString Id;
	FString Name;
	/** Whether this player may run the group's board. */
	bool bLeader = false;

	bool operator==(const FBbsGroup&) const = default;
};

/** Returns the group that a player is in now. */
DECLARE_DELEGATE_RetVal_OneParam(FBbsGroup, FBbsGetGroup, const APlayerController*);

/** Returns false if there is no longer a group with this Id. */
DECLARE_DELEGATE_RetVal_OneParam(bool, FBbsGroupExists, const FString&);

/** What a line of a group's log is about. */
UENUM(BlueprintType)
enum class EBbsLogKind : uint8
{
	/** Found out from the words, in English: was killed, died, destroyed, demolished, tamed. */
	FromText,
	Death,
	Destroyed,
	Tamed,
	Other
};

/** The board. It only does anything on the server. */
UCLASS()
class HEYOTEBBS_API UBbsSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Deinitialize() override;

	/** Set this on the server to clean up what players write. */
	FBbsFilterText FilterText;

	/** Set this on the server if the character's name isn't the player state's player name. */
	FBbsGetCharacterName GetCharacterName;

	/**
	 * Set this on the server if some players can only read, such as those who haven't bought something. They can still
	 * vote, say that they are coming to an event, block and report. It is asked each time, so buying works at once.
	 */
	FBbsGetReadOnlyReason GetReadOnlyReason;

	/**
	 * Set this on the server to let groups run boards. It decides who can read a group's private boards, so
	 * it must only use what the server knows, never what a player's game says.
	 */
	FBbsGetGroup GetGroup;

	/**
	 * Set this on the server if groups can merge or break up. Whoever last led a group that is gone can then bring its
	 * board to their new group. Only return false if it is certain. Without it, a sysop can still do it for them.
	 */
	FBbsGroupExists GroupExists;

	/**
	 * Tells what happened to a group, such as a line of its tribe's log. Each day after midnight UTC, all of a day's lines
	 * become one post on the group's board, that only members can read. When is in UTC. Leave it empty for now.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "HeyoteBBS", meta = (AutoCreateRefTerm = "When"))
	bool AddGroupLog(const FString& GroupId, const FString& Line, EBbsLogKind Kind, const FDateTime& When);

	/** Copies the database to the Backups folder beside it. Also the server console command Bbs.Backup. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "HeyoteBBS")
	bool Backup();

	/** When the last backup was made, or "never". */
	FString GetLastBackup() const;

	/**
	 * Goes back to a backup, by its file name. Everyone is logged off, and what is there now is backed up first. Also
	 * the server console command Bbs.Restore, which lists them if it is given no name.
	 */
	bool RestoreBackup(const FString& Name, FString& OutError);

	/** The player's group with a cleaned name, or none if groups can't have boards. */
	FBbsGroup FindGroup(const APlayerController* Player) const;

	/** Deletes a group's board for good. Number is the one after its name. Also the console command Bbs.DeleteGroupBoard. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "HeyoteBBS")
	bool DeleteGroupBoard(int64 Number);

	/**
	 * Deletes a player, and everything they wrote or were sent, for good. PlayerNumber is the one shown
	 * after their name. Also the server console command Bbs.ForgetPlayer. Their name can stay in the list of what
	 * staff have done, and a mute or ban lasts until it ends.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "HeyoteBBS")
	bool ForgetPlayer(int64 PlayerNumber);

	/**
	 * Makes a player a moderator (1) or a sysop (2) of the board, or neither (0). Also the server console command
	 * Bbs.SetLevel. It doesn't lower what the settings give them.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "HeyoteBBS")
	bool SetLevel(int64 PlayerNumber, int32 Level);

	/** What to tell a player who is banned. Empty if they aren't. */
	FString GetBanNotice(int64 PlayerNumber);

	/** The database, opening it the first time. Null if that fails, or on a client. */
	FBbsStore* GetStore();

	struct FLogin
	{
		int64 PlayerNumber = 0;
		FString Name;
	};
	/** Works out who a player is. On failure, OutError is what to tell them. */
	bool Login(const APlayerController* Player, const FString& Proof, FLogin& Out, FString& OutError);

	/** The number of a player who has logged in before, or 0. Changes nothing, and is safe to ask often. */
	int64 FindPlayer(const APlayerController* Player, const FString& Proof, bool* bOutNewcomer = nullptr);

	/** Empty if this player may write now, or why not. */
	FString GetWriteRefusal(int64 PlayerNumber) const;
	void OnWritten(int64 FromNumber);

	/** Everyone who has logged in since they joined. */
	TArray<TWeakObjectPtr<UBbsPlayerComponent>> Players;

private:
	/** The player's account and name. Empty if they can't have one, and OutError is what to tell them. */
	FString GetIdentity(const APlayerController* Player, const FString& Proof, FString& OutName, FString& OutError) const;
	FString GetDatabasePath() const;
	/** Daily backups, and deleting what was closed long ago. */
	void DoDailyWork();

	FTimerHandle DailyTimer;
	/** The backup that is being restored, which must not be deleted to make room for another. */
	FString Restoring;
	TSharedPtr<FBbsStore> Store;
	bool bOpenFailed = false;
	TMap<int64, double> LastWritten;
};
