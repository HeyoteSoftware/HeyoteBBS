// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "BbsSettings.h"
#include "CoreMinimal.h"

namespace BbsIdentity
{
	/** What the server knows about a player. */
	struct FClaims
	{
		/** The type and value of their online ID, such as STEAM and 76561190000000000. May be empty. */
		FName OnlineIdType;
		FString OnlineId;
		/** What the player's game sent to prove who it is. See MakeProof. May be empty. */
		FString Proof;
		/** Already cleaned by CleanName. */
		FString CharacterName;
	};

	/** Returns the account the player has, such as "steam:76561190000000000", or empty and why not. */
	FString Resolve(const UBbsSettings& Settings, const FClaims& Claims, FString& OutError);

	/** A name that fits on the screen and can't be mistaken for another player's number. */
	FString CleanName(const FString& Name);

	/**
	 * What this computer sends to one board to prove who it is. It is different for each board, so that the
	 * owner of one server can't use it on another. Makes the key if there is none. Instance tells apart
	 * several players on one computer, when testing in the editor.
	 */
	FString MakeProof(const FString& BoardId, int32 Instance);

	FString MakeProofFromKey(const FString& Key, const FString& BoardId);
}
