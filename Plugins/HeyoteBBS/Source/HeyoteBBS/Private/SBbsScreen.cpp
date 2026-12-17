// Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.

#include "SBbsScreen.h"

#include "Core/BbsCore.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "InputCoreTypes.h"
#include "Misc/ConfigCacheIni.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

TFunction<void(const FString&)> FBbsClipboard::Set = [](const FString& Text) { FPlatformApplicationMisc::ClipboardCopy(*Text); };
TFunction<FString()> FBbsClipboard::Get = [] {
	FString Text;
	FPlatformApplicationMisc::ClipboardPaste(Text);
	return Text;
};

void FBbsScreenModel::Reset(int32 InColumns, int32 InRows)
{
	Columns = InColumns;
	Rows = InRows;
	Chars.Init(TEXT(' '), Columns * Rows);
	Attrs.Init(7, Columns * Rows);
	CursorX = CursorY = -1;
}

void FBbsScreenModel::Put(int32 X, int32 Y, const FString& Text, uint8 Attr)
{
	for (int32 i = 0; i < Text.Len(); ++i, ++X)
	{
		if (X >= 0 && X < Columns && Y >= 0 && Y < Rows)
		{
			Chars[Y * Columns + X] = Text[i];
			Attrs[Y * Columns + X] = Attr;
		}
	}
}

FString FBbsScreenModel::ToString() const
{
	FString Out;
	for (int32 Y = 0; Y < Rows; ++Y)
	{
		Out += FString::ConstructFromPtrSize(&Chars[Y * Columns], Columns).TrimEnd() + TEXT("\n");
	}
	return Out;
}

FString FBbsScreenModel::GetText(FIntPoint From, FIntPoint To) const
{
	int32 A = FMath::Clamp(From.Y * Columns + From.X, 0, Chars.Num() - 1);
	int32 B = FMath::Clamp(To.Y * Columns + To.X, 0, Chars.Num() - 1);
	if (A > B)
	{
		Swap(A, B);
	}
	FString Out;
	for (int32 Start = A; Start <= B;)
	{
		const int32 End = FMath::Min(B + 1, (Start / Columns + 1) * Columns);
		Out += FString::ConstructFromPtrSize(&Chars[Start], End - Start).TrimEnd();
		if (End <= B)
		{
			Out += LINE_TERMINATOR;
		}
		Start = End;
	}
	return Out;
}

bool FBbsScreenModel::TypeToward(const FBbsScreenModel& Target, float& Budget)
{
	if (Columns != Target.Columns || Rows != Target.Rows)
	{
		Reset(Target.Columns, Target.Rows);
	}
	Attrs = Target.Attrs;
	for (int32 Y = 0; Y < Rows; ++Y)
	{
		int32 First = INDEX_NONE;
		int32 Last = INDEX_NONE;
		for (int32 i = Y * Columns; i < (Y + 1) * Columns; ++i)
		{
			if (Chars[i] != Target.Chars[i])
			{
				First = First == INDEX_NONE ? i : First;
				Last = i;
			}
		}
		// Letters that happen to be the same go too, or they would be left standing among the gaps.
		for (int32 i = First; First != INDEX_NONE && i <= Last; ++i)
		{
			Chars[i] = TEXT(' ');
		}
	}
	for (int32 i = 0; i < Chars.Num(); ++i)
	{
		if (Chars[i] != Target.Chars[i])
		{
			if (Budget < 1.f)
			{
				CursorX = i % Columns;
				CursorY = i / Columns;
				return false;
			}
			Budget -= 1.f;
			Chars[i] = Target.Chars[i];
		}
	}
	CursorX = Target.CursorX;
	CursorY = Target.CursorY;
	// Time when there was nothing to send can't be saved up.
	Budget = FMath::Min(Budget, 1.f);
	return true;
}

static const FLinearColor& Color(int32 Index)
{
	static const FLinearColor Colors[16] = {
		FColor(0, 0, 0),	  FColor(0, 0, 170),	FColor(0, 170, 0),	  FColor(0, 170, 170),	 FColor(170, 0, 0),	   FColor(170, 0, 170),
		FColor(170, 85, 0),	  FColor(170, 170, 170), FColor(85, 85, 85),   FColor(85, 85, 255),	 FColor(85, 255, 85),  FColor(85, 255, 255),
		FColor(255, 85, 85),  FColor(255, 85, 255), FColor(255, 255, 85), FColor(255, 255, 255)};
	return Colors[Index & 15];
}

