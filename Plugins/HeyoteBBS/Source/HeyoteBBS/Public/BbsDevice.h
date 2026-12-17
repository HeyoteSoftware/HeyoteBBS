// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BbsDevice.generated.h"

class APawn;
class APlayerController;
class UStaticMeshComponent;
class UWidgetComponent;
struct FBbsScreenModel;

/** Something in the world that a player can use the board with. */
UCLASS(Abstract)
class HEYOTEBBS_API ABbsDevice : public AActor
{
	GENERATED_BODY()

public:
	ABbsDevice();

	/** Shown on the device's screen, such as "Dock 4 terminal". */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	FString DeviceName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS", meta = (ClampMin = 32, ClampMax = 132))
	int32 Columns = 80;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS", meta = (ClampMin = 12, ClampMax = 60))
	int32 Rows = 25;

	/** The tags of the boards this device can reach. Empty is all of them. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	TArray<FString> BoardTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	bool bHasMail = true;

	/** Whether it can connect to the boards that groups run, other than the one it belongs to. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	bool bHasNetwork = true;

	/** Whose board it starts on: the ID of a group, as in UBbsSubsystem::GetGroup. Empty is the server's own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HeyoteBBS")
	FString GroupId;

	/** How near the player's pawn must be, in cm. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	float Reach = 250.f;

	/** Server: whether this player can use the device now. It is asked again all the time they do. */
	virtual bool CanUse(const APlayerController* Player) const;

	/** What to tell a player who is looking at it, such as "Log on". Empty if they can't use it. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	virtual FString GetPrompt(const APlayerController* Player) const;

	bool IsInUse() const { return bInUse; }
	/** Server only. */
	void SetInUse(bool bNow);

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	bool IsInReach(const APlayerController* Player) const;

	UFUNCTION()
	void OnRep_InUse();

	/** Others see that the device is in use, but never what is on its screen. */
	UPROPERTY(ReplicatedUsing = OnRep_InUse)
	bool bInUse = false;

	UPROPERTY(VisibleAnywhere, Category = "HeyoteBBS")
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(VisibleAnywhere, Category = "HeyoteBBS")
	TObjectPtr<UWidgetComponent> Screen;

	/** How big the text on the device's screen in the world is. */
	int32 IdleColumns = 32;
	int32 IdleRows = 14;

private:
	void DrawIdle();
	TSharedPtr<FBbsScreenModel> Idle;
};

/** A terminal that stands in the world. One player at a time can use it. */
UCLASS()
class HEYOTEBBS_API ABbsTerminal : public ABbsDevice
{
	GENERATED_BODY()

public:
	ABbsTerminal();
};

/** A tablet that a player picks up, and then can use anywhere. */
UCLASS()
class HEYOTEBBS_API ABbsTablet : public ABbsDevice
{
	GENERATED_BODY()

public:
	ABbsTablet();

	/** Where the tablet is on the pawn that carries it. */
	UPROPERTY(EditAnywhere, Category = "HeyoteBBS")
	FTransform HeldTransform = FTransform(FRotator(20.f, 180.f, 0.f), FVector(58.f, 24.f, 45.f));

	virtual bool CanUse(const APlayerController* Player) const override;
	virtual FString GetPrompt(const APlayerController* Player) const override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	APawn* GetHolder() const { return Holder; }

	/** The tablet this pawn carries, or null. */
	static ABbsTablet* FindHeldBy(const APawn* Pawn);

	/** Server only. */
	bool PickUp(APlayerController* Player);
	void Drop();

private:
	UPROPERTY(Replicated)
	TObjectPtr<APawn> Holder;

	/** Still true after the holder has gone, such as when they leave the game. */
	bool bHeld = false;
};
