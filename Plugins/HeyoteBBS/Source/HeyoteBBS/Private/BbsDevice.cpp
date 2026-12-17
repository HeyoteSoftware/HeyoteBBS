// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsDevice.h"

#include "BbsPlayerComponent.h"
#include "BbsSettings.h"
#include "BbsStore.h"
#include "BbsSubsystem.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "Core/BbsCore.h"
#include "Core/BbsText.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "SBbsScreen.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

ABbsDevice::ABbsDevice()
{
	bReplicates = true;
	Body = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Body"));
	RootComponent = Body;
	Screen = CreateDefaultSubobject<UWidgetComponent>(TEXT("Screen"));
	Screen->SetupAttachment(Body);
	Screen->SetUsingAbsoluteScale(true);
	Screen->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Screen->SetTwoSided(false);
	Plate = CreateDefaultSubobject<UWidgetComponent>(TEXT("Plate"));
	Plate->SetupAttachment(Body);
	Plate->SetUsingAbsoluteScale(true);
	Plate->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Plate->SetTwoSided(false);
	Lamp = CreateDefaultSubobject<UPointLightComponent>(TEXT("Lamp"));
	Lamp->SetupAttachment(Body);
	Lamp->SetMobility(EComponentMobility::Movable);
	Lamp->SetCastShadows(false);
	Lamp->SetIntensityUnits(ELightUnits::Candelas);
	Lamp->SetIntensity(4.f);
	Lamp->SetAttenuationRadius(250.f);
	Lamp->SetVisibility(false);
}

void ABbsDevice::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABbsDevice, bInUse);
	DOREPLIFETIME(ABbsDevice, Sign);
}

void ABbsDevice::BeginPlay()
{
	Super::BeginPlay();
	if (HasAuthority())
	{
		UpdateSign();
		GetWorldTimerManager().SetTimer(SignTimer, this, &ABbsDevice::UpdateSign, 1.f, true);
	}
	if (GetNetMode() != NM_DedicatedServer && FSlateApplication::IsInitialized())
	{
		Idle = MakeShared<FBbsScreenModel>();
		DrawIdle();
		IdleWidget = SNew(SBbsScreen).Model(Idle).FontSize(20.f);
		Screen->SetSlateWidget(IdleWidget);
		PlateText = MakeShared<FBbsScreenModel>();
		OnRep_Sign();
		GetWorldTimerManager().SetTimer(SignalTimer, this, &ABbsDevice::UpdateSignal, 0.5f, true);
	}
}

void ABbsDevice::UpdateSign()
{
	FBbsSign New;
	New.Name = GetDefault<UBbsSettings>()->SystemName;
	{
		UBbsSubsystem* Bbs = GetGameInstance() ? GetGameInstance()->GetSubsystem<UBbsSubsystem>() : nullptr;
		FBbsStore* Store = Bbs ? Bbs->GetStore() : nullptr;
		if (Store && SignVersion == Store->GetSystemsVersion() && SignGroup == GroupId)
		{
			return;
		}
		if (Store)
		{
			SignVersion = Store->GetSystemsVersion();
			SignGroup = GroupId;
			auto S = GroupId.IsEmpty() ? std::nullopt : Store->SystemOfGroup(TCHAR_TO_UTF8(*GroupId));
			S = S ? S : Store->GetSystem(bbs::kMainSystem);
			if (S)
			{
				New.Name = S->Id == bbs::kMainSystem ? New.Name : FString(UTF8_TO_TCHAR(S->Name.c_str()));
				New.Color = static_cast<uint8>(S->Color);
				New.Color2 = S->Color2 < 0 ? 255 : static_cast<uint8>(S->Color2);
				New.Idle = UTF8_TO_TCHAR(S->Idle.c_str());
			}
		}
	}
	if (!(New == Sign))
	{
		Sign = New;
		ForceNetUpdate();
		OnRep_Sign();
	}
}

FLinearColor ABbsDevice::GetGlowColor() const
{
	const bbs::Glow& G = bbs::GetGlow(Sign.Color);
	return FLinearColor(G.R, G.G, G.B);
}

bool ABbsDevice::GetTrimColor(FLinearColor& Color) const
{
	const bool bHas = Sign.Color2 < bbs::kGlowCount;
	const bbs::Glow& G = bbs::GetGlow(Sign.Color2);
	Color = bHas ? FLinearColor(G.R, G.G, G.B) : FLinearColor::Black;
	return bHas;
}

