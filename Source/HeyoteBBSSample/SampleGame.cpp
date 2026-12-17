// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "SampleGame.h"

#include "BbsDevice.h"
#include "BbsPlayerComponent.h"
#include "BbsSubsystem.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerState.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "UObject/ConstructorHelpers.h"
#include "UnrealClient.h"
#include "Misc/FileHelper.h"

DEFINE_LOG_CATEGORY_STATIC(LogBbsSample, Log, All);
IMPLEMENT_PRIMARY_GAME_MODULE(FDefaultGameModuleImpl, HeyoteBBSSample, "HeyoteBBSSample");

// ----------------------------------------------------------------------------------------- Game mode

ASampleGameMode::ASampleGameMode()
{
	DefaultPawnClass = ASampleCharacter::StaticClass();
	PlayerControllerClass = ASamplePlayerController::StaticClass();
	HUDClass = ASampleHUD::StaticClass();
}

void ASampleGameMode::BeginPlay()
{
	Super::BeginPlay();
	GetGameInstance()->GetSubsystem<UBbsSubsystem>()->GetReadOnlyReason.BindLambda([](const APlayerController* Player) {
		const ASamplePlayerController* Sample = Cast<ASamplePlayerController>(Player);
		return Sample && Sample->bGuest ? FString(TEXT("Guests can only read.")) : FString();
	});
	GetGameInstance()->GetSubsystem<UBbsSubsystem>()->GetGroup.BindLambda([](const APlayerController* Player) {
		FBbsGroup Group;
		if (const ASamplePlayerController* Sample = Cast<ASamplePlayerController>(Player))
		{
			Group.Id = Group.Name = Sample->Tribe;
			Group.bLeader = Sample->bLeadsTribe;
		}
		return Group;
	});
}

FString ASampleGameMode::InitNewPlayer(APlayerController* Player, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal)
{
	const FString Error = Super::InitNewPlayer(Player, UniqueId, Options, Portal);
	const auto IsTaken = [&](const FString& Name) {
		for (TActorIterator<APlayerState> It(GetWorld()); It; ++It)
		{
			if (*It != Player->PlayerState && It->GetPlayerName() == Name)
			{
				return true;
			}
		}
		return false;
	};
	// Not ?Name=. Without an online service, Unreal sets that to the name of the player's computer.
	FString Name = UGameplayStatics::ParseOption(Options, TEXT("Character")).Left(20);
	if (Name.IsEmpty())
	{
		static const TCHAR* Names[] = {TEXT("Alex"), TEXT("Blake"), TEXT("Casey"), TEXT("Drew"), TEXT("Ellis"), TEXT("Finley"), TEXT("Gray"), TEXT("Harper")};
		for (const TCHAR* Next : Names)
		{
			if (!IsTaken(Next))
			{
				Name = Next;
				break;
			}
		}
	}
	ChangeName(Player, Name, false);

	int32 Wolves = 0;
	int32 Foxes = 0;
	for (TActorIterator<ASamplePlayerController> It(GetWorld()); It; ++It)
	{
		Wolves += It->Tribe == TEXT("Wolves");
		Foxes += It->Tribe == TEXT("Foxes");
	}
	ASamplePlayerController* Sample = CastChecked<ASamplePlayerController>(Player);
	FString Tribe = UGameplayStatics::ParseOption(Options, TEXT("Tribe")).Left(20);
	if (Tribe.IsEmpty())
	{
		Tribe = Wolves <= Foxes ? TEXT("Wolves") : TEXT("Foxes");
	}
	bool bFirst = true;
	for (TActorIterator<ASamplePlayerController> It(GetWorld()); It; ++It)
	{
		bFirst &= It->Tribe != Tribe;
	}
	Sample->Tribe = Tribe;
	Sample->bLeadsTribe = bFirst;
	Sample->bGuest = UGameplayStatics::HasOption(Options, TEXT("Guest"));
	return Error;
}

// ----------------------------------------------------------------------------------------- Character

