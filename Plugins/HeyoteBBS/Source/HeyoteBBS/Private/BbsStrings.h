// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#pragma once

#include "CoreMinimal.h"

#include <string>

// The core's text is UTF-8, and Unreal's isn't.
inline FString ToFString(const std::string& S)
{
	return FString(FUTF8ToTCHAR(S.data(), static_cast<int32>(S.size())));
}

inline std::string ToUtf8(const FString& S)
{
	const FTCHARToUTF8 Text(*S, S.Len());
	return std::string(reinterpret_cast<const char*>(Text.Get()), static_cast<size_t>(Text.Length()));
}
