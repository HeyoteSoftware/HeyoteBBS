// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsDevice.h"

#include "BbsSettings.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"
#include "SBbsScreen.h"
#include "UObject/ConstructorHelpers.h"

ABbsDevice::ABbsDevice()
{
	bReplicates = true;
	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	RootComponent = Body;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	Body->SetStaticMesh(Cube.Object);
	Screen = CreateDefaultSubobject<UWidgetComponent>(TEXT("Screen"));
	Screen->SetupAttachment(Body);
	Screen->SetUsingAbsoluteScale(true);
	Screen->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Screen->SetTwoSided(false);
}

void ABbsDevice::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABbsDevice, bInUse);
}

void ABbsDevice::BeginPlay()
{
	Super::BeginPlay();
	if (GetNetMode() != NM_DedicatedServer && FSlateApplication::IsInitialized())
	{
		Idle = MakeShared<FBbsScreenModel>();
		DrawIdle();
		const TSharedRef<SBbsScreen> Widget = SNew(SBbsScreen).Model(Idle).FontSize(20.f);
		Screen->SetDrawSize(Widget->ComputeDesiredSize(1.f));
		Screen->SetSlateWidget(Widget);
	}
}

void ABbsDevice::DrawIdle()
{
	if (!Idle)
	{
		return;
	}
	Idle->Reset(IdleColumns, IdleRows);
	const auto Center = [this](int32 Y, const FString& Text, uint8 Attr) { Idle->Put((IdleColumns - Text.Len()) / 2, Y, Text.Left(IdleColumns), Attr); };
	Center(IdleRows / 2 - 2, GetDefault<UBbsSettings>()->SystemName, 15);
	Center(IdleRows / 2 - 1, DeviceName, 8);
	Center(IdleRows / 2 + 1, bInUse ? TEXT("IN USE") : TEXT("READY"), bInUse ? 14 : 10);
}

void ABbsDevice::SetInUse(bool bNow)
{
	bInUse = bNow;
	ForceNetUpdate();
	OnRep_InUse();
}

void ABbsDevice::OnRep_InUse()
{
	DrawIdle();
}

bool ABbsDevice::IsInReach(const APlayerController* Player) const
{
	const APawn* Pawn = Player ? Player->GetPawn() : nullptr;
	return Pawn && FVector::DistSquared(Pawn->GetActorLocation(), GetActorLocation()) <= FMath::Square(Reach);
}

bool ABbsDevice::CanUse(const APlayerController* Player) const
{
	return IsInReach(Player);
}

FString ABbsDevice::GetPrompt(const APlayerController* Player) const
{
	return !CanUse(Player) ? FString() : bInUse ? TEXT("In use") : TEXT("Log on");
}

ABbsTerminal::ABbsTerminal()
{
	DeviceName = TEXT("Terminal");
	Body->SetRelativeScale3D(FVector(0.6f, 1.1f, 1.7f));
	// Just in front of the body's +X side, in the cube's own 100 cm units.
	Screen->SetRelativeLocation(FVector(51.f, 0.f, 18.f));
	Screen->SetRelativeScale3D(FVector(0.17f));
}

ABbsTablet::ABbsTablet()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.25f;
	SetReplicatingMovement(true);
	DeviceName = TEXT("Tablet");
	Columns = 44;
	Rows = 20;
	Body->SetRelativeScale3D(FVector(0.015f, 0.34f, 0.24f));
	Body->SetMobility(EComponentMobility::Movable);
	Body->SetCollisionProfileName(TEXT("OverlapAll"));
	Screen->SetRelativeLocation(FVector(60.f, 0.f, 0.f));
	Screen->SetRelativeScale3D(FVector(0.055f));
}

void ABbsTablet::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABbsTablet, Holder);
}

ABbsTablet* ABbsTablet::FindHeldBy(const APawn* Pawn)
{
	if (Pawn)
	{
		for (TActorIterator<ABbsTablet> It(Pawn->GetWorld()); It; ++It)
		{
			if (It->Holder == Pawn)
			{
				return *It;
			}
		}
	}
	return nullptr;
}

bool ABbsTablet::CanUse(const APlayerController* Player) const
{
	return Player && Player->GetPawn() && Holder == Player->GetPawn();
}

FString ABbsTablet::GetPrompt(const APlayerController* Player) const
{
	return !Holder && IsInReach(Player) && !FindHeldBy(Player->GetPawn()) ? TEXT("Pick up tablet") : FString();
}

bool ABbsTablet::PickUp(APlayerController* Player)
{
	if (!HasAuthority() || Holder || !IsInReach(Player) || FindHeldBy(Player->GetPawn()))
	{
		return false;
	}
	Holder = Player->GetPawn();
	bHeld = true;
	AttachToActor(Holder, FAttachmentTransformRules(EAttachmentRule::SnapToTarget, EAttachmentRule::SnapToTarget, EAttachmentRule::KeepWorld, false));
	SetActorRelativeLocation(HeldTransform.GetLocation());
	SetActorRelativeRotation(HeldTransform.GetRotation());
	ForceNetUpdate();
	return true;
}

void ABbsTablet::Drop()
{
	if (!HasAuthority() || !bHeld)
	{
		return;
	}
	DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
	FCollisionQueryParams Params;
	Params.AddIgnoredActor(this);
	if (Holder)
	{
		Params.AddIgnoredActor(Holder);
	}
	const FVector From = GetActorLocation();
	FHitResult Hit;
	if (GetWorld()->LineTraceSingleByChannel(Hit, From, From - FVector(0.f, 0.f, 10000.f), ECC_Visibility, Params))
	{
		// Flat on the floor, with the screen up.
		SetActorLocationAndRotation(Hit.ImpactPoint + FVector(0.f, 0.f, 2.f), FRotator(90.f, GetActorRotation().Yaw, 0.f));
	}
	Holder = nullptr;
	bHeld = false;
	ForceNetUpdate();
}

void ABbsTablet::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (HasAuthority() && bHeld && !IsValid(Holder))
	{
		// They died or left the game.
		Holder = nullptr;
		Drop();
	}
}
