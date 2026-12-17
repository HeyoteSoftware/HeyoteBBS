// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsSubsystem.h"

#include "BbsBackup.h"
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
#include "TimerManager.h"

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

static FAutoConsoleCommandWithWorldAndArgs GSetLevel(
	TEXT("Bbs.SetLevel"), TEXT("Makes a player part of the server's staff, or not: Bbs.SetLevel 12 sysop, moderator or player"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
		UBbsSubsystem* Bbs = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UBbsSubsystem>() : nullptr;
		static const TCHAR* Names[] = {TEXT("player"), TEXT("moderator"), TEXT("sysop")};
		int32 Level = INDEX_NONE;
		for (int32 i = 0; Args.Num() == 2 && i < 3; ++i)
		{
			Level = Args[1] == Names[i] ? i : Level;
		}
		const bool bDone = Bbs && Level != INDEX_NONE && Bbs->SetLevel(FCString::Atoi64(*Args[0].Replace(TEXT("#"), TEXT(""))), Level);
		UE_LOG(LogHeyoteBBS, Display, TEXT("%s"), bDone ? TEXT("Level changed.") : TEXT("Use a player's number, and sysop, moderator or player, on the server."));
	}));

static FAutoConsoleCommandWithWorldAndArgs GBackup(
	TEXT("Bbs.Backup"), TEXT("Copies the board's database to the Backups folder beside it"),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World) {
		UBbsSubsystem* Bbs = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UBbsSubsystem>() : nullptr;
		if (!Bbs || !Bbs->Backup())
		{
			UE_LOG(LogHeyoteBBS, Display, TEXT("No backup was made. Is this the server?"));
		}
	}));

static FAutoConsoleCommandWithWorldAndArgs GRestore(
	TEXT("Bbs.Restore"), TEXT("Goes back to a backup of the board: Bbs.Restore <file name>. Without a name, it lists them."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World) {
		UBbsSubsystem* Bbs = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UBbsSubsystem>() : nullptr;
		FString Error = TEXT("This isn't the server.");
		const bool bDone = Bbs && Bbs->RestoreBackup(Args.Num() == 1 ? Args[0] : FString(), Error);
		UE_LOG(LogHeyoteBBS, Display, TEXT("%s"), bDone ? TEXT("Restored.") : *Error);
	}));

FString UBbsSubsystem::GetDatabasePath() const
{
	FString Path;
	if (!FParse::Value(FCommandLine::Get(), TEXT("BbsDatabase="), Path))
	{
		Path = FPaths::ProjectSavedDir() / TEXT("HeyoteBBS") / FPaths::MakeValidFileName(GetDefault<UBbsSettings>()->DatabaseName) + TEXT(".sqlite");
	}
	return FPaths::ConvertRelativePathToFull(Path);
}

bool UBbsSubsystem::Backup()
{
	FBbsStore* Db = GetStore();
	return Db && !BbsBackup::Make(*Db, GetDatabasePath(), TEXT("manual"), 3).IsEmpty();
}

FString UBbsSubsystem::GetLastBackup() const
{
	const TOptional<FDateTime> Last = BbsBackup::Newest(GetDatabasePath());
	return Last ? Last->ToString(TEXT("%Y-%m-%d %H:%M")) : FString(TEXT("never"));
}

bool UBbsSubsystem::AddGroupLog(const FString& GroupId, const FString& Line, EBbsLogKind Kind, const FDateTime& When)
{
	const UBbsSettings& Settings = *GetDefault<UBbsSettings>();
	FBbsStore* Db = Settings.bGroupBoards && Settings.bGroupLogReports ? GetStore() : nullptr;
	if (!Db)
	{
		return false;
	}
	bbs::GroupLine Read = bbs::ReadLogLine(TCHAR_TO_UTF8(*Line));
	if (FilterText.IsBound())
	{
		// Players name what dies.
		Read.Text = TCHAR_TO_UTF8(*FilterText.Execute(UTF8_TO_TCHAR(Read.Text.c_str())));
	}
	switch (Kind)
	{
	case EBbsLogKind::Death: Read.Kind = bbs::LogKind::Death; break;
	case EBbsLogKind::Destroyed: Read.Kind = bbs::LogKind::Destroyed; break;
	case EBbsLogKind::Tamed: Read.Kind = bbs::LogKind::Tame; break;
	case EBbsLogKind::Other: Read.Kind = bbs::LogKind::Other; break;
	default: break;
	}
	return Db->AddLog(GroupId, Read, (When.GetTicks() == 0 ? FDateTime::UtcNow() : When).ToUnixTimestamp());
}