/** How a line character reaches each side of its cell: up, right, down and left. 1 is a single line, 2 a double. */
struct FBbsLines
{
	TCHAR Char;
	uint8 Arms[4];
};
static const FBbsLines LineChars[] = {
		{0x2502, {1, 0, 1, 0}}, {0x2524, {1, 0, 1, 1}}, {0x2561, {1, 0, 1, 2}}, {0x2562, {2, 0, 2, 1}},
		{0x2556, {0, 0, 2, 1}}, {0x2555, {0, 0, 1, 2}}, {0x2563, {2, 0, 2, 2}}, {0x2551, {2, 0, 2, 0}},
		{0x2557, {0, 0, 2, 2}}, {0x255D, {2, 0, 0, 2}}, {0x255C, {2, 0, 0, 1}}, {0x255B, {1, 0, 0, 2}},
		{0x2510, {0, 0, 1, 1}}, {0x2514, {1, 1, 0, 0}}, {0x2534, {1, 1, 0, 1}}, {0x252C, {0, 1, 1, 1}},
		{0x251C, {1, 1, 1, 0}}, {0x2500, {0, 1, 0, 1}}, {0x253C, {1, 1, 1, 1}}, {0x255E, {1, 2, 1, 0}},
		{0x255F, {2, 1, 2, 0}}, {0x255A, {2, 2, 0, 0}}, {0x2554, {0, 2, 2, 0}}, {0x2569, {2, 2, 0, 2}},
		{0x2566, {0, 2, 2, 2}}, {0x2560, {2, 2, 2, 0}}, {0x2550, {0, 2, 0, 2}}, {0x256C, {2, 2, 2, 2}},
		{0x2567, {1, 2, 0, 2}}, {0x2568, {2, 1, 0, 1}}, {0x2564, {0, 2, 1, 2}}, {0x2565, {0, 1, 2, 1}},
		{0x2559, {2, 1, 0, 0}}, {0x2558, {1, 2, 0, 0}}, {0x2552, {0, 2, 1, 0}}, {0x2553, {0, 1, 2, 0}},
		{0x256B, {2, 1, 2, 1}}, {0x256A, {1, 2, 1, 2}}, {0x2518, {1, 0, 0, 1}}, {0x250C, {0, 1, 1, 0}},
};

void SBbsScreen::Construct(const FArguments& InArgs)
{
	OnPaste = InArgs._OnPaste;
	GConfig->GetBool(TEXT("HeyoteBBS"), TEXT("WordStarKeys"), bWordStar, GGameUserSettingsIni);
	Model = InArgs._Model;
	OnKey = InArgs._OnKey;
	BaudRate = InArgs._BaudRate;
	Shown.Reset(Model->Columns, Model->Rows);
	Font = FCoreStyle::GetDefaultFontStyle("Mono", InArgs._FontSize);
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	CellSize.X = static_cast<float>(Measure->Measure(FString::ChrN(100, TEXT('M')), Font).X) / 100.f;
	CellSize.Y = static_cast<float>(Measure->GetMaxCharacterHeight(Font));
	// The screen changes whenever a message arrives from the server.
	ForceVolatile(true);
}

FVector2D SBbsScreen::ComputeDesiredSize(float) const
{
	return FVector2D(CellSize.X * Model->Columns, CellSize.Y * Model->Rows);
}

void SBbsScreen::Tick(const FGeometry&, const double, const float DeltaTime)
{
	if (BaudRate > 0)
	{
		// Ten bits to a character: eight, and a start and a stop bit.
		Budget += FMath::Min(DeltaTime, 0.25f) * static_cast<float>(BaudRate) / 10.f;
		Shown.TypeToward(*Model, Budget);
	}
}

