// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BbsDevice.generated.h"

class APawn;
class APlayerController;
class UPointLightComponent;
class UStaticMesh;
class UStaticMeshComponent;
class SWidget;
class UWidgetComponent;
struct FBbsScreenModel;

/** Whose board a device starts on, for everyone to see. */
USTRUCT(BlueprintType)
struct FBbsSign
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	FString Name;

	/** Which of the colors a group can choose from. 0 is the server's own. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	uint8 Color = 0;

	/** The color of the trim. 255 is its own copper. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	uint8 Color2 = 255;

	/** What the screen shows while nobody uses it, with color codes. Empty is the names of the board and the device. */
	UPROPERTY(BlueprintReadOnly, Category = "HeyoteBBS")
	FString Idle;

	bool operator==(const FBbsSign&) const = default;
};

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

	/** How fast its text appears, such as 300, 1200 or 9600. 0 is at once, and -1 is the Baud Rate in the project's settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HeyoteBBS", meta = (ClampMin = -1, ClampMax = 115200))
	int32 BaudRate = -1;

	/** The tags of the boards this device can reach. Empty is all of them. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	TArray<FString> BoardTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	bool bHasMail = true;

	/** Whether it can connect to the boards that groups run, other than the one it belongs to. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	bool bHasNetwork = true;

	/** Whether it has the trade board, where players list what they sell and want. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "HeyoteBBS")
	bool bHasTrade = true;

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

	/** The board that its sign names. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	FBbsSign GetSign() const { return Sign; }

	/** The color of that board, for a light of your own. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	FLinearColor GetGlowColor() const;

	/** The color of its trim. False if it has none of its own. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	bool GetTrimColor(FLinearColor& Color) const;

	/** Whether its light can be for this player. A tablet only tells whoever carries it. */
	virtual bool CanSignal(const APlayerController* Player) const { return Player != nullptr; }

	/** What its light tells the player at this computer, such as NEW MAIL. Empty if it is off. Nobody else sees it. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	FString GetSignal() const { return Signal; }

	/** The middle of its screen. */
	FVector GetScreenLocation() const;

	bool IsInUse() const { return bInUse; }
	/** Server only. */
	void SetInUse(bool bNow);

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

protected:
	/** Makes the text as large as fits the screen. */
	void FitScreen();
	bool IsInReach(const APlayerController* Player) const;

	UFUNCTION()
	void OnRep_InUse();

	UFUNCTION()
	void OnRep_Sign();

	/** Gives the parts of Body whose material slots are called Glow and Accent the colors of the board. */
	void PaintBody();

	UPROPERTY(ReplicatedUsing = OnRep_Sign)
	FBbsSign Sign;

	/** Others see that the device is in use, but never what is on its screen. */
	UPROPERTY(ReplicatedUsing = OnRep_InUse)
	bool bInUse = false;

	UPROPERTY(VisibleAnywhere, Category = "HeyoteBBS")
	TObjectPtr<UStaticMeshComponent> Body;

	UPROPERTY(VisibleAnywhere, Category = "HeyoteBBS")
	TObjectPtr<UWidgetComponent> Screen;

	/** The text on the sign above the screen. */
	UPROPERTY(VisibleAnywhere, Category = "HeyoteBBS")
	TObjectPtr<UWidgetComponent> Plate;

	/** Blinks for new messages. */
	UPROPERTY(VisibleAnywhere, Category = "HeyoteBBS")
	TObjectPtr<UPointLightComponent> Lamp;

	/** How much room the sign has, in cm. 0 is no sign. */
	UPROPERTY(EditAnywhere, Category = "HeyoteBBS")
	FVector2D PlateSize = FVector2D(0.f, 0.f);

	/** How big the text on the device's screen in the world is. */
	int32 IdleColumns = 40;
	int32 IdleRows = 14;

	/** How much room the text has, in cm. It is made as large as fits. */
	UPROPERTY(EditAnywhere, Category = "HeyoteBBS")
	FVector2D ScreenSize = FVector2D(60.f, 40.f);

private:
	void DrawIdle();
	void FitIdle();
	void UpdateSign();
	void UpdateSignal();
	FString Signal;
	bool bLit = false;
	FTimerHandle SignalTimer;
	TSharedPtr<FBbsScreenModel> Idle;
	TSharedPtr<FBbsScreenModel> PlateText;
	FTimerHandle SignTimer;
	/** What the sign was made from, so that the board is only asked when something changed. */
	uint32 SignVersion = 0;
	FString SignGroup;
	/** The slots that were painted. */
	TArray<int32> Painted;
	TSharedPtr<SWidget> IdleWidget;
};

/** What a terminal looks like. */
UENUM(BlueprintType)
enum class EBbsTerminalForm : uint8
{
	/** Flat against a wall or a window. Its origin is in the middle of its back. */
	WallMount,
	/** Stands on a table. Its origin is at the bottom. */
	Desktop,
	/** Stands on the floor, like a kiosk. Its origin is at the bottom. */
	Pedestal,
	/** Your own: set the mesh of Body, and the place of Screen and Screen Size, in a Blueprint. */
	Custom
};

/** A terminal that stands in the world. One player at a time can use it, from its front. */
UCLASS()
class HEYOTEBBS_API ABbsTerminal : public ABbsDevice
{
	GENERATED_BODY()

public:
	ABbsTerminal();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, ReplicatedUsing = OnRep_Form, Category = "HeyoteBBS")
	EBbsTerminalForm Form = EBbsTerminalForm::Pedestal;

	/** Server only, once the game has started. */
	UFUNCTION(BlueprintCallable, Category = "HeyoteBBS")
	void SetForm(EBbsTerminalForm NewForm);

	virtual bool CanUse(const APlayerController* Player) const override;
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UFUNCTION()
	void OnRep_Form();

	UPROPERTY()
	TObjectPtr<UStaticMesh> WallMesh;
	UPROPERTY()
	TObjectPtr<UStaticMesh> DesktopMesh;
	UPROPERTY()
	TObjectPtr<UStaticMesh> PedestalMesh;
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
	virtual bool CanSignal(const APlayerController* Player) const override;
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
