// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "Core/BbsText.h"
#include "CoreMinimal.h"

/** Those in the plugin's Languages folder, read once. English isn't one of them. */
const std::vector<bbs::Language>& GetBbsLanguages();

/** What this game is in, such as "de". */
FString GetGameLanguage();

/** The text in that language, or as it is if there is none. */
FString TranslateBbs(const FString& English, const FString& Code);