ASampleCharacter::ASampleCharacter()
{
	PrimaryActorTick.bCanEverTick = true;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(GetCapsuleComponent());
	Camera->SetRelativeLocation(FVector(0.f, 0.f, 64.f));
	Camera->bUsePawnControlRotation = true;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	const auto MakePart = [this](const TCHAR* Name, UStaticMesh* PartMesh, const FVector& Location, const FVector& Scale) {
		UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Part->SetupAttachment(GetCapsuleComponent());
		Part->SetStaticMesh(PartMesh);
		Part->SetRelativeLocation(Location);
		Part->SetRelativeScale3D(Scale);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetOwnerNoSee(true);
		return Part;
	};
	Torso = MakePart(TEXT("Torso"), Cylinder.Object, FVector(0.f, 0.f, -20.f), FVector(0.5f, 0.5f, 1.35f));
	Head = MakePart(TEXT("Head"), Sphere.Object, FVector(0.f, 0.f, 66.f), FVector(0.34f));

	NameTag = CreateDefaultSubobject<UTextRenderComponent>(TEXT("NameTag"));
	NameTag->SetupAttachment(GetCapsuleComponent());
	NameTag->SetRelativeLocation(FVector(0.f, 0.f, 105.f));
	NameTag->SetHorizontalAlignment(EHTA_Center);
	NameTag->SetWorldSize(20.f);
	NameTag->SetOwnerNoSee(true);
}

void ASampleCharacter::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (GetNetMode() == NM_DedicatedServer || !GetPlayerState())
	{
		return;
	}
	NameTag->SetText(FText::FromString(GetPlayerState()->GetPlayerName()));
	if (const APlayerController* Viewer = GetWorld()->GetFirstPlayerController(); Viewer && Viewer->PlayerCameraManager)
	{
		NameTag->SetWorldRotation((Viewer->PlayerCameraManager->GetCameraLocation() - NameTag->GetComponentLocation()).Rotation());
	}
}

// --------------------------------------------------------------------------------- Player controller

ASamplePlayerController::ASamplePlayerController()
{
	Bbs = CreateDefaultSubobject<UBbsPlayerComponent>(TEXT("Bbs"));
}

void ASamplePlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (!IsLocalController())
	{
		return;
	}
	Bbs->OnNotice.AddDynamic(this, &ASamplePlayerController::ShowNotice);
	Bbs->OnNewMessages.AddDynamic(this, &ASamplePlayerController::CountNew);
	SetInputMode(FInputModeGameOnly());
	FString Text;
	if (FParse::Value(FCommandLine::Get(), TEXT("BbsScript="), Text, false))
	{
		Text.ParseIntoArray(Script, TEXT(";"));
	}
}

void ASamplePlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	InputComponent->BindKey(EKeys::E, IE_Pressed, Bbs.Get(), &UBbsPlayerComponent::Use);
	InputComponent->BindKey(EKeys::T, IE_Pressed, Bbs.Get(), &UBbsPlayerComponent::UseTablet);
	InputComponent->BindKey(EKeys::G, IE_Pressed, Bbs.Get(), &UBbsPlayerComponent::DropTablet);
}

void ASamplePlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (APawn* Me = GetPawn(); Me && !Bbs->IsDeviceOpen())
	{
		const FRotator Yaw(0.f, GetControlRotation().Yaw, 0.f);
		const auto Axis = [this](const FKey& Plus, const FKey& Minus) { return float(IsInputKeyDown(Plus)) - float(IsInputKeyDown(Minus)); };
		Me->AddMovementInput(Yaw.Vector(), Axis(EKeys::W, EKeys::S));
		Me->AddMovementInput(FRotationMatrix(Yaw).GetUnitAxis(EAxis::Y), Axis(EKeys::D, EKeys::A));
		float MouseX = 0.f;
		float MouseY = 0.f;
		GetInputMouseDelta(MouseX, MouseY);
		FRotator Look = GetControlRotation();
		Look.Yaw += MouseX * 2.f;
		Look.Pitch = FMath::ClampAngle(Look.Pitch + MouseY * 2.f, -85.f, 85.f);
		SetControlRotation(Look);
	}
	if (Script.Num() > 0 && GetPawn())
	{
		// Not DeltaTime: faster than 2000 frames a second, the world's clock runs ahead of the real one.
		RunScript(FApp::GetDeltaTime());
	}
}

