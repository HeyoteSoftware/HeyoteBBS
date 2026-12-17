// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsIdentity.h"

#include "HeyoteBBSLog.h"
#include "Misc/CommandLine.h"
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