int32 SBbsScreen::OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&, FSlateWindowElementList& Out, int32 LayerId, const FWidgetStyle&, bool) const
{
	const FBbsScreenModel& Screen = GetShown();
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	const auto Box = [&](int32 X, int32 Y, int32 Width, const FLinearColor& Tint, int32 Layer, float Top = 0.f) {
		const FVector2f Size(CellSize.X * Width, CellSize.Y * (1.f - Top));
		const FVector2f At(CellSize.X * X, CellSize.Y * (Y + Top));
		FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(At)), White, ESlateDrawEffect::None, Tint);
	};
	// Pictures are drawn, not left to the font, so that their parts meet without gaps. From and To are parts of a cell.
	const auto Part = [&](int32 X, int32 Y, FVector2f From, FVector2f To, const FLinearColor& Tint) {
		const FVector2f At(CellSize.X * (X + From.X), CellSize.Y * (Y + From.Y));
		FSlateDrawElement::MakeBox(Out, LayerId + 2, Geometry.ToPaintGeometry((To - From) * CellSize, FSlateLayoutTransform(At)), White, ESlateDrawEffect::None, Tint);
	};
	const auto DrawArt = [&](int32 X, int32 Y, TCHAR C, FLinearColor Tint) {
		switch (C)
		{
		case 0x2580: Part(X, Y, {0.f, 0.f}, {1.f, 0.5f}, Tint); return true;
		case 0x2584: Part(X, Y, {0.f, 0.5f}, {1.f, 1.f}, Tint); return true;
		case 0x258C: Part(X, Y, {0.f, 0.f}, {0.5f, 1.f}, Tint); return true;
		case 0x2590: Part(X, Y, {0.5f, 0.f}, {1.f, 1.f}, Tint); return true;
		case 0x2588: Part(X, Y, {0.f, 0.f}, {1.f, 1.f}, Tint); return true;
		case 0x2591:
		case 0x2592:
		case 0x2593:
			Tint.A = 0.25f * (C - 0x2590);
			Part(X, Y, {0.f, 0.f}, {1.f, 1.f}, Tint);
			return true;
		case 0x25A0: Part(X, Y, {0.1f, 0.3f}, {0.9f, 0.7f}, Tint); return true;
		default: break;
		}
		for (const FBbsLines& L : LineChars)
		{
			if (L.Char != C)
			{
				continue;
			}
			// Half the width of a line, and how far each of a double is from the middle. Cells are taller than wide.
			const FVector2f Half(0.06f, 0.06f * CellSize.X / CellSize.Y);
			const FVector2f Gap = Half * 2.5f;
			const float AcrossX = FMath::Max(L.Arms[0], L.Arms[2]) == 2 ? Gap.X : 0.f;
			const float AcrossY = FMath::Max(L.Arms[1], L.Arms[3]) == 2 ? Gap.Y : 0.f;
			for (int32 Arm = 0; Arm < 4; ++Arm)
			{
				for (int32 Side = -1; Side <= 1; ++Side)
				{
					if (L.Arms[Arm] == 0 || (L.Arms[Arm] == 1) != (Side == 0))
					{
						continue;
					}
					const bool bDown = Arm == 0 || Arm == 2;
					// Of two lines that turn a corner, the inner one stops short. Where they go on, all do.
					const bool bNear = bDown ? L.Arms[Side < 0 ? 3 : 1] != 0 : L.Arms[Side < 0 ? 0 : 2] != 0;
					const float Reach = (bDown ? AcrossY : AcrossX) * (Side != 0 && bNear ? -1.f : 1.f) + (bDown ? Half.Y : Half.X);
					const float Middle = 0.5f + Side * (bDown ? Gap.X : Gap.Y);
					const float Thick = bDown ? Half.X : Half.Y;
					const float From = Arm == 0 || Arm == 3 ? 0.f : 0.5f - Reach;
					const float To = Arm == 0 || Arm == 3 ? 0.5f + Reach : 1.f;
					Part(X, Y, bDown ? FVector2f(Middle - Thick, From) : FVector2f(From, Middle - Thick),
						 bDown ? FVector2f(Middle + Thick, To) : FVector2f(To, Middle + Thick), Tint);
				}
			}
			return true;
		}
		return false;
	};
	FSlateDrawElement::MakeBox(Out, LayerId, Geometry.ToPaintGeometry(), White, ESlateDrawEffect::None, Color(0));
	for (int32 Y = 0; Y < Screen.Rows; ++Y)
	{
		for (int32 X = 0; X < Screen.Columns;)
		{
			const int32 Back = Screen.Attrs[Y * Screen.Columns + X] >> 4;
			int32 End = X + 1;
			while (End < Screen.Columns && Screen.Attrs[Y * Screen.Columns + End] >> 4 == Back)
			{
				++End;
			}
			if (Back != 0)
			{
				Box(X, Y, End - X, Color(Back), LayerId + 1);
			}
			X = End;
		}
		// Each character is placed on its own, so that the columns line up whatever the font has for it.
		for (int32 X = 0; X < Screen.Columns; ++X)
		{
			const TCHAR C = Screen.Chars[Y * Screen.Columns + X];
			if (C >= 0x2500 && C <= 0x25A0 && DrawArt(X, Y, C, Color(Screen.Attrs[Y * Screen.Columns + X])))
			{
				continue;
			}
			if (C != TEXT(' '))
			{
				const FVector2f At(CellSize.X * X, CellSize.Y * Y);
				FSlateDrawElement::MakeText(Out, LayerId + 2, Geometry.ToPaintGeometry(CellSize, FSlateLayoutTransform(At)), FString::Chr(C), Font,
											ESlateDrawEffect::None, Color(Screen.Attrs[Y * Screen.Columns + X]));
			}
		}
	}
	if (SelectFrom.X >= 0)
	{
		const int32 A = SelectFrom.Y * Screen.Columns + SelectFrom.X;
		const int32 B = SelectTo.Y * Screen.Columns + SelectTo.X;
		for (int32 Start = FMath::Min(A, B), Last = FMath::Max(A, B); Start <= Last;)
		{
			const int32 End = FMath::Min(Last + 1, (Start / Screen.Columns + 1) * Screen.Columns);
			Box(Start % Screen.Columns, Start / Screen.Columns, End - Start, FLinearColor(0.3f, 0.6f, 1.f, 0.4f), LayerId + 3);
			Start = End;
		}
	}
	if (Screen.CursorX >= 0 && Screen.CursorY >= 0 && FMath::Fmod(FPlatformTime::Seconds(), 1.0) < 0.6)
	{
		Box(Screen.CursorX, Screen.CursorY, 1, Color(15), LayerId + 3, 0.8f);
	}
	return LayerId + 3;
}

