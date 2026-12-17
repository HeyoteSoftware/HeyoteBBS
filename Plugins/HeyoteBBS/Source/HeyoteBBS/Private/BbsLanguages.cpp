// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "BbsLanguages.h"

#include "BbsStore.h"
#include "HAL/FileManager.h"
#include "HeyoteBBSLog.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

static std::string ToUtf8(const FString& S)
{
	const FTCHARToUTF8 Text(*S, S.Len());
	return std::string(reinterpret_cast<const char*>(Text.Get()), static_cast<size_t>(Text.Length()));
}

static FString ToFString(const std::string& S)
{
	return FString(FUTF8ToTCHAR(S.data(), static_cast<int32>(S.size())));
}

const std::vector<bbs::Language>& GetBbsLanguages()
{
	static const std::vector<bbs::Language> All = [] {
		std::vector<bbs::Language> Out;
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("HeyoteBBS"));
		const FString Folder = Plugin ? Plugin->GetBaseDir() / TEXT("Languages") : FString();
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Folder / TEXT("*.txt")), true, false);
		Files.Sort();
		for (const FString& File : Files)
		{
			FString Text;
			if (!FFileHelper::LoadFileToString(Text, *(Folder / File)))
			{
				continue;
			}
			std::vector<std::string> Bad;
			bbs::Language L = bbs::ReadLanguage(ToUtf8(FPaths::GetBaseFilename(File)), ToUtf8(Text), &Bad);
			for (const std::string& Line : Bad)
			{
				UE_LOG(LogHeyoteBBS, Warning, TEXT("%s: this doesn't fit the English text: %s"), *File, *ToFString(Line));
			}
			if (!L.Name.empty())
			{
				Out.push_back(MoveTemp(L));
			}
		}
		return Out;
	}();
	return All;
}

FString GetGameLanguage()
{
	return FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName();
}

FString TranslateBbs(const FString& English, const FString& Code)
{
	for (const bbs::Language& L : GetBbsLanguages())
	{
		if (ToFString(L.Code) == Code)
		{
			return ToFString(L.Get(ToUtf8(English)));
		}
	}
	return English;
}
