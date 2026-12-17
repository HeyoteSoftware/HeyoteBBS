// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "BbsSubsystem.h"
#include "Components/ActorComponent.h"
#include "CoreMinimal.h"
#include "BbsPlayerComponent.generated.h"

class ABbsDevice;
class APlayerController;
class FBbsSession;
class SWidget;
class USoundAttenuation;
class USoundBase;
struct FBbsScreenModel;

/** One changed line of the screen. */
USTRUCT()
struct FBbsScreenRow
{
	GENERATED_BODY()

	UPROPERTY()
	uint8 Row = 0;

	/** Without the spaces at the end. */
	UPROPERTY()
	FString Text;

	/** Pairs of how many columns, and their colors. */
	UPROPERTY()
	TArray<uint8> Colors;
};

/** What a player has that is new since they last logged off. */
USTRUCT(BlueprintType)
struct FBbsNews
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	int32 Mail = 0;

	/** On the board that their own group runs. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	int32 Posts = 0;

	/** The name of that board. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	FString Board;

	/** The server's staff have told everyone something that this player hasn't read. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	FString Announcement;

	/** An event they are coming to that starts within 15 minutes. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	FString Event;

	/** The one they chose for the screens, such as "de". Empty if they never did, and then it is the game's. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	FString Language;

	/** The player wants no light and no sound. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	bool bSilent = false;

	bool operator==(const FBbsNews&) const = default;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBbsNewMessages, ABbsDevice*, Device);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBbsNotice, const FString&, Text);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnBbsDeviceOpen, bool, bOpen);

/**
 * Lets a player use terminals and tablets. Add it to the player controller, and call Use, UseTablet and
 * DropTablet from your input.
 *
 * The server runs the board and sends only the screen, and only to the player it belongs to. The player's
 * game sends only keys.
 */
UCLASS(ClassGroup = "HeyoteBBS", meta = (BlueprintSpawnableComponent))
class HEYOTEBBS_API UBbsPlayerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBbsPlayerComponent();

	/** Uses the device in front of the player: logs on to a terminal, or picks up a tablet. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	void Use();

	/** Opens the tablet the player carries. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	void UseTablet();

	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	void DropTablet();

	/** Closes what the player is using. Works on the player's game and on the server. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	void CloseDevice();

	/** The device that Use would use now, or null. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	ABbsDevice* FindDevice() const;

	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	bool IsDeviceOpen() const { return Model.IsValid(); }

	/** Something to tell the player, such as that they have new mail. On the player's game. */
	UPROPERTY(BlueprintAssignable, Category = "HeyoteBBS")
	FOnBbsNotice OnNotice;

	/** On the player's game. */
	UPROPERTY(BlueprintAssignable, Category = "HeyoteBBS")
	FOnBbsDeviceOpen OnDeviceOpen;

	/**
	 * On the player's game, when a new message comes. Not in silent mode. Device is what the sound came from, or null if
	 * none is near.
	 */
	UPROPERTY(BlueprintAssignable, Category = "HeyoteBBS")
	FOnBbsNewMessages OnNewMessages;

	/** On the player's game, such as for an icon of your own. Please leave that out if bSilent is true. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	FBbsNews GetNews() const { return News; }

	/** What this device should tell the player with its light, such as NEW MAIL. Empty is nothing. */
	FString GetNewsFor(const ABbsDevice* Device) const;

	/** Types a key, as if the player had. See bbs::key for the ones that aren't characters. */
	void TypeKey(uint16 Key);
	/** Puts text in the message being written, as if the player had pasted it. */
	void PasteText(const FString& Text);
	/** What is on the open device's screen. */
	FString GetScreenText() const;

	/** Server: the player's number, or 0 if they haven't logged in yet. */
	int64 GetPlayerNumber() const { return PlayerNumber; }

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Function) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UFUNCTION(Server, Reliable)
	void ServerUse(ABbsDevice* Device, const FString& Proof, const FString& InLanguage);
	UFUNCTION(Server, Reliable)
	void ServerKeys(const TArray<uint16>& Keys);
	UFUNCTION(Server, Reliable)
	void ServerPaste(const FString& Text, bool bCut);
	UFUNCTION(Server, Reliable)
	void ServerClose();
	UFUNCTION(Server, Reliable)
	void ServerDropTablet();

	/** Says who the player is, so that they hear of messages before they log on. */
	UFUNCTION(Server, Reliable)
	void ServerWho(const FString& Proof);

	UFUNCTION(Client, Reliable)
	void ClientAskWho(const FString& BoardId);
	UFUNCTION(Client, Reliable)
	void ClientOpened(uint8 Columns, uint8 Rows, int32 InBaudRate);
	UFUNCTION(Client, Reliable)
	void ClientScreen(const TArray<FBbsScreenRow>& Changed, int16 CursorX, int16 CursorY);
	/** What the player asked to copy. Ignored if they didn't. */
	UFUNCTION(Client, Reliable)
	void ClientCopied(const FString& Text);
	UFUNCTION(Client, Reliable)
	void ClientClosed();
	UFUNCTION(Client, Reliable)
	void ClientNotice(const FString& Text);

	APlayerController* GetPlayer() const;
	void Request(ABbsDevice* Device);
	void OpenSession(ABbsDevice* Device, const FString& Proof);
	void CloseSession();
	void SendScreen();
	void TellOthers(int64 ToNumber) const;
	void TellIfBanned();
	void ShowScreen();
	void HideScreen();

	UFUNCTION()
	void OnRep_News(const FBbsNews& Old);
	FString MakeProof(const FString& BoardId) const;
	/** Server: finds out what is new for the player. */
	void UpdateNews();
	void PlayChime(const ABbsDevice* Device);

	/** Only sent to the player it is about. */
	UPROPERTY(ReplicatedUsing = OnRep_News)
	FBbsNews News;

	/** Which board this is, if the server needs the player's key. */
	UPROPERTY(Replicated)
	FString KeyBoardId;

	// On the server.
	TSharedPtr<FBbsSession> Session;
	TWeakObjectPtr<ABbsDevice> UsedDevice;
	int64 PlayerNumber = 0;
	FString PlayerName;
	FBbsGroup PlayerGroup;
	double LastKeyAt = 0.0;
	/** How many more keys the player may send now. It refills as time passes. */
	float KeyAllowance = 0.f;
	double LastPasteAt = 0.0;
	/** What their game sent to say who they are. */
	FString GameLanguage;
	FString InTheirLanguage(const FString& English) const;
	FString KnownProof;
	bool bAskedWho = false;
	double NextNewsAt = 0.0;

	// On the player's game.
	TSharedPtr<FBbsScreenModel> Model;
	TSharedPtr<SWidget> Overlay;
	int32 BaudRate = 0;
	TArray<uint16> PendingKeys;
	/** The player pressed the key to copy, so the server may set their clipboard, once. */
	bool bCopying = false;
	bool bHadCursor = false;
	double LastChimeAt = 0.0;
	UPROPERTY(Transient)
	TObjectPtr<USoundBase> Chime;
	UPROPERTY(Transient)
	TObjectPtr<USoundAttenuation> ChimeAttenuation;
};