FReply SBbsScreen::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
	static const TMap<FKey, char32_t> Keys = {
		{EKeys::BackSpace, bbs::key::Back},	{EKeys::Escape, bbs::key::Escape},	 {EKeys::Up, bbs::key::Up},
		{EKeys::Down, bbs::key::Down},		{EKeys::Left, bbs::key::Left},		 {EKeys::Right, bbs::key::Right},
		{EKeys::PageUp, bbs::key::PageUp},	{EKeys::PageDown, bbs::key::PageDown}, {EKeys::Home, bbs::key::Home},
		{EKeys::End, bbs::key::End},		{EKeys::Delete, bbs::key::Delete},	 {EKeys::F2, bbs::key::Send},
		// Escape also stops Play In Editor, so there is another key for it.
		{EKeys::F4, bbs::key::Escape},		{EKeys::F1, bbs::key::Help},		 {EKeys::F5, bbs::key::Preview},
		{EKeys::Insert, bbs::key::Insert},
	};
	static const TSet<FKey> Moves = {EKeys::Up, EKeys::Down, EKeys::Left, EKeys::Right, EKeys::PageUp, EKeys::PageDown, EKeys::Home, EKeys::End};
	if (!OnKey.IsBound())
	{
		return FReply::Unhandled();
	}
	const FKey Key = Event.GetKey();
	if (Key.IsModifierKey())
	{
		return FReply::Unhandled();
	}
	const bool bCtrl = Event.IsControlDown() && !Event.IsAltDown();
	const FString Name = Key.ToString();
	const TCHAR Letter = bCtrl && Name.Len() == 1 && FChar::IsAlpha(Name[0]) ? Name[0] : TEXT('\0');
	const bool bPrefixed = bAfterPrefix;
	bAfterPrefix = false;
	// The second key of a WordStar command is never for the clipboard.
	const bool bModern = Letter && !bWordStar && !bPrefixed;
	if ((bModern && Letter == TEXT('C')) || (bCtrl && Key == EKeys::Insert))
	{
		Copy();
		return FReply::Handled();
	}
	SelectFrom = FIntPoint(-1, -1);
	if ((bModern && Letter == TEXT('V')) || (Event.IsShiftDown() && Key == EKeys::Insert))
	{
		OnPaste.ExecuteIfBound(FBbsClipboard::Get());
	}
	else if ((bModern && Letter == TEXT('X')) || (Event.IsShiftDown() && Key == EKeys::Delete))
	{
		Send(bbs::key::Cut);
	}
	else if (bModern && Letter == TEXT('Z'))
	{
		Send(bbs::key::Ctrl('u'));
	}
	else if (bModern && Letter == TEXT('A'))
	{
		Send(bbs::key::SelectAll);
	}
	else if (Letter)
	{
		Send(static_cast<char32_t>(Letter - TEXT('A') + 1));
		bAfterPrefix = !bPrefixed && (Letter == TEXT('K') || Letter == TEXT('O') || Letter == TEXT('P') || Letter == TEXT('Q'));
	}
	else if (Key == EKeys::F3)
	{
		bWordStar = !bWordStar;
		GConfig->SetBool(TEXT("HeyoteBBS"), TEXT("WordStarKeys"), bWordStar, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
		Send(bWordStar ? bbs::key::WordStar : bbs::key::Modern);
	}
	else if (Moves.Contains(Key) && (bCtrl || Event.IsShiftDown()))
	{
		if (Event.IsShiftDown())
		{
			Send(bbs::key::Anchor);
		}
		Send(!bCtrl ? Keys[Key] : Key == EKeys::Left ? bbs::key::Ctrl('a') : Key == EKeys::Right ? bbs::key::Ctrl('f') : Key == EKeys::Home ? bbs::key::Top : Key == EKeys::End ? bbs::key::Bottom : Keys[Key]);
	}
	else if (Event.GetKey() == EKeys::Enter)
	{
		OnKey.Execute(static_cast<uint16>(Event.IsControlDown() ? bbs::key::Send : bbs::key::Enter));
	}
	else if (const char32_t* Found = Keys.Find(Event.GetKey()))
	{
		OnKey.Execute(static_cast<uint16>(*Found));
	}
	else if (Event.IsAltDown())
	{
		return FReply::Unhandled();
	}
	// The rest arrive as characters. None may reach the game, or typing would move the player.
	return FReply::Handled();
}