void UBbsSubsystem::DoDailyWork()
{
	if (const UBbsSettings& Settings = *GetDefault<UBbsSettings>(); Store && Settings.bGroupBoards && Settings.bGroupLogReports)
	{
		if (const int32 Posts = Store->WriteLogReports(FDateTime::UtcNow().ToUnixTimestamp() / 86400, Settings.MaxMessageLength); Posts > 0)
		{
			UE_LOG(LogHeyoteBBS, Display, TEXT("Posted %d reports about what happened to groups"), Posts);
		}
	}
	const int32 Keep = GetDefault<UBbsSettings>()->BackupsToKeep;
	if (Store && Keep > 0 && BbsBackup::IsDue(GetDatabasePath()) && BbsBackup::Make(*Store, GetDatabasePath(), TEXT("daily"), Keep, Restoring).IsEmpty())
	{
		// Nothing is deleted without a backup. It tries again later.
		return;
	}
	if (Store)
	{
		// After the backup, so that they are in it.
		Store->DeleteOldSystems();
	}
}

bool UBbsSubsystem::RestoreBackup(const FString& Name, FString& OutError)
{
	const UWorld* World = GetGameInstance()->GetWorld();
	if (!World || World->GetNetMode() == NM_Client)
	{
		OutError = TEXT("This isn't the server.");
		return false;
	}
	const FString Path = GetDatabasePath();
	const TArray<FString> Names = BbsBackup::List(Path);
	if (!Names.Contains(Name))
	{
		OutError = Names.IsEmpty() ? FString(TEXT("There are no backups.")) : TEXT("Type Bbs.Restore and one of these: ") + FString::Join(Names, TEXT(", "));
		return false;
	}
	TGuardValue<FString> Guard(Restoring, Name);
	// Perhaps nobody has opened it yet, or it only failed for a while.
	bOpenFailed = false;
	GetStore();
	if (Store ? BbsBackup::Make(*Store, Path, TEXT("restore"), 3, Name).IsEmpty() : !BbsBackup::KeepUnopened(Path, Name))
	{
		OutError = TEXT("Unable to back up what is there now, so nothing was changed.");
		return false;
	}
	for (const TWeakObjectPtr<UBbsPlayerComponent>& Player : Players)
	{
		if (Player.IsValid())
		{
			Player->CloseDevice();
		}
	}
	// Devices ask for it again, which opens whatever is there by then.
	Store.Reset();
	bOpenFailed = false;
	const bool bOk = BbsBackup::Restore(Path, Name, OutError);
	if (!GetStore())
	{
		OutError = TEXT("The board is closed. See the server's log.");
		return false;
	}
	if (bOk)
	{
		Store->AddLog("Server console", "restored the backup " + std::string(TCHAR_TO_UTF8(*Name)));
	}
	return bOk;
}

bool UBbsSubsystem::SetLevel(int64 PlayerNumber, int32 Level)
{
	FBbsStore* Db = GetStore();
	if (!Db || !Db->SetLevel(PlayerNumber, Level))
	{
		return false;
	}
	Db->AddLog("Server console", "set the level of #" + std::to_string(PlayerNumber) + " to " + std::to_string(Level));
	return true;
}

