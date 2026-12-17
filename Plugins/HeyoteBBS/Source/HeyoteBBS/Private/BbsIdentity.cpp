// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsIdentity.h"

#include "HeyoteBBSLog.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

UBbsSettings::UBbsSettings()
{
	PrivacyWarning = TEXT("PRIVACY WARNING: use this for testing only. Nothing proves who a player is. Anyone who joins with "
						  "another player's name can read that player's private mail, and write as them.");
}

void UBbsSettings::PostInitProperties()
{
	Super::PostInitProperties();
	ClampLimits();
}

void UBbsSettings::PostReloadConfig(FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);
	ClampLimits();
}

void UBbsSettings::ClampLimits()
{
	// The same as in the meta of each, which a packaged game doesn't have.
	const auto AtLeast = [](int32& Value, int32 Least, int32 Most = MAX_int32) { Value = FMath::Clamp(Value, Least, Most); };
	AtLeast(MaxBoardsPerGroup, 1, 50);
	AtLeast(MaxMessagesPerGroup, 0);
	AtLeast(MaxVisitorShare, 0, 100);
	AtLeast(MaxGroupPostsPerHour, 0);
	AtLeast(MaxSubjectLength, 10, 120);
	AtLeast(MaxMessageLength, 100, 20000);
	AtLeast(MaxIdleTextLength, 100, 20000);
	AtLeast(MaxReportsPerHour, 0);
	AtLeast(MaxOffersPerPlayer, 0, 100);
	AtLeast(OfferDays, 1, 365);
	AtLeast(PollDays, 1, 365);
	AtLeast(MaxEventsPerCalendar, 0, 200);
	AtLeast(AnnouncementDays, 1, 365);
	AtLeast(MaxMessagesPerBoard, 1);
	AtLeast(MaxMessagesOnServer, 0);
	AtLeast(MaxMailPerPlayer, 1);
	SecondsBetweenMessages = FMath::Max(0.f, SecondsBetweenMessages);
}

FString UBbsSettings::GetLimitsFile()
{
#if WITH_EDITOR
	return GetDefault<UBbsSettings>()->GetDefaultConfigFilename();
#else
	return FConfigCacheIni::GetDestIniFilename(TEXT("Game"), nullptr, *FPaths::GeneratedConfigDir());
#endif
}

int32 UBbsSettings::WriteMissingLimits(const FString& ConfigFile) const
{
	static const struct { const TCHAR* Name; const TCHAR* About; } Limits[] = {
		{TEXT("MaxMessagesPerBoard"), TEXT("Messages on each board. The oldest are dropped after this.")},
		{TEXT("MaxMessagesOnServer"), TEXT("Messages on all boards together. 0 is no limit.")},
		{TEXT("MaxMailPerPlayer"), TEXT("Private mail that each player can keep.")},
		{TEXT("MaxSubjectLength"), TEXT("Characters in a subject, 10 to 120.")},
		{TEXT("MaxMessageLength"), TEXT("Characters in a message, 100 to 20000.")},
		{TEXT("MaxIdleTextLength"), TEXT("Characters on the screen that terminals show while nobody uses them.")},
		{TEXT("SecondsBetweenMessages"), TEXT("How long a player must wait between messages.")},
		{TEXT("MaxReportsPerHour"), TEXT("What each account can report to the moderators in an hour. 0 is no limit.")},
		{TEXT("MaxOffersPerPlayer"), TEXT("What each account can have on the trade board at a time. 0 is no trade board.")},
		{TEXT("OfferDays"), TEXT("Days that an offer stays on the trade board, 1 to 365.")},
		{TEXT("PollDays"), TEXT("Days that players can vote in a poll, 1 to 365.")},
		{TEXT("MaxEventsPerCalendar"), TEXT("Events on the server's calendar, and on each group's. 0 is no calendar.")},
		{TEXT("AnnouncementDays"), TEXT("Days that the staff's announcements are shown to players who haven't seen them, 1 to 365.")},
		{TEXT("MaxBoardsPerGroup"), TEXT("Boards that each group, such as a tribe, can host, 1 to 50.")},
		{TEXT("MaxMessagesPerGroup"), TEXT("Messages on all of a group's boards together. 0 is no limit.")},
		{TEXT("MaxVisitorShare"), TEXT("How much of a group's full boards visitors can take up, in percent.")},
		{TEXT("MaxGroupPostsPerHour"), TEXT("A group's posts in an hour to boards that it doesn't host. 0 is no limit.")},
	};
	FString Text;
	if (FPaths::FileExists(ConfigFile) && !FFileHelper::LoadFileToString(Text, *ConfigFile))
	{
		return -1;
	}
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines, false);
	// Only text is added, so that everything else in the file stays as somebody wrote it.
	const FString Section = TEXT("[") + GetClass()->GetPathName() + TEXT("]");
	TSet<FString> Found;
	int32 At = INDEX_NONE;
	bool bInside = false;
	for (int32 i = 0; i < Lines.Num(); ++i)
	{
		const FString Line = Lines[i].TrimStartAndEnd();
		if (Line.StartsWith(TEXT("[")))
		{
			bInside = Line.Equals(Section, ESearchCase::IgnoreCase);
		}
		if (bInside && !Line.IsEmpty())
		{
			At = i + 1;
			FString Name;
			if (!Line.StartsWith(TEXT(";")) && Line.Split(TEXT("="), &Name, nullptr))
			{
				Found.Add(Name.TrimEnd().ToLower());
			}
		}
	}
	TArray<FString> Missing;
	for (const auto& Limit : Limits)
	{
		const FProperty* Property = FindFProperty<FProperty>(GetClass(), Limit.Name);
		if (ensure(Property) && !Found.Contains(FString(Limit.Name).ToLower()))
		{
			FString Value;
			Property->ExportTextItem_InContainer(Value, this, nullptr, nullptr, PPF_None);
			if (const FFloatProperty* Float = CastField<FFloatProperty>(Property))
			{
				// 10, not 10.000000.
				Value = FString::SanitizeFloat(Float->GetPropertyValue_InContainer(this), 0);
			}
			Missing.Add(FString::Printf(TEXT("; %s"), Limit.About));
			Missing.Add(FString::Printf(TEXT("%s=%s"), Limit.Name, *Value));
		}
	}
	const int32 Added = Missing.Num() / 2;
	if (Added == 0)
	{
		return 0;
	}
	if (At == INDEX_NONE)
	{
		if (Lines.Num() > 0 && !Lines.Last().IsEmpty())
		{
			Lines.Add(FString());
		}
		Lines.Add(Section);
		At = Lines.Num();
	}
	Lines.Insert(Missing, At);
	const FString Break = Text.Contains(TEXT("\r\n")) || Text.IsEmpty() ? FString(LINE_TERMINATOR) : FString(TEXT("\n"));
	FString Out = FString::Join(Lines, *Break);
	if (!Out.EndsWith(Break))
	{
		Out += Break;
	}
	return FFileHelper::SaveStringToFile(Out, *ConfigFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ? Added : -1;
}