FReply SBbsScreen::OnKeyChar(const FGeometry&, const FCharacterEvent& Event)
{
	const TCHAR C = Event.GetCharacter();
	if (!OnKey.IsBound() || Event.IsControlDown() != Event.IsAltDown())
	{
		return FReply::Unhandled();
	}
	if (C >= 32 && C != 127 && !(C >= 0xD800 && C < 0xF900))
	{
		OnKey.Execute(static_cast<uint16>(C));
	}
	return FReply::Handled();
}

void SBbsScreen::Copy()
{
	if (SelectFrom.X >= 0)
	{
		FBbsClipboard::Set(GetShown().GetText(SelectFrom, SelectTo));
		SelectFrom = FIntPoint(-1, -1);
		return;
	}
	// The server knows what is selected there, and sends it back.
	Send(bbs::key::Copy);
}

FIntPoint SBbsScreen::CellAt(const FGeometry& Geometry, const FPointerEvent& Event) const
{
	const FVector2f At = FVector2f(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())) / CellSize;
	return FIntPoint(FMath::Clamp(FMath::FloorToInt32(At.X), 0, Model->Columns - 1), FMath::Clamp(FMath::FloorToInt32(At.Y), 0, Model->Rows - 1));
}

FReply SBbsScreen::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (!OnKey.IsBound())
	{
		return FReply::Unhandled();
	}
	SelectFrom = FIntPoint(-1, -1);
	SelectTo = CellAt(Geometry, Event);
	const FReply Reply = FReply::Handled().SetUserFocus(AsShared());
	return Event.GetEffectingButton() == EKeys::LeftMouseButton ? FReply(Reply).CaptureMouse(AsShared()) : Reply;
}

FReply SBbsScreen::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (!HasMouseCapture())
	{
		return FReply::Unhandled();
	}
	const FIntPoint At = CellAt(Geometry, Event);
	// A click on its own selects nothing.
	if (SelectFrom.X < 0 && At != SelectTo)
	{
		SelectFrom = SelectTo;
	}
	SelectTo = At;
	return FReply::Handled();
}

FReply SBbsScreen::OnMouseButtonUp(const FGeometry&, const FPointerEvent&)
{
	return HasMouseCapture() ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
}

FCursorReply SBbsScreen::OnCursorQuery(const FGeometry&, const FPointerEvent&) const
{
	return OnKey.IsBound() ? FCursorReply::Cursor(EMouseCursor::TextEditBeam) : FCursorReply::Unhandled();
}
