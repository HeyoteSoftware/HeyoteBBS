// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BbsSubsystem.generated.h"

class APlayerController;
class FBbsStore;
class UBbsPlayerComponent;

/** Returns the text to keep, such as with bad language removed. */
DECLARE_DELEGATE_RetVal_OneParam(FString, FBbsFilterText, const FString&);

/** Returns the name of the character that a player is playing. */
DECLARE_DELEGATE_RetVal_OneParam(FString, FBbsGetCharacterName, const APlayerController*);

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
	 * Set this on the server to let groups run boards. It decides who can read a group's private boards, so
	 * it must only use what the server knows, never what a player's game says.
	 */
	FBbsGetGroup GetGroup;

	/** The player's group with a cleaned name, or none if groups can't have boards. */
	FBbsGroup FindGroup(const APlayerController* Player) const;

	/** Deletes a group's board for good. Number is the one after its name. Also the console command Bbs.DeleteGroupBoard. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "HeyoteBBS")
	bool DeleteGroupBoard(int64 Number);

	/**
	 * Deletes a player, and everything they wrote or were sent, for good. PlayerNumber is the one shown
	 * after their name. Also the server console command Bbs.ForgetPlayer.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "HeyoteBBS")
	bool ForgetPlayer(int64 PlayerNumber);

	/** The database, opening it the first time. Null if that fails, or on a client. */
	FBbsStore* GetStore();

	struct FLogin
	{
		int64 PlayerNumber = 0;
		FString Name;
		bool bModerator = false;
	};
	/** Works out who a player is. On failure, OutError is what to tell them. */
	bool Login(const APlayerController* Player, const FString& Proof, FLogin& Out, FString& OutError);

	/** Empty if this player may write now, or why not. */
	FString GetWriteRefusal(int64 PlayerNumber) const;
	void OnWritten(int64 FromNumber);

	/** Everyone who has logged in since they joined. */
	TArray<TWeakObjectPtr<UBbsPlayerComponent>> Players;

private:
	TSharedPtr<FBbsStore> Store;
	bool bOpenFailed = false;
	TMap<int64, double> LastWritten;
};
