// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "SampleGame.generated.h"

class ABbsDevice;
class UBbsPlayerComponent;
class UCameraComponent;
class UStaticMeshComponent;
class UTextRenderComponent;

/**
 * Gives each player a name and a tribe: those after ?Character= and ?Tribe= when they join, or the next from a
 * list. The first of a tribe to join leads it.
 *
 * This lets anyone claim to be in any tribe, which is only fit for a sample. A real game has its own groups.
 */
UCLASS()
class ASampleGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ASampleGameMode();
	virtual void BeginPlay() override;
	virtual FString InitNewPlayer(APlayerController* Player, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal) override;
};

UCLASS()
class ASampleCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	ASampleCharacter();
	virtual void Tick(float DeltaSeconds) override;

private:
	UPROPERTY()
	TObjectPtr<UCameraComponent> Camera;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Torso;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Head;
	UPROPERTY()
	TObjectPtr<UTextRenderComponent> NameTag;
};

UCLASS()
class ASamplePlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ASamplePlayerController();
	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UBbsPlayerComponent> Bbs;

	/** Only known on the server. */
	FString Tribe;
	bool bLeadsTribe = false;
	/** As if they haven't bought the game, so they can only read. */
	bool bGuest = false;

	/** For the HUD. */
	FString Notice;
	double NoticeUntil = 0.0;

private:
	UFUNCTION()
	void ShowNotice(const FString& Text);
	UFUNCTION()
	void CountNew(ABbsDevice* Device);

	/** As if this happened to the player's tribe yesterday. Only for testing: a real game never takes this from a player. */
	UFUNCTION(Server, Reliable)
	void ServerTestLog(const FString& Line);

	/** Plays a script from the command line, for testing: -BbsScript="walk Dock;use;type b;quit" */
	void RunScript(float DeltaTime);
	TArray<FString> Script;
	float StepTime = 0.f;
	float DetourUntil = 0.f;
	int32 Detours = 0;
	/** How many times a device made a sound for new messages. */
	int32 Chimes = 0;
};

UCLASS()
class ASampleHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
};