FString UBbsSubsystem::GetBanNotice(int64 PlayerNumber)
{
	FBbsStore* Db = GetStore();
	const int64 Until = Db ? Db->GetStanding(PlayerNumber).BannedUntil : 0;
	if (Until == 0)
	{
		return FString();
	}
	return Until >= bbs::kForever ? FString(TEXT("You are banned from the board."))
								  : TEXT("You are banned from the board until ") + FDateTime::FromUnixTimestamp(Until).ToString(TEXT("%Y-%m-%d %H:%M")) + TEXT(" UTC.");
}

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
	const FString Path = GetDatabasePath();
	TSharedPtr<FBbsStore> New = MakeShared<FBbsStore>();
	FString Error;
	const FBbsLimits Limits{Settings.MaxMessagesPerBoard, Settings.MaxMailPerPlayer, Settings.MaxMessagesPerGroup, Settings.MaxMessagesOnServer, Settings.MaxVisitorShare, Settings.MaxReportsPerHour, Settings.MaxOffersPerPlayer, Settings.OfferDays, Settings.PollDays, Settings.MaxEventsPerCalendar, Settings.AnnouncementDays};
	if (!New->Open(Path, Settings.SystemName, Settings.Boards, Limits, Error))
	{
		// Say so once, not every time a player tries.
		bOpenFailed = true;
		UE_LOG(LogHeyoteBBS, Error, TEXT("The board is closed: %s"), *Error);
		return nullptr;
	}
	Store = MoveTemp(New);
	UE_LOG(LogHeyoteBBS, Display, TEXT("The board is open: %s"), *Path);
	const FString LimitsFile = UBbsSettings::GetLimitsFile();
	if (const int32 Added = Settings.WriteMissingLimits(LimitsFile); Added != 0)
	{
		UE_LOG(LogHeyoteBBS, Display, TEXT("%s: %s"), Added > 0 ? TEXT("Added the limits that were missing") : TEXT("Unable to add the missing limits"), *FPaths::ConvertRelativePathToFull(LimitsFile));
	}
	DoDailyWork();
	GetGameInstance()->GetTimerManager().SetTimer(DailyTimer, this, &UBbsSubsystem::DoDailyWork, 600.f, true);
	if (Settings.PlayerId == EBbsPlayerId::CharacterName)
	{
		UE_LOG(LogHeyoteBBS, Warning, TEXT("%s"), *Settings.PrivacyWarning);
	}
	return Store.Get();
}

FString UBbsSubsystem::GetIdentity(const APlayerController* Player, const FString& Proof, FString& OutName, FString& OutError) const
{
	const APlayerState* State = Player ? Player->PlayerState : nullptr;
	if (!State)
	{
		OutError = TEXT("Out of order.");
		return FString();
	}
	BbsIdentity::FClaims Claims;
	Claims.CharacterName = BbsIdentity::CleanName(GetCharacterName.IsBound() ? GetCharacterName.Execute(Player) : State->GetPlayerName());
	Claims.Proof = Proof;
	if (const FUniqueNetIdRepl& Id = State->GetUniqueId(); Id.IsValid())
	{
		Claims.OnlineIdType = Id.GetType();
		Claims.OnlineId = Id.ToString();
	}
	OutName = Claims.CharacterName.IsEmpty() ? FString(TEXT("Player")) : Claims.CharacterName;
	return BbsIdentity::Resolve(*GetDefault<UBbsSettings>(), Claims, OutError);
}

int64 UBbsSubsystem::FindPlayer(const APlayerController* Player, const FString& Proof, bool* bOutNewcomer)
{
	FBbsStore* Db = GetStore();
	FString Name;
	FString Error;
	const FString Identity = Db ? GetIdentity(Player, Proof, Name, Error) : FString();
	const int64 Number = Identity.IsEmpty() ? 0 : Db->FindPlayer(Identity);
	if (bOutNewcomer)
	{
		// It is clear who they are, but they never logged on.
		*bOutNewcomer = Number == 0 && !Identity.IsEmpty();
	}
	return Number;
}

bool UBbsSubsystem::Login(const APlayerController* Player, const FString& Proof, FLogin& Out, FString& OutError)
{
	FBbsStore* Db = GetStore();
	if (!Db)
	{
		OutError = TEXT("Out of order.");
		return false;
	}
	const UBbsSettings& Settings = *GetDefault<UBbsSettings>();
	const FString Identity = GetIdentity(Player, Proof, Out.Name, OutError);
	if (Identity.IsEmpty())
	{
		return false;
	}
	// Whoever hosts the game on their own computer runs the board too. Only they are local to the server.
	const bool bSysop = Player->IsLocalController() || Settings.Sysops.Contains(Identity);
	Out.PlayerNumber = Db->Login(Identity, Out.Name, bSysop ? bbs::level::Sysop : Settings.Moderators.Contains(Identity) ? bbs::level::Moderator : bbs::level::Player);
	if (Out.PlayerNumber == 0)
	{
		OutError = TEXT("Out of order.");
		return false;
	}
	OutError = GetBanNotice(Out.PlayerNumber);
	if (!OutError.IsEmpty())
	{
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
