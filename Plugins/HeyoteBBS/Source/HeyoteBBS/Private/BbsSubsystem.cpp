// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsSubsystem.h"

#include "BbsIdentity.h"
#include "BbsPlayerComponent.h"
#include "BbsSettings.h"
#include "BbsStore.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "HeyoteBBSLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogHeyoteBBS);
IMPLEMENT_MODULE(FDefaultModuleImpl, HeyoteBBS);

static FAutoConsoleCommandWithWorldAndArgs GForgetPlayer(
	TEXT("Bbs.ForgetPlayer"), TEXT("Deletes a player, and everything they wrote or were sent, for good: Bbs.ForgetPlayer 12"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
		UBbsSubsystem* Bbs = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UBbsSubsystem>() : nullptr;
		const bool bDone = Bbs && Args.Num() == 1 && Bbs->ForgetPlayer(FCString::Atoi64(*Args[0].Replace(TEXT("#"), TEXT(""))));
		UE_LOG(LogHeyoteBBS, Display, TEXT("%s"), bDone ? TEXT("Player deleted.") : TEXT("No such player, or this isn't the server."));
	}));

static FAutoConsoleCommandWithWorldAndArgs GDeleteGroupBoard(
	TEXT("Bbs.DeleteGroupBoard"), TEXT("Deletes a group's board and all that is on it, for good: Bbs.DeleteGroupBoard 2"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
		UBbsSubsystem* Bbs = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UBbsSubsystem>() : nullptr;
		const bool bDone = Bbs && Args.Num() == 1 && Bbs->DeleteGroupBoard(FCString::Atoi64(*Args[0].Replace(TEXT("@"), TEXT(""))));
		UE_LOG(LogHeyoteBBS, Display, TEXT("%s"), bDone ? TEXT("Board deleted.") : TEXT("No such board, or this isn't the server."));
	}));

bool UBbsSubsystem::DeleteGroupBoard(int64 Number)
{
	FBbsStore* Db = GetStore();
	// Anyone connected to it is disconnected at their next key.
	return Db && Db->DeleteSystem(Number);
}

FBbsGroup UBbsSubsystem::FindGroup(const APlayerController* Player) const
{
	FBbsGroup Group;
	if (GetDefault<UBbsSettings>()->bGroupBoards && GetGroup.IsBound())
	{
		Group = GetGroup.Execute(Player);
		Group.Name = BbsIdentity::CleanName(Group.Name).Replace(TEXT("@"), TEXT(""));
		if (Group.Name.IsEmpty())
		{
			Group.Name = TEXT("group");
		}
	}
	return Group;
}

void UBbsSubsystem::Deinitialize()
{
	Store.Reset();
	Super::Deinitialize();
}

FBbsStore* UBbsSubsystem::GetStore()
{
	const UWorld* World = GetGameInstance()->GetWorld();
	if (Store || bOpenFailed || !World || World->GetNetMode() == NM_Client)
	{
		return Store.Get();
	}
	const UBbsSettings& Settings = *GetDefault<UBbsSettings>();
	FString Path;
	if (!FParse::Value(FCommandLine::Get(), TEXT("BbsDatabase="), Path))
	{
		Path = FPaths::ProjectSavedDir() / TEXT("HeyoteBBS") / FPaths::MakeValidFileName(Settings.DatabaseName) + TEXT(".sqlite");
	}
	TSharedPtr<FBbsStore> New = MakeShared<FBbsStore>();
	FString Error;
	if (!New->Open(FPaths::ConvertRelativePathToFull(Path), Settings.SystemName, Settings.Boards, Settings.MaxMessagesPerBoard, Settings.MaxMailPerPlayer, Error))
	{
		// Say so once, not every time a player tries.
		bOpenFailed = true;
		UE_LOG(LogHeyoteBBS, Error, TEXT("The board is closed: %s"), *Error);
		return nullptr;
	}
	Store = MoveTemp(New);
	UE_LOG(LogHeyoteBBS, Display, TEXT("The board is open: %s"), *Path);
	if (Settings.PlayerId == EBbsPlayerId::CharacterName)
	{
		UE_LOG(LogHeyoteBBS, Warning, TEXT("%s"), *Settings.PrivacyWarning);
	}
	return Store.Get();
}

bool UBbsSubsystem::Login(const APlayerController* Player, const FString& Proof, FLogin& Out, FString& OutError)
{
	FBbsStore* Db = GetStore();
	const APlayerState* State = Player ? Player->PlayerState : nullptr;
	if (!Db || !State)
	{
		OutError = TEXT("Out of order.");
		return false;
	}
	BbsIdentity::FClaims Claims;
	Claims.CharacterName = BbsIdentity::CleanName(GetCharacterName.IsBound() ? GetCharacterName.Execute(Player) : State->GetPlayerName());
	Claims.Proof = Proof;
	if (const FUniqueNetIdRepl& Id = State->GetUniqueId(); Id.IsValid())
	{
		Claims.OnlineIdType = Id.GetType();
		Claims.OnlineId = Id.ToString();
	}
	const UBbsSettings& Settings = *GetDefault<UBbsSettings>();
	const FString Identity = BbsIdentity::Resolve(Settings, Claims, OutError);
	if (Identity.IsEmpty())
	{
		return false;
	}
	Out.Name = Claims.CharacterName.IsEmpty() ? FString(TEXT("Player")) : Claims.CharacterName;
	Out.PlayerNumber = Db->Login(Identity, Out.Name);
	Out.bModerator = Settings.Moderators.Contains(Identity);
	if (Out.PlayerNumber == 0)
	{
		OutError = TEXT("Out of order.");
		return false;
	}
	UE_LOG(LogHeyoteBBS, Log, TEXT("%s #%lld logged in as %s"), *Out.Name, Out.PlayerNumber, *Identity);
	return true;
}

FString UBbsSubsystem::GetWriteRefusal(int64 PlayerNumber) const
{
	const double* Last = LastWritten.Find(PlayerNumber);
	const double Wait = Last ? *Last + GetDefault<UBbsSettings>()->SecondsBetweenMessages - FPlatformTime::Seconds() : 0.0;
	return Wait > 0.0 ? FString::Printf(TEXT("Please wait %d seconds before writing again."), FMath::CeilToInt32(Wait)) : FString();
}

void UBbsSubsystem::OnWritten(int64 FromNumber)
{
	LastWritten.Add(FromNumber, FPlatformTime::Seconds());
}

bool UBbsSubsystem::ForgetPlayer(int64 PlayerNumber)
{
	FBbsStore* Db = GetStore();
	if (!Db)
	{
		return false;
	}
	for (const TWeakObjectPtr<UBbsPlayerComponent>& Player : Players)
	{
		if (Player.IsValid() && Player->GetPlayerNumber() == PlayerNumber)
		{
			Player->CloseDevice();
		}
	}
	return Db->ForgetPlayer(PlayerNumber);
}
