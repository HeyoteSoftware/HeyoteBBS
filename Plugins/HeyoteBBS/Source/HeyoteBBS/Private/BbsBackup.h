// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"

class FBbsStore;

/** Copies of the database, in a Backups folder beside it. Their names have the time and the reason in them. */
namespace BbsBackup
{
	/** Makes one, then deletes the oldest of this kind until only Keep are left. Returns its name, or empty if it failed. */
	FString Make(FBbsStore& Store, const FString& Database, const FString& Kind, int32 Keep);

	/** The names of those of one kind, or of every kind, oldest first. */
	TArray<FString> List(const FString& Database, const FString& Kind = FString());

	/** When the newest was made. Empty if there are none. */
	TOptional<FDateTime> Newest(const FString& Database, const FString& Kind = FString());

	/** Whether it is a day or more since the last daily one. */
	bool IsDue(const FString& Database);

	/** Puts one in the place of the database, which must be closed. Only takes a name that List gives. */
	bool Restore(const FString& Database, const FString& Name, FString& OutError);
}