void ASamplePlayerController::ShowNotice(const FString& Text)
{
	UE_LOG(LogBbsSample, Display, TEXT("NOTICE %s"), *Text);
	Notice = Text;
	NoticeUntil = FPlatformTime::Seconds() + 5.0;
}

void ASamplePlayerController::CountNew(ABbsDevice* Device)
{
	Chimes += Device != nullptr;
	UE_LOG(LogBbsSample, Display, TEXT("NEW MESSAGES, heard from %s"), Device ? *Device->DeviceName : TEXT("nowhere"));
}

void ASamplePlayerController::ServerTestLog_Implementation(const FString& Line)
{
#if !UE_BUILD_SHIPPING
	GetGameInstance()->GetSubsystem<UBbsSubsystem>()->AddGroupLog(Tribe, Line, EBbsLogKind::FromText, FDateTime::UtcNow() - FTimespan::FromDays(1));
#endif
}

void ASamplePlayerController::RunScript(float DeltaTime)
{
	FString Step = Script[0];
	FString Argument;
	Script[0].Split(TEXT(" "), &Step, &Argument);
	StepTime += DeltaTime;
	bool bDone = true;
	if (Step == TEXT("wait"))
	{
		bDone = StepTime >= FCString::Atof(*Argument);
	}
	else if (Step == TEXT("walk") || Step == TEXT("behind"))
	{
		// To the front or the back of the device with this name, then look at it.
		bDone = false;
		const bool bBehind = Step == TEXT("behind");
		for (TActorIterator<ABbsDevice> It(GetWorld()); It; ++It)
		{
			if (It->DeviceName == Argument)
			{
				// A tablet that lies flat has no front to stand at.
				const bool bStands = It->GetActorForwardVector().Size2D() > 0.5f;
				const FVector Goal = It->GetScreenLocation() + It->GetActorForwardVector() * (!bStands ? 0.f : bBehind ? -130.f : 110.f);
				const FVector To = Goal - GetPawn()->GetActorLocation();
				FVector Eye;
				FRotator Look;
				GetPlayerViewPoint(Eye, Look);
				SetControlRotation((It->GetScreenLocation() - Eye).Rotation());
				bDone = To.Size2D() < (bStands ? 40.f : 150.f);
				if (!bDone)
				{
					// Steps aside when something is in the way: one way, then further the other way, and so on.
					if (StepTime > DetourUntil + 0.5f && GetPawn()->GetVelocity().Size2D() < 60.f)
					{
						++Detours;
						DetourUntil = StepTime + 0.5f * Detours;
					}
					const FVector Ahead = To.GetSafeNormal2D();
					const FVector Aside(-Ahead.Y, Ahead.X, 0.f);
					GetPawn()->AddMovementInput(StepTime < DetourUntil ? (Detours % 2 ? Aside : -Aside) : Ahead);
				}
			}
		}
	}
	else if (Step == TEXT("turn"))
	{
		SetControlRotation(FRotator(0.f, FCString::Atof(*Argument), 0.f));
	}
	else if (Step == TEXT("use"))
	{
		Bbs->Use();
	}
	else if (Step == TEXT("tablet"))
	{
		Bbs->UseTablet();
	}
	else if (Step == TEXT("drop"))
	{
		Bbs->DropTablet();
	}
	else if (Step == TEXT("type"))
	{
		for (const TCHAR C : Argument)
		{
			Bbs->TypeKey(static_cast<uint16>(C));
		}
	}
	else if (Step == TEXT("key"))
	{
		// The number after the 0xE0 in bbs::key: 1 is Enter, 3 is Escape, 13 is Send.
		Bbs->TypeKey(static_cast<uint16>(0xE000 + FCString::Atoi(*Argument)));
	}
	else if (Step == TEXT("paste"))
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Argument);
		Bbs->PasteText(Text);
	}
	else if (Step == TEXT("expect"))
	{
		bDone = Bbs->GetScreenText().Contains(Argument) || Notice.Contains(Argument);
		if (bDone)
		{
			UE_LOG(LogBbsSample, Display, TEXT("SCRIPT saw: %s"), *Argument);
		}
	}
	else if (Step == TEXT("log"))
	{
		ServerTestLog(Argument);
	}
	else if (Step == TEXT("light"))
	{
		// What a device's light says, such as "Dock terminal=NEW MAIL". Nothing after the = is off.
		FString Name;
		FString Says;
		Argument.Split(TEXT("="), &Name, &Says);
		bDone = false;
		for (TActorIterator<ABbsDevice> It(GetWorld()); It; ++It)
		{
			bDone |= It->DeviceName == Name && It->GetSignal() == Says;
		}
	}
	else if (Step == TEXT("chimes"))
	{
		bDone = Chimes == FCString::Atoi(*Argument);
	}
	else if (Step == TEXT("closed"))
	{
		bDone = !Bbs->IsDeviceOpen();
	}
	else if (Step == TEXT("screen"))
	{
		UE_LOG(LogBbsSample, Display, TEXT("SCRIPT screen:\n%s"), *Bbs->GetScreenText());
	}
	else if (Step == TEXT("shot"))
	{
		FScreenshotRequest::RequestScreenshot(Argument, true, false);
	}
	else if (Step == TEXT("quit"))
	{
		UE_LOG(LogBbsSample, Display, TEXT("SCRIPT finished"));
		ConsoleCommand(TEXT("quit"));
	}
	else
	{
		UE_LOG(LogBbsSample, Error, TEXT("SCRIPT FAILED: no step called \"%s\""), *Step);
	}
	if (!bDone && Step != TEXT("wait") && StepTime > 40.f)
	{
		UE_LOG(LogBbsSample, Error, TEXT("SCRIPT FAILED at \"%s\". Notice: %s. Screen:\n%s"), *Script[0], *Notice, *Bbs->GetScreenText());
		Script.Reset();
		ConsoleCommand(TEXT("quit"));
		return;
	}
	if (bDone)
	{
		Script.RemoveAt(0);
		StepTime = 0.f;
		DetourUntil = 0.f;
		Detours = 0;
	}
}

