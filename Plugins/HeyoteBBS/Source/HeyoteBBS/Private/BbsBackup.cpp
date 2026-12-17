// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsBackup.h"

#include "BbsStore.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "HeyoteBBSLog.h"
#include "Misc/Paths.h"
#include "SQLiteDatabase.h"

static const TCHAR* TimeFormat = TEXT("%Y%m%d-%H%M%S");
static constexpr int32 TimeLength = 15;

static FString FolderOf(const FString& Database)
{
	return FPaths::GetPath(Database) / TEXT("Backups");
}

/** The time in a name such as station-20261217-083901-daily.sqlite. */
static TOptional<FDateTime> TimeOf(const FString& Database, const FString& Name)
{
	const FString Text = Name.Mid(FPaths::GetBaseFilename(Database).Len() + 1, TimeLength);
	if (Text.Len() != TimeLength || Text[8] != TEXT('-') || !Text.Left(8).IsNumeric() || !Text.Mid(9).IsNumeric())
	{
		return {};
	}
	const auto Part = [&Text](int32 Start, int32 Length) { return FCString::Atoi(*Text.Mid(Start, Length)); };
	if (!FDateTime::Validate(Part(0, 4), Part(4, 2), Part(6, 2), Part(9, 2), Part(11, 2), Part(13, 2), 0))
	{
		return {};
	}
	return FDateTime(Part(0, 4), Part(4, 2), Part(6, 2), Part(9, 2), Part(11, 2), Part(13, 2));
}

TArray<FString> BbsBackup::List(const FString& Database, const FString& Kind)
{
	TArray<FString> Names;
	const FString Pattern = FPaths::GetBaseFilename(Database) + TEXT("-*-") + (Kind.IsEmpty() ? FString(TEXT("*")) : Kind) + TEXT(".sqlite");
	IFileManager::Get().FindFiles(Names, *(FolderOf(Database) / Pattern), true, false);
	// Another database's name can start with this one's.
	Names.RemoveAll([&Database](const FString& Name) { return !TimeOf(Database, Name).IsSet(); });
	Names.Sort();
	return Names;
}

TOptional<FDateTime> BbsBackup::Newest(const FString& Database, const FString& Kind)
{
	const TArray<FString> Names = List(Database, Kind);
	return Names.IsEmpty() ? TOptional<FDateTime>() : TimeOf(Database, Names.Last());
}

bool BbsBackup::IsDue(const FString& Database)
{
	const TOptional<FDateTime> Last = Newest(Database, TEXT("daily"));
	// One from the future means the clock was wrong, and is no reason to stop.
	return !Last || (FDateTime::UtcNow() - *Last).GetDuration() >= FTimespan::FromDays(1);
}

/** What SQLite can keep beside a database. */
static const TCHAR* Besides[] = {TEXT("-journal"), TEXT("-wal"), TEXT("-shm")};

static FString NewName(const FString& Database, const FString& Kind)
{
	return FPaths::GetBaseFilename(Database) + TEXT("-") + FDateTime::UtcNow().ToString(TimeFormat) + TEXT("-") + Kind + TEXT(".sqlite");
}

static void DeleteOldest(const FString& Database, const FString& Kind, int32 Keep, const FString& Spare)
{
	TArray<FString> Names = BbsBackup::List(Database, Kind);
	Names.Remove(Spare);
	for (int32 i = 0; i < Names.Num() - FMath::Max(1, Keep); ++i)
	{
		const FString File = FolderOf(Database) / Names[i];
		IFileManager::Get().Delete(*File);
		for (const TCHAR* End : Besides)
		{
			IFileManager::Get().Delete(*(File + End), false, true, true);
		}
	}
}

bool BbsBackup::KeepUnopened(const FString& Database, const FString& Spare)
{
	IFileManager& Files = IFileManager::Get();
	if (!Files.FileExists(*Database))
	{
		return true;
	}
	const FString Kind = TEXT("unopened");
	const FString File = FolderOf(Database) / NewName(Database, Kind);
	Files.MakeDirectory(*FolderOf(Database), true);
	bool bOk = Files.Copy(*File, *Database) == COPY_OK;
	// The last changes can still be in these.
	for (const TCHAR* End : Besides)
	{
		bOk = bOk && (!Files.FileExists(*(Database + End)) || Files.Copy(*(File + End), *(Database + End)) == COPY_OK);
	}
	if (bOk)
	{
		DeleteOldest(Database, Kind, 3, Spare);
	}
	return bOk;
}

FString BbsBackup::Make(FBbsStore& Store, const FString& Database, const FString& Kind, int32 Keep, const FString& Spare)
{
	IFileManager& Files = IFileManager::Get();
	const double Start = FPlatformTime::Seconds();
	const FString Folder = FolderOf(Database);
	const FString Name = NewName(Database, Kind);
	// Under another name until it is complete, so that half of one never counts.
	const FString Part = Folder / FPaths::GetBaseFilename(Database) + TEXT(".part");
	Files.MakeDirectory(*Folder, true);
	Files.Delete(*Part, false, true, true);
	if (!Store.CopyTo(Part) || !Files.Move(*(Folder / Name), *Part))
	{
		Files.Delete(*Part, false, true, true);
		UE_LOG(LogHeyoteBBS, Error, TEXT("Unable to make the backup %s"), *(Folder / Name));
		return FString();
	}
	DeleteOldest(Database, Kind, Keep, Spare);
	UE_LOG(LogHeyoteBBS, Display, TEXT("Backed up to %s in %.0f ms"), *(Folder / Name), (FPlatformTime::Seconds() - Start) * 1000.0);
	return Name;
}

bool BbsBackup::Restore(const FString& Database, const FString& Name, FString& OutError)
{
	if (!List(Database).Contains(Name))
	{
		OutError = TEXT("There is no backup with that name.");
		return false;
	}
	IFileManager& Files = IFileManager::Get();
	const FString Part = Database + TEXT(".part");
	if (Files.Copy(*Part, *(FolderOf(Database) / Name)) != COPY_OK)
	{
		OutError = TEXT("Unable to copy it.");
		return false;
	}
	for (const TCHAR* End : Besides)
	{
		Files.Delete(*(Part + End), false, true, true);
		const FString Beside = FolderOf(Database) / Name + End;
		if (Files.FileExists(*Beside) && Files.Copy(*(Part + End), *Beside) != COPY_OK)
		{
			OutError = TEXT("Unable to copy it.");
			return false;
		}
	}
	// Check it before it replaces anything.
	FString Result;
	{
		FSQLiteDatabase Db;
		if (Db.Open(*Part, ESQLiteDatabaseOpenMode::ReadWrite))
		{
			{
				FSQLitePreparedStatement Check = Db.PrepareStatement(TEXT("PRAGMA quick_check"));
				if (Check.IsValid() && Check.Step() == ESQLitePreparedStatementStepResult::Row)
				{
					Check.GetColumnValueByIndex(0, Result);
				}
			}
			Db.Close();
		}
	}
	if (Result != TEXT("ok"))
	{
		Files.Delete(*Part);
		OutError = TEXT("That backup is damaged.");
		return false;
	}
	// What SQLite keeps beside a database belongs to the old one.
	for (const TCHAR* End : Besides)
	{
		Files.Delete(*(Database + End), false, true, true);
	}
	if (!Files.Move(*Database, *Part))
	{
		Files.Delete(*Part);
		OutError = TEXT("Unable to replace the database.");
		return false;
	}
	return true;
}