void ABbsDevice::PaintBody()
{
	for (const int32 Slot : Painted)
	{
		// The model may be another now, with its parts in another order.
		Body->SetMaterial(Slot, nullptr);
	}
	Painted.Reset();
	const auto Paint = [this](const TCHAR* Part, const FLinearColor& Color, bool bMetal) {
		const int32 Slot = Body->GetMaterialIndex(Part);
		if (UMaterialInstanceDynamic* Material = Slot == INDEX_NONE ? nullptr : Body->CreateDynamicMaterialInstance(Slot))
		{
			Material->SetVectorParameterValue(TEXT("Color"), Color);
			if (bMetal)
			{
				// Paint, not bare metal, or dark surroundings would hide the color.
				Material->SetScalarParameterValue(TEXT("Metallic"), 0.35f);
			}
			Painted.Add(Slot);
		}
	};
	Paint(TEXT("Glow"), GetGlowColor(), false);
	if (FLinearColor Trim; GetTrimColor(Trim))
	{
		Paint(TEXT("Accent"), Trim * 0.7f, true);
	}
}

void ABbsDevice::UpdateSignal()
{
	FString New;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It && New.IsEmpty(); ++It)
	{
		const APlayerController* Player = It->Get();
		const UBbsPlayerComponent* Component = Player && Player->IsLocalController() ? Player->FindComponentByClass<UBbsPlayerComponent>() : nullptr;
		New = Component ? Component->GetNewsFor(this) : FString();
	}
	const bool bChanged = New != Signal;
	Signal = New;
	if (bChanged)
	{
		DrawIdle();
	}
	if (Signal.IsEmpty() && !bChanged)
	{
		return;
	}
	bLit = !Signal.IsEmpty() && !bLit;
	if (Signal.IsEmpty())
	{
		// As bright as it was.
		PaintBody();
	}
	else if (UMaterialInstanceDynamic* Glow = Cast<UMaterialInstanceDynamic>(Body->GetMaterial(Body->GetMaterialIndex(TEXT("Glow")))))
	{
		Glow->SetScalarParameterValue(TEXT("Glow"), bLit ? 8.f : 0.2f);
	}
	const USceneComponent* By = Plate->IsVisible() ? Plate.Get() : Screen.Get();
	Lamp->SetWorldLocation(By->GetComponentLocation() + By->GetForwardVector() * 12.f);
	Lamp->SetLightColor(GetGlowColor());
	Lamp->SetVisibility(bLit);
}

void ABbsDevice::OnRep_Sign()
{
	DrawIdle();
	if (!PlateText)
	{
		return;
	}
	PaintBody();
	// Short names are larger, up to a point.
	const FString Text = Sign.Name.Left(24).ToUpper();
	PlateText->Reset(FMath::Max(12, Text.Len() + 2), 1);
	PlateText->Put((PlateText->Columns - Text.Len()) / 2, 0, Text, bbs::GetGlow(Sign.Color).Text);
	const TSharedRef<SBbsScreen> Widget = SNew(SBbsScreen).Model(PlateText).FontSize(32.f);
	Plate->SetDrawSize(Widget->ComputeDesiredSize(1.f));
	Plate->SetSlateWidget(Widget);
	FitScreen();
}

void ABbsDevice::FitScreen()
{
	const FVector2D Size = Screen->GetDrawSize();
	if (Idle && Size.X > 0.f && Size.Y > 0.f)
	{
		Screen->SetRelativeScale3D(FVector(FMath::Min(ScreenSize.X / Size.X, ScreenSize.Y / Size.Y)));
	}
	const FVector2D Text = Plate->GetDrawSize();
	const bool bPlate = PlateText && PlateSize.X > 0.f && PlateSize.Y > 0.f && Text.X > 0.f && Text.Y > 0.f;
	Plate->SetVisibility(bPlate);
	if (bPlate)
	{
		Plate->SetRelativeScale3D(FVector(FMath::Min(PlateSize.X / Text.X, PlateSize.Y / Text.Y)));
	}
}

FVector ABbsDevice::GetScreenLocation() const
{
	return Screen->GetComponentLocation();
}

void ABbsDevice::DrawIdle()
{
	if (!Idle)
	{
		return;
	}
	if (!Sign.Idle.IsEmpty())
	{
		const bbs::Screen Own = bbs::DrawIdle(TCHAR_TO_UTF8(*Sign.Idle), TCHAR_TO_UTF8(*DeviceName), bInUse, TCHAR_TO_UTF8(*Signal));
		Idle->Reset(Own.Columns(), Own.Rows());
		for (int32 i = 0; i < Idle->Chars.Num(); ++i)
		{
			const bbs::Cell& Cell = Own.At(i % Own.Columns(), i / Own.Columns());
			Idle->Chars[i] = static_cast<TCHAR>(Cell.Ch);
			Idle->Attrs[i] = Cell.Attr;
		}
		FitIdle();
		return;
	}
	Idle->Reset(IdleColumns, IdleRows);
	const auto Center = [this](int32 Y, const FString& Text, uint8 Attr) { Idle->Put(FMath::Max(0, (IdleColumns - Text.Len()) / 2), Y, Text.Left(IdleColumns), Attr); };
	Center(IdleRows / 2 - 2, Sign.Name, Sign.Color == 0 ? 15 : bbs::GetGlow(Sign.Color).Text);
	Center(IdleRows / 2 - 1, DeviceName, Sign.Color2 < bbs::kGlowCount ? bbs::GetGlow(Sign.Color2).Text : 8);
	Center(IdleRows / 2 + 1, bInUse ? FString(TEXT("IN USE")) : Signal.IsEmpty() ? FString(TEXT("READY")) : Signal, bInUse ? 14 : Signal.IsEmpty() ? 10 : 15);
	FitIdle();
}