FString BbsIdentity::CleanName(const FString& Name)
{
	FString Out;
	for (const TCHAR C : Name)
	{
		const uint32 U = static_cast<uint32>(C);
		// # starts a player's number. The others are invisible, or make text run backwards.
		const bool bBad = U < 32 || C == TEXT('#') || (U >= 0x7F && U < 0xA0) || (U >= 0x200B && U <= 0x200F) ||
						  (U >= 0x2028 && U <= 0x202E) || (U >= 0x2060 && U <= 0x206F) || (U >= 0xD800 && U < 0xF900) || U == 0xFEFF || U >= 0xFFF0;
		if (!bBad)
		{
			Out += C;
		}
	}
	Out.TrimStartAndEndInline();
	return Out.Left(32).TrimEnd();
}

FString BbsIdentity::Resolve(const UBbsSettings& Settings, const FClaims& Claims, FString& OutError)
{
	OutError.Reset();
	const FString Character = TEXT("char:") + Claims.CharacterName.ToLower();
	if (Settings.PlayerId != EBbsPlayerId::SteamId && Claims.CharacterName.IsEmpty())
	{
		OutError = TEXT("You need a character name to use this.");
		return FString();
	}
	if (Settings.PlayerId == EBbsPlayerId::CharacterName)
	{
		return Character;
	}

	FString Account;
	if (!Claims.OnlineId.IsEmpty() && Claims.OnlineIdType == Settings.OnlineIdType)
	{
		Account = Settings.OnlineIdType.ToString().ToLower() + TEXT(":") + Claims.OnlineId;
	}
	else if (Settings.WithoutSteam == EBbsWithoutSteam::Refuse)
	{
		OutError = TEXT("You need to be signed in to Steam to use this.");
		return FString();
	}
	else if (Claims.Proof.Len() != 40)
	{
		OutError = TEXT("Still connecting. Try again in a moment.");
		return FString();
	}
	else
	{
		// Only a hash is kept, so a copy of the database doesn't let anyone sign in.
		const FTCHARToUTF8 Proof(*Claims.Proof);
		Account = TEXT("key:") + FSHA1::HashBuffer(Proof.Get(), Proof.Length()).ToString().ToLower();
	}
	return Settings.PlayerId == EBbsPlayerId::SteamIdAndCharacter ? Account + TEXT("|") + Character : Account;
}

FString BbsIdentity::MakeProofFromKey(const FString& Key, const FString& BoardId)
{
	const FTCHARToUTF8 KeyText(*Key);
	const FTCHARToUTF8 BoardText(*BoardId);
	uint8 Hash[FSHA1::DigestSize];
	FSHA1::HMACBuffer(KeyText.Get(), KeyText.Length(), BoardText.Get(), BoardText.Length(), Hash);
	return BytesToHex(Hash, FSHA1::DigestSize);
}

FString BbsIdentity::MakeProof(const FString& BoardId, int32 Instance)
{
	FString Path;
	if (!FParse::Value(FCommandLine::Get(), TEXT("BbsPlayerKey="), Path))
	{
		Path = FPaths::ProjectSavedDir() / TEXT("HeyoteBBS") / (Instance > 0 ? FString::Printf(TEXT("PlayerKey%d.txt"), Instance) : FString(TEXT("PlayerKey.txt")));
	}
	FString Key;
	FFileHelper::LoadFileToString(Key, *Path, FFileHelper::EHashOptions::None, FILEREAD_Silent);
	Key.TrimStartAndEndInline();
	if (Key.Len() < 64)
	{
		Key = FGuid::NewGuid().ToString(EGuidFormats::Digits) + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		if (!FFileHelper::SaveStringToFile(Key, *Path))
		{
			// Without the file the account would be lost when the game closes, so don't start one.
			UE_LOG(LogHeyoteBBS, Error, TEXT("Unable to save the player key to %s"), *Path);
			return FString();
		}
	}
	return MakeProofFromKey(Key, BoardId);
}