// ----------------------------------------------------------------------------------------------- HUD

void ASampleHUD::DrawHUD()
{
	Super::DrawHUD();
	const ASamplePlayerController* Player = Cast<ASamplePlayerController>(PlayerOwner);
	if (!Player || !Player->GetPawn() || Player->Bbs->IsDeviceOpen())
	{
		return;
	}
	const auto Center = [this](const FString& Text, float Y, const FLinearColor& Color) {
		float Width = 0.f;
		float Height = 0.f;
		UFont* Font = GEngine->GetMediumFont();
		GetTextSize(Text, Width, Height, Font, 1.4f);
		DrawText(Text, Color, (Canvas->SizeX - Width) / 2.f, Canvas->SizeY * Y, Font, 1.4f);
	};
	Center(TEXT("W A S D: Move   E: Use   T: Tablet   G: Drop it   Alt+F4: Quit"), 0.95f, FLinearColor(0.6f, 0.6f, 0.6f));
	DrawRect(FLinearColor::White, Canvas->SizeX / 2.f - 1.f, Canvas->SizeY / 2.f - 1.f, 3.f, 3.f);
	if (const ABbsDevice* Device = Player->Bbs->FindDevice())
	{
		Center(TEXT("[E] ") + Device->GetPrompt(Player), 0.58f, FLinearColor::White);
	}
	if (FPlatformTime::Seconds() < Player->NoticeUntil)
	{
		Center(Player->Notice, 0.2f, FLinearColor(1.f, 0.9f, 0.3f));
	}
	if (ABbsTablet::FindHeldBy(Player->GetPawn()))
	{
		Center(TEXT("[T] Use tablet   [G] Drop it"), 0.93f, FLinearColor::White);
	}
}