void ABbsDevice::FitIdle()
{
	if (IdleWidget)
	{
		// Not its cached size, as the text may have another number of columns now.
		Screen->SetDrawSize(StaticCastSharedPtr<SBbsScreen>(IdleWidget)->ComputeDesiredSize(1.f));
		FitScreen();
	}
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
	return Pawn && FVector::DistSquared(Pawn->GetActorLocation(), GetScreenLocation()) <= FMath::Square(Reach);
}

bool ABbsDevice::CanUse(const APlayerController* Player) const
{
	return IsInReach(Player);
}

FString ABbsDevice::GetPrompt(const APlayerController* Player) const
{
	return !CanUse(Player) ? FString() : bInUse ? TEXT("In use") : TEXT("Log on to ") + Sign.Name;
}

ABbsTerminal::ABbsTerminal()
{
	DeviceName = TEXT("Terminal");
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Wall(TEXT("/HeyoteBBS/Frames/SM_Terminal_Wall.SM_Terminal_Wall"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Desktop(TEXT("/HeyoteBBS/Frames/SM_Terminal_Desktop.SM_Terminal_Desktop"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Pedestal(TEXT("/HeyoteBBS/Frames/SM_Terminal_Pedestal.SM_Terminal_Pedestal"));
	WallMesh = Wall.Object;
	DesktopMesh = Desktop.Object;
	PedestalMesh = Pedestal.Object;
	OnRep_Form();
}

void ABbsTerminal::OnRep_Form()
{
	// Where each model's screen is, as Art/make_frames.py prints it.
	const auto Set = [this](UStaticMesh* Mesh, const FVector& Place, float Tilt, const FVector2D& Size, const FVector& SignPlace, const FVector2D& SignSize) {
		Body->SetStaticMesh(Mesh);
		Screen->SetRelativeLocationAndRotation(Place, FRotator(Tilt, 0.f, 0.f));
		// Less the strip of light around it.
		ScreenSize = Size - FVector2D(2.f, 2.f);
		Plate->SetRelativeLocationAndRotation(SignPlace, FRotator(Tilt, 0.f, 0.f));
		PlateSize = SignSize;
	};
	switch (Form)
	{
	case EBbsTerminalForm::WallMount: Set(WallMesh, FVector(11.55f, 0.f, 0.f), 0.f, FVector2D(64.f, 43.f), FVector(16.40f, 0.f, 30.10f), FVector2D(41.0f, 5.6f)); break;
	case EBbsTerminalForm::Desktop: Set(DesktopMesh, FVector(-2.10f, 0.f, 37.47f), 12.f, FVector2D(52.f, 35.f), FVector(-2.47f, 0.f, 62.54f), FVector2D(33.0f, 5.6f)); break;
	case EBbsTerminalForm::Pedestal: Set(PedestalMesh, FVector(2.44f, 0.f, 121.87f), 24.f, FVector2D(56.f, 37.f), FVector(-3.74f, 0.f, 147.68f), FVector2D(36.0f, 5.6f)); break;
	default: break;
	}
	FitScreen();
	if (HasActorBegunPlay() && GetNetMode() != NM_DedicatedServer)
	{
		PaintBody();
	}
}

void ABbsTerminal::SetForm(EBbsTerminalForm NewForm)
{
	if (HasAuthority())
	{
		Form = NewForm;
		OnRep_Form();
		ForceNetUpdate();
	}
}

void ABbsTerminal::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);
	OnRep_Form();
}

bool ABbsTerminal::CanUse(const APlayerController* Player) const
{
	// Not from behind, such as through the window that it is on.
	return Super::CanUse(Player) && FVector::DotProduct(Player->GetPawn()->GetActorLocation() - GetScreenLocation(), GetActorForwardVector()) > 0.f;
}

void ABbsTerminal::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABbsTerminal, Form);
}

ABbsTablet::ABbsTablet()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.25f;
	SetReplicatingMovement(true);
	DeviceName = TEXT("Tablet");
	Columns = 44;
	Rows = 20;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/HeyoteBBS/Frames/SM_Tablet.SM_Tablet"));
	Body->SetStaticMesh(Mesh.Object);
	Body->SetMobility(EComponentMobility::Movable);
	Body->SetCollisionProfileName(TEXT("OverlapAll"));
	Screen->SetRelativeLocation(FVector(0.55f, 0.f, 0.f));
	ScreenSize = FVector2D(24.f, 16.6f);
	Plate->SetRelativeLocation(FVector(1.30f, 0.f, 10.05f));
	PlateSize = FVector2D(13.0f, 1.6f);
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

bool ABbsTablet::CanSignal(const APlayerController* Player) const
{
	return CanUse(Player);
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
